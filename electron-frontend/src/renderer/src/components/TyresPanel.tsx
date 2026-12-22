import { useState, useMemo, useCallback, useRef, memo, Fragment } from 'react'
import FileSplit from '../app/components/FileSplit'
import { flushSync } from 'react-dom'
import { Maximize2, Minimize2 } from 'lucide-react'
import type { AlignedTable, TyreSetsMsg, TyreSetEntry, TelemetryRow, DamageRow } from '../types'
import { useLabels } from '../lib/labels'
import { tyreCompoundColor, dryTyreCompoundOrder } from '../lib/tyreCompounds'
import TyreTrendCharts from './TyreTrendCharts'
import type { ColumnView } from '../lib/columnStore'
import { WheelCard, secondaryCornerProps, useSecondaryCornerValues, type TyreCardViews } from './ThermalPanel'
import { useColorFn } from '../lib/cards'
import { useSize } from '../hooks/useSize'
import type { TyreYAxisGroupState } from '../lib/graphSections'
import { useChartCoordinates } from '../lib/chartCoordinates'
import FileTableCards, { type FileTableCard } from './FileTableCards'
import { usePrimaryHeader, useSecondaryLive, type FileHeaderCell } from '../lib/secondaryLive'
import { useSecondaryTyreSets } from '../app/hooks/useSecondaryTyreSets'
import type { TyresAllocationView, TyresPageLayout } from '../app/appConfig'

interface Props {
  tyreSets:      TyreSetsMsg | null
  latest:        TelemetryRow | null
  damage:        DamageRow | null
  damageHistory: ColumnView<DamageRow>
  telemetry:     ColumnView<TelemetryRow>
  tyreWearMode:  'wear' | 'life'
  isDark:        boolean
  visibleGraphs: { surfaceTemp: boolean; innerTemp: boolean; brakeTemp: boolean; tyreLife: boolean }
  graphViews?:   { surfaceTemp?: 'chart' | 'table'; innerTemp?: 'chart' | 'table'; brakeTemp?: 'chart' | 'table'; tyreLife?: 'chart' | 'table' }
  cardViews?:    TyreCardViews
  sessionType:   number | null
  windowSeconds?: number
  yAxis:          TyreYAxisGroupState
  chartLayout?:   TyresPageLayout
  /** Show the allocation as the list or the rack; with two files, the list puts the files side by side. */
  allocationView?: TyresAllocationView
}

const EMPTY_HISTORY: AlignedTable = [new Float64Array(0)]
const EMPTY_CORNER_HISTORIES: Record<'fl' | 'fr' | 'rl' | 'rr', AlignedTable> = {
  fl: EMPTY_HISTORY, fr: EMPTY_HISTORY, rl: EMPTY_HISTORY, rr: EMPTY_HISTORY,
}

const CORNERS = ['fl', 'fr', 'rl', 'rr'] as const
type Corner = typeof CORNERS[number]
type TyresViewTransition = {
  ready: Promise<unknown>
  finished: Promise<unknown>
  skipTransition?: () => void
}

function useCornerHistories(telemetry: ColumnView<TelemetryRow>, enabled: Record<Corner, boolean>, skip: boolean): Record<Corner, AlignedTable> {
  return useMemo(() => {
    if (skip) return EMPTY_CORNER_HISTORIES
    const requested = CORNERS.filter(corner => enabled[corner])
    if (requested.length === 0) return EMPTY_CORNER_HISTORIES
    const n = telemetry.length
    const ts = new Float64Array(n)
    const histories = { ...EMPTY_CORNER_HISTORIES }
    for (const corner of requested) histories[corner] = [ts, new Float64Array(n), new Float64Array(n), new Float64Array(n)]
    for (let i = 0; i < n; i++) {
      ts[i] = telemetry.time(i)
      for (const corner of requested) {
        const history = histories[corner]
        ;(history[1] as Float64Array)[i] = telemetry.num(`tyre_temp_surface_${corner}`, i)
        ;(history[2] as Float64Array)[i] = telemetry.num(`tyre_temp_inner_${corner}`, i)
        ;(history[3] as Float64Array)[i] = telemetry.num(`brake_temp_${corner}`, i)
      }
    }
    return histories
  }, [telemetry, enabled, skip])
}

const WET_COMPOUNDS = new Set([7, 8, 15])


const SESSION_LABELS: Record<number, string> = {
  0: '—', 1: 'FP1', 2: 'FP2', 3: 'FP3', 4: 'Q1', 5: 'Q2', 6: 'Q3', 7: 'Race',
}

const WET_SORT: Record<number, number> = { 7: 0, 8: 1 }

function sortDry(a: TyreSetEntry, b: TyreSetEntry) {
  const ao = dryTyreCompoundOrder(a.actual_compound, a.visual_compound)
  const bo = dryTyreCompoundOrder(b.actual_compound, b.visual_compound)
  return ao !== bo ? ao - bo : a.idx - b.idx
}

function sortWet(a: TyreSetEntry, b: TyreSetEntry) {
  const ao = WET_SORT[a.actual_compound] ?? 2
  const bo = WET_SORT[b.actual_compound] ?? 2
  return ao !== bo ? ao - bo : a.idx - b.idx
}

function getSessionOrder(sessType: number): number {
  if (sessType >= 1 && sessType <= 3) return sessType; // FP1=1, FP2=2, FP3=3
  if (sessType === 4) return 3; // Short Practice -> FP3 slot
  if (sessType === 5) return 4; // Q1
  if (sessType === 6) return 5; // Q2
  if (sessType === 7) return 6; // Q3
  if (sessType >= 8 && sessType <= 9) return 6; // Other Qualis -> Q3 slot
  if (sessType === 10) return 4; // Sprint Shootout 1 -> Q1 slot
  if (sessType === 11) return 5; // Sprint Shootout 2 -> Q2 slot
  if (sessType === 12) return 6; // Sprint Shootout 3 -> Q3 slot
  if (sessType >= 13 && sessType <= 14) return 6; // Other Sprint Shootouts -> Q3 slot
  return 7; // Race, Sprint Race, Time Trial, etc. -> Race slot (7)
}

function getStatus(s: TyreSetEntry, sessionType: number | null): 'FITTED' | 'NEW' | 'USED' | 'RESERVED' | 'RETURNED' {
  if (s.fitted)                    return 'FITTED'
  if (s.available && s.wear === 0) return 'NEW'
  if (s.available && s.wear > 0)   return 'USED'
  
  // If unavailable:
  if (sessionType !== null) {
    const currentOrder = getSessionOrder(sessionType);
    if (s.recommended_session > currentOrder) {
      return 'RESERVED';
    }
  } else {
    // Fallback: recommended session is Q1 (4) or later
    if (s.recommended_session >= 4) {
      return 'RESERVED';
    }
  }
  
  return 'RETURNED'
}

