#include "tnrp/MergedLapTimeline.h"
#include "tnrp/RowPairing.h"

#include <cassert>
#include <cmath>
#include <limits>
#include <vector>

int main() {
    using namespace tnrp;

    // nearestRowIndex: nearest key, ties to the earlier row, edges and lag.
    const std::vector<double> keys{0.0, 10.0, 20.0, 30.0};
    const auto key = [&](size_t i) { return keys[i]; };
    assert(nearestRowIndex(keys.size(), key, 0.0, 0.0) == 0);
    assert(nearestRowIndex(keys.size(), key, 4.0, 0.0) == 0);
    assert(nearestRowIndex(keys.size(), key, 5.0, 0.0) == 1);   // tie: the later row is not nearer
    assert(nearestRowIndex(keys.size(), key, 6.0, 0.0) == 1);
    assert(nearestRowIndex(keys.size(), key, 30.0, 0.0) == 3);
    assert(nearestRowIndex(keys.size(), key, -0.1, 0.0) == -1);
    assert(nearestRowIndex(keys.size(), key, 30.1, 0.0) == -1);
    assert(nearestRowIndex(keys.size(), key, 30.2, 0.25) == 3);  // B a frame behind
    assert(nearestRowIndex(keys.size(), key, std::numeric_limits<double>::quiet_NaN(), 1.0) == -1);
    assert(nearestRowIndex(0, key, 1.0, 1.0) == -1);

    const std::vector<double> targets{-1.0, 9.0, 21.0, 31.0};
    const auto paired = nearestRowIndices(keys.data(), keys.size(), targets.data(), targets.size(), 0.5);
    assert((paired == std::vector<int32_t>{-1, 1, 2, 3}));

    // interleaveRows and mergedRowAt agree on every row, A first on ties.
    const std::vector<double> a{1.0, 2.0, 2.0, 5.0, 9.0};
    const std::vector<double> b{0.0, 2.0, 3.0, 9.0, 10.0, 11.0};
    const auto order = interleaveRows(a.data(), a.size(), b.data(), b.size());
    assert((order == std::vector<int32_t>{-1, 0, 1, 2, -2, -3, 3, 4, -4, -5, -6}));
    const auto keyA = [&](size_t i) { return a[i]; };
    const auto keyB = [&](size_t j) { return b[j]; };
    for (size_t k = 0; k < order.size(); ++k) {
        const auto row = mergedRowAt(k, a.size(), b.size(), keyA, keyB);
        const int32_t expected = order[k];
        if (expected >= 0) assert(!row.b && row.index == static_cast<size_t>(expected));
        else assert(row.b && row.index == static_cast<size_t>(-expected - 1));
    }
    // One side empty.
    assert((interleaveRows(a.data(), 2, nullptr, 0) == std::vector<int32_t>{0, 1}));
    assert((interleaveRows(nullptr, 0, b.data(), 2) == std::vector<int32_t>{-1, -2}));
    assert(mergedRowAt(1, 0, 2, keyA, keyB).b);
    assert(!mergedRowAt(1, 2, 0, keyA, keyB).b);

    // mergedTimeForB mirrors mergedTimeForA: lap 1 runs 10 s on A, 12 s on B,
    // so B plays the whole merged lap and A holds its last 2 s.
    TimelineFile fa;
    fa.laps = {{1, 100.0f, 110.0f}};
    TimelineFile fb;
    fb.laps = {{1, 500.0f, 512.0f}};
    const auto timeline = buildMergedLapTimeline(fa, fb);
    size_t lapSegment = timeline.segments.size();
    for (size_t s = 0; s < timeline.segments.size(); ++s)
        if (timeline.segments[s].kind == "lap" && timeline.segments[s].lap_num == 1) lapSegment = s;
    assert(lapSegment < timeline.segments.size());
    const double lapStart = timeline.segments[lapSegment].start;
    const auto bMid = mergedTimeForB(timeline, 506.0f);
    assert(bMid && std::abs(*bMid - (lapStart + 6.0)) < 1e-6);
    const auto aMid = mergedTimeForA(timeline, 106.0f);
    assert(aMid && std::abs(*aMid - (lapStart + 6.0)) < 1e-6);
    assert(!mergedTimeForB(timeline, 10.0f));
    return 0;
}
