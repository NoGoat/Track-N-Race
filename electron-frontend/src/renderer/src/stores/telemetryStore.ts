import { create } from 'zustand'
import type {
  TelemetryRow, MotionRow, MotionExRow, LapRow, StatusRow, DamageRow, TimingMsg,
  ParticipantsMsg, AllStatusMsg, RaceEventMsg, SessionMsg, TyreSetsMsg, GatewayMsg,
  LapProgressPoint, SessionHistoryFastestMsg, ProtocolStatusMsg, ProtocolWarningMsg, DriverLapHistory,
  LapMeasuresMsg,
  AnalyzeLapData, AnalysisDriverLapCatalog, PlaybackLapDataMsg,
  StrategySnapshotMsg, PlaybackLapBlock, FastestLapMsg, PlaybackSeekFlushBinMsg, HostRestoreRanges,
  LiveFastestLapDataMsg, LiveLapDataMsg,
} from '../types'
import { decodeBinaryBatchRange, forEachDecodedBinaryRow } from '../lib/decodeBinaryBatch'
import { scheduleCooperativeTask, yieldToMainThread } from '../lib/cooperativeTask'
import { playbackDebug } from '../lib/playbackDebug'
import { HISTORY_ROW } from '../lib/historyDependencies'
import { mergeAnalyzeLapData } from '../lib/analyzeLapData'
import { FastestLapHolder } from '../lib/fastestLapHolder'
import { findSectorSplits, type SectorSplit } from '../lib/lapDelta'
import { getTelemetryChartRetentionDiagnostics } from '../diagnostics/telemetryRetention'
import { getDebugSettings, subscribeDebugSettings } from '../lib/debugSettings'
import {
  ColumnTable, V6_PATCH_FIELDS, columnStorageBytes, concatAfter, countColumnStorages, decodeV6History, emptyView, installHistory,
  isV6HistoryPayload, viewOfRows, type ColumnView, type HistoryFamily,
} from '../lib/columnStore'

// ─────────────────────────────────────────────────────────────────────────────
// Telemetry store.
//
// This is a straight relocation of the old useTelemetry hook. The reason it is a
// module-level store rather than a hook living in <App> is performance: the hot
// 60–120 Hz stream used to bump state at the App root, re-rendering the entire
// component tree ~120×/s. Here the IPC subscription writes to the store OUTSIDE
// React, and components subscribe to only the slices they read — so a telemetry
// frame re-renders just the handful of leaves that display it, never all of App.
//
// The buffer/window/lap/playback logic below is IDENTICAL to the old hook; only
// the plumbing (refs → module vars, useState → store set()) changed.
// ─────────────────────────────────────────────────────────────────────────────

const MAX_ROWS = 750000
const RETENTION_S = 600 // reconciliation window used only after a clock reversal
const MAX_RACE_EVENTS = 1000
const MAX_ANALYZE_LAP_CACHE = 6

// Append a row to a column table — O(1) amortized. In ordinary live mode the
// sources are trimmed at lap boundaries to Current + Previous + Previous-previous.
// All Laps obtains older requested families from the native compressed store.
// A session_time reversal rebuilds the table.
function appendRow<T extends { session_time: number }>(table: ColumnTable<T>, msg: T, maxRows: number): void {
  reconcileReversal(table, msg.session_time)
  table.append(msg as T & Record<string, unknown>, maxRows)
}

function reconcileReversal(table: ColumnTable, sessionTime: number): void {
  const last = table.lastTime()
  if (last === undefined || sessionTime >= last) return
  // A rapid seek can leave a few superseded future rows in flight. AL owns the
  // full prefix, so reconcile by truncating only that future tail; applying
  // the ordinary 600-second recovery window here destroys laps.
  if (allLapsMode) table.retainRange(-Infinity, sessionTime)
  else table.retainRange(sessionTime - RETENTION_S, sessionTime)
}

/**
 * A V6 playback patch over the previous row: it carries the previous row's
 * other fields, and `available: false` drops its family's fields. A row that
 * is not a V6 patch stands as it is. `onWipe` sees each such drop.
 */
export function mergeV6Patch<T extends object>(
  previous: T | undefined, patch: T,
  onWipe?: (v6Type: number, fields: Record<string, unknown>, merged: Record<string, unknown>, dropped: readonly string[]) => void,
): T {
  const fields = patch as Record<string, unknown>
  const v6Type = Number(fields._v6_type)
  if (!Number.isInteger(v6Type)) return patch
  const merged: Record<string, unknown> = { ...(previous as Record<string, unknown> | undefined), ...fields }
  if (fields.available === false) {
    const dropped = V6_PATCH_FIELDS[v6Type] ?? []
    onWipe?.(v6Type, fields, merged, dropped)
    for (const field of dropped) {
      delete merged[field]
    }
  }
  delete merged.available
  return merged as T
}

function mergePlaybackPatch<T extends object>(previous: T | undefined, patch: T): T {
  if (!isPlaybackFlag) return patch
  return mergeV6Patch(previous, patch, (v6Type, fields, merged, dropped) => playbackDebug('patch-availability-wipe', {
    v6Type,
    rowType: fields.type ?? null,
    sessionTime: fields.session_time ?? null,
    droppedFields: dropped,
    hadSlmBefore: merged.slm !== undefined,
  }))
}

// Playback V6 patches carry forward the previous row's other fields; every
// other row is appended as it stands.
function appendPlaybackPatch<T extends { session_time: number }>(
  table: ColumnTable<T>, patch: T, maxRows: number,
): void {
  const row = patch as T & Record<string, unknown>
  if (isPlaybackFlag && Number.isInteger(Number(row._v6_type))) {
    reconcileReversal(table, patch.session_time)
    table.appendPatch(row, maxRows)
  } else {
    appendRow(table, patch, maxRows)
  }
}

type CarFields = Record<string, unknown>
export function mergeCarPatches<T extends { cars: object[] }>(previous: T | null, patch: T): T {
  const v6Type = Number((patch as Record<string, unknown>)._v6_type)
  if (!previous || !Number.isInteger(v6Type)) return patch
  const cars = new Map((previous.cars as CarFields[]).map(car => [Number(car.idx), car]))
  for (const carPatch of patch.cars as CarFields[]) {
    const prior = cars.get(Number(carPatch.idx))
    const merged: CarFields = { ...prior, ...carPatch }
    if (carPatch.available === false)
      for (const field of V6_PATCH_FIELDS[v6Type] ?? []) delete merged[field]
    delete merged.available
    cars.set(Number(carPatch.idx), merged)
  }
  return {
    ...previous,
    ...patch,
    cars: [...cars.values()].sort((left, right) => Number(left.idx) - Number(right.idx)),
  }
}

declare global {
  interface Window {
    telemetryBridge: {
      on: (callback: (row: unknown) => void) => (() => void)
      onBatch: (callback: (batch: string) => void) => (() => void)
      onBinary: (callback: (batch: Uint8Array) => void) => (() => void)
      onLiveLapData: (callback: (header: string, history: Uint8Array) => void) => (() => void)
      reportRetention: (snapshot: unknown) => void
    }
  }
}

// The reactive, published view. Components select from this. Everything else is
// working state kept in the module vars below (the store never publishes it).
export interface TelemetryStoreState {
  telemetry: ColumnView<TelemetryRow>
  motion: ColumnView<MotionRow>
  motionEx: ColumnView<MotionExRow>
  status: StatusRow | null
  statusHistory: ColumnView<StatusRow>
  damage: DamageRow | null
  damageHistory: ColumnView<DamageRow>
  lap: LapRow | null
  timing: TimingMsg | null
  participants: ParticipantsMsg | null
  allStatus: AllStatusMsg | null
  fastestLapCarIdx: number | null
  // Pushed by the engine for the car whose lap-times view is open.
  driverLapHistory: DriverLapHistory | null
  // The streamed driver's per-lap ERS and fuel use, pushed as laps complete.
  lapMeasures: LapMeasuresMsg | null
  raceEvents: RaceEventMsg[]
  session: SessionMsg | null
  tyreSets: TyreSetsMsg | null
  strategy: StrategySnapshotMsg | null
  latest: TelemetryRow | null
  fastestLapNum: number | null
  analyzeLapTelemetry: ColumnView<TelemetryRow>
  analyzeLapMotion: ColumnView<MotionRow>
  analyzeLapMotionEx: ColumnView<MotionExRow>
  analyzeLapStatusHistory: ColumnView<StatusRow>
  analyzeLapDamageHistory: ColumnView<DamageRow>
  analyzeLapProgress: ColumnView<LapProgressPoint>
  analyzeLapStartTime: number
  analyzeLapRevision: number
  // Advances when history replaces rows charts already consumed; see
  // historyReplacementRevisionVal.
  historyReplacementRevision: number
  analyzeDeltaAvailable: boolean
  analyzeTrackLengthM: number
  playbackTnrdVersion: string | null
  playbackAnalysisDrivers: AnalysisDriverLapCatalog[]
  playbackDriverIndex: number | null
  playbackTrackId: number | null
  playbackTrackName: string | null
  /** File A's header session type (15–17 race); null when unknown. */
  playbackSessionType: number | null
  playbackLapDataCache: Record<number, AnalyzeLapData>
  livePreviousLapData: AnalyzeLapData | null
  liveFastestLapData: AnalyzeLapData | null
  // Live only: S1/S2 end distances learned from the first completed lap that
  // crossed them. Sector positions are track geometry, so they stay fixed for
  // the whole session instead of being rediscovered on every new lap.
  liveSectorSplits: SectorSplit[]
  lapTimesByNum: Record<number, number>
  speedRpmBlocks: PlaybackLapBlock[] | null
  isConnected: boolean
  error: string | null
  protocolStatus: ProtocolStatusMsg | null
  protocolWarning: ProtocolWarningMsg | null
  fuelUpperLimit: number | null
  seconds: number
  lapBoundaries: Array<{ lapNum: number; sessionTime: number }>
  allLapsLapBoundaries: Array<{ lapNum: number; sessionTime: number }>
  currentStintStartTime: number
  // True from a playback seek start until its data is installed (or fails).
  seekPending: boolean
  // True from a playback seek start until Strategy's rebuilt snapshot arrives.
  // Strategy reconstructs asynchronously, after the seek itself installs.
  strategyRebuilding: boolean
}

// Shared empty publications, so "nothing to show" keeps a stable identity.
const EMPTY = {
  telemetry: emptyView<TelemetryRow>('telemetry'),
  motion: emptyView<MotionRow>('motion'),
  motionEx: emptyView<MotionExRow>('motion_ex'),
  status: emptyView<StatusRow>('status'),
  damage: emptyView<DamageRow>('damage'),
  lap: emptyView<LapProgressPoint>('lap'),
}
const EMPTY_ANALYZE_SLICES = {
  analyzeLapTelemetry: EMPTY.telemetry, analyzeLapMotion: EMPTY.motion, analyzeLapMotionEx: EMPTY.motionEx,
  analyzeLapStatusHistory: EMPTY.status, analyzeLapDamageHistory: EMPTY.damage, analyzeLapProgress: EMPTY.lap,
}

export const useTelemetryStore = create<TelemetryStoreState>()(() => ({
  telemetry: EMPTY.telemetry, motion: EMPTY.motion, motionEx: EMPTY.motionEx,
  status: null, statusHistory: EMPTY.status, damage: null, damageHistory: EMPTY.damage,
  lap: null, timing: null, participants: null, allStatus: null, strategy: null,
  fastestLapCarIdx: null, driverLapHistory: null, lapMeasures: null, raceEvents: [], session: null, tyreSets: null,
  latest: null, fastestLapNum: null,
  ...EMPTY_ANALYZE_SLICES, analyzeLapStartTime: 0,
  analyzeLapRevision: 0,
  historyReplacementRevision: 0,
  analyzeDeltaAvailable: false, analyzeTrackLengthM: 0, playbackTnrdVersion: null,
  playbackAnalysisDrivers: [], playbackDriverIndex: null,
  playbackTrackId: null, playbackTrackName: null, playbackSessionType: null,
  playbackLapDataCache: {},
  livePreviousLapData: null,
  liveFastestLapData: null,
  liveSectorSplits: [],
  lapTimesByNum: {}, speedRpmBlocks: null, isConnected: true, error: null,
  protocolStatus: null, protocolWarning: null, fuelUpperLimit: null, seconds: 30,
  lapBoundaries: [],
  allLapsLapBoundaries: [],
  currentStintStartTime: -Infinity,
  seekPending: false,
  strategyRebuilding: false,
}))

const set = useTelemetryStore.setState

// ── Working state (never published; the source of truth for computation) ──────
// Typed column tables (lib/columnStore.ts). Publications are views onto them:
// a frozen range for finite windows and lap slices, the table's live view for
// the full-session All Laps publication.
const telTable   = new ColumnTable<TelemetryRow>('telemetry')
const motTable   = new ColumnTable<MotionRow>('motion')
const motExTable = new ColumnTable<MotionExRow>('motion_ex')
const dmgTable   = new ColumnTable<DamageRow>('damage')
const stsTable   = new ColumnTable<StatusRow>('status')
const lapProgressTable = new ColumnTable<LapRow>('lap')
const TABLE_OF_FAMILY: Record<HistoryFamily, ColumnTable> = {
  telemetry: telTable, motion: motTable, motion_ex: motExTable,
  status: stsTable, damage: dmgTable, lap: lapProgressTable,
}
const HISTORY_BIT_OF_FAMILY: Record<HistoryFamily, number> = {
  telemetry: HISTORY_ROW.telemetry, motion: HISTORY_ROW.motion, motion_ex: HISTORY_ROW.motionEx,
  status: HISTORY_ROW.status, damage: HISTORY_ROW.damage, lap: HISTORY_ROW.lap,
}

const raceEventListeners = new Set<(e: RaceEventMsg) => void>()
const allLapsDataListeners = new Map<() => void, number>()
let allLapsNotificationRunning = false
let allLapsNotificationPendingMask = 0

function scheduleAllLapsDataNotification(mask: number): void {
  allLapsNotificationPendingMask |= mask
  if (allLapsNotificationRunning) return
  allLapsNotificationRunning = true
  const flush = (): void => {
    const pendingMask = allLapsNotificationPendingMask
    allLapsNotificationPendingMask = 0
    for (const [listener, sourceMask] of allLapsDataListeners) {
      if (sourceMask & pendingMask) listener()
    }
    if (allLapsNotificationPendingMask !== 0) {
      scheduleCooperativeTask(flush)
    } else {
      allLapsNotificationRunning = false
    }
  }
  scheduleCooperativeTask(flush)
}

let lapState: LapRow | null = null
let lapNum: number | null = null
let lapStartTime = 0
let lapTrackingActive = false
let fastestLapTime = Infinity
let fastestRecoveryTimer: ReturnType<typeof setTimeout> | null = null
let fastestRecoveryGeneration = 0
let fastestRecoveryPending = false
let fastestRecoveryDeadline: number | null = null
let lapNumAtHide: number | null = null

function cancelFastestRecovery(): void {
  if (fastestRecoveryTimer !== null) clearTimeout(fastestRecoveryTimer)
  fastestRecoveryTimer = null
  fastestRecoveryPending = false
  fastestRecoveryDeadline = null
  fastestRecoveryGeneration++
}

function scheduleFastestRecovery(): void {
  const deadline = fastestRecoveryDeadline ?? Date.now() + 30_000
  cancelFastestRecovery()
  fastestRecoveryPending = true
  fastestRecoveryDeadline = deadline
  const requestId = fastestRecoveryGeneration
  fastestRecoveryTimer = setTimeout(() => {
    fastestRecoveryTimer = null
    if (!isPlaybackFlag && !useTelemetryStore.getState().liveFastestLapData) {
      window.playerBridge.getLiveFastestLap(requestId)
    }
  }, Math.max(0, deadline - Date.now()))
}
const fastestLapHolder = new FastestLapHolder()
// Live Tyre Sets packets cycle through every car (one car per packet), so
// only the player's latest set is published to the Tyres page.
const liveTyreSetsByCar = new Map<number, TyreSetsMsg>()
let isPlaybackFlag = false
let fuelMaxReceived = -Infinity

let raceEventsArr: RaceEventMsg[] = []
let speedRpmBlocksVal: PlaybackLapBlock[] | null = null
let playbackFastestLapNum = 0
let playbackEvents: RaceEventMsg[] = []
let playbackLapTimes: Record<number, number> = {}
let liveLapTimes: Record<number, number> = {}
let playbackLapCacheOrder: number[] = []
let analyzeLapRevisionVal = 0
// Advances when history is installed under rows the charts already consumed
// (a host restore, a sparse V6 field backfill), not on ordinary lap changes.
let historyReplacementRevisionVal = 0
let pendingAnalyzeLapReset = false
let liveLapBoundaries: Array<{ lapNum: number; sessionTime: number }> = []
let allLapsLapBoundaries: Array<{ lapNum: number; sessionTime: number }> = []
let currentStintStartTime = -Infinity

