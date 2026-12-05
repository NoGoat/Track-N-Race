import { memo, useEffect, useLayoutEffect, useRef, useState } from 'react'
import { createPortal } from 'react-dom'

const EDGE_GAP = 8

/** Hover label props for a title bar tool: an instant label where enabled, else the native tooltip. */
export function toolLabelProps(label: string | undefined, instant: boolean): { title?: string, 'data-label'?: string } {
  return instant ? { 'data-label': label } : { title: label }
}

interface Shown {
  text: string
  centerX: number
  top: number
}

// One label for every title bar tool, read from data-label and shown at once under the hovered
// button. Portalled to the body so the title bar's bounds don't clip it.
export default memo(function TitlebarToolLabel({ enabled }: { enabled: boolean }) {
  const [shown, setShown] = useState<Shown | null>(null)
  const [left, setLeft] = useState(0)
  const labelRef = useRef<HTMLDivElement>(null)

  useEffect(() => {
    if (!enabled) return
    let target: HTMLElement | null = null
    const hide = () => {
      target?.removeEventListener('pointerleave', hide)
      target = null
      setShown(null)
    }
    const onOver = (event: PointerEvent) => {
      const el = (event.target as Element | null)?.closest?.<HTMLElement>('.titlebar-tool') ?? null
      if (el === target) return
      hide()
      const text = el?.dataset.label
      if (!el || !text || (el as HTMLButtonElement).disabled || el.classList.contains('titlebar-tool--disabled')) return
      target = el
      // Drag regions swallow pointerover, so leaving into one is caught on the button itself.
      el.addEventListener('pointerleave', hide)
      const rect = el.getBoundingClientRect()
      setShown({ text, centerX: rect.left + rect.width / 2, top: rect.bottom + 6 })
    }
    document.addEventListener('pointerover', onOver)
    document.addEventListener('pointerdown', hide)
    window.addEventListener('blur', hide)
    return () => {
      hide()
      document.removeEventListener('pointerover', onOver)
      document.removeEventListener('pointerdown', hide)
      window.removeEventListener('blur', hide)
    }
  }, [enabled])

  useLayoutEffect(() => {
    if (!shown || !labelRef.current) return
    const width = labelRef.current.offsetWidth
    const max = window.innerWidth - width - EDGE_GAP
    setLeft(Math.max(EDGE_GAP, Math.min(shown.centerX - width / 2, max)))
  }, [shown])

  if (!enabled || !shown) return null
  return createPortal(
    <div ref={labelRef} className="titlebar-tool-label" style={{ left, top: shown.top }} aria-hidden="true">{shown.text}</div>,
    document.body,
  )
})
