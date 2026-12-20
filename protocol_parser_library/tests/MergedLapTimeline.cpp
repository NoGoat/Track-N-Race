#include "tnrp/MergedLapTimeline.h"

#include <cassert>
#include <cmath>

namespace {
using namespace tnrp;

constexpr int kPractice1 = 1;
constexpr int kOneShotQualifying = 9;
constexpr int kRace = 15;

TimelineFile file(std::vector<TimelineLap> laps, std::optional<int> session = std::nullopt,
                  std::optional<float> recordingEnd = std::nullopt) {
    TimelineFile out;
    out.laps = std::move(laps);
    out.session_type = session;
    out.recording_end = recordingEnd;
    return out;
}

const MergedSegment* lapSegment(const MergedLapTimelineRow& timeline, int lapNum) {
    for (const auto& segment : timeline.segments)
        if (segment.kind == "lap" && segment.lap_num == lapNum) return &segment;
    return nullptr;
}
} // namespace

int main() {
    // A recording that ends 0.1 s into lap 2 has no lap 2: A plays its lap 2
    // alone and B's last lap is 1.
    {
        const auto t = buildMergedLapTimeline(file({{1, 0, 75}, {2, 75, 150}}),
                                              file({{1, 0, 75.5f}, {2, 75.5f, 75.6f}}));
        assert(t.b_last_lap == 1);
        const auto* lap2 = lapSegment(t, 2);
        assert(lap2 && lap2->a && !lap2->b);
    }

    // Unknown sessions, or Race and Race: both lead (lap numbers union).
    for (const auto sessions : {std::pair<std::optional<int>, std::optional<int>>{std::nullopt, kRace},
                                {kRace, kRace}, {0, kPractice1}}) {
        const auto t = buildMergedLapTimeline(file({{1, 0, 80}, {2, 80, 160}}, sessions.first),
                                              file({{2, 0, 90}, {3, 90, 180}}, sessions.second));
        assert(t.lead == "both" && t.compare_only.empty());
        assert(lapSegment(t, 1) && lapSegment(t, 2) && lapSegment(t, 3));
        assert(std::abs(lapSegment(t, 2)->duration - 90.0) < 1e-6);
    }

    // Race (A) and Practice (B): only the race plays; B sits at its final frame.
    {
        const auto t = buildMergedLapTimeline(file({{1, 0, 80}, {2, 80, 160}}, kRace),
                                              file({{16, 2095, 2358}, {17, 2358, 2693}}, kPractice1, 3601.0f));
        assert(t.lead == "a" && t.compare_only == "b");
        assert(t.b_hold && *t.b_hold == 3601.0f);
        assert(t.b_last_lap == 17);
        assert(std::abs(t.total - 160.0) < 1e-6);
        for (const auto& segment : t.segments) assert(!segment.b);
        const auto pos = mergedPositionAt(t, 100.0);
        assert(pos.a.time && !pos.a.holding && std::abs(*pos.a.time - 100.0f) < 1e-4f);
        assert(pos.b.time && pos.b.holding && *pos.b.time == 3601.0f);
        assert(!mergedTimeForB(t, 2100.0f));
    }

    // Practice (A) and Race (B): the race leads although it is file B; without
    // recording bounds A's final frame is its last lap's end.
    {
        const auto t = buildMergedLapTimeline(file({{16, 2095, 2358}}, kPractice1),
                                              file({{1, 0, 80}, {2, 80, 160}}, kRace));
        assert(t.lead == "b" && t.compare_only == "a");
        assert(t.a_hold && *t.a_hold == 2358.0f);
        for (const auto& segment : t.segments) assert(!segment.a);
        const auto pos = mergedPositionAt(t, 0.0);
        assert(pos.a.time && *pos.a.time == 2358.0f && pos.a.holding);
        assert(pos.b.time && *pos.b.time == 0.0f);
        assert(!mergedTimeForA(t, 2200.0f));
        assert(mergedTimeForB(t, 120.0f));
    }

    // Neither a race: the file with more laps leads; the other plays only the
    // lap numbers the leader has.
    {
        const auto t = buildMergedLapTimeline(file({{1, 0, 90}, {2, 90, 180}}, kOneShotQualifying),
                                              file({{2, 0, 100}, {3, 100, 200}, {4, 200, 300}}, kPractice1));
        assert(t.lead == "b" && t.compare_only.empty());
        assert(!lapSegment(t, 1));
        const auto* lap2 = lapSegment(t, 2);
        assert(lap2 && lap2->a && lap2->b);
        assert(lapSegment(t, 3) && !lapSegment(t, 3)->a);
        assert(lapSegment(t, 4));
        assert(std::abs(t.total - 300.0) < 1e-6);
    }

    // Neither a race, same lap count: file A leads.
    {
        const auto t = buildMergedLapTimeline(file({{1, 0, 90}}, kPractice1), file({{5, 0, 90}}, kPractice1));
        assert(t.lead == "a");
        assert(lapSegment(t, 1) && !lapSegment(t, 5));
    }
    return 0;
}