const AllocationWearBar = memo(function AllocationWearBar({ pct, isDark = true }: { pct: number; isDark?: boolean }) {
  const color = useColorFn(null, null, isDark)('wear', pct) ?? '#888'
  return (
    <div className="w-full h-1.5 bg-[var(--border)] rounded-full overflow-hidden">
      <div className="h-full rounded-full transition-all" style={{ width: `${Math.min(pct, 100)}%`, background: color }} />
    </div>
  )
})

/** `dense`: the two-file list's half-width rows, with tighter padding and gaps so the wear bar keeps its room. */
const SetRow = memo(function SetRow({ set, isDark = true, sessionType, dense = false }: { set: TyreSetEntry; isDark?: boolean; sessionType: number | null; dense?: boolean }) {
  const { tn }     = useLabels()
  const colorFn    = useColorFn(null, null, isDark)
  const status     = getStatus(set, sessionType)
  const compName   = tn('tyre.actual', set.actual_compound)
  const compColor  = tyreCompoundColor(set.actual_compound, set.visual_compound) ?? '#ffffff'
  const isReturned = status === 'RETURNED'
  const isReserved = status === 'RESERVED'
  const isFitted   = status === 'FITTED'

  const statusColor =
    isFitted             ? (isDark ? '#5794F2' : '#0B57D0') :
    status === 'NEW'     ? (isDark ? '#37872D' : '#137333') :
    status === 'USED'    ? (isDark ? '#d4ad04' : '#8B5200') :
    isReserved           ? (isDark ? '#a78bfa' : '#6d28d9') :
    (isDark ? '#484c62' : '#565B70')

  const showDelta = !isFitted && set.available && set.lap_delta_ms !== 0
  const deltaStr  = showDelta
    ? (set.lap_delta_ms > 0 ? `+${(set.lap_delta_ms / 1000).toFixed(3)}s` : `${(set.lap_delta_ms / 1000).toFixed(3)}s`)
    : null

  return (
    <div
      className={`flex items-center ${dense ? 'gap-1.5 px-2.5' : 'gap-2 px-3'} py-1 border-b border-[var(--border)] ${
        isFitted ? (isDark ? 'bg-[#5794F2]/10' : 'bg-[#0B57D0]/10') : isReturned ? 'opacity-40' : ''
      }`}
    >
      <span className="text-[10px] text-[var(--text-secondary)] tabular-nums w-5 shrink-0">
        #{set.idx + 1}
      </span>
      <span className="text-[10px] font-black tabular-nums w-8 shrink-0" style={{ color: compColor }}>
        {compName}
      </span>
      <span
        className="ty-badge text-[9px] font-bold py-0.5 rounded border shrink-0 w-16 text-center inline-block"
        style={{ color: statusColor, borderColor: statusColor, background: `${statusColor}18` }}
      >
        {status}
      </span>
      <div className="flex-1 min-w-0 flex items-center gap-2">
        <div className="flex-1 min-w-0">
          <AllocationWearBar pct={set.wear} isDark={isDark} />
        </div>
        <span className="text-[10px] tabular-nums w-8 text-center shrink-0" style={{ color: colorFn('wear', set.wear) ?? '#888' }}>
          {set.wear}%
        </span>
      </div>
      <span className="text-[10px] tabular-nums text-[var(--text-secondary)] w-12 text-center shrink-0">
        {set.avg_wear_per_lap != null ? `${set.avg_wear_per_lap.toFixed(2)}%` : '—'}
      </span>
      <span className="text-[10px] tabular-nums text-[var(--text-secondary)] w-14 text-center shrink-0">
        {set.life_span}/{set.usable_life}L
      </span>
      <span className="text-[10px] text-[var(--text-secondary)] w-8 text-center shrink-0">
        {SESSION_LABELS[set.recommended_session] ?? '—'}
      </span>
      <span
        className="text-[10px] tabular-nums w-14 text-right shrink-0"
        style={{ color: deltaStr ? (set.lap_delta_ms > 0 ? '#C4162A' : (isDark ? '#37872D' : '#137333')) : 'transparent' }}
      >
        {deltaStr ?? '—'}
      </span>
    </div>
  )
})

/** The value columns' labels, spaced like SetRow (`dense` matches its dense rows). */
const columnHeaders = (dense: boolean) => (
  <div className={`flex ${dense ? 'gap-1.5' : 'gap-2'} text-[9px] text-[var(--text-secondary)]`}>
    <span className="w-8 text-center">Wear</span>
    <span className="w-12 text-center whitespace-nowrap" title="Average wear per lap on this set in the current session">Wear/Lap</span>
    <span className="w-14 text-center">Life</span>
    <span className="w-8 text-center">Rec.</span>
    <span className="w-14 text-right">Δ Lap</span>
  </div>
)
const COLUMN_HEADERS = columnHeaders(false)
const DENSE_COLUMN_HEADERS = columnHeaders(true)

/** A file's sets in list order: slicks by compound, then wets. Null while the file has no allocation yet. */
function splitSets(sets: TyreSetEntry[] | null | undefined): { dry: TyreSetEntry[]; wet: TyreSetEntry[] } | null {
  if (!sets) return null
  return {
    dry: sets.filter(s => s.actual_compound !== 0 && !WET_COMPOUNDS.has(s.actual_compound)).sort(sortDry),
    wet: sets.filter(s => WET_COMPOUNDS.has(s.actual_compound)).sort(sortWet),
  }
}

/** A placeholder row while a file has no allocation yet. */
const EmptySetRow = memo(function EmptySetRow({ n, dense = false }: { n: number; dense?: boolean }) {
  return (
    <div className={`flex items-center ${dense ? 'gap-1.5 px-2.5' : 'gap-2 px-3'} py-1 border-b border-[var(--border)]`}>
      <span className="text-[10px] text-[var(--text-secondary)] tabular-nums w-5">#{n}</span>
      <span className="text-[10px] text-[var(--text-muted)] w-8">—</span>
      <span className="text-[9px] text-[var(--text-muted)] px-1.5 py-0.5 rounded border border-[var(--border)]">—</span>
      <div className="flex-1 min-w-0">
        <div className="w-full h-1.5 bg-[var(--border)] rounded-full" />
      </div>
    </div>
  )
})

/**
 * Two files, list view (List 6): file A's list on the left and file B's on the
 * right, each half under its date in the file colour. Both halves sit in one
 * grid, so a set's two rows always share a line, even when the files'
 * allocations differ in length.
 */
