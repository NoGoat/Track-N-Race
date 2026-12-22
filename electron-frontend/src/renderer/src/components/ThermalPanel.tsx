import { memo, useCallback, useMemo } from 'react'
import type { AlignedTable, TelemetryRow, DamageRow } from '../types'
import TyreTrendCharts from './TyreTrendCharts'
import type { ColumnView } from '../lib/columnStore'
import GraphTable, { type GraphTableColumn } from './GraphTable'
import { useColorFn } from '../lib/cards'
import type { TyreYAxisGroupState } from '../lib/graphSections'
import { useChartCoordinates } from '../lib/chartCoordinates'
import { SecondaryFigure, type SecondaryFigureValue } from './SecondaryFigure'
import { useSecondaryCards } from '../lib/secondaryLive'
import { useSecondaryLapState } from '../lib/chartSplit'
import { buildLapProgressMap, interpolateTimeAtDistance } from '../lib/lapDelta'
import { mergedTimeForA, positionAt } from '../lib/mergedTimeline'
import { useSecondaryHistoryNeed, useSecondaryState } from '../lib/secondaryStream'
import { DATA_ROW } from '../lib/historyDependencies'
import { nearestRowIndex } from '../lib/rowPairing'

type Corner = 'fl' | 'fr' | 'rl' | 'rr'

type TyreGraphViews = { surfaceTemp?: 'chart' | 'table'; innerTemp?: 'chart' | 'table'; brakeTemp?: 'chart' | 'table'; tyreLife?: 'chart' | 'table' }
export type TyreCardViews = { fl?: 'chart' | 'table'; fr?: 'chart' | 'table'; rl?: 'chart' | 'table'; rr?: 'chart' | 'table' }

interface Props {
  latest: TelemetryRow | null
  damage: DamageRow | null
  telemetry: ColumnView<TelemetryRow>
  damageHistory: ColumnView<DamageRow>
  view: 'cards' | 'graphs'
  tyreWearMode: 'wear' | 'life'
  thermalGraphs: { surfaceTemp: boolean; innerTemp: boolean; brakeTemp: boolean; tyreLife: boolean }
  thermalCards:  { fl: boolean; fr: boolean; rl: boolean; rr: boolean }
  isDark: boolean
  // Overview tyre-card density, 0 Normal … 5 Compact 5 (Compact 5 = the app's
  // previous height-derived compact layout, now a selectable level).
  tyresLevel?: number
  graphViews?: TyreGraphViews
  cardViews?: TyreCardViews
  windowSeconds?: number
  yAxis: TyreYAxisGroupState
}

// Tyre-card density levels, ported from native TyreCardsWidget::Level:
//   0 Normal        — full column card (Surface/Inner/Brake/Wear rows + wear bar)
//   1 Compact 1     — centred corner name + rule, then one horizontal row:
//                     SURFACE [v]  INNER [v]  BRAKE [v]  WEAR [v]   (native "Compact")
//   2 Compact 2     — the same horizontal row, without the name heading (UltraCompact1)
//   3 Compact 3     — one line: full corner name + the four bare values (UltraCompact2)
//   4 Compact 4     — one line: abbreviated name (FL) + labelled values (UltraCompact3)
//   5 Compact 5     — the app's earlier compact column card, kept as a level

// Temp/wear colours now come from the shared library spec (temp.tyre / temp.brake
// / wear) via the card colour evaluator, so they stay in lockstep with the native
// recorder and the stat cards.

export const TempRow = memo(function TempRow({ label, value, color, noData, compact, spacious, secondary }: {
  label: string; value: number; color: string; noData?: boolean; compact?: boolean; spacious?: boolean
  /** File B's temperature, a size smaller under A's; absent with one file. */
  secondary?: SecondaryFigureValue
}) {
  return (
    <div className={`flex justify-between items-center ${compact ? 'py-px' : spacious ? 'py-1' : 'py-0.5'}`}>
      <span className={`text-[var(--text-secondary)] ${compact ? 'text-xs' : spacious ? 'text-base font-medium' : 'text-sm'}`}>{label}</span>
      <span className="flex flex-col items-end">
        <span className={`font-bold tabular-nums ${compact ? 'text-xs' : spacious ? 'text-base font-black' : 'text-sm'}`} style={{ color: noData ? '#4a4a4a' : color }}>
          {noData ? '—' : `${value}°C`}
        </span>
        {secondary && <SecondaryFigure figure={secondary} density={spacious ? 'normal' : 'compact'} />}
      </span>
    </div>
  )
})