let secondsVal = 30
let allLapsMode = false
let analyzeLapEnabled = true
let finiteWindowBackfillEnabled = true
let waitingForAllLapsHistory = false
let historyRowMask = 0xFFFFFFFF
let fullSessionHistoryRowMask = 0xFFFFFFFF
let secondaryFiniteHistoryRowMask = 0
let secondaryLapHistoryRowMask = 0
let secondaryHistoryWindowSeconds = 0
let requestedHistoryRowMask = 0
const historyV6Types = new Set<number>()
let pendingV6HistoryBackfillMask = 0
let seekTimelineGeneration = 0
let seekRendererPending = false

// All Laps history already decoded this session, per playback driver. A driver
// switch always re-seeks with full history; installing the cached copy while
// that seek runs makes switching back to a driver immediate, and the seek's
// authoritative flush then replaces it. Each entry holds a full race of
// columns for the requested families, so only a few drivers are kept.
const MAX_CACHED_DRIVERS = 3
// ...and no more than this many bytes of column chunks between them.
const MAX_CACHED_DRIVER_BYTES = 64 * 1024 * 1024
type FamilyViews = Record<HistoryFamily, ColumnView>
const allLapsDriverCache = new Map<number, FamilyViews>()
// The complete AL history captured at a seek start, before it is cleared.
let allLapsSnapshot: { driver: number | null; views: FamilyViews } | null = null
let currentPlaybackDriver: number | null = null
// True while the tables hold a cached driver's history rather than rows from
// the pending seek; its authoritative flush then starts from empty tables.
let tablesFromDriverCache = false

function snapshotTables(): FamilyViews {
  const views = {} as FamilyViews
  for (const family of Object.keys(TABLE_OF_FAMILY) as HistoryFamily[]) views[family] = TABLE_OF_FAMILY[family].frozen()
  return views
}

function driverCacheBytes(): number {
  const seen = new Set<object>()
  let bytes = 0
  for (const views of allLapsDriverCache.values()) {
    for (const view of Object.values(views)) bytes += columnStorageBytes(view, seen)
  }
  return bytes
}

function rememberDriverHistory(driver: number, views: FamilyViews): void {
  allLapsDriverCache.delete(driver)
  allLapsDriverCache.set(driver, views)
  // The newest entry always stays, whatever its size.
  while (allLapsDriverCache.size > MAX_CACHED_DRIVERS ||
         (allLapsDriverCache.size > 1 && driverCacheBytes() > MAX_CACHED_DRIVER_BYTES)) {
    const oldest = allLapsDriverCache.keys().next().value
    if (oldest === undefined) break
    allLapsDriverCache.delete(oldest)
  }
}
// The batch gate reads the module flag; the store copy only drives the seek
// loading overlay, so it is published once per transition, never per batch.
function setSeekPending(pending: boolean): void {
  if (seekRendererPending === pending) return
  seekRendererPending = pending
  set({ seekPending: pending })
}
// Rows Electron main deliberately forwards across a pending seek. They describe
// the loaded recording or the selected driver rather than the playhead, so the
// pending-seek gate below must keep them: a V6 driver change emits its lap
// catalog immediately before AppShell re-seeks to the same progress, and
// dropping that batch leaves the previous driver's lap list, coverage and
// history-request state in place until some later seek happens to arrive in a
// batch this gate admits.
const SEEK_PENDING_ROW_TYPES = new Set([
  'playback_close', 'playback_loaded', 'playback_lap_data', 'playback_lap_blocks',
])
const SEEK_PENDING_ROW_MARKERS = [...SEEK_PENDING_ROW_TYPES].map(type => `"type":"${type}"`)
let authoritativeLapStatusStart = -Infinity
let authoritativeLapStatusPrefix: ColumnView<StatusRow> = EMPTY.status
let activeSeekDecodeRetention: {
  binaryBytes: number
  coldJsonChars: number
  decodedTelemetryRows: number
  decodedMotionRows: number
  decodedMotionExRows: number
  decodedStatusRows: number
  decodedDamageRows: number
  decodedLapRows: number
} | null = null
const historyCoverageStart = new Map<number, number>()
const HISTORY_ROW_BITS = [
  HISTORY_ROW.telemetry,
  HISTORY_ROW.status,
  HISTORY_ROW.damage,
  HISTORY_ROW.lap,
  HISTORY_ROW.raceEvent,
  HISTORY_ROW.motion,
  HISTORY_ROW.motionEx,
]

interface RowRetentionEstimate {
  rows: number
  sampled_rows: number
  estimated_serialized_bytes: number
  estimated_array_reference_bytes: number
}

function estimateRows(rows: readonly unknown[]): RowRetentionEstimate {
  if (rows.length === 0) {
    return { rows: 0, sampled_rows: 0, estimated_serialized_bytes: 0, estimated_array_reference_bytes: 0 }
  }
  const sampleIndices = [...new Set([0, Math.floor(rows.length / 2), rows.length - 1])]
  let sampleBytes = 0
  let sampledRows = 0
  for (const index of sampleIndices) {
    try {
      sampleBytes += JSON.stringify(rows[index]).length
      sampledRows++
    } catch {
      // A malformed diagnostic sample must never affect telemetry ingest.
    }
  }
  return {
    rows: rows.length,
    sampled_rows: sampledRows,
    estimated_serialized_bytes: sampledRows > 0
      ? Math.round(sampleBytes / sampledRows * rows.length)
      : 0,
    // V8 may use pointer compression, so this is deliberately an estimate.
    estimated_array_reference_bytes: rows.length * 8,
  }
}

function sumRowEstimates(estimates: readonly RowRetentionEstimate[]): RowRetentionEstimate {
  return estimates.reduce<RowRetentionEstimate>((total, estimate) => ({
    rows: total.rows + estimate.rows,
    sampled_rows: total.sampled_rows + estimate.sampled_rows,
    estimated_serialized_bytes: total.estimated_serialized_bytes + estimate.estimated_serialized_bytes,
    estimated_array_reference_bytes: total.estimated_array_reference_bytes + estimate.estimated_array_reference_bytes,
  }), { rows: 0, sampled_rows: 0, estimated_serialized_bytes: 0, estimated_array_reference_bytes: 0 })
}

// The bytes a view's column storage allocates, unless an earlier holder in
// `seen` already counted that storage. A view's rows are a slice; its storage
// is what stays in memory while the view is referenced.
function estimateView(view: ColumnView | ColumnTable, seen: Set<object>): RowRetentionEstimate {
  return {
    rows: view.length,
    sampled_rows: 0,
    estimated_serialized_bytes: columnStorageBytes(view, seen),
    estimated_array_reference_bytes: 0,
  }
}

function lapDataViews(data: AnalyzeLapData): ColumnView[] {
  return [data.telemetry, data.motion, data.motionEx, data.statusHistory, data.damageHistory, data.lapProgress]
}

function estimateLapData(data: AnalyzeLapData, seen: Set<object>): RowRetentionEstimate {
  return sumRowEstimates([
    ...lapDataViews(data).map(view => estimateView(view, seen)),
    estimateRows(data.playerPositions),
  ])
}

function storageBytesOf(views: readonly ColumnView[], seen: Set<object>): number {
  return views.reduce((total, view) => total + columnStorageBytes(view, seen), 0)
}

function lapDataRowCount(data: AnalyzeLapData): number {
  return data.telemetry.length + data.motion.length + data.motionEx.length +
    data.statusHistory.length + data.damageHistory.length +
    data.lapProgress.length + data.playerPositions.length
}

function getRendererTelemetryRetentionDiagnostics(): Record<string, unknown> {
  const state = useTelemetryStore.getState()
  // Every column storage is counted once, by the first holder below: the
  // working tables own theirs, and each later holder is charged only for
  // storage nothing earlier keeps alive (older storages a view still pins).
  const seen = new Set<object>()
  const workingCollections = {
    telemetry: estimateView(telTable, seen),
    motion: estimateView(motTable, seen),
    motion_ex: estimateView(motExTable, seen),
    status: estimateView(stsTable, seen),
    damage: estimateView(dmgTable, seen),
    lap_progress: estimateView(lapProgressTable, seen),
  }
  const working = sumRowEstimates(Object.values(workingCollections))

  const liveLapSnapshots = [...new Set(
    [state.livePreviousLapData, state.liveFastestLapData].filter(
      (value): value is AnalyzeLapData => value !== null,
    ),
  )]
  const liveLapSnapshotReferences = liveLapSnapshots.reduce(
    (total, data) => total + lapDataRowCount(data),
    0,
  )
  const liveLapSnapshotBytes = storageBytesOf(liveLapSnapshots.flatMap(lapDataViews), seen)

  const publishedViews = [
    state.telemetry, state.motion, state.motionEx, state.statusHistory, state.damageHistory,
    state.analyzeLapTelemetry, state.analyzeLapMotion, state.analyzeLapMotionEx,
    state.analyzeLapStatusHistory, state.analyzeLapDamageHistory, state.analyzeLapProgress,
  ]
  const publishedViewReferences = publishedViews.reduce((total, view) => total + view.length, 0)
  const publishedViewBytes = storageBytesOf(publishedViews, seen)

  const playbackLapCollections = Object.values(state.playbackLapDataCache).map(data => estimateLapData(data, seen))
  const playbackLapCache = sumRowEstimates(playbackLapCollections)

  const allLapsCachedViews = [...allLapsDriverCache.values(), ...(allLapsSnapshot ? [allLapsSnapshot.views] : [])]
    .flatMap(views => Object.values(views))
  const allLapsCacheBytes = storageBytesOf(allLapsCachedViews, seen)

  const playbackBlocks = speedRpmBlocksVal ?? []
  const blockRowEstimates = playbackBlocks.flatMap(block => [
    estimateRows(Array.isArray(block?.telemetry) ? block.telemetry : []),
    estimateRows(Array.isArray(block?.statusHistory) ? block.statusHistory : []),
  ])
  const playbackBlockRows = sumRowEstimates(blockRowEstimates)
  const playbackBlockMetadata = estimateRows(playbackBlocks.map(block => ({
    lapNum: block?.lapNum,
    startSessionTime: block?.startSessionTime,
    endSessionTime: block?.endSessionTime,
    sector1EndDistanceM: block?.sector1EndDistanceM,
    sector2EndDistanceM: block?.sector2EndDistanceM,
  })))
  const playbackBlockRetention = sumRowEstimates([playbackBlockRows, playbackBlockMetadata])
  const raceEvents = estimateRows(isPlaybackFlag ? playbackEvents : raceEventsArr)
  const lapBoundaries = estimateRows(liveLapBoundaries)
  const currentStateValues = [
    state.timing, state.participants, state.allStatus, state.session,
    state.tyreSets, state.strategy,
  ].filter(value => value !== null)
  const currentState = estimateRows(currentStateValues)
  const charts = getTelemetryChartRetentionDiagnostics()

  const seekDecode = activeSeekDecodeRetention
  const seekDecodedRows = seekDecode
    ? seekDecode.decodedTelemetryRows + seekDecode.decodedMotionRows +
      seekDecode.decodedMotionExRows + seekDecode.decodedStatusRows +
      seekDecode.decodedDamageRows + seekDecode.decodedLapRows
    : 0
  const seekRawBytes = seekDecode
    ? seekDecode.binaryBytes + seekDecode.coldJsonChars * 2
    : 0
  const averageWorkingRowBytes = working.rows > 0
    ? working.estimated_serialized_bytes / working.rows
    : 128
  const seekDecodedBytes = Math.round(
    seekDecodedRows * (averageWorkingRowBytes + 8),
  )

  const estimatedRetainedBytes =
    working.estimated_serialized_bytes + working.estimated_array_reference_bytes +
    playbackLapCache.estimated_serialized_bytes + playbackLapCache.estimated_array_reference_bytes +
    playbackBlockRetention.estimated_serialized_bytes + playbackBlockRetention.estimated_array_reference_bytes +
    raceEvents.estimated_serialized_bytes + raceEvents.estimated_array_reference_bytes +
    lapBoundaries.estimated_serialized_bytes + lapBoundaries.estimated_array_reference_bytes +
    currentState.estimated_serialized_bytes + currentState.estimated_array_reference_bytes +
    liveLapSnapshotBytes + publishedViewBytes + allLapsCacheBytes +
    charts.cpuBytes + charts.gpuTextureBytes + seekRawBytes + seekDecodedBytes

  return {
    sampled_at: new Date().toISOString(),
    mode: isPlaybackFlag ? 'playback' : 'realtime',
    estimated_retained_bytes: estimatedRetainedBytes,
    estimate_basis: 'history columns are their allocated storage (full capacity, every column), each storage counted once by its first holder; ' +
      'other state is sampled JSON size; GPU allocations are exact',
    working_source_buffers: {
      ...working,
      collections: workingCollections,
    },
    // Views share their table's storage; any bytes here are older storages
    // that only these views keep alive.
    published_window_views: {
      arrays: publishedViews.length,
      row_references: publishedViewReferences,
      estimated_reference_bytes: publishedViewBytes,
    },
    playback_lap_cache: {
      laps: playbackLapCollections.length,
      ...playbackLapCache,
    },
    live_lap_snapshots: {
      snapshots: liveLapSnapshots.length,
      row_references: liveLapSnapshotReferences,
      estimated_reference_bytes: liveLapSnapshotBytes,
    },
    all_laps_driver_cache: {
      drivers: allLapsDriverCache.size,
      seek_snapshot: allLapsSnapshot !== null,
      estimated_reference_bytes: allLapsCacheBytes,
    },
    column_storage: {
      storages: countColumnStorages(seen),
      bytes: working.estimated_serialized_bytes + liveLapSnapshotBytes + publishedViewBytes +
        playbackLapCache.estimated_serialized_bytes + allLapsCacheBytes,
    },
    playback_lap_blocks: {
      blocks: playbackBlocks.length,
      estimated_serialized_bytes: playbackBlockRetention.estimated_serialized_bytes,
      estimated_array_reference_bytes: playbackBlockRetention.estimated_array_reference_bytes,
      telemetry_rows: playbackBlockRows.rows,
      metadata: playbackBlockMetadata,
    },
    race_events: raceEvents,
    lap_boundaries: lapBoundaries,
    current_state: currentState,
    chart_buffers: {
      buffer_count: charts.bufferCount,
      rows: charts.rows,
      channels: charts.channels,
      allocated_pages: charts.allocatedPages,
      cpu_bytes: charts.cpuBytes,
      gpu_pages: charts.gpuPageCount,
      gpu_texture_bytes: charts.gpuTextureBytes,
    },
    seek_decode: seekDecode ? {
      active: true,
      binary_bytes: seekDecode.binaryBytes,
      cold_json_chars: seekDecode.coldJsonChars,
      estimated_raw_bytes: seekRawBytes,
      estimated_decoded_bytes: seekDecodedBytes,
      decoded_rows: seekDecodedRows,
      telemetry_rows: seekDecode.decodedTelemetryRows,
      motion_rows: seekDecode.decodedMotionRows,
      motion_ex_rows: seekDecode.decodedMotionExRows,
      status_rows: seekDecode.decodedStatusRows,
      damage_rows: seekDecode.decodedDamageRows,
      lap_rows: seekDecode.decodedLapRows,
    } : { active: false },
  }
}

function markHistoryCoverage(maskValue: unknown, startValue: unknown): void {
  const mask = Number(maskValue) >>> 0
  const start = Number(startValue)
  if (!Number.isFinite(start)) return
  for (const bit of HISTORY_ROW_BITS) {
    if (mask & bit) historyCoverageStart.set(bit, Math.min(historyCoverageStart.get(bit) ?? Infinity, start))
  }
}

function historyRowMaskForV6Type(type: number): number {
  if (type >= 1 && type <= 11) return HISTORY_ROW.telemetry
  if (type === 12 || type === 14) return HISTORY_ROW.damage
  if (type >= 13 && type <= 20) return HISTORY_ROW.status
  if (type === 21) return HISTORY_ROW.motion
  if (type === 22) return HISTORY_ROW.motionEx
  if (type === 24) return HISTORY_ROW.lap
  return 0
}

function historyCovers(bit: number, requiredStart: number): boolean {
  return (historyCoverageStart.get(bit) ?? Infinity) <= requiredStart + 1
}

function invalidateHistoryCoverage(mask: number): void {
  for (const bit of HISTORY_ROW_BITS) {
    if (mask & bit) historyCoverageStart.delete(bit)
  }
}

const RENDERER_DIAGNOSTIC_INTERVAL_MS = 10_000
interface RendererDiagnostics {
  startedAt: number
  jsonBatches: number
  jsonChars: number
  jsonRows: number
  jsonParseErrors: number
  singleRows: number
  binaryBatches: number
  binaryBytes: number
  binaryRows: number
  binaryDecodeErrors: number
  restorePayloads: number
  restoreBinaryBytes: number
  restoreJsonChars: number
  recomputes: number
  rowTypes: Record<string, number>
  rowSources: Record<string, number>
  lastAnyRowAt: number | null
  lastTelemetryAt: number | null
  lastTelemetrySessionTime: number | null
  lastTelemetrySpeedKph: number | null
  lastTelemetryRpm: number | null
}

