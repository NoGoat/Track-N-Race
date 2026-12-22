import { app, BrowserWindow } from 'electron'
import * as fs from 'fs'
import * as path from 'path'
import { inspectBinaryBatch } from './binaryRows'
import { configStore as store } from './configStore'
import { normalizeTeamColorOverrides, type TeamColorOverrides } from './teamColors'
import { setTelemetryRetentionProvider } from './diagnostics'
import { loadBuiltinTrackMaps } from './builtinTrackMaps'
import {
  configurePairService,
  pairEngineConfig,
  receivePairServiceState,
  type NativePairEngine,
} from './pairHostAdapter'

type ProtocolOverride = 'auto' | 'f1_24' | 'f1_25' | 'f1_26'
interface UdpForwardTarget { address: string; port: number }
function storedTeamColorOverrides(): TeamColorOverrides {
  return normalizeTeamColorOverrides(store.get('teamColorOverrides', {}))
}

function storedUdpPort(): { port: number | null; error: string | null } {
  const port = Number(store.get('udp.port', 20777))
  if (Number.isInteger(port) && port >= 1 && port <= 65535) return { port, error: null }
  return {
    port: null,
    error: `Invalid saved UDP port: ${String(store.get('udp.port', 20777))}. Expected an integer from 1 to 65535.`,
  }
}

function storedForwardTargets(): UdpForwardTarget[] {
  if (!(store.get('udp.forwardingEnabled', false) as boolean)) return []
  const value = store.get('udp.forwardTargets', [])
  if (!Array.isArray(value)) return []
  return value.slice(0, 15).flatMap((item): UdpForwardTarget[] => {
    if (!item || typeof item !== 'object') return []
    const candidate = item as Record<string, unknown>
    const address = typeof candidate.address === 'string' ? candidate.address.trim() : ''
    const port = Number(candidate.port)
    return address && Number.isInteger(port) && port >= 1 && port <= 65535
      ? [{ address, port }]
      : []
  })
}

let lastStatus: { override: ProtocolOverride; detected: number | null; active: number | null } = {
  override: (store.get('udp.protocol', 'auto') as ProtocolOverride),
  detected: null,
  active: null,
}

// The full last protocol_status row (labels/cardColors/format/aero_mode), cached
// so a renderer that missed the one-shot emission can pull it on demand (e.g. on
// mount, or when it notices it's running on default/fallback labels). See
// requestStatus() below.
let lastStatusRow: Record<string, unknown> | null = null
// The engine pushes lap_measures only when a lap completes or the cursor or
// driver moves, so one sent while the window was hidden is restated on show.
let lastLapMeasuresRow: Record<string, unknown> | null = null

// Whether the renderer is currently visible (driven by the renderer's
// document.visibilityState via the page-visibility IPC). When it's
// hidden/minimized/occluded, Chromium background-throttles it, so continuing to
// push 60Hz telemetry just buffers in the IPC channel and janks hard on refocus.
// We pause forwarding the hot channels while hidden; the engine/recording keep
// running unaffected.
let rendererVisible = true
let additionalLoggingEnabled = store.get('debug.additionalLogging', false) === true

const DIAGNOSTIC_INTERVAL_MS = 10_000
interface BridgeDiagnostics {
  startedAt: number
  jsonCallbacks: number
  jsonBytes: number
  jsonRows: number
  jsonTypes: Record<string, number>
  lastJsonAt: number | null
  binaryCallbacks: number
  binaryBytes: number
  binaryRecords: number
  binaryTypes: Record<string, number>
  invalidBinaryBatches: number
  lastBinaryAt: number | null
  jsonForwardedBatches: number
  jsonHiddenBatches: number
  binaryForwardedBatches: number
  binaryHiddenBatches: number
  ipcSendTargets: number
}

function freshBridgeDiagnostics(): BridgeDiagnostics {
  return {
    startedAt: Date.now(),
    jsonCallbacks: 0, jsonBytes: 0, jsonRows: 0, jsonTypes: {}, lastJsonAt: null,
    binaryCallbacks: 0, binaryBytes: 0, binaryRecords: 0, binaryTypes: {},
    invalidBinaryBatches: 0, lastBinaryAt: null,
    jsonForwardedBatches: 0, jsonHiddenBatches: 0,
    binaryForwardedBatches: 0, binaryHiddenBatches: 0, ipcSendTargets: 0,
  }
}

let bridgeDiagnostics = freshBridgeDiagnostics()
let diagnosticTimer: ReturnType<typeof setInterval> | null = null
let activeUdpConfig: Record<string, unknown> | null = null
let warnedNoDatagrams = false
let warnedNoTelemetryOutput = false
let warnedZeroConsumerMask = false
let warnedMissingNativeDiagnostics = false

function increment(map: Record<string, number>, key: string, count = 1): void {
  map[key] = (map[key] ?? 0) + count
}

function observeJsonBatch(batch: string): { rows: number; types: Record<string, number> } {
  const types: Record<string, number> = {}
  let rows = 0
  let start = 0
  while (start < batch.length) {
    let end = batch.indexOf('\n', start)
    if (end === -1) end = batch.length
    if (end > start) {
      rows++
      const match = /"type"\s*:\s*"([^"]+)"/.exec(batch.slice(start, end))
      increment(types, match?.[1] ?? '<missing-type>')
    }
    start = end + 1
  }
  bridgeDiagnostics.jsonCallbacks++
  bridgeDiagnostics.jsonBytes += Buffer.byteLength(batch)
  bridgeDiagnostics.jsonRows += rows
  bridgeDiagnostics.lastJsonAt = Date.now()
  for (const [type, count] of Object.entries(types)) increment(bridgeDiagnostics.jsonTypes, type, count)
  if (bridgeDiagnostics.jsonCallbacks === 1) {
    console.info('[telemetry-diagnostics][main] first native JSON callback:', { bytes: Buffer.byteLength(batch), rows, types })
  }
  return { rows, types }
}

function summarizeV6StoredTypes(batch: string | null): Record<string, number> {
  const types: Record<string, number> = {}
  if (!batch) return types
  const marker = '"_v6_type":'
  let offset = 0
  while ((offset = batch.indexOf(marker, offset)) !== -1) {
    offset += marker.length
    let end = offset
    while (end < batch.length && batch.charCodeAt(end) >= 48 && batch.charCodeAt(end) <= 57) end++
    const type = batch.slice(offset, end)
    if (type) increment(types, type)
    offset = Math.max(end, offset + 1)
  }
  return types
}

function windowDiagnostics(): Array<Record<string, unknown>> {
  return BrowserWindow.getAllWindows().map(win => ({
    id: win.id,
    destroyed: win.isDestroyed(),
    visible: win.isVisible(),
    minimized: win.isMinimized(),
    focused: win.isFocused(),
    loading: win.webContents.isLoading(),
    crashed: win.webContents.isCrashed(),
    url: win.webContents.getURL(),
  }))
}

function logBridgeHealth(reason: string): void {
  if (!additionalLoggingEnabled) return
  const now = Date.now()
  let native: Record<string, unknown> | null = null
  let nativeError: string | null = null
  if (engine?.liveDiagnostics) {
    try {
      native = engine.liveDiagnostics() as Record<string, unknown>
      nativeError = String(engine.udpLastError?.() ?? '') || null
    } catch (error) {
      nativeError = `diagnostic snapshot failed: ${String(error)}`
    }
  } else if (engine && !warnedMissingNativeDiagnostics) {
    warnedMissingNativeDiagnostics = true
    console.warn('[telemetry-diagnostics][main] Native addon has no liveDiagnostics() method; the packaged addon may be stale.')
  }

  console.info('[telemetry-diagnostics][main] health:', {
    reason,
    elapsedMs: now - bridgeDiagnostics.startedAt,
    engineReady: Boolean(engine),
    udpConfig: activeUdpConfig,
    rendererVisible,
    activePlaybackFile: activeFilename(),
    protocol: lastStatus,
    native,
    nativeError,
    bridge: {
      ...bridgeDiagnostics,
      lastJsonAgeMs: bridgeDiagnostics.lastJsonAt == null ? null : now - bridgeDiagnostics.lastJsonAt,
      lastBinaryAgeMs: bridgeDiagnostics.lastBinaryAt == null ? null : now - bridgeDiagnostics.lastBinaryAt,
    },
    windows: windowDiagnostics(),
  })

  const datagrams = Number(native?.datagrams ?? -1)
  const produced = Number(native?.rowsProduced ?? 0) + Number(native?.binaryBytesProduced ?? 0)
  if (!warnedNoDatagrams && datagrams === 0 && now - bridgeDiagnostics.startedAt >= DIAGNOSTIC_INTERVAL_MS) {
    warnedNoDatagrams = true
    console.warn('[telemetry-diagnostics][main] Listener is bound but the native socket has received zero UDP datagrams. Check the game UDP destination IP/port, network interface, firewall, and whether UDP telemetry is enabled.')
  } else if (!warnedNoTelemetryOutput && datagrams > 0 && produced === 0) {
    warnedNoTelemetryOutput = true
    console.warn('[telemetry-diagnostics][main] UDP datagrams are reaching the native socket but the parser has produced no telemetry output. Inspect formats, packetIds, tooShort, unsupportedFormat, parserDropped, noOutput, and consumerRowMask in this snapshot.')
  }
  if (!warnedZeroConsumerMask && now - bridgeDiagnostics.startedAt >= DIAGNOSTIC_INTERVAL_MS && Number(native?.consumerRowMask ?? -1) === 0) {
    warnedZeroConsumerMask = true
    console.warn('[telemetry-diagnostics][main] Native consumerRowMask is still zero. The renderer has not declared any visible telemetry row requirements, so parsed output will be filtered before the N-API callbacks.')
  }
}