export const WearBar = memo(function WearBar({ pct, blisters, noData, compact, spacious, isDark = true, secondary }: {
  pct: number | null; blisters: number | null; noData?: boolean; compact?: boolean; spacious?: boolean; isDark?: boolean
  /** File B's wear: a thin bar under A's and its figure under A's; absent with one file. */
  secondary?: { pct: number | null }
}) {
  const ramp = useColorFn(null, null, isDark)
  const color = pct !== null ? (ramp('wear', pct) ?? '#888') : '#4a4a4a'
  const bPct = secondary?.pct ?? null
  const bColor = bPct !== null ? (ramp('wear', bPct) ?? '#888') : '#4a4a4a'
  const bText = bPct !== null ? `${bPct.toFixed(1)}%` : '—'
  return (
    <div className={compact ? '' : `${spacious ? 'pt-3' : 'pt-2'} border-t border-[var(--border)]`}>
      {!compact && (
        <div className={`flex justify-between ${spacious ? 'text-xs font-semibold' : 'text-[9px]'} text-[var(--text-secondary)] mb-1.5`}>
          <span>Wear</span>
          <span className="flex flex-col items-end">
            <span style={{ color: noData ? '#4a4a4a' : color }}>
              {noData || pct === null ? '—' : `${pct.toFixed(1)}%${blisters ? ` · ${blisters}% blisters` : ''}`}
            </span>
            {secondary && <span className="opacity-85" style={{ color: bColor }}>{bText}</span>}
          </span>
        </div>
      )}
      <div className={`w-full bg-[var(--border)] rounded-full overflow-hidden ${compact ? 'h-1.5' : spacious ? 'h-3' : 'h-2'}`}>
        {!noData && pct !== null && (
          <div className="h-full rounded-full" style={{ width: `${Math.min(pct, 100)}%`, background: color }} />
        )}
      </div>
      {secondary && (
        <div className={`w-full bg-[var(--border)] rounded-full overflow-hidden mt-0.5 ${spacious ? 'h-1' : 'h-0.5'}`}>
          {bPct !== null && <div className="h-full rounded-full" style={{ width: `${Math.min(bPct, 100)}%`, background: bColor }} />}
        </div>
      )}
      {compact && (
        <div className="flex items-baseline gap-1.5 mt-0.5">
          <span className="text-xs tabular-nums" style={{ color: noData ? '#4a4a4a' : color }}>
            {noData || pct === null ? '—' : `${pct.toFixed(1)}%`}
          </span>
          {secondary && <span className="text-[10px] tabular-nums opacity-85" style={{ color: bColor }}>{bText}</span>}
        </div>
      )}
    </div>
  )
})

