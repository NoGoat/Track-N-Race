import type { ReactNode } from 'react'
import type { FormatOptionLabelMeta } from 'react-select'
import { Check } from 'lucide-react'
import { buildSelectStyles, type SelectStyles } from './selectStyles'
import { formatLapTimeMs } from './lapFormat'
import { tyreCompoundColor } from './tyreCompounds'
import { useLabels } from './labels'
import { isSecondaryReferenceLap, type ReferenceLapGroup, type ReferenceLapOption } from './secondaryComparison'
import TitlebarCompactLabel from '../app/components/TitlebarCompactLabel'

/*
 * The Selected-lap menus (chart headers and title bar): one row per lap
 * (lap · time · compound · check). With two files open each file's laps sit
 * under its header (dot, date, lap count), which stays pinned at the top while
 * its laps scroll and is pushed off by the next file's.
 */
export interface LapPickerStyles {
  /** One file: a plain list. */
  flat: SelectStyles
  /** Two files: grouped under pinned file headers. */
  grouped: SelectStyles
}

export function lapPickerStyles(controlHeight?: number): LapPickerStyles {
  const flat = buildSelectStyles(true, { controlHeight, menuWidth: '13.5rem' })
  return {
    flat,
    grouped: {
      ...flat,
      menuList: base => ({ ...flat.menuList!(base), padding: '0 4px 4px' }),
      group: base => ({
        ...base,
        padding: 0,
        // The first header sits against the menu's own border.
        '&:first-of-type > :first-child': { borderTopColor: 'transparent' },
      }),
      groupHeading: base => ({
        ...base,
        position: 'sticky',
        top: 0,
        zIndex: 1,
        margin: '0 -4px 4px',
        padding: '7px 12px',
        background: 'var(--bg-menu)',
        borderTop: '1px solid var(--border)',
        borderBottom: '1px solid var(--border)',
        color: 'var(--text-primary)',
        fontSize: 10,
        fontWeight: 400,
        letterSpacing: '0.1em',
        textTransform: 'uppercase',
      }),
    },
  }
}

export const lapPickerClassNames = { menu: () => 'chart-lap-menu' }

export function isGroupedLapMenu(menu: ReferenceLapOption[] | ReferenceLapGroup[]): menu is ReferenceLapGroup[] {
  return menu.length > 0 && 'options' in menu[0]
}

/**
 * The closed control: "Lap 5", with the file's date beside it when two files
 * are open; `numberOnly` (the title bar short of room) shows just "5". B's
 * laps keep B's colour either way.
 */
function LapValue({ option, numberOnly = false }: { option: ReferenceLapOption; numberOnly?: boolean }) {
  return (
    <span className="chart-lap-value">
      <span style={isSecondaryReferenceLap(option.value) ? { color: 'var(--file-b)' } : undefined}>{numberOnly ? option.label : `Lap ${option.label}`}</span>
      {!numberOnly && option.group && <><span className="chart-lap-value__sep">·</span><span className="chart-lap-value__file">{option.group}</span></>}
    </span>
  )
}

function LapRow({ option, selected }: { option: ReferenceLapOption; selected: boolean }) {
  const { tn } = useLabels()
  const actual = option.actualCompound ?? 0
  const compoundColor = actual > 0 ? tyreCompoundColor(actual, option.visualCompound ?? 0) : undefined
  return (
    <span className={`chart-lap-row${selected ? ' chart-lap-row--selected' : ''}`}>
      <span className="chart-lap-row__num">{option.label}</span>
      <span className="chart-lap-row__time" style={option.isFastest ? { color: 'var(--color-fastest)' } : undefined}>
        {formatLapTimeMs(option.lapTimeMs) ?? '–'}
      </span>
      <span className="chart-lap-row__tyre" style={compoundColor ? { color: compoundColor } : undefined}>
        {actual > 0 ? tn('tyre.actual', actual) : null}
      </span>
      <span className="chart-lap-row__check">{selected && <Check size={11} strokeWidth={2.5} aria-hidden="true" />}</span>
    </span>
  )
}

function isSelected(option: ReferenceLapOption, meta: FormatOptionLabelMeta<ReferenceLapOption>): boolean {
  return meta.selectValue.some(value => value.value === option.value)
}

/** Chart headers. */
export function formatLapPickerOption(option: ReferenceLapOption, meta: FormatOptionLabelMeta<ReferenceLapOption>): ReactNode {
  return meta.context === 'value'
    ? <LapValue option={option} />
    : <LapRow option={option} selected={isSelected(option, meta)} />
}

/** Title bar: the closed control shows only the lap number when the bar is short of room. */
export function titlebarLapPickerFormatter(compact: boolean) {
  return (option: ReferenceLapOption, meta: FormatOptionLabelMeta<ReferenceLapOption>): ReactNode => meta.context === 'value'
    ? <TitlebarCompactLabel
        compact={compact}
        full={<LapValue option={option} />}
        short={<LapValue option={option} numberOnly />}
      />
    : <LapRow option={option} selected={isSelected(option, meta)} />
}

export function formatLapPickerGroup(group: ReferenceLapGroup): ReactNode {
  return (
    <span className="chart-lap-group">
      <span className="chart-lap-group__file">
        <span className="chart-lap-group__dot" style={{ background: group.file === 'B' ? 'var(--file-b)' : 'var(--file-a)' }} />
        {group.label}
      </span>
      <span className="chart-lap-group__count">{group.options.length} laps</span>
    </span>
  )
}