const TwoFileSetList = memo(function TwoFileSetList({ dateA, dateB, setsA, setsB, isDark, sessionType }: {
  dateA: string; dateB: string; setsA: TyreSetEntry[] | null; setsB: TyreSetEntry[] | null; isDark: boolean; sessionType: number | null
}) {
  const a = useMemo(() => splitSets(setsA), [setsA])
  const b = useMemo(() => splitSets(setsB), [setsB])
  const heading = (date: string, colorVar: '--file-a' | '--file-b', divider: boolean) => (
    <div className={`h-[30px] px-2.5 flex items-center border-b border-[var(--border)] min-w-0 ${divider ? 'border-l' : ''}`}>
      <span className="text-[13px] font-bold truncate" style={{ color: `var(${colorVar})` }}>{date}</span>
    </div>
  )
  return (
    <div className="flex-1 min-w-0 h-full overflow-y-auto grid grid-cols-2 content-start">
      {heading(dateA, '--file-a', false)}
      {heading(dateB, '--file-b', true)}
      <TwoFileSetSection title="Dry Sets (Slicks)" setsA={a?.dry ?? null} setsB={b?.dry ?? null} placeholderRows={13} isDark={isDark} sessionType={sessionType} />
      <TwoFileSetSection title="Wet / Inter Sets" setsA={a?.wet ?? null} setsB={b?.wet ?? null} placeholderRows={7} isDark={isDark} sessionType={sessionType} />
    </div>
  )
})

/** One section of the two-file list as grid cells: both halves' headers, then A's and B's row for each set. */
function TwoFileSetSection({ title, setsA, setsB, placeholderRows, isDark, sessionType }: {
  title: string; setsA: TyreSetEntry[] | null; setsB: TyreSetEntry[] | null; placeholderRows: number; isDark: boolean; sessionType: number | null
}) {
  const rows = Math.max(setsA?.length ?? placeholderRows, setsB?.length ?? placeholderRows)
  const header = (divider: boolean) => (
    <div className={`px-2.5 py-2 border-b border-[var(--border)] flex items-center justify-between gap-2 min-w-0 ${divider ? 'border-l' : ''}`}>
      <span className="ty-h2 text-[10px] text-[var(--text-secondary)] uppercase tracking-widest truncate">{title}</span>
      {DENSE_COLUMN_HEADERS}
    </div>
  )
  // `grid` on each cell stretches its row to the line's full height, so the borders meet across the halves.
  const cell = (sets: TyreSetEntry[] | null, i: number, divider: boolean) => (
    <div className={`grid min-w-0 ${divider ? 'border-l border-[var(--border)]' : ''}`}>
      {sets?.[i]
        ? <SetRow set={sets[i]} isDark={isDark} sessionType={sessionType} dense />
        : sets ? <div className="border-b border-[var(--border)]" /> : <EmptySetRow n={i + 1} dense />}
    </div>
  )
  return (
    <>
      {header(false)}
      {header(true)}
      {Array.from({ length: rows }, (_, i) => (
        <Fragment key={i}>
          {cell(setsA, i, false)}
          {cell(setsB, i, true)}
        </Fragment>
      ))}
    </>
  )
}

const SetSection = memo(function SetSection({ title, sets, isDark = true, sessionType }: { title: string; sets: TyreSetEntry[]; isDark?: boolean; sessionType: number | null }) {
  return (
    <div className="flex flex-col overflow-hidden">
      <div className="shrink-0 px-3 py-2 border-b border-[var(--border)] flex items-center justify-between">
        <span className="ty-h2 text-[10px] text-[var(--text-secondary)] uppercase tracking-widest">{title}</span>
        {COLUMN_HEADERS}
      </div>
      <div>
        {sets.map(s => <SetRow key={s.idx} set={s} isDark={isDark} sessionType={sessionType} />)}
      </div>
    </div>
  )
})

const EmptySection = memo(function EmptySection({ title, count }: { title: string; count: number }) {
  return (
    <div className="flex flex-col overflow-hidden">
      <div className="shrink-0 px-3 py-2 border-b border-[var(--border)] flex items-center justify-between">
        <span className="ty-h2 text-[10px] text-[var(--text-secondary)] uppercase tracking-widest">{title}</span>
        {COLUMN_HEADERS}
      </div>
      <div>
        {Array.from({ length: count }, (_, i) => <EmptySetRow key={i} n={i + 1} />)}
      </div>
    </div>
  )
})