export const WheelCard = memo(function WheelCard({
  pos, corner, surface, inner, brake, wear, blisters, noData, compact, level, isDark = true, view, history, telemetry, secondaryValues, secondaryLatest, secondaryWear,
}: {
  pos: string; corner: Corner; surface: number; inner: number; brake: number
  wear: number | null; blisters: number | null; noData?: boolean; compact?: boolean; level?: number; isDark?: boolean
  view?: 'chart' | 'table'; history?: AlignedTable; telemetry?: ColumnView<TelemetryRow>
  /** Table view with a second file: B's surface, inner and brake for a row (Tyre tables 1). */
  secondaryValues?: (sessionTime: number, x: number) => readonly number[] | null
  /**
   * A second file open: B's newest surface, inner and brake temperatures (null
   * while B has none), drawn a size smaller under A's at every level and
   * colouring B's figures in the table view. Absent with one file.
   */
  secondaryLatest?: { surface: number; inner: number; brake: number } | null
  /** B's wear, with `secondaryLatest`. */
  secondaryWear?: number | null
}) {
  const ramp = useColorFn(null, null, isDark)
  const getTableValues = useCallback((rows: ColumnView<TelemetryRow>, i: number) => [
    rows.num(`tyre_temp_surface_${corner}`, i),
    rows.num(`tyre_temp_inner_${corner}`, i),
    rows.num(`brake_temp_${corner}`, i),
  ], [corner])

  const bSurface = secondaryLatest?.surface
  const bInner = secondaryLatest?.inner
  const bBrake = secondaryLatest?.brake
  const tableCols = useMemo((): GraphTableColumn[] => {
    const bColor = (scale: string, value: number | undefined) =>
      value !== undefined && Number.isFinite(value) ? ramp(scale, value) ?? '#888' : undefined
    return [
      { header: 'Surface', color: ramp('temp.tyre', surface) ?? '#888', secondaryColor: bColor('temp.tyre', bSurface),  format: v => `${Math.round(v)}°C` },
      { header: 'Inner',   color: ramp('temp.tyre', inner) ?? '#888',   secondaryColor: bColor('temp.tyre', bInner),    format: v => `${Math.round(v)}°C` },
      { header: 'Brake',   color: ramp('temp.brake', brake) ?? '#888',  secondaryColor: bColor('temp.brake', bBrake),   format: v => `${Math.round(v)}°C` },
    ]
  }, [ramp, surface, inner, brake, bSurface, bInner, bBrake])

  if (view === 'table' && history) {
    // Tyre cards are otherwise content-height (sized to their live-value rows), but a
    // scrolling table needs a real box to fill — give it an explicit height rather than
    // relying on flex-1 against an ancestor that may not itself have a definite height.
    return (
      <div className="flex-1 min-w-0 overflow-hidden relative h-64">
        <GraphTable columns={tableCols} data={history} liveRows={telemetry} getLiveValues={getTableValues} edgePadRem={0} noBorderTop secondaryValues={secondaryValues} />
      </div>
    )
  }
  // `level` (Overview) takes precedence; `compact` (Tyres page) maps to level 5 / 0.
  const lvl = Math.max(0, Math.min(6, level ?? (compact ? 5 : 0)))
  // Only the Overview page passes `level` explicitly — the Tyres page's own WheelCard
  // usage (via `compact`) keeps the original stretched/justify-between layout, since
  // it stacks 4 cards in a fixed-height flex column that relies on that fill behaviour.
  const isOverviewNormal = level !== undefined && lvl === 0
  const isSpacious = lvl === 6
  const abbrev = pos.split(/\s+/).map(w => w[0]).join('').toUpperCase()

  // The four metrics, in native's Surface/Inner/Brake/Wear order, each with its
  // ramped colour. Temps are integers with °C; wear is an integer percent.
  const noWear = noData || wear === null
  // File B's figure for one metric; undefined with one file.
  const hasSecondary = secondaryLatest !== undefined
  const figureB = (value: number | null | undefined, scale: string, unit: string): SecondaryFigureValue | undefined => {
    if (!hasSecondary) return undefined
    return value != null && Number.isFinite(value)
      ? { value: String(Math.round(value)), unit, color: ramp(scale, value) ?? '#888' }
      : { value: '—' }
  }
  const surfaceFigureB = figureB(secondaryLatest?.surface, 'temp.tyre', '°C')
  const innerFigureB = figureB(secondaryLatest?.inner, 'temp.tyre', '°C')
  const brakeFigureB = figureB(secondaryLatest?.brake, 'temp.brake', '°C')
  const wearFigureB = figureB(secondaryWear, 'wear', '%')
  const metrics = [
    { label: 'Surface', text: noData ? '—' : `${Math.round(surface)}°C`, color: noData ? '#4a4a4a' : (ramp('temp.tyre', surface) ?? '#888'), b: surfaceFigureB },
    { label: 'Inner',   text: noData ? '—' : `${Math.round(inner)}°C`,   color: noData ? '#4a4a4a' : (ramp('temp.tyre', inner) ?? '#888'), b: innerFigureB },
    { label: 'Brake',   text: noData ? '—' : `${Math.round(brake)}°C`,   color: noData ? '#4a4a4a' : (ramp('temp.brake', brake) ?? '#888'), b: brakeFigureB },
    { label: 'Wear',    text: noWear ? '—' : `${Math.round(wear!)}%`,     color: noWear ? '#4a4a4a' : (ramp('wear', wear!) ?? '#888'), b: wearFigureB },
  ]

  // ── Compact 1 & 2: the four metrics as one horizontal row (± a name heading) ──
  if (lvl === 1 || lvl === 2) {
    const row = (
      <div className="flex items-stretch w-full">
        {metrics.map((m, i) => (
          <div key={m.label} className={`flex-1 min-w-0 flex items-baseline justify-between gap-2 px-3 py-1 ${i > 0 ? 'border-l border-[var(--border)]' : ''}`}>
            <span className="text-[9px] uppercase tracking-wide text-[var(--text-secondary)]">{m.label}</span>
            <span className="flex flex-col items-end">
              <span className="text-[11px] font-bold tabular-nums" style={{ color: m.color }}>{m.text}</span>
              {m.b && <SecondaryFigure figure={m.b} density="compact" className="[&>span:first-child]:text-[10px]" />}
            </span>
          </div>
        ))}
      </div>
    )
    return (
      <div className="flex-1 min-w-0 overflow-hidden flex flex-col justify-center">
        {lvl === 1 && (
          <div className="text-[10px] font-bold uppercase tracking-widest text-[var(--text-secondary)] text-center pt-1 pb-1 border-b border-[var(--border)]">
            {pos}
          </div>
        )}
        {row}
      </div>
    )
  }

  // ── Compact 3 & 4: a single line — name (± metric labels) then the values ──
  if (lvl === 3 || lvl === 4) {
    const showLabels = lvl === 4
    return (
      <div className="flex-1 min-w-0 overflow-hidden flex items-center gap-2 px-3 py-1">
        <span className="text-[10px] font-bold uppercase tracking-widest text-[var(--text-secondary)] shrink-0">
          {lvl === 4 ? abbrev : pos}
        </span>
        <div className="flex-1 min-w-0" />
        <div className={`flex items-baseline ${showLabels ? 'gap-1.5' : 'gap-3'} shrink-0`}>
          {metrics.map(m => (
            <span key={m.label} className={`flex items-baseline gap-1 ${showLabels ? 'pl-1.5' : ''}`}>
              {showLabels && <span className="text-[9px] text-[var(--text-secondary)]">{m.label}</span>}
              <span className="flex flex-col items-end">
                <span className="text-[11px] font-bold tabular-nums" style={{ color: m.color }}>{m.text}</span>
                {m.b && <SecondaryFigure figure={m.b} density="compact" className="[&>span:first-child]:text-[10px]" />}
              </span>
            </span>
          ))}
        </div>
      </div>
    )
  }

  // ── Level 0 (Normal), Level 6 (Spacious), & Level 5 (earlier compact column card) ──
  const isCompactCol = lvl === 5
  const padding = isCompactCol ? 'p-2' : isSpacious ? 'p-5' : (isOverviewNormal ? 'p-3' : 'p-4')
  const labelMb = isCompactCol ? 'mb-1' : isSpacious ? 'mb-3' : (isOverviewNormal ? 'mb-2' : 'mb-3')
  const dividerMy = isSpacious ? 'my-2' : (isOverviewNormal ? 'my-1' : 'my-1.5')
  return (
    <div className={`flex-1 min-w-0 overflow-hidden flex flex-col ${isOverviewNormal && !isSpacious ? '' : 'justify-between'} ${padding}`}>
      <div className={`${isSpacious ? 'text-xs font-black' : 'text-[10px] font-bold'} text-[var(--text-secondary)] uppercase tracking-widest ${labelMb}`}>
        {pos}
      </div>
      <TempRow label={isSpacious ? "Surface Temp" : "Surface"} value={surface} color={ramp('temp.tyre', surface) ?? '#888'} noData={noData} compact={isCompactCol} spacious={isSpacious} secondary={surfaceFigureB} />
      <TempRow label={isSpacious ? "Inner Temp" : "Inner"}   value={inner}   color={ramp('temp.tyre', inner) ?? '#888'}   noData={noData} compact={isCompactCol} spacious={isSpacious} secondary={innerFigureB} />
      {!isCompactCol && <div className={`${dividerMy} border-t border-[var(--border)]`} />}
      <TempRow label={isSpacious ? "Brake Temp" : "Brake"}   value={brake}   color={ramp('temp.brake', brake) ?? '#888'}  noData={noData} compact={isCompactCol} spacious={isSpacious} secondary={brakeFigureB} />
      <div className={(isOverviewNormal || isSpacious) && !isCompactCol ? (isSpacious ? 'mt-3' : 'mt-2') : undefined}>
        <WearBar pct={wear} blisters={blisters} noData={noData} compact={isCompactCol} spacious={isSpacious} isDark={isDark}
          secondary={hasSecondary ? { pct: secondaryWear != null && Number.isFinite(secondaryWear) ? secondaryWear : null } : undefined} />
      </div>
    </div>
  )
})


