import { useMemo, useRef, useCallback, useState, memo, useLayoutEffect, type MouseEvent } from 'react'
import type { TimingMsg, ParticipantsMsg, TimingCar, DriverInfo, AllStatusMsg } from '../types'
import { useLabels } from '../lib/labels'
import { tyreCompoundColor } from '../lib/tyreCompounds'
import type { DensityMode } from '../lib/graphSections'
import { fmtMs, fmtSector } from '../lib/lapTimeFormat'
import DriverLapsDialog from './DriverLapsDialog'

interface Props {
  timing: TimingMsg | null
  participants: ParticipantsMsg | null
  allStatus: AllStatusMsg | null
  fastestLapCarIdx: number | null
  selectedIdx: number | null
  onSelectDriver: (idx: number) => void
  isDark: boolean
  animationsEnabled: boolean
  compact?: DensityMode | boolean
  /** Whose laps a row's lap-times dialog shows: the open file's (default) or the second file's. */
  file?: 'a' | 'b'
}



const RESULT_LABELS: Record<number, string> = {
  4: 'DNF',
  5: 'DSQ',
  7: 'RET',
}

function abbrev(name: string): string {
  const parts = name.trim().split(/\s+/)
  return parts[parts.length - 1].slice(0, 3).toUpperCase()
}

function fmtGap(gap_ms: number, position: number): string {
  if (position === 1) return 'LEADER'
  if (gap_ms <= 0) return '—'
  const sec = gap_ms / 1000
  if (sec < 60) return `+${sec.toFixed(3)}`
  const m = Math.floor(sec / 60)
  const s = (sec % 60).toFixed(3).padStart(6, '0')
  return `+${m}:${s}`
}

const PosCell = memo(function PosCell({ pos, isDark, compact }: { pos: number; isDark: boolean; compact?: DensityMode | boolean }) {
  const isCompact = compact === true || compact === 'compact'
  const isSpacious = compact === 'spacious'
  const color = isDark
    ? (pos === 1 ? '#FFD700' :
       pos === 2 ? '#C0C0C0' :
       pos === 3 ? '#CD7F32' :
       '#8e8e8e')
    : (pos === 1 ? '#765900' :
       pos === 2 ? '#5E6475' :
       pos === 3 ? '#9C5B23' :
       '#565B70')
  return (
    <td className={`${isCompact ? 'px-2 py-0.5 text-xs w-8' : isSpacious ? 'px-4 py-2.5 text-base w-14' : 'px-3 py-1 text-sm w-10'} ty-num ty-em font-black tabular-nums`} style={{ color }}>
      P{pos}
    </td>
  )
})
PosCell.displayName = 'PosCell'

interface RowProps {
  carIdx: number
  position: number
  lapNum: number
  lastLapMs: number
  gapMs: number
  pitStatus: number
  resultStatus: number
  lapInvalid: boolean
  penaltiesS: number
  numDtPens: number
  numSgPens: number
  driver: DriverInfo | undefined
  isPlayer: boolean
  isSelected: boolean
  isFastest: boolean
  onSelect: (idx: number) => void
  onOpenLaps: (idx: number) => void
  s1: number
  s2: number
  s3: number
  tyreLabel: string | null
  tyreColor: string
  tyreAge?: number | null
  isDark: boolean
  compact?: DensityMode | boolean
}

