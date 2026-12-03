// Two files' table rows side by side: the renderer's copy of
// tnrp/RowPairing.h (nearestRowIndex, mergedRowAt). The renderer reaches the
// library only through async IPC, and a virtualised table needs these on
// every repaint, so it keeps this line-for-line mirror; change both together
// (protocol_parser_library/tests/RowPairing.cpp covers the library's).

/**
 * The index of the key nearest `target` among ascending key(0..n-1); -1 when
 * the target is not finite, before the first key, or past the last by more
 * than `lag` (B's stream running a frame behind A's).
 */
export function nearestRowIndex(n: number, key: (i: number) => number, target: number, lag: number): number {
  if (n === 0 || !Number.isFinite(target)) return -1
  const last = key(n - 1)
  if (target < key(0) || target > last + lag) return -1
  if (target >= last) return n - 1
  let lo = 0, hi = n - 1
  while (lo < hi) {
    const mid = (lo + hi) >> 1
    if (key(mid) < target) lo = mid + 1
    else hi = mid
  }
  return lo > 0 && target - key(lo - 1) < key(lo) - target ? lo - 1 : lo
}

/**
 * Row `k` of A's and B's ascending rows merged in key order, A first on equal
 * keys: which file, and its row there. Reads O(log² n) keys, so a virtualised
 * table asks for just the rows on screen.
 */
export function mergedRowAt(k: number, nA: number, nB: number, keyA: (i: number) => number, keyB: (j: number) => number): { b: boolean; index: number } {
  // a = how many of A's rows come before row k: the largest a whose last A
  // row is not after B's next row.
  let lo = Math.max(0, k - nB), hi = Math.min(k, nA)
  while (lo < hi) {
    const a = (lo + hi + 1) >> 1
    if (k - a >= nB || keyA(a - 1) <= keyB(k - a)) lo = a
    else hi = a - 1
  }
  const a = lo
  const j = k - a
  return a < nA && (j >= nB || keyA(a) <= keyB(j)) ? { b: false, index: a } : { b: true, index: j }
}