const EMPTY_HISTORY: AlignedTable = [new Float64Array(0)]
const EMPTY_CORNER_HISTORIES: Record<'fl' | 'fr' | 'rl' | 'rr', AlignedTable> = {
  fl: EMPTY_HISTORY, fr: EMPTY_HISTORY, rl: EMPTY_HISTORY, rr: EMPTY_HISTORY,
}

const CORNERS = ['fl', 'fr', 'rl', 'rr'] as const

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

const CORNER_LABELS = { fl: 'Front Left', fr: 'Front Right', rl: 'Rear Left', rr: 'Rear Right' } as const

// B's stream lands up to a frame behind the playhead; a row at A's newest
// moment still pairs with B's newest sample within this.
const STREAM_LAG_S = 0.25

/** `rows`' sample nearest session time `t`; -1 outside them (past the newest by more than `lag`). */
function nearestRow(rows: ColumnView<TelemetryRow> | undefined, t: number, lag: number): number {
  return rows ? nearestRowIndex(rows.length, i => rows.time(i), t, lag) : -1
}

type SecondaryPairing = (sessionTime: number, x: number) => { rows: ColumnView<TelemetryRow>; index: number } | null
const NO_PAIRING: SecondaryPairing = () => null

/**
 * File B's telemetry sample paired with file A's table row (null: B has none
 * there, shown as "—"):
 *  - lap windows: B's sample at the same lap distance on B's copy of the lap
 *    (laps stay in step by number), none while B's stream is still on the lap
 *    before;
 *  - time windows and All Laps: B's sample at the same moment of the
 *    lap-synced timeline (tnrp/MergedLapTimeline.h), holding B's last frame
 *    where B holds, read from the history B's stream keeps for the window
 *    (as B's chart halves read it) or from B's current lap.
 * Null when not `enabled` (one file, or no corner in the table view).
 */
