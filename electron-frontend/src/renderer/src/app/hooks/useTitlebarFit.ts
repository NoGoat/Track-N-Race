import { useEffect, useState, type RefObject } from 'react'

/**
 * How far the title bar gives way so the race-event banner keeps its room:
 *  0 - nothing shortened
 *  1 - the "Track N Race" title is hidden
 *  2 - also, the driver pickers show three-letter codes instead of names
 *  3 - also, the Selected-lap picker shows only the lap number and the window
 *      picker its short label (TitlebarCompactLabel)
 *  4 - also, the dropdowns lose most of their padding and the items' gaps
 *      halve (`titlebar--tight`)
 *
 * The page picker is never shortened.
 */
export type TitlebarFit = 0 | 1 | 2 | 3 | 4

/**
 * The race-event banner in the middle of the title bar starts at this much
 * room and gives way first as the window narrows.
 */
export const EVENTS_MIN_PX = 200

/**
 * Flex for the middle gap (`data-titlebar-spacer`): it starts at the banner's
 * width plus its padding and gives way far ahead of the squeezable parts, so
 * it is the first to shrink and the first to grow back.
 */
export const TITLEBAR_SPACER_STYLE = { flex: `1 1000 ${EVENTS_MIN_PX + 16}px` } as const

/*
 * Title-bar widths (px) below which each step applies, one file open and two.
 * Fixed breakpoints, not measurements of the bar's contents: a race event, the
 * timer's digits or a selector animating never move anything; only resizing
 * the window does. Step 1 matches the title's own `max-[1400px]:hidden`.
 */
const BREAKPOINTS: Record<'one' | 'two', readonly [number, number, number, number]> = {
  one: [1400, 1280, 1160, 1060],
  two: [1700, 1560, 1420, 1300],
}

function fitFor(width: number, files: 'one' | 'two'): TitlebarFit {
  let level = 0
  for (const breakpoint of BREAKPOINTS[files]) if (width < breakpoint) level++
  return level as TitlebarFit
}

/** The step for the title bar's current width; changes only when the window is resized. */
export function useTitlebarFit(headerRef: RefObject<HTMLElement | null>, twoFiles: boolean): TitlebarFit {
  const [width, setWidth] = useState<number | null>(null)

  useEffect(() => {
    const header = headerRef.current
    if (!header) return
    // The header spans the window, so its width follows the window and
    // nothing inside it.
    const observer = new ResizeObserver(entries => {
      const next = Math.round(entries[0]?.contentRect.width ?? header.clientWidth)
      setWidth(current => current === next ? current : next)
    })
    observer.observe(header)
    return () => observer.disconnect()
  }, [headerRef])

  return width === null ? 0 : fitFor(width, twoFiles ? 'two' : 'one')
}
