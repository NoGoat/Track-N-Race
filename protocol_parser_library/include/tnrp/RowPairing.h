#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// Two recordings' table rows side by side (the second-file chart tables).
//
// Each file's rows are in ascending key order: lap distance in the lap
// windows, or lap-synced (merged) time elsewhere (tnrp/MergedLapTimeline.h,
// mergedTimeForA / mergedTimeForB). A table either pairs every row of A with
// B's row nearest it, or lists both files' rows interleaved in key order.
//
// The key forms take a callable `key(i) -> double`, so a host can read keys
// straight from its own rows without copying them; the array forms are for
// bridges that pass whole columns.
namespace tnrp {

// The index of the key nearest `target` among ascending key(0..n-1); -1 when
// the target is not finite, before the first key, or past the last by more
// than `lag` (B's stream running a frame behind A's).
template <class Key>
int64_t nearestRowIndex(size_t n, Key&& key, double target, double lag) {
    if (n == 0 || !std::isfinite(target)) return -1;
    const double last = key(n - 1);
    if (target < key(0) || target > last + lag) return -1;
    if (target >= last) return static_cast<int64_t>(n - 1);
    size_t lo = 0, hi = n - 1;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (key(mid) < target) lo = mid + 1;
        else hi = mid;
    }
    if (lo > 0 && target - key(lo - 1) < key(lo) - target) --lo;
    return static_cast<int64_t>(lo);
}

// One row of two files' rows merged: B's or A's, and its index there.
struct MergedRowRef {
    bool b{};
    size_t index{};
};

// Row k (0-based, k < nA + nB) of A's and B's ascending rows merged in key
// order, A first on equal keys. Reads O(log² n) keys, so a virtualised table
// can ask for just the rows on screen.
template <class KeyA, class KeyB>
MergedRowRef mergedRowAt(size_t k, size_t nA, size_t nB, KeyA&& keyA, KeyB&& keyB) {
    // a = how many of A's rows come before row k: the largest a whose last
    // A row is not after B's next row.
    size_t lo = k > nB ? k - nB : 0;
    size_t hi = k < nA ? k : nA;
    while (lo < hi) {
        const size_t a = (lo + hi + 1) / 2;
        if (k - a >= nB || keyA(a - 1) <= keyB(k - a)) lo = a;
        else hi = a - 1;
    }
    const size_t a = lo;
    const size_t j = k - a;
    if (a < nA && (j >= nB || keyA(a) <= keyB(j))) return {false, a};
    return {true, j};
}

// nearestRowIndex for each target, over ascending `keys`.
std::vector<int32_t> nearestRowIndices(const double* keys, size_t nKeys,
                                       const double* targets, size_t nTargets, double lag);

// The whole merged order of two ascending key columns: i for A's row i,
// -(j + 1) for B's row j; A first on equal keys.
std::vector<int32_t> interleaveRows(const double* aKeys, size_t nA, const double* bKeys, size_t nB);

} // namespace tnrp