function useSecondaryPairing(enabled: boolean, windowSeconds: number): SecondaryPairing | null {
  const coordinates = useChartCoordinates()
  const secondaryLap = useSecondaryLapState()
  const distanceMode = coordinates.distanceMode
  const allLapsMode = coordinates.allLapsMode
  useSecondaryHistoryNeed(enabled && !distanceMode
    ? { mask: DATA_ROW.telemetry, seconds: allLapsMode ? -1 : windowSeconds }
    : null)
  const history = useSecondaryState().history
  const lap = secondaryLap?.lapData ?? null
  const lapNum = secondaryLap?.lapNum ?? null
  const timeline = secondaryLap?.timeline ?? null
  const hasSecondary = secondaryLap !== null
  return useMemo<SecondaryPairing | null>(() => {
    if (!enabled) return null
    if (!hasSecondary) return NO_PAIRING
    if (distanceMode) {
      const rows = lap && lap.lapNum === lapNum ? lap.telemetry : undefined
      const progress = rows ? buildLapProgressMap(lap) : null
      if (!rows || !progress) return NO_PAIRING
      return (_sessionTime, x) => {
        const index = nearestRow(rows, interpolateTimeAtDistance(progress, x), 0)
        return index < 0 ? null : { rows, index }
      }
    }
    if (!timeline) return NO_PAIRING
    const sources = [history?.telemetry, lap?.telemetry]
    return sessionTime => {
      const merged = mergedTimeForA(timeline, sessionTime)
      const bTime = merged === null ? null : positionAt(timeline, merged).b.time
      if (bTime === null) return null
      for (const rows of sources) {
        const index = nearestRow(rows, bTime, STREAM_LAG_S)
        if (rows && index >= 0) return { rows, index }
      }
      return null
    }
  }, [enabled, hasSecondary, distanceMode, lap, lapNum, timeline, history])
}

/** Per corner, B's surface, inner and brake paired with a table-view row (see `useSecondaryPairing`). */
export function useSecondaryCornerValues(enabled: boolean, windowSeconds: number) {
  const pairing = useSecondaryPairing(enabled, windowSeconds)
  return useMemo(() => Object.fromEntries(CORNERS.map(corner => [corner, pairing ? (sessionTime: number, x: number) => {
    const hit = pairing(sessionTime, x)
    if (!hit) return null
    const { rows, index } = hit
    return [rows.num(`tyre_temp_surface_${corner}`, index), rows.num(`tyre_temp_inner_${corner}`, index), rows.num(`brake_temp_${corner}`, index)]
  } : undefined])) as Record<Corner, ((sessionTime: number, x: number) => readonly number[] | null) | undefined>, [pairing])
}

