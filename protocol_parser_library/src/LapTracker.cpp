#include "tnrp/LapTracker.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace tnrp {

namespace {

constexpr float kStartCorrectionSeconds = 0.5f;
constexpr int kFromStartMs = 1000;
constexpr float kStintAgeJumpSeconds = 30.0f;

bool timedSession(int sessionType) { return sessionType >= 1 && sessionType <= 14; }

float lapStartOf(const LapRow& row) {
    return row.session_time - static_cast<float>(std::max(row.current_lap_ms, 0)) / 1000.0f;
}

void appendNumber(std::string& out, double value) {
    if (!std::isfinite(value)) {
        out += "null";
        return;
    }
    char buf[32];
    const int n = std::snprintf(buf, sizeof buf, "%.9g", value);
    out.append(buf, static_cast<size_t>(n));
}

template <class T>
void appendOptional(std::string& out, const std::optional<T>& value) {
    if (value) appendNumber(out, static_cast<double>(*value));
    else out += "null";
}

// Linear interpolation along rising `xs`; empty outside the curve.
std::optional<float> interpolate(const std::vector<float>& xs, const std::vector<float>& ys, float x) {
    if (xs.size() < 2 || !(x >= xs.front()) || x > xs.back()) return std::nullopt;
    const auto hi = std::lower_bound(xs.begin(), xs.end(), x);
    if (hi == xs.begin()) return ys.front();
    const size_t i = static_cast<size_t>(hi - xs.begin());
    const float x0 = xs[i - 1], x1 = xs[i];
    const float t = x1 > x0 ? (x - x0) / (x1 - x0) : 0.0f;
    return ys[i - 1] + (ys[i] - ys[i - 1]) * t;
}

}  // namespace

void LapTracker::reset() {
    laps_.clear();
    sessionType_ = 0;
    trackLength_ = 0.0f;
    running_ = false;
    fastest_ = -1;
    latestTime_ = -1.0f;
    sectorEnds_ = {};
    lastTyres_.reset();
    stintStarts_.clear();
    fuelPeaks_.clear();
    delta_.reset();
}

void LapTracker::setSessionType(int sessionType) { sessionType_ = sessionType; }

void LapTracker::setTrackLength(float metres) {
    trackLength_ = std::isfinite(metres) && metres > 0.0f ? metres : 0.0f;
}

LapTracker::Lap* LapTracker::current() { return running_ ? &laps_.back() : nullptr; }
const LapTracker::Lap* LapTracker::current() const { return running_ ? &laps_.back() : nullptr; }

const TrackedLap* LapTracker::currentLap() const {
    const Lap* lap = current();
    return lap ? &lap->info : nullptr;
}

std::vector<TrackedLap> LapTracker::laps() const {
    std::vector<TrackedLap> out;
    out.reserve(laps_.size());
    for (const Lap& lap : laps_) out.push_back(lap.info);
    return out;
}

const TrackedLap* LapTracker::fastestLap() const {
    return fastest_ >= 0 ? &laps_[static_cast<size_t>(fastest_)].info : nullptr;
}

std::optional<float> LapTracker::sectorEnd(int index) const {
    return index == 1 || index == 2 ? sectorEnds_[static_cast<size_t>(index - 1)] : std::nullopt;
}

std::optional<float> LapTracker::stintStart() const {
    if (stintStarts_.empty()) return std::nullopt;
    return stintStarts_.back();
}

std::optional<double> LapTracker::fuelUpperLimit() const {
    if (fuelPeaks_.empty()) return std::nullopt;
    return fuelPeaks_.back().second + 1.0;
}

void LapTracker::beginLap(const LapRow& row, float start) {
    Lap lap;
    lap.info.lapNum = row.lap_num;
    lap.info.startSessionTime = start;
    lap.info.fromStart = row.current_lap_ms >= 0 && row.current_lap_ms < kFromStartMs;
    laps_.push_back(std::move(lap));
    running_ = true;
}

void LapTracker::finishLap(Lap& lap, int lapTimeMs, float end) {
    lap.info.endSessionTime = std::max(end, lap.info.startSessionTime);
    lap.info.lapTimeMs = std::max(lapTimeMs, 0);
    running_ = false;
    recomputeFastest();
}

void LapTracker::recomputeFastest() {
    fastest_ = -1;
    for (size_t i = 0; i < laps_.size(); ++i) {
        const TrackedLap& lap = laps_[i].info;
        if (lap.endSessionTime < 0.0f || !lap.valid || lap.lapTimeMs <= 0) continue;
        if (fastest_ < 0 || lap.lapTimeMs < laps_[static_cast<size_t>(fastest_)].info.lapTimeMs)
            fastest_ = static_cast<int>(i);
    }
}

