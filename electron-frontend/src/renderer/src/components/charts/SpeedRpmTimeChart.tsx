import { useEffect, useRef, useLayoutEffect } from 'react'
import { useSize } from '../../hooks/useSize'
import { ChartTooltipPortal, useChartTooltip } from '../../hooks/useChartTooltip'
import { formatChartDeltaTooltip } from '../../lib/chartDeltaTooltip'
import { useTimeChartScroll } from '../../hooks/useTimeChartScroll'
import { TimeChart, corePlugins, type TChart } from '../../lib/timechart/tc'
import { AXIS_LABEL_TOP_PADDING, createAxisPlugin, type AxisConfig } from '../../lib/timechart/axisPlugin'
import { AlignedDataBuffer, type SeriesData } from '../../lib/timechart/engine/core/alignedData'
import { seriesPointToPixels } from '../../lib/timechart/engine/core/nearestPoint'
import type { StatusRow, TelemetryRow } from '../../types'
import { useChartCoordinates } from '../../lib/chartCoordinates'
import { getChartComparisonLabel } from '../../lib/chartComparisonTooltip'
import { cursorSyncIdFor, useChartCursorSync, useChartCursorSyncFile } from '../../lib/chartCursorSync'
import { playbackDebug } from '../../lib/playbackDebug'
import { chartFont } from '../../lib/themeColors'
import { scheduleCooperativeTask } from '../../lib/cooperativeTask'
import { subscribeAllLapsData } from '../../stores/telemetryStore'
import { HISTORY_ROW } from '../../lib/historyDependencies'
import { emptyView, type ColumnView } from '../../lib/columnStore'
import { useRpmAxisMax } from '../../lib/rpmAxis'

// Specialized WebGL leaf: incrementally joins dense telemetry with sparse ERS
// status rows and owns buffers, axes, scrolling, comparison data, and drawing.
// Its parent supplies presentation state; this component never renders panel UI.
export type SpeedRpmSeriesId = 'speed' | 'rpm' | 'ers'
export type SpeedRpmSeriesColors = Record<SpeedRpmSeriesId, string>
export type SpeedRpmSeriesVisibility = Record<SpeedRpmSeriesId, boolean>

interface Props {
  isDark: boolean
  telemetry: ColumnView<TelemetryRow>
  statuses: ColumnView<StatusRow>
  comparisonTelemetry?: ColumnView<TelemetryRow>
  comparisonStatuses?: ColumnView<StatusRow>
  colors: SpeedRpmSeriesColors
  visibleSeries: SpeedRpmSeriesVisibility
  windowSeconds: number
  xTickFormat: (x: number) => string
  tooltipFormat: (x: number, values: number[], comparisonValues?: number[]) => string
  /**
   * Which scales carry labels. Two files side by side share their scales, so
   * A's half keeps the speed scale at the left and B's half the RPM and ERS
   * scales at the right, as Trends does. Fixed for the chart's life: the
   * caller remounts it when this changes.
   */
  axisLabels?: 'both' | 'left' | 'right'
}

// Plot padding (px) beside a side that carries no labels.
const UNLABELLED_PADDING = 8
const LEFT_LABELS_PADDING = 44
const RIGHT_LABELS_PADDING = 100

const EMPTY_STATUSES = emptyView<StatusRow>('status')
const SPEED_MAX = 380
const ERS_MAX = 100
const Y_TICKS = [0, 0.25, 0.5, 0.75, 1]

function blendComparisonColor(hex: string, isDark: boolean): string {
  const match = /^#([0-9a-f]{6})$/i.exec(hex)
  if (!match) return hex
  const value = Number.parseInt(match[1], 16)
  const bg = isDark ? [0x12, 0x14, 0x1f] : [0xeb, 0xea, 0xe6]
  const rgb = [(value >> 16) & 255, (value >> 8) & 255, value & 255]
  return `#${rgb.map((channel, i) => Math.round(channel * 0.35 + bg[i] * 0.65).toString(16).padStart(2, '0')).join('')}`
}

function denormalize(source: number[], target: number[], rpmMax: number): number[] {
  target[0] = source[0] * SPEED_MAX
  target[1] = source[1] * rpmMax
  target[2] = source[2] * ERS_MAX
  return target
}

function nearestIndex(data: SeriesData, x: number): number {
  if (data.length === 0) return -1
  const after = data.lowerBoundX(x)
  if (after === 0) return 0
  if (after === data.length) return data.length - 1
  return x - data.xAt(after - 1) <= data.xAt(after) - x ? after - 1 : after
}

const AXIS_COVERAGE_EPSILON = 1e-6

function axisXIsCovered(data: SeriesData | null, x: number): boolean {
  if (!data || data.length === 0 || !Number.isFinite(x)) return false
  const first = data.xAt(0)
  const last = data.xAt(data.length - 1)
  if (!Number.isFinite(first) || !Number.isFinite(last)) return false
  return x >= Math.min(first, last) - AXIS_COVERAGE_EPSILON
    && x <= Math.max(first, last) + AXIS_COVERAGE_EPSILON
}

function valueIsCovered(value: number, first: number, last: number): boolean {
  if (!Number.isFinite(value) || !Number.isFinite(first) || !Number.isFinite(last)) return false
  return value >= Math.min(first, last) - AXIS_COVERAGE_EPSILON
    && value <= Math.max(first, last) + AXIS_COVERAGE_EPSILON
}

