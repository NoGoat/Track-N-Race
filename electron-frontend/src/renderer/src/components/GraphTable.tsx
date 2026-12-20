import { useRef, useState, useLayoutEffect, useCallback, useEffect, useMemo, useSyncExternalStore } from 'react'
import { flushSync } from 'react-dom'
import { ChevronDown } from 'lucide-react'
import type { AlignedTable } from '../types'
import { BUTTON_CLASS } from '../lib/buttonStyles'
import { formatChartDistance, useChartCoordinates } from '../lib/chartCoordinates'
import { subscribeAllLapsData } from '../stores/telemetryStore'
import { HISTORY_ROW } from '../lib/historyDependencies'
import type { ColumnView } from '../lib/columnStore'
import { useLapDataSide } from '../lib/lapDataSide'
import { useSecondaryLapState, useSplitTable, type SplitTableSource } from '../lib/chartSplit'
import { mergedTimeForA, mergedTimeForB, positionAt, type MergedTimeline } from '../lib/mergedTimeline'
import { useSecondaryLive } from '../lib/secondaryLive'
import { mergedRowAt, nearestRowIndex } from '../lib/rowPairing'
import { fileLetter, useFilesSwapped } from '../lib/filesSwapped'

// Raw-values table shown in place of a telemetry graph (the Chart→Table view mode
// ported from qt_frontend's GraphTable). One leading time column + one column
// per series, oldest at the top / newest at the bottom, holding every sample in the
// data the chart already built. Full-lap modes read the store's in-place source
// rows directly and share its imperative update signal with the WebGL charts.
// Auto-scrolls to the newest row unless the user has scrolled up to inspect
// history. Only the handful of on-screen rows are rendered (fixed-height
// virtualisation), so a full race of streaming data stays cheap.
//
// In a split chart with a second file open (Chart tables 3), B's half hands
// its rows to A's half, which draws one table across both halves:
//  - 760px wide and up: A's columns mirrored against B's on a shared distance
//    (or time) spine, each row one A sample with B's at the same point;
//  - narrower: A's and B's rows interleaved in distance order, every sample
//    of both listed, or (Tyres graph tables 1) B's value under A's in each cell.

export interface GraphTableColumn {
  header: string
  color?: string
  /** File B's value colour under A's (secondaryValues); `color` when absent. */
  secondaryColor?: string
  format: (v: number) => string
}

const ROW_H = 26
// With a second file each cell holds B's value under A's (Tyre tables 1).
const PAIRED_ROW_H = 38
// Split chart tables, by the table's own width.
const WIDE_MIN_W = 1500
const REGULAR_MIN_W = 760
const SPINE_W = 96
const LETTER_W = 18
const STACKED_ROW_H = 32
// B's stream lands up to a frame behind the playhead; A's newest row still
// pairs with B's newest sample within this.
const STREAM_LAG_S = 0.25
const OVERSCAN = 6
const FULL_LAP_REFRESH_MS = 200

function fmtTime(s: number): string {
  const m   = Math.floor(s / 60)
  const sec = Math.floor(s % 60)
  const ms  = Math.floor((s % 1) * 1000)
  return `${m}:${String(sec).padStart(2, '0')}.${String(ms).padStart(3, '0')}`
}

/** A figure without its unit, for compact tables ("94°C" → "94°", "690.0kW" → "690.0"). */
function bare(text: string): string {
  return text.replace(/°C$/, '°').replace(/(\d)\s*[A-Za-z%]+$/, '$1')
}

type SplitLayout = 'single' | 'mirror' | 'interleave' | 'stacked'

const NO_ROWS = new Float64Array()
const noSubscribe = () => () => {}
const getFalse = () => false
const getNull = () => null