export default function TyresPanel({ tyreSets, latest, damage, damageHistory, telemetry, tyreWearMode, isDark, visibleGraphs, graphViews, cardViews, sessionType, windowSeconds = 30, yAxis, chartLayout = 'grid', allocationView = 'list' }: Props) {
  const fullLapMode = useChartCoordinates().allLapsMode
  const { tn } = useLabels()
  const colorFn = useColorFn(null, null, isDark)
  // A second file open: the list or the rack, the conditions and the graphs
  // view's header table (Tyre graphs 6) all show both files.
  const secondary = useSecondaryLive()
  const primaryHeader = usePrimaryHeader()
  // B's allocation at its moment on the playhead, for the two-file list and rack.
  const streamedTyreSets = useSecondaryTyreSets()
  const secondaryTyreSets = secondary ? streamedTyreSets : null
  const [expanded, setExpanded] = useState(false)
  const activeViewTransitionRef = useRef<TyresViewTransition | null>(null)
  const { ref: cardsRef, height: cardsHeight } = useSize()
  // Expanded mode renders the shared TimeCharts directly. Building thirteen
  // full-window Float64 columns for the hidden wheel cards was pure allocation
  // churn (hundreds of MB/s at long 60 Hz windows), so skip it entirely.
  const tableCorners = useMemo(() => Object.fromEntries(CORNERS.map(corner => [
    corner,
    !expanded && cardViews?.[corner] === 'table',
  ])) as Record<Corner, boolean>, [cardViews, expanded])
  const cornerHistory = useCornerHistories(telemetry, tableCorners, fullLapMode)
  const secondaryValues = useSecondaryCornerValues(secondary !== null && CORNERS.some(corner => tableCorners[corner]), windowSeconds)

  const splitPrimary = useMemo(() => splitSets(tyreSets?.sets), [tyreSets])
  const drySets = splitPrimary?.dry ?? null
  const wetSets = splitPrimary?.wet ?? null

  const noData = !latest
  const compact = cardsHeight > 0 && cardsHeight < 720

  const setExpandedAnimated = useCallback((next: boolean) => {
    const transitionDocument = document as Document & {
      startViewTransition?: (update: () => void) => TyresViewTransition
    }
    const motionReduced = document.documentElement.dataset.reduceAnimations === 'true'
    const root = document.documentElement

    if (motionReduced || !transitionDocument.startViewTransition) {
      activeViewTransitionRef.current?.skipTransition?.()
      activeViewTransitionRef.current = null
      delete root.dataset.tyresViewTransition
      delete root.dataset.tyresViewTransitionPhase
      setExpanded(next)
      return
    }

    // A click during the tail of the previous animation should reverse it,
    // rather than being lost while Chromium finishes the old transition.
    activeViewTransitionRef.current?.skipTransition?.()
    root.dataset.tyresViewTransition = next ? 'graphs' : 'allocation'
    root.dataset.tyresViewTransitionPhase = 'preparing'
    try {
      const transition = transitionDocument.startViewTransition(() => {
        flushSync(() => setExpanded(next))
      })
      activeViewTransitionRef.current = transition
      void transition.ready.then(() => {
        // WebGL chart construction can occupy the first frame after capture.
        // Keep the compositor animation paused until that work has yielded so
        // its first presented frame really is animation frame zero.
        requestAnimationFrame(() => requestAnimationFrame(() => {
          if (activeViewTransitionRef.current !== transition) return
          root.dataset.tyresViewTransitionPhase = 'running'
        }))
      }, () => {})
      const clearTransition = () => {
        if (activeViewTransitionRef.current !== transition) return
        activeViewTransitionRef.current = null
        delete root.dataset.tyresViewTransition
        delete root.dataset.tyresViewTransitionPhase
      }
      void transition.finished.then(clearTransition, clearTransition)
    } catch {
      activeViewTransitionRef.current = null
      delete root.dataset.tyresViewTransition
      delete root.dataset.tyresViewTransitionPhase
      setExpanded(next)
    }
  }, [])

  if (expanded) {
    return (
      <div className="tyres-view-transition h-full flex flex-col bg-[var(--bg-panel)] overflow-hidden">
        <div className="shrink-0 px-3 py-2 border-b border-[var(--border)] flex items-center">
          <span className="ty-h2 text-[10px] text-[var(--text-secondary)] uppercase tracking-widest w-32 shrink-0">Tyre conditions</span>
          <div className="flex-1 flex justify-center items-center gap-2">
            {!secondary && (() => {
              const fitted = tyreSets?.sets.find(s => s.fitted)
              if (!fitted) return null
              const name  = tn('tyre.actual', fitted.actual_compound)
              const color = tyreCompoundColor(fitted.actual_compound, fitted.visual_compound)  ?? 'var(--text-primary)'
              return <>
                <span className="text-[11px] font-black tabular-nums" style={{ color }}>{name}</span>
                <span className="text-[10px] text-[var(--text-secondary)]">·</span>
                <span className="text-[10px] tabular-nums" style={{ color: colorFn('wear', fitted.wear) ?? '#888' }}>{fitted.wear}% wear</span>
                <span className="text-[10px] text-[var(--text-secondary)]">·</span>
                <span className="text-[10px] tabular-nums text-[var(--text-secondary)]">{fitted.life_span}L remaining</span>
              </>
            })()}
          </div>
          <button
            onClick={() => setExpandedAnimated(false)}
            className="flex select-none items-center gap-1.5 text-[10px] text-[var(--text-secondary)] hover:text-[var(--text-primary)] transition-colors w-32 shrink-0 justify-end"
          >
            <Minimize2 size={11} />
            <span>Allocation</span>
          </button>
        </div>
        {secondary && <FileTableCards dateA={secondary.dateA} dateB={secondary.dateB} cards={tyreHeaderCards(tyreSets, latest, secondary.latest, secondary.status, secondary.damage, tn, colorFn)} />}
        <div className="flex-1 min-h-0">
          <FileSplit>
          <TyreTrendCharts
            telemetry={telemetry}
            damageHistory={damageHistory}
            tyreWearMode={tyreWearMode}
            visibleGraphs={visibleGraphs}
            graphViews={graphViews}
            isDark={isDark}
            layout={chartLayout}
            windowSeconds={windowSeconds}
            yAxis={yAxis}
            sectionGroup="tyres"
          />
          </FileSplit>
        </div>
      </div>
    )
  }

  if (secondary) {
    // Two files: the list puts A's and B's lists side by side (List 6); the
    // rack puts file A's shelf over file B's (Tyre rings 6 · Accent 5).
    return (
      <div className="tyres-view-transition h-full flex bg-[var(--bg-panel)] divide-x divide-[var(--border)] overflow-hidden">
        {allocationView === 'list' ? (
          <TwoFileSetList
            dateA={secondary.dateA} dateB={secondary.dateB}
            setsA={tyreSets?.sets ?? null} setsB={secondaryTyreSets?.sets ?? null}
            sessionType={sessionType} isDark={isDark}
          />
        ) : (
          <TyreRack
            rows={[
              { date: secondary.dateA, colorVar: '--file-a', header: secondary.headerA, sets: tyreSets?.sets ?? null },
              { date: secondary.dateB, colorVar: '--file-b', header: secondary.headerB, sets: secondaryTyreSets?.sets ?? null },
            ]}
            sessionType={sessionType} isDark={isDark}
          />
        )}
        <div className="w-72 shrink-0 h-full flex flex-col overflow-y-auto">
          <div className="shrink-0 h-8 px-4 flex items-center justify-between">
            <span className="ty-h2 text-[10.5px] text-[var(--text-secondary)] uppercase tracking-[.08em]">Conditions</span>
            <button
              onClick={() => setExpandedAnimated(true)}
              className="flex select-none items-center gap-1.5 text-[10px] text-[var(--text-secondary)] hover:text-[var(--text-primary)] transition-colors"
            >
              <Maximize2 size={11} />
              <span>Graphs</span>
            </button>
          </div>
          {CORNERS.map(corner => cardViews?.[corner] === 'table' ? (
            // The table view pairs B's values under A's in each cell (Tyre tables 1).
            <div key={corner} className="shrink-0 border-t border-[var(--border)]">
              <div className="ty-h2 text-[10.5px] uppercase tracking-[.08em] text-[var(--text-secondary)] px-4 pt-[9px] pb-1.5">{CORNER_NAMES[corner]}</div>
              <div className="flex">
                <WheelCard pos={CORNER_NAMES[corner]} corner={corner} surface={latest?.[`tyre_temp_surface_${corner}`] ?? 0} inner={latest?.[`tyre_temp_inner_${corner}`] ?? 0}
                  brake={latest?.[`brake_temp_${corner}`] ?? 0} wear={damage?.[`tyre_wear_${corner}`] ?? null} blisters={damage?.[`blisters_${corner}`] ?? null}
                  noData={noData} isDark={isDark} view="table" history={cornerHistory[corner]} telemetry={telemetry}
                  secondaryValues={secondaryValues[corner]} {...secondaryCornerProps(secondary, corner)} />
              </div>
            </div>
          ) : (
            <TwoFileConditions key={corner} corner={corner} latestA={latest} damageA={damage}
              latestB={secondary.latest} damageB={secondary.damage} isDark={isDark} />
          ))}
        </div>
      </div>
    )
  }

  // One file or live: today's wheel condition cards beside the list or the rack.
  const singleFileConditions = (
    <>
      {/* Right: wheel condition cards */}
      <div className="w-64 shrink-0 h-full flex flex-col overflow-hidden divide-y divide-[var(--border)]">
        <div className="shrink-0 px-3 py-2 flex items-center justify-between">
          <span className="ty-h2 text-[10px] text-[var(--text-secondary)] uppercase tracking-widest">Conditions</span>
          <button
            onClick={() => setExpandedAnimated(true)}
            className="flex select-none items-center gap-1.5 text-[10px] text-[var(--text-secondary)] hover:text-[var(--text-primary)] transition-colors"
          >
            <Maximize2 size={11} />
            <span>Graphs</span>
          </button>
        </div>
        <div ref={cardsRef} className="flex-1 flex flex-col divide-y divide-[var(--border)]">
          <WheelCard pos="Front Left" corner="fl" surface={latest?.tyre_temp_surface_fl ?? 0} inner={latest?.tyre_temp_inner_fl ?? 0} brake={latest?.brake_temp_fl ?? 0}
            wear={damage?.tyre_wear_fl ?? null} blisters={damage?.blisters_fl ?? null} noData={noData} compact={compact} isDark={isDark}
            view={cardViews?.fl} history={cornerHistory.fl} telemetry={telemetry} />
          <WheelCard pos="Front Right" corner="fr" surface={latest?.tyre_temp_surface_fr ?? 0} inner={latest?.tyre_temp_inner_fr ?? 0} brake={latest?.brake_temp_fr ?? 0}
            wear={damage?.tyre_wear_fr ?? null} blisters={damage?.blisters_fr ?? null} noData={noData} compact={compact} isDark={isDark}
            view={cardViews?.fr} history={cornerHistory.fr} telemetry={telemetry} />
          <WheelCard pos="Rear Left" corner="rl" surface={latest?.tyre_temp_surface_rl ?? 0} inner={latest?.tyre_temp_inner_rl ?? 0} brake={latest?.brake_temp_rl ?? 0}
            wear={damage?.tyre_wear_rl ?? null} blisters={damage?.blisters_rl ?? null} noData={noData} compact={compact} isDark={isDark}
            view={cardViews?.rl} history={cornerHistory.rl} telemetry={telemetry} />
          <WheelCard pos="Rear Right" corner="rr" surface={latest?.tyre_temp_surface_rr ?? 0} inner={latest?.tyre_temp_inner_rr ?? 0} brake={latest?.brake_temp_rr ?? 0}
            wear={damage?.tyre_wear_rr ?? null} blisters={damage?.blisters_rr ?? null} noData={noData} compact={compact} isDark={isDark}
            view={cardViews?.rr} history={cornerHistory.rr} telemetry={telemetry} />
        </div>
      </div>
    </>
  )

  if (allocationView === 'rack') {
    return (
      <div className="tyres-view-transition h-full flex bg-[var(--bg-panel)] divide-x divide-[var(--border)] overflow-hidden">
        <TyreRack
          rows={[{ date: primaryHeader?.date ?? 'File', colorVar: '--file-a', header: primaryHeader?.header ?? { driver: null, detail: '' }, sets: tyreSets?.sets ?? null }]}
          sessionType={sessionType} isDark={isDark}
        />
        {singleFileConditions}
      </div>
    )
  }

  return (
    <div className="tyres-view-transition h-full flex bg-[var(--bg-panel)] divide-x divide-[var(--border)] overflow-hidden">
      {/* Left: allocation table */}
      <div className="flex-1 min-w-0 h-full overflow-y-auto divide-y divide-[var(--border)]">
        {drySets
          ? <SetSection title="Dry Sets (Slicks)" sets={drySets} isDark={isDark} sessionType={sessionType} />
          : <EmptySection title="Dry Sets (Slicks)" count={13} />
        }
        {wetSets
          ? <SetSection title="Wet / Inter Sets" sets={wetSets} isDark={isDark} sessionType={sessionType} />
          : <EmptySection title="Wet / Inter Sets" count={7} />
        }
      </div>

      {singleFileConditions}
    </div>
  )
}

