// Two recordings on one lap-synced timeline. The table itself is built by the
// engine (tnrp/MergedLapTimeline.h) so every frontend applies the same lap
// rules; this file only does the arithmetic on it.

export interface MergedSpan {
  start: number
  end: number
}

export interface MergedSegment {
  kind: 'pre' | 'lap' | 'post'
  lap_num: number
  /** Merged seconds from the timeline's origin. */
  start: number
  duration: number
  /** Each file's part, in its own session time; absent = that file holds. */
  a?: MergedSpan
  b?: MergedSpan
}

export interface MergedTimeline {
  total: number
  a_last_lap: number
  b_last_lap: number
  /** Whose laps the timeline is made of (session rules, tnrp/MergedLapTimeline.h). */
  lead: 'both' | 'a' | 'b'
  /**
   * The file that never plays (a race against a non-race session): it sits at
   * its final frame (`a_hold` / `b_hold`) throughout, and its laps are only
   * comparison laps on the chart pages. Null when both play.
   */
  compare_only: 'a' | 'b' | null
  a_hold: number | null
  b_hold: number | null
  segments: MergedSegment[]
}

export interface FilePosition {
  /** The file's session time shown at this merged time; null before its first frame. */
  time: number | null
  /** The file has finished its part of this segment (or has none) and holds its last frame. */
  holding: boolean
}

export interface MergedPosition {
  time: number
  segmentIndex: number
  segment: MergedSegment
  /** Seconds into the segment. */
  offset: number
  a: FilePosition
  b: FilePosition
}

export function parseMergedTimeline(json: string | null): MergedTimeline | null {
  if (!json) return null
  try {
    const value = JSON.parse(json) as Partial<MergedTimeline> & { type?: string }
    if (value.type !== 'merged_lap_timeline' || !Array.isArray(value.segments) || value.segments.length === 0) return null
    const raw = value as { lead?: string; compare_only?: string; a_hold?: number; b_hold?: number }
    const lead = raw.lead === 'a' || raw.lead === 'b' ? raw.lead : 'both'
    const compareOnly = raw.compare_only === 'a' || raw.compare_only === 'b' ? raw.compare_only : null
    const hold = (time: number | undefined) => typeof time === 'number' && Number.isFinite(time) ? time : null
    return {
      total: value.total ?? 0, a_last_lap: value.a_last_lap ?? 0, b_last_lap: value.b_last_lap ?? 0,
      lead, compare_only: compareOnly, a_hold: hold(raw.a_hold), b_hold: hold(raw.b_hold), segments: value.segments,
    }
  } catch {
    return null
  }
}

/** The segment holding merged time `time` (the last one when past the end). */
export function segmentIndexAt(timeline: MergedTimeline, time: number): number {
  const segments = timeline.segments
  let lo = 0, hi = segments.length - 1
  while (lo < hi) {
    const mid = (lo + hi + 1) >> 1
    if (segments[mid].start <= time) lo = mid
    else hi = mid - 1
  }
  return lo
}

/**
 * One file's position at a merged time: inside its span it plays; after its
 * span (or in a segment it has no part in) it holds the last frame it showed.
 * A compare-only file is at its final frame throughout.
 */
function filePosition(timeline: MergedTimeline, index: number, offset: number, pick: 'a' | 'b'): FilePosition {
  if (timeline.compare_only === pick) return { time: pick === 'a' ? timeline.a_hold : timeline.b_hold, holding: true }
  const span = timeline.segments[index][pick]
  if (span) {
    const length = span.end - span.start
    return offset <= length ? { time: span.start + offset, holding: false } : { time: span.end, holding: true }
  }
  for (let i = index - 1; i >= 0; i--) {
    const earlier = timeline.segments[i][pick]
    if (earlier) return { time: earlier.end, holding: true }
  }
  return { time: null, holding: true }
}

export function positionAt(timeline: MergedTimeline, time: number): MergedPosition {
  const clamped = Math.max(0, Math.min(timeline.total, time))
  const segmentIndex = segmentIndexAt(timeline, clamped)
  const segment = timeline.segments[segmentIndex]
  const offset = Math.max(0, clamped - segment.start)
  return {
    time: clamped,
    segmentIndex,
    segment,
    offset,
    a: filePosition(timeline, segmentIndex, offset, 'a'),
    b: filePosition(timeline, segmentIndex, offset, 'b'),
  }
}

// Each file's segments that have a span for it, in order (its session time
// only grows through the timeline), per timeline: tables look up a merged
// time for every row key, so the lookup is a binary search, not a scan.
const spanIndex = new WeakMap<MergedTimeline, { a: number[]; b: number[] }>()

function segmentsWithSpan(timeline: MergedTimeline, pick: 'a' | 'b'): number[] {
  let index = spanIndex.get(timeline)
  if (!index) {
    index = { a: [], b: [] }
    timeline.segments.forEach((segment, i) => {
      if (segment.a) index!.a.push(i)
      if (segment.b) index!.b.push(i)
    })
    spanIndex.set(timeline, index)
  }
  return index[pick]
}

/**
 * The segment whose span for `pick` holds that file's session time, or -1;
 * exactly on (or past) a span's end, the last segment the file plays in up to
 * there (as tnrp::mergedTimeForA scans for it).
 */
function segmentIndexFor(timeline: MergedTimeline, pick: 'a' | 'b', time: number): number {
  const withSpan = segmentsWithSpan(timeline, pick)
  // The last span starting at or before `time`.
  let lo = 0, hi = withSpan.length - 1, found = -1
  while (lo <= hi) {
    const mid = (lo + hi) >> 1
    if (timeline.segments[withSpan[mid]][pick]!.start <= time) { found = mid; lo = mid + 1 }
    else hi = mid - 1
  }
  return found < 0 ? -1 : withSpan[found]
}

function mergedTimeFor(timeline: MergedTimeline, pick: 'a' | 'b', time: number): number | null {
  const index = segmentIndexFor(timeline, pick, time)
  if (index < 0) return null
  const segment = timeline.segments[index]
  const span = segment[pick]!
  // A span cut at the other file's line ends with its segment.
  return segment.start + Math.min(Math.max(0, time - span.start), span.end - span.start, segment.duration)
}

/** Merged time while file A is playing (not holding) at `aTime`. */
export function mergedTimeForA(timeline: MergedTimeline, aTime: number): number | null {
  return mergedTimeFor(timeline, 'a', aTime)
}

/** Merged time while file B is playing (not holding) at `bTime`. */
export function mergedTimeForB(timeline: MergedTimeline, bTime: number): number | null {
  return mergedTimeFor(timeline, 'b', bTime)
}

/** "1:15.8": minutes and tenths, for the lap readout. */
export function formatMergedClock(seconds: number): string {
  const total = Math.max(0, seconds)
  const minutes = Math.floor(total / 60)
  const rest = total - minutes * 60
  return `${minutes}:${rest.toFixed(1).padStart(4, '0')}`
}