function startDiagnosticTimer(): void {
  if (diagnosticTimer) clearInterval(diagnosticTimer)
  if (!additionalLoggingEnabled) return
  bridgeDiagnostics = freshBridgeDiagnostics()
  warnedNoDatagrams = false
  warnedNoTelemetryOutput = false
  warnedZeroConsumerMask = false
  warnedMissingNativeDiagnostics = false
  diagnosticTimer = setInterval(() => logBridgeHealth('periodic'), DIAGNOSTIC_INTERVAL_MS)
  diagnosticTimer.unref?.()
}

function stopDiagnosticTimer(): void {
  if (!diagnosticTimer) return
  clearInterval(diagnosticTimer)
  diagnosticTimer = null
}

function configureAdditionalLogging(enabled: boolean): void {
  if (additionalLoggingEnabled === enabled) return
  additionalLoggingEnabled = enabled
  engine?.setDiagnosticsEnabled?.(enabled)
  if (enabled) {
    startDiagnosticTimer()
    if (engine) logBridgeHealth('additional-logging-enabled')
  } else {
    stopDiagnosticTimer()
  }
}

// Answers a live lap request: a live_lap_data / live_fastest_lap_data header
// (JSON) and the lap's chart families as a V6H1 payload.
type LiveLapCallback = (header: string, history: Uint8Array) => void

// The surface of protocol_parser.node (node_addon/addon.cpp) this module uses.
interface NativeEngine extends NativePairEngine {
  startUdp(): boolean
  /** Rebinds the listener in place; resolves with "" or the bind error. */
  restartUdp(port: number, bindAddress: string, forwardTargets: UdpForwardTarget[]): Promise<string>
  udpLastError?(): string
  destroy(): void
  flushRecording(): void
  setLogging(enabled: boolean, dir: string): void
  setRecordingScopes?(scopes: RecordingScopes): void
  setRecordingDiscard?(discard: RecordingDiscard): void
  setDiagnosticsEnabled?(enabled: boolean): void
  setNativeExceptionReporting?(enabled: boolean): void
  liveDiagnostics?(): unknown
  datagramsReceived?(): number
  telemetryRetention?(): Record<string, unknown> | null
  setDataRequirements(streamMask: number, historyMask: number, historyWindow: number, requestId: number,
    v6Types: number[], v6HistoryTypes: number[]): void
  liveGetFastestLap(requestId: number, done: LiveLapCallback): void
  liveGetLapData(requestId: number, lapNum: number, done: LiveLapCallback): void
  setLapHistoryCar(carIdx: number): void
  setHostVisible?(visible: boolean, sequence: number): void
  setOverride(value: ProtocolOverride): void
  teamColorCatalog(): string
  setTeamColorOverrides(overrides: TeamColorOverrides): void
  setStrategyMinimumStops(stops: number): void
  playerLoad(filePath: string): Promise<PlayerLoadResult>
  playerClose(): void
  playerPlay(): void
  playerPause(): void
  playerSeek(pct: number, allHistory: boolean, requestId: number, rowTypeMask: number, windowSeconds: number, mergedTime?: number): void
  playerSetMergedTimeline?(inputJson: string | null): void
  playerSetSpeed(mult: number): void
  playerSetDriver(driverIndex: number, useRecordedRows: boolean): Promise<void> | void
  playerSetFocusDriver(driverIndex: number): void
  playerGetLapData(lapNum: number, rowTypeMask: number): void
  playerGetAllLapsData(requestId: number, rowTypeMask: number): void
  playerGetWindowData(windowSeconds: number, requestId: number, rowTypeMask: number): void
  playerExportParquet(srcPath: string, destDir: string, onProgress: (pct: number, stage: string) => void): Promise<{ ok: boolean; folder?: string; error?: string }>
  analysisLoadFile(filePath: string): Promise<{ ok: boolean; error?: string; blocksJson: string; trackId?: number; trackName?: string; sessionType?: number; rpmAxisMax?: number }>
  /** Reads on a worker thread; older addon builds return the string directly. */
  analysisGetLapData(lapNum: number, rowTypeMask: number, secondary: boolean, driverIndex: number): Promise<string | null> | string | null
  /** The second file's lap as V6 column blocks; null without column history. Older addon builds lack it. */
  analysisLapHistory?(lapNum: number, rowTypeMask: number, driverIndex: number, v6Types: number[]): Promise<SecondaryLapHistory | null>
  /** The second file's newest row of each type at or before a time, as JSON lines. Older addon builds lack it. */
  analysisStream?(callback: (message: SecondaryStreamMessage) => void): void
  analysisSetStreaming?(enabled: boolean, driverIndex: number, longMask: number, longSeconds: number): void
  /** The car whose lap-times view is open on the second file (-1: none). Older addon builds lack it. */
  analysisSetLapHistoryCar?(carIdx: number): void
  /** The car selected in the second file's Standings tower (-1: none). Older addon builds lack it. */
  analysisSetFocusDriver?(driverIndex: number): void
  analysisSetRowMask?(rowMask: number): void
  /** A span of the second file's history as V6 column blocks; null without column history. Older addon builds lack it. */
  analysisCompareLaps(currentLapNum: number, currentSecondary: boolean, currentDriverIndex: number,
    comparisonLapNum: number, comparisonSecondary: boolean, comparisonDriverIndex: number, sectorDelta: boolean): Promise<string | null>
  analysisMap(mode: string, currentLapNum: number, currentSecondary: boolean, currentDriverIndex: number,
    comparisonLapNum: number, comparisonSecondary: boolean, comparisonDriverIndex: number): Promise<string | null>
  /** lap_trends JSON for the second file; older addon builds lack it. */
  /** The second file's tyre_sets at a time; older addon builds lack it. */
  /** Two files' laps on one timeline (merged_lap_timeline JSON); older addon builds lack it. */
  mergedLapTimeline?(inputJson: string): string
  /** tyre_wear_history JSON for the second file; older addon builds lack it. */
  analysisCloseFile(): void
  trackMapsAddBuiltins(maps: string[]): number
  trackMapsSetDirectory(directory: string): void
  trackMapsSetOptions(moddedMaps: boolean, generateMaps: boolean): void
  trackMapsCatalog(): string
  trackMapsGet(id: string): string
  trackMapsState(): string
  trackMapsPin(trackKey: string, mapId: string): void
  trackMapsRename(id: string, name: string): Promise<string>
  trackMapsDelete(id: string): Promise<string>
  trackMapsEdit(id: string, editJson: string): Promise<string>
  trackMapsImport(path: string): Promise<string>
  trackMapsExport(id: string, path: string): Promise<string>
  trackMapsGenerate(path: string): Promise<string>
  trackMapsResolveRecording(path: string): Promise<string>
}

// Replace ranges of a host restore flush (Engine::setHostVisible). Chart
// families replace [chartFrom, through]; race events replace
// [eventsFrom, through] when included.
interface HostRestoreRanges {
  chartFrom: number
  includesEvents: boolean
  eventsFrom: number
  through: number
  sessionChanged: boolean
}

interface NativeAddon {
  Engine: new (
    config: Record<string, unknown>,
    onBatch: (batch: string) => void,
    onBinaryBatch: (binBatch: Uint8Array) => void,
    onSeekFlush: (binary: Buffer | null, coldJson: string | null, currentLapStart: number, lapNum: number, allHistory: boolean,
      requestId: number, authoritativeSeek: boolean, rowTypeMask: number, historyStart: number, nativeError?: string,
      restore?: HostRestoreRanges) => void,
    onPairState: (publicJson: string, persistedJson: string) => void,
    onPairDiagnostic: (message: string) => void,
  ) => NativeEngine
  sweepTempFiles(): void
  recordSchemaJson(): string
  networkInterfacesJson?(): string
  firewallStatusJson?(port: number, programPath: string): Promise<string>
  firewallAllowProgram?(programPath: string): Promise<string>
  updateServiceUrl?(): string
  updateServiceOverridden?(): boolean
  updateQuietPeriodOver?(nowMs: number, sinceMs: number): boolean
  updateCheckPath?(product: string, os: string, arch: string, format: string, currentVersion: string): string
  updateInstallPath?(product: string, os: string, arch: string, format: string, currentVersion: string, version: string): string
  updateEvaluateJson?(response: string, product: string, os: string, arch: string, format: string, currentVersion: string): string
  updateCompareVersions?(left: string, right: string): number | null
  updateVerifyFile?(path: string, sha512: string, size: number): Promise<string>
}

/** The self-update entry points of the addon (tnrp/Updates.h). */
export type NativeUpdates = Required<Pick<NativeAddon,
  'updateServiceUrl' | 'updateServiceOverridden' | 'updateQuietPeriodOver' | 'updateCheckPath' | 'updateInstallPath' |
  'updateEvaluateJson' | 'updateCompareVersions' | 'updateVerifyFile'>>

let engine: NativeEngine | null = null
let nextDataRequirementsRequestId = 0
let rendererStreamMask = 0xFFFFFFFF
// False until the renderer first declares its requirements; until then a new
// engine stays closed.
let rendererRequirementsDeclared = false
let rendererV6Types: number[] = []
let rendererV6HistoryTypes: number[] = []
let rendererHistoryMask = 0
let rendererHistoryWindow = 0
let unsubLogging: Array<() => void> = []

// ── Playback (driven by the C++ engine's player, see tnrp::Engine) ──────────
// The native engine owns the clock/index/seek logic and streams rows through
// the same JSON/binary channels as live telemetry; this layer only tracks the
// loaded file, adapts playback_state to the renderer's shape, and forwards the
// binary seek flush.
export interface PlaybackState {
  isPlaying: boolean
  speed: number
  progressPct: number
  currentTime: number   // absolute session_time (start_time + relative cursor)
  totalTime: number
  filename: string | null
  /** The open recording's full path (filename is its base name). */
  filePath: string | null
  isScanning: boolean
  /** Lap-synced playback (two files): the engine's merged clock. */
  mergedTime?: number
}