const MISSING = '—'

function mean(values: (number | null | undefined)[]): number | null {
  const measured = values.filter((value): value is number => value != null && Number.isFinite(value))
  return measured.length > 0 ? measured.reduce((sum, value) => sum + value, 0) / measured.length : null
}

function peak(values: (number | null | undefined)[]): number | null {
  const measured = values.filter((value): value is number => value != null && Number.isFinite(value))
  return measured.length > 0 ? Math.max(...measured) : null
}

/**
 * The header's values for both files: compound, wear, laps left, average
 * surface and inner temperature, peak brake. B has no tyre-set list, so its
 * wear is the four tyres' mean and its laps left are not known.
 */
function tyreHeaderCards(
  tyreSets: TyreSetsMsg | null, latestA: TelemetryRow | null,
  latestB: TelemetryRow | null, statusB: { tyre_compound?: number; visual_compound?: number } | null, damageB: DamageRow | null,
  tn: (key: string, value: number) => string, colorFn: (kind: string, value: number) => string | undefined,
): FileTableCard[] {
  const fitted = tyreSets?.sets.find(set => set.fitted)
  const temps = (row: TelemetryRow | null, prefix: string) =>
    row ? CORNERS.map(corner => (row as unknown as Record<string, number | undefined>)[`${prefix}${corner}`]) : []
  const degrees = (value: number | null) => value !== null ? { value: Math.round(value).toLocaleString(), unit: '°C' } : { value: MISSING }
  const compoundB = statusB?.tyre_compound ?? 0
  const wearB = mean(CORNERS.map(corner => damageB?.[`tyre_wear_${corner}`]))
  return [
    { key: 'compound', label: 'Compound',
      a: fitted ? { value: tn('tyre.actual', fitted.actual_compound), color: tyreCompoundColor(fitted.actual_compound, fitted.visual_compound) ?? undefined } : { value: MISSING },
      b: compoundB > 0 ? { value: tn('tyre.actual', compoundB), color: tyreCompoundColor(compoundB, statusB?.visual_compound ?? 0) ?? undefined } : { value: MISSING } },
    { key: 'wear', label: 'Wear',
      a: fitted ? { value: String(fitted.wear), unit: '%', color: colorFn('wear', fitted.wear) } : { value: MISSING },
      b: wearB !== null ? { value: wearB.toFixed(1), unit: '%', color: colorFn('wear', wearB) } : { value: MISSING } },
    { key: 'lapsLeft', label: 'Laps left',
      a: fitted ? { value: String(fitted.life_span), unit: 'L' } : { value: MISSING },
      b: { value: MISSING, title: 'Not recorded for the second file' } },
    { key: 'avgSurface', label: 'Avg surface', a: degrees(mean(temps(latestA, 'tyre_temp_surface_'))), b: degrees(mean(temps(latestB, 'tyre_temp_surface_'))) },
    { key: 'avgInner', label: 'Avg inner', a: degrees(mean(temps(latestA, 'tyre_temp_inner_'))), b: degrees(mean(temps(latestB, 'tyre_temp_inner_'))) },
    { key: 'peakBrake', label: 'Peak brake', a: degrees(peak(temps(latestA, 'brake_temp_'))), b: degrees(peak(temps(latestB, 'brake_temp_'))) },
  ]
}