function freshRendererDiagnostics(): RendererDiagnostics {
  return {
    startedAt: Date.now(),
    jsonBatches: 0, jsonChars: 0, jsonRows: 0, jsonParseErrors: 0, singleRows: 0,
    binaryBatches: 0, binaryBytes: 0, binaryRows: 0, binaryDecodeErrors: 0,
    restorePayloads: 0, restoreBinaryBytes: 0, restoreJsonChars: 0, recomputes: 0,
    rowTypes: {}, rowSources: {}, lastAnyRowAt: null, lastTelemetryAt: null,
    lastTelemetrySessionTime: null, lastTelemetrySpeedKph: null, lastTelemetryRpm: null,
  }
}

const rendererDiagnostics = freshRendererDiagnostics()
const firstSeenRowTypes = new Set<string>()
let warnedRendererNoTelemetry = false
let additionalLoggingEnabled = false
let memoryLogEnabled = false
let rendererDiagnosticTimer: number | null = null
let memoryLogTimer: number | null = null

function incrementDiagnostic(map: Record<string, number>, key: string): void {
  map[key] = (map[key] ?? 0) + 1
}

function rowDiagnosticSummary(msg: GatewayMsg): Record<string, unknown> {
  const row = msg as unknown as Record<string, unknown>
  return {
    type: msg.type,
    sessionTime: typeof row.session_time === 'number' ? row.session_time : null,
    speedKph: typeof row.speed_kph === 'number' ? row.speed_kph : null,
    rpm: typeof row.rpm === 'number' ? row.rpm : null,
    detectedFormat: row.detected_format ?? null,
    activeFormat: row.active_format ?? null,
    override: row.override ?? null,
    playerIndex: row.player_idx ?? null,
    carCount: Array.isArray(row.cars) ? row.cars.length : null,
  }
}

function observeRendererRow(msg: GatewayMsg, source: string): void {
  const now = Date.now()
  rendererDiagnostics.lastAnyRowAt = now
  incrementDiagnostic(rendererDiagnostics.rowTypes, msg.type || '<missing-type>')
  incrementDiagnostic(rendererDiagnostics.rowSources, source)
  if (msg.type === 'telemetry') {
    const telemetry = msg as TelemetryRow
    rendererDiagnostics.lastTelemetryAt = now
    rendererDiagnostics.lastTelemetrySessionTime = telemetry.session_time
    rendererDiagnostics.lastTelemetrySpeedKph = telemetry.speed_kph
    rendererDiagnostics.lastTelemetryRpm = telemetry.rpm
  }
  if (!firstSeenRowTypes.has(msg.type)) {
    firstSeenRowTypes.add(msg.type)
    console.info(`[telemetry-diagnostics][renderer] first ${msg.type} row via ${source}: ${JSON.stringify(rowDiagnosticSummary(msg))}`)
  }
}

function binaryPreview(batch: Uint8Array, limit = 32): string {
  return Array.from(batch.subarray(0, Math.min(limit, batch.byteLength)))
    .map(value => value.toString(16).padStart(2, '0')).join(' ')
}

function logRendererHealth(): void {
  if (!additionalLoggingEnabled) return
  const now = Date.now()
  const state = useTelemetryStore.getState()
  const snapshot = {
    elapsedMs: now - rendererDiagnostics.startedAt,
    document: {
      readyState: document.readyState,
      visibilityState: document.visibilityState,
      hasFocus: document.hasFocus(),
      online: navigator.onLine,
      platform: window.platform,
    },
    bridgeAvailable: {
      telemetry: Boolean(window.telemetryBridge),
      player: Boolean(window.playerBridge),
    },
    counters: {
      ...rendererDiagnostics,
      lastAnyRowAgeMs: rendererDiagnostics.lastAnyRowAt == null ? null : now - rendererDiagnostics.lastAnyRowAt,
      lastTelemetryAgeMs: rendererDiagnostics.lastTelemetryAt == null ? null : now - rendererDiagnostics.lastTelemetryAt,
    },
    workingBuffers: {
      telemetry: telTable.length,
      motion: motTable.length,
      motionEx: motExTable.length,
      status: stsTable.length,
      damage: dmgTable.length,
      lapProgress: lapProgressTable.length,
    },
    publishedStore: {
      telemetry: state.telemetry.length,
      motion: state.motion.length,
      motionEx: state.motionEx.length,
      statusHistory: state.statusHistory.length,
      damageHistory: state.damageHistory.length,
      hasLatest: state.latest !== null,
      hasStatus: state.status !== null,
      hasLap: state.lap !== null,
      hasSession: state.session !== null,
      connected: state.isConnected,
      error: state.error,
      protocol: state.protocolStatus ? {
        override: state.protocolStatus.override,
        detected: state.protocolStatus.detected_format,
        active: state.protocolStatus.active_format,
      } : null,
    },
    selection: {
      seconds: secondsVal,
      allLapsMode,
      finiteWindowBackfillEnabled,
      waitingForAllLapsHistory,
      historyRowMask,
      historyRowMaskHex: `0x${historyRowMask.toString(16).padStart(8, '0')}`,
      requestedHistoryRowMask,
      isPlayback: isPlaybackFlag,
    },
  }
  console.info(`[telemetry-diagnostics][renderer] health: ${JSON.stringify(snapshot)}`)
  if (!warnedRendererNoTelemetry && now - rendererDiagnostics.startedAt >= RENDERER_DIAGNOSTIC_INTERVAL_MS && rendererDiagnostics.lastTelemetryAt === null) {
    warnedRendererNoTelemetry = true
    console.warn(`[telemetry-diagnostics][renderer] No telemetry row has reached the renderer after ${Math.round((now - rendererDiagnostics.startedAt) / 1000)} seconds. Compare preload delivery markers and main/native health snapshots to locate the stopped stage.`)
  }
}

function configureRendererDiagnostics(enabled: boolean): void {
  additionalLoggingEnabled = enabled
  if (rendererDiagnosticTimer !== null) {
    window.clearInterval(rendererDiagnosticTimer)
    rendererDiagnosticTimer = null
  }
  if (!enabled) return
  Object.assign(rendererDiagnostics, freshRendererDiagnostics())
  firstSeenRowTypes.clear()
  warnedRendererNoTelemetry = false
  console.info(`[telemetry-diagnostics][renderer] additional logging enabled: ${JSON.stringify({
    telemetryBridge: Boolean(window.telemetryBridge),
    playerBridge: Boolean(window.playerBridge),
    readyState: document.readyState,
    visibilityState: document.visibilityState,
  })}`)
  rendererDiagnosticTimer = window.setInterval(logRendererHealth, RENDERER_DIAGNOSTIC_INTERVAL_MS)
}

function reportRetention(): void {
  if (!memoryLogEnabled) return
  try {
    window.telemetryBridge.reportRetention(getRendererTelemetryRetentionDiagnostics())
  } catch {
    // Diagnostics must remain invisible to the telemetry hot path.
  }
}

function configureMemoryLog(enabled: boolean): void {
  memoryLogEnabled = enabled
  if (memoryLogTimer !== null) {
    window.clearInterval(memoryLogTimer)
    memoryLogTimer = null
  }
  if (!enabled) return
  reportRetention()
  memoryLogTimer = window.setInterval(reportRetention, 1000)
}

function resetSession(): void {
  // Invalidate a seek payload that is still being cooperatively decoded.
  seekTimelineGeneration++
  allLapsDriverCache.clear()
  allLapsSnapshot = null
  currentPlaybackDriver = null
  tablesFromDriverCache = false
  historyCoverageStart.clear()
  historyV6Types.clear()
  pendingV6HistoryBackfillMask = 0
  setSeekPending(false)
  authoritativeLapStatusStart = -Infinity
  authoritativeLapStatusPrefix = EMPTY.status
  analyzeLapRevisionVal++
  // Clearing replaces each table's storage, so views still held by a chart
  // until React publishes the empty views below keep only their own snapshot.
  for (const table of Object.values(TABLE_OF_FAMILY)) table.clear()
  lapState = null; lapNum = null; lapStartTime = 0; lapTrackingActive = false
  fastestLapTime = Infinity; fastestLapHolder.clear()
  cancelFastestRecovery()
  forgetStoredLaps()
  invalidateWholeLiveLap()
  liveTyreSetsByCar.clear()
  raceEventsArr = []
  speedRpmBlocksVal = null; playbackFastestLapNum = 0
  playbackEvents = []; playbackLapTimes = {}; liveLapTimes = {}
  playbackLapCacheOrder = []
  liveLapBoundaries = []
  allLapsLapBoundaries = []
  currentStintStartTime = -Infinity
  pendingAnalyzeLapReset = false
  waitingForAllLapsHistory = false
  requestedHistoryRowMask = 0
  fuelMaxReceived = -Infinity
  set({
    // Clear every published hot/history view immediately. recompute() normally
    // republishes these from the working buffers, but requirement masks can
    // deliberately skip a family; relying on that pass leaves its last array
    // visible after playback_close.
    telemetry: EMPTY.telemetry, motion: EMPTY.motion, motionEx: EMPTY.motionEx, latest: null,
    statusHistory: EMPTY.status, damageHistory: EMPTY.damage,
    status: null, damage: null, lap: null, timing: null, allStatus: null,
    participants: null, session: null, fastestLapCarIdx: null, driverLapHistory: null, lapMeasures: null,
    tyreSets: null, strategy: null,
    strategyRebuilding: false,
    fastestLapNum: null, speedRpmBlocks: null, raceEvents: [], fuelUpperLimit: null,
    ...EMPTY_ANALYZE_SLICES, analyzeLapStartTime: 0,
    analyzeLapRevision: analyzeLapRevisionVal,
    analyzeDeltaAvailable: false, analyzeTrackLengthM: 0, playbackTnrdVersion: null,
    playbackAnalysisDrivers: [], playbackDriverIndex: null,
    playbackTrackId: null, playbackTrackName: null, playbackSessionType: null,
    playbackLapDataCache: {},
    livePreviousLapData: null,
    liveFastestLapData: null,
    liveSectorSplits: [],
    lapBoundaries: [],
    allLapsLapBoundaries: [],
    currentStintStartTime: -Infinity,
  })
}

interface TyreSample { tyre_compound: number; visual_compound: number; tyre_age_laps: number; session_time: number }

function isNewTyreStint(previous: TyreSample, current: TyreSample): boolean {
  const validCompounds = previous.tyre_compound > 0 && current.tyre_compound > 0
  const compoundChanged = validCompounds && (
    current.tyre_compound !== previous.tyre_compound ||
    current.visual_compound !== previous.visual_compound
  )
  const ageDelta = current.tyre_age_laps - previous.tyre_age_laps
  // A larger age can mean a used set was fitted. Only treat a short-interval
  // jump as a stop; a long gap can legitimately span several completed laps
  // after the renderer was hidden or status streaming was interrupted.
  const usedSetFitted = ageDelta > 1 && current.session_time - previous.session_time < 30
  return compoundChanged || ageDelta < 0 || usedSetFitted
}

function tyreSampleAt(rows: ColumnView<StatusRow>, i: number, out: TyreSample): TyreSample {
  out.tyre_compound = rows.num('tyre_compound', i)
  out.visual_compound = rows.num('visual_compound', i)
  out.tyre_age_laps = rows.num('tyre_age_laps', i)
  out.session_time = rows.time(i)
  return out
}

function findCurrentStintStart(rows: ColumnView<StatusRow>): number {
  if (rows.length === 0) return -Infinity
  let start = rows.time(0)
  let previous = tyreSampleAt(rows, 0, { tyre_compound: 0, visual_compound: 0, tyre_age_laps: 0, session_time: 0 })
  let current: TyreSample = { tyre_compound: 0, visual_compound: 0, tyre_age_laps: 0, session_time: 0 }
  for (let i = 1; i < rows.length; i++) {
    tyreSampleAt(rows, i, current)
    if (isNewTyreStint(previous, current)) start = current.session_time
    const swap = previous; previous = current; current = swap
  }
  return start
}

type LapBoundary = { lapNum: number; sessionTime: number }

// Rebuild the lightweight All/ Stint Laps axis only from requested lap
// history. This deliberately mirrors onLap's garage/attempt handling without
// invoking its snapshot, fastest-lap, or rewind side effects.
function reconstructLapBoundaries(rows: ColumnView<LapRow>): LapBoundary[] {
  const boundaries: LapBoundary[] = []
  const sessionType = useTelemetryStore.getState().session?.session_type
  const timedSession = sessionType != null && sessionType >= 1 && sessionType <= 14
  let trackedLap: number | null = null
  let tracking = false

  const removeLap = (lap: number): void => {
    const index = boundaries.findIndex(boundary => boundary.lapNum === lap)
    if (index !== -1) boundaries.splice(index, 1)
  }
  const addLap = (lapNumber: number, sessionTime: number, currentLapMs: number): void => {
    const start = sessionTime - Math.max(0, currentLapMs) / 1000
    if (!Number.isFinite(start)) return
    removeLap(lapNumber)
    boundaries.push({ lapNum: lapNumber, sessionTime: start })
  }

  for (let i = 0; i < rows.length; i++) {
    const lapNumber = rows.num('lap_num', i)
    const sessionTime = rows.time(i)
    const currentLapMs = rows.num('current_lap_ms', i)
    if (!Number.isFinite(lapNumber) || !Number.isFinite(sessionTime) ||
        !Number.isFinite(currentLapMs)) continue
    const driverStatus = rows.num('driver_status', i)
    const hasDriverStatus = Number.isFinite(driverStatus) && driverStatus >= 0
    const garageAware = timedSession && hasDriverStatus
    if (garageAware && driverStatus !== 1) {
      if (tracking && trackedLap !== null) removeLap(trackedLap)
      trackedLap = null
      tracking = false
      continue
    }
    if (!tracking) {
      trackedLap = lapNumber
      tracking = true
      addLap(lapNumber, sessionTime, currentLapMs)
      continue
    }
    if (trackedLap !== null && lapNumber < trackedLap) continue
    if (lapNumber === trackedLap) continue
    trackedLap = lapNumber
    addLap(lapNumber, sessionTime, currentLapMs)
  }
  return boundaries.sort((a, b) => a.sessionTime - b.sessionTime)
}

function upsertAllLapsBoundary(boundary: LapBoundary): void {
  if (!allLapsMode) return
  allLapsLapBoundaries = [
    ...allLapsLapBoundaries.filter(item => item.lapNum !== boundary.lapNum),
    boundary,
  ].sort((a, b) => a.sessionTime - b.sessionTime)
}

function raceEventIdentity(event: RaceEventMsg): string {
  return JSON.stringify(Object.entries(event).sort(([left], [right]) => left.localeCompare(right)))
}

function isRetirementEvent(event: RaceEventMsg): boolean {
  return event.code === 'RTMT' || (event.code === 'PENA' && event.penalty_type === 16)
}

function mergeRaceEventHistory(history: RaceEventMsg[], trailing: RaceEventMsg[]): RaceEventMsg[] {
  const seen = new Set<string>()
  const retiredCars = new Map<number, number>()
  const merged: RaceEventMsg[] = []
  for (const event of [...history, ...trailing]) {
    if (isRetirementEvent(event) && event.car_idx != null) {
      const previousIndex = retiredCars.get(event.car_idx)
      if (previousIndex !== undefined) {
        // PENA 16 carries the retirement reason. Let it enrich an earlier
        // plain RTMT without creating a second event for the same car.
        if (merged[previousIndex].code === 'RTMT' && event.code === 'PENA') {
          seen.delete(raceEventIdentity(merged[previousIndex]))
          merged[previousIndex] = event
          seen.add(raceEventIdentity(event))
        }
        continue
      }
      retiredCars.set(event.car_idx, merged.length)
    }
    const identity = raceEventIdentity(event)
    if (seen.has(identity)) continue
    seen.add(identity)
    merged.push(event)
  }
  merged.sort((left, right) => (left.session_time ?? 0) - (right.session_time ?? 0))
  return merged.length > MAX_RACE_EVENTS ? merged.slice(-MAX_RACE_EVENTS) : merged
}

function liveLapData(
  boundary: { lapNum: number; sessionTime: number } | undefined,
  endSessionTime: number,
): AnalyzeLapData | null {
  if (!boundary || endSessionTime < boundary.sessionTime) return null
  const range = <T extends { session_time: number }>(table: ColumnTable<T>): ColumnView<T> => table.frozen(
    table.lowerBound(boundary.sessionTime, true),
    table.lowerBound(endSessionTime, false),
  )
  return {
    lapNum: boundary.lapNum,
    startSessionTime: boundary.sessionTime,
    endSessionTime,
    telemetry: range(telTable),
    motion: range(motTable),
    motionEx: range(motExTable),
    statusHistory: range(stsTable),
    damageHistory: range(dmgTable),
    lapProgress: range(lapProgressTable),
    playerPositions: [],
  }
}

// Fastest and Previous are immutable lap snapshots in Zustand, so the mutable
// ingest buffers only need the current lap and two completed predecessors. The
// extra predecessor is the rewind cushion: after a short rewind crosses one lap
// boundary it becomes Previous without decoding N-3.
function trimLiveWorkingSet(): void {
  if (isPlaybackFlag || allLapsMode || liveLapBoundaries.length < 3) return
  const cutoff = liveLapBoundaries[liveLapBoundaries.length - 3].sessionTime
  telTable.trimBefore(cutoff)
  motTable.trimBefore(cutoff)
  motExTable.trimBefore(cutoff)
  lapProgressTable.trimBefore(cutoff)
  // State histories need the immediately preceding value so a lap/window that
  // starts between sparse packets can reconstruct its initial state.
  stsTable.trimBefore(cutoff, true)
  dmgTable.trimBefore(cutoff, true)
  if (liveLapBoundaries.length > 3) {
    liveLapBoundaries = liveLapBoundaries.slice(-3)
    set({ lapBoundaries: liveLapBoundaries })
  }
  invalidateHistoryCoverage(historyRowMask)
}