/** One tick of file B's row stream (SecondaryStream in the addon). */
export interface SecondaryStreamMessage {
  json: string
  binary?: Uint8Array
  /** B's session time, its followed car's lap there and where that lap started. */
  time: number
  lapNum: number
  lapStart: number
  /**
   * A jump: the lap's history from lapStart to `time` (column blocks) comes
   * first, and the longer families' from longFrom (SecondaryStream::configure).
   */
  flush?: boolean
  history?: Uint8Array
  longHistory?: Uint8Array
  longFrom?: number
  /** Before V6 (no column history): the same spans as packed hot rows and JSON, as A's seek flush. */
  historyBinary?: Uint8Array
  historyJson?: string
}

let activeFilePath: string | null = null
let onPlaybackState: ((state: PlaybackState) => void) | null = null
let nextPlaybackRequestId = 0
let latestSeekRequestId = 0
type SeekForwardPhase = 'idle' | 'waiting-flush' | 'waiting-renderer'
let seekForwardPhase: SeekForwardPhase = 'idle'
let seekForwardRequestId = 0
let seekBufferedBinary: Uint8Array[] = []
let seekBufferedJson: string[] = []
let seekBufferedBytes = 0
const MAX_SEEK_FORWARD_BYTES = 64 * 1024 * 1024

function resetSeekForwarding(): void {
  seekForwardPhase = 'idle'
  seekForwardRequestId = 0
  seekBufferedBinary = []
  seekBufferedJson = []
  seekBufferedBytes = 0
}

function trimSeekForwardBuffer(): void {
  while (seekBufferedBytes > MAX_SEEK_FORWARD_BYTES && seekBufferedBinary.length > 0) {
    seekBufferedBytes -= seekBufferedBinary[0].byteLength
    seekBufferedBinary.shift()
  }
  while (seekBufferedBytes > MAX_SEEK_FORWARD_BYTES && seekBufferedJson.length > 0) {
    seekBufferedBytes -= Buffer.byteLength(seekBufferedJson[0])
    seekBufferedJson.shift()
  }
}

function bufferSeekJson(batch: string): void {
  seekBufferedJson.push(batch)
  seekBufferedBytes += Buffer.byteLength(batch)
  trimSeekForwardBuffer()
}

function bufferSeekBinary(batch: Uint8Array): void {
  // Each batch is its own Buffer from the addon, so it is kept as it is.
  seekBufferedBinary.push(batch)
  seekBufferedBytes += batch.byteLength
  trimSeekForwardBuffer()
}

function mainTelemetryRetentionDiagnostics(): Record<string, unknown> {
  const seekBinaryBytes = seekBufferedBinary.reduce((total, batch) => total + batch.byteLength, 0)
  const seekJsonBytes = seekBufferedJson.reduce((total, batch) => total + Buffer.byteLength(batch), 0)
  let nativeTransit: Record<string, unknown> | null = null
  try {
    const snapshot = engine?.telemetryRetention?.()
    if (snapshot && typeof snapshot === 'object' && !Array.isArray(snapshot)) nativeTransit = snapshot
  } catch {
    // Native diagnostics are best-effort and must not interfere with forwarding.
  }
  const nativeTransitBytes = typeof nativeTransit?.retained_bytes === 'number' &&
    Number.isFinite(nativeTransit.retained_bytes)
    ? nativeTransit.retained_bytes
    : 0
  const nativeLiveHistory = nativeTransit?.live_history &&
    typeof nativeTransit.live_history === 'object' &&
    !Array.isArray(nativeTransit.live_history)
    ? nativeTransit.live_history as Record<string, unknown>
    : null
  const nativeLiveHistoryBytes = typeof nativeLiveHistory?.retained_bytes === 'number' &&
    Number.isFinite(nativeLiveHistory.retained_bytes)
    ? nativeLiveHistory.retained_bytes
    : 0
  const nativeTransitDetails = nativeTransit ? { ...nativeTransit } : null
  if (nativeTransitDetails) delete nativeTransitDetails.live_history
  const retainedBytes = seekBinaryBytes + seekJsonBytes + nativeTransitBytes +
    nativeLiveHistoryBytes

  return {
    sampled_at: new Date().toISOString(),
    mode: activeFilePath ? 'playback' : 'realtime',
    retained_bytes: retainedBytes,
    byte_basis: 'retained Buffer/string payload bytes, reserved native transit payload bytes, estimated native engine-cache/writer/Strategy allocation capacity, and estimated native live-history allocation capacity; transient allocation activity is reported separately',
    renderer_visible: rendererVisible,
    seek_forward: {
      phase: seekForwardPhase,
      request_id: seekForwardRequestId,
      binary_batches: seekBufferedBinary.length,
      json_batches: seekBufferedJson.length,
      binary_bytes: seekBinaryBytes,
      json_bytes: seekJsonBytes,
      retained_bytes: seekBinaryBytes + seekJsonBytes,
      tracked_bytes: seekBufferedBytes,
      limit_bytes: MAX_SEEK_FORWARD_BYTES,
    },
    native_transit: nativeTransitDetails,
    native_live_history: nativeLiveHistory,
  }
}

setTelemetryRetentionProvider(mainTelemetryRetentionDiagnostics)

function releaseSeekForwarding(requestId: number): void {
  if (seekForwardPhase !== 'waiting-renderer' || requestId !== seekForwardRequestId) return
  const binary = seekBufferedBinary.length > 0 ? Buffer.concat(seekBufferedBinary) : null
  const json = seekBufferedJson.join('')
  resetSeekForwarding()
  // A hidden renderer drops these; the engine rebuilds them on show.
  if (!rendererVisible) return
  for (const win of BrowserWindow.getAllWindows()) {
    if (win.isDestroyed()) continue
    if (binary?.length) win.webContents.send('telemetry-binary', binary)
    if (json) win.webContents.send('telemetry-batch', json)
  }
}

function activeFilename(): string | null {
  return activeFilePath ? path.basename(activeFilePath) : null
}

// The engine's latest playback_state for the open clip, so main's own state
// updates (the end of a load) keep its position and duration instead of
// zeroing them.
let lastEngineState: Partial<PlaybackState> | null = null

function emitPlaybackState(state: Partial<PlaybackState>): void {
  if (!onPlaybackState) return
  onPlaybackState({
    isPlaying: false,
    speed: 1,
    progressPct: 0,
    currentTime: 0,
    totalTime: 0,
    filename: activeFilename(),
    filePath: activeFilePath,
    isScanning: false,
    ...state,
  })
}

// The addon already coalesces hot rows with at most one native-to-JS flush in
// flight. Forward each real batch unchanged so display data keeps the engine's
// session_time values and no synthetic samples can cross lap boundaries.
function forwardBinary(batch: Uint8Array): void {
  if (additionalLoggingEnabled) {
    const buffer = Buffer.from(batch)
    const inspection = inspectBinaryBatch(buffer)
    bridgeDiagnostics.binaryCallbacks++
    bridgeDiagnostics.binaryBytes += buffer.length
    bridgeDiagnostics.binaryRecords += inspection.records
    bridgeDiagnostics.lastBinaryAt = Date.now()
    increment(bridgeDiagnostics.binaryTypes, 'telemetry', inspection.telemetry)
    increment(bridgeDiagnostics.binaryTypes, 'motion', inspection.motion)
    increment(bridgeDiagnostics.binaryTypes, 'positions', inspection.positions)
    increment(bridgeDiagnostics.binaryTypes, 'motion_ex', inspection.motionEx)
    increment(bridgeDiagnostics.binaryTypes, 'record', inspection.sampleRecords)
    if (!inspection.valid) {
      bridgeDiagnostics.invalidBinaryBatches++
      console.error('[telemetry-diagnostics][main] invalid packed binary batch:', inspection)
    }
    if (bridgeDiagnostics.binaryCallbacks === 1) {
      console.info('[telemetry-diagnostics][main] first native binary callback:', inspection)
    }
  }
  if (seekForwardPhase === 'waiting-flush') return
  if (seekForwardPhase === 'waiting-renderer') {
    bufferSeekBinary(batch)
    return
  }
  if (rendererVisible) {
    for (const win of BrowserWindow.getAllWindows()) {
      if (!win.isDestroyed()) {
        win.webContents.send('telemetry-binary', batch)
        if (additionalLoggingEnabled) bridgeDiagnostics.ipcSendTargets++
      }
    }
    if (additionalLoggingEnabled) bridgeDiagnostics.binaryForwardedBatches++
  } else {
    if (additionalLoggingEnabled) bridgeDiagnostics.binaryHiddenBatches++
  }
}

function broadcast(row: Record<string, unknown>): void {
  for (const win of BrowserWindow.getAllWindows()) {
    if (!win.isDestroyed()) {
      win.webContents.send('telemetry', row)
      if (additionalLoggingEnabled) bridgeDiagnostics.ipcSendTargets++
    }
  }
}

// Per-lap comparison payloads are immutable indexed reads, not rows from the
// playback cursor. A request can race an in-progress seek; ordinary JSON is
// deliberately discarded while that seek waits for its authoritative flush,
// but discarding playback_lap_data leaves the renderer with no dependency
// change that would necessarily request it again. Forward only these safe rows
// in an isolated batch and keep the old-cursor rows behind the barrier.
function forwardIndexedLapDataDuringSeek(batch: string): void {
  if (!batch.includes('"type":"playback_lap_data"')) return
  let indexedRows = ''
  let start = 0
  while (start < batch.length) {
    let end = batch.indexOf('\n', start)
    if (end === -1) end = batch.length
    if (end > start) {
      const rowStr = batch.slice(start, end)
      if (rowStr.includes('"type":"playback_lap_data"')) {
        indexedRows += rowStr
        indexedRows += '\n'
      }
    }
    start = end + 1
  }
  if (!indexedRows) return
  for (const win of BrowserWindow.getAllWindows()) {
    if (!win.isDestroyed()) win.webContents.send('telemetry-batch', indexedRows)
  }
}