bool LapTracker::onLap(const LapRow& row) {
    if (!std::isfinite(row.session_time) || row.lap_num <= 0) return false;
    latestTime_ = std::max(latestTime_, row.session_time);
    bool changed = false;

    Lap* lap = current();
    // An older snapshot arriving late.
    if (lap && row.lap_num < lap->info.lapNum) return false;

    // Finish the completed lap before the flying-lap rule looks at this row:
    // the row that completes a flying lap already reports the in-lap.
    if (lap && row.lap_num > lap->info.lapNum) {
        const int lapTime = row.lap_num == lap->info.lapNum + 1 ? row.last_lap_ms : 0;
        finishLap(*lap, lapTime, lapStartOf(row));
        lap = nullptr;
        changed = true;
    }

    const bool knownStatus = row.driver_status >= 0;
    if (timedSession(sessionType_) && knownStatus && row.driver_status != 1) {
        if (lap) {
            laps_.pop_back();
            running_ = false;
            recomputeFastest();
            changed = true;
        }
        delta_.reset();
        return changed;
    }

    if (!lap) {
        beginLap(row, lapStartOf(row));
        lap = current();
        changed = true;
    } else if (const float start = lapStartOf(row);
               std::fabs(start - lap->info.startSessionTime) > kStartCorrectionSeconds) {
        // The first row of a lap can still carry the previous lap's timer.
        if (laps_.size() >= 2) {
            TrackedLap& before = laps_[laps_.size() - 2].info;
            if (before.lapNum == lap->info.lapNum - 1 && before.endSessionTime >= 0.0f)
                before.endSessionTime = std::max(start, before.startSessionTime);
        }
        lap->info.startSessionTime = start;
        if (row.current_lap_ms >= 0 && row.current_lap_ms < kFromStartMs) lap->info.fromStart = true;
        const auto stale = std::lower_bound(lap->elapsedMs.begin(), lap->elapsedMs.end(),
                                            static_cast<float>(row.current_lap_ms));
        lap->distance.resize(static_cast<size_t>(stale - lap->elapsedMs.begin()));
        lap->elapsedMs.erase(stale, lap->elapsedMs.end());
        changed = true;
    }

    if (row.lap_invalid && lap->info.valid) {
        lap->invalidSince = row.session_time;
        lap->info.valid = false;
        changed = true;
    }
    // Keep only split changes so a flashback can restore earlier timings.
    const int s1 = row.s1_ms > 0 ? row.s1_ms : lap->s1Ms;
    const int s2 = row.s2_ms > 0 ? row.s2_ms : lap->s2Ms;
    if (s1 != lap->s1Ms || s2 != lap->s2Ms) {
        lap->s1Ms = s1;
        lap->s2Ms = s2;
        lap->splits.push_back({row.session_time, s1, s2});
    }

    const float elapsed = static_cast<float>(row.current_lap_ms);
    const float distance = row.lap_distance_m;
    if (row.current_lap_ms >= 0 && std::isfinite(distance) && distance >= 0.0f &&
        (lap->elapsedMs.empty() ||
         (elapsed > lap->elapsedMs.back() && distance > lap->distance.back()))) {
        lap->elapsedMs.push_back(elapsed);
        lap->distance.push_back(distance);
    }

    learnSectorEnds(*lap, row, changed);
    updateDelta(*lap, row);
    return changed;
}

void LapTracker::learnSectorEnds(Lap& lap, const LapRow& row, bool& changed) {
    if (row.sector == 0 && std::isfinite(row.lap_distance_m) && row.lap_distance_m >= 0.0f)
        lap.sawSectorOne = true;
    if (!lap.sawSectorOne) return;
    if (!sectorEnds_[0] && row.sector >= 1) {
        const float at = static_cast<float>(row.s1_ms > 0 ? row.s1_ms : row.current_lap_ms);
        if (const auto d = distanceAt(lap, at)) {
            sectorEnds_[0] = *d;
            changed = true;
        }
    }
    if (sectorEnds_[0] && !sectorEnds_[1] && row.sector >= 2 && lap.s1Ms > 0) {
        const float at = static_cast<float>(row.s2_ms > 0 ? lap.s1Ms + row.s2_ms : row.current_lap_ms);
        if (const auto d = distanceAt(lap, at); d && *d > *sectorEnds_[0]) {
            sectorEnds_[1] = *d;
            changed = true;
        }
    }
}

