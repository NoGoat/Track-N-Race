import { memo } from 'react'
import type { DamageRow } from '../types'
import type { DensityMode } from '../lib/graphSections'
import { SecondaryFigure, type SecondaryFigureValue } from './SecondaryFigure'
import { useSecondaryCards } from '../lib/secondaryLive'

interface VisibleItems {
  wingFl: boolean; wingFr: boolean; wingRear: boolean; floor: boolean
  diffuser: boolean; sidepod: boolean; gearbox: boolean; engine: boolean
  tyreDmgFl: boolean; tyreDmgFr: boolean; tyreDmgRl: boolean; tyreDmgRr: boolean
  brakeDmgFl: boolean; brakeDmgFr: boolean; brakeDmgRl: boolean; brakeDmgRr: boolean
}

interface Props {
  connected: boolean
  damage: DamageRow | null
  visibleItems: VisibleItems
  twoRow?: boolean
  isDark: boolean
  compact?: DensityMode | boolean
}

const damageTone = (v: number, isDark: boolean) => v > 0 ? '#C4162A' : (isDark ? '#37872D' : '#137333')

const DamageCard = memo(function DamageCard({ label, v, connected, isDark, compact, secondary }: {
  label: string; v: number; connected: boolean; isDark: boolean; compact?: DensityMode | boolean
  /** File B's value, a size smaller under A's; absent with one file. */
  secondary?: SecondaryFigureValue
}) {
  const textColor = !connected ? undefined : damageTone(v, isDark)
  const isCompact = compact === true || compact === 'compact'
  const isSpacious = compact === 'spacious'

  if (isCompact) {
    // Single-line: label · value% — the row shrinks from two lines to one.
    return (
      <div className="flex-1 min-w-0 px-3 py-1 flex items-center justify-between gap-2">
        <span className="text-[9px] text-[var(--text-secondary)] uppercase tracking-widest truncate">{label}</span>
        <span className="flex flex-col items-end shrink-0">
          <span className="flex items-baseline gap-0.5">
            <span className="text-sm font-bold tabular-nums" style={textColor ? { color: textColor } : undefined}>
              {!connected ? '—' : String(v)}
            </span>
            {connected && <span className="text-[9px] text-[var(--text-secondary)]">%</span>}
          </span>
          {secondary && <SecondaryFigure figure={secondary} density="compact" />}
        </span>
      </div>
    )
  }

  if (isSpacious) {
    const statusText = !connected ? '—' : v === 0 ? 'Clean' : v > 20 ? 'Critical' : 'Minor'
    return (
      <div className="flex-1 min-w-0 px-4 py-3">
        <div className="text-[11px] font-bold text-[var(--text-secondary)] uppercase tracking-wider mb-1">{label}</div>
        <div className="flex items-baseline gap-0.5 overflow-hidden">
          <span
            className="text-2xl font-black tabular-nums truncate"
            style={textColor ? { color: textColor } : undefined}
          >
            {!connected ? '—' : String(v)}
          </span>
          {connected && <span className="text-xs font-semibold text-[var(--text-secondary)] shrink-0">%</span>}
        </div>
        {secondary && <SecondaryFigure figure={secondary} density="spacious" />}
        <div className="text-[10px] font-medium text-[var(--text-secondary)] mt-0.5 truncate" style={connected && v > 0 ? { color: textColor } : undefined}>
          {statusText}
        </div>
      </div>
    )
  }

  return (
    <div className="flex-1 min-w-0 px-3 py-2">
      <div className="text-[9px] text-[var(--text-secondary)] uppercase tracking-widest mb-0.5">{label}</div>
      <div className="flex items-baseline gap-0.5 overflow-hidden">
        <span
          className="text-xl font-bold tabular-nums truncate"
          style={textColor ? { color: textColor } : undefined}
        >
          {!connected ? '—' : String(v)}
        </span>
        {connected && <span className="text-[10px] text-[var(--text-secondary)] shrink-0">%</span>}
      </div>
      {secondary && <SecondaryFigure figure={secondary} density="normal" />}
    </div>
  )
})

