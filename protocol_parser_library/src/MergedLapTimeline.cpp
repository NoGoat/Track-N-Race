#include "tnrp/MergedLapTimeline.h"

#include <algorithm>
#include <limits>
#include <map>

#include <glaze/glaze.hpp>

namespace tnrp {
namespace {

// Shorter than any real lap: the sliver a recording ends on when it stops just
// after a line crossing (a 0.1 s "L2" would otherwise hold the file's final
// frame for the whole of the other file's lap 2).
constexpr float kMinLapSeconds = 10.0f;

// A file's laps by number; a reused lap number keeps its latest attempt.
std::map<int, TimelineLap> lapsByNumber(const TimelineFile& file) {
    std::map<int, TimelineLap> out;
    for (const auto& lap : file.laps)
        if (lap.lap_num >= 1 && lap.end - lap.start >= kMinLapSeconds) out[lap.lap_num] = lap;
    return out;
}

double spanLength(const std::optional<MergedSpan>& span) {
    return span ? static_cast<double>(span->end - span->start) : 0.0;
}

enum class Lead { Both, A, B };

struct Plan {
    Lead lead = Lead::Both;
    bool otherCompareOnly = false;  // the file that does not lead never plays
};

// Who leads, from the two sessions (MergedLapTimeline.h); both while either
// session is unknown.
Plan planFor(const TimelineFile& a, const TimelineFile& b, size_t aLapCount, size_t bLapCount) {
    const int sessionA = a.session_type.value_or(0);
    const int sessionB = b.session_type.value_or(0);
    if (sessionA <= 0 || sessionB <= 0) return {};
    const bool raceA = isRaceSession(sessionA);
    const bool raceB = isRaceSession(sessionB);
    if (raceA && raceB) return {};
    if (raceA != raceB) return {raceA ? Lead::A : Lead::B, true};
    return {bLapCount > aLapCount ? Lead::B : Lead::A, false};
}

// A file's final frame: the end of its recording, or of its last lap.
std::optional<float> finalFrame(const TimelineFile& file) {
    std::optional<float> out = file.recording_end;
    for (const auto& lap : file.laps)
        if (!out || lap.end > *out) out = lap.end;
    return out;
}

// The follower's laps that play: only the numbers the leader has.
void keepLeadersLaps(std::map<int, TimelineLap>& follower, const std::map<int, TimelineLap>& leader) {
    for (auto it = follower.begin(); it != follower.end();)
        it = leader.contains(it->first) ? std::next(it) : follower.erase(it);
}

} // namespace

bool isRaceSession(int sessionType) {
    return sessionType >= 15 && sessionType <= 17;
}

MergedLapTimelineRow buildMergedLapTimeline(const TimelineFile& a, const TimelineFile& b, bool aDrives) {
    MergedLapTimelineRow out;
    auto aLaps = lapsByNumber(a);
    auto bLaps = lapsByNumber(b);
    if (aLaps.empty() && bLaps.empty()) return out;
    out.a_last_lap = aLaps.empty() ? 0 : aLaps.rbegin()->first;
    out.b_last_lap = bLaps.empty() ? 0 : bLaps.rbegin()->first;

    Plan plan = planFor(a, b, aLaps.size(), bLaps.size());
    const bool paceOfA = aDrives && !plan.otherCompareOnly;
    if (paceOfA) plan.lead = Lead::A;
    if (plan.lead == Lead::A) {
        out.lead = "a";
        if (plan.otherCompareOnly) {
            out.compare_only = "b";
            out.b_hold = finalFrame(b);
            bLaps.clear();
        } else {
            keepLeadersLaps(bLaps, aLaps);
        }
    } else if (plan.lead == Lead::B) {
        out.lead = "b";
        if (plan.otherCompareOnly) {
            out.compare_only = "a";
            out.a_hold = finalFrame(a);
            aLaps.clear();
        } else {
            keepLeadersLaps(aLaps, bLaps);
        }
    }
    if (aLaps.empty() && bLaps.empty()) return out;

    double cursor = 0.0;
    const auto push = [&](std::string kind, int lapNum, std::optional<MergedSpan> spanA, std::optional<MergedSpan> spanB) {
        const double duration = paceOfA ? spanLength(spanA)
                                        : std::max(spanLength(spanA), spanLength(spanB));
        if (duration <= 0.0) return;
        out.segments.push_back({std::move(kind), lapNum, cursor, duration, spanA, spanB});
        cursor += duration;
    };

    // Every lap number either file plays, in order; a number both lack is skipped.
    const int first = std::min(aLaps.empty() ? std::numeric_limits<int>::max() : aLaps.begin()->first,
                               bLaps.empty() ? std::numeric_limits<int>::max() : bLaps.begin()->first);
    const int last = std::max(aLaps.empty() ? 0 : aLaps.rbegin()->first,
                              bLaps.empty() ? 0 : bLaps.rbegin()->first);
    const bool led = plan.lead != Lead::Both;

    // Before lap 1: the grid and formation lap, as far as each recording reaches.
    // With one file leading, a follower whose first lap is a later one has no
    // stretch here (it would cover the leader's opening laps).
    const auto preSpan = [first, led](const TimelineFile& file, const std::map<int, TimelineLap>& laps) -> std::optional<MergedSpan> {
        if (laps.empty() || (led && laps.begin()->first != first)) return std::nullopt;
        const float firstStart = laps.begin()->second.start;
        if (!file.recording_start || *file.recording_start >= firstStart) return std::nullopt;
        return MergedSpan{*file.recording_start, firstStart};
    };
    push("pre", 0, preSpan(a, aLaps), preSpan(b, bLaps));

    for (int lap = first; lap <= last; ++lap) {
        const auto spanOf = [lap](const std::map<int, TimelineLap>& laps) -> std::optional<MergedSpan> {
            const auto it = laps.find(lap);
            if (it == laps.end()) return std::nullopt;
            return MergedSpan{it->second.start, it->second.end};
        };
        push("lap", lap, spanOf(aLaps), spanOf(bLaps));
    }

    // After the last lap: only a file whose race ran to the final lap number
    // continues; the other has already finished or retired and holds.
    const auto postSpan = [last](const TimelineFile& file, const std::map<int, TimelineLap>& laps) -> std::optional<MergedSpan> {
        if (laps.empty() || laps.rbegin()->first != last) return std::nullopt;
        const float lastEnd = laps.rbegin()->second.end;
        if (!file.recording_end || *file.recording_end <= lastEnd) return std::nullopt;
        return MergedSpan{lastEnd, *file.recording_end};
    };
    push("post", 0, postSpan(a, aLaps), postSpan(b, bLaps));

    out.total = cursor;
    return out;
}

// External linkage: glaze's reflection declares a variable template per type
// it reads, which MSVC rejects for a type in an anonymous namespace (C7631).
namespace detail {
struct MergedLapTimelineInput {
    TimelineFile a;
    TimelineFile b;
    bool a_drives{};
};
} // namespace detail
using detail::MergedLapTimelineInput;

std::optional<MergedLapTimelineRow> mergedLapTimelineFromInput(const std::string& inputJson) {
    MergedLapTimelineInput input;
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(input, inputJson)) return std::nullopt;
    MergedLapTimelineRow row = buildMergedLapTimeline(input.a, input.b, input.a_drives);
    if (row.segments.empty()) return std::nullopt;
    return row;
}