function handleRow(row: Record<string, unknown>): void {
  const type = row.type as string

  if (type === 'protocol_status') {
    lastStatus = {
      override: (row.override as ProtocolOverride) ?? 'auto',
      detected: (row.detected_format as number) ?? null,
      active: (row.active_format as number) ?? null,
    }
    lastStatusRow = row
    if (additionalLoggingEnabled) {
      console.info('[telemetry-diagnostics][main] protocol status:', {
        override: lastStatus.override,
        detected: lastStatus.detected,
        active: lastStatus.active,
        aeroMode: row.aero_mode ?? null,
        gameYear: (row.capabilities as Record<string, unknown> | undefined)?.gameYear ?? null,
      })
    }
    if (lastStatus.override === 'auto' && lastStatus.detected != null) {
      store.set('udp.lastDetectedProtocol', lastStatus.detected)
    }
    broadcast(row)
    return
  }

  broadcast(row)
}

// Playback control rows intercepted from the engine's JSON batch (they also
// flow through to the renderer inside the batch, which ignores the ones it
// doesn't know).
function handlePlaybackRow(row: Record<string, unknown>): void {
  const type = row.type as string
  if (type === 'playback_state') {
    const total = (row.total_time as number) ?? 0
    const current = (row.current_time as number) ?? 0
    lastEngineState = {
      isPlaying: !!row.playing,
      speed: (row.speed as number) ?? 1,
      progressPct: total > 0 ? current / total : 0,
      currentTime: ((row.start_time as number) ?? 0) + current,
      totalTime: total,
      mergedTime: typeof row.merged_time === 'number' ? row.merged_time : undefined,
    }
    emitPlaybackState(lastEngineState)
  } else if (type === 'playback_close') {
    activeFilePath = null
    lastEngineState = null
    emitPlaybackState({})   // paused, no file
  }
}

interface RecordingError {
  operation: string
  message: string
  path: string
}

function handleRecordingError(row: Record<string, unknown>): void {
  const error: RecordingError = {
    operation: typeof row.operation === 'string' ? row.operation : 'unknown operation',
    message: typeof row.message === 'string' ? row.message : 'Unknown recording error',
    path: typeof row.path === 'string' ? row.path : '',
  }
  // initializeDiagnostics() captures console.error and writes it to the
  // per-launch main.log before forwarding it to the original console.
  console.error('[recording] Native writer error:', error)
  for (const win of BrowserWindow.getAllWindows()) {
    if (!win.isDestroyed()) win.webContents.send('recording-error', error)
  }
}

// Which drivers each session category records (tnrp::RecordingScope).
export type RecordingScope = 'all_drivers' | 'driver_only' | 'both' | 'ask'
export interface RecordingScopes {
  practice: RecordingScope
  qualifying: RecordingScope
  race: RecordingScope
  timeTrial: RecordingScope
}
const RECORDING_SCOPES: readonly RecordingScope[] = ['all_drivers', 'driver_only', 'both', 'ask']

function storedRecordingScopes(): RecordingScopes {
  const read = (key: string): RecordingScope => {
    const value = store.get(`logging.scope.${key}`, 'all_drivers')
    return RECORDING_SCOPES.includes(value as RecordingScope) ? value as RecordingScope : 'all_drivers'
  }
  return {
    practice: read('practice'),
    qualifying: read('qualifying'),
    race: read('race'),
    timeTrial: read('timeTrial'),
  }
}

// Which finished recordings are deleted (tnrp::RecordingDiscard).
export interface RecordingDiscard {
  rule: 'never' | 'no_complete_lap' | 'shorter_than'
  minimumSeconds: number
}

// The engine keeps every file for a rule it does not know and clamps the seconds.
function storedRecordingDiscard(): RecordingDiscard {
  const seconds = Number(store.get('logging.discard.seconds', 60))
  return {
    rule: store.get('logging.discard.rule', 'never') as RecordingDiscard['rule'],
    minimumSeconds: Number.isFinite(seconds) ? seconds : 60,
  }
}

// An Ask-scope recording finished with both files on disk; the renderer asks
// which to keep. Only paths the engine reported here can ever be deleted.
export type RecordingChoice = 'driver_only' | 'all_drivers' | 'both'
export interface PendingRecordingChoice {
  id: number
  allPath: string
  driverPath: string
  sessionName: string
  trackName: string
}
const pendingRecordingChoices = new Map<number, PendingRecordingChoice>()
let nextRecordingChoiceId = 1

function handleRecordingFinished(row: Record<string, unknown>): void {
  const text = (value: unknown): string => typeof value === 'string' ? value : ''
  const allPath = text(row.all_path)
  const driverPath = text(row.driver_path)
  console.info('[recording] Finished:', {
    reason: text(row.reason), allPath, driverPath, discarded: row.discarded_paths,
  })
  if (row.ask !== true || !allPath || !driverPath) return
  const choice: PendingRecordingChoice = {
    id: nextRecordingChoiceId++,
    allPath,
    driverPath,
    sessionName: text(row.session_name),
    trackName: text(row.track_name),
  }
  pendingRecordingChoices.set(choice.id, choice)
  for (const win of BrowserWindow.getAllWindows()) {
    if (!win.isDestroyed()) win.webContents.send('recording-choice', choice)
  }
}

export function getPendingRecordingChoices(): PendingRecordingChoice[] {
  return [...pendingRecordingChoices.values()]
}

export async function resolveRecordingChoice(id: number, choice: RecordingChoice): Promise<boolean> {
  const pending = pendingRecordingChoices.get(id)
  if (!pending) return false
  pendingRecordingChoices.delete(id)
  const discard = choice === 'driver_only' ? pending.allPath
    : choice === 'all_drivers' ? pending.driverPath
    : null
  if (!discard) return true
  try {
    await fs.promises.unlink(discard)
  } catch (err) {
    if ((err as NodeJS.ErrnoException).code === 'ENOENT') return true
    console.error('[recording] Could not delete the discarded recording:', discard, err)
    for (const win of BrowserWindow.getAllWindows()) {
      if (!win.isDestroyed()) {
        win.webContents.send('recording-error', {
          operation: 'delete',
          message: 'The recording you chose not to keep could not be deleted.',
          path: discard,
        })
      }
    }
    return false
  }
  return true
}

let addonModule: NativeAddon | null = null
function loadAddon(): NativeAddon {
  // Try to load the N-API module
  // Electron's require correctly handles ASAR unpacking for .node files automatically.
  if (addonModule) return addonModule
  if (process.env.TNR_SIMULATE_BRIDGE_FAILURE === '1') {
    throw new Error(
      'Simulated native telemetry addon load failure (TNR_SIMULATE_BRIDGE_FAILURE=1)'
    )
  }
  const p = path.join(app.getAppPath(), 'node_addon', 'build', 'Release', 'protocol_parser.node')
  if (additionalLoggingEnabled) {
    let addonFile: Record<string, unknown> = { path: p, exists: false }
    try {
      const stat = fs.statSync(p)
      addonFile = { path: p, exists: true, bytes: stat.size, modifiedAt: stat.mtime.toISOString() }
    } catch (error) {
      addonFile = { ...addonFile, statError: String(error) }
    }
    console.info('[telemetry-diagnostics][main] loading native addon:', addonFile)
  }
  // eslint-disable-next-line @typescript-eslint/no-require-imports -- a native .node addon only loads through require
  const loaded = require(p) as NativeAddon
  if (additionalLoggingEnabled) {
    console.info('[telemetry-diagnostics][main] native addon exports:', Object.keys(loaded).sort())
  }
  addonModule = loaded
  return loaded
}

function pushLogging(): void {
  if (engine) {
    const enabled = store.get('logging.enabled', false) as boolean
    const dir = store.get('logging.directory', '') as string
    const scopes = storedRecordingScopes()
    const discard = storedRecordingDiscard()
    if (additionalLoggingEnabled) {
      console.info('[telemetry-diagnostics][main] applying recording settings:', { enabled, directory: dir || '<default>', scopes, discard })
    }
    // These first, so a file the logging change opens or closes already follows them.
    engine.setRecordingScopes?.(scopes)
    engine.setRecordingDiscard?.(discard)
    engine.setLogging(enabled, dir)
  }
}

export interface BridgeStartResult {
  /** The addon or engine failed to load; nothing native is available. */
  bridgeError: string | null
  /** The engine is up but the UDP port is not bound. */
  udpError: string | null
}