// Playback All Laps backfills install the complete requested prefix in the
// renderer working buffers. Leaving the mode must release that prefix without
// waiting for a seek: retain only the union required by the remaining finite
// time-window and current/comparison-lap views.
function trimPlaybackWorkingSet(): void {
  if (!isPlaybackFlag || allLapsMode) return
  const latestSessionTime = Math.max(
    ...Object.values(TABLE_OF_FAMILY).map(table => table.lastTime() ?? -Infinity),
  )
  if (!Number.isFinite(latestSessionTime)) return

  const finiteWindowStart = finiteWindowBackfillEnabled && Number.isFinite(secondsVal) && secondsVal > 0
    ? latestSessionTime - secondsVal
    : Infinity
  const currentLapStart = analyzeLapEnabled && lapTrackingActive ? lapStartTime : Infinity
  const cutoff = Math.min(finiteWindowStart, currentLapStart)
  if (!Number.isFinite(cutoff)) return

  telTable.trimBefore(cutoff)
  motTable.trimBefore(cutoff)
  motExTable.trimBefore(cutoff)
  lapProgressTable.trimBefore(cutoff)
  stsTable.trimBefore(cutoff, true)
  dmgTable.trimBefore(cutoff, true)
  invalidateHistoryCoverage(historyRowMask)
}

function applyLiveRewind(target: number): void {
  if (isPlaybackFlag || !Number.isFinite(target) || target < 0) return
  const before = useTelemetryStore.getState()
  const previousLapNum = liveLapBoundaries[liveLapBoundaries.length - 2]?.lapNum
  const oldCurrentLapNum = lapNum

  invalidateWholeLiveLap()
  for (const table of Object.values(TABLE_OF_FAMILY)) table.truncateAt(target)
  raceEventsArr = raceEventsArr.filter(e => e.session_time == null || e.session_time <= target)
  liveLapBoundaries = liveLapBoundaries.filter(boundary => boundary.sessionTime <= target)
  allLapsLapBoundaries = allLapsLapBoundaries.filter(boundary => boundary.sessionTime <= target)
  if (allLapsMode && allLapsLapBoundaries.length > 0) {
    liveLapBoundaries = allLapsLapBoundaries.slice(-3)
  }

  const currentIndex = liveLapBoundaries.length - 1
  const currentBoundary = liveLapBoundaries[currentIndex]
  const previousBoundary = liveLapBoundaries[currentIndex - 1]
  lapNum = currentBoundary?.lapNum ?? null
  lapStartTime = currentBoundary?.sessionTime ?? target
  const lastLap = lapProgressTable.last() ?? undefined
  lapState = lastLap ?? null
  const sessionType = useTelemetryStore.getState().session?.session_type
  const garageAware = sessionType != null && sessionType >= 1 && sessionType <= 14 &&
    lastLap?.driver_status != null && lastLap.driver_status >= 0
  lapTrackingActive = !garageAware || lastLap?.driver_status === 1
  if (!lapTrackingActive) lapNum = null

  const survivingTimes: Record<number, number> = {}
  for (let i = 0; i + 1 < liveLapBoundaries.length; i++) {
    const n = liveLapBoundaries[i].lapNum
    if (liveLapTimes[n] != null) survivingTimes[n] = liveLapTimes[n]
  }
  liveLapTimes = survivingTimes
  // A flashback only invalidates Fastest when it was Previous and we crossed
  // back into that lap. Older fastest snapshots must survive buffer trimming.
  const invalidatesFastest = before.liveFastestLapData !== null &&
    before.liveFastestLapData.lapNum === previousLapNum &&
    oldCurrentLapNum !== null && currentBoundary !== undefined &&
    currentBoundary.lapNum < oldCurrentLapNum
  if (invalidatesFastest) fastestLapTime = Infinity

  const previousData = liveLapData(previousBoundary, currentBoundary?.sessionTime ?? target)
  currentStintStartTime = findCurrentStintStart(stsTable.frozen())
  analyzeLapRevisionVal++
  pendingAnalyzeLapReset = false

  set({
    lap: lapState,
    status: stsTable.last(),
    damage: dmgTable.last(),
    lapBoundaries: liveLapBoundaries,
    allLapsLapBoundaries,
    livePreviousLapData: previousData,
    ...(invalidatesFastest ? { liveFastestLapData: null, fastestLapNum: null } : {}),
    lapTimesByNum: liveLapTimes,
    raceEvents: raceEventsArr,
    currentStintStartTime,
    analyzeLapRevision: analyzeLapRevisionVal,
  })
  // Supersede an in-flight native result after any further flashback.
  if (invalidatesFastest || fastestRecoveryPending) {
    scheduleFastestRecovery()
  }
  forgetStoredLaps()
  requestStoredLiveLaps()
}

// Fill in any sector boundary not yet known for this session from a completed
// lap. Known boundaries are never replaced, so the chart axis stays put.
function learnLiveSectorSplits(completed: AnalyzeLapData): void {
  const known = useTelemetryStore.getState().liveSectorSplits
  if (known.length >= 2) return
  const learned = findSectorSplits(completed)
  const merged = [...known]
  for (const split of learned) {
    if (!merged.some(existing => existing.afterSector === split.afterSector)) merged.push(split)
  }
  if (merged.length === known.length) return
  merged.sort((a, b) => a.afterSector - b.afterSector)
  set({ liveSectorSplits: merged })
}

// The old useEffect([lap]): on a lap-number change, snapshot the completed lap
// and update live lap times / fastest lap. Runs in the 'lap' handler now.
function onLap(lap: LapRow): void {
  if (Number.isFinite(lap.lap_distance_m)) appendRow(lapProgressTable, lap, MAX_ROWS)
  const priorLapRow = lapState
  lapState = lap
  set({ lap })
  const packetLapStart = lap.session_time - Math.max(0, lap.current_lap_ms) / 1000
  const sessionType = useTelemetryStore.getState().session?.session_type
  const timedSession = sessionType != null && sessionType >= 1 && sessionType <= 14
  const hasDriverStatus = lap.driver_status != null && lap.driver_status >= 0
  const garageAware = timedSession && hasDriverStatus

  if (garageAware && lap.driver_status !== 1) {
    liveLapWholeMask = 0
    if (lapTrackingActive) {
      liveLapBoundaries = liveLapBoundaries.filter(boundary => boundary.lapNum !== lapNum)
      if (allLapsMode && lapNum !== null) {
        allLapsLapBoundaries = allLapsLapBoundaries.filter(boundary => boundary.lapNum !== lapNum)
      }
      lapNum = null
      lapStartTime = lap.session_time
      lapTrackingActive = false
      pendingAnalyzeLapReset = false
      analyzeLapRevisionVal++
      set({
        lapBoundaries: liveLapBoundaries,
        allLapsLapBoundaries,
        ...EMPTY_ANALYZE_SLICES,
        analyzeLapStartTime: lapStartTime,
        analyzeLapRevision: analyzeLapRevisionVal,
      })
    }
    return
  }

  if (garageAware && !lapTrackingActive) {
    liveLapWholeMask = 0
    lapNum = lap.lap_num
    lapStartTime = packetLapStart
    lapTrackingActive = true
    liveLapBoundaries = [
      ...liveLapBoundaries.filter(boundary => boundary.lapNum !== lap.lap_num),
      { lapNum: lap.lap_num, sessionTime: packetLapStart },
    ].sort((a, b) => a.sessionTime - b.sessionTime)
    upsertAllLapsBoundary({ lapNum: lap.lap_num, sessionTime: packetLapStart })
    analyzeLapRevisionVal++
    pendingAnalyzeLapReset = true
    set({
      lapBoundaries: liveLapBoundaries,
      allLapsLapBoundaries,
      ...EMPTY_ANALYZE_SLICES,
      analyzeLapStartTime: lapStartTime,
      analyzeLapRevision: analyzeLapRevisionVal,
    })
    return
  }

  const prevLapNum = lapNum
  // A replay opened without FLBK can emit one stale lap snapshot after the
  // timeline has already advanced. Explicit rewind handling lowers lapNum
  // before packets resume; an otherwise decreasing number is just stale and
  // must not create a backwards chart boundary.
  if (prevLapNum !== null && lap.lap_num < prevLapNum) return
  lapNum = lap.lap_num
  lapTrackingActive = true

  if (prevLapNum === null) {
    // Joined part-way through this lap.
    liveLapWholeMask = 0
    lapStartTime = packetLapStart
    liveLapBoundaries = [{ lapNum: lap.lap_num, sessionTime: packetLapStart }]
    upsertAllLapsBoundary(liveLapBoundaries[0])
    set({ lapBoundaries: liveLapBoundaries, allLapsLapBoundaries })
    // Initial lap metadata (including metadata re-emitted after a playback
    // backfill) establishes the lap origin; it is not a chart reset boundary.
    // Recording load/seek/session reset already publish an explicit revision.
    return
  }
  if (lap.lap_num === prevLapNum) return

  // The lap just completed, and whether the new one was seen from its start.
  const completedWholeMask = liveLapWholeMask
  const sawLapStart = !isPlaybackFlag && priorLapRow !== null && lap.lap_num === prevLapNum + 1 &&
    lap.session_time - priorLapRow.session_time < WHOLE_LAP_MAX_ROW_GAP_S
  liveLapWholeMask = sawLapStart ? historyRowMask & CHART_FAMILY_MASK : 0

  liveLapBoundaries = [
    ...liveLapBoundaries.filter(boundary => boundary.lapNum !== lap.lap_num),
    { lapNum: lap.lap_num, sessionTime: packetLapStart },
  ].sort((a, b) => a.sessionTime - b.sessionTime)
  upsertAllLapsBoundary({ lapNum: lap.lap_num, sessionTime: packetLapStart })
  set({ lapBoundaries: liveLapBoundaries, allLapsLapBoundaries })

  let completedLapData: AnalyzeLapData | null = null
  if (!isPlaybackFlag) {
    const completed = useTelemetryStore.getState()
    // Published lap slices are frozen column views, so the snapshot can hold
    // them directly; later appends and trims never rewrite their rows.
    completedLapData = {
      lapNum: prevLapNum,
      startSessionTime: lapStartTime,
      endSessionTime: packetLapStart,
      telemetry: completed.analyzeLapTelemetry,
      motion: completed.analyzeLapMotion,
      motionEx: completed.analyzeLapMotionEx,
      statusHistory: completed.analyzeLapStatusHistory,
      damageHistory: completed.analyzeLapDamageHistory,
      lapProgress: completed.analyzeLapProgress,
      playerPositions: [],
    }
    set({ livePreviousLapData: completedLapData })
    learnLiveSectorSplits(completedLapData)
  }

  analyzeLapRevisionVal++
  pendingAnalyzeLapReset = true

  // Playback has an authoritative session-wide fastest lap from its index.
  // Never let whichever lap happens to cross a boundary after a seek replace it.
  if (!isPlaybackFlag && completedLapData) {
    const lapTimeMs = lap.last_lap_ms
    // last_lap_ms is the lap just before this one. That is prevLapNum unless
    // laps passed while the window was hidden.
    const completedLapNum = lap.lap_num - 1
    if (lapTimeMs > 0 && lapTimeMs < 300_000 && completedLapNum > 0) {
      if (liveLapTimes[completedLapNum] !== lapTimeMs) liveLapTimes = { ...liveLapTimes, [completedLapNum]: lapTimeMs }
    }
    if (lapTimeMs > 0 && lapTimeMs < 300_000 && lapTimeMs < fastestLapTime &&
        completedLapData.telemetry.length > 0 && completedLapData.lapProgress.length > 0) {
      fastestLapTime = lapTimeMs
      cancelFastestRecovery()
      set({ fastestLapNum: prevLapNum, liveFastestLapData: completedLapData })
    }
    // The snapshots above are what this window happened to receive. A lap
    // received whole is cut again from the tables once its last rows are in;
    // any other is replaced by the store's copy.
    if (completedWholeMask !== 0)
      scheduleWholeLapSnapshot(prevLapNum, lapStartTime, packetLapStart, completedWholeMask)
    requestStoredLiveLaps()
  }
  lapStartTime = packetLapStart
  trimLiveWorkingSet()
}

// Live Previous and Fastest come from the engine's V6 store, which holds every
// lap whole however the window was shown; committed laps are decompressed from
// their chunks there. The renderer's own snapshot of a lap only stands in until
// the store's arrives. Snapshots that came from the store, and the laps asked
// for but not yet answered (with when), so a chart that keeps rendering asks
// once and a lost answer is asked for again.
const storedLapSnapshots = new WeakSet<AnalyzeLapData>()
const pendingStoredLaps = new Map<number, number>()
const STORED_LAP_RETRY_MS = 3000
let nextStoredLapRequest = 0

function forgetStoredLaps(): void {
  pendingStoredLaps.clear()
}

// A lap this window received whole needs no copy from the store: its snapshot
// is a view of the tables, sharing their chunks. A lap is whole for a family
// when that family was wanted from the lap's first row to its last and no row
// was dropped on the way (the window hidden, a rewind, a restore, a session
// change). Anything less is asked of the store as before.
const CHART_FAMILY_MASK = HISTORY_ROW.telemetry | HISTORY_ROW.status | HISTORY_ROW.damage |
  HISTORY_ROW.lap | HISTORY_ROW.motion | HISTORY_ROW.motionEx
// Lap rows further apart than this mean rows were missed between them.
const WHOLE_LAP_MAX_ROW_GAP_S = 1
// Rows of a lap's last moments can arrive just after the lap row that ends it
// (they travel on another channel), so the snapshot is cut once they are in.
const WHOLE_LAP_SETTLE_MS = 1000
// The families received whole for the current live lap so far.
let liveLapWholeMask = 0
let liveLapWholeGeneration = 0
// Snapshots cut from the tables, with the families they hold whole.
const wholeLapSnapshots = new WeakMap<AnalyzeLapData, number>()
let pendingWholeLap: { lapNum: number; mask: number; timer: ReturnType<typeof setTimeout> } | null = null

function invalidateWholeLiveLap(): void {
  liveLapWholeMask = 0
  liveLapWholeGeneration++
  if (pendingWholeLap) clearTimeout(pendingWholeLap.timer)
  pendingWholeLap = null
}

// Whether `mask` covers every family the charts want now. Without lap rows a
// lap has no distance axis or sector splits, so it is never taken as whole.
function coversWantedFamilies(mask: number): boolean {
  const wanted = historyRowMask & CHART_FAMILY_MASK
  return (mask & HISTORY_ROW.lap) !== 0 && (wanted & ~mask) === 0
}

// The lap's rows as views of the tables. Status and damage keep the row before
// the lap, as the published lap slices do, so the lap starts from a known state.
function wholeLapData(lapNumber: number, start: number, end: number): AnalyzeLapData {
  const range = <T extends { session_time: number }>(table: ColumnTable<T>, withPredecessor = false): ColumnView<T> => {
    const first = table.lowerBound(start, true)
    return table.frozen(withPredecessor ? Math.max(0, first - 1) : first, table.lowerBound(end, false))
  }
  return {
    lapNum: lapNumber,
    startSessionTime: start,
    endSessionTime: end,
    telemetry: range(telTable),
    motion: range(motTable),
    motionEx: range(motExTable),
    statusHistory: range(stsTable, true),
    damageHistory: range(dmgTable, true),
    lapProgress: range(lapProgressTable),
    playerPositions: [],
  }
}

function scheduleWholeLapSnapshot(lapNumber: number, start: number, end: number, mask: number): void {
  if (pendingWholeLap) clearTimeout(pendingWholeLap.timer)
  const generation = liveLapWholeGeneration
  const pending = {
    lapNum: lapNumber,
    mask,
    timer: setTimeout(() => {
      if (pendingWholeLap !== pending) return
      pendingWholeLap = null
      const data = !isPlaybackFlag && generation === liveLapWholeGeneration && pending.mask !== 0
        ? wholeLapData(lapNumber, start, end)
        : null
      if (data && data.lapProgress.length > 0) {
        wholeLapSnapshots.set(data, pending.mask)
        const state = useTelemetryStore.getState()
        const current = state.lap?.lap_num ?? null
        const update: Partial<TelemetryStoreState> = {}
        if (current !== null && lapNumber === current - 1) update.livePreviousLapData = data
        const fastest = state.liveFastestLapData
        if (state.fastestLapNum === lapNumber && fastest?.lapNum === lapNumber && !storedLapSnapshots.has(fastest))
          update.liveFastestLapData = data
        if (update.livePreviousLapData || update.liveFastestLapData) set(update)
      }
      // Whatever the snapshot does not cover is still read from the store.
      requestStoredLiveLaps()
    }, WHOLE_LAP_SETTLE_MS),
  }
  pendingWholeLap = pending
}

