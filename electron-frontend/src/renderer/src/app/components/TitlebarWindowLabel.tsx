import type { FormatOptionLabelMeta } from 'react-select'
import type { ChartWindowOption } from '../appConfig'
import TitlebarCompactLabel from './TitlebarCompactLabel'

// The window picker's closed control when the title bar is short of room. Time
// windows ("30s", "1m") are already as short as they get.
const SHORT_LABELS: Partial<Record<string, string>> = {
  CL: 'Cur', PL: 'Prev', FL: 'Fast', RL: 'Sel', SL: 'Stint', AL: 'All',
}

export function titlebarWindowFormatter(compact: boolean) {
  return (option: ChartWindowOption, meta: FormatOptionLabelMeta<ChartWindowOption>) => {
    if (meta.context !== 'value') return option.label
    const short = SHORT_LABELS[String(option.value)]
    if (!short) return option.label
    return <TitlebarCompactLabel compact={compact} full={option.label} short={<span title={option.label}>{short}</span>} />
  }
}