export function startBridge(): BridgeStartResult {
  if (engine) return { bridgeError: null, udpError: null }
  additionalLoggingEnabled = store.get('debug.additionalLogging', false) === true

  try {
    const addon = loadAddon()
    const { port: storedPort, error: portError } = storedUdpPort()
    const validPort = storedPort !== null
    // An invalid port leaves the engine unbound, like a failed bind below.
    let udpError: string | null = portError
    if (udpError) console.error('[udp]', udpError)
    const config = {
      format: store.get('udp.protocol', 'auto'),
      // The addon rejects out-of-range ports; leave its default in place.
      ...(validPort ? { port: storedPort } : {}),
      bindAddress: store.get('udp.bindAddress', '0.0.0.0'),
      forwardTargets: storedForwardTargets(),
      strategyMinimumStops: 1,
      teamColorOverrides: storedTeamColorOverrides(),
      // Playback fast path: hot playback rows arrive on the binary channel
      // unchanged, with seeks delivered via the dedicated flush callback.
      binaryPlayback: true,
      sparseV6Playback: true,
      columnarV6History: true,
      ...pairEngineConfig(),
    }

    activeUdpConfig = { ...config }
    if (additionalLoggingEnabled) {
      console.info('[telemetry-diagnostics][main] constructing native engine:', {
        config,
        storedLastDetectedProtocol: store.get('udp.lastDetectedProtocol', null),
        forwardingEnabled: store.get('udp.forwardingEnabled', false),
      })
      console.info(`[udp] Starting listener on ${String(config.bindAddress || '0.0.0.0')}:${config.port}`)
    }

    const pairDiagnosticCallback = (message: string): void => {
      if (additionalLoggingEnabled) console.info('[pair-native]', message)
    }
    engine = new addon.Engine(config, (batch: string) => {
      if (additionalLoggingEnabled) observeJsonBatch(batch)
      // Skip forwarding to a hidden renderer; playback delivers its cold rows
      // through this channel too, so it's a high-volume path worth gating —
      // except one-shot playback control rows, which must never be dropped.
      const forwardWhileHidden =
        batch.includes('"type":"playback_lap_blocks"') ||
        // Indexed Analysis lap payloads are one-shot request responses. Dropping
        // one during the minimize/restore visibility race permanently leaves
        // that lap marked as requested in the renderer, so comparisons and
        // sector metadata never recover. They are immutable and safe to send
        // while hidden, just like the load metadata above.
        batch.includes('"type":"playback_lap_data"') ||
        batch.includes('"type":"playback_loaded"') ||
        batch.includes('"type":"playback_close"') ||
        batch.includes('"type":"track_map"') ||
        batch.includes('"type":"track_maps_changed"')
      const forwardDriverLapCatalogDuringSeek =
        batch.includes('"type":"playback_lap_blocks"')
      if (seekForwardPhase === 'waiting-flush') {
        forwardIndexedLapDataDuringSeek(batch)
      }
      if (seekForwardPhase === 'waiting-renderer' && !forwardWhileHidden) {
        bufferSeekJson(batch)
      } else if ((seekForwardPhase !== 'waiting-flush' || forwardDriverLapCatalogDuringSeek) &&
                 (rendererVisible || forwardWhileHidden)) {
        let targets = 0
        for (const win of BrowserWindow.getAllWindows()) {
          if (!win.isDestroyed()) {
            win.webContents.send('telemetry-batch', batch)
            if (additionalLoggingEnabled) targets++
          }
        }
        if (additionalLoggingEnabled) {
          bridgeDiagnostics.jsonForwardedBatches++
          bridgeDiagnostics.ipcSendTargets += targets
        }
      } else {
        if (additionalLoggingEnabled) bridgeDiagnostics.jsonHiddenBatches++
      }

      // Control-row interception (always runs, visible or not): protocol_status
      // feeds the label cache; playback_state/playback_close drive the
      // playback-state channel and the local playback bookkeeping.
      if (batch.includes('"type":"protocol_status"') ||
          batch.includes('"type":"playback_state"') ||
          batch.includes('"type":"playback_close"') ||
          batch.includes('"type":"lap_measures"') ||
          batch.includes('"type":"recording_error"') ||
          batch.includes('"type":"recording_finished"')) {
        let start = 0
        while (start < batch.length) {
          let end = batch.indexOf('\n', start)
          if (end === -1) end = batch.length
          if (end > start) {
            const rowStr = batch.slice(start, end)
            if (rowStr.includes('"type":"protocol_status"')) {
              handleRow(JSON.parse(rowStr))
            } else if (rowStr.startsWith('{"type":"lap_measures"')) {
              try { lastLapMeasuresRow = JSON.parse(rowStr) } catch { /* malformed row: skip it */ }
            } else if (rowStr.includes('"type":"recording_error"')) {
              try { handleRecordingError(JSON.parse(rowStr)) } catch (e) {
                console.error('[recording] Failed to parse native writer error:', e, rowStr)
              }
            } else if (rowStr.includes('"type":"recording_finished"')) {
              try { handleRecordingFinished(JSON.parse(rowStr)) } catch (e) {
                console.error('[recording] Failed to parse finished recording:', e, rowStr)
              }
            } else if (rowStr.includes('"type":"playback_state"') ||
                       rowStr.includes('"type":"playback_close"')) {
              if (rowStr.includes('"type":"playback_close"')) lastLapMeasuresRow = null
              try { handlePlaybackRow(JSON.parse(rowStr)) } catch { /* malformed row: skip it */ }
            }
          }
          start = end + 1
        }
      }
    }, (binBatch: Uint8Array) => {
      forwardBinary(binBatch)
    }, (binary: Buffer | null, coldJson: string | null, currentLapStart: number, lapNum: number, allHistory: boolean, requestId: number, authoritativeSeek: boolean, rowTypeMask: number, historyStart: number, nativeError?: string, restore?: HostRestoreRanges) => {
      if (additionalLoggingEnabled) {
        console.info('[playback-debug] native-history-flush-callback', {
          requestId,
          authoritativeSeek,
          allHistory,
          rowTypeMask: `0x${(rowTypeMask >>> 0).toString(16)}`,
          historyStart,
          currentLapStart,
          lapNum,
          restore,
          binaryBytes: binary?.byteLength ?? 0,
          coldJsonBytes: coldJson ? Buffer.byteLength(coldJson) : 0,
          v6Types: summarizeV6StoredTypes(coldJson),
          latestSeekRequestId,
          seekForwardRequestId,
          seekForwardPhase,
        })
      }
      if (nativeError) {
        console.error('[native-callback]', nativeError)
        broadcast({ type: 'playback_seek_flush_failed', requestId })
        if (requestId === seekForwardRequestId) resetSeekForwarding()
        return
      }
      // Superseded scrubs are discarded before the large payload crosses IPC
      // or is decoded into renderer objects.
      // Authoritative scrubs supersede one another. History-family requests are
      // additive and may complete out of order; accept all of them unless a
      // newer authoritative seek/load invalidated their timeline.
      if (authoritativeSeek) {
        if (requestId !== 0 && requestId !== latestSeekRequestId) return
        if (requestId !== 0 && requestId === seekForwardRequestId)
          seekForwardPhase = 'waiting-renderer'
      } else if (requestId !== 0 && requestId <= latestSeekRequestId) return
      try {
        broadcast({ type: 'playback_seek_flush_bin', binary, coldJson, currentLapStart, lapNum, allHistory, requestId, authoritativeSeek, rowTypeMask, historyStart, ...(restore ? { restore } : {}) })
      } catch (error) {
        console.error('[bridge] Failed to forward playback seek history:', error)
        // Never leave the renderer's AL publication gate closed if IPC rejects
        // a payload. It can resume from the post-seek stream and retry later.
        broadcast({ type: 'playback_seek_flush_failed', requestId })
        if (requestId === seekForwardRequestId) resetSeekForwarding()
      }
    }, (publicJson: string, persistedJson: string) => {
      receivePairServiceState(publicJson, persistedJson)
    }, pairDiagnosticCallback)

    // File B's rows at its playhead, streamed like A's (SecondaryStream in
    // the addon) and forwarded on their own channel.
    engine.analysisStream?.((message: SecondaryStreamMessage) => {
      // A flush carries the history the stream continues from: never dropped.
      if (!rendererVisible && !message.flush) return
      for (const win of BrowserWindow.getAllWindows())
        if (!win.isDestroyed()) win.webContents.send('analysis-batch', message)
    })
    engine.setDiagnosticsEnabled?.(additionalLoggingEnabled)
    engine.setNativeExceptionReporting?.(
      store.get('debug.nodeApiExceptions', false) === true)
    // An engine created after the renderer mounted starts with no
    // subscriptions; the renderer only declares them again when they change.
    if (rendererRequirementsDeclared) applyAggregateDataRequirements()
    if (lapHistoryCar !== null) engine.setLapHistoryCar(lapHistoryCar)
    // A failed bind leaves the engine running unbound: file analysis, playback
    // and pairing still work, and the error is reported as UDP status only.
    if (!udpError && !engine.startUdp()) {
      udpError = engine.udpLastError?.() || 'Failed to start the UDP listener.'
      console.error(`[udp] Listener failed on ${String(config.bindAddress || '0.0.0.0')}:${config.port}: ${udpError}`)
    }
    configurePairService(engine)
    configureTrackMaps()
    if (additionalLoggingEnabled && !udpError) {
      console.info(`[udp] Listener bound on ${String(config.bindAddress || '0.0.0.0')}:${config.port}`)
      startDiagnosticTimer()
      logBridgeHealth('listener-started')
    }
    pushLogging()
    
    // Listen for logging changes
    unsubLogging = [
      store.onDidChange('logging.enabled', () => pushLogging()),
      store.onDidChange('logging.directory', () => pushLogging()),
      store.onDidChange('logging.scope', () => pushLogging()),
      store.onDidChange('logging.discard', () => pushLogging()),
      store.onDidChange('debug.additionalLogging', value => configureAdditionalLogging(value === true)),
      store.onDidChange('debug.nodeApiExceptions', value =>
        engine?.setNativeExceptionReporting?.(value === true)),
      store.onDidChange(TRACK_MAPS_MODDED_KEY, () => configureTrackMaps()),
      store.onDidChange(TRACK_MAPS_GENERATE_KEY, () => configureTrackMaps()),
    ]

    return { bridgeError: null, udpError }
  } catch (err) {
    console.error('[bridge] Failed to load N-API addon:', err)
    const bridgeError = err instanceof Error
      ? err.stack || `${err.name}: ${err.message}`
      : String(err)
    return { bridgeError, udpError: null }
  }
}

export function stopBridge(forceProcessExit = false): void {
  if (engine && additionalLoggingEnabled) logBridgeHealth('bridge-stopping')
  stopDiagnosticTimer()
  for (const unsub of unsubLogging) unsub()
  unsubLogging = []
  resetSeekForwarding()
  activeFilePath = null
  activeUdpConfig = null
  if (engine) {
    // Skip the orderly flush/player-close path when the process is about to
    // exit, but still destroy the addon while its N-API environment is valid.
    // Leaving the wrapper alive until Node environment teardown lets its
    // finalizer call a thread-safe JS callback after libuv has started shutting
    // down, which aborts the process on macOS.
    if (forceProcessExit) {
      engine.destroy()
      engine = null
      return
    }
    // Synchronous native barrier: preserve queued rows and the rolling buffer
    // before teardown, even though Engine destruction also finalizes the stream.
    engine.flushRecording()
    engine.playerClose()
    engine.destroy()
    engine = null
  }
}

let recordingFlushInProgress = false
export function flushRecording(): boolean {
  if (!engine || recordingFlushInProgress) return false
  recordingFlushInProgress = true
  try {
    engine.flushRecording()
    return true
  } finally {
    recordingFlushInProgress = false
  }
}

// ── Player API (thin wrappers over the C++ engine's player) ─────────────────