std::optional<float> LapTracker::distanceAt(const Lap& lap, float elapsedMs) const {
    if (lap.elapsedMs.empty()) return std::nullopt;
    if (elapsedMs >= lap.elapsedMs.back()) return lap.distance.back();
    return interpolate(lap.elapsedMs, lap.distance, elapsedMs);
}

std::optional<float> LapTracker::elapsedAt(const Lap& lap, float distance) const {
    if (lap.distance.size() < 2) return std::nullopt;
    if (trackLength_ > lap.distance.back() && distance > lap.distance.back() &&
        lap.info.lapTimeMs > lap.elapsedMs.back()) {
        if (distance > trackLength_) return std::nullopt;
        const float d0 = lap.distance.back(), e0 = lap.elapsedMs.back();
        const float t = (distance - d0) / (trackLength_ - d0);
        return e0 + (static_cast<float>(lap.info.lapTimeMs) - e0) * t;
    }
    return interpolate(lap.distance, lap.elapsedMs, distance);
}

void LapTracker::updateDelta(const Lap& lap, const LapRow& row) {
    delta_.reset();
    if (fastest_ < 0 || row.current_lap_ms < 0 || !std::isfinite(row.lap_distance_m)) return;
    const Lap& ref = laps_[static_cast<size_t>(fastest_)];
    const auto refElapsed = elapsedAt(ref, row.lap_distance_m);
    if (!refElapsed) return;

    Delta d;
    d.referenceLap = ref.info.lapNum;
    d.lapSeconds = (static_cast<double>(row.current_lap_ms) - *refElapsed) / 1000.0;
    const std::optional<double> s1 =
        lap.s1Ms > 0 && ref.s1Ms > 0 ? std::optional<double>((lap.s1Ms - ref.s1Ms) / 1000.0) : std::nullopt;
    const std::optional<double> s2 =
        lap.s2Ms > 0 && ref.s2Ms > 0 ? std::optional<double>((lap.s2Ms - ref.s2Ms) / 1000.0) : std::nullopt;
    switch (row.sector) {
        case 0:
            d.sectorSeconds[0] = d.lapSeconds;
            break;
        case 1:
            d.sectorSeconds[0] = s1;
            if (s1) d.sectorSeconds[1] = d.lapSeconds - *s1;
            break;
        case 2:
            d.sectorSeconds[0] = s1;
            d.sectorSeconds[1] = s2;
            if (s1 && s2) d.sectorSeconds[2] = d.lapSeconds - *s1 - *s2;
            break;
        default:
            break;
    }
    delta_ = d;
}

bool LapTracker::onStatus(float sessionTime, std::optional<int> tyreCompound,
                          std::optional<int> visualCompound, std::optional<int> tyreAgeLaps,
                          std::optional<double> fuelKg) {
    if (!std::isfinite(sessionTime)) return false;
    latestTime_ = std::max(latestTime_, sessionTime);
    bool changed = false;

    if (tyreCompound && visualCompound && tyreAgeLaps && *tyreAgeLaps >= 0) {
        const TyreSample now{sessionTime, *tyreCompound, *visualCompound, *tyreAgeLaps};
        bool newStint = false;
        if (!lastTyres_) {
            newStint = stintStarts_.empty();
        } else {
            const TyreSample& was = *lastTyres_;
            const bool compoundChange = now.compound > 0 && was.compound > 0 &&
                                        (now.compound != was.compound || now.visual != was.visual);
            const bool ageFell = now.age < was.age;
            const bool ageJumped = now.age > was.age + 1 && now.time - was.time <= kStintAgeJumpSeconds;
            newStint = compoundChange || ageFell || ageJumped;
        }
        if (newStint) {
            stintStarts_.push_back(sessionTime);
            changed = true;
        }
        lastTyres_ = now;
    }

    if (fuelKg && std::isfinite(*fuelKg) && *fuelKg >= 0.0 &&
        (fuelPeaks_.empty() || *fuelKg > fuelPeaks_.back().second)) {
        fuelPeaks_.emplace_back(sessionTime, *fuelKg);
        changed = true;
    }
    return changed;
}

