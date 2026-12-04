const LIGHT_SERIES_COLORS: Record<string, string> = {
  '#5794F2': '#0B57D0',
  '#2196F3': '#0B57D0',
  '#0EA5E9': '#0B57D0',
  '#FADE2A': '#765900',
  '#FFD700': '#765900',
  '#FDD835': '#765900',
  '#F0A500': '#A04300',
  '#FF9830': '#A04300',
  '#FB923C': '#A04300',
  '#37872D': '#0D6B2F',
  '#73BF69': '#0D6B2F',
  '#00C853': '#0D6B2F',
  '#BF5FFF': '#7C3BA6',
  '#B877DB': '#7C3BA6',
  '#9F7AEA': '#7C3BA6',
  '#A0A8B8': '#56606B',
  '#8E8E8E': '#56606B',
}

// Refresh theme: the Dark palette's data colours mapped onto the website's trace
// colours, so a series or semantic colour keeps its meaning (speed green, RPM red,
// ICE blue, MGU-K yellow, …) in the Refresh look. Keys are upper-case hex.
const REFRESH_COLORS: Record<string, string> = {
  '#37872D': '#4CBB4C', // speed, accelerator, pos, MGU-K harvest
  '#73BF69': '#4CBB4C', // wear1, ride height front
  '#56A64B': '#4CBB4C',
  '#C4162A': '#F2223B', // RPM, brake, neg
  '#E02F44': '#F2223B',
  '#E10600': '#F2223B', // FL corner
  '#E8002D': '#F2223B', // sector 1, soft
  '#5794F2': '#4A8CF2', // info, ICE, gear, ERS store, longitudinal G
  '#4488FF': '#4A8CF2', // FR corner, wet
  '#0090D0': '#4A8CF2', // sector 2
  '#FADE2A': '#F9D923', // ERS, MGU-K deploy, mguk token
  '#FFD700': '#F9D923', // RR corner, sector 3, medium
  '#D4AD04': '#F9D923', // warn
  '#E0A800': '#F9D923',
  '#F0A500': '#FB923C', // fuel, lateral G
  '#FF9830': '#FB923C', // wear3, ERS used
  '#C47D0E': '#FB923C', // warnAlt
  '#F2711C': '#FB923C',
  '#A8D436': '#A3D65C', // wear2
  '#9BBF2E': '#A3D65C',
  '#BF5FFF': '#C084FC', // steering, fastest
  '#B877DB': '#E8B4F8', // ride height rear
  '#B0E0FF': '#A5D8FF', // lap time
  '#FF6EC7': '#F472B6', // ERS recharged
  '#39B54A': '#8FE3A9', // DRS zones
  '#46E396': '#8FE3A9', // SLM dry
}

/** True while the Refresh theme is applied (the root carries data-theme). */
export function isRefreshTheme(): boolean {
  return typeof document !== 'undefined' && document.documentElement.getAttribute('data-theme') === 'refresh'
}

/** A Dark-palette colour as the Refresh theme draws it; anything else passes through. */
export function refreshColor(color: string): string {
  return REFRESH_COLORS[color.toUpperCase()] ?? color
}

/** Preserve the vivid Dark Mode palette while increasing contrast on the
 * muted Light Mode chart surface; under Refresh, map it to the Refresh palette.
 * Non-palette/user colours pass through. */
export function themeSeriesColor(color: string, isDark: boolean): string {
  if (!isDark) return LIGHT_SERIES_COLORS[color.toUpperCase()] ?? color
  return isRefreshTheme() ? refreshColor(color) : color
}

/** Canvas font for chart axes and map labels: Geist Mono under Refresh, Cascadia Code otherwise. */
export function chartFont(size: string): string {
  return isRefreshTheme()
    ? `${size} "Geist Mono", ui-monospace, monospace`
    : `${size} "Cascadia Code", ui-monospace, monospace`
}