const TowerRow = memo(function TowerRow({
  carIdx,
  position,
  lapNum,
  lastLapMs,
  gapMs,
  pitStatus,
  resultStatus,
  lapInvalid,
  penaltiesS,
  numDtPens,
  numSgPens,
  driver,
  isPlayer,
  isSelected,
  isFastest,
  onSelect,
  onOpenLaps,
  s1,
  s2,
  s3,
  tyreLabel,
  tyreColor,
  tyreAge = null,
  isDark,
  compact
}: RowProps) {
  const isCompact = compact === true || compact === 'compact'
  const isSpacious = compact === 'spacious'
  const teamColor = driver?.livery_color ?? '#8e8e8e'
  const driverCode = driver ? abbrev(driver.name) : `C${carIdx}`
  const raceNum = driver?.race_number ?? ''
  const retired = RESULT_LABELS[resultStatus]
  const isInactive = resultStatus <= 1 || position === 0

  // A double-click arrives as two clicks first (detail 1, then 2). Only the
  // first may toggle the selection, and the double-click leaves the row
  // selected, whatever that first click did.
  const handleClick = useCallback((event: MouseEvent) => {
    if (event.detail > 1) return
    onSelect(carIdx)
  }, [onSelect, carIdx])
  const handleDoubleClick = useCallback(() => {
    if (!isSelected) onSelect(carIdx)
    onOpenLaps(carIdx)
  }, [onOpenLaps, onSelect, carIdx, isSelected])

  if (isInactive) return null

  return (
    <tr
      data-car-idx={carIdx}
      onClick={handleClick}
      onDoubleClick={handleDoubleClick}
      className={`border-b border-[var(--border)] transition-colors cursor-pointer ${
        isSelected
          ? 'bg-[var(--bg-selected)]'
          : isFastest
          ? 'bg-[var(--color-fastest)]/10 hover:bg-[var(--color-fastest)]/15'
          : 'hover:bg-[var(--bg-hover)]'
      }`}
    >
      <PosCell pos={position} isDark={isDark} compact={compact} />

      {/* Driver */}
      <td className={isCompact ? 'px-2 py-0.5' : isSpacious ? 'px-4 py-2.5' : 'px-3 py-1'}>
        <div className={`flex items-center ${isCompact ? 'gap-1.5' : isSpacious ? 'gap-2.5' : 'gap-2'}`}>
          <div className={`${isCompact ? 'w-1 h-3.5' : isSpacious ? 'w-1.5 h-6' : 'w-1 h-5'} rounded-full shrink-0`} style={{ background: teamColor }} />
          <span className={`${isCompact ? 'text-[9px] w-4' : isSpacious ? 'text-xs w-6 font-semibold' : 'text-[10px] w-5'} text-[var(--text-secondary)] tabular-nums`}>{raceNum}</span>
          <span className={`${isCompact ? 'text-xs' : isSpacious ? 'text-base font-black' : 'text-sm font-bold'} ty-name ${isPlayer ? 'ty-em text-[var(--text-primary)] font-extrabold' : 'text-[var(--text-primary)]'}`}>
            {driverCode}
          </span>
          {driver && (
            <span className={`${isSpacious ? 'text-xs font-medium max-w-[180px]' : 'text-[10px] hidden lg:inline max-w-[100px]'} text-[var(--text-secondary)] ${isCompact ? 'hidden xl:inline max-w-[80px]' : ''} truncate`}>
              {driver.name}
            </span>
          )}
          {isPlayer && (
            <span className={`${isCompact ? 'text-[8px] px-1 py-0' : isSpacious ? 'text-[10px] px-2 py-0.5 font-black' : 'text-[9px] px-1.5 py-0.5 font-bold'} ty-badge bg-[var(--border-focus)] text-[#8e9ee8] rounded uppercase`}>You</span>
          )}
        </div>
      </td>

      {/* Lap */}
      <td className={`${isCompact ? 'px-2 py-0.5 text-xs w-10' : isSpacious ? 'px-4 py-2.5 text-base w-16' : 'px-3 py-1 text-sm w-12'} tabular-nums text-[var(--text-secondary)]`}>
        {lapNum}
      </td>

      {/* Last lap */}
      <td className={`${isCompact ? 'px-2 py-0.5 text-xs w-24' : isSpacious ? 'px-4 py-2.5 text-base w-32 font-black' : 'px-3 py-1 text-sm w-28 font-bold'} tabular-nums text-[var(--text-primary)]`}>
        {fmtMs(lastLapMs)}
      </td>

      {/* Gap */}
      <td className={`${isCompact ? 'px-2 py-0.5 text-xs w-20' : isSpacious ? 'px-4 py-2.5 text-base w-28 font-bold' : 'px-3 py-1 text-sm w-24'} tabular-nums text-[var(--text-secondary)]`}>
        {retired
          ? <span className="text-[#C4162A] font-bold text-xs">{retired}</span>
          : fmtGap(gapMs, position)
        }
      </td>

      {/* S1 */}
      <td className={`${isCompact ? 'px-2 py-0.5 text-[11px] w-16' : isSpacious ? 'px-4 py-2.5 text-sm w-24 font-semibold' : 'px-3 py-1 text-xs w-20'} tabular-nums text-[var(--text-secondary)]`}>{fmtSector(s1)}</td>
      {/* S2 */}
      <td className={`${isCompact ? 'px-2 py-0.5 text-[11px] w-16' : isSpacious ? 'px-4 py-2.5 text-sm w-24 font-semibold' : 'px-3 py-1 text-xs w-20'} tabular-nums text-[var(--text-secondary)]`}>{fmtSector(s2)}</td>
      {/* S3 */}
      <td className={`${isCompact ? 'px-2 py-0.5 text-[11px] w-16' : isSpacious ? 'px-4 py-2.5 text-sm w-24 font-semibold' : 'px-3 py-1 text-xs w-20'} tabular-nums text-[var(--text-secondary)]`}>{fmtSector(s3)}</td>

      {/* Tyre */}
      <td className={`${isCompact ? 'px-2 py-0.5 w-10' : isSpacious ? 'px-4 py-2.5 w-20' : 'px-3 py-1 w-12'}`}>
        {tyreLabel
          ? <span className={`${isCompact ? 'text-[11px]' : isSpacious ? 'text-sm font-black' : 'text-xs font-bold'} tabular-nums`} style={{ color: tyreColor }}>
              {tyreLabel}{isSpacious && tyreAge !== null ? ` (${tyreAge}L)` : ''}
            </span>
          : <span className={`${isCompact ? 'text-[11px]' : isSpacious ? 'text-sm' : 'text-xs'} text-[var(--text-muted)]`}>—</span>
        }
      </td>

      {/* Badges */}
      <td className={`${isCompact ? 'px-2 py-0.5 w-32' : isSpacious ? 'px-4 py-2.5 w-40' : 'px-3 py-1 w-36'}`}>
        <div className={`flex gap-1 flex-nowrap items-center ${isCompact ? 'min-h-[18px]' : isSpacious ? 'min-h-[26px]' : 'min-h-[22px]'}`}>
          {pitStatus > 0 && (
            <span
              className={`${isCompact ? 'text-[8px] px-1 py-0' : isSpacious ? 'text-[10px] px-2 py-0.5 font-black' : 'text-[9px] px-1.5 py-0.5 font-bold'} ty-badge rounded shrink-0 whitespace-nowrap`}
              style={{
                color: isDark ? 'var(--compound-medium)' : '#765900',
                backgroundColor: isDark ? 'rgba(255, 215, 0, 0.1)' : 'rgba(118, 89, 0, 0.1)',
                border: `1px solid ${isDark ? 'var(--compound-medium)' : 'rgba(118, 89, 0, 0.45)'}`
              }}
            >
              {pitStatus === 1 ? 'PIT' : 'PIT LANE'}
            </span>
          )}
          {lapInvalid && (
            <span className={`${isCompact ? 'text-[8px] px-1 py-0' : isSpacious ? 'text-[10px] px-2 py-0.5 font-black' : 'text-[9px] px-1.5 py-0.5 font-bold'} ty-badge text-[#C4162A] bg-[#C4162A]/10 border border-[#C4162A] rounded shrink-0 whitespace-nowrap`}>
              INV
            </span>
          )}
          {penaltiesS > 0 && (
            <span
              className={`${isCompact ? 'text-[8px] px-1 py-0' : isSpacious ? 'text-[10px] px-2 py-0.5 font-black' : 'text-[9px] px-1.5 py-0.5 font-bold'} ty-badge rounded border shrink-0 whitespace-nowrap`}
              style={{
                color: isDark ? '#c47d0e' : '#8B5200',
                borderColor: isDark ? '#c47d0e' : '#8B5200',
                backgroundColor: isDark ? 'rgba(196, 125, 14, 0.1)' : 'rgba(139, 82, 0, 0.1)'
              }}
            >
              +{penaltiesS}s
            </span>
          )}
          {numDtPens > 0 && (
            <span className={`${isCompact ? 'text-[8px] px-1 py-0' : isSpacious ? 'text-[10px] px-2 py-0.5 font-black' : 'text-[9px] px-1.5 py-0.5 font-bold'} ty-badge text-[#e10600] bg-[#e10600]/10 border border-[#e10600] rounded shrink-0 whitespace-nowrap`}>
              {numDtPens > 1 ? `${numDtPens}× ` : ''}DT
            </span>
          )}
          {numSgPens > 0 && (
            <span className={`${isCompact ? 'text-[8px] px-1 py-0' : isSpacious ? 'text-[10px] px-2 py-0.5 font-black' : 'text-[9px] px-1.5 py-0.5 font-bold'} ty-badge text-[#e10600] bg-[#e10600]/10 border border-[#e10600] rounded shrink-0 whitespace-nowrap`}>
              {numSgPens > 1 ? `${numSgPens}× ` : ''}SG
            </span>
          )}
        </div>
      </td>
    </tr>
  )
})
TowerRow.displayName = 'TowerRow'