bool LapTracker::rewind(float target) {
    if (!std::isfinite(target)) return false;

    while (!laps_.empty() && laps_.back().info.startSessionTime > target) laps_.pop_back();
    running_ = false;
    if (!laps_.empty()) {
        Lap& last = laps_.back();
        if (last.info.endSessionTime < 0.0f || last.info.endSessionTime > target) {
            last.info.endSessionTime = -1.0f;
            last.info.lapTimeMs = 0;
            if (last.invalidSince && *last.invalidSince > target) {
                last.invalidSince.reset();
                last.info.valid = true;
            }
            while (!last.splits.empty() && last.splits.back().time > target)
                last.splits.pop_back();
            last.s1Ms = last.splits.empty() ? 0 : last.splits.back().s1Ms;
            last.s2Ms = last.splits.empty() ? 0 : last.splits.back().s2Ms;
            const float keepMs = (target - last.info.startSessionTime) * 1000.0f;
            const auto cut = std::upper_bound(last.elapsedMs.begin(), last.elapsedMs.end(), keepMs);
            const auto kept = cut - last.elapsedMs.begin();
            last.elapsedMs.erase(cut, last.elapsedMs.end());
            last.distance.erase(last.distance.begin() + kept, last.distance.end());
            running_ = true;
        }
    }
    recomputeFastest();

    stintStarts_.erase(std::upper_bound(stintStarts_.begin(), stintStarts_.end(), target),
                       stintStarts_.end());
    lastTyres_.reset();
    fuelPeaks_.erase(std::upper_bound(fuelPeaks_.begin(), fuelPeaks_.end(), target,
                                      [](float t, const auto& peak) { return t < peak.first; }),
                     fuelPeaks_.end());
    delta_.reset();
    latestTime_ = target;
    return true;
}

std::string LapTracker::stateJson(float sessionTime) const {
    std::string out;
    out.reserve(256 + laps_.size() * 96);
    out += "{\"type\":\"lap_state\",\"session_time\":";
    appendNumber(out, sessionTime);
    const Lap* lap = current();
    out += ",\"tracking\":";
    out += lap ? "true" : "false";
    out += ",\"lap_num\":";
    if (lap) appendNumber(out, lap->info.lapNum);
    else out += "null";
    out += ",\"lap_start\":";
    if (lap) appendNumber(out, lap->info.startSessionTime);
    else out += "null";
    out += ",\"laps\":[";
    for (size_t i = 0; i < laps_.size(); ++i) {
        const TrackedLap& l = laps_[i].info;
        if (i) out += ',';
        out += "{\"lap\":";
        appendNumber(out, l.lapNum);
        out += ",\"start\":";
        appendNumber(out, l.startSessionTime);
        out += ",\"end\":";
        if (l.endSessionTime >= 0.0f) appendNumber(out, l.endSessionTime);
        else out += "null";
        out += ",\"time_ms\":";
        if (l.lapTimeMs > 0) appendNumber(out, l.lapTimeMs);
        else out += "null";
        out += ",\"valid\":";
        out += l.valid ? "true" : "false";
        out += ",\"from_start\":";
        out += l.fromStart ? "true" : "false";
        out += '}';
    }
    out += "],\"fastest_lap\":";
    if (const TrackedLap* f = fastestLap()) {
        appendNumber(out, f->lapNum);
        out += ",\"fastest_ms\":";
        appendNumber(out, f->lapTimeMs);
    } else {
        out += "null,\"fastest_ms\":null";
    }
    out += ",\"sector_ends\":[";
    appendOptional(out, sectorEnds_[0]);
    out += ',';
    appendOptional(out, sectorEnds_[1]);
    out += "],\"stint_start\":";
    appendOptional(out, stintStart());
    out += ",\"fuel_upper_limit\":";
    appendOptional(out, fuelUpperLimit());
    out += '}';
    return out;
}

std::string LapTracker::deltaJson(float sessionTime) const {
    std::string out = "{\"type\":\"live_delta\",\"session_time\":";
    appendNumber(out, sessionTime);
    if (!delta_) {
        out += ",\"available\":false}";
        return out;
    }
    out += ",\"available\":true,\"lap_num\":";
    if (const Lap* lap = current()) appendNumber(out, lap->info.lapNum);
    else out += "null";
    out += ",\"reference_lap\":";
    appendNumber(out, delta_->referenceLap);
    out += ",\"delta_s\":";
    appendNumber(out, delta_->lapSeconds);
    out += ",\"sectors_s\":[";
    for (size_t i = 0; i < delta_->sectorSeconds.size(); ++i) {
        if (i) out += ',';
        appendOptional(out, delta_->sectorSeconds[i]);
    }
    out += "]}";
    return out;
}

}  // namespace tnrp