export function setOnPlaybackState(cb: (state: PlaybackState) => void): void {
  onPlaybackState = cb
}

export interface PlayerLoadResult { ok: boolean; error?: string }

export async function playerLoad(filePath: string): Promise<PlayerLoadResult> {
  // Invalidate workers belonging to the previously loaded timeline.
  latestSeekRequestId = ++nextPlaybackRequestId
  resetSeekForwarding()
  if (!engine) return { ok: false, error: 'The playback engine is not available.' }
  // Loading over an already-open clip: close it first so the renderer clears
  // its playback buffers (playback_close) before the new clip's rows arrive.
  if (activeFilePath) engine.playerClose()
  activeFilePath = filePath
  lastEngineState = null
  emitPlaybackState({ isScanning: true })
  let result: PlayerLoadResult
  try {
    result = await engine.playerLoad(filePath)   // async: decompress+index off-thread
  } catch (err) {
    console.error('[bridge] playerLoad failed:', err)
    result = { ok: false, error: err instanceof Error ? err.message : String(err) }
  }
  if (!result.ok) {
    activeFilePath = null
    emitPlaybackState({})
    return result
  }
  // Clears the scanning flag deterministically. The engine's own playback_state
  // row (intercepted above) can arrive before this or after it; when it came
  // first, its position and duration are kept. Zeroing them left the renderer
  // with no duration until the next engine state (the first play), and the
  // two-file timeline cannot seek without one.
  // (Set by handlePlaybackRow during the await; TypeScript still narrows it to null here.)
  const engineState = lastEngineState as Partial<PlaybackState> | null
  emitPlaybackState({ ...engineState, isScanning: false })
  return result
}

// A V6 driver switch runs on a native worker (it rebuilds the lap catalog).
// Seeks and history requests read the playback timeline, so they wait for any
// pending switch to land; otherwise they could extract the previous driver.
let driverSwitch: Promise<void> = Promise.resolve()
function afterDriverSwitch(run: () => void): void {
  void driverSwitch.then(run, run)
}

export function playerPlay(): void { engine?.playerPlay() }
export function playerPause(): void { engine?.playerPause() }
export function playerSeek(pct: number, allHistory = false, rowTypeMask = 0xFFFFFFFF, windowSeconds = 0, mergedTime?: number): void {
  const requestId = ++nextPlaybackRequestId
  latestSeekRequestId = requestId
  if (!engine) {
    resetSeekForwarding()
    return
  }
  seekForwardPhase = 'waiting-flush'
  seekForwardRequestId = requestId
  seekBufferedBinary = []
  seekBufferedJson = []
  seekBufferedBytes = 0
  if (additionalLoggingEnabled) {
    console.info(`[playback-debug] ${new Date().toISOString()} main-player-seek ${JSON.stringify({
      progress: pct,
      allHistory,
      windowSeconds,
      requestId,
      rowTypeMask: `0x${(rowTypeMask >>> 0).toString(16)}`,
      rendererV6HistoryTypes,
      latestDataRequirementsRequestId: nextDataRequirementsRequestId,
      engineReady: Boolean(engine),
    })}`)
  }
  const target = engine
  // Lap-synced playback (two files): the seek is to that merged time.
  const merged = typeof mergedTime === 'number' && Number.isFinite(mergedTime) ? mergedTime : undefined
  afterDriverSwitch(() => merged !== undefined
    ? target.playerSeek(pct, allHistory, requestId, rowTypeMask >>> 0, Math.max(0, windowSeconds), merged)
    : target.playerSeek(pct, allHistory, requestId, rowTypeMask >>> 0, Math.max(0, windowSeconds)))
}
/**
 * Lap-synced playback with the second file (the engine's merged clock), from
 * the timeline input the renderer builds (mergedLapTimeline's); null ends it.
 */
export function playerSetMergedTimeline(inputJson: string | null): void {
  engine?.playerSetMergedTimeline?.(typeof inputJson === 'string' && inputJson.length > 0 ? inputJson : null)
}
export function playerSeekInstalled(requestId: number): void {
  releaseSeekForwarding(requestId)
}
export function playerSetSpeed(mult: number): void { engine?.playerSetSpeed(mult) }
export function playerSetDriver(driverIndex: number, useRecordedRows = false): void {
  if (!engine) return
  const target = engine
  driverSwitch = driverSwitch
    .then(() => target.playerSetDriver(driverIndex, useRecordedRows))
    .catch((error: unknown) => console.error('[bridge] playerSetDriver failed:', error))
}
export function playerSetFocusDriver(driverIndex: number): void {
  if (!engine || !Number.isSafeInteger(driverIndex)) return
  const target = engine
  // Ordered behind a pending driver switch, which re-primes the same lanes.
  afterDriverSwitch(() => target.playerSetFocusDriver(driverIndex))
}
export function playerGetLapData(lapNum: number, rowTypeMask = 0xFFFFFFFF): void {
  engine?.playerGetLapData(lapNum, rowTypeMask >>> 0)
}
export function playerGetAllLapsData(rowTypeMask = 0xFFFFFFFF): void {
  const requestId = ++nextPlaybackRequestId
  if (additionalLoggingEnabled) {
    console.info('[playback-debug] main-history-request', {
      mode: 'all-laps', requestId,
      rowTypeMask: `0x${(rowTypeMask >>> 0).toString(16)}`,
      latestDataRequirementsRequestId: nextDataRequirementsRequestId,
      rendererV6HistoryTypes,
    })
  }
  const target = engine
  if (target) afterDriverSwitch(() => target.playerGetAllLapsData(requestId, rowTypeMask >>> 0))
}
export function playerGetWindowData(windowSeconds: number, rowTypeMask = 0xFFFFFFFF): void {
  const requestId = ++nextPlaybackRequestId
  if (additionalLoggingEnabled) {
    console.info('[playback-debug] main-history-request', {
      mode: windowSeconds > 0 ? 'finite-window' : 'current-lap', requestId,
      windowSeconds: Math.max(0, windowSeconds),
      rowTypeMask: `0x${(rowTypeMask >>> 0).toString(16)}`,
      latestDataRequirementsRequestId: nextDataRequirementsRequestId,
      rendererV6HistoryTypes,
    })
  }
  const target = engine
  if (target) afterDriverSwitch(() => target.playerGetWindowData(Math.max(0, windowSeconds), requestId, rowTypeMask >>> 0))
}
export function playerSetDataRequirements(streamMask = 0xFFFFFFFF, historyMask = 0,
                                          windowSeconds = 0, v6Types: number[] = [],
                                          v6HistoryTypes: number[] = []): void {
  rendererRequirementsDeclared = true
  rendererStreamMask = streamMask >>> 0
  rendererHistoryMask = historyMask >>> 0
  rendererHistoryWindow = Math.max(-1, windowSeconds)
  rendererV6Types = [...new Set(v6Types.filter(value => Number.isInteger(value) && value > 0 && value <= 24))]
  rendererV6HistoryTypes = [...new Set(v6HistoryTypes.filter(value => Number.isInteger(value) && value > 0 && value <= 24))]
  applyAggregateDataRequirements()
}

function applyAggregateDataRequirements(): void {
  const requestId = ++nextDataRequirementsRequestId
  if (additionalLoggingEnabled) {
    console.info('[telemetry-diagnostics][main] renderer data requirements:', {
      requestId,
      streamMask: rendererStreamMask,
      streamMaskHex: `0x${rendererStreamMask.toString(16).padStart(8, '0')}`,
      historyMask: rendererHistoryMask,
      historyMaskHex: `0x${rendererHistoryMask.toString(16).padStart(8, '0')}`,
      windowSeconds: rendererHistoryWindow,
      v6Types: rendererV6Types,
      v6HistoryTypes: rendererV6HistoryTypes,
      engineReady: Boolean(engine),
    })
  }
  engine?.setDataRequirements(rendererStreamMask,
    rendererHistoryMask, rendererHistoryWindow, requestId, rendererV6Types, rendererV6HistoryTypes)
}

// A live lap answer: its JSON header and the lap's V6H1 payload, sent on a
// channel of its own so the bytes never travel inside JSON. Immutable, so it
// is delivered while hidden too: a dropped answer would leave the lap marked
// as requested in the renderer.
const forwardLiveLap: LiveLapCallback = (header, history) => {
  for (const win of BrowserWindow.getAllWindows()) {
    if (!win.isDestroyed()) win.webContents.send('live-lap-data', header, history)
  }
}

export function liveGetFastestLap(requestId: number): void {
  engine?.liveGetFastestLap(requestId, forwardLiveLap)
}
export function liveGetLapData(requestId: number, lapNum: number): void {
  engine?.liveGetLapData(requestId, lapNum, forwardLiveLap)
}
export function playerClose(): void {
  console.log(`[close-trace] ${new Date().toISOString()} bridge playerClose entry`)
  latestSeekRequestId = ++nextPlaybackRequestId
  resetSeekForwarding()
  console.log(`[close-trace] ${new Date().toISOString()} bridge calling native playerClose`)
  engine?.playerClose()
  console.log(`[close-trace] ${new Date().toISOString()} bridge native playerClose returned`)
}

export async function analysisLoadFile(filePath: string): Promise<{ ok: boolean; error?: string; data?: unknown; trackId?: number; trackName?: string; sessionType?: number; rpmAxisMax?: number }> {
  if (!engine) return { ok: false, error: 'The telemetry engine is not available.' }
  try {
    const result = await engine.analysisLoadFile(filePath)
    if (!result.ok) return result
    return { ok: true, data: JSON.parse(result.blocksJson), trackId: result.trackId, trackName: result.trackName, sessionType: result.sessionType, rpmAxisMax: result.rpmAxisMax }
  } catch (err) {
    return { ok: false, error: err instanceof Error ? err.message : String(err) }
  }
}

// The car whose lap-times view is open (-1 when closed). The engine then pushes
// its driver_lap_history row on the ordinary row channel whenever it changes.
let lapHistoryCar: number | null = null