export function requestStoredLiveLaps(): void {
  if (isPlaybackFlag) return
  const state = useTelemetryStore.getState()
  const current = state.lap?.lap_num ?? null
  const wanted: Array<[number | null, AnalyzeLapData | null]> = [
    [current !== null && current > 1 ? current - 1 : null, state.livePreviousLapData],
    [state.fastestLapNum, state.liveFastestLapData],
  ]
  const now = Date.now()
  for (const [wantedLap, held] of wanted) {
    if (wantedLap === null || wantedLap <= 0) continue
    if (held && held.lapNum === wantedLap && storedLapSnapshots.has(held)) continue
    // Held whole from the tables, or about to be.
    const heldWhole = held && held.lapNum === wantedLap ? wholeLapSnapshots.get(held) : undefined
    if (heldWhole !== undefined && coversWantedFamilies(heldWhole)) continue
    if (pendingWholeLap?.lapNum === wantedLap && coversWantedFamilies(pendingWholeLap.mask)) continue
    const askedAt = pendingStoredLaps.get(wantedLap)
    if (askedAt !== undefined && now - askedAt < STORED_LAP_RETRY_MS) continue
    pendingStoredLaps.set(wantedLap, now)
    window.playerBridge.getLiveLap(++nextStoredLapRequest, wantedLap)
  }
}

// A lap from the engine's live V6 store: the same column blocks a V6
// recording's seek delivers. Null when it holds no telemetry or lap progress.
async function decodeStoredLap(msg: LiveFastestLapDataMsg | LiveLapDataMsg,
                               keepGoing: () => boolean): Promise<AnalyzeLapData | null> {
  const bytes = msg.history
  if (!isV6HistoryPayload(bytes)) return null
  const decoded = await decodeV6History(bytes, async () => {
    await yieldToMainThread()
    return keepGoing()
  })
  if (!decoded) return null
  const view = <T extends { session_time: number }>(family: HistoryFamily): ColumnView<T> =>
    (decoded.tables[family]?.frozen() as ColumnView<T> | undefined) ?? emptyView<T>(family)
  const data: AnalyzeLapData = {
    lapNum: msg.lapNum, startSessionTime: msg.startSessionTime,
    endSessionTime: msg.endSessionTime,
    telemetry: view<TelemetryRow>('telemetry'), motion: view<MotionRow>('motion'),
    motionEx: view<MotionExRow>('motion_ex'), statusHistory: view<StatusRow>('status'),
    damageHistory: view<DamageRow>('damage'), lapProgress: view<LapProgressPoint>('lap'),
    ...msg.progressMap ? { progressMap: msg.progressMap } : {},
    playerPositions: [],
  }
  if (!data.telemetry.length || !data.lapProgress.length) return null
  storedLapSnapshots.add(data)
  return data
}

// The engine's fastest completed lap, asked for when the renderer has none.
async function installLiveFastestLap(msg: LiveFastestLapDataMsg): Promise<void> {
  const data = await decodeStoredLap(msg, () => msg.requestId === fastestRecoveryGeneration)
  // A newer request, or a lap completed meanwhile that set its own data, wins.
  if (!data || isPlaybackFlag || msg.requestId !== fastestRecoveryGeneration ||
      useTelemetryStore.getState().liveFastestLapData) return
  fastestLapTime = msg.lapTimeMs
  cancelFastestRecovery()
  set({ liveFastestLapData: data, fastestLapNum: data.lapNum })
}

// A lap asked for by requestStoredLiveLaps(): it replaces whichever of
// Previous and Fastest it still is.
async function installStoredLiveLap(msg: LiveLapDataMsg): Promise<void> {
  const data = await decodeStoredLap(msg, () => !isPlaybackFlag)
  pendingStoredLaps.delete(msg.lapNum)
  if (!data || isPlaybackFlag) return
  const state = useTelemetryStore.getState()
  const current = state.lap?.lap_num ?? null
  const update: Partial<TelemetryStoreState> = {}
  if (current !== null && data.lapNum === current - 1) {
    update.livePreviousLapData = data
    learnLiveSectorSplits(data)
  }
  if (data.lapNum === state.fastestLapNum) update.liveFastestLapData = data
  if (update.livePreviousLapData || update.liveFastestLapData) set(update)
}

function handleMsg(msg: GatewayMsg): void {
  switch (msg.type) {
    case 'playback_loaded': {
      set({
        playbackTrackId: msg.ok ? msg.header?.track_id ?? null : null,
        playbackTrackName: msg.ok ? msg.header?.track_name ?? null : null,
        playbackSessionType: msg.ok ? msg.header?.session_type ?? null : null,
      })
      break
    }
    case 'playback_close': {
      isPlaybackFlag = false
      resetSession()
      break
    }
    case 'telemetry': {
      const lastTime = telTable.lastTime()
      if (lastTime !== undefined && msg.session_time < lastTime && !isPlaybackFlag) {
        // Playback can deliver a slightly older hot row around a seek/backfill
        // boundary. appendRow reconciles the renderer history below, but this
        // must not clear the Analyze GPU buffers. Explicit seek flushes carry
        // the revision that identifies a real timeline reset.
        applyLiveRewind(msg.session_time)
      }
      appendPlaybackPatch(telTable, msg as TelemetryRow, MAX_ROWS)
      if (isPlaybackFlag && !(historyRowMask & HISTORY_ROW.telemetry)) telTable.keepLastOnly()
      break
    }
    case 'motion': {
      appendPlaybackPatch(motTable, msg as MotionRow, MAX_ROWS)
      break
    }
    case 'motion_ex': {
      appendPlaybackPatch(motExTable, msg as MotionExRow, MAX_ROWS)
      break
    }
    case 'status': {
      const previous = stsTable.last() ?? undefined
      const merged = mergePlaybackPatch(previous, msg as StatusRow)
      const next: Partial<TelemetryStoreState> = { status: merged }
      const previousStintStartTime = currentStintStartTime
      // A row older than the held tail is not necessarily a new timeline. After
      // a playback seek the engine's per-type panel rows (JSON, %.9g) routinely
      // land a hair before the flush's float32 tail, and resetting the stint to
      // that row made Stint Laps start at the seek point. Re-derive the stint
      // from the reconciled table instead.
      const regressed = previous !== undefined && merged.session_time < previous.session_time
      if (!previous) {
        currentStintStartTime = merged.session_time
      } else if (!regressed && isNewTyreStint(previous, merged)) {
        currentStintStartTime = merged.session_time
      }
      if (!isPlaybackFlag && Number.isFinite(msg.fuel_kg) && msg.fuel_kg >= 0 && msg.fuel_kg > fuelMaxReceived) {
        fuelMaxReceived = msg.fuel_kg
        // Keep exactly one kilogram of breathing room above the highest value
        // received in this live session.
        next.fuelUpperLimit = fuelMaxReceived + 1
      }
      appendPlaybackPatch(stsTable, msg as StatusRow, MAX_ROWS)
      if (regressed) currentStintStartTime = findCurrentStintStart(stsTable.frozen())
      if (previousStintStartTime !== currentStintStartTime) next.currentStintStartTime = currentStintStartTime
      set(next)
      if (isPlaybackFlag && !(historyRowMask & HISTORY_ROW.status)) stsTable.keepLastOnly()
      break
    }
    case 'damage': {
      const previous = dmgTable.last() ?? undefined
      const merged = mergePlaybackPatch(previous, msg as DamageRow)
      set({ damage: merged })
      appendPlaybackPatch(dmgTable, msg as DamageRow, MAX_ROWS)
      if (isPlaybackFlag && !(historyRowMask & HISTORY_ROW.damage)) dmgTable.keepLastOnly()
      break
    }
    case 'lap': {
      const previous = useTelemetryStore.getState().lap
      onLap((isPlaybackFlag && previous ? { ...previous, ...msg } : msg) as unknown as LapRow)
      break
    }
    case 'timing': {
      set(state => ({ timing: mergeCarPatches(state.timing, msg as TimingMsg) as TimingMsg }))
      // The player's Tyre Sets packet may have arrived before the player index.
      const { timing, tyreSets } = useTelemetryStore.getState()
      if (!isPlaybackFlag && timing) {
        const playerSets = liveTyreSetsByCar.get(timing.player_idx)
        if (playerSets && playerSets !== tyreSets) set({ tyreSets: playerSets })
      }
      break
    }
    case 'participants': {
      const incoming = msg as ParticipantsMsg
      const previous = useTelemetryStore.getState().participants
      if (!previous) {
        set({ participants: incoming })
        break
      }
      // Participant packets can briefly report fewer active slots while timing
      // still references the established grid. Retain known identities by car
      // index and apply incoming changes instead of replacing the whole roster.
      const drivers = new Map(previous.drivers.map(driver => [driver.idx, driver]))
      for (const driver of incoming.drivers) drivers.set(driver.idx, driver)
      set({ participants: {
        ...previous,
        ...incoming,
        drivers: [...drivers.values()].sort((left, right) => left.idx - right.idx),
      } })
      break
    }
    case 'all_status':   set(state => ({ allStatus: mergeCarPatches(state.allStatus, msg as AllStatusMsg) as AllStatusMsg })); break
    case 'driver_lap_history': set({ driverLapHistory: msg as DriverLapHistory }); break
    case 'lap_measures': set({ lapMeasures: msg as LapMeasuresMsg }); break
    case 'fastest_lap':
      set({ fastestLapCarIdx: fastestLapHolder.fastestLap(msg as FastestLapMsg) })
      break
    case 'session_history_fastest': {
      const holder = fastestLapHolder.sessionHistory(msg as SessionHistoryFastestMsg)
      if (holder !== undefined && useTelemetryStore.getState().fastestLapCarIdx !== holder) set({ fastestLapCarIdx: holder })
      break
    }
    case 'tyre_sets': {
      // Playback already projects only the selected driver's sets, and older
      // rows without car_idx were filtered to the player natively.
      if (isPlaybackFlag || msg.car_idx == null) {
        set({ tyreSets: msg })
        break
      }
      liveTyreSetsByCar.set(msg.car_idx, msg)
      if (msg.car_idx === useTelemetryStore.getState().timing?.player_idx) set({ tyreSets: msg })
      break
    }
    // The seek gate drops Strategy rows until the seek installs, and the engine
    // withholds tick snapshots until its rebuild commits, so the first one
    // after a seek is the rebuilt result.
    case 'strategy':     set({ strategy: msg as StrategySnapshotMsg, strategyRebuilding: false }); break
    case 'race_event': {
      if ((msg as RaceEventMsg).code === 'FLBK') {
        const target = Number((msg as RaceEventMsg).flashback_session_time)
        if (Number.isFinite(target) && target >= 0) applyLiveRewind(target)
      }
      const raceEvent = msg as RaceEventMsg
      if (isRetirementEvent(raceEvent) && raceEvent.car_idx != null) {
        const priorRetirement = raceEventsArr.findIndex(event =>
          isRetirementEvent(event) && event.car_idx === raceEvent.car_idx)
        if (priorRetirement !== -1) {
          if (raceEventsArr[priorRetirement].code === 'RTMT' && raceEvent.code === 'PENA') {
            raceEventsArr = [
              ...raceEventsArr.slice(0, priorRetirement),
              ...raceEventsArr.slice(priorRetirement + 1),
              raceEvent,
            ]
          }
          break
        }
      }
      for (const cb of raceEventListeners) cb(raceEvent)
      raceEventsArr = [...raceEventsArr, raceEvent]
      if (raceEventsArr.length > MAX_RACE_EVENTS) raceEventsArr = raceEventsArr.slice(-MAX_RACE_EVENTS)
      if (raceEvent.code === 'SEND' && !isPlaybackFlag) {
        resetSession()
      }
      break
    }
    case 'session':
      set({
        session: msg,
        ...(!isPlaybackFlag && Number.isFinite(msg.track_length_m) && msg.track_length_m > 0
          ? { analyzeTrackLengthM: msg.track_length_m }
          : {}),
      })
      break
    case 'protocol_status': set({ protocolStatus: msg }); break
    case 'protocol_warning': {
      const pw = msg as ProtocolWarningMsg
      set({ protocolWarning: (pw.detected_format === null || pw.detected_format === undefined) ? null : pw })
      break
    }
    case 'live_fastest_lap_data': {
      if (isPlaybackFlag || msg.requestId !== fastestRecoveryGeneration ||
          useTelemetryStore.getState().liveFastestLapData) break
      void installLiveFastestLap(msg).catch(error => {
        console.error('Failed to decode the live fastest lap:', error)
      })
      break
    }
    case 'live_lap_data': {
      if (isPlaybackFlag) break
      void installStoredLiveLap(msg).catch(error => {
        pendingStoredLaps.delete(msg.lapNum)
        console.error('Failed to decode a live lap:', error)
      })
      break
    }
    case 'playback_lap_data': {
      const payload = msg as PlaybackLapDataMsg
      const lapData: AnalyzeLapData = {
        lapNum: payload.lapNum,
        startSessionTime: payload.startSessionTime,
        endSessionTime: payload.endSessionTime,
        telemetry: viewOfRows<TelemetryRow>('telemetry', payload.telemetry ?? [], isPlaybackFlag),
        motion: viewOfRows<MotionRow>('motion', payload.motionHistory ?? [], isPlaybackFlag),
        motionEx: viewOfRows<MotionExRow>('motion_ex', payload.motionExHistory ?? [], isPlaybackFlag),
        statusHistory: viewOfRows<StatusRow>('status', payload.statusHistory ?? [], isPlaybackFlag),
        damageHistory: viewOfRows<DamageRow>('damage', payload.damageHistory ?? [], isPlaybackFlag),
        lapProgress: viewOfRows<LapProgressPoint>('lap', payload.lapProgress ?? [], false),
        ...payload.progressMap ? { progressMap: payload.progressMap } : {},
        playerPositions: payload.playerPositions ?? [],
        rowTypeMask: payload.rowTypeMask ?? 0xFFFFFFFF,
      }
      playbackLapCacheOrder = [...playbackLapCacheOrder.filter(lapNum => lapNum !== lapData.lapNum), lapData.lapNum]
      set(state => {
        const prior = state.playbackLapDataCache[lapData.lapNum]
        const cache = {
          ...state.playbackLapDataCache,
          [lapData.lapNum]: prior ? mergeAnalyzeLapData(prior, lapData) : lapData,
        }
        while (playbackLapCacheOrder.length > MAX_ANALYZE_LAP_CACHE) {
          const evicted = playbackLapCacheOrder.shift()
          if (evicted !== undefined) delete cache[evicted]
        }
        return { playbackLapDataCache: cache }
      })
      break
    }
    case 'playback_seek_flush_bin': {
      void processPlaybackSeekFlush(msg).catch(error => {
        console.error('Failed to decode playback seek flush:', error)
        waitingForAllLapsHistory = false
        if (msg.authoritativeSeek !== false) setSeekPending(false)
        recompute(DirtySlice.All)
        const requestId = Number(msg.requestId)
        if (Number.isFinite(requestId) && requestId > 0)
          window.playerBridge.seekInstalled(requestId)
      })
      break
    }
    case 'playback_seek_flush_failed':
      waitingForAllLapsHistory = false
      setSeekPending(false)
      // A failed seek queues no Strategy rebuild; keep the previous snapshot.
      set({ strategyRebuilding: false })
      requestedHistoryRowMask = 0
      break
    case 'playback_lap_blocks': {
      cancelFastestRecovery()
      isPlaybackFlag = true
      analyzeLapRevisionVal++
      const data = msg
      const nextDriver = typeof data.playbackDriverIndex === 'number' && Number.isFinite(data.playbackDriverIndex)
        ? data.playbackDriverIndex : null
      const driverChanged = nextDriver !== currentPlaybackDriver
      if (driverChanged && currentPlaybackDriver !== null && allLapsSnapshot?.driver === currentPlaybackDriver)
        rememberDriverHistory(currentPlaybackDriver, allLapsSnapshot.views)
      allLapsSnapshot = null
      currentPlaybackDriver = nextDriver
      tablesFromDriverCache = false
      fuelMaxReceived = -Infinity
      playbackLapCacheOrder = []
      historyCoverageStart.clear()
      historyV6Types.clear()
      pendingV6HistoryBackfillMask = 0
      requestedHistoryRowMask = 0
      waitingForAllLapsHistory = false
      authoritativeLapStatusStart = -Infinity
      authoritativeLapStatusPrefix = EMPTY.status
      for (const table of Object.values(TABLE_OF_FAMILY)) table.clear()
      allLapsLapBoundaries = []
      speedRpmBlocksVal = data.blocks
      playbackFastestLapNum = data.fastestLapNum
      playbackEvents = mergeRaceEventHistory(data.events ?? [], [])
      const map: Record<number, number> = {}
      for (const l of (data.laps ?? []) as { lapNum: number; lapTimeMs: number }[]) {
        if (l.lapTimeMs > 0) map[l.lapNum] = l.lapTimeMs
      }
      playbackLapTimes = map
      const initialFuelKg = Number(data.initialFuelKg)
      const trackLengthM = Number(data.trackLengthM)
      set({
        speedRpmBlocks: speedRpmBlocksVal,
        fastestLapNum: playbackFastestLapNum || null,
        playbackLapDataCache: {},
        allLapsLapBoundaries: [],
        liveFastestLapData: null,
        fuelUpperLimit: Number.isFinite(initialFuelKg) && initialFuelKg >= 0
          ? initialFuelKg + 1
          : null,
        analyzeDeltaAvailable: data.lapDistanceAvailable === true || data.deltaAvailable === true,
        analyzeTrackLengthM: Number.isFinite(trackLengthM) && trackLengthM > 0 ? trackLengthM : 0,
        playbackTnrdVersion: typeof data.tnrdVersion === 'string' ? data.tnrdVersion : null,
        playbackAnalysisDrivers: Array.isArray(data.analysisDrivers) ? data.analysisDrivers : [],
        playbackDriverIndex: nextDriver,
      })
      if (allLapsMode && seekRendererPending) {
        // The seek that follows a driver change is already in flight and, in
        // All Laps, carries the full prefix. A second full-session request here
        // used to extract and merge the entire race twice per switch.
        requestedHistoryRowMask |= fullSessionHistoryRowMask
        const cached = driverChanged && nextDriver !== null ? allLapsDriverCache.get(nextDriver) : undefined
        if (cached) {
          for (const family of Object.keys(TABLE_OF_FAMILY) as HistoryFamily[])
            TABLE_OF_FAMILY[family].replaceWithView(cached[family])
          tablesFromDriverCache = true
          waitingForAllLapsHistory = false
          currentStintStartTime = findCurrentStintStart(stsTable.frozen())
          set({ currentStintStartTime })
          recompute(DirtySlice.All)
        } else {
          waitingForAllLapsHistory = true
        }
      } else {
        const missingHistory = fullSessionHistoryRowMask & ~requestedHistoryRowMask
        if (allLapsMode && missingHistory !== 0) {
          waitingForAllLapsHistory = true
          requestedHistoryRowMask |= missingHistory
          window.playerBridge.getAllLapsData(missingHistory)
        }
      }
      requestVisibleWindowHistory()
      break
    }
  }
}

