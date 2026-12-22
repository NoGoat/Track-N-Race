import { memo } from 'react'
import type { StatusRow } from '../types'
import { useLabels } from '../lib/labels'
import { POWER_RESOLVERS, useColorFn, type CardCtx, type CardDesc } from '../lib/cards'
import type { DensityMode } from '../lib/graphSections'
import { SecondaryFigure, type SecondaryFigureValue } from './SecondaryFigure'
import { tableValue, useSecondaryCards } from '../lib/secondaryLive'

const Card = memo(function Card({
  label, value, unit, color, sub, compact, secondary,
}: {
  label: string; value: string; unit?: string; color?: string; sub?: string; compact?: DensityMode | boolean
  /** File B's value, a size smaller under A's; absent with one file. */
  secondary?: SecondaryFigureValue
}) {
  const isCompact = compact === true || compact === 'compact'
  const isSpacious = compact === 'spacious'

  if (isCompact) {
    // Single-line: label · value+unit · sub.
    return (
      <div className="flex-1 min-w-0 px-3 py-1.5 flex items-center justify-between gap-2">
        <span className="text-[9px] text-[var(--text-secondary)] uppercase tracking-widest truncate">{label}</span>
        <span className="flex flex-col items-end shrink-0">
          <span className="flex items-baseline gap-0.5">
            <span className="text-sm font-bold tabular-nums" style={{ color: color ?? 'var(--text-primary)' }}>{value}</span>
            {unit && <span className="text-[9px] text-[var(--text-secondary)]">{unit}</span>}
            {sub && <span className="text-[9px] ml-1 text-[var(--text-secondary)]">{sub}</span>}
          </span>
          {secondary && <SecondaryFigure figure={secondary} density="compact" />}
        </span>
      </div>
    )
  }

  if (isSpacious) {
    return (
      <div className="flex-1 min-w-0 px-4 py-3 min-h-[96px]">
        <div className="text-[11px] font-bold text-[var(--text-secondary)] uppercase tracking-wider mb-1">{label}</div>
        <div className="flex items-baseline gap-1 overflow-hidden">
          <span className="text-3xl font-black tabular-nums truncate" style={{ color: color ?? 'var(--text-primary)' }}>
            {value}
          </span>
          {unit && <span className="text-xs font-semibold text-[var(--text-secondary)] shrink-0">{unit}</span>}
        </div>
        {secondary && <SecondaryFigure figure={secondary} density="spacious" />}
        {sub && <div className="text-xs mt-1 truncate font-semibold text-[var(--text-secondary)]">{sub}</div>}
      </div>
    )
  }

  return (
    <div className="flex-1 min-w-0 px-3 py-2 min-h-[75px]">
      <div className="text-[9px] text-[var(--text-secondary)] uppercase tracking-widest mb-0.5">{label}</div>
      <div className="flex items-baseline gap-0.5 overflow-hidden">
        <span className="text-xl font-bold tabular-nums truncate" style={{ color: color ?? 'var(--text-primary)' }}>
          {value}
        </span>
        {unit && <span className="text-[10px] text-[var(--text-secondary)] shrink-0">{unit}</span>}
      </div>
      {secondary && <SecondaryFigure figure={secondary} density="normal" />}
      {sub && <div className="text-[9px] mt-0.5 truncate text-[var(--text-secondary)]">{sub}</div>}
    </div>
  )
})

interface VisibleCards {
  totalPower: boolean; ice: boolean; mguk: boolean; split: boolean
  ersStore: boolean; ersPct: boolean; fuel: boolean
}

interface Props {
  status: StatusRow | null
  visibleCards: VisibleCards
  isDark: boolean
  compact?: DensityMode | boolean
}

const PowerStatsBar = memo(function PowerStatsBar({ status, visibleCards, isDark, compact }: Props) {
  const { t, tn } = useLabels()
  const color = useColorFn(null, status, isDark)
  // A second file open: each card shows B's value under A's, at B's moment on the playhead.
  const secondary = useSecondaryCards()
  const secondaryColor = useColorFn(null, secondary?.status ?? null, isDark)

  const descs: (CardDesc & { vis: keyof VisibleCards })[] = [
    { key: 'totalPower', label: 'Total power', vis: 'totalPower' },
    { key: 'ice',        label: 'ICE',         vis: 'ice' },
    { key: 'mguk',       label: 'MGU-K',       vis: 'mguk' },
    { key: 'split',      label: 'Split',       vis: 'split' },
    { key: 'ersStore',   label: 'ERS store',   vis: 'ersStore' },
    { key: 'ersPct',     label: 'ERS %',       vis: 'ersPct' },
    { key: 'fuel',       label: 'Fuel',        vis: 'fuel' },
  ]
  const ctx: CardCtx = { latest: null, status, lap: null, damage: null, session: null, isDark, t, tn, color }
  const bCtx: CardCtx | null = secondary
    ? { latest: null, status: secondary.status, lap: null, damage: null, session: null, isDark, t, tn, color: secondaryColor }
    : null
  const secondaryFigure = (key: string): SecondaryFigureValue | undefined => {
    if (!bCtx) return undefined
    if (!bCtx.status) return { value: '—' }
    try {
      const b = POWER_RESOLVERS[key]?.(bCtx) ?? { value: '—' }
      return { value: tableValue(b.value), unit: b.unit, color: b.color }
    } catch { return { value: '—' } }
  }

  const isSpacious = compact === 'spacious'

  return (
    <div className="flex divide-x divide-[var(--border)]">
      {descs.filter(d => visibleCards[d.vis]).map(d => {
        const v = POWER_RESOLVERS[d.key]?.(ctx) ?? { value: '-' }
        let sub = v.sub
        if (isSpacious && status) {
          if (d.key === 'totalPower' && v.value !== '-') sub = 'Combined ICE + MGU-K'
          else if (d.key === 'ice' && v.value !== '-') sub = 'Combustion Engine'
          else if (d.key === 'mguk' && v.value !== '-') sub = 'Kinetic Motor Generator'
          else if (d.key === 'split' && v.value !== '-') sub = 'ICE % : ERS % Ratio'
          else if (d.key === 'ersStore' && Number.isFinite(status.ers_pct)) sub = `${status.ers_pct.toFixed(0)}% of 4.00 MJ`
          else if (d.key === 'ersPct' && Number.isFinite(status.ers_pct)) sub = `${((status.ers_pct / 100) * 4).toFixed(2)} MJ Stored`
          else if (d.key === 'fuel' && Number.isFinite(status.fuel_laps)) sub = `${status.fuel_laps >= 0 ? '+' : ''}${status.fuel_laps.toFixed(1)} laps vs finish`
        }
        return <Card key={d.vis} label={d.label} value={v.value} unit={v.unit} color={v.color} sub={sub} compact={compact} secondary={secondaryFigure(d.key)} />
      })}
    </div>
  )
})
export default PowerStatsBar
