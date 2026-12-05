/** The lap's last status sample with a known compound, or null when none was recorded. */
export function lastTyreStatus<S extends { tyre_compound: number }>(block: { statusHistory: S[] }): S | null {
  for (let index = block.statusHistory.length - 1; index >= 0; index--) {
    if (block.statusHistory[index].tyre_compound > 0) return block.statusHistory[index]
  }
  return null
}

/** "1:31.482", or null for a missing or non-positive time. */
export function formatLapTimeMs(milliseconds: number | undefined): string | null {
  if (!Number.isFinite(milliseconds) || milliseconds! <= 0) return null
  const minutes = Math.floor(milliseconds! / 60_000)
  const seconds = ((milliseconds! % 60_000) / 1000).toFixed(3).padStart(6, '0')
  return `${minutes}:${seconds}`
}