export function setLapHistoryCar(carIdx: number): void {
  if (!Number.isSafeInteger(carIdx)) return
  lapHistoryCar = carIdx
  engine?.setLapHistoryCar(carIdx)
}

export async function analysisGetLapData(
  lapNum: number,
  rowTypeMask = 0xFFFFFFFF,
  source: 'file1' | 'file2' = 'file2',
  driverIndex = -1,
): Promise<unknown | null> {
  const json = await analysisGetLapDataJson(lapNum, rowTypeMask, source, driverIndex)
  if (!json) return null
  try {
    return JSON.parse(json)
  } catch {
    return null
  }
}

/** Two files' laps on one timeline, as merged_lap_timeline JSON (null without the addon call). */
export function mergedLapTimelineJson(inputJson: string): string | null {
  return engine?.mergedLapTimeline?.(inputJson) || null
}

/** One of the second file's laps as V6 column blocks (the history format a seek delivers). */
export interface SecondaryLapHistory {
  lapNum: number
  startSessionTime: number
  endSessionTime: number
  rowTypeMask: number
  history: Uint8Array
  /** The lap's map, built by libtnrp (tnrp/LapProgress.h). */
  progressMap?: { t: Float64Array; elapsedMs: Float64Array; distance: Float64Array }
}

/**
 * The second file's lap `lapNum` for one of its cars (-1: its recorded player)
 * as column blocks, read on a worker thread and passed on as bytes: no JSON is
 * built or parsed. `v6Types` limits it to those V6 fields (the page's, as
 * file A's history is); empty reads every field of the families in the mask.
 * Null when the file has no column history (not V6), the lap is not in it, or
 * the addon predates this call.
 */
export async function analysisLapHistory(
  lapNum: number, rowTypeMask: number, driverIndex: number, v6Types: number[] = [],
): Promise<SecondaryLapHistory | null> {
  if (!engine?.analysisLapHistory) return null
  const types = Array.isArray(v6Types) ? v6Types.filter(value => Number.isInteger(value) && value > 0 && value <= 24) : []
  const result = await engine.analysisLapHistory(lapNum, rowTypeMask >>> 0, driverIndex, types)
  if (!result || !(result.history instanceof Uint8Array) || result.history.byteLength === 0) return null
  return result
}

/**
 * Whether a page shows file B's streamed rows; the car followed in B (-1: its
 * recorded player); and the families B's longer windows show (row type bits)
 * with how far back (seconds; -1 the whole race; 0 none). The engine's merged
 * clock places B on the playhead.
 */
export function analysisSetStreaming(enabled: boolean, driverIndex: number, longMask: number, longSeconds: number): void {
  engine?.analysisSetStreaming?.(enabled === true, Number.isInteger(driverIndex) ? driverIndex : -1,
    Number.isFinite(longMask) ? longMask >>> 0 : 0, Number.isFinite(longSeconds) ? longSeconds : 0)
}

/**
 * The row families the open page shows from the second file (row type bits),
 * as setDataRequirements' stream mask for the open one: B's stream reads and
 * sends only those.
 */
export function analysisSetRowMask(rowMask: number): void {
  if (!Number.isFinite(rowMask)) return
  engine?.analysisSetRowMask?.(rowMask >>> 0)
}

/**
 * The car whose lap-times view is open on the second file (-1: none), as
 * setLapHistoryCar for the open one: B's stream pushes its driver_lap_history.
 */
export function analysisSetLapHistoryCar(carIdx: number): void {
  engine?.analysisSetLapHistoryCar?.(Number.isInteger(carIdx) ? carIdx : -1)
}

/**
 * The car selected in the second file's Standings tower (-1: none), as
 * playerSetFocusDriver for the open one: B's stream then carries its private
 * status (ERS, fuel, DRS, brake bias).
 */
export function analysisSetFocusDriver(driverIndex: number): void {
  engine?.analysisSetFocusDriver?.(Number.isSafeInteger(driverIndex) ? driverIndex : -1)
}

/**
 * The lap's playback_lap_data JSON, unparsed. The renderer parses it once, as
 * it does playback laps, instead of main parsing it and IPC cloning the object.
 */
export async function analysisGetLapDataJson(
  lapNum: number,
  rowTypeMask = 0xFFFFFFFF,
  source: 'file1' | 'file2' = 'file2',
  driverIndex = -1,
): Promise<string | null> {
  if (!engine) return null
  return (await engine.analysisGetLapData(
    lapNum, rowTypeMask >>> 0, source === 'file2', driverIndex)) || null
}

export async function analysisMap(
  mode: 'dominance' | 'ers' | 'harvest' | 'inputs' | 'speed' | 'braking',
  currentLapNum: number,
  currentSource: 'file1' | 'file2',
  currentDriverIndex: number,
  comparisonLapNum: number | null,
  comparisonSource: 'file1' | 'file2',
  comparisonDriverIndex: number,
): Promise<unknown | null> {
  if (!engine) return null
  const json = await engine.analysisMap(
    mode,
    currentLapNum,
    currentSource === 'file2',
    currentDriverIndex,
    comparisonLapNum ?? -1,
    comparisonSource === 'file2',
    comparisonDriverIndex,
  )
  if (!json) return null
  try {
    return JSON.parse(json)
  } catch {
    return null
  }
}

export async function analysisCompareLaps(
  currentLapNum: number,
  currentSource: 'file1' | 'file2',
  currentDriverIndex: number,
  comparisonLapNum: number,
  comparisonSource: 'file1' | 'file2',
  comparisonDriverIndex: number,
  sectorDelta: boolean,
): Promise<unknown | null> {
  if (!engine) return null
  const json = await engine.analysisCompareLaps(
    currentLapNum,
    currentSource === 'file2',
    currentDriverIndex,
    comparisonLapNum,
    comparisonSource === 'file2',
    comparisonDriverIndex,
    sectorDelta,
  )
  if (!json) return null
  try {
    return JSON.parse(json)
  } catch {
    return null
  }
}

export function analysisCloseFile(): void {
  engine?.analysisCloseFile()
}

export function getActiveFilePath(): string | null {
  return activeFilePath
}

// Reclaim stale decompression temps from prior runs (either app). Called once
// at startup after the single-instance lock is held.
export function sweepTempFiles(): void {
  try {
    loadAddon().sweepTempFiles()
  } catch (err) {
    console.error('[bridge] temp sweep failed:', err)
  }
}

// ── First-time setup (tnrp/NetworkSetup.h) ──────────────────────────────────

export interface NetworkInterfaceInfo {
  name: string
  kind: 'wifi' | 'ethernet' | 'other' | 'virtual' | 'loopback'
  address: string
}

export interface FirewallStatus {
  supported: boolean
  enabled: boolean
  publicNetwork: boolean
  privateNetwork: boolean
  domainNetwork: boolean
  allowed: 'yes' | 'no' | 'unknown'
  blockRule: boolean
  error: string
}

const UNSUPPORTED_FIREWALL: FirewallStatus = {
  supported: false, enabled: false, publicNetwork: false, privateNetwork: false, domainNetwork: false,
  allowed: 'unknown', blockRule: false, error: '',
}

// The record field tables the renderer decodes binary batches by.
export function recordSchemaJson(): string {
  return loadAddon().recordSchemaJson()
}

export function listNetworkInterfaces(): NetworkInterfaceInfo[] {
  try {
    const json = loadAddon().networkInterfacesJson?.()
    return json ? JSON.parse(json) as NetworkInterfaceInfo[] : []
  } catch (error) {
    console.error('[setup] network interface listing failed:', error)
    return []
  }
}

export async function getFirewallStatus(port: number): Promise<FirewallStatus> {
  try {
    const json = await loadAddon().firewallStatusJson?.(port, process.execPath)
    return json ? { ...UNSUPPORTED_FIREWALL, ...JSON.parse(json) as Partial<FirewallStatus> } : UNSUPPORTED_FIREWALL
  } catch (error) {
    console.error('[setup] firewall status failed:', error)
    return { ...UNSUPPORTED_FIREWALL, error: String(error) }
  }
}

// "" on success, "cancelled" when the UAC prompt is declined, otherwise an error.
export async function allowThroughFirewall(): Promise<string> {
  try {
    const allow = loadAddon().firewallAllowProgram
    return allow ? await allow(process.execPath) : 'Firewall changes are not available in this build.'
  } catch (error) {
    console.error('[setup] firewall allow failed:', error)
    return String(error)
  }
}

// null when the addon cannot load or predates self-update.
export function nativeUpdates(): NativeUpdates | null {
  try {
    const addon = loadAddon()
    if (!addon.updateServiceUrl || !addon.updateServiceOverridden || !addon.updateQuietPeriodOver || !addon.updateCheckPath ||
        !addon.updateInstallPath || !addon.updateEvaluateJson || !addon.updateCompareVersions || !addon.updateVerifyFile) return null
    return addon as NativeUpdates
  } catch (error) {
    console.error('[updates] native addon unavailable:', error)
    return null
  }
}

export interface UdpProbe {
  available: boolean
  running: boolean
  datagrams: number
  accepted: number
  lastFormat: number
}

// Live listener counters for the setup connection check. The datagram count
// comes from the engine's always-on counter: liveDiagnostics' own count only
// runs while additional logging is on.
export function udpProbe(): UdpProbe {
  const snapshot = engine?.liveDiagnostics?.() as Record<string, unknown> | undefined
  if (!snapshot) return { available: false, running: false, datagrams: 0, accepted: 0, lastFormat: 0 }
  const num = (value: unknown) => typeof value === 'number' && Number.isFinite(value) ? value : 0
  return {
    available: true,
    running: snapshot.udpRunning === true,
    datagrams: num(engine?.datagramsReceived?.()),
    accepted: num(snapshot.accepted),
    lastFormat: num(snapshot.lastIncomingFormat),
  }
}

export function exportSessionParquet(
  srcPath: string,
  destDir: string,
  onProgress?: (pct: number, stage: string) => void
): Promise<{ ok: boolean; folder?: string; error?: string }> {
  if (!engine) return Promise.resolve({ ok: false, error: 'engine not started' })
  return engine.playerExportParquet(srcPath, destDir, onProgress ?? (() => {}))
}