namespace {
MergedFilePosition filePosition(const MergedLapTimelineRow& timeline, size_t index, double offset,
                                std::optional<MergedSpan> MergedSegment::*pick) {
    if (const auto& span = timeline.segments[index].*pick) {
        const double length = span->end - span->start;
        if (offset <= length) return {static_cast<float>(span->start + offset), false};
        return {span->end, true};
    }
    for (size_t i = index; i-- > 0;)
        if (const auto& earlier = timeline.segments[i].*pick) return {earlier->end, true};
    return {std::nullopt, true};
}
} // namespace

MergedPosition mergedPositionAt(const MergedLapTimelineRow& timeline, double time) {
    MergedPosition out;
    if (timeline.segments.empty()) return out;
    out.time = std::clamp(time, 0.0, timeline.total);
    // The last segment starting at or before the time.
    size_t lo = 0, hi = timeline.segments.size() - 1;
    while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        if (timeline.segments[mid].start <= out.time) lo = mid;
        else hi = mid - 1;
    }
    out.segment = lo;
    out.offset = std::max(0.0, out.time - timeline.segments[lo].start);
    out.a = timeline.compare_only == "a" ? MergedFilePosition{timeline.a_hold, true}
                                         : filePosition(timeline, lo, out.offset, &MergedSegment::a);
    out.b = timeline.compare_only == "b" ? MergedFilePosition{timeline.b_hold, true}
                                         : filePosition(timeline, lo, out.offset, &MergedSegment::b);
    return out;
}

namespace {
// The merged time while one file plays (does not hold) at its session time.
std::optional<double> mergedTimeFor(const MergedLapTimelineRow& timeline,
                                    std::optional<MergedSpan> MergedSegment::*pick, float time) {
    const auto& segments = timeline.segments;
    std::optional<size_t> found;
    for (size_t i = 0; i < segments.size() && !found; ++i) {
        const auto& span = segments[i].*pick;
        if (span && time >= span->start && time < span->end) found = i;
    }
    // Exactly on (or past) the final line: the last segment the file plays in.
    for (size_t i = segments.size(); i-- > 0 && !found;) {
        const auto& span = segments[i].*pick;
        if (span && time >= span->end) found = i;
    }
    if (!found) return std::nullopt;
    const auto& segment = segments[*found];
    const auto& span = *(segment.*pick);
    // A span cut at the other file's line ends with its segment.
    const double length = std::min(static_cast<double>(span.end - span.start), segment.duration);
    return segment.start + std::clamp(static_cast<double>(time - span.start), 0.0, length);
}
} // namespace

std::optional<double> mergedTimeForA(const MergedLapTimelineRow& timeline, float aTime) {
    return mergedTimeFor(timeline, &MergedSegment::a, aTime);
}

std::optional<double> mergedTimeForB(const MergedLapTimelineRow& timeline, float bTime) {
    return mergedTimeFor(timeline, &MergedSegment::b, bTime);
}

std::string mergedLapTimelineJson(const std::string& inputJson) {
    MergedLapTimelineInput input;
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(input, inputJson)) return {};
    std::string out;
    (void)glz::write_json(buildMergedLapTimeline(input.a, input.b, input.a_drives), out);
    return out;
}

} // namespace tnrp