const enum DirtySlice {
  None = 0,
  Telemetry = 1 << 0,
  Motion = 1 << 1,
  MotionEx = 1 << 2,
  Status = 1 << 3,
  Damage = 1 << 4,
  Lap = 1 << 5,
  Derived = 1 << 6,
  All = Telemetry | Motion | MotionEx | Status | Damage | Lap | Derived,
}

function dirtySliceFor(msg: { type: string }): DirtySlice {
  switch (msg.type) {
    case 'telemetry': return DirtySlice.Telemetry | DirtySlice.Derived
    case 'motion': return DirtySlice.Motion
    case 'motion_ex': return DirtySlice.MotionEx
    case 'status': return DirtySlice.Status | DirtySlice.Derived
    case 'damage': return DirtySlice.Damage
    case 'lap': return DirtySlice.Lap | DirtySlice.Derived
    case 'race_event':
      return (msg as RaceEventMsg).code === 'FLBK' ? DirtySlice.All : DirtySlice.Derived
    case 'playback_lap_blocks': return DirtySlice.Derived
    case 'playback_close':
    case 'playback_seek_flush_failed': return DirtySlice.All
    case 'playback_seek_flush_bin': return DirtySlice.None
    default: return DirtySlice.None
  }
}

// Recompute only the window groups touched by a delivered batch. Unchanged
// groups retain their array identity, so their Zustand subscribers stay cold.
function recompute(dirty: DirtySlice): void {
  if (dirty === DirtySlice.None) return
  // A normal seek flush only contains the current lap. In AL keep the last
  // complete chart publication visible until the single prefix flush arrives,
  // otherwise the graph briefly collapses to one lap and then expands again.
  if (waitingForAllLapsHistory) return
  const latestSessionTime = telTable.lastTime() ?? 0
  const cutoff = allLapsMode ? -Infinity : latestSessionTime - secondsVal
  // `current_lap_ms` is legitimately zero at rollover. Falling back to session
  // origin in that state prepends the previous lap to every Analyze/CL slice,
  // so distance mapping stops at the stale prefix and charts retain one point.
  const lapStartSessionTime = lapTrackingActive ? lapStartTime : latestSessionTime
  const isPlayback = speedRpmBlocksVal !== null
  const lapTimesByNum = isPlayback ? playbackLapTimes : liveLapTimes

  // Live sessions always retain these slices because the completed current lap
  // becomes the in-memory previous/fastest-lap cache at rollover. Playback has
  // an indexed lap cache, so it can skip the slices when no distance view uses
  // them without losing data needed by a later view switch.
  const needsAnalyzeSlices = analyzeLapEnabled || !isPlayback
  let publishAnalyze = needsAnalyzeSlices && lapTrackingActive && !pendingAnalyzeLapReset
  if (needsAnalyzeSlices && pendingAnalyzeLapReset) {
    const countSince = (table: ColumnTable) => table.length - table.lowerBound(lapStartSessionTime, true)
    const ready = (bit: number, count: number, minimum: number) =>
      !(historyRowMask & bit) || count >= minimum
    publishAnalyze = ready(HISTORY_ROW.telemetry, countSince(telTable), 2) &&
      ready(HISTORY_ROW.motion, countSince(motTable), 1) &&
      ready(HISTORY_ROW.motionEx, countSince(motExTable), 1) &&
      ready(HISTORY_ROW.status, countSince(stsTable), 1) &&
      ready(HISTORY_ROW.damage, countSince(dmgTable), 1) &&
      ready(HISTORY_ROW.lap, countSince(lapProgressTable), 2)
    if (publishAnalyze) {
      pendingAnalyzeLapReset = false
      dirty |= DirtySlice.All
    }
  }

  // Finite windows publish a frozen range; All Laps publishes the table's live
  // view, which grows in place and wakes its charts through
  // subscribeAllLapsData instead of a new React value per packet.
  const windowOf = <T extends { session_time: number }>(table: ColumnTable<T>): ColumnView<T> =>
    allLapsMode ? table.liveView() : table.frozen(table.lowerBound(cutoff, false))
  const lapSlice = <T extends { session_time: number }>(table: ColumnTable<T>, withPredecessor = false): ColumnView<T> => {
    const start = table.lowerBound(lapStartSessionTime, true)
    return table.frozen(withPredecessor ? Math.max(0, start - 1) : start)
  }

  const next: Partial<TelemetryStoreState> = {}
  if (dirty & DirtySlice.Telemetry) {
    next.latest = telTable.last()
    if (historyRowMask & HISTORY_ROW.telemetry) {
      next.telemetry = windowOf(telTable)
      if (publishAnalyze) next.analyzeLapTelemetry = lapSlice(telTable)
    }
  }
  if (dirty & DirtySlice.Motion) {
    next.motion = windowOf(motTable)
    if (publishAnalyze) next.analyzeLapMotion = lapSlice(motTable)
  }
  if (dirty & DirtySlice.MotionEx) {
    next.motionEx = windowOf(motExTable)
    if (publishAnalyze) next.analyzeLapMotionEx = lapSlice(motExTable)
  }
  if (dirty & DirtySlice.Status) {
    if (historyRowMask & HISTORY_ROW.status) {
      next.statusHistory = windowOf(stsTable)
      let current: ColumnView<StatusRow> = stsTable.frozen()
      if (publishAnalyze && isPlayback &&
          Math.abs(authoritativeLapStatusStart - lapStartSessionTime) < 0.05 &&
          authoritativeLapStatusPrefix.length > 0) {
        const prefix = authoritativeLapStatusPrefix
        const prefixFirst = prefix.time(0)
        const prefixLast = prefix.time(prefix.length - 1)
        const currentFirst = current.length ? current.time(0) : Infinity
        const currentLast = current.length ? current.time(current.length - 1) : -Infinity
        const stillContainsPrefix = current.length >= prefix.length &&
          currentFirst <= prefixFirst && currentLast >= prefixLast
        if (!stillContainsPrefix) {
          // A late state-only/secondary response must not replace the complete
          // status history installed by the authoritative seek. Keep that
          // immutable prefix and add only genuinely newer streamed samples.
          current = concatAfter(prefix, current)
        }
      }
      if (publishAnalyze) {
        next.analyzeLapStatusHistory = current.slice(Math.max(0, current.lowerBound(lapStartSessionTime, true) - 1))
      }
    }
  }
  if (dirty & DirtySlice.Damage) {
    if (historyRowMask & HISTORY_ROW.damage) {
      next.damageHistory = windowOf(dmgTable)
      if (publishAnalyze) next.analyzeLapDamageHistory = lapSlice(dmgTable, true)
    }
  }
  if (dirty & DirtySlice.Lap) {
    if (publishAnalyze) next.analyzeLapProgress = lapSlice(lapProgressTable)
  }
  if (dirty & DirtySlice.Derived) {
    // This revision also identifies authoritative playback timeline installs.
    // Publish it even when no distance/analyze consumer is active so time-axis
    // charts can invalidate joins made against the pre-seek history.
    next.analyzeLapRevision = analyzeLapRevisionVal
    next.lapTimesByNum = lapTimesByNum
    if (isPlayback) {
      // Playback events are sorted once at load. Resolve the visible prefix by
      // binary search and only publish a new array when an event boundary is
      // actually crossed; telemetry frames between events stay allocation-free.
      let lo = 0, hi = playbackEvents.length
      while (lo < hi) {
        const mid = (lo + hi) >> 1
        if ((playbackEvents[mid].session_time ?? 0) <= latestSessionTime) lo = mid + 1
        else hi = mid
      }
      if (useTelemetryStore.getState().raceEvents.length !== lo) {
        next.raceEvents = playbackEvents.slice(0, lo)
      }
    } else if (useTelemetryStore.getState().raceEvents !== raceEventsArr) {
      next.raceEvents = raceEventsArr
    }
    if (publishAnalyze) {
      next.analyzeLapStartTime = lapStartSessionTime
    }
  }
  // The All Laps live views keep their identity across appends; do not hand
  // React an unchanged value for them.
  const state = useTelemetryStore.getState()
  for (const key of ['telemetry', 'motion', 'motionEx', 'statusHistory', 'damageHistory'] as const) {
    if (next[key] !== undefined && next[key] === state[key]) delete next[key]
  }
  if (Object.keys(next).length > 0) set(next)
  if (allLapsMode && (dirty & (DirtySlice.Telemetry | DirtySlice.Motion | DirtySlice.MotionEx | DirtySlice.Status | DirtySlice.Damage))) {
    let changedHistoryMask = 0
    if (dirty & DirtySlice.Telemetry) changedHistoryMask |= HISTORY_ROW.telemetry
    if (dirty & DirtySlice.Motion) changedHistoryMask |= HISTORY_ROW.motion
    if (dirty & DirtySlice.MotionEx) changedHistoryMask |= HISTORY_ROW.motionEx
    if (dirty & DirtySlice.Status) changedHistoryMask |= HISTORY_ROW.status
    if (dirty & DirtySlice.Damage) changedHistoryMask |= HISTORY_ROW.damage
    scheduleAllLapsDataNotification(changedHistoryMask)
  }
}

function dirtySliceForHistoryMask(value: unknown): DirtySlice {
  const mask = Number(value)
  if (!Number.isFinite(mask)) return DirtySlice.All
  let dirty = DirtySlice.Derived
  if (mask & HISTORY_ROW.telemetry) dirty |= DirtySlice.Telemetry
  if (mask & HISTORY_ROW.motion) dirty |= DirtySlice.Motion
  if (mask & HISTORY_ROW.motionEx) dirty |= DirtySlice.MotionEx
  if (mask & HISTORY_ROW.status) dirty |= DirtySlice.Status
  if (mask & HISTORY_ROW.damage) dirty |= DirtySlice.Damage
  if (mask & HISTORY_ROW.lap) dirty |= DirtySlice.Lap
  return dirty
}

function tableSpan(table: ColumnTable): { rows: number; first: number | null; last: number | null } {
  return { rows: table.length, first: table.firstTime() ?? null, last: table.lastTime() ?? null }
}

// The renderer drops lap rows while hidden, so its lap tracking is stale after
// a restore. Rebuild it from the engine's lap position and the restored lap
// rows, the same way applyLiveRewind does after a flashback.
function applyRestoredLapState(payload: PlaybackSeekFlushBinMsg, restore: HostRestoreRanges): void {
  invalidateWholeLiveLap()
  const restoredLapNum = Number(payload.lapNum)
  const restoredLapStart = Number(payload.currentLapStart)
  const restoredLapRows = Number(payload.rowTypeMask) & HISTORY_ROW.lap
    ? lapProgressTable.frozen(lapProgressTable.lowerBound(restore.chartFrom, true))
    : null
  const restoredBoundaries = restoredLapRows ? reconstructLapBoundaries(restoredLapRows) : []
  const restoredNums = new Set(restoredBoundaries.map(boundary => boundary.lapNum))
  let boundaries = [
    ...liveLapBoundaries.filter(boundary =>
      boundary.sessionTime < restore.chartFrom && !restoredNums.has(boundary.lapNum)),
    ...restoredBoundaries,
  ]
  if (restoredLapNum > 0) {
    boundaries = boundaries.filter(boundary =>
      boundary.lapNum < restoredLapNum && boundary.sessionTime < restoredLapStart)
    if (Number.isFinite(restoredLapStart))
      boundaries.push({ lapNum: restoredLapNum, sessionTime: restoredLapStart })
  }
  liveLapBoundaries = boundaries.sort((a, b) => a.sessionTime - b.sessionTime)

  const lastLap = lapProgressTable.last() ?? undefined
  lapState = lastLap ?? lapState
  if (restoredLapNum > 0) lapNum = restoredLapNum
  if (Number.isFinite(restoredLapStart)) lapStartTime = restoredLapStart
  const sessionType = useTelemetryStore.getState().session?.session_type
  const garageAware = sessionType != null && sessionType >= 1 && sessionType <= 14 &&
    lastLap?.driver_status != null && lastLap.driver_status >= 0
  lapTrackingActive = !garageAware || lastLap?.driver_status === 1
  if (!lapTrackingActive) lapNum = null
  pendingAnalyzeLapReset = false

  const update: Partial<TelemetryStoreState> = {
    lapBoundaries: liveLapBoundaries,
    analyzeLapStartTime: lapStartTime,
  }
  if (!isPlaybackFlag) {
    // A completed lap's time arrives as last_lap_ms on the first row of the
    // next lap.
    if (restoredLapRows) {
      const times: Record<number, number> = {}
      let previousLap = -1
      for (let i = 0; i < restoredLapRows.length; i++) {
        const lapNumber = restoredLapRows.num('lap_num', i)
        const lastLapMs = restoredLapRows.num('last_lap_ms', i)
        if (previousLap > 0 && lapNumber > previousLap && lastLapMs > 0 && lastLapMs < 300_000)
          times[lapNumber - 1] = lastLapMs
        if (Number.isFinite(lapNumber)) previousLap = lapNumber
      }
      const surviving: Record<number, number> = {}
      for (const [key, value] of Object.entries(liveLapTimes)) {
        if (restoredLapNum <= 0 || Number(key) < restoredLapNum) surviving[Number(key)] = value
      }
      liveLapTimes = { ...surviving, ...times }
      update.lapTimesByNum = liveLapTimes
    }

    const currentIndex = liveLapBoundaries.length - 1
    const currentBoundary = liveLapBoundaries[currentIndex]
    update.livePreviousLapData = liveLapData(liveLapBoundaries[currentIndex - 1],
      currentBoundary?.sessionTime ?? restore.through)

    // Laps completed while hidden never reached onLap(); learn any still
    // unknown sector boundaries from the restored completed laps instead.
    if (restoredLapRows) {
      for (let i = 0; i < currentIndex; i++) {
        const completed = liveLapData(liveLapBoundaries[i], liveLapBoundaries[i + 1].sessionTime)
        if (completed) learnLiveSectorSplits(completed)
      }
    }

    // Laps completed while hidden may hold a new fastest lap, and the lap row
    // that arrived first on show was snapshotted from a partial buffer. The
    // engine's live history knows the real fastest lap; ask for it now.
    if (restore.sessionChanged || lapNumAtHide === null || restoredLapNum !== lapNumAtHide) {
      fastestLapTime = Infinity
      update.liveFastestLapData = null
      update.fastestLapNum = null
      fastestRecoveryDeadline = Date.now()
      scheduleFastestRecovery()
    }

    const restoredStatus = stsTable.frozen(stsTable.lowerBound(restore.chartFrom, true))
    for (let i = 0; i < restoredStatus.length; i++) {
      const fuel = restoredStatus.num('fuel_kg', i)
      if (Number.isFinite(fuel) && fuel >= 0 && fuel > fuelMaxReceived) fuelMaxReceived = fuel
    }
  }
  set(update)
  // Laps completed while hidden can leave more boundaries than the live
  // working set keeps.
  if (!isPlaybackFlag) {
    trimLiveWorkingSet()
    // The window holds no complete Previous lap for laps it missed.
    requestStoredLiveLaps()
  }
}