export default function GraphTable<T extends { session_time: number }>({ columns, data, liveRows, getLiveValues, allLapsDataMask = HISTORY_ROW.telemetry, edgePadRem = 1, noBorderTop = false, secondaryValues, compactPairing = 'interleave' }: {
  columns: GraphTableColumn[]
  data: AlignedTable
  // Full-lap store views grow in place to avoid copying an entire race on
  // every packet. Read those columns directly and repaint this virtual table
  // at a bounded UI rate; finite/distance modes continue using `data`.
  liveRows?: ColumnView<T>
  getLiveValues?: (rows: ColumnView<T>, i: number) => readonly number[]
  allLapsDataMask?: number
  // How far (in rem) the table should break out of its container's padding on the
  // right/bottom so it sits flush against the panel edge/border instead of
  // floating with a gap — matches the parent's own padding (defaults to 1rem).
  // The left edge never breaks out: .chart-panel has no left padding, so a
  // negative left offset would push the first column outside the panel.
  edgePadRem?: number
  // Omit the top border — for callers whose container already has a border/divider
  // immediately above the table, where the default border-t would double up.
  noBorderTop?: boolean
  /**
   * With a second file open: file B's values for the row at this session time
   * and chart X, one per column, shown a size smaller under A's (null: B has
   * no sample there). Rows grow to fit both.
   */
  secondaryValues?: (sessionTime: number, x: number) => readonly number[] | null
  /**
   * A split chart's table under 760px wide: A and B rows interleaved
   * (Chart tables 3), or B's value under A's in each cell (Tyres graph tables 1).
   */
  compactPairing?: 'interleave' | 'stacked'
}) {
  // A race file B leads as the recording but keeps its letter (lib/filesSwapped.tsx).
  const filesSwapped = useFilesSwapped()
  const coordinates = useChartCoordinates()
  const side        = useLapDataSide()
  const splitStore  = useSplitTable()
  const splitSide   = splitStore && side ? side.side : null
  const aTableOn    = useSyncExternalStore(splitStore?.subscribe ?? noSubscribe, splitStore?.getA ?? getFalse)
  const bSource     = useSyncExternalStore(splitStore?.subscribe ?? noSubscribe, splitStore?.getB ?? getNull)
  const timeline    = useSecondaryLapState()?.timeline ?? null
  const live        = useSecondaryLive()
  // B's half of a split chart hands its rows to A's table and draws nothing.
  const handedOver  = splitSide === 'B' && aTableOn
  const scrollRef   = useRef<HTMLDivElement>(null)
  const pinnedRef   = useRef(true)              // mirrors `pinned` for subscription callbacks
  const [scrollTop, setScrollTop] = useState(0)
  const [viewH, setViewH]         = useState(0)
  const [viewW, setViewW]         = useState(0)
  const [pinned, setPinned]       = useState(true) // are we pinned to the live edge?
  const [frozenN, setFrozenN]     = useState<number | null>(null) // row count snapshot while scrolled away
  const [frozenNB, setFrozenNB]   = useState<number | null>(null) // B's row count snapshot while scrolled away
  const [, forceLiveRender]       = useState(0)
  const [revisions, setRevisions] = useState({ lap: coordinates.lapRevision, history: coordinates.historyRevision })

  if ((coordinates.distanceMode && revisions.lap !== coordinates.lapRevision) ||
      revisions.history !== coordinates.historyRevision) {
    setRevisions({ lap: coordinates.lapRevision, history: coordinates.historyRevision })
    setPinned(true)
    setFrozenN(null)
    setFrozenNB(null)
  }
  useLayoutEffect(() => { pinnedRef.current = pinned }, [pinned])

  useEffect(() => {
    if (!coordinates.allLapsMode || !liveRows || !getLiveValues) return
    let timer: ReturnType<typeof setTimeout> | null = null
    const unsubscribe = subscribeAllLapsData(allLapsDataMask, () => {
      if (!pinnedRef.current || timer !== null) return
      timer = setTimeout(() => {
        timer = null
        if (pinnedRef.current) forceLiveRender(revision => revision + 1)
      }, FULL_LAP_REFRESH_MS)
    })
    return () => {
      unsubscribe()
      if (timer !== null) clearTimeout(timer)
    }
  }, [allLapsDataMask, coordinates.allLapsMode, getLiveValues, liveRows])

  const xs = (data[0] as Float64Array | undefined) ?? NO_ROWS
  const useLiveRows = coordinates.allLapsMode && liveRows !== undefined && getLiveValues !== undefined
  const liveStart = useLiveRows && coordinates.stintLapsMode
    ? liveRows.lowerBound(coordinates.historyStartTime, true)
    : 0
  const liveN = useLiveRows ? liveRows.length - liveStart : xs.length
  const columnCount = columns.length

  // This half's rows: A's own, or B's for A's table.
  const ownSource = useMemo<SplitTableSource>(() => {
    const liveIndex = (i: number) => useLiveRows && liveStart + i < liveRows!.length ? liveStart + i : -1
    return {
      n: liveN,
      time: i => {
        const li = liveIndex(i)
        return li >= 0 ? liveRows!.time(li) : xs[i]
      },
      values: i => {
        const li = liveIndex(i)
        if (li >= 0) return getLiveValues!(liveRows!, li)
        const out: number[] = []
        for (let ci = 0; ci < columnCount; ci++) out.push((data[ci + 1] as Float64Array)[i])
        return out
      },
      getX: coordinates.getX,
      distanceMode: coordinates.distanceMode,
    }
    // liveN follows liveRows' in-place growth, so B's half republishes as it streams.
  }, [columnCount, data, liveN, useLiveRows, liveStart, liveRows, xs, getLiveValues, coordinates.getX, coordinates.distanceMode])

  useLayoutEffect(() => {
    if (splitSide !== 'A' || !splitStore) return
    splitStore.setA(true)
    return () => splitStore.setA(false)
  }, [splitSide, splitStore])
  useLayoutEffect(() => {
    if (splitSide === 'B' && splitStore) splitStore.setB(ownSource)
  }, [ownSource, splitSide, splitStore])
  useLayoutEffect(() => {
    if (splitSide !== 'B' || !splitStore) return
    return () => splitStore.setB(null)
  }, [splitSide, splitStore])

  // A's half of a split chart: one table for both files, laid out by its own width.
  const tier = viewW >= WIDE_MIN_W ? 'wide' : viewW >= REGULAR_MIN_W ? 'regular' : 'compact'
  // Until B's half hands its rows over (B showing "No lap N" or no data),
  // A's table stays a one-file table in its own half.
  const layout: SplitLayout = splitSide !== 'A' || !bSource ? 'single'
    : tier !== 'compact' ? 'mirror'
    : compactPairing === 'stacked' ? 'stacked' : 'interleave'
  const rowH = layout === 'single' ? (secondaryValues ? PAIRED_ROW_H : ROW_H) : layout === 'stacked' ? STACKED_ROW_H : ROW_H

  // While scrolled away from the bottom, freeze the rendered row count at the
  // snapshot taken when the user scrolled off — new samples keep landing in `data`
  // in the background, but the table itself doesn't grow/shift under the user.
  const nA = pinned ? liveN : (frozenN ?? liveN)
  const liveNB = layout === 'single' || !bSource ? 0 : bSource.n
  const nB = pinned ? liveNB : Math.min(frozenNB ?? liveNB, liveNB)
  const n = layout === 'interleave' ? nA + nB : nA
  const liveNBRef = useRef(liveNB)
  useLayoutEffect(() => { liveNBRef.current = liveNB }, [liveNB])

  useLayoutEffect(() => {
    const el = scrollRef.current
    if (!el) return
    // Applied before the next paint: when B's half hands over, this table
    // doubles in width and must not show a frame of the narrow layout.
    const ro = new ResizeObserver(() => flushSync(() => { setViewH(el.clientHeight); setViewW(el.clientWidth) }))
    ro.observe(el)
    setViewH(el.clientHeight)
    setViewW(el.clientWidth)
    return () => ro.disconnect()
  }, [handedOver])

  // Keep the newest row in view as data streams in, unless the user scrolled up.
  useLayoutEffect(() => {
    const el = scrollRef.current
    if (el && pinned) el.scrollTop = el.scrollHeight
  }, [n, viewH, pinned, rowH])

  const onScroll = useCallback(() => {
    const el = scrollRef.current
    if (!el) return
    // Only the "Scroll to Bottom" button re-pins — manually scrolling back down to the
    // (frozen) bottom edge should NOT resume autoscroll on its own.
    const atBottom = el.scrollHeight - el.scrollTop - el.clientHeight < rowH * 1.5
    if (!atBottom && pinnedRef.current) {
      pinnedRef.current = false
      setFrozenN(liveN)
      setFrozenNB(liveNBRef.current)
      setPinned(false)
    }
    setScrollTop(el.scrollTop)
  }, [liveN, rowH])

  const scrollToBottom = useCallback(() => {
    pinnedRef.current = true
    setFrozenN(null)
    setFrozenNB(null)
    setPinned(true)
    // Wait for the re-render (with the live row count) to size the scroller before jumping.
    requestAnimationFrame(() => {
      const el = scrollRef.current
      if (el) el.scrollTop = el.scrollHeight
    })
  }, [])

  // B's row for A's row: at the same lap distance in distance modes, else at
  // the same moment of the lap-synced timeline (tnrp/MergedLapTimeline.h),
  // holding B's last frame where B holds. -1: B has none there ("—").
  const pairB = useMemo(() => {
    if ((layout !== 'mirror' && layout !== 'stacked') || !bSource) return null
    const key = bSource.distanceMode
      ? (j: number) => bSource.getX(bSource.time(j))
      : (j: number) => bSource.time(j)
    return (tA: number, xA: number): number => {
      if (coordinates.distanceMode && bSource.distanceMode) return nearestRowIndex(nB, key, xA, 0)
      if (coordinates.distanceMode || bSource.distanceMode || !timeline) return -1
      const merged = mergedTimeForA(timeline, tA)
      const bTime = merged === null ? null : positionAt(timeline, merged).b.time
      return bTime === null ? -1 : nearestRowIndex(nB, key, bTime, STREAM_LAG_S)
    }
  }, [layout, bSource, nB, coordinates.distanceMode, timeline])

  // Interleaved rows run in lap-distance order in distance modes, else in
  // lap-synced (merged) time order.
  const mergeKeys = useMemo(() => {
    const keyOf = (src: SplitTableSource, toMerged: (t: MergedTimeline, time: number) => number | null) =>
      src.distanceMode
        ? (i: number) => src.getX(src.time(i))
        : (i: number) => { const t = src.time(i); return timeline ? toMerged(timeline, t) ?? t : t }
    if (layout !== 'interleave' || !bSource) return null
    return { a: keyOf(ownSource, mergedTimeForA), b: keyOf(bSource, mergedTimeForB) }
  }, [layout, ownSource, bSource, timeline])

  if (handedOver) return null

  const timeHeader = coordinates.distanceMode ? 'Distance' : 'Time'
  const labelFor = (src: SplitTableSource, t: number) => coordinates.distanceMode ? formatChartDistance(src.getX(t)) : fmtTime(t)
  const valueText = (c: GraphTableColumn, v: number | undefined, units: boolean) => {
    if (v === undefined || !Number.isFinite(v)) return '—'
    return units ? c.format(v) : bare(c.format(v))
  }
  const nc = columns.length
  const repeat = (k: number) => k > 0 ? `repeat(${k}, minmax(0, 1fr))` : ''
  const gridCols = layout === 'mirror' ? `${repeat(nc)} ${SPINE_W}px ${repeat(nc)}`
    : layout === 'interleave' ? `${LETTER_W}px ${repeat(nc + 1)}`
    : repeat(nc + 1)
  const fs = tier === 'wide' ? 13 : 12
  const cellPad = layout === 'interleave' || layout === 'stacked' ? 'px-2' : 'px-3'
  const reversed = columns.map((c, ci) => ({ c, ci })).reverse()

  const total    = n * rowH
  const first    = Math.max(0, Math.min(Math.max(0, n - 1), Math.floor(scrollTop / rowH) - OVERSCAN))
  const count    = Math.max(0, Math.min(n - first, Math.ceil(viewH / rowH) + OVERSCAN * 2))

  const rows: React.ReactNode[] = []
  for (let k = 0; k < count; k++) {
    const i = first + k
    const rowClass = `grid items-center hover:bg-[var(--bg-hover)] ${i < n - 1 ? 'border-b border-[var(--border)]' : ''}`
    const rowStyle = { position: 'absolute' as const, top: i * rowH, height: rowH, left: 0, right: 0, gridTemplateColumns: gridCols }

    if (layout === 'interleave') {
      const at = mergedRowAt(i, nA, nB, mergeKeys!.a, mergeKeys!.b)
      const src = at.b ? bSource! : ownSource
      const t = src.time(at.index)
      const values = src.values(at.index)
      const size = at.b ? 11 : 12
      const opacity = at.b ? 0.8 : 1
      rows.push(
        <div key={i} style={rowStyle} className={rowClass}>
          <span className="px-1 text-[10px] font-bold" style={{ color: at.b ? 'var(--file-b)' : 'var(--file-a)' }}>{fileLetter(!at.b, filesSwapped)}</span>
          <span className={`${cellPad} tabular-nums text-[var(--text-secondary)] truncate`} style={{ fontSize: size, opacity }}>{labelFor(src, t)}</span>
          {columns.map((c, ci) => (
            <span key={ci} className={`${cellPad} font-medium tabular-nums truncate`} style={{ color: c.color, fontSize: size, opacity }}>{valueText(c, values[ci], false)}</span>
          ))}
        </div>,
      )
      continue
    }

    const rowTime = ownSource.time(i)
    const aValues = ownSource.values(i)
    const rowX = coordinates.getX(rowTime)

    if (layout === 'mirror' || layout === 'stacked') {
      const bIndex = pairB ? pairB(rowTime, rowX) : -1
      const bValues = bIndex >= 0 ? bSource!.values(bIndex) : null
      if (layout === 'mirror') {
        rows.push(
          <div key={i} style={rowStyle} className={rowClass}>
            {reversed.map(({ c, ci }) => (
              <span key={`a${ci}`} className="px-3 text-right font-medium tabular-nums truncate" style={{ color: c.color, fontSize: fs }}>{valueText(c, aValues[ci], true)}</span>
            ))}
            <span className="px-3 self-stretch flex items-center justify-center tabular-nums text-[var(--text-secondary)] bg-[var(--bg-accent)] truncate" style={{ fontSize: fs }}>{labelFor(ownSource, rowTime)}</span>
            {columns.map((c, ci) => (
              <span key={`b${ci}`} className="px-3 font-medium tabular-nums truncate" style={{ color: bValues ? c.color : 'var(--text-secondary)', fontSize: fs }}>{valueText(c, bValues?.[ci], true)}</span>
            ))}
          </div>,
        )
      } else {
        rows.push(
          <div key={i} style={rowStyle} className={rowClass}>
            <span className={`${cellPad} text-[12px] tabular-nums text-[var(--text-secondary)] truncate`}>{labelFor(ownSource, rowTime)}</span>
            {columns.map((c, ci) => (
              <span key={ci} className={`${cellPad} flex flex-col min-w-0 font-medium tabular-nums`}>
                <span className="text-[12px] leading-[15px] truncate" style={{ color: c.color }}>{valueText(c, aValues[ci], false)}</span>
                <span className="text-[10px] leading-[13px] opacity-80 truncate" style={{ color: bValues ? c.color : 'var(--text-secondary)' }}>{valueText(c, bValues?.[ci], false)}</span>
              </span>
            ))}
          </div>,
        )
      }
      continue
    }

    const bValues = secondaryValues ? secondaryValues(rowTime, rowX) : null
    rows.push(
      <div key={i} style={rowStyle} className={rowClass}>
        <span className={`px-3 text-[13px] tabular-nums text-[var(--text-secondary)] ${secondaryValues ? 'self-start pt-1' : ''}`}>{coordinates.distanceMode ? formatChartDistance(rowX) : fmtTime(rowTime)}</span>
        {columns.map((c, ci) => {
          const a = c.format(aValues[ci])
          if (!secondaryValues) {
            return <span key={ci} className="px-3 text-[13px] font-medium tabular-nums truncate" style={{ color: c.color }}>{a}</span>
          }
          const b = bValues?.[ci]
          return (
            <span key={ci} className="px-3 flex flex-col min-w-0 font-medium tabular-nums">
              <span className="text-[13px] leading-4 truncate" style={{ color: c.color }}>{a}</span>
              <span className="text-[11px] leading-[14px] opacity-80 truncate" style={{ color: c.secondaryColor ?? c.color }}>{b === undefined || !Number.isFinite(b) ? '—' : c.format(b)}</span>
            </span>
          )
        })}
      </div>,
    )
  }

  const headCell = 'text-[9px] uppercase tracking-widest text-[var(--text-secondary)] font-normal whitespace-nowrap overflow-hidden text-ellipsis'
  const fileLabel = (letter: 'A' | 'B', date: string | undefined) => (
    <><span className="font-bold pr-2" style={{ color: letter === 'A' ? 'var(--file-a)' : 'var(--file-b)' }}>{letter}</span>{date}</>
  )
  const span = { gridColumn: `span ${Math.max(1, nc)}` }
  const head = layout === 'mirror' ? (
    <div className="shrink-0 border-b border-[var(--border)] bg-[var(--bg-panel)]">
      <div style={{ gridTemplateColumns: gridCols }} className="grid h-[18px] items-center">
        <span style={span} className={`px-3 text-right ${headCell}`}>{fileLabel('A', live?.dateA)}</span>
        <span />
        <span style={span} className={`px-3 ${headCell}`}>{fileLabel('B', live?.dateB)}</span>
      </div>
      <div style={{ gridTemplateColumns: gridCols }} className="grid h-[18px] items-center">
        {reversed.map(({ c, ci }) => <span key={`a${ci}`} className={`px-3 text-right ${headCell}`}>{c.header}</span>)}
        <span className={`px-3 text-center ${headCell}`}>{timeHeader}</span>
        {columns.map((c, ci) => <span key={`b${ci}`} className={`px-3 ${headCell}`}>{c.header}</span>)}
      </div>
    </div>
  ) : (
    <div style={{ gridTemplateColumns: gridCols }} className="grid shrink-0 border-b border-[var(--border)] bg-[var(--bg-panel)]">
      {layout === 'interleave' && <span />}
      <span className={`${cellPad} py-1 ${headCell}`}>{timeHeader}</span>
      {columns.map((c, ci) => (
        <span key={ci} className={`${cellPad} py-1 ${headCell}`}>{c.header}</span>
      ))}
    </div>
  )

  return (
    <div
      style={{ top: 0, left: 0, right: `-${edgePadRem}rem`, bottom: `-${edgePadRem}rem` }}
      className={`absolute flex flex-col bg-[var(--bg-panel)] overflow-hidden ${noBorderTop ? '' : 'border-t border-[var(--border)]'}`}
    >
      <div className="overflow-x-auto flex-1 min-h-0 flex flex-col">
        {head}
        <div ref={scrollRef} onScroll={onScroll} className="flex-1 min-h-0 overflow-y-auto relative">
          <div style={{ height: total, position: 'relative' }}>{rows}</div>
        </div>
      </div>
      {!pinned && (
        <button
          onClick={scrollToBottom}
          className={`${BUTTON_CLASS} absolute bottom-3 right-3 z-10 !bg-[var(--bg-menu)] shadow-[0_2px_8px_rgba(0,0,0,0.35)] hover:!bg-[var(--bg-hover)]`}
        >
          <ChevronDown size={12} />
          <span>Scroll to Bottom</span>
        </button>
      )}
    </div>
  )
}