// Each item's value in a damage row.
const DAMAGE_FIELDS: Record<keyof VisibleItems, keyof DamageRow> = {
  tyreDmgFl: 'tyre_dmg_fl', brakeDmgFl: 'brake_dmg_fl', tyreDmgFr: 'tyre_dmg_fr', brakeDmgFr: 'brake_dmg_fr',
  tyreDmgRl: 'tyre_dmg_rl', brakeDmgRl: 'brake_dmg_rl', tyreDmgRr: 'tyre_dmg_rr', brakeDmgRr: 'brake_dmg_rr',
  wingFl: 'wing_fl', wingFr: 'wing_fr', wingRear: 'wing_rear', floor: 'floor_damage',
  diffuser: 'diffuser_damage', sidepod: 'sidepod_damage', gearbox: 'gearbox_damage', engine: 'engine_damage',
}

const DamagePanel = memo(function DamagePanel({ connected, damage, visibleItems, twoRow, isDark, compact }: Props) {
  // A second file open: each card shows B's value under A's, at B's moment on the playhead.
  const secondary = useSecondaryCards()
  const allItems = [
    { key: 'tyreDmgFl'  as keyof VisibleItems, label: 'Tyre FL',   v: damage?.tyre_dmg_fl    ?? 0 },
    { key: 'brakeDmgFl' as keyof VisibleItems, label: 'Brake FL',  v: damage?.brake_dmg_fl   ?? 0 },
    { key: 'tyreDmgFr'  as keyof VisibleItems, label: 'Tyre FR',   v: damage?.tyre_dmg_fr    ?? 0 },
    { key: 'brakeDmgFr' as keyof VisibleItems, label: 'Brake FR',  v: damage?.brake_dmg_fr   ?? 0 },
    { key: 'tyreDmgRl'  as keyof VisibleItems, label: 'Tyre RL',   v: damage?.tyre_dmg_rl    ?? 0 },
    { key: 'brakeDmgRl' as keyof VisibleItems, label: 'Brake RL',  v: damage?.brake_dmg_rl   ?? 0 },
    { key: 'tyreDmgRr'  as keyof VisibleItems, label: 'Tyre RR',   v: damage?.tyre_dmg_rr    ?? 0 },
    { key: 'brakeDmgRr' as keyof VisibleItems, label: 'Brake RR',  v: damage?.brake_dmg_rr   ?? 0 },
    { key: 'wingFl'     as keyof VisibleItems, label: 'Wing FL',   v: damage?.wing_fl         ?? 0 },
    { key: 'wingFr'     as keyof VisibleItems, label: 'Wing FR',   v: damage?.wing_fr         ?? 0 },
    { key: 'wingRear'   as keyof VisibleItems, label: 'Wing rear', v: damage?.wing_rear       ?? 0 },
    { key: 'floor'      as keyof VisibleItems, label: 'Floor',     v: damage?.floor_damage    ?? 0 },
    { key: 'diffuser'   as keyof VisibleItems, label: 'Diffuser',  v: damage?.diffuser_damage ?? 0 },
    { key: 'sidepod'    as keyof VisibleItems, label: 'Sidepod',   v: damage?.sidepod_damage  ?? 0 },
    { key: 'gearbox'    as keyof VisibleItems, label: 'Gearbox',   v: damage?.gearbox_damage  ?? 0 },
    { key: 'engine'     as keyof VisibleItems, label: 'Engine',    v: damage?.engine_damage   ?? 0 },
  ].filter(item => visibleItems[item.key])

  const secondaryFigure = (key: keyof VisibleItems): SecondaryFigureValue | undefined => {
    if (!secondary) return undefined
    const raw = secondary.damage?.[DAMAGE_FIELDS[key]]
    return typeof raw === 'number' && Number.isFinite(raw)
      ? { value: String(raw), unit: '%', color: damageTone(raw, isDark) }
      : { value: '—' }
  }
  const card = (item: typeof allItems[number]) =>
    <DamageCard key={item.key} label={item.label} v={item.v} connected={connected} isDark={isDark} compact={compact} secondary={secondaryFigure(item.key)} />

  if (twoRow) {
    const split = Math.ceil(allItems.length / 2)
    const row1 = allItems.slice(0, split)
    const row2 = allItems.slice(split)
    return (
      <div className="flex flex-col divide-y divide-[var(--border)]">
        <div className="flex divide-x divide-[var(--border)]">
          {row1.map(card)}
        </div>
        <div className="flex divide-x divide-[var(--border)]">
          {row2.map(card)}
        </div>
      </div>
    )
  }

  return (
    <div className="flex divide-x divide-[var(--border)]">
      {allItems.map(card)}
    </div>
  )
})
export default DamagePanel