export function setOverride(value: ProtocolOverride): void {
  if (additionalLoggingEnabled) {
    console.info('[telemetry-diagnostics][main] protocol override changed:', { previous: lastStatus.override, next: value, engineReady: Boolean(engine) })
  }
  store.set('udp.protocol', value)
  if (engine) engine.setOverride(value)
}

export function getTeamColorConfig(): {
  catalog: Record<string, Array<{ id: number; name: string; color: string; group: string }>>
  overrides: TeamColorOverrides
} {
  let catalog = {}
  if (engine) {
    try { catalog = JSON.parse(engine.teamColorCatalog()) } catch { /* engine catalog unavailable: overrides only */ }
  }
  return { catalog, overrides: storedTeamColorOverrides() }
}

export function setTeamColorOverrides(value: unknown): void {
  const normalized = normalizeTeamColorOverrides(value)
  store.set('teamColorOverrides', normalized)
  if (engine) engine.setTeamColorOverrides(normalized)
}

export function setStrategyMinimumStops(value: number): void {
  const stops = Math.min(8, Math.max(0, Math.trunc(Number(value) || 0)))
  if (engine) engine.setStrategyMinimumStops(stops)
}

// Renderer-initiated pull: re-broadcast the last known full protocol_status so a
// window that missed the one-shot emission (or fell back to default labels) can
// recover the catalog. No-op until the engine has emitted at least one status.
export function requestStatus(): void {
  if (additionalLoggingEnabled) {
    console.info('[telemetry-diagnostics][main] renderer requested protocol status:', { cached: Boolean(lastStatusRow), protocol: lastStatus })
  }
  if (lastStatusRow) broadcast(lastStatusRow)
}

// Renderer visibility gate: pause IPC while the window is hidden/minimized/
// occluded. Nothing is cached here. On show the engine rebuilds what the
// renderer missed from its live history (or the recording) and sends one
// restore flush, plus the current state of the subscribed families.
let hostVisibilitySequence = 0

export function setRendererVisible(visible: boolean): void {
  const wasVisible = rendererVisible
  if (additionalLoggingEnabled && visible !== wasVisible) {
    console.info('[telemetry-diagnostics][main] renderer visibility changed:', { previous: wasVisible, next: visible })
  }
  rendererVisible = visible
  if (visible === wasVisible) return
  // Open the gate before the engine restores, so rows newer than the restore
  // reach the renderer and the restore covers everything older.
  engine?.setHostVisible?.(visible, ++hostVisibilitySequence)
  if (visible && lastStatusRow) broadcast(lastStatusRow)
  if (visible && lastLapMeasuresRow) broadcast(lastLapMeasuresRow)
}

export function isRendererVisible(): boolean { return rendererVisible }

export function getProtocolConfig(): {
  override: ProtocolOverride; detected: number | null; lastDetected: number | null; active: number | null
} {
  return {
    override: lastStatus.override,
    detected: lastStatus.detected,
    lastDetected: (store.get('udp.lastDetectedProtocol', null) as number | null),
    active: lastStatus.active,
  }
}

// Applies the saved port, bind address and forwarding destinations by
// rebinding the running engine's listener. The engine itself stays: its live
// session, the renderer's subscriptions, an open recording and paired devices
// are untouched. Resolves with the error, or null once bound.
async function applyUdpSettings(): Promise<string | null> {
  // No engine (the addon failed to load earlier): starting the bridge binds it.
  if (!engine) {
    const { bridgeError, udpError } = startBridge()
    return bridgeError ?? udpError
  }
  const { port, error } = storedUdpPort()
  if (port === null) return error
  const bindAddress = String(store.get('udp.bindAddress', '0.0.0.0'))
  const forwardTargets = storedForwardTargets()
  if (additionalLoggingEnabled) {
    console.info(`[udp] Restarting listener on ${bindAddress || '0.0.0.0'}:${port}`)
  }
  const target = engine
  const nativeError = await target.restartUdp(port, bindAddress, forwardTargets)
  if (engine === target) activeUdpConfig = { ...activeUdpConfig, port, bindAddress, forwardTargets }
  if (nativeError) {
    console.error(`[udp] Listener failed on ${bindAddress || '0.0.0.0'}:${port}: ${nativeError}`)
    return nativeError
  }
  if (additionalLoggingEnabled) console.info(`[udp] Listener bound on ${bindAddress || '0.0.0.0'}:${port}`)
  return null
}

// Restarts run one at a time, each reading the settings saved when it starts.
let udpRestartQueue: Promise<unknown> = Promise.resolve()

export function restartUdp(): Promise<string | null> {
  const restart = udpRestartQueue.then(() => applyUdpSettings())
  udpRestartQueue = restart.catch(() => undefined)
  return restart
}

// ── Track maps (tnrp/TrackMaps.h) ───────────────────────────────────────────
// libtnrp chooses, generates and stores maps; this layer hands it the bundled
// maps and the user folder, and turns the renderer's requests into calls.

const TRACK_MAPS_MODDED_KEY = 'maps.modded'
const TRACK_MAPS_GENERATE_KEY = 'maps.generate'

export interface TrackMapSettings { modded: boolean; generate: boolean }
export interface TrackMapResult { ok: boolean; id: string; error: string }

// The engine the bundled maps were last given to; a bridge restart makes a new one.
let builtinTrackMapsEngine: NativeEngine | null = null

export function trackMapsDirectory(): string {
  return path.join(app.getPath('userData'), 'maps')
}

export function getTrackMapSettings(): TrackMapSettings {
  return {
    modded: store.get(TRACK_MAPS_MODDED_KEY, false) === true,
    generate: store.get(TRACK_MAPS_GENERATE_KEY, false) === true,
  }
}

export function setTrackMapSettings(settings: Partial<TrackMapSettings>): TrackMapSettings {
  if (typeof settings.modded === 'boolean') store.set(TRACK_MAPS_MODDED_KEY, settings.modded)
  if (typeof settings.generate === 'boolean') store.set(TRACK_MAPS_GENERATE_KEY, settings.generate)
  // store.onDidChange reconfigures the engine.
  return getTrackMapSettings()
}

function configureTrackMaps(): void {
  const target = engine
  if (!target) return
  const settings = getTrackMapSettings()
  target.trackMapsSetDirectory(trackMapsDirectory())
  target.trackMapsSetOptions(settings.modded, settings.modded && settings.generate)
  if (settings.modded && builtinTrackMapsEngine !== target) {
    builtinTrackMapsEngine = target
    void loadBuiltinTrackMaps().then(maps => {
      if (engine === target) target.trackMapsAddBuiltins(maps)
    }).catch(error => {
      builtinTrackMapsEngine = null
      console.error('[maps] Failed to load the built-in maps:', error)
    })
  }
}

function parseTrackMapResult(json: string): TrackMapResult {
  try {
    const value = JSON.parse(json) as Partial<TrackMapResult>
    return { ok: value.ok === true, id: value.id ?? '', error: value.error ?? '' }
  } catch {
    return { ok: false, id: '', error: 'The map engine is not available.' }
  }
}

export function trackMapsCatalog(): unknown {
  try { return JSON.parse(engine?.trackMapsCatalog() ?? '{}') } catch { return { maps: [], pins: {} } }
}

// A saved map's file contents, or null.
export function trackMapsGet(id: string): unknown | null {
  const json = engine?.trackMapsGet(id) ?? ''
  if (!json) return null
  try { return JSON.parse(json) } catch { return null }
}

// The live session's or loaded recording's last "track_map" row, or null.
export function trackMapsState(): unknown | null {
  const json = engine?.trackMapsState() ?? ''
  if (!json) return null
  try { return JSON.parse(json) } catch { return null }
}

export function trackMapsPin(trackKey: string, mapId: string): void {
  engine?.trackMapsPin(trackKey, mapId)
  broadcastTrackMapsChanged()
}

function broadcastTrackMapsChanged(): void {
  broadcast({ type: 'track_maps_changed' })
}

async function trackMapChange(call: (target: NativeEngine) => Promise<string>): Promise<TrackMapResult> {
  if (!engine) return { ok: false, id: '', error: 'The map engine is not available.' }
  const result = parseTrackMapResult(await call(engine))
  if (result.ok) broadcastTrackMapsChanged()
  return result
}

export function trackMapsRename(id: string, name: string): Promise<TrackMapResult> {
  return trackMapChange(target => target.trackMapsRename(id, name))
}

// What Edit Map changes (tnrp::TrackMapEdit).
export interface TrackMapEdit {
  display_name?: string
  track_name?: string
  circuit_name?: string
  rotation_deg?: number
}

export function trackMapsEdit(id: string, edit: TrackMapEdit): Promise<TrackMapResult> {
  return trackMapChange(target => target.trackMapsEdit(id, JSON.stringify(edit)))
}

export function trackMapsDelete(id: string): Promise<TrackMapResult> {
  return trackMapChange(target => target.trackMapsDelete(id))
}

export function trackMapsImport(filePath: string): Promise<TrackMapResult> {
  return trackMapChange(target => target.trackMapsImport(filePath))
}

export async function trackMapsExport(id: string, filePath: string): Promise<TrackMapResult> {
  if (!engine) return { ok: false, id, error: 'The map engine is not available.' }
  return parseTrackMapResult(await engine.trackMapsExport(id, filePath))
}

// The engine announces a generated map itself (track_maps_changed).
export async function trackMapsGenerate(filePath: string): Promise<TrackMapResult> {
  if (!engine) return { ok: false, id: '', error: 'The map engine is not available.' }
  return parseTrackMapResult(await engine.trackMapsGenerate(filePath))
}

// The map a recording opened in Analysis uses, as a "track_map" row, or null.
export async function trackMapsResolveRecording(filePath: string): Promise<unknown | null> {
  if (!engine) return null
  const json = await engine.trackMapsResolveRecording(filePath)
  if (!json) return null
  try { return JSON.parse(json) } catch { return null }
}
