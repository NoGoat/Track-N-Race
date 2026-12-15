#include "tnrp/LapProgress.h"

#include <algorithm>
#include <cmath>

namespace tnrp {
namespace {

// A lap timer that drops by more than this while the car keeps moving forward
// was still showing the out-lap's time. A timing-line crossing also resets the
// lap distance, and sector-line corrections move the timer by a frame or so.
constexpr int kStaleTimerResetMs = 1000;
// A restart grid box behind the line (red flag) puts the car in the new lap
// with its timer running at a distance just short of the track length; the
// distance then wraps to zero at the line while the timer keeps counting. A
// lap-end wrap resets the timer instead.
constexpr float kLineWrapM = 500.0f;

// True when the timed lap begins at `row`, following `elapsedMs`/`distance`.
bool timedLapCut(int elapsedMs, float distance, const LapProgressPoint& row) {
    if (row.current_lap_ms + kStaleTimerResetMs < elapsedMs) return row.lap_distance_m >= distance;
    return row.lap_distance_m + kLineWrapM < distance && row.lap_distance_m < distance / 2.0f;
}

// Race Lap 1 can begin away from the timing-line origin: the grid is before
// the line, and every packet before the session clock starts may share the
// same session time and a lap timer of zero. The earliest distance recorded at
// that collapsed boundary is the origin, rather than a fabricated zero.
bool originSample(const LapProgressPoint& row, float timedStart) {
    return row.session_time >= timedStart && row.current_lap_ms == 0 && row.lap_distance_m >= 0.0f;
}

} // namespace

void LapProgressBuilder::reset(float startSessionTime, float endSessionTime) {
    start_ = startSessionTime;
    end_ = endSessionTime;
    rows_.clear();
    rebuild();
}

bool LapProgressBuilder::append(const LapProgressPoint* rows, size_t count) {
    bool changed = false;
    bool rebuildNeeded = false;
    for (size_t i = 0; i < count; ++i) {
        const auto& row = rows[i];
        if (!std::isfinite(row.session_time) || row.session_time < start_ ||
            row.session_time > end_ || !std::isfinite(row.lap_distance_m)) continue;
        rows_.push_back(row);
        if (rebuildNeeded) continue;
        if (scanned_ && timedLapCut(scanElapsedMs_, scanDistance_, row)) {
            rebuildNeeded = true;
            continue;
        }
        scanned_ = true;
        scanElapsedMs_ = row.current_lap_ms;
        scanDistance_ = row.lap_distance_m;
        if (originSample(row, timedStart_) && row.lap_distance_m < originRaw_) {
            rebuildNeeded = true;
            continue;
        }
        changed = ingest(row) || changed;
    }
    if (rebuildNeeded) {
        rebuild();
        return true;
    }
    return changed;
}

void LapProgressBuilder::rebuild() {
    ++generation_;
    first_ = 0;
    scanned_ = false;
    for (size_t i = 0; i < rows_.size(); ++i) {
        const auto& row = rows_[i];
        if (scanned_ && timedLapCut(scanElapsedMs_, scanDistance_, row)) first_ = i;
        scanned_ = true;
        scanElapsedMs_ = row.current_lap_ms;
        scanDistance_ = row.lap_distance_m;
    }
    timedStart_ = start_;
    if (first_ > 0) {
        const auto& cut = rows_[first_];
        timedStart_ = std::max(start_, cut.session_time -
            static_cast<float>(std::max(cut.current_lap_ms, 0)) / 1000.0f);
    }
    originRaw_ = std::numeric_limits<float>::infinity();
    for (size_t i = first_; i < rows_.size(); ++i)
        if (originSample(rows_[i], timedStart_)) originRaw_ = std::min(originRaw_, rows_[i].lap_distance_m);
    origin_ = std::isfinite(originRaw_) ? originRaw_ : 0.0f;

    map_.points.clear();
    LapProgressPoint origin;
    origin.session_time = timedStart_;
    origin.current_lap_ms = 0;
    origin.lap_distance_m = origin_;
    origin.sector = 0;
    map_.points.push_back(origin);
    lastTime_ = timedStart_;
    lastDistance_ = origin_;
    for (size_t i = first_; i < rows_.size(); ++i) ingest(rows_[i]);
    map_.maxSessionTime = lastTime_;
    map_.maxDistance = lastDistance_;
}

bool LapProgressBuilder::ingest(const LapProgressPoint& row) {
    const float time = row.session_time;
    const float distance = row.lap_distance_m;
    if (time < lastTime_ || distance < lastDistance_ || row.current_lap_ms < 0) return false;
    // The origin stands for every row at the exact lap-start time; adding them
    // again would duplicate its X coordinate.
    if (time == timedStart_) return false;
    if (map_.points.size() == 1) {
        if (distance == origin_) return false;
        map_.points.push_back(row);
    } else if (distance == lastDistance_) {
        // Distance -> elapsed time is defined by the first arrival at a
        // distance; recorded rows can repeat a distance while time advances.
        return false;
    } else if (time == lastTime_) {
        map_.points.back() = row;
    } else {
        map_.points.push_back(row);
    }
    lastTime_ = time;
    lastDistance_ = distance;
    map_.maxSessionTime = lastTime_;
    map_.maxDistance = lastDistance_;
    return true;
}

LapProgressMap buildLapProgressMap(const std::vector<LapProgressPoint>& rows,
                                   float startSessionTime, float endSessionTime) {
    LapProgressBuilder builder;
    builder.reset(startSessionTime, endSessionTime);
    builder.append(rows.data(), rows.size());
    return builder.map();
}

LapProgressMapRow lapProgressMapRow(const LapProgressMap& map) {
    LapProgressMapRow row;
    if (!map.usable()) return row;
    row.t.reserve(map.points.size());
    row.elapsedMs.reserve(map.points.size());
    row.distance.reserve(map.points.size());
    for (const auto& point : map.points) {
        row.t.push_back(point.session_time);
        row.elapsedMs.push_back(point.current_lap_ms);
        row.distance.push_back(point.lap_distance_m);
    }
    return row;
}

std::string writeLapDataJson(PlaybackLapDataRow& lap) {
    const auto map = buildLapProgressMap(lap.lapProgress, lap.startSessionTime, lap.endSessionTime);
    if (map.usable()) lap.progressMap = lapProgressMapRow(map);
    else lap.progressMap.reset();
    return writeJson(lap);
}

} // namespace tnrp
