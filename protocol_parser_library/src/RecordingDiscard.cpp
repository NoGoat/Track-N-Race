#include "tnrp/RecordingDiscard.h"

#include "tnrd/TNRD_V6.h"

#include <cstdint>
#include <limits>

namespace tnrp {
namespace {

// The phase is not checked: the formation lap itself never counts as completed,
// and a recording that missed the end of it files the race laps under it too.
bool hasCompleteLap(const detail::TnrdV6Archive& archive) {
    for (const auto& driver : archive.driverHeaders())
        for (const auto& lap : archive.driverLapSummaries(driver.vehicleIndex))
            if (lap.isCompleted) return true;
    return false;
}

// Session time held, over every driver. The formation lap runs on a clock of
// its own, so each phase is measured separately.
double recordedSeconds(const detail::TnrdV6Archive& archive) {
    double total = 0.0;
    for (const auto phase : {detail::V6Phase::Race, detail::V6Phase::Formation}) {
        float first = std::numeric_limits<float>::infinity();
        float last = -std::numeric_limits<float>::infinity();
        for (const auto& chunk : archive.v6Chunks()) {
            if (chunk.phase != phase) continue;
            first = std::min(first, chunk.firstTime);
            last = std::max(last, chunk.lastTime);
        }
        if (last > first) total += static_cast<double>(last) - first;
    }
    return total;
}

} // namespace

bool shouldDiscardRecording(const std::string& path, const RecordingDiscard& discard) {
    if (discard.rule == RecordingDiscardRule::Never) return false;
    try {
        detail::TnrdV6Archive archive;
        HeaderRow header;
        std::string error;
        if (!archive.open(path, header, &error) || archive.wasRecovered()) return false;
        return discard.rule == RecordingDiscardRule::NoCompleteLap
            ? !hasCompleteLap(archive)
            : recordedSeconds(archive) < clampDiscardSeconds(discard.minimumSeconds);
    } catch (...) {
        return false;
    }
}

} // namespace tnrp