const ThermalPanel = memo(function ThermalPanel({ latest, damage, telemetry, damageHistory, view, tyreWearMode, thermalGraphs, thermalCards, isDark, tyresLevel = 0, graphViews, cardViews, windowSeconds = 30, yAxis }: Props) {
  const fullLapMode = useChartCoordinates().allLapsMode
  // A second file open: every card level shows B's figures under A's, and
  // corners in the table view pair B's values under A's (Tyre tables 1).
  const secondary = useSecondaryCards()
  const pairedTable = secondary !== null && view === 'cards' && CORNERS.some(corner => thermalCards[corner] && cardViews?.[corner] === 'table')
  const secondaryValues = useSecondaryCornerValues(pairedTable, windowSeconds)
  const sf = { fl: latest?.tyre_temp_surface_fl ?? 0, fr: latest?.tyre_temp_surface_fr ?? 0, rl: latest?.tyre_temp_surface_rl ?? 0, rr: latest?.tyre_temp_surface_rr ?? 0 }
  const inn = { fl: latest?.tyre_temp_inner_fl   ?? 0, fr: latest?.tyre_temp_inner_fr   ?? 0, rl: latest?.tyre_temp_inner_rl   ?? 0, rr: latest?.tyre_temp_inner_rr   ?? 0 }
  const brk = { fl: latest?.brake_temp_fl        ?? 0, fr: latest?.brake_temp_fr        ?? 0, rl: latest?.brake_temp_rl        ?? 0, rr: latest?.brake_temp_rr        ?? 0 }

  // Graph view does not consume per-corner uPlot columns; avoid rebuilding all
  // thirteen typed arrays on every telemetry publication while it is active.
  const tableCorners = useMemo(() => Object.fromEntries(CORNERS.map(corner => [
    corner,
    view !== 'graphs' && thermalCards[corner] && cardViews?.[corner] === 'table',
  ])) as Record<Corner, boolean>, [cardViews, thermalCards, view])
  const cornerHistory = useCornerHistories(telemetry, tableCorners, fullLapMode)

  // Tyre cards are content-height (at every density level) so the strip is short —
  // stretching them to fill the flex region just spreads the rows apart with gaps.
  const compactCards = view === 'cards'

  return (
    <div className={compactCards ? '' : 'h-full'}>
      {view === 'graphs' ? (
        <div className="h-full">
          <TyreTrendCharts telemetry={telemetry} damageHistory={damageHistory} tyreWearMode={tyreWearMode} visibleGraphs={thermalGraphs} isDark={isDark} graphViews={graphViews} windowSeconds={windowSeconds} fastScroll yAxis={yAxis} sectionGroup="overview" />
        </div>
      ) : (
        <div className={`flex divide-x divide-[var(--border)] ${compactCards ? '' : 'h-full'}`}>
          {CORNERS.filter(corner => thermalCards[corner]).map(corner => (
            <WheelCard key={corner} pos={CORNER_LABELS[corner]} corner={corner} surface={sf[corner]} inner={inn[corner]} brake={brk[corner]}
              wear={damage?.[`tyre_wear_${corner}`] ?? null} blisters={damage?.[`blisters_${corner}`] ?? null} noData={!latest} level={tyresLevel} isDark={isDark}
              view={cardViews?.[corner]} history={cornerHistory[corner]} telemetry={telemetry}
              secondaryValues={secondaryValues[corner]} {...secondaryCornerProps(secondary, corner)} />
          ))}
        </div>
      )}
    </div>
  )
})

/** File B's figures for one corner's card: absent with one file, null values while B has no rows. */
export function secondaryCornerProps(secondary: { latest: TelemetryRow | null; damage: DamageRow | null } | null, corner: Corner) {
  if (!secondary) return {}
  return {
    secondaryLatest: secondary.latest ? {
      surface: secondary.latest[`tyre_temp_surface_${corner}`],
      inner: secondary.latest[`tyre_temp_inner_${corner}`],
      brake: secondary.latest[`brake_temp_${corner}`],
    } : null,
    secondaryWear: secondary.damage?.[`tyre_wear_${corner}`] ?? null,
  }
}
export default ThermalPanel