// ── Two files: the tyre rack (Tyre rings 6 · Labels 4 · Accent 5) ──

const RACK_STATUS_LABEL = { FITTED: 'FITTED', NEW: 'NEW', USED: 'USED', RESERVED: 'RES', RETURNED: 'RET' } as const

function rackStatusColor(status: keyof typeof RACK_STATUS_LABEL, isDark: boolean): string {
  switch (status) {
    case 'FITTED': return isDark ? '#8db6f7' : '#0B57D0'
    case 'NEW': return isDark ? '#4fbf5f' : '#137333'
    case 'USED': return isDark ? '#e8c33a' : '#8B5200'
    case 'RESERVED': return isDark ? '#a78bfa' : '#6d28d9'
    default: return isDark ? '#4a4e62' : '#565B70'
  }
}

const RING_RADIUS = 18.4
const RING_LENGTH = 2 * Math.PI * RING_RADIUS

/** One set as a tyre: the stripe is its compound and its length the tread left (100 − wear); inside, the laps of life left. */
const TyreRing = memo(function TyreRing({ set, sessionType, isDark, size = 60 }: { set: TyreSetEntry; sessionType: number | null; isDark: boolean; size?: number }) {
  const status = getStatus(set, sessionType)
  const returned = status === 'RETURNED'
  const color = tyreCompoundColor(set.actual_compound, set.visual_compound) ?? '#888'
  // The arc follows the wear figure, so the ring and the number under it always agree.
  const tread = Math.max(0, Math.min(1, (100 - set.wear) / 100))
  const arc = tread * RING_LENGTH
  return (
    <div className="flex flex-col items-center min-w-0">
      <svg width={size} height={size} viewBox="-30 -30 60 60" role="img" aria-label={`Set ${set.idx + 1}: ${status.toLowerCase()}, ${set.wear}% wear, ${set.life_span} laps of life left`}>
        {set.fitted && <circle r={28} fill="none" stroke="var(--color-info)" strokeWidth={2} strokeOpacity={0.8} />}
        <g opacity={returned ? 0.35 : 1}>
          <circle r={23} fill="color-mix(in srgb, var(--bg-panel) 92%, white)" stroke="var(--border)" strokeWidth={1} />
          <circle r={RING_RADIUS} fill="none" stroke="color-mix(in srgb, var(--text-secondary) 22%, var(--bg-panel))" strokeWidth={2.5} />
          {arc > 0 && <circle r={RING_RADIUS} fill="none" stroke={color} strokeWidth={2.5} strokeLinecap="round"
            strokeDasharray={`${arc} ${RING_LENGTH}`} transform="rotate(-90)" />}
          <circle r={13.3} fill="color-mix(in srgb, var(--bg-panel) 80%, black)" stroke="color-mix(in srgb, var(--text-secondary) 30%, var(--bg-panel))" strokeWidth={1.2} />
        </g>
        <text y={3.5} textAnchor="middle" fontSize={9.5} fontWeight={700} fontFamily="inherit"
          fill={returned ? 'var(--text-secondary)' : 'var(--text-primary)'}>
          {set.life_span}
        </text>
      </svg>
      <span style={{ color: rackStatusColor(status, isDark), fontSize: Math.max(8.5, size * 0.14), lineHeight: 1.5 }}>{RACK_STATUS_LABEL[status]}</span>
      <span className="tabular-nums text-[var(--text-secondary)]" style={{ fontSize: Math.max(9, size * 0.15), lineHeight: 1.45 }}>{set.wear}%</span>
    </div>
  )
})

interface RackRow {
  date: string
  colorVar: '--file-a' | '--file-b'
  header: FileHeaderCell
  sets: TyreSetEntry[] | null
}

/** Runs of neighbouring sets with one compound, as columns: the stripes over the rack. */
function compoundRuns(sets: TyreSetEntry[]): { start: number; length: number; compound: number; visual: number }[] {
  const runs: { start: number; length: number; compound: number; visual: number }[] = []
  sets.forEach((set, i) => {
    const last = runs.at(-1)
    if (last && last.compound === set.actual_compound) last.length++
    else runs.push({ start: i, length: 1, compound: set.actual_compound, visual: set.visual_compound })
  })
  return runs
}

const TyreRack = memo(function TyreRack({ rows, sessionType, isDark }: { rows: RackRow[]; sessionType: number | null; isDark: boolean }) {
  // One file: no header cells or section labels; the rings grow to fill the page.
  const single = rows.length === 1
  const { ref: bodyRef, width: bodyWidth, height: bodyHeight } = useSize()
  // Each file's valid sets (a known compound) in allocation order; slicks then wets, numbered on from the slicks.
  const split = (sets: TyreSetEntry[] | null) => {
    const ordered = [...(sets ?? [])]
      .filter(set => set.actual_compound !== 0 && tyreCompoundColor(set.actual_compound, set.visual_compound) !== undefined)
      .sort((a, b) => a.idx - b.idx)
    const dry = ordered.filter(set => !WET_COMPOUNDS.has(set.actual_compound))
    const wet = ordered.filter(set => WET_COMPOUNDS.has(set.actual_compound))
    return { dry, wet, all: [...dry, ...wet] }
  }
  const files = rows.map(row => ({ row, ...split(row.sets) }))
  const dryColumns = Math.max(0, ...files.map(file => file.dry.length))
  const wetColumns = Math.max(0, ...files.map(file => file.wet.length))
  // Two files: each file's sets split evenly over two rows, the same columns for every file.
  const dualColumns = Math.ceil(Math.max(0, ...files.map(file => file.all.length)) / 2)
  // One file: each section wraps its sets onto as many rows as gives the
  // largest ring that still fits the page, the same ring size in both sections.
  const solo = single && bodyWidth > 0 && bodyHeight > 0
    ? soloRackLayout(dryColumns, wetColumns, bodyWidth, bodyHeight)
    : { dryRows: 1, wetRows: 1, ringSize: 60 }
  // Two files: the largest ring that fits every file's rows on the page.
  const dualRingSize = !single && bodyWidth > 0 && bodyHeight > 0
    ? dualRackRingSize(files.length, dualColumns, bodyWidth, bodyHeight)
    : MIN_DUAL_RING_SIZE
  return (
    <div className="flex-1 min-w-0 h-full flex flex-col overflow-hidden">
      {/* The heading alone, with one file or two. */}
      <div className="shrink-0 h-8 px-4 flex items-center border-b border-[var(--border)]">
        <span className="ty-h2 text-[10.5px] uppercase tracking-[.08em] text-[var(--text-secondary)]">Allocation</span>
      </div>
      <div ref={bodyRef} className={single ? 'flex-1 min-h-0 flex flex-col' : 'flex-1 min-h-0 overflow-y-auto'}>
        {single ? <>
          {dryColumns > 0 && <SoloRackSection title="Slicks" sets={files[0].dry} rows={solo.dryRows} ringSize={solo.ringSize} numberFrom={1} sessionType={sessionType} isDark={isDark} />}
          {wetColumns > 0 && <SoloRackSection title="Wet / Inter" sets={files[0].wet} rows={solo.wetRows} ringSize={solo.ringSize} numberFrom={dryColumns + 1} sessionType={sessionType} isDark={isDark} />}
        </> : <>
          {dualColumns > 0 && files.map(file => (
            <FileRackSection key={file.row.colorVar} row={file.row} sets={file.all}
              columns={dualColumns} ringSize={dualRingSize} sessionType={sessionType} isDark={isDark} />
          ))}
        </>}
        {dryColumns === 0 && wetColumns === 0 && (
          <div className="px-4 py-6 text-[11px] text-[var(--text-secondary)]">No tyre allocation recorded yet.</div>
        )}
      </div>
    </div>
  )
})

