import { memo } from 'react'

/** File B's value on a card, which draws it a size smaller under file A's. */
export interface SecondaryFigureValue {
  value: string
  unit?: string
  /** B's own colour, from B's value as A's colour comes from A's. */
  color?: string
}

export type FigureDensity = 'compact' | 'normal' | 'spacious'

// A size below each density's value: text-sm, text-xl and text-3xl for A.
const VALUE_SIZE: Record<FigureDensity, string> = { compact: 'text-[11px]', normal: 'text-sm', spacious: 'text-lg' }
const UNIT_SIZE: Record<FigureDensity, string> = { compact: 'text-[8px]', normal: 'text-[9px]', spacious: 'text-[10px]' }

const isMissing = (value: string) => value === '' || value === '-' || value === '—'

export const SecondaryFigure = memo(function SecondaryFigure({ figure, density, className = '' }: {
  figure: SecondaryFigureValue; density: FigureDensity; className?: string
}) {
  const missing = isMissing(figure.value)
  return (
    <span className={`secondary-figure flex items-baseline gap-0.5 leading-tight opacity-85 ${className}`}>
      <span className={`${VALUE_SIZE[density]} font-bold tabular-nums truncate`}
        style={{ color: missing ? 'var(--text-secondary)' : figure.color ?? 'var(--text-primary)' }}>
        {missing ? '—' : figure.value}
      </span>
      {figure.unit && !missing && <span className={`${UNIT_SIZE[density]} text-[var(--text-secondary)] shrink-0`}>{figure.unit}</span>}
    </span>
  )
})

/** A card density setting as the figure's size. */
export function figureDensity(compact: boolean | string | undefined): FigureDensity {
  return compact === true || compact === 'compact' ? 'compact' : compact === 'spacious' ? 'spacious' : 'normal'
}
