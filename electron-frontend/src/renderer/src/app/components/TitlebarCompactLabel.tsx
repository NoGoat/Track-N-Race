import type { ReactNode } from 'react'

/** A title-bar label with a shorter form for narrow windows (useTitlebarFit). */
export default function TitlebarCompactLabel({ full, short, compact }: { full: ReactNode; short: ReactNode; compact: boolean }) {
  return <span className="inline-flex min-w-0 items-center">{compact ? short : full}</span>
}