// `getX` maps a session time to the chart axis (identity or lap distance).
function nearestTelemetryIndexByX(
  rows: ColumnView<TelemetryRow>,
  getX: (sessionTime: number) => number,
  value: number,
): number {
  if (rows.length === 0) return -1
  const xAt = (i: number) => getX(rows.time(i))
  let finiteEnd = rows.length
  if (!Number.isFinite(xAt(finiteEnd - 1))) {
    let lo = 0, hi = finiteEnd
    while (lo < hi) {
      const mid = (lo + hi) >> 1
      if (Number.isFinite(xAt(mid))) lo = mid + 1
      else hi = mid
    }
    finiteEnd = lo
  }
  if (finiteEnd === 0) return -1
  let lo = 0, hi = finiteEnd
  while (lo < hi) {
    const mid = (lo + hi) >> 1
    if (xAt(mid) < value) lo = mid + 1
    else hi = mid
  }
  let index = lo
  if (index === finiteEnd) index--
  else if (index > 0 && Math.abs(xAt(index - 1) - value) <= Math.abs(xAt(index) - value)) index--
  return index
}

function nearestTelemetryIndexBySessionTime(rows: ColumnView<TelemetryRow>, value: number): number {
  if (rows.length === 0) return -1
  let index = lowerBoundTimeInclusive(rows, value)
  if (index === rows.length) index--
  else if (index > 0 && Math.abs(rows.time(index - 1) - value) <= Math.abs(rows.time(index) - value)) index--
  return index
}

/** ERS % of the newest status row at or before `sessionTime`; NaN if none. */
function ersAtTime(rows: ColumnView<StatusRow>, sessionTime: number): number {
  const index = lowerBoundTime(rows, sessionTime) - 1
  return index >= 0 ? rows.num('ers_pct', index) : NaN
}

function lowerBoundTime(rows: ColumnView, value: number): number {
  return rows.lowerBound(value, false)
}
function lowerBoundTimeInclusive(rows: ColumnView, value: number): number {
  return rows.lowerBound(value, true)
}

interface SyncCursor {
  lastSessionTime: number
  statusFirstSessionTime: number
  statusLength: number
  // The RPM axis the buffered points were scaled to.
  rpmMax: number
}

function syncTelemetry(
  buffer: AlignedDataBuffer,
  telemetry: ColumnView<TelemetryRow>,
  statuses: ColumnView<StatusRow>,
  values: Float64Array,
  getX: (sessionTime: number) => number,
  cursor: SyncCursor,
  rebuild: boolean,
  rpmMax: number,
  startSessionTime = -Infinity,
): boolean {
  // A new RPM axis rescales every point already drawn.
  if (cursor.rpmMax !== rpmMax) rebuild = true
  cursor.rpmMax = rpmMax
  const statusFirstSessionTime = statuses.length ? statuses.time(0) : Infinity
  // Telemetry and status history can be restored by separate selective V4
  // backfills. If telemetry wins that race, the existing points are initially
  // aligned against no status rows. Revisit them when an older status prefix
  // arrives; ordinary live status appends keep the incremental fast path.
  const statusBackfilled = !rebuild && buffer.length > 0 && statuses.length > 0 && (
    cursor.statusLength === 0 || statusFirstSessionTime < cursor.statusFirstSessionTime
  )
  rebuild ||= statusBackfilled
  if (rebuild) {
    buffer.clear()
    cursor.lastSessionTime = -Infinity
  }
  cursor.statusFirstSessionTime = statusFirstSessionTime
  cursor.statusLength = statuses.length
  if (telemetry.length === 0) {
    return rebuild
  }
  const sourceStart = lowerBoundTimeInclusive(telemetry, startSessionTime)
  if (sourceStart === telemetry.length) {
    const changed = buffer.length > 0
    if (changed) buffer.clear()
    cursor.lastSessionTime = -Infinity
    return rebuild || changed
  }

  const needsRebuild = !rebuild && buffer.length > 0 && (
    getX(telemetry.time(telemetry.length - 1)) < buffer.lastX ||
    getX(telemetry.time(sourceStart)) < buffer.firstX
  )
  if (needsRebuild) {
    buffer.clear()
    cursor.lastSessionTime = -Infinity
  }

  const appendStart = Math.max(sourceStart, lowerBoundTime(telemetry, cursor.lastSessionTime))
  let statusIndex = lowerBoundTime(statuses, appendStart < telemetry.length ? telemetry.time(appendStart) : 0) - 1
  for (let i = appendStart; i < telemetry.length; i++) {
    const sessionTime = telemetry.time(i)
    while (statusIndex + 1 < statuses.length && statuses.time(statusIndex + 1) <= sessionTime) statusIndex++
    values[0] = telemetry.num('speed_kph', i) / SPEED_MAX
    values[1] = telemetry.num('rpm', i) / rpmMax
    values[2] = statusIndex >= 0 ? statuses.num('ers_pct', statusIndex) / ERS_MAX : NaN
    const x = getX(sessionTime)
    if (!Number.isFinite(x)) break
    if (buffer.length && x === buffer.lastX) buffer.replaceLast(values)
    else if (!buffer.length || x > buffer.lastX) buffer.append(x, values)
    cursor.lastSessionTime = sessionTime
  }

  const trim = buffer.lowerBoundX(getX(telemetry.time(sourceStart)))
  if (trim > 0) buffer.evictFront(trim)
  return rebuild || needsRebuild || appendStart < telemetry.length || trim > 0
}