/** Two files: one file's shelf, its date beside its sets split evenly over two rows. */
const FileRackSection = memo(function FileRackSection({ row, sets, columns, ringSize, sessionType, isDark }: {
  row: RackRow; sets: TyreSetEntry[]; columns: number; ringSize: number; sessionType: number | null; isDark: boolean
}) {
  const second = sets.slice(columns)
  return (
    <section aria-label={row.date} className="px-4 grid gap-x-3 border-b border-[var(--border)]" style={{ gridTemplateColumns: `${DUAL_DATE_WIDTH}px minmax(0, 1fr)` }}>
      {/* The date alone, written sideways (reads bottom to top), set off from the rack by a vertical rule. */}
      <div className="flex items-center justify-center min-w-0 border-r border-[var(--border)]">
        <span className="text-[14px] font-bold leading-4 whitespace-nowrap rotate-180" style={{ color: `var(${row.colorVar})`, writingMode: 'vertical-rl' }}>{row.date}</span>
      </div>
      {/* The vertical padding sits on the rack, not the section, so the date's rule runs edge to edge. */}
      <div className="flex flex-col gap-2 min-w-0 py-3">
        <RackStrip sets={sets.slice(0, columns)} columns={columns} numberFrom={1} ringSize={ringSize} sessionType={sessionType} isDark={isDark} />
        {second.length > 0 && <RackStrip sets={second} columns={columns} numberFrom={columns + 1} ringSize={ringSize} sessionType={sessionType} isDark={isDark} />}
      </div>
    </section>
  )
})

/** One row of a file's sets: compound stripes, set numbers, rings. Columns are shared across files so the sets line up. */
const RackStrip = memo(function RackStrip({ sets, columns, numberFrom, ringSize, sessionType, isDark }: {
  sets: TyreSetEntry[]; columns: number; numberFrom: number; ringSize: number; sessionType: number | null; isDark: boolean
}) {
  const { tn } = useLabels()
  const grid = { gridTemplateColumns: `repeat(${columns}, minmax(0, 1fr))` }
  return (
    <div>
      <div className="grid items-end" style={grid}>
        {compoundRuns(sets).map(run => {
          const color = tyreCompoundColor(run.compound, run.visual) ?? 'var(--text-secondary)'
          return (
            <div key={run.start} className="flex flex-col items-center px-1" style={{ gridColumn: `${run.start + 1} / span ${run.length}` }}>
              <span className="text-[12px] font-bold leading-4" style={{ color }}>{tn('tyre.actual', run.compound)}</span>
              <span className="block w-full h-0.5 mt-0.5" style={{ background: color }} />
            </div>
          )
        })}
      </div>
      <div className="grid mt-1" style={grid}>
        {Array.from({ length: columns }, (_, i) => (
          <span key={i} className="text-center text-[10px] text-[var(--text-secondary)] tabular-nums">#{numberFrom + i}</span>
        ))}
      </div>
      <div className="grid items-center mt-2" style={grid}>
        {Array.from({ length: columns }, (_, i) => sets[i]
          ? <TyreRing key={sets[i].idx} set={sets[i]} sessionType={sessionType} isDark={isDark} size={ringSize} />
          : <span key={`empty-${i}`} />)}
      </div>
    </div>
  )
})

const CORNER_NAMES = { fl: 'Front left', fr: 'Front right', rl: 'Rear left', rr: 'Rear right' } as const

/**
 * One corner in the Conditions column with two files (Conditions 3): file A's
 * value bold at full size, file B's directly under it a size smaller, both in
 * the app's temperature or wear colours. Wear is a thick bar for A over a thin
 * one for B, each in the wear colour, with both figures beside them.
 */
const TwoFileConditions = memo(function TwoFileConditions({ corner, latestA, damageA, latestB, damageB, isDark }: {
  corner: Corner; latestA: TelemetryRow | null; damageA: DamageRow | null; latestB: TelemetryRow | null; damageB: DamageRow | null; isDark: boolean
}) {
  const ramp = useColorFn(null, null, isDark)
  const read = (row: TelemetryRow | DamageRow | null, field: string) => {
    const value = row ? (row as unknown as Record<string, number | undefined>)[field] : undefined
    return value != null && Number.isFinite(value) ? value : null
  }
  const colour = (scale: string, value: number | null) =>
    value !== null ? ramp(scale, value) ?? 'var(--text-primary)' : 'var(--text-secondary)'
  const lines = [
    { label: 'Surface', field: `tyre_temp_surface_${corner}`, scale: 'temp.tyre' },
    { label: 'Inner', field: `tyre_temp_inner_${corner}`, scale: 'temp.tyre' },
    { label: 'Brake', field: `brake_temp_${corner}`, scale: 'temp.brake' },
  ]
  const wearA = read(damageA, `tyre_wear_${corner}`)
  const wearB = read(damageB, `tyre_wear_${corner}`)
  // Filled to the wear figure, as the one-file cards' WearBar is.
  const wearBar = (wear: number | null, height: number) => (
    <span className="block w-full rounded-full overflow-hidden bg-[var(--border)]" style={{ height }}>
      {wear !== null && <span className="block h-full rounded-full" style={{ width: `${Math.max(0, Math.min(100, wear))}%`, background: colour('wear', wear) }} />}
    </span>
  )
  return (
    <div className="px-4 py-[9px] border-t border-[var(--border)]">
      <div className="ty-h2 text-[10.5px] uppercase tracking-[.08em] text-[var(--text-secondary)] mb-1.5">{CORNER_NAMES[corner]}</div>
      {lines.map(line => {
        const a = read(latestA, line.field), b = read(latestB, line.field)
        return (
          <div key={line.label} className="flex items-center justify-between py-0.5">
            <span className="text-[13px] text-[var(--text-secondary)]">{line.label}</span>
            <span className="flex flex-col items-end leading-[1.1] tabular-nums">
              <span className="ty-num text-[13px] font-bold" style={{ color: colour(line.scale, a) }}>{a !== null ? `${Math.round(a)}°C` : '—'}</span>
              <span className="text-[10.5px]" style={{ color: colour(line.scale, b) }}>{b !== null ? `${Math.round(b)}°C` : '—'}</span>
            </span>
          </div>
        )
      })}
      <div className="flex items-center gap-2.5 mt-[5px]">
        <span className="flex-1 flex flex-col gap-[3px]">
          {wearBar(wearA, 5)}
          {wearBar(wearB, 2)}
        </span>
        <span className="flex flex-col items-end leading-[1.1] tabular-nums">
          <span className="ty-num text-[11.5px] font-bold" style={{ color: colour('wear', wearA) }}>{wearA !== null ? `${wearA.toFixed(1)}%` : '—'}</span>
          <span className="text-[9.5px]" style={{ color: colour('wear', wearB) }}>{wearB !== null ? `${wearB.toFixed(1)}%` : '—'}</span>
        </span>
      </div>
    </div>
  )
})