const TimingTower = memo(function TimingTower({ timing, participants, allStatus, fastestLapCarIdx, selectedIdx, onSelectDriver, isDark, animationsEnabled, compact, file = 'a' }: Props) {
  const isCompact = compact === true || compact === 'compact'
  const isSpacious = compact === 'spacious'
  const { tn } = useLabels()
  const [lapsCarIdx, setLapsCarIdx] = useState<number | null>(null)
  const closeLaps = useCallback(() => setLapsCarIdx(null), [])
  const lapsTarget = useMemo(() => lapsCarIdx === null ? null : {
    carIdx: lapsCarIdx,
    driver: participants?.drivers.find(d => d.idx === lapsCarIdx),
  }, [lapsCarIdx, participants])
  // Per-car tracking refs for freeze + S3 computation
  const prevCarsRef     = useRef<Map<number, TimingCar>>(new Map())
  const frozenRef       = useRef<Map<number, { s1: number; s2: number; s3: number; exp: number }>>(new Map())
  const lastS3Ref       = useRef<Map<number, number>>(new Map())
  const s3SnapshotRef   = useRef<Map<number, { s1: number; s2: number; lap: number }>>(new Map())
  // Guard: process each timing message only once (safe under StrictMode double-invoke)
  const lastTsRef       = useRef<string | null>(null)

  // FLIP animation refs
  const tbodyRef          = useRef<HTMLTableSectionElement>(null)
  const prevOrderRef      = useRef<number[]>([])
  const savedPositionsRef = useRef<Map<number, number>>(new Map())

  const rows = useMemo(() => {
    if (!timing) return []
    const now = Date.now()
    const driverMap = new Map<number, DriverInfo>(
      (participants?.drivers ?? []).map(d => [d.idx, d])
    )
    const statusMap = new Map(
      (allStatus?.cars ?? []).map(s => [s.idx, s])
    )

    // Update freeze/S3 tracking once per unique timing message
    if (timing.ts !== lastTsRef.current) {
      lastTsRef.current = timing.ts

      for (const car of timing.cars) {
        const prev = prevCarsRef.current.get(car.idx)

        // Capture s1+s2 when car enters sector 3 (sector===2, 0-indexed)
        if (car.sector === 2 && car.s1_ms > 0 && car.s2_ms > 0) {
          const snap = s3SnapshotRef.current.get(car.idx)
          if (!snap || snap.lap !== car.lap_num)
            s3SnapshotRef.current.set(car.idx, { s1: car.s1_ms, s2: car.s2_ms, lap: car.lap_num })
        }

        // Lap just completed — compute s3, freeze previous sector times for 7 s
        if (prev && car.lap_num > prev.lap_num) {
          const snap = s3SnapshotRef.current.get(car.idx)
          const s3   = (snap && snap.lap === prev.lap_num && car.last_lap_ms > 0)
            ? Math.max(0, car.last_lap_ms - snap.s1 - snap.s2) : 0
          lastS3Ref.current.set(car.idx, s3)
          frozenRef.current.set(car.idx, { s1: prev.s1_ms, s2: prev.s2_ms, s3, exp: now + 7_000 })
        }

        prevCarsRef.current.set(car.idx, car)
      }
    }

    const activeCars = timing.cars.filter(c => c.position > 0 && c.result_status >= 1)

    return activeCars
      .sort((a, b) => a.position - b.position)
      .map(car => {
        const frozen    = frozenRef.current.get(car.idx)
        const useFrozen = !!frozen && now < frozen.exp
        const carStatus = statusMap.get(car.idx)
        const tyreCompound = carStatus?.tyre_compound
        const tyreAgeLaps = carStatus?.tyre_age_laps
        const hasTyre = typeof tyreCompound === 'number' && tyreCompound > 0
        return {
          car,
          s1: useFrozen ? frozen!.s1 : car.s1_ms,
          s2: useFrozen ? frozen!.s2 : car.s2_ms,
          s3: useFrozen ? frozen!.s3 : 0,
          driver: driverMap.get(car.idx),
          isPlayer: car.idx === timing.player_idx,
          isFastest: car.idx === fastestLapCarIdx,
          tyreLabel: hasTyre ? tn('tyre.actual', tyreCompound) : null,
          tyreColor: hasTyre ? (tyreCompoundColor(tyreCompound, carStatus?.visual_compound ?? 0) ?? '#ffffff') : '#ffffff',
          tyreAge: hasTyre && typeof tyreAgeLaps === 'number' && Number.isFinite(tyreAgeLaps) ? tyreAgeLaps : null,
        }
      })
  }, [timing, participants, allStatus, fastestLapCarIdx, tn])

  useLayoutEffect(() => {
    const tbody = tbodyRef.current
    if (!tbody) return

    const trElements = tbody.querySelectorAll<HTMLTableRowElement>('tr[data-car-idx]')
    const currentOrder = rows.map(r => r.car.idx)
    const prevOrder = prevOrderRef.current

    const orderChanged =
      prevOrder.length > 0 &&
      (currentOrder.length !== prevOrder.length ||
        currentOrder.some((idx, i) => prevOrder[i] !== idx))

    if (orderChanged && animationsEnabled) {
      const prevRankOf = new Map(prevOrder.map((idx, rank) => [idx, rank]))
      const currRankOf = new Map(currentOrder.map((idx, rank) => [idx, rank]))

      trElements.forEach(row => {
        const carIdx = Number(row.dataset.carIdx)
        const savedY  = savedPositionsRef.current.get(carIdx)
        const delta   = savedY !== undefined ? savedY - row.offsetTop : 0

        const prevRank   = prevRankOf.get(carIdx)
        const currRank   = currRankOf.get(carIdx)
        const flashDir   =
          prevRank !== undefined && currRank !== undefined && prevRank !== currRank
            ? (currRank < prevRank ? 'gain' : 'lose')
            : null

        const hasMove = Math.abs(delta) > 1
        if (!hasMove && !flashDir) return

        // Set starting state
        if (hasMove) {
          row.style.transition = 'none'
          row.style.transform  = `translateY(${delta}px)`
        }
        if (flashDir) row.style.animation = 'none'

        // Commit starting state before triggering animations
        void row.offsetHeight

        if (hasMove) {
          row.style.transition = 'transform 0.4s cubic-bezier(0.25, 0.46, 0.45, 0.94)'
          row.style.transform  = ''
        }
        if (flashDir) {
          row.style.animation = flashDir === 'gain'
            ? 'posGainFlash 1s ease-out'
            : 'posLoseFlash 1s ease-out'
        }
      })
    }

    // Save layout positions for next render (offsetTop is unaffected by CSS transforms)
    trElements.forEach(row => {
      savedPositionsRef.current.set(Number(row.dataset.carIdx), row.offsetTop)
    })
    prevOrderRef.current = currentOrder
  }, [rows, animationsEnabled])

  const HEADERS: { label: string; widthClass: string; compactWidthClass: string; spaciousWidthClass: string }[] = [
    { label: 'Pos', widthClass: 'w-10', compactWidthClass: 'w-8', spaciousWidthClass: 'w-14' },
    { label: 'Driver', widthClass: '', compactWidthClass: '', spaciousWidthClass: '' },
    { label: 'Lap', widthClass: 'w-12', compactWidthClass: 'w-10', spaciousWidthClass: 'w-16' },
    { label: 'Last Lap', widthClass: 'w-28', compactWidthClass: 'w-24', spaciousWidthClass: 'w-32' },
    { label: 'Gap', widthClass: 'w-24', compactWidthClass: 'w-20', spaciousWidthClass: 'w-28' },
    { label: 'S1', widthClass: 'w-20', compactWidthClass: 'w-16', spaciousWidthClass: 'w-24' },
    { label: 'S2', widthClass: 'w-20', compactWidthClass: 'w-16', spaciousWidthClass: 'w-24' },
    { label: 'S3', widthClass: 'w-20', compactWidthClass: 'w-16', spaciousWidthClass: 'w-24' },
    { label: 'Tyre', widthClass: 'w-12', compactWidthClass: 'w-10', spaciousWidthClass: 'w-14' },
    { label: '', widthClass: 'w-36', compactWidthClass: 'w-32', spaciousWidthClass: 'w-40' },
  ]

  if (!timing) {
    return (
      <div className="w-full">
        <table className="w-full border-collapse">
          <thead className="sticky top-0 z-20 bg-[var(--bg-panel)]">
            <tr>
              {HEADERS.map(({ label, widthClass, compactWidthClass, spaciousWidthClass }, idx) => (
                <th key={idx} className={`sticky top-0 z-20 ${isCompact ? 'px-2 py-1 text-[10px]' : isSpacious ? 'px-4 py-3 text-xs font-black' : 'px-3 py-2.5 text-[11px] font-bold'} ty-label text-left text-[var(--text-secondary)] uppercase tracking-wider bg-[var(--bg-panel)] border-b border-[var(--border)] select-none ${isCompact ? compactWidthClass : isSpacious ? spaciousWidthClass : widthClass}`}>{label}</th>
              ))}
            </tr>
          </thead>
          <tbody>
            {Array.from({ length: 20 }, (_, i) => (
              <tr key={i} className="border-b border-[var(--border)]">
                <td className={`${isCompact ? 'px-2 py-0.5 text-xs w-8' : isSpacious ? 'px-4 py-2.5 text-base w-14' : 'px-3 py-1 text-sm w-10'} ty-num ty-em font-black tabular-nums text-[var(--text-muted)]`}>P{i + 1}</td>
                <td className={isCompact ? 'px-2 py-0.5' : isSpacious ? 'px-4 py-2.5' : 'px-3 py-1'}>
                  <div className={`flex items-center ${isCompact ? 'gap-1.5' : isSpacious ? 'gap-3' : 'gap-2'}`}>
                    <div className={`${isCompact ? 'w-1 h-3.5' : isSpacious ? 'w-1.5 h-6' : 'w-1 h-5'} rounded-full shrink-0 bg-[var(--border)]`} />
                    <span className={`${isCompact ? 'text-[9px] w-4' : isSpacious ? 'text-xs w-6 font-semibold' : 'text-[10px] w-5'} text-[var(--text-muted)] tabular-nums`}>—</span>
                    <span className={`${isCompact ? 'text-xs' : isSpacious ? 'text-base font-black' : 'text-sm font-bold'} text-[var(--text-muted)]`}>—</span>
                  </div>
                </td>
                <td className={`${isCompact ? 'px-2 py-0.5 text-xs w-10' : isSpacious ? 'px-4 py-2.5 text-base w-16' : 'px-3 py-1 text-sm w-12'} tabular-nums text-[var(--text-muted)]`}>—</td>
                <td className={`${isCompact ? 'px-2 py-0.5 text-xs w-24' : isSpacious ? 'px-4 py-2.5 text-base w-32 font-black' : 'px-3 py-1 text-sm w-28 font-bold'} tabular-nums text-[var(--text-muted)]`}>--:--.---</td>
                <td className={`${isCompact ? 'px-2 py-0.5 text-xs w-20' : isSpacious ? 'px-4 py-2.5 text-base w-28 font-bold' : 'px-3 py-1 text-sm w-24'} tabular-nums text-[var(--text-muted)]`}>—</td>
                <td className={`${isCompact ? 'px-2 py-0.5 text-[11px] w-16' : isSpacious ? 'px-4 py-2.5 text-sm w-24 font-semibold' : 'px-3 py-1 text-xs w-20'} tabular-nums text-[var(--text-muted)]`}>—</td>
                <td className={`${isCompact ? 'px-2 py-0.5 text-[11px] w-16' : isSpacious ? 'px-4 py-2.5 text-sm w-24 font-semibold' : 'px-3 py-1 text-xs w-20'} tabular-nums text-[var(--text-muted)]`}>—</td>
                <td className={`${isCompact ? 'px-2 py-0.5 text-[11px] w-16' : isSpacious ? 'px-4 py-2.5 text-sm w-24 font-semibold' : 'px-3 py-1 text-xs w-20'} tabular-nums text-[var(--text-muted)]`}>—</td>
                <td className={`${isCompact ? 'px-2 py-0.5 w-10' : isSpacious ? 'px-4 py-2.5 w-14' : 'px-3 py-1 w-12'}`}><span className={`${isCompact ? 'text-[11px]' : isSpacious ? 'text-sm' : 'text-xs'} text-[var(--text-muted)]`}>—</span></td>
                <td className={`${isCompact ? 'px-2 py-0.5 w-32' : isSpacious ? 'px-4 py-2.5 w-40' : 'px-3 py-1 w-36'}`} />
              </tr>
            ))}
          </tbody>
        </table>
      </div>
    )
  }

  return (
    <div className="w-full">
      <table className="w-full border-collapse">
        <thead className="sticky top-0 z-20 bg-[var(--bg-panel)]">
          <tr>
            {HEADERS.map(({ label, widthClass, compactWidthClass, spaciousWidthClass }, idx) => (
              <th key={idx} className={`sticky top-0 z-20 ${isCompact ? 'px-2 py-1 text-[10px]' : isSpacious ? 'px-4 py-3 text-xs font-black' : 'px-3 py-2.5 text-[11px] font-bold'} ty-label text-left text-[var(--text-secondary)] uppercase tracking-wider bg-[var(--bg-panel)] border-b border-[var(--border)] select-none ${isCompact ? compactWidthClass : isSpacious ? spaciousWidthClass : widthClass}`}>
                {label}
              </th>
            ))}
          </tr>
        </thead>
          <tbody ref={tbodyRef}>
            {rows.map(({ car, driver, isPlayer, isFastest, s1, s2, s3, tyreLabel, tyreColor, tyreAge }) => (
              <TowerRow
                key={car.idx}
                carIdx={car.idx}
                position={car.position}
                lapNum={car.lap_num}
                lastLapMs={car.last_lap_ms}
                gapMs={car.gap_ms}
                pitStatus={car.pit_status}
                resultStatus={car.result_status}
                lapInvalid={car.lap_invalid}
                penaltiesS={car.penalties_s}
                numDtPens={car.num_dt_pens}
                numSgPens={car.num_sg_pens}
                driver={driver}
                isPlayer={isPlayer}
                isSelected={car.idx === selectedIdx}
                isFastest={isFastest}
                onSelect={onSelectDriver}
                onOpenLaps={setLapsCarIdx}
                s1={s1}
                s2={s2}
                s3={s3}
                tyreLabel={tyreLabel}
                tyreColor={tyreColor}
                tyreAge={tyreAge}
                isDark={isDark}
                compact={compact}
              />
            ))}
          </tbody>
        </table>
        <DriverLapsDialog target={lapsTarget} fastestLapCarIdx={fastestLapCarIdx} onClose={closeLaps} file={file} />
      </div>
  )
})

export default TimingTower