export default function SpeedRpmTimeChart({ isDark, telemetry, statuses, comparisonTelemetry, comparisonStatuses, colors, visibleSeries, windowSeconds, xTickFormat, tooltipFormat, axisLabels = 'both' }: Props) {
  const leftLabels = axisLabels !== 'right'
  const rightLabels = axisLabels !== 'left'
  const paddingLeft = leftLabels ? LEFT_LABELS_PADDING : UNLABELLED_PADDING
  const paddingRight = rightLabels ? RIGHT_LABELS_PADDING : UNLABELLED_PADDING
  const coordinates = useChartCoordinates()
  const rpmMax = useRpmAxisMax()
  const rpmMaxRef = useRef(rpmMax)
  const { ref: sizeRef, width, height } = useSize(120)
  const hostRef = useRef<HTMLDivElement>(null)
  const syncCrosshairRef = useRef<SVGLineElement>(null)
  const syncHorizontalCrosshairRef = useRef<SVGLineElement>(null)
  const syncPointRefs = useRef<(SVGCircleElement | null)[]>([])
  const { tooltipRef, show, hide } = useChartTooltip(hostRef)
  const cursorSyncContext = useChartCursorSync()
  const cursorSyncContextRef = useRef(cursorSyncContext)
  const telemetryRef = useRef(telemetry)
  const statusesRef = useRef(statuses)
  const comparisonTelemetryRef = useRef(comparisonTelemetry)
  const comparisonStatusesRef = useRef(comparisonStatuses)
  const colorsRef = useRef(colors)
  const visibleSeriesRef = useRef(visibleSeries)
  const getXRef = useRef(coordinates.getX)
  const getComparisonXRef = useRef(coordinates.getComparisonX)
  // Which recording this chart draws, and its clock relative to file A's.
  const cursorSyncFile = useChartCursorSyncFile()
  const cursorSyncFileRef = useRef(cursorSyncFile)
  const axisKindRef = useRef<'time' | 'distance'>(coordinates.distanceMode ? 'distance' : 'time')
  const comparisonLabelRef = useRef(getChartComparisonLabel(coordinates.mode, coordinates.comparisonLabel))
  const comparisonKeyRef = useRef('')
  const comparisonLapNum = coordinates.lapData?.lapNum
  const baseComparisonLabel = getChartComparisonLabel(coordinates.mode, coordinates.comparisonLabel)
  // File B's background trace is named by its date and lap ("13 Sep · Lap 18").
  const comparisonLabel = coordinates.comparisonLabel && comparisonLapNum != null
    ? `${baseComparisonLabel} · Lap ${comparisonLapNum}`
    : coordinates.mode === 'RL' && comparisonLapNum != null
      ? `${baseComparisonLabel} ${comparisonLapNum}`
      : baseComparisonLabel
  const comparisonKey = coordinates.comparisonLabel
    ? `BG:${comparisonLapNum ?? ''}`
    : coordinates.mode === 'RL'
      ? `RL:${comparisonLapNum ?? ''}`
      : coordinates.mode ?? ''
  const chartRef = useRef<TChart | null>(null)
  const axisCfgRef = useRef<{ current: AxisConfig } | null>(null)
  const bufferRef = useRef<AlignedDataBuffer | null>(null)
  const comparisonBufferRef = useRef<AlignedDataBuffer | null>(null)
  const scratchRef = useRef(new Float64Array(3))
  const syncRef = useRef<SyncCursor & { lapRevision: number; historyRevision: string }>({
    lastSessionTime: -Infinity,
    statusFirstSessionTime: Infinity,
    statusLength: 0,
    rpmMax,
    lapRevision: coordinates.lapRevision,
    historyRevision: coordinates.historyRevision,
  })
  const comparisonSyncRef = useRef<SyncCursor>({
    lastSessionTime: -Infinity,
    statusFirstSessionTime: Infinity,
    statusLength: 0,
    rpmMax,
  })
  const comparisonLapRef = useRef<number | null>(null)
  const dirtyRef = useRef(false)
  const tooltipFormatRef = useRef(tooltipFormat)
  const xFormatRef = useRef(xTickFormat)
  const getDeltaAtDistanceRef = useRef(coordinates.getDeltaAtDistance)

  // Latest render values for the chart's imperative handlers and plugins.
  // Declared ahead of every effect below, so each of them sees this render.
  useLayoutEffect(() => {
    cursorSyncContextRef.current = cursorSyncContext
    telemetryRef.current = telemetry
    statusesRef.current = statuses
    comparisonTelemetryRef.current = comparisonTelemetry
    comparisonStatusesRef.current = comparisonStatuses
    colorsRef.current = colors
    visibleSeriesRef.current = visibleSeries
    getXRef.current = coordinates.getX
    getComparisonXRef.current = coordinates.getComparisonX
    cursorSyncFileRef.current = cursorSyncFile
    axisKindRef.current = coordinates.distanceMode ? 'distance' : 'time'
    comparisonLabelRef.current = comparisonLabel
    comparisonKeyRef.current = comparisonKey
    tooltipFormatRef.current = tooltipFormat
    xFormatRef.current = xTickFormat
    getDeltaAtDistanceRef.current = coordinates.getDeltaAtDistance
    rpmMaxRef.current = rpmMax
  })

  const historyStartIndex = coordinates.stintLapsMode
    ? lowerBoundTimeInclusive(telemetry, coordinates.historyStartTime)
    : 0
  const latestT = telemetry.length > historyStartIndex ? coordinates.getX(telemetry.time(telemetry.length - 1)) : null
  const firstT = telemetry.length > historyStartIndex ? coordinates.getX(telemetry.time(historyStartIndex)) : null
  const { attach, detach, wake, acceptDataRange } = useTimeChartScroll(!coordinates.distanceMode, latestT, firstT, coordinates.distanceMode ? Math.max(coordinates.trackLengthM, 1) : windowSeconds, dirtyRef, { fastFrames: !coordinates.allLapsMode, fullFps: 60, accumulateFromStart: coordinates.allLapsMode })

  useEffect(() => {
    const host = hostRef.current
    if (!host) return
    const axis = isDark ? '#7c8098' : '#596168'
    const buffer = new AlignedDataBuffer(3)
    const comparisonBuffer = new AlignedDataBuffer(3)
    bufferRef.current = buffer
    comparisonBufferRef.current = comparisonBuffer
    const axisCfg: { current: AxisConfig } = { current: {
      axisColor: axis,
      yAxisColor: colors.speed,
      gridColor: isDark ? 'rgba(255,255,255,0.04)' : 'rgba(0,0,0,0.07)',
      borderColor: isDark ? '#1e2136' : '#afb1ae',
      font: chartFont('11px'),
      xTickSpacePx: 80,
      xTickFormat: x => coordinates.distanceMode || coordinates.allLapsMode ? coordinates.formatX(x) : xFormatRef.current(x),
      xTickValues: coordinates.xTickValues,
      xTickAnchor: coordinates.allLapsMode ? 'start' : 'middle',
      xLabelOffset: coordinates.allLapsMode ? 4 : 0,
      yTickValues: () => Y_TICKS,
      yTickFormat: v => leftLabels ? String(Math.round(v * SPEED_MAX)) : '',
      xGap: 2, yGap: 4, showYGrid: true,
      extraYAxes: rightLabels ? [
        { side: 'right', offset: 4, color: colors.rpm, values: Y_TICKS, format: v => v === 0 ? '0' : `${Math.round(v * rpmMaxRef.current / 1000)}k` },
        { side: 'right', offset: 54, color: colors.ers, values: Y_TICKS, format: v => `${Math.round(v * ERS_MAX)}%` },
      ] : [],
    } }
    axisCfgRef.current = axisCfg
    const chart = new TimeChart.core(host, {
      paddingTop: AXIS_LABEL_TOP_PADDING, paddingRight, paddingBottom: 22, paddingLeft,
      renderPaddingTop: AXIS_LABEL_TOP_PADDING, renderPaddingRight: paddingRight, renderPaddingBottom: 22, renderPaddingLeft: paddingLeft,
      yRange: { min: 0, max: 1 }, lineWidth: 1.5,
      series: [
        { name: 'Previous Speed', color: blendComparisonColor(colors.speed, isDark), lineWidth: 1, visible: false, data: comparisonBuffer.series[0], lineType: coordinates.allLapsMode ? TimeChart.LineType.NativeLine : TimeChart.LineType.Line },
        { name: 'Previous RPM', color: blendComparisonColor(colors.rpm, isDark), lineWidth: 1, visible: false, data: comparisonBuffer.series[1], lineType: coordinates.allLapsMode ? TimeChart.LineType.NativeLine : TimeChart.LineType.Line },
        { name: 'Previous ERS', color: blendComparisonColor(colors.ers, isDark), lineWidth: 1, visible: false, data: comparisonBuffer.series[2], lineType: coordinates.allLapsMode ? TimeChart.LineType.NativeLine : TimeChart.LineType.Line },
        { name: 'Speed', color: colors.speed, lineWidth: 1.5, visible: visibleSeries.speed, data: buffer.series[0], lineType: coordinates.allLapsMode ? TimeChart.LineType.NativeLine : TimeChart.LineType.Line },
        { name: 'RPM', color: colors.rpm, lineWidth: 1.5, visible: visibleSeries.rpm, data: buffer.series[1], lineType: coordinates.allLapsMode ? TimeChart.LineType.NativeLine : TimeChart.LineType.Line },
        { name: 'ERS', color: colors.ers, lineWidth: 1.5, visible: visibleSeries.ers, data: buffer.series[2], lineType: coordinates.allLapsMode ? TimeChart.LineType.NativeLine : TimeChart.LineType.Line },
      ],
      plugins: { lineChart: corePlugins.lineChart, crosshair: corePlugins.crosshair, nearestPoint: corePlugins.nearestPoint, axis: createAxisPlugin(axisCfg) },
    })
    chartRef.current = chart
    host.style.color = axis
    host.style.setProperty('--background-overlay', isDark ? '#12141f' : '#f1f0ec')

    const hideSyncPoints = () => {
      for (const point of syncPointRefs.current) {
        if (point) point.style.visibility = 'hidden'
      }
    }
    const clearSyncedCursor = () => {
      if (syncCrosshairRef.current) syncCrosshairRef.current.style.visibility = 'hidden'
      if (syncHorizontalCrosshairRef.current) syncHorizontalCrosshairRef.current.style.visibility = 'hidden'
      hideSyncPoints()
    }
    const formatCursorRow = (rows: ColumnView<TelemetryRow>, i: number, ers: number) => {
      const currentColors = colorsRef.current
      const visibility = visibleSeriesRef.current
      const parts = ['<div style="color:var(--text-secondary);margin-top:3px">Speed + RPM + ERS</div>']
      if (visibility.speed) parts.push(`<div><span style="color:${currentColors.speed}">Speed</span>: ${Math.round(rows.num('speed_kph', i))} kph</div>`)
      if (visibility.rpm) parts.push(`<div><span style="color:${currentColors.rpm}">RPM</span>: ${Math.round(rows.num('rpm', i)).toLocaleString()}</div>`)
      if (visibility.ers) parts.push(`<div><span style="color:${currentColors.ers}">ERS</span>: ${Math.round(ers === ers ? ers : 0)}%</div>`)
      return parts.join('')
    }
    const syncManager = cursorSyncContextRef.current
    const unregisterSync = syncManager?.register({
      id: cursorSyncIdFor('overviewTelemetry', cursorSyncFileRef.current.file),
      order: 10,
      get file() { return cursorSyncFileRef.current.file },
      get axisKind() { return axisKindRef.current },
      resolveAxisX: axisX => {
        const rows = telemetryRef.current
        const index = nearestTelemetryIndexByX(rows, getXRef.current, axisX)
        if (index < 0) return null
        const sampledAxisX = getXRef.current(rows.time(index))
        if (!Number.isFinite(sampledAxisX)) return null
        return { sessionTime: cursorSyncFileRef.current.toShared(rows.time(index)), sampledAxisX }
      },
      formatAxisX: axisX => axisCfgRef.current?.current.xTickFormat(axisX) ?? String(axisX),
      syncToSessionTime: (sharedSessionTime, sourceAxisX, plotYRatio, sourceAxisKind, source, secondaryVerticalCrosshair, sourceFile) => {
        const syncAxisKind = axisKindRef.current
        const rows = telemetryRef.current
        // The other recording's chart: lap distance lines up directly (the
        // same point on track); session times go through file A's clock.
        const fileMap = cursorSyncFileRef.current
        const crossFile = sourceFile !== fileMap.file
        const distanceMatch = crossFile && sourceAxisKind === 'distance' && syncAxisKind === 'distance'
        const localSessionTime = fileMap.fromShared(sharedSessionTime)
        if (!distanceMatch && !Number.isFinite(localSessionTime)) {
          clearSyncedCursor()
          return { current: '' }
        }
        const index = distanceMatch
          ? nearestTelemetryIndexByX(rows, getXRef.current, sourceAxisX)
          : nearestTelemetryIndexBySessionTime(rows, localSessionTime)
        if (index < 0) {
          clearSyncedCursor()
          return { current: '' }
        }
        const sessionTime = distanceMatch ? rows.time(index) : localSessionTime
        const cursorAxisX = sourceAxisKind === syncAxisKind && !(crossFile && syncAxisKind === 'time')
          ? sourceAxisX
          : syncAxisKind === 'time'
            ? sessionTime
            : getXRef.current(rows.time(index))
        const xRange = chart.options.xRange
        const visibleRangeCovered = !xRange || xRange === 'auto'
          || valueIsCovered(cursorAxisX, Number(xRange.min), Number(xRange.max))
        const axisDataCovered = axisXIsCovered(buffer.series[0], cursorAxisX)
        const sessionDataCovered = valueIsCovered(
          sessionTime,
          rows.time(0),
          rows.time(rows.length - 1),
        )
        const forwardEndpointFallback = sourceAxisKind === syncAxisKind
          && visibleRangeCovered
          && buffer.length > 0
          && cursorAxisX > buffer.lastX + AXIS_COVERAGE_EPSILON
        const mixedAxisEndpointFallback = sourceAxisKind !== syncAxisKind
          && visibleRangeCovered
          && sessionTime > rows.time(rows.length - 1) + AXIS_COVERAGE_EPSILON
        const peerDataCovered = sourceAxisKind === syncAxisKind
          ? axisDataCovered || forwardEndpointFallback
          : sessionDataCovered || mixedAxisEndpointFallback
        if (!source && (!visibleRangeCovered || !peerDataCovered)) {
          clearSyncedCursor()
          return { current: '' }
        }

        const verticalLine = syncCrosshairRef.current
        if (verticalLine) {
          const sourceNeedsFallbackCrosshair = source && forwardEndpointFallback
          if ((source && !sourceNeedsFallbackCrosshair) || (!source && !secondaryVerticalCrosshair)) {
            verticalLine.style.visibility = 'hidden'
          } else {
            const px = chart.model.xScale(cursorAxisX)
            const left = chart.options.paddingLeft
            const right = chart.clientWidth - chart.options.paddingRight
            if (Number.isFinite(px) && px >= left && px <= right) {
              verticalLine.style.visibility = 'visible'
              verticalLine.setAttribute('transform', `translate(${px} 0)`)
            } else verticalLine.style.visibility = 'hidden'
          }
        }

        const horizontalLine = syncHorizontalCrosshairRef.current
        if (horizontalLine) {
          if (source) {
            horizontalLine.style.visibility = 'hidden'
          } else if (plotYRatio != null) {
            const left = chart.options.paddingLeft
            const right = chart.clientWidth - chart.options.paddingRight
            const plotHeight = chart.clientHeight - chart.options.paddingTop - chart.options.paddingBottom
            const py = Math.max(0, Math.min(1, plotYRatio)) * plotHeight
            if (Number.isFinite(py) && plotHeight > 0 && right > left) {
              horizontalLine.style.visibility = 'visible'
              horizontalLine.setAttribute('x1', String(left))
              horizontalLine.setAttribute('x2', String(right))
              horizontalLine.setAttribute('transform', `translate(0 ${py})`)
            } else horizontalLine.style.visibility = 'hidden'
          } else horizontalLine.style.visibility = 'hidden'
        }

        if (source) {
          hideSyncPoints()
        } else {
          const cursorPx = chart.model.xScale(cursorAxisX)
          const left = chart.options.paddingLeft
          const right = chart.clientWidth - chart.options.paddingRight
          const top = chart.options.paddingTop
          const bottom = chart.clientHeight - chart.options.paddingBottom
          const cursorVisible = Number.isFinite(cursorPx) && cursorPx >= left && cursorPx <= right
          chart.options.series.forEach((series, seriesIndex) => {
            const point = syncPointRefs.current[seriesIndex]
            // The authoritative rows can be ahead of the cooperatively
            // updated WebGL series. Hold its rendered endpoint while it
            // catches up, including when the sync source uses another axis.
            const renderedEndpointFallback = visibleRangeCovered
              && series.data.length > 0
              && cursorAxisX > series.data.xAt(series.data.length - 1) + AXIS_COVERAGE_EPSILON
            const pointIndex = axisXIsCovered(series.data, cursorAxisX)
              ? nearestIndex(series.data, cursorAxisX)
              : renderedEndpointFallback
                ? series.data.length - 1
                : -1
            if (!point || !cursorVisible || !series.visible || pointIndex < 0) {
              if (point) point.style.visibility = 'hidden'
              return
            }
            const pixel = seriesPointToPixels(
              chart.model,
              series,
              series.data.xAt(pointIndex),
              series.data.yAt(pointIndex),
            )
            if (!Number.isFinite(pixel.x) || !Number.isFinite(pixel.y)
              || pixel.x < left || pixel.x > right || pixel.y < top || pixel.y > bottom) {
              point.style.visibility = 'hidden'
              return
            }
            point.style.visibility = 'visible'
            point.style.stroke = String(series.color ?? chart.options.color)
            point.style.strokeWidth = `${series.lineWidth ?? chart.options.lineWidth}px`
            point.setAttribute('transform', `translate(${pixel.x} ${pixel.y - top})`)
          })
        }

        const comparisonRows = comparisonTelemetryRef.current
        const comparisonData = comparisonBufferRef.current?.series[0] ?? null
        const comparisonIndex = comparisonRows && axisXIsCovered(comparisonData, cursorAxisX)
          ? nearestTelemetryIndexByX(comparisonRows, getComparisonXRef.current, cursorAxisX)
          : -1
        const comparisonRow = comparisonRows !== undefined && comparisonIndex >= 0
        const comparisonStatuses = comparisonStatusesRef.current
        return {
          current: formatCursorRow(rows, index, ersAtTime(statusesRef.current, rows.time(index))),
          comparison: comparisonRow
            ? formatCursorRow(comparisonRows, comparisonIndex,
                comparisonStatuses ? ersAtTime(comparisonStatuses, comparisonRows.time(comparisonIndex)) : NaN)
            : undefined,
          comparisonLabel: comparisonRow ? comparisonLabelRef.current ?? undefined : undefined,
          comparisonKey: comparisonRow ? comparisonKeyRef.current || undefined : undefined,
        }
      },
      clear: clearSyncedCursor,
    })

    const tooltipValues = [NaN, NaN, NaN]
    const comparisonTooltipValues = [NaN, NaN, NaN]
    const displayTooltipValues = [NaN, NaN, NaN]
    const displayComparisonTooltipValues = [NaN, NaN, NaN]
    const stopTooltipSync = chart.nearestPoint.updated.on(() => {
      const pointer = chart.nearestPoint.lastPointerPos
      const manager = cursorSyncContextRef.current
      if (!pointer) {
        hide()
        manager?.clear('overviewTelemetry')
        return
      }
      if (manager?.isEnabled()) {
        hide()
        const axisX = chart.model.xScale.invert(pointer.x) as number
        const plotHeight = chart.clientHeight - chart.options.paddingTop - chart.options.paddingBottom
        const plotYRatio = plotHeight > 0
          ? Math.max(0, Math.min(1, (pointer.y - chart.options.paddingTop) / plotHeight))
          : 0
        // The detector's cached client position avoids measuring the host
        // here; this runs on every chart frame while hovered.
        const detector = chart.contentBoxDetector
        manager.publish('overviewTelemetry', axisX, plotYRatio, detector.clientX, detector.clientY)
        return
      }
      const px = pointer.x - chart.options.paddingLeft + 44
      const x = chart.model.xScale.invert(px) as number
      const index = nearestIndex(chart.options.series[3].data, x)
      for (let i = 0; i < 3; i++) tooltipValues[i] = index >= 0 ? chart.options.series[i + 3].data.yAt(index) : NaN
      const comparisonData = chart.options.series[0].data
      const comparisonIndex = nearestIndex(comparisonData, x)
      const pointX = comparisonIndex >= 0 ? comparisonData.xAt(comparisonIndex)
        : index >= 0 ? chart.options.series[3].data.xAt(index) : x
      const comparisonValues = comparisonIndex >= 0
        ? comparisonTooltipValues
        : undefined
      if (comparisonValues) {
        for (let i = 0; i < 3; i++) comparisonValues[i] = chart.options.series[i].data.yAt(comparisonIndex)
      }
      const html = tooltipFormatRef.current(
        pointX,
        denormalize(tooltipValues, displayTooltipValues, rpmMaxRef.current),
        comparisonValues ? denormalize(comparisonValues, displayComparisonTooltipValues, rpmMaxRef.current) : undefined,
      ).replace(/\bNaN(?:% [LR])?/g, '—') + formatChartDeltaTooltip(getDeltaAtDistanceRef.current(pointX))
      show(html, px, pointer.y + 4)
    })
    attach(chart)
    return () => {
      stopTooltipSync()
      unregisterSync?.()
      detach()
      chart.dispose()
      chartRef.current = null
      bufferRef.current = null
      comparisonBufferRef.current = null
      axisCfgRef.current = null
    }
    // Chart lifetime is stable; presentation and live values flow through refs.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [])

  const hasComparison = coordinates.comparisonMode && comparisonTelemetry != null
  useEffect(() => {
    const chart = chartRef.current
    const cfg = axisCfgRef.current
    const host = hostRef.current
    if (!chart || !cfg || !host) return

    const axis = isDark ? '#7c8098' : '#596168'
    cfg.current = {
      ...cfg.current,
      axisColor: axis,
      yAxisColor: colors.speed,
      gridColor: isDark ? 'rgba(255,255,255,0.04)' : 'rgba(0,0,0,0.07)',
      borderColor: isDark ? '#1e2136' : '#afb1ae',
      extraYAxes: rightLabels ? [
        { side: 'right', offset: 4, color: colors.rpm, values: Y_TICKS, format: v => v === 0 ? '0' : `${Math.round(v * rpmMaxRef.current / 1000)}k` },
        { side: 'right', offset: 54, color: colors.ers, values: Y_TICKS, format: v => `${Math.round(v * ERS_MAX)}%` },
      ] : [],
    }
    host.style.color = axis
    host.style.setProperty('--background-overlay', isDark ? '#12141f' : '#f1f0ec')

    const visibility = [visibleSeries.speed, visibleSeries.rpm, visibleSeries.ers]
    const currentColors = [colors.speed, colors.rpm, colors.ers]
    const lineType = coordinates.allLapsMode ? TimeChart.LineType.NativeLine : TimeChart.LineType.Line
    for (let i = 0; i < 3; i++) {
      const comparison = chart.options.series[i]
      comparison.visible = hasComparison && visibility[i]
      comparison.color = blendComparisonColor(currentColors[i], isDark)
      comparison.lineType = lineType

      const current = chart.options.series[i + 3]
      current.visible = visibility[i]
      current.color = currentColors[i]
      current.lineType = lineType
    }
    dirtyRef.current = true
    chart.model.requestRedraw()
  }, [colors, coordinates.allLapsMode, hasComparison, isDark, rightLabels, visibleSeries])

  const { allLapsMode, axisRevision, distanceMode, formatX, xTickValues } = coordinates
  useEffect(() => {
    const cfg = axisCfgRef.current
    if (!cfg) return
    cfg.current = {
      ...cfg.current,
      xTickFormat: x => distanceMode || allLapsMode ? formatX(x) : xFormatRef.current(x),
      xTickValues,
      xTickAnchor: allLapsMode ? 'start' : 'middle',
      xLabelOffset: allLapsMode ? 4 : 0,
    }
    chartRef.current?.model.requestRedraw()
  }, [allLapsMode, axisRevision, distanceMode, formatX, xTickValues])

  useEffect(() => {
    const buffer = comparisonBufferRef.current
    const chart = chartRef.current
    if (!buffer || !chart) return
    if (!hasComparison) {
      const changed = buffer.length > 0
      if (changed) buffer.clear()
      comparisonLapRef.current = null
      comparisonSyncRef.current.lastSessionTime = -Infinity
      comparisonSyncRef.current.statusFirstSessionTime = Infinity
      comparisonSyncRef.current.statusLength = 0
      if (changed) chart.model.requestRedraw()
      return
    }
    const comparisonLap = coordinates.lapData?.lapNum ?? null
    const rebuild = comparisonLapRef.current !== comparisonLap
    if (rebuild) {
      playbackDebug('speed-chart-comparison-rebuild', {
        previousLap: comparisonLapRef.current,
        comparisonLap,
        telemetryRows: comparisonTelemetry.length,
        statusRows: comparisonStatuses?.length ?? 0,
        bufferRowsBeforeClear: buffer.length,
      })
    }
    comparisonLapRef.current = comparisonLap
    const changed = syncTelemetry(
      buffer, comparisonTelemetry, comparisonStatuses ?? EMPTY_STATUSES, scratchRef.current,
      coordinates.getComparisonX, comparisonSyncRef.current, rebuild, rpmMax,
    )
    if (changed) chart.model.requestRedraw()
  }, [comparisonStatuses, comparisonTelemetry, coordinates.getComparisonX, coordinates.lapData?.lapNum, hasComparison, rpmMax])

  const syncRowsRef = useRef<() => void>(() => {})
  const syncTaskPendingRef = useRef(false)
  const scheduleRowsSync = (): void => {
    if (syncTaskPendingRef.current) return
    syncTaskPendingRef.current = true
    scheduleCooperativeTask(() => {
      syncTaskPendingRef.current = false
      syncRowsRef.current()
    })
  }
  useLayoutEffect(() => {
    syncRowsRef.current = () => {
      const buffer = bufferRef.current
      if (!buffer) return
      // An authoritative playback seek replaces both source histories, including
      // when the time axis remains in the same lap or moves forward.  Reusing the
      // existing aligned buffer in that case leaves its already-rendered ERS
      // values joined to the pre-seek status rows while only the new tail is
      // appended.  lapRevision is advanced when the seek flush is installed, so
      // treat it as a timeline replacement for the time chart as well as for the
      // distance chart.
      const rebuild = syncRef.current.lapRevision !== coordinates.lapRevision ||
        syncRef.current.historyRevision !== coordinates.historyRevision
      if (rebuild) {
        playbackDebug('speed-chart-lap-revision', {
          previousRevision: syncRef.current.lapRevision,
          revision: coordinates.lapRevision,
          mode: coordinates.mode,
          telemetryRows: telemetry.length,
          telemetryFirstTime: telemetry.length ? telemetry.time(0) : null,
          telemetryLastTime: telemetry.length ? telemetry.time(telemetry.length - 1) : null,
          firstX: telemetry.length ? coordinates.getX(telemetry.time(0)) : null,
          lastX: telemetry.length ? coordinates.getX(telemetry.time(telemetry.length - 1)) : null,
          statusRows: statuses.length,
          bufferRowsBeforeClear: buffer.length,
          cursorSessionTime: syncRef.current.lastSessionTime,
        })
      }
      syncRef.current.lapRevision = coordinates.lapRevision
      syncRef.current.historyRevision = coordinates.historyRevision
      if (!syncTelemetry(
        buffer, telemetry, statuses, scratchRef.current, coordinates.getX, syncRef.current, rebuild, rpmMax,
        coordinates.stintLapsMode ? coordinates.historyStartTime : -Infinity,
      )) return
      if (telemetry.length > historyStartIndex) acceptDataRange(
        coordinates.getX(telemetry.time(telemetry.length - 1)),
        coordinates.getX(telemetry.time(historyStartIndex)),
      )
      if (rebuild) {
        playbackDebug('speed-chart-lap-revision-synced', {
          revision: coordinates.lapRevision,
          bufferRows: buffer.length,
          bufferFirstX: buffer.length ? buffer.firstX : null,
          bufferLastX: buffer.length ? buffer.lastX : null,
          cursorSessionTime: syncRef.current.lastSessionTime,
        })
      }
      dirtyRef.current = true
      if (coordinates.distanceMode && chartRef.current) {
        const max = coordinates.trackLengthM > 0 ? coordinates.trackLengthM : buffer.lastX
        chartRef.current.options.xRange = { min: 0, max: Math.max(max, 1) }
        chartRef.current.model.requestRedraw()
        dirtyRef.current = false
      } else wake()
    }
  })

  useEffect(() => {
    scheduleRowsSync()
  }, [coordinates, telemetry, statuses, wake, rpmMax])

  useEffect(() => {
    // A different chart can put the shared store into in-place AL/SL
    // publication while this chart remains finite or distance-based.
    return subscribeAllLapsData(HISTORY_ROW.telemetry | HISTORY_ROW.status, scheduleRowsSync)
  }, [coordinates.allLapsMode])

  useEffect(() => {
    if (chartRef.current && width > 0 && height > 0) chartRef.current.onResize()
  }, [width, height])

  return <>
    <div className="absolute inset-0" ref={sizeRef}>
      <div ref={hostRef} className="absolute inset-0" />
      <div
        aria-hidden="true"
        className="pointer-events-none absolute inset-x-0 overflow-visible"
        style={{ top: AXIS_LABEL_TOP_PADDING, bottom: 22 }}
      >
        <svg className="block h-full w-full overflow-visible">
          <line
            ref={syncHorizontalCrosshairRef}
            x1="0"
            x2="100%"
            y1="0"
            y2="0"
            stroke={isDark ? '#7c8098' : '#596168'}
            strokeWidth="1"
            strokeDasharray="2 1"
            style={{ visibility: 'hidden' }}
          />
          <line
            ref={syncCrosshairRef}
            x1="0"
            x2="0"
            y1="0"
            y2="100%"
            stroke={isDark ? '#7c8098' : '#596168'}
            strokeWidth="1"
            strokeDasharray="2 1"
            style={{ visibility: 'hidden' }}
          />
          {Array.from({ length: 6 }, (_, index) => <circle
            key={index}
            ref={(point) => { syncPointRefs.current[index] = point }}
            cx="0"
            cy="0"
            r="3"
            fill={isDark ? '#12141f' : '#f1f0ec'}
            style={{ visibility: 'hidden' }}
          />)}
        </svg>
      </div>
    </div>
    <ChartTooltipPortal tooltipRef={tooltipRef} />
  </>
}