// The solo rack's fixed heights around the rings (px): a section's title, and
// per row of rings its stripe, its set numbers and the gap below.
const SOLO_SECTION_CHROME = 12
const SOLO_ROW_CHROME = 50
// Ring height plus the status and wear labels under it, which grow with it.
const SOLO_RING_STACK = 1.45
// The largest a tyre ring grows to (px, square).
const MAX_RING_SIZE = 132

/**
 * One file's rack layout: how many rows each section wraps onto and the ring
 * size, chosen together to make the rings as large as the page allows.
 */
function soloRackLayout(dryCount: number, wetCount: number, width: number, height: number) {
  let best = { dryRows: 1, wetRows: 1, ringSize: 60 }
  const usableWidth = width - 32
  for (let dryRows = 1; dryRows <= (dryCount > 0 ? 3 : 1); dryRows++) {
    for (let wetRows = 1; wetRows <= (wetCount > 0 ? 2 : 1); wetRows++) {
      const sections = [dryCount > 0 ? { count: dryCount, rows: dryRows } : null, wetCount > 0 ? { count: wetCount, rows: wetRows } : null]
        .filter((section): section is { count: number; rows: number } => section !== null)
      if (sections.length === 0) continue
      const widthLimit = Math.min(...sections.map(section => usableWidth / Math.ceil(section.count / section.rows) * 0.8))
      const totalRows = sections.reduce((sum, section) => sum + section.rows, 0)
      const chrome = sections.reduce((sum, section) => sum + SOLO_SECTION_CHROME + section.rows * SOLO_ROW_CHROME, 0)
      const heightLimit = (height - chrome) / (totalRows * SOLO_RING_STACK)
      const ringSize = Math.floor(Math.min(widthLimit, heightLimit, MAX_RING_SIZE))
      if (ringSize > best.ringSize) best = { dryRows, wetRows, ringSize }
    }
  }
  return best
}

// The two-file rack's fixed sizes (px): the sideways date column, it plus its
// gap and the side padding across, and per file its padding and the gap between its rows.
const DUAL_DATE_WIDTH = 28
// The smallest the two-file rings shrink to before the rack scrolls (px, square).
const MIN_DUAL_RING_SIZE = 56
const DUAL_HEADER_WIDTH = DUAL_DATE_WIDTH + 12 + 32
const DUAL_FILE_CHROME = 24 + 8

/** Two files' ring size: as large as the page allows, from the minimum up to the cap, every file's sets on two rows. */
function dualRackRingSize(fileCount: number, columns: number, width: number, height: number) {
  const strips = 2
  if (columns === 0) return MIN_DUAL_RING_SIZE
  const widthLimit = (width - DUAL_HEADER_WIDTH) / columns * 0.8
  const chrome = fileCount * (DUAL_FILE_CHROME + strips * SOLO_ROW_CHROME)
  const heightLimit = (height - chrome) / (fileCount * strips * SOLO_RING_STACK)
  return Math.floor(Math.max(MIN_DUAL_RING_SIZE, Math.min(widthLimit, heightLimit, MAX_RING_SIZE)))
}

/** One file's section: its sets wrapped onto `rows` rows, each with its own compound stripes and set numbers. */
const SoloRackSection = memo(function SoloRackSection({ title, sets, rows, ringSize, numberFrom, sessionType, isDark }: {
  title: string; sets: TyreSetEntry[]; rows: number; ringSize: number; numberFrom: number; sessionType: number | null; isDark: boolean
}) {
  const { tn } = useLabels()
  const perRow = Math.max(1, Math.ceil(sets.length / rows))
  const chunks = Array.from({ length: Math.ceil(sets.length / perRow) }, (_, i) => sets.slice(i * perRow, (i + 1) * perRow))
  const grid = { gridTemplateColumns: `repeat(${perRow}, minmax(0, 1fr))` }
  return (
    // A section's share of the height follows how many rows of rings it has.
    <section aria-label={title} className="min-h-0 px-4 pt-3 flex flex-col" style={{ flex: `${chunks.length} 1 0` }}>
      <div className="flex-1 min-h-0 flex flex-col justify-evenly">
        {chunks.map((chunk, rowIndex) => (
          <div key={rowIndex}>
            <div className="grid items-end" style={grid}>
              {compoundRuns(chunk).map(run => {
                const color = tyreCompoundColor(run.compound, run.visual) ?? 'var(--text-secondary)'
                return (
                  <div key={run.start} className="flex flex-col items-center px-1" style={{ gridColumn: `${run.start + 1} / span ${run.length}` }}>
                    <span className="text-[12px] font-bold leading-4" style={{ color }}>{tn('tyre.actual', run.compound)}</span>
                    <span className="block w-full h-0.5 mt-0.5" style={{ background: color }} />
                  </div>
                )
              })}
            </div>
            <div className="grid mt-1" style={grid}>
              {chunk.map((set, i) => (
                <span key={set.idx} className="text-center text-[10px] text-[var(--text-secondary)] tabular-nums">#{numberFrom + rowIndex * perRow + i}</span>
              ))}
            </div>
            <div className="grid items-center mt-1" style={grid}>
              {chunk.map(set => <TyreRing key={set.idx} set={set} sessionType={sessionType} isDark={isDark} size={ringSize} />)}
            </div>
          </div>
        ))}
      </div>
    </section>
  )
})