async function processPlaybackSeekFlush(payload: PlaybackSeekFlushBinMsg): Promise<void> {
  const allHistory = payload.allHistory === true
  const authoritative = payload.authoritativeSeek !== false
  // A host restore after the window was hidden (Engine::setHostVisible). It is
  // additive like a window backfill, but replaces exactly the ranges it names.
  const restore: HostRestoreRanges | null = payload.restore ?? null
  if (restore) {
    if (additionalLoggingEnabled) {
      rendererDiagnostics.restorePayloads++
      rendererDiagnostics.restoreBinaryBytes += Number(payload.binary?.byteLength ?? 0)
      rendererDiagnostics.restoreJsonChars += typeof payload.coldJson === 'string' ? payload.coldJson.length : 0
    }
    playbackDebug('host-restore-received', { restore, rowTypeMask: `0x${(Number(payload.rowTypeMask) >>> 0).toString(16)}` })
    if (restore.sessionChanged && !isPlaybackFlag) resetSession()
  }
  // Live range backfills are decoded cooperatively. Keep the pre-request list
  // only to identify genuinely newer streamed events when installing the
  // authoritative historical prefix.
  const raceEventsAtDecodeStart = raceEventsArr
  const generation = authoritative ? ++seekTimelineGeneration : seekTimelineGeneration
  const cancelled = () => generation !== seekTimelineGeneration
  const seekRetention = {
    binaryBytes: Number(payload.binary?.byteLength ?? 0),
    coldJsonChars: typeof payload.coldJson === 'string' ? payload.coldJson.length : 0,
    decodedTelemetryRows: 0,
    decodedMotionRows: 0,
    decodedMotionExRows: 0,
    decodedStatusRows: 0,
    decodedDamageRows: 0,
    decodedLapRows: 0,
  }
  activeSeekDecodeRetention = seekRetention

  try {
    playbackDebug('history-flush-state-before-decode', {
      requestId: payload.requestId,
      authoritative,
      allHistory,
      rowTypeMask: `0x${(Number(payload.rowTypeMask) >>> 0).toString(16)}`,
      historyStart: payload.historyStart,
      seekRendererPending,
      historyV6Types: [...historyV6Types].sort((a, b) => a - b),
      pendingV6HistoryBackfillMask: `0x${pendingV6HistoryBackfillMask.toString(16)}`,
      telemetry: tableSpan(telTable),
      status: tableSpan(stsTable),
    })
    playbackDebug('seek-flush-received', {
    lapNum: payload.lapNum,
    currentLapStart: payload.currentLapStart,
    binaryBytes: payload.binary?.byteLength ?? null,
    coldJsonChars: typeof payload.coldJson === 'string' ? payload.coldJson.length : null,
    fastestLapNum: playbackFastestLapNum || null,
  })

  if (authoritative) {
    historyCoverageStart.clear()
    // AL cleared these at seek-start. Other modes retain the last publication
    // for display, but their working tables must start collecting only rows
    // from the newly committed timeline while the backfill decodes.
    if (!allHistory || tablesFromDriverCache) {
      for (const table of Object.values(TABLE_OF_FAMILY)) table.clear()
      tablesFromDriverCache = false
    }
    analyzeLapRevisionVal++
    pendingAnalyzeLapReset = false
    lapStartTime = payload.currentLapStart
    lapNum = payload.lapNum
    lapTrackingActive = true
    set({ fastestLapNum: playbackFastestLapNum || null })
  }

  // Let Chromium service the input/paint that delivered this IPC message
  // before allocating and decoding the history payload.
  await yieldToMainThread()
  if (cancelled()) return

  const binaryInput = payload.binary as Uint8Array | ArrayBuffer | null | undefined
  const binary = binaryInput instanceof Uint8Array ? binaryInput
    : binaryInput ? new Uint8Array(binaryInput) : new Uint8Array(0)
  // Families whose rows are V6 patches install as a time-ordered overlay;
  // other additive history fills only the missing prefix.
  const incoming: Partial<Record<HistoryFamily, ColumnTable>> = {}
  const overlay = new Set<HistoryFamily>()
  const raceEvents: RaceEventMsg[] = []
  const decodedV6Types: Record<string, number> = {}

  if (isV6HistoryPayload(binary)) {
    // TNRD V6: typed column blocks straight from the recording, or from the
    // engine's live V6 store. No JSON, no per-sample objects; the decode
    // yields between slices like the old one.
    const decoded = await decodeV6History(binary, async () => {
      await yieldToMainThread()
      return !cancelled()
    })
    if (!decoded || cancelled()) return
    Object.assign(incoming, decoded.tables)
    Object.assign(decodedV6Types, decoded.typeCounts)
    // Merged by time with what is held, recording or live alike. A live
    // payload covers every lap from its start, and laps missed while the
    // window was hidden sit between held ones; a prefix install would only
    // add rows older than the oldest held row and leave those laps empty.
    for (const family of Object.keys(decoded.tables) as HistoryFamily[]) overlay.add(family)
    // Live history comes from the engine's V6 store, with the race events of
    // its range as JSON lines beside the blocks. (A recording's events arrive
    // with its lap catalog instead, so playback leaves this empty.)
    const coldJson = (payload.coldJson as string) || ''
    for (const line of coldJson.split('\n')) {
      if (!line) continue
      try {
        const row = JSON.parse(line) as GatewayMsg
        if (row.type === 'race_event') raceEvents.push(row)
      } catch { /* malformed row: skip it */ }
    }
  } else {
    // V1-V5 recordings (and V6 on hosts without columnar history): packed hot
    // rows plus JSON cold rows, appended into temporary tables.
    const tableFor = (family: HistoryFamily): ColumnTable =>
      incoming[family] ??= new ColumnTable(family)
    const add = (family: HistoryFamily, row: { session_time: number }): void => {
      if (isPlaybackFlag && Number.isInteger(Number((row as Record<string, unknown>)._v6_type))) {
        overlay.add(family)
        tableFor(family).appendPatch(row)
      } else {
        tableFor(family).append(row)
      }
    }
    let binaryOffset = 0
    while (binaryOffset < binary.byteLength) {
      binaryOffset = decodeBinaryBatchRange(binary, row => {
        if (row.type === 'telemetry' || row.type === 'motion' || row.type === 'motion_ex') add(row.type, row)
      }, binaryOffset, 4096)
      seekRetention.decodedTelemetryRows = incoming.telemetry?.length ?? 0
      seekRetention.decodedMotionRows = incoming.motion?.length ?? 0
      seekRetention.decodedMotionExRows = incoming.motion_ex?.length ?? 0
      if (binaryOffset < binary.byteLength) {
        await yieldToMainThread()
        if (cancelled()) return
      }
    }

    const coldJson = (payload.coldJson as string) || ''
    let start = 0
    let rowsSinceYield = 0
    while (start < coldJson.length) {
      let end = coldJson.indexOf('\n', start)
      if (end === -1) end = coldJson.length
      if (end > start) {
        try {
          const row = JSON.parse(coldJson.slice(start, end)) as GatewayMsg
          const v6Type = '_v6_type' in row ? Number(row._v6_type) : NaN
          if (Number.isInteger(v6Type)) {
            const key = String(v6Type)
            decodedV6Types[key] = (decodedV6Types[key] ?? 0) + 1
          }
          if (row.type === 'telemetry' || row.type === 'motion' || row.type === 'motion_ex' ||
              row.type === 'status' || row.type === 'damage' || row.type === 'lap') add(row.type, row)
          else if (row.type === 'race_event') raceEvents.push(row)
        } catch { /* malformed row: skip it */ }
      }
      start = end + 1
      if (++rowsSinceYield >= 512 && start < coldJson.length) {
        rowsSinceYield = 0
        seekRetention.decodedStatusRows = incoming.status?.length ?? 0
        seekRetention.decodedDamageRows = incoming.damage?.length ?? 0
        seekRetention.decodedLapRows = incoming.lap?.length ?? 0
        await yieldToMainThread()
        if (cancelled()) return
      }
    }
  }
  seekRetention.decodedTelemetryRows = incoming.telemetry?.length ?? 0
  seekRetention.decodedMotionRows = incoming.motion?.length ?? 0
  seekRetention.decodedMotionExRows = incoming.motion_ex?.length ?? 0
  seekRetention.decodedStatusRows = incoming.status?.length ?? 0
  seekRetention.decodedDamageRows = incoming.damage?.length ?? 0
  seekRetention.decodedLapRows = incoming.lap?.length ?? 0
  if (cancelled()) return

  // An authoritative seek owns the decoded prefix; it keeps only rows streamed
  // after its endpoint. Additive window/AL responses are different: they may
  // finish after a newer authoritative flush and are allowed only to fill the
  // missing prefix (or, for V6 patches, the fields they carry). Replacing their
  // overlapping suffix used to discard the correct V6 ERS history and leave one
  // boundary seed plus the live tail.
  for (const family of Object.keys(TABLE_OF_FAMILY) as HistoryFamily[]) {
    const table = incoming[family]
    if (restore) {
      // Every requested family, even an empty one: a rewind while hidden can
      // leave no rows in the range, and the held ones there are stale.
      if (!(Number(payload.rowTypeMask) & HISTORY_BIT_OF_FAMILY[family])) continue
      const target = TABLE_OF_FAMILY[family]
      const restored = table ? table.frozen() : emptyView(family)
      // Status and damage arrive with the state in force just before the
      // range: the row the lap and window slices read the start value from.
      const seedEnd = restored.lowerBound(restore.chartFrom, true)
      installHistory(target, restored.slice(seedEnd), 'replaceRange', MAX_ROWS,
        { from: restore.chartFrom, through: restore.through })
      if (seedEnd > 0) {
        // Only a seed newer than everything held before the range replaces
        // the predecessor. An older one is the state the held rows already
        // continue (V1-V5 damage seeds carry the time of their last change).
        const seed = restored.slice(seedEnd - 1, seedEnd)
        const heldBefore = target.lowerBound(restore.chartFrom, true)
        const newestHeld = heldBefore > 0 ? target.frozen(heldBefore - 1, heldBefore).time(0) : -Infinity
        if (seed.time(0) > newestHeld) installHistory(target, seed, 'overlay', MAX_ROWS)
      }
      continue
    }
    if (!table || table.length === 0) continue
    installHistory(TABLE_OF_FAMILY[family], table.frozen(),
      authoritative ? 'authoritative' : overlay.has(family) ? 'overlay' : 'prefix', MAX_ROWS)
  }
  // Restored rows replace rows the chart bridges have already consumed.
  // Distance charts rebuild on the lap revision; time-axis charts only on the
  // replacement revision, since the lap revision also advances every lap.
  if (restore) {
    analyzeLapRevisionVal++
    historyReplacementRevisionVal++
  } else if (!authoritative && Object.keys(decodedV6Types).length > 0) {
    // Sparse V6 page backfills fill fields into timestamps the chart bridges
    // have already consumed. Advance the revision so they rebuild those rows
    // instead of syncing only samples appended after the page change.
    analyzeLapRevisionVal++
    historyReplacementRevisionVal++
  }
  if (authoritative) {
    authoritativeLapStatusStart = Number(payload.currentLapStart)
    const prefixStart = Math.max(0, stsTable.lowerBound(authoritativeLapStatusStart, true) - 1)
    authoritativeLapStatusPrefix = stsTable.frozen(prefixStart)
  }
  if (restore) {
    if (!isPlaybackFlag && restore.includesEvents) {
      // Keep held events outside [eventsFrom, through]: older ones the host
      // already had, and newer ones streamed after the window was shown.
      // Restored events are never replayed to the banner listeners.
      const kept = raceEventsArr.filter(event =>
        event.session_time == null || event.session_time < restore.eventsFrom)
      const newer = raceEventsArr.filter(event =>
        event.session_time != null && event.session_time > restore.through)
      raceEventsArr = mergeRaceEventHistory([...kept, ...raceEvents], newer)
    }
  } else if (!isPlaybackFlag && (Number(payload.rowTypeMask) & HISTORY_ROW.raceEvent)) {
    const priorEvents = new Set(raceEventsAtDecodeStart)
    const streamedDuringDecode = raceEventsArr.filter(event => !priorEvents.has(event))
    raceEventsArr = mergeRaceEventHistory(raceEvents, streamedDuringDecode)
  }
  if (!isPlaybackFlag && allLapsMode && (Number(payload.rowTypeMask) & HISTORY_ROW.lap)) {
    allLapsLapBoundaries = reconstructLapBoundaries(lapProgressTable.frozen())
  }
  if (!isPlaybackFlag && !allLapsMode && (Number(payload.rowTypeMask) & HISTORY_ROW.lap)) {
    // The user may leave AL while its cooperative decode is in flight. Release
    // the late full-session payload immediately instead of retaining it until
    // the next lap transition.
    trimLiveWorkingSet()
  }
  if (restore) applyRestoredLapState(payload, restore)
  currentStintStartTime = findCurrentStintStart(stsTable.frozen())
  if (allHistory) waitingForAllLapsHistory = false
  markHistoryCoverage(restore ? Number(payload.rowTypeMask) & ~HISTORY_ROW.raceEvent : payload.rowTypeMask,
    payload.historyStart)

  const incomingLap = incoming.lap
  playbackDebug('seek-flush-decoded', {
    requestId: payload.requestId,
    authoritative,
    rowTypeMask: `0x${(Number(payload.rowTypeMask) >>> 0).toString(16)}`,
    historyStart: payload.historyStart,
    columnar: isV6HistoryPayload(binary),
    decodedV6Types,
    lapNum,
    lapStartTime,
    revision: analyzeLapRevisionVal,
    telemetryRows: incoming.telemetry?.length ?? 0,
    telemetryFirstTime: incoming.telemetry?.firstTime() ?? null,
    telemetryLastTime: incoming.telemetry?.lastTime() ?? null,
    motionRows: incoming.motion?.length ?? 0,
    motionExRows: incoming.motion_ex?.length ?? 0,
    statusRows: incoming.status?.length ?? 0,
    damageRows: incoming.damage?.length ?? 0,
    lapProgressRows: incomingLap?.length ?? 0,
    raceEventRows: raceEvents.length,
    lastLapNumber: incomingLap ? incomingLap.lastNum('lap_num') : null,
    lastLapTimeMs: incomingLap ? incomingLap.lastNum('current_lap_ms') : null,
    installedTelemetry: tableSpan(telTable),
    installedStatus: tableSpan(stsTable),
    // What the wing card will read once recompute() publishes `latest`.
    wingCard: (() => {
      const last = telTable.last() as Record<string, unknown> | null
      return {
        haveLastTelemetryRow: last !== null,
        sessionTime: last?.session_time ?? null,
        slm: last === null ? 'no-row' : last.slm === undefined ? 'MISSING' : last.slm,
        drs: last === null ? 'no-row' : last.drs === undefined ? 'MISSING' : last.drs,
      }
    })(),
  })
  const latestStatus = stsTable.last()
  const latestDamage = dmgTable.last()
  set({
    ...(latestStatus ? { status: latestStatus } : {}),
    ...(latestDamage ? { damage: latestDamage } : {}),
    ...(!isPlaybackFlag && allLapsMode ? { allLapsLapBoundaries } : {}),
    ...(restore && !isPlaybackFlag ? { raceEvents: raceEventsArr } : {}),
    ...(restore && !isPlaybackFlag && fuelMaxReceived > -Infinity ? { fuelUpperLimit: fuelMaxReceived + 1 } : {}),
    currentStintStartTime,
    historyReplacementRevision: historyReplacementRevisionVal,
  })
  const latestLap = lapProgressTable.last()
  if (latestLap) { lapState = latestLap; set({ lap: latestLap }) }
  recompute(dirtySliceForHistoryMask(payload.rowTypeMask))
  requestVisibleWindowHistory()
  if (authoritative) setSeekPending(false)
  if (authoritative && Number.isFinite(Number(payload.requestId)) && Number(payload.requestId) > 0)
    window.playerBridge.seekInstalled(Number(payload.requestId))
  } finally {
    if (activeSeekDecodeRetention === seekRetention) activeSeekDecodeRetention = null
  }
}

// ── Public API ────────────────────────────────────────────────────────────────

// Set the visible time window (seconds). Infinity selects the full-session
// publication used by All Laps and Stint Laps. Recomputes slices at once.
function requestVisibleWindowHistory(): void {
  if (speedRpmBlocksVal === null) return
  const fileStart = Math.min(...speedRpmBlocksVal.map(block => Number(block.startSessionTime)).filter(Number.isFinite))
  const currentTime = Math.max(
    ...Object.values(TABLE_OF_FAMILY).map(table => table.lastTime() ?? 0),
  )
  if (!Number.isFinite(fileStart) || currentTime <= fileStart) return
  const firstTimes = new Map<number, number | undefined>([
    [HISTORY_ROW.telemetry, telTable.firstTime()],
    [HISTORY_ROW.status, stsTable.firstTime()],
    [HISTORY_ROW.damage, dmgTable.firstTime()],
    [HISTORY_ROW.motion, motTable.firstTime()],
    [HISTORY_ROW.motionEx, motExTable.firstTime()],
    [HISTORY_ROW.lap, lapProgressTable.firstTime()],
  ])
  const requestRange = (requestedMask: number, requiredStart: number, windowSeconds: number): void => {
    let missingMask = 0
    const families: Array<Record<string, unknown>> = []
    for (const bit of HISTORY_ROW_BITS) {
      if (!(requestedMask & bit)) continue
      const pendingV6Type = Boolean(pendingV6HistoryBackfillMask & bit)
      const covered = historyCovers(bit, requiredStart)
      const firstTime = firstTimes.get(bit)
      const missingPrefix = !covered && (firstTime ?? Infinity) > requiredStart + 1
      families.push({ bit: `0x${bit.toString(16)}`, pendingV6Type, covered, firstTime: firstTime ?? null, missingPrefix })
      if (pendingV6Type || missingPrefix)
        missingMask |= bit
    }
    playbackDebug('history-backfill-evaluation', {
      requestedMask: `0x${(requestedMask >>> 0).toString(16)}`,
      missingMask: `0x${(missingMask >>> 0).toString(16)}`,
      requiredStart,
      windowSeconds,
      currentTime,
      seekRendererPending,
      pendingV6HistoryBackfillMask: `0x${pendingV6HistoryBackfillMask.toString(16)}`,
      historyV6Types: [...historyV6Types].sort((a, b) => a - b),
      families,
    })
    if (missingMask !== 0) {
      playbackDebug('history-backfill-requested', {
        missingMask: `0x${(missingMask >>> 0).toString(16)}`,
        requiredStart,
        windowSeconds,
      })
      window.playerBridge.getWindowData(windowSeconds, missingMask)
      pendingV6HistoryBackfillMask &= ~missingMask
    }
  }

  const scopedFiniteMask = secondaryFiniteHistoryRowMask & ~fullSessionHistoryRowMask
  const scopedLapMask = secondaryLapHistoryRowMask & ~fullSessionHistoryRowMask
  if (!allLapsMode && scopedFiniteMask === 0 && scopedLapMask === 0) {
    if (finiteWindowBackfillEnabled) {
      if (!Number.isFinite(secondsVal) || secondsVal <= 0) return
      requestRange(historyRowMask, Math.max(fileStart, currentTime - secondsVal), secondsVal)
    } else {
      requestRange(historyRowMask, Math.max(fileStart, lapStartTime), 0)
    }
    return
  }

  const finiteStart = secondaryHistoryWindowSeconds > 0
    ? Math.max(fileStart, currentTime - secondaryHistoryWindowSeconds)
    : currentTime
  const lapStart = Math.max(fileStart, lapStartTime)
  // When one family is used by both kinds of chart, request the wider range
  // exactly once rather than racing two overlapping native backfills.
  const overlap = scopedFiniteMask & scopedLapMask
  const finiteRequestMask = (scopedFiniteMask & ~overlap) |
    (finiteStart <= lapStart ? overlap : 0)
  const lapRequestMask = (scopedLapMask & ~overlap) |
    (lapStart < finiteStart ? overlap : 0)
  if (finiteRequestMask && secondaryHistoryWindowSeconds > 0)
    requestRange(finiteRequestMask, finiteStart, secondaryHistoryWindowSeconds)
  if (lapRequestMask) requestRange(lapRequestMask, lapStart, 0)
}

export function setTelemetrySeconds(s: number, backfillFiniteWindow = true): void {
  const nextAllLapsMode = !Number.isFinite(s)
  const sameConfiguration = s === secondsVal && nextAllLapsMode === allLapsMode &&
    finiteWindowBackfillEnabled === backfillFiniteWindow
  finiteWindowBackfillEnabled = backfillFiniteWindow
  if (sameConfiguration) {
    requestVisibleWindowHistory()
    return
  }
  const wasAllLapsMode = allLapsMode
  secondsVal = s
  allLapsMode = nextAllLapsMode
  if (!allLapsMode) {
    waitingForAllLapsHistory = false
    if (allLapsLapBoundaries.length > 0) {
      allLapsLapBoundaries = []
      set({ allLapsLapBoundaries: [] })
    }
    // Normal playback can evict the old prefix from bounded renderer buffers.
    // A later AL entry must therefore be allowed to request it again.
    requestedHistoryRowMask = 0
    if (wasAllLapsMode) {
      trimLiveWorkingSet()
      trimPlaybackWorkingSet()
    }
  }
  set({ seconds: s })
  let requestHistory = false
  let entryMissingMask = 0
  if (allLapsMode && !wasAllLapsMode && speedRpmBlocksVal !== null) {
    const firstBlockStart = Math.min(...speedRpmBlocksVal.map(block => Number(block.startSessionTime)).filter(Number.isFinite))
    if (Number.isFinite(firstBlockStart)) {
      const missing = (bit: number, firstTime: number | undefined): void => {
        if ((fullSessionHistoryRowMask & bit) && !historyCovers(bit, firstBlockStart) &&
            (firstTime ?? Infinity) > firstBlockStart + 1) entryMissingMask |= bit
      }
      missing(HISTORY_ROW.telemetry, telTable.firstTime())
      missing(HISTORY_ROW.status, stsTable.firstTime())
      missing(HISTORY_ROW.damage, dmgTable.firstTime())
      missing(HISTORY_ROW.motion, motTable.firstTime())
      missing(HISTORY_ROW.motionEx, motExTable.firstTime())
      missing(HISTORY_ROW.lap, lapProgressTable.firstTime())
    }
    requestedHistoryRowMask |= fullSessionHistoryRowMask & ~entryMissingMask
    if (entryMissingMask !== 0) {
      waitingForAllLapsHistory = true
      requestHistory = true
    }
  }
  recompute(DirtySlice.All)
  if (requestHistory) {
    requestedHistoryRowMask |= entryMissingMask
    window.playerBridge.getAllLapsData(entryMissingMask)
  }
  requestVisibleWindowHistory()
}

// Current-lap distance slices are intentionally separate from the append-only
// All Laps sources. Building them copies every row accumulated in the current
// lap, so doing that on every playback batch is quadratic when the visible page
// contains only time-axis charts. AppShell enables this only when at least one
// lap-distance view actually consumes the slices.
export function setAnalyzeLapEnabled(enabled: boolean): void {
  if (enabled === analyzeLapEnabled) return
  analyzeLapEnabled = enabled
  if (enabled) {
    recompute(DirtySlice.All)
    return
  }
  if (speedRpmBlocksVal !== null) {
    set({
      ...EMPTY_ANALYZE_SLICES,
    })
  }
}

// Sets the single coordinated minimum history requirement. While AL is active,
// newly-visible row families are requested additively; already-loaded families
// are not decompressed or delivered again.
export function setHistoryRowMask(
  mask: number,
  fullSessionMask = mask,
  finiteWindowMask = 0,
  finiteWindowSeconds = 0,
  lapWindowMask = 0,
  v6HistoryTypes: readonly number[] = [],
): void {
  const normalized = mask >>> 0
  const normalizedFullSession = (fullSessionMask & normalized) >>> 0
  const disabled = historyRowMask & ~normalized
  historyRowMask = normalized
  // A family dropped now loses its rows; one added now starts part-way through.
  liveLapWholeMask &= normalized
  if (pendingWholeLap) pendingWholeLap.mask &= normalized
  fullSessionHistoryRowMask = normalizedFullSession
  secondaryFiniteHistoryRowMask = (finiteWindowMask & normalized & ~normalizedFullSession) >>> 0
  secondaryLapHistoryRowMask = (lapWindowMask & normalized & ~normalizedFullSession) >>> 0
  secondaryHistoryWindowSeconds = Number.isFinite(finiteWindowSeconds)
    ? Math.max(0, finiteWindowSeconds)
    : 0
  const nextV6Types = new Set(v6HistoryTypes)
  playbackDebug('history-requirements-changing', {
    previousMask: `0x${historyRowMask.toString(16)}`,
    nextMask: `0x${normalized.toString(16)}`,
    disabledMask: `0x${disabled.toString(16)}`,
    fullSessionMask: `0x${normalizedFullSession.toString(16)}`,
    finiteWindowMask: `0x${(finiteWindowMask >>> 0).toString(16)}`,
    finiteWindowSeconds,
    lapWindowMask: `0x${(lapWindowMask >>> 0).toString(16)}`,
    previousV6Types: [...historyV6Types].sort((a, b) => a - b),
    nextV6Types: [...nextV6Types].sort((a, b) => a - b),
    seekRendererPending,
  })
  for (const type of nextV6Types)
    if (!historyV6Types.has(type)) pendingV6HistoryBackfillMask |= historyRowMaskForV6Type(type)
  historyV6Types.clear()
  for (const type of nextV6Types) historyV6Types.add(type)
  requestedHistoryRowMask &= normalizedFullSession
  // Dropping a hidden tab's source buffer also drops the history represented
  // by that buffer. Keeping its old coverage marker made a later tab activation
  // believe the missing prefix was still installed, so only rows streamed after
  // the switch appeared. Invalidate exactly the disabled families: the normal
  // finite/current-lap or AL request below can then issue one selective native
  // indexed backfill, without replaying unrelated row types through the DOM.
  invalidateHistoryCoverage(disabled)
  const cleared: Partial<TelemetryStoreState> = {}
  if (disabled & HISTORY_ROW.telemetry) {
    telTable.keepLastOnly()
    cleared.telemetry = EMPTY.telemetry
    cleared.analyzeLapTelemetry = EMPTY.telemetry
  }
  if (disabled & HISTORY_ROW.status) {
    stsTable.keepLastOnly()
    cleared.statusHistory = EMPTY.status
    cleared.analyzeLapStatusHistory = EMPTY.status
  }
  if (disabled & HISTORY_ROW.damage) {
    dmgTable.keepLastOnly()
    cleared.damageHistory = EMPTY.damage
    cleared.analyzeLapDamageHistory = EMPTY.damage
  }
  if (disabled & HISTORY_ROW.motion) {
    motTable.clear()
    cleared.motion = EMPTY.motion
    cleared.analyzeLapMotion = EMPTY.motion
  }
  if (disabled & HISTORY_ROW.motionEx) {
    motExTable.clear()
    cleared.motionEx = EMPTY.motionEx
    cleared.analyzeLapMotionEx = EMPTY.motionEx
  }
  if (disabled & HISTORY_ROW.lap) {
    allLapsLapBoundaries = []
    cleared.allLapsLapBoundaries = []
  }
  if (Object.keys(cleared).length) set(cleared)
  if (allLapsMode && speedRpmBlocksVal !== null) {
    const missing = (normalizedFullSession & ~requestedHistoryRowMask) |
      (pendingV6HistoryBackfillMask & normalizedFullSession)
    if (missing !== 0) {
      waitingForAllLapsHistory = true
      requestedHistoryRowMask = (requestedHistoryRowMask | missing) >>> 0
      window.playerBridge.getAllLapsData(missing)
      pendingV6HistoryBackfillMask &= ~missing
    }
  }
  requestVisibleWindowHistory()
}

// Subscribe to live race events (transient banners). Delivered synchronously as
// they stream in, so none are lost to React batching when several arrive at once.
export function subscribeRaceEvent(cb: (e: RaceEventMsg) => void): () => void {
  raceEventListeners.add(cb)
  return () => { raceEventListeners.delete(cb) }
}

// Full-lap charts consume the in-place full-session arrays directly. This
// imperative signal lets their WebGL bridges append new rows without cloning
// the growing arrays through Zustand/React on every telemetry batch.
export function subscribeAllLapsData(sourceMask: number, cb: () => void): () => void {
  allLapsDataListeners.set(cb, sourceMask >>> 0)
  return () => { allLapsDataListeners.delete(cb) }
}

// Start the IPC subscription exactly once, at module load. The preload bridge is
// present before the bundle runs, and the store lives for the app's lifetime, so
// there is nothing to tear down.
let started = false
export function startTelemetryBridge(): void {
  if (started) return
  started = true
  const initialDebugSettings = getDebugSettings()
  configureRendererDiagnostics(initialDebugSettings.additionalLogging)
  configureMemoryLog(initialDebugSettings.memoryLog)
  subscribeDebugSettings(settings => {
    configureRendererDiagnostics(settings.additionalLogging)
    configureMemoryLog(settings.memoryLog)
  })

  window.playerBridge.onSeekStart((allHistory) => {
    // Freeze the published timeline immediately, before the seek IPC can race
    // with already-queued playback batches. Electron main holds all rows from
    // the new cursor until processPlaybackSeekFlush acknowledges installation.
    setSeekPending(true)
    set({ strategyRebuilding: true })
    playbackDebug('seek-started-in-renderer', {
      allHistory,
      historyRowMask: `0x${historyRowMask.toString(16)}`,
      fullSessionHistoryRowMask: `0x${fullSessionHistoryRowMask.toString(16)}`,
      historyV6Types: [...historyV6Types].sort((a, b) => a - b),
      pendingV6HistoryBackfillMask: `0x${pendingV6HistoryBackfillMask.toString(16)}`,
    })
    if (!allHistory) return
    // A driver switch is followed by exactly this seek; keep the outgoing
    // driver's complete history so switching back to them is immediate.
    allLapsSnapshot = allLapsMode && !waitingForAllLapsHistory && !tablesFromDriverCache && telTable.length > 0
      ? { driver: currentPlaybackDriver, views: snapshotTables() }
      : null
    // Keep the currently published views intact while the worker extracts the
    // new prefix. Fresh post-seek rows accumulate separately and are merged by
    // the authoritative response.
    waitingForAllLapsHistory = true
    tablesFromDriverCache = false
    for (const table of Object.values(TABLE_OF_FAMILY)) table.clear()
  })

  window.telemetryBridge.onBatch((batchStr: string) => {
    if (additionalLoggingEnabled) {
      rendererDiagnostics.jsonBatches++
      rendererDiagnostics.jsonChars += batchStr.length
    }
    // A batch that carries one of the admitted rows may still be batched
    // together with old-cursor rows, so filter per row rather than admitting
    // the whole batch.
    let seekFiltered = false
    if (seekRendererPending) {
      if (!SEEK_PENDING_ROW_MARKERS.some(marker => batchStr.includes(marker))) return
      seekFiltered = true
    }
    let dirty = DirtySlice.None
    let start = 0
    while (start < batchStr.length) {
      let end = batchStr.indexOf('\n', start)
      if (end === -1) end = batchStr.length
      if (end > start) {
        try {
          const msg = JSON.parse(batchStr.slice(start, end)) as GatewayMsg
          if (additionalLoggingEnabled) {
            rendererDiagnostics.jsonRows++
            observeRendererRow(msg, 'telemetry-batch')
          }
          if (!seekFiltered || SEEK_PENDING_ROW_TYPES.has(msg.type)) {
            dirty |= dirtySliceFor(msg)
            handleMsg(msg)
          }
        }
        catch (e) {
          if (additionalLoggingEnabled) {
            rendererDiagnostics.jsonParseErrors++
            console.error('[telemetry-diagnostics][renderer] Failed to parse batch JSON:', {
              error: String(e),
              batchChars: batchStr.length,
              rowOffset: start,
              rowChars: end - start,
              rowPreview: batchStr.slice(start, Math.min(end, start + 300)),
            })
          } else {
            console.error('Failed to parse batch JSON:', e)
          }
        }
      }
      start = end + 1
    }
    recompute(dirty)
    if (additionalLoggingEnabled && dirty !== DirtySlice.None) rendererDiagnostics.recomputes++
  })

  window.telemetryBridge.on((raw) => {
    const msg = raw as GatewayMsg
    if (additionalLoggingEnabled) {
      rendererDiagnostics.singleRows++
      observeRendererRow(msg, 'telemetry')
    }
    handleMsg(msg)
    recompute(dirtySliceFor(msg))
    if (additionalLoggingEnabled) rendererDiagnostics.recomputes++
  })

  // Live Previous / Fastest answers: a JSON header with the lap's V6H1 payload.
  window.telemetryBridge.onLiveLapData((header, history) => {
    let msg: GatewayMsg
    try {
      msg = { ...JSON.parse(header), history } as GatewayMsg
    } catch (error) {
      console.error('Malformed live lap header:', error)
      return
    }
    handleMsg(msg)
  })

  window.telemetryBridge.onBinary((batch) => {
    if (additionalLoggingEnabled) {
      rendererDiagnostics.binaryBatches++
      rendererDiagnostics.binaryBytes += batch.byteLength
    }
    if (seekRendererPending) return
    let dirty = DirtySlice.None
    try {
      forEachDecodedBinaryRow(batch, row => {
        if (additionalLoggingEnabled) rendererDiagnostics.binaryRows++
        const msg = row as GatewayMsg
        if (additionalLoggingEnabled) observeRendererRow(msg, 'telemetry-binary')
        dirty |= dirtySliceFor(msg)
        handleMsg(msg)
      })
    } catch (e) {
      if (additionalLoggingEnabled) {
        rendererDiagnostics.binaryDecodeErrors++
        console.error('[telemetry-diagnostics][renderer] Failed to decode binary batch:', {
          error: String(e),
          bytes: batch.byteLength,
          firstBytesHex: binaryPreview(batch),
        })
      } else {
        console.error('Failed to decode binary batch:', e)
      }
    }
    recompute(dirty)
    if (additionalLoggingEnabled && dirty !== DirtySlice.None) rendererDiagnostics.recomputes++
  })

  // The lap the window was on when hidden; a restore that finds a different
  // lap knows laps were completed while hidden.
  document.addEventListener('visibilitychange', () => {
    if (document.visibilityState === 'hidden') {
      lapNumAtHide = lapNum
      // Main stops forwarding rows to a hidden window.
      invalidateWholeLiveLap()
    }
  })

}

startTelemetryBridge()
