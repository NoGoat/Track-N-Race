#include "SessionModel.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <QSettings>
#include <QSet>

namespace {
constexpr uint32_t rowBit(uint8_t type) { return 1u << type; }
constexpr qsizetype kTrimChunk = 4096;
constexpr qsizetype kMaxRows = 750000;

struct RetentionEstimate {
    quint64 bytes = 0;
    quint64 samples = 0;
    quint64 laps = 0;
    quint64 sharedBytes = 0;   // implicitly shared storage already counted elsewhere
    // Storage already counted by this snapshot. QVector copies share one
    // allocation, so a vector held by two owners is counted once.
    QSet<const void*>* seen = nullptr;
};

template <typename T>
void addVectorRetention(const QVector<T>& values, RetentionEstimate& estimate) {
    const quint64 bytes = static_cast<quint64>(values.capacity()) * sizeof(T);
    estimate.samples += static_cast<quint64>(values.size());
    if (estimate.seen && values.capacity() > 0) {
        const void* storage = values.constData();
        if (estimate.seen->contains(storage)) { estimate.sharedBytes += bytes; return; }
        estimate.seen->insert(storage);
    }
    estimate.bytes += bytes;
}

QJsonObject retentionJson(const RetentionEstimate& estimate) {
    QJsonObject json;
    json["bytes"] = static_cast<double>(estimate.bytes);
    json["samples"] = static_cast<double>(estimate.samples);
    json["laps"] = static_cast<double>(estimate.laps);
    json["shared_bytes"] = static_cast<double>(estimate.sharedBytes);
    return json;
}

void addLapRetention(const LapBlock& lap, RetentionEstimate& estimate) {
    if (lap.lapNum > 0 || !lap.tel.isEmpty() || !lap.sts.isEmpty() ||
        !lap.tyre.isEmpty() || !lap.damage.isEmpty() || !lap.motion.isEmpty() ||
        !lap.motionEx.isEmpty() || !lap.progress.isEmpty() || !lap.positions.isEmpty())
        ++estimate.laps;
    addVectorRetention(lap.tel, estimate);
    addVectorRetention(lap.sts, estimate);
    addVectorRetention(lap.tyre, estimate);
    addVectorRetention(lap.damage, estimate);
    addVectorRetention(lap.motion, estimate);
    addVectorRetention(lap.motionEx, estimate);
    addVectorRetention(lap.progress, estimate);
    addVectorRetention(lap.positions, estimate);
}

template <typename T>
void mergeTimed(QVector<T>& target, QVector<T>&& incoming) {
    if (incoming.isEmpty()) return;
    if (target.isEmpty()) {
        target = std::move(incoming);
        if (target.size() > kMaxRows) target.remove(0, target.size() - kMaxRows);
        return;
    }

    // Playback/history producers already deliver each vector in time order.
    // The former append + stable_sort re-sorted the entire accumulated session
    // for every additive backfill. Merge the two sorted ranges linearly and let
    // the newer incoming value win at an identical timestamp.
    QVector<T> merged;
    merged.reserve(qMin<qsizetype>(kMaxRows, target.size() + incoming.size()));
    qsizetype a = 0;
    qsizetype b = 0;
    while (a < target.size() && b < incoming.size()) {
        if (target[a].t < incoming[b].t) {
            merged.push_back(std::move(target[a++]));
        } else if (incoming[b].t < target[a].t) {
            merged.push_back(std::move(incoming[b++]));
        } else {
            merged.push_back(std::move(incoming[b++]));
            ++a;
        }
    }
    while (a < target.size()) merged.push_back(std::move(target[a++]));
    while (b < incoming.size()) merged.push_back(std::move(incoming[b++]));
    target = std::move(merged);
    if (target.size() > kMaxRows) target.remove(0, target.size() - kMaxRows);
}

// Live, lap-owned history: the block a sample at time t belongs to, which is
// where the stream put it. A lap's start is back-calculated from its elapsed
// time, so it reaches a few seconds into the block before it, whose samples
// those seconds already are: where spans overlap, the earlier block wins.
// Null when no block covers t.
LapBlock* liveBlockAt(SessionData& data, float t) {
    LapBlock* best = nullptr;
    const auto consider = [&](LapBlock* block) {
        if (block && (!best || block->startSessionTime < best->startSessionTime)) best = block;
    };
    const auto byStart = [](float value, const LapBlock& block) { return value < block.startSessionTime; };
    // Blocks of one kind don't overlap beyond a lap's back-calculated start,
    // so the last two starting at or before t are the only candidates.
    const auto candidates = [&](QVector<LapBlock>& blocks, bool lastIsOpen) {
        auto end = std::upper_bound(blocks.begin(), blocks.end(), t, byStart);
        for (auto it = end - std::min<qsizetype>(2, end - blocks.begin()); it != end; ++it) {
            const bool open = lastIsOpen && it == blocks.end() - 1;
            if (open || t <= it->endSessionTime) consider(&*it);
        }
    };
    candidates(data.loose, data.looseOpen);
    candidates(data.laps, false);
    if (data.curLapNum >= 0 && t >= data.curLap.startSessionTime) consider(&data.curLap);
    return best;
}

// Merges time-ordered backfilled samples into the blocks that own their times.
// Runs of samples no block covers (missed while outside any lap) become new
// loose blocks, kept in time order.
template <typename T>
void mergeLiveHistory(SessionData& data, QVector<T>&& incoming, QVector<T> LapBlock::* member) {
    if (incoming.isEmpty()) return;
    QVector<LapBlock> orphans;
    qsizetype runStart = 0;
    LapBlock* runBlock = liveBlockAt(data, incoming.first().t);
    auto flush = [&](qsizetype end) {
        if (end <= runStart) return;
        QVector<T> run(incoming.begin() + runStart, incoming.begin() + end);
        if (runBlock) {
            mergeTimed(runBlock->*member, std::move(run));
        } else {
            LapBlock block;
            block.startSessionTime = run.first().t;
            block.endSessionTime = run.last().t;
            block.*member = std::move(run);
            orphans.push_back(std::move(block));
        }
        runStart = end;
    };
    for (qsizetype i = 1; i < incoming.size(); ++i) {
        LapBlock* block = liveBlockAt(data, incoming[i].t);
        if (block == runBlock) continue;
        flush(i);
        runBlock = block;
    }
    flush(incoming.size());
    if (orphans.isEmpty()) return;
    // The open loose block, if any, is the newest and covers everything after
    // its start, so orphans are older and sorting keeps it last.
    for (LapBlock& block : orphans) data.loose.push_back(std::move(block));
    std::stable_sort(data.loose.begin(), data.loose.end(),
        [](const LapBlock& a, const LapBlock& b) { return a.startSessionTime < b.startSessionTime; });
}
} // namespace

// ── SessionData: lap segmentation + buffering ───────────────────────────────

LapBlock& SessionData::openLoose(float t) {
    if (!looseOpen || loose.isEmpty()) {
        LapBlock block;
        block.startSessionTime = t;
        loose.push_back(std::move(block));
        looseOpen = true;
    }
    return loose.last();
}

void SessionData::closeLoose() {
    if (looseOpen && !loose.isEmpty()) loose.last().endSessionTime = latestTime;
    looseOpen = false;
}

// Live rows of one family a hair older than its newest (packets of one frame,
// scheduling jitter) are put in their place. Anything older is that family's
// own rewind.
constexpr float kReorderWindowS = 0.2f;

template <typename T>
void SessionData::eraseFrom(QVector<T> LapBlock::* member, float t) {
    const auto newer = [t](const T& sample) { return sample.t >= t; };
    ++rewindRevision;
    for (LapBlock& lap : laps) (lap.*member).removeIf(newer);
    for (LapBlock& block : loose) (block.*member).removeIf(newer);
    (curLap.*member).removeIf(newer);
}

template <typename T>
void SessionData::record(QVector<T>& buffer, QVector<T> LapBlock::* member, const T& sample) {
    if (!lapOwned) {
        buffer.push_back(sample);
        if (curLapNum >= 0) (curLap.*member).push_back(sample);
        return;
    }
    // Every reader (merges, binary searches, the lap chain) needs each family
    // in time order, as Electron's tables are (reconcileReversal): a row older
    // than the newest held one drops the family's newer rows, unless it is
    // only jitter, which is inserted in place instead.
    QVector<T>& target = curLapNum >= 0 ? curLap.*member : openLoose(sample.t).*member;
    float newest = -std::numeric_limits<float>::infinity();
    if (!target.isEmpty()) newest = target.last().t;
    else if (const SampleRange<T> held = history(member, buffer); !held.isEmpty()) newest = held.last().t;
    if (sample.t < newest) {
        if (newest - sample.t <= kReorderWindowS && !target.isEmpty() && sample.t >= target.first().t) {
            target.insert(std::upper_bound(target.begin(), target.end(), sample.t,
                [](float t, const T& held) { return t < held.t; }), sample);
            return;
        }
        eraseFrom(member, sample.t);
    }
    target.push_back(sample);
}

void SessionData::onTelemetry(float t, float speed, float rpm, float gear, float throttle, float brake, float steering) {
    latestTime = t;
    record(telBuf, &LapBlock::tel, TelSample{ t, speed, rpm, gear, throttle, brake, steering });
}

void SessionData::onStatus(float t, float ers, float fuel_kg, float ice_kw, float mguk_kw, float mguk_harvest_j, float mguh_harvest_j,
                           int tyre_compound, int visual_compound, int tyre_age_laps, float ers_deployed_j) {
    const StsSample sample{ t, ers, fuel_kg, ice_kw, mguk_kw, mguk_harvest_j, mguh_harvest_j,
                            tyre_compound, visual_compound, tyre_age_laps, ers_deployed_j };
    // Live, the engine's lap_state gives the stint start (applyLapState).
    if (lapOwned) {
        record(stsBuf, &LapBlock::sts, sample);
        return;
    }
    const SampleRange<StsSample> history = sts();
    if (!history.isEmpty()) {
        const StsSample& previous = history.last();
        const bool compoundsValid = previous.tyre_compound > 0 && tyre_compound > 0;
        const bool compoundChanged = compoundsValid &&
            (previous.tyre_compound != tyre_compound || previous.visual_compound != visual_compound);
        const bool agesValid = previous.tyre_age_laps != std::numeric_limits<int>::min() &&
                               tyre_age_laps != std::numeric_limits<int>::min();
        const int ageDelta = agesValid ? tyre_age_laps - previous.tyre_age_laps : 0;
        const bool usedSetFitted = agesValid && ageDelta > 1 && t - previous.t < 30.0f;
        if (compoundChanged || (agesValid && ageDelta < 0) || usedSetFitted)
            currentStintStartTime = t;
    } else {
        currentStintStartTime = t;
    }
    record(stsBuf, &LapBlock::sts, sample);
}

void SessionData::onDamage(float t, float wearFl, float wearFr, float wearRl, float wearRr) {
    record(damageBuf, &LapBlock::damage, DamageSample{ t, wearFl, wearFr, wearRl, wearRr });
}

void SessionData::onMotion(float t, float g_lat, float g_long) {
    record(motionBuf, &LapBlock::motion, MotionSample{ t, g_lat, g_long });
}

void SessionData::onMotionEx(float t, float front_aero, float rear_aero) {
    record(motionExBuf, &LapBlock::motionEx, MotionExSample{ t, front_aero, rear_aero });
}

void SessionData::onTyre(float t,
                         float surfFl, float surfFr, float surfRl, float surfRr,
                         float innerFl, float innerFr, float innerRl, float innerRr,
                         float brakeFl, float brakeFr, float brakeRl, float brakeRr,
                         float wearFl,  float wearFr,  float wearRl,  float wearRr) {
    // Wear belongs to the damage family (see TyreSample).
    Q_UNUSED(wearFl); Q_UNUSED(wearFr); Q_UNUSED(wearRl); Q_UNUSED(wearRr);
    const TyreSample sample{ t,
        surfFl, surfFr, surfRl, surfRr,
        innerFl, innerFr, innerRl, innerRr,
        brakeFl, brakeFr, brakeRl, brakeRr };
    record(tyreBuf, &LapBlock::tyre, sample);
}

void SessionData::onLap(int lapNum, int currentLapMs, int lastLapMs, bool invalid,
                        int driverStatus, bool timedSession, float sessionTime,
                        float lapDistanceM, int sector, int pitStatus) {
    if (sessionTime >= 0) latestTime = qMax(latestTime, sessionTime);
    const bool garageAware = timedSession && driverStatus >= 0;
    if (garageAware && driverStatus != 1) {
        // Lap-owned history keeps the abandoned lap's samples as a loose
        // block, as the session buffers keep them in playback.
        if (lapOwned && curLapNum >= 0) {
            closeLoose();
            curLap.lapNum = 0;
            curLap.progress = {};
            curLap.positions = {};
            loose.push_back(std::move(curLap));
            looseOpen = true;
        }
        curLap = LapBlock{};
        curLapNum = -1;
        lapStartTime = latestTime;
        return;
    }
    if (curLapNum < 0) {
        // First lap seen: backtrack its start from the elapsed lap time.
        closeLoose();
        curLapNum    = lapNum;
        lapStartTime = currentLapMs > 0 ? latestTime - currentLapMs / 1000.0f : latestTime;
        curLap = LapBlock{};
        curLap.lapNum = lapNum;
        curLap.startSessionTime = lapStartTime;
        curLap.invalid = invalid;
    } else if (lapNum > curLapNum) {
        finalizeCurrentLap(lastLapMs);           // lastLapMs is the just-finished lap's time
        curLapNum    = lapNum;
        lapStartTime = currentLapMs > 0 ? latestTime - currentLapMs / 1000.0f : latestTime;
        curLap = LapBlock{};
        curLap.lapNum = lapNum;
        curLap.startSessionTime = lapStartTime;
    }
    if (curLapNum >= 0) {
        // Pit-lane distances can be negative and must not distort the progress map.
        const float distance = qMax(0.0f, lapDistanceM);
        curLap.progress.push_back({ latestTime, currentLapMs, distance, sector });
        if (pitStatus == 0) trackLengthM = qMax(trackLengthM, distance);
    }
    curLap.invalid = invalid;
}

void SessionData::finalizeCurrentLap(int lastLapMs) {
    if (curLapNum < 0) return;
    curLap.endSessionTime = latestTime;
    curLap.lapTimeMs = lastLapMs;
    laps.push_back(curLap);

    // Live, the engine's lap_state names the fastest lap (applyLapState).
    if (!lapOwned && lastLapMs > 0 && !curLap.invalid && lastLapMs < fastestLapMs) {
        fastestLapMs  = lastLapMs;
        fastestLapNum = curLap.lapNum;
    }
}

void SessionData::finalizeOpenLap() {
    // Push the trailing in-progress lap (e.g. end of a recording) with no
    // authoritative lap time. Used after a playback scan so every lap is queryable.
    if (curLapNum < 0 || curLap.tel.isEmpty()) return;
    curLap.endSessionTime = latestTime;
    laps.push_back(curLap);
    curLap = LapBlock{};
    curLapNum = -1;
}

void SessionData::onSessionReset(float newTime) {
    clear();
    latestTime = newTime;
}

void SessionData::truncateAfter(float newTime) {
    // In-game flashback/rewind: the game replays from an earlier point, so drop
    // every sample newer than the rewind target and keep the earlier history —
    // mirrors the Electron buffer filter (keep session_time < incoming) instead of
    // wiping the whole session. Like Electron's truncateAt on every table, the
    // cut is by time in every block, not by which lap the samples were filed in.
    auto cutTail = [newTime](auto& buf) {
        buf.removeIf([newTime](const auto& sample) { return sample.t >= newTime; });
    };
    for (LapBlock* block : [&] {
             QVector<LapBlock*> all{ &curLap };
             for (LapBlock& lap : laps) all.push_back(&lap);
             for (LapBlock& b : loose) all.push_back(&b);
             return all;
         }()) {
        cutTail(block->tel); cutTail(block->sts); cutTail(block->motion); cutTail(block->motionEx);
        cutTail(block->tyre); cutTail(block->damage); cutTail(block->progress); cutTail(block->positions);
    }
    // The clock is back at the target: lap progress is stamped with it.
    latestTime = newTime;
    ++rewindRevision;
    cutTail(telBuf);
    cutTail(stsBuf);
    cutTail(motionBuf);
    cutTail(motionExBuf);
    cutTail(tyreBuf);
    cutTail(damageBuf);

    // Electron rebuilds its current lap from the last surviving lap boundary.
    // Keep the matching Qt lap as the in-progress lap too; throwing curLap away
    // made every lap-relative chart empty until a whole new lap was completed.
    int activeCompleted = -1;
    for (int i = 0; i < laps.size(); ++i) {
        const LapBlock& lap = laps[i];
        if (lap.startSessionTime <= newTime && newTime <= lap.endSessionTime)
            activeCompleted = i;
    }
    const bool activeIsCurrent = curLapNum >= 0 && curLap.startSessionTime <= newTime;
    LapBlock activeLap;
    bool haveActiveLap = false;
    if (activeIsCurrent) {
        activeLap = std::move(curLap);
        haveActiveLap = true;
        while (!laps.isEmpty() && laps.last().startSessionTime >= activeLap.startSessionTime)
            laps.removeLast();
    } else if (activeCompleted >= 0) {
        activeLap = std::move(laps[activeCompleted]);
        haveActiveLap = true;
        laps.resize(activeCompleted);
    } else {
        // The target is outside a known lap (for example, before the first lap
        // packet or while in the garage). Only completed laps wholly before it
        // remain valid.
        while (!laps.isEmpty() && laps.last().endSessionTime >= newTime)
            laps.removeLast();
    }

    if (haveActiveLap) {
        cutTail(activeLap.tel);
        cutTail(activeLap.sts);
        cutTail(activeLap.motion);
        cutTail(activeLap.motionEx);
        cutTail(activeLap.tyre);
        cutTail(activeLap.damage);
        cutTail(activeLap.progress);
        cutTail(activeLap.positions);
        activeLap.endSessionTime = 0.0f;
        activeLap.lapTimeMs = 0;
        curLapNum = activeLap.lapNum;
        lapStartTime = activeLap.startSessionTime;
        curLap = std::move(activeLap);
    } else {
        curLap = LapBlock{};
        curLapNum = -1;
        lapStartTime = newTime;
    }

    // Loose blocks are time-ordered: drop those that start after the target and
    // cut the one that straddles it. New loose samples start a new block.
    while (!loose.isEmpty() && loose.last().startSessionTime >= newTime)
        loose.removeLast();
    if (!loose.isEmpty()) {
        LapBlock& block = loose.last();
        cutTail(block.tel);
        cutTail(block.sts);
        cutTail(block.motion);
        cutTail(block.motionEx);
        cutTail(block.tyre);
        cutTail(block.damage);
    }
    looseOpen = false;
    // The fastest lap and stint start after the rewind come with the
    // engine's next lap_state (applyLapState).
    latestTime = newTime;
}

void SessionData::clear() {
    // Assign empty vectors: Qt 6's clear() keeps the allocation, which would
    // hold the previous session's peak size for the rest of the run.
    telBuf = {};
    stsBuf = {};
    motionBuf = {};
    motionExBuf = {};
    tyreBuf = {};
    damageBuf = {};
    loose = {};
    looseOpen = false;
    laps = {};
    curLap = LapBlock{};
    curLapNum = -1;
    lapStartTime = 0;
    fastestLapNum = -1;
    fastestLapMs = INT_MAX;
    latestTime = 0;
    trackLengthM = 0;
    currentStintStartTime = 0;
    fuelUpperLimit = -1;
    sessionSectorSplits.clear();
}

void SessionData::trim() {
    if (!trimBuffers) return;
    // Match Electron's source-buffer retention exactly: keep the complete
    // session until 750,000 rows plus one slack chunk, then compact back to the
    // hard cap. The former 600-second cutoff silently discarded early All Laps
    // history even though Electron deliberately retains it.
    auto prune = [](auto& rows) {
        if (rows.size() > kMaxRows + kTrimChunk)
            rows.remove(0, rows.size() - kMaxRows);
    };
    prune(telBuf);
    prune(stsBuf);
    prune(motionBuf);
    prune(motionExBuf);
    prune(tyreBuf);
    prune(damageBuf);
}

void SessionData::finishIngestBatch() { trim(); }

const LapBlock* SessionData::lapByNum(int n) const {
    for (const LapBlock& l : laps) if (l.lapNum == n) return &l;
    if (curLapNum == n) return &curLap;
    return nullptr;
}

LapBlock* SessionData::lapByNum(int n) {
    for (LapBlock& l : laps) if (l.lapNum == n) return &l;
    if (curLapNum == n) return &curLap;
    return nullptr;
}

const LapBlock* SessionData::lapAtTime(float t) const {
    auto it = std::upper_bound(laps.begin(), laps.end(), t,
        [](float value, const LapBlock& lap) { return value < lap.startSessionTime; });
    if (it == laps.begin()) return nullptr;
    --it;
    if (t >= it->startSessionTime && t <= it->endSessionTime) return &*it;
    return nullptr;
}

LapBlock* SessionData::lapAtTime(float t) {
    auto it = std::upper_bound(laps.begin(), laps.end(), t,
        [](float value, const LapBlock& lap) { return value < lap.startSessionTime; });
    if (it == laps.begin()) return nullptr;
    --it;
    if (t >= it->startSessionTime && t <= it->endSessionTime) return &*it;
    return nullptr;
}

const LapBlock* SessionData::currentLapAt(float t) const {
    if (const LapBlock* lap = lapAtTime(t)) return lap;
    if (curLapNum >= 0 && t >= curLap.startSessionTime) return &curLap;
    return laps.isEmpty() ? nullptr : &laps.last();
}

const LapBlock* SessionData::previousLap(const LapBlock* current) const {
    if (!current) return nullptr;
    return lapByNum(current->lapNum - 1);
}

const QVector<LapProgressSample>& LapBlock::progressCurve() const {
    // An open lap has no end yet (live: endSessionTime is still 0 or behind
    // its start); its window stays open.
    const float end = endSessionTime > startSessionTime
        ? endSessionTime : std::numeric_limits<float>::infinity();
    const qsizetype rows = progress.size();
    const bool sameRows = curveFed_ >= 0 && rows >= curveFed_ &&
        (curveFed_ == 0 || (progress.first().t == curveFirstT_ &&
                            progress[curveFed_ - 1].t == curveLastT_));
    const bool sameWindow = curveBuilder_.startSessionTime() == startSessionTime &&
        curveBuilder_.endSessionTime() == end;
    qsizetype from = curveFed_;
    bool changed = false;
    if (!sameRows || !sameWindow) {
        curveBuilder_.reset(startSessionTime, end);
        from = 0;
        changed = true;
    }
    if (from < rows) {
        std::vector<tnrp::LapProgressPoint> batch;
        batch.reserve(static_cast<size_t>(rows - from));
        for (qsizetype i = from; i < rows; ++i) {
            const auto& row = progress[i];
            tnrp::LapProgressPoint point;
            point.session_time = row.t;
            point.current_lap_ms = row.currentLapMs;
            point.lap_distance_m = row.distanceM;
            point.sector = row.sector;
            batch.push_back(point);
        }
        changed = curveBuilder_.append(batch.data(), batch.size()) || changed;
    }
    curveFed_ = rows;
    if (rows > 0) { curveFirstT_ = progress.first().t; curveLastT_ = progress.last().t; }

    if (!changed) return curve_;
    // Mirror the map: from scratch after a rebuild, else from its last point
    // (which an append may have replaced) on.
    const auto& points = curveBuilder_.map().points;
    const bool usable = curveBuilder_.map().usable();
    if (!usable) {
        curve_.clear();
    } else {
        qsizetype keep = curveGeneration_ == curveBuilder_.generation()
            ? qMax<qsizetype>(0, qMin<qsizetype>(curve_.size(), qsizetype(points.size())) - 1) : 0;
        curve_.resize(keep);
        curve_.reserve(qsizetype(points.size()));
        for (size_t i = size_t(keep); i < points.size(); ++i)
            curve_.push_back({points[i].session_time, points[i].current_lap_ms,
                              points[i].lap_distance_m, points[i].sector});
    }
    curveGeneration_ = curveBuilder_.generation();
    return curve_;
}

double SessionData::distanceAtTime(const LapBlock* lap, float t) const {
    if (!lap) return qQNaN();
    const auto& p = lap->progressCurve();
    if (p.isEmpty()) return qQNaN();
    auto it = std::lower_bound(p.begin(), p.end(), t,
        [](const LapProgressSample& sample, float key) { return sample.t < key; });
    if (it == p.begin()) return it->distanceM;
    // Match Electron's lap-coordinate interpolation: rows beyond the published
    // progress endpoint are not part of the current lap yet. This matters during
    // playback, where an on-demand completed-lap block may extend past the cursor.
    if (it == p.end()) return t <= p.last().t ? p.last().distanceM : qQNaN();
    const auto& after = *it;
    const auto& before = *(it - 1);
    const double span = after.t - before.t;
    return span > 0 ? before.distanceM + (after.distanceM - before.distanceM) * (t - before.t) / span
                    : after.distanceM;
}

double SessionData::timeAtDistance(const LapBlock* lap, double distance) const {
    if (!lap) return qQNaN();
    const auto& p = lap->progressCurve();
    if (p.isEmpty()) return qQNaN();
    auto it = std::lower_bound(p.begin(), p.end(), distance,
        [](const LapProgressSample& sample, double key) { return sample.distanceM < key; });
    if (it == p.begin()) return it->t;
    if (it == p.end()) return p.last().t;
    const auto& after = *it;
    const auto& before = *(it - 1);
    const double span = after.distanceM - before.distanceM;
    return span > 0 ? before.t + (after.t - before.t) * (distance - before.distanceM) / span
                    : after.t;
}

QVector<LapProgressSample> SessionData::sectorSplits(const LapBlock* lap) const {
    QVector<LapProgressSample> result;
    if (!lap) return result;
    int lastSector = lap->progress.isEmpty() ? 0 : lap->progress.first().sector;
    for (const auto& point : lap->progress) {
        if (point.sector > lastSector && point.sector <= 2) result.push_back(point);
        lastSector = point.sector;
    }
    return result;
}

// ── SessionModel: QObject wrapper + per-frame coalescing ────────────────────

SessionModel::SessionModel(QObject* parent) : QObject(parent) {
    d_.lapOwned = !playbackMode_;
    const int count = static_cast<int>(tnr::GraphSection::Count_);
    windowOverrides_.fill(-1, count);
    referenceLaps_.fill(0, count);
    dynamicYAxes_.fill(false, count);
    QSettings s("TrackNRace", "NativeRecorder");
    globalWindow_ = chartWindowFromKey(s.value("ui/chartWindow/global", "30").toString());
    globalReferenceLap_ = s.value("ui/chartReferenceLap/global", 0).toInt();
    sectorBoundaries_ = s.value("ui/chartSectorBoundaries", false).toBool();
    cursorSync_ = s.value("ui/chartCursorSync", false).toBool();
    secondaryVertical_ = s.value("ui/chartSecondaryVertical", true).toBool();
    secondaryHorizontal_ = s.value("ui/chartSecondaryHorizontal", false).toBool();
    for (int i = 0; i < count; ++i) {
        const auto section = static_cast<tnr::GraphSection>(i);
        const QString override = s.value(chartWindowOverrideKey(section)).toString();
        if (!override.isEmpty()) windowOverrides_[i] = static_cast<int>(chartWindowFromKey(override));
        referenceLaps_[i] = s.value(chartReferenceLapKey(section), 0).toInt();
        dynamicYAxes_[i] = s.value(chartYAxisKey(section), false).toBool();
    }
    s.beginGroup(QStringLiteral("ui/chartYAxis/analysis"));
    for (const QString& scaleKey : s.childKeys())
        if (s.value(scaleKey, false).toBool()) analysisDynamicYAxes_.insert(scaleKey);
    s.endGroup();
    discardUnavailableChartOverrides();
}

QJsonObject SessionModel::retentionDiagnostics() const {
    QSet<const void*> seen;
    // The active total is the sum of its three parts, each deduplicated.
    RetentionEstimate rolling, completed, current;
    rolling.seen = completed.seen = current.seen = &seen;
    addVectorRetention(d_.telBuf, rolling);
    addVectorRetention(d_.stsBuf, rolling);
    addVectorRetention(d_.tyreBuf, rolling);
    addVectorRetention(d_.damageBuf, rolling);
    addVectorRetention(d_.motionBuf, rolling);
    addVectorRetention(d_.motionExBuf, rolling);
    // Live samples outside any lap stand in for the rolling buffers.
    rolling.bytes += static_cast<quint64>(d_.loose.capacity()) * sizeof(LapBlock);
    for (const LapBlock& block : d_.loose) addLapRetention(block, rolling);
    completed.bytes += static_cast<quint64>(d_.laps.capacity()) * sizeof(LapBlock);
    for (const LapBlock& lap : d_.laps) addLapRetention(lap, completed);
    addLapRetention(d_.curLap, current);
    RetentionEstimate active;
    active.bytes = rolling.bytes + completed.bytes + current.bytes;
    active.samples = rolling.samples + completed.samples + current.samples;
    active.laps = completed.laps + current.laps;

    RetentionEstimate catalog;
    catalog.seen = &seen;
    catalog.bytes += static_cast<quint64>(playbackCatalogLaps_.capacity()) * sizeof(LapBlock);
    for (const LapBlock& lap : playbackCatalogLaps_) addLapRetention(lap, catalog);

    RetentionEstimate lapCache;
    lapCache.seen = &seen;
    lapCache.bytes += static_cast<quint64>(playbackLapDataCache_.size()) *
        (sizeof(int) + sizeof(LapBlock));
    for (auto it = playbackLapDataCache_.cbegin(); it != playbackLapDataCache_.cend(); ++it)
        addLapRetention(it.value(), lapCache);
    lapCache.bytes += static_cast<quint64>(playbackLapLru_.capacity()) * sizeof(int);
    lapCache.bytes += static_cast<quint64>(playbackActiveLapMasks_.size()) *
        (sizeof(int) + sizeof(uint32_t));
    lapCache.bytes += static_cast<quint64>(playbackLapDataMasks_.size()) *
        (sizeof(int) + sizeof(uint32_t));

    const quint64 total = active.bytes + catalog.bytes + lapCache.bytes;
    QJsonObject result;
    result["estimated_retained_bytes"] = static_cast<double>(total);
    result["byte_basis"] = QStringLiteral(
        "QVector allocated capacity plus approximate QHash key/value storage; Qt allocator overhead and widget/GPU resources are excluded");
    result["mode"] = playbackMode_ ? QStringLiteral("playback") : QStringLiteral("realtime");
    result["active_history_bytes"] = static_cast<double>(active.bytes);
    result["active_history_samples"] = static_cast<double>(active.samples);
    result["active_laps"] = static_cast<double>(active.laps);
    result["rolling_buffers"] = retentionJson(rolling);
    result["completed_laps"] = retentionJson(completed);
    result["current_lap"] = retentionJson(current);
    result["shared_bytes_not_counted"] = static_cast<double>(
        rolling.sharedBytes + completed.sharedBytes + current.sharedBytes +
        catalog.sharedBytes + lapCache.sharedBytes);
    result["playback_catalog_bytes"] = static_cast<double>(catalog.bytes);
    result["playback_catalog_samples"] = static_cast<double>(catalog.samples);
    result["playback_catalog_laps"] = static_cast<double>(playbackCatalogLaps_.size());
    result["playback_lap_cache_bytes"] = static_cast<double>(lapCache.bytes);
    result["playback_lap_cache_samples"] = static_cast<double>(lapCache.samples);
    result["playback_lap_cache_entries"] = static_cast<double>(playbackLapDataCache_.size());
    return result;
}

// Emits telemetryAppended()/tyreAppended() at most once per event-loop pass. On the
// GUI thread that is once per arriving packet, so charts refresh at the true data
// rate (20..60 Hz) instead of a fixed clock, while the several ingest setters fired
// by one composite packet still collapse into a single emission.
void SessionModel::scheduleFlush() {
    if (ingestBatchDepth_ > 0) return;
    d_.finishIngestBatch();
    if (!telemetryDirty_ && !tyreDirty_) return;
    if (!flushActive_ || flushScheduled_) return;
    flushScheduled_ = true;
    QTimer::singleShot(0, this, [this] {
        flushScheduled_ = false;
        if (telemetryDirty_) { telemetryDirty_ = false; emit telemetryAppended(); }
        if (tyreDirty_)      { tyreDirty_      = false; emit tyreAppended(); }
    });
}

void SessionModel::setLiveFlushActive(bool on) {
    if (on) {
        if (!flushActive_) {
            flushActive_    = true;
            telemetryDirty_ = true;   // force one flush so charts catch up on the data ingested while paused
            tyreDirty_      = true;
            scheduleFlush();
        }
    } else {
        flushActive_ = false;         // ingest keeps running; samples accumulate until resumed
    }
}

void SessionModel::onTelemetry(float t, float speed, float rpm, float gear, float throttle, float brake, float steering) {
    if (playbackMode_ && !(playbackRequestedHistoryMask_ & rowBit(1))) {
        d_.latestTime = qMax(d_.latestTime, t);
        return;
    }
    d_.onTelemetry(t, speed, rpm, gear, throttle, brake, steering);
    if (playbackMode_) {
        if (LapBlock* lap = playbackStreamLap(t, rowBit(1)))
            lap->tel.push_back({t, speed, rpm, gear, throttle, brake, steering});
    }
    telemetryDirty_ = true;
    scheduleFlush();
}

void SessionModel::onStatus(float t, float ers, float fuel_kg, float ice_kw, float mguk_kw, float mguk_harvest_j, float mguh_harvest_j,
                            int tyre_compound, int visual_compound, int tyre_age_laps, float ers_deployed_j) {
    if (playbackMode_ && !(playbackRequestedHistoryMask_ & rowBit(2))) {
        d_.latestTime = qMax(d_.latestTime, t);
        return;
    }
    d_.onStatus(t, ers, fuel_kg, ice_kw, mguk_kw, mguk_harvest_j, mguh_harvest_j, tyre_compound, visual_compound, tyre_age_laps,
                ers_deployed_j);
    if (playbackMode_) {
        if (LapBlock* lap = playbackStreamLap(t, rowBit(2)))
            lap->sts.push_back({t, ers, fuel_kg, ice_kw, mguk_kw, mguk_harvest_j,
                                mguh_harvest_j, tyre_compound, visual_compound,
                                tyre_age_laps, ers_deployed_j});
    }
    telemetryDirty_ = true;
    scheduleFlush();
}

void SessionModel::onDamage(float t, float wearFl, float wearFr, float wearRl, float wearRr) {
    if (playbackMode_ && !(playbackRequestedHistoryMask_ & rowBit(3))) {
        d_.latestTime = qMax(d_.latestTime, t);
        return;
    }
    d_.onDamage(t, wearFl, wearFr, wearRl, wearRr);
    if (playbackMode_) {
        if (LapBlock* lap = playbackStreamLap(t, rowBit(3)))
            lap->damage.push_back({t, wearFl, wearFr, wearRl, wearRr});
    }
    telemetryDirty_ = true;
    scheduleFlush();
}

void SessionModel::onMotion(float t, float g_lat, float g_long) {
    if (playbackMode_ && !(playbackRequestedHistoryMask_ & rowBit(11))) {
        d_.latestTime = qMax(d_.latestTime, t);
        return;
    }
    d_.onMotion(t, g_lat, g_long);
    if (playbackMode_) {
        if (LapBlock* lap = playbackStreamLap(t, rowBit(11)))
            lap->motion.push_back({t, g_lat, g_long});
    }
    telemetryDirty_ = true;
    scheduleFlush();
}

void SessionModel::onMotionEx(float t, float front_aero, float rear_aero) {
    if (playbackMode_ && !(playbackRequestedHistoryMask_ & rowBit(12))) {
        d_.latestTime = qMax(d_.latestTime, t);
        return;
    }
    d_.onMotionEx(t, front_aero, rear_aero);
    if (playbackMode_) {
        if (LapBlock* lap = playbackStreamLap(t, rowBit(12)))
            lap->motionEx.push_back({t, front_aero, rear_aero});
    }
    telemetryDirty_ = true;
    scheduleFlush();
}

void SessionModel::onTyre(float t,
                          float surfFl, float surfFr, float surfRl, float surfRr,
                          float innerFl, float innerFr, float innerRl, float innerRr,
                          float brakeFl, float brakeFr, float brakeRl, float brakeRr,
                          float wearFl,  float wearFr,  float wearRl,  float wearRr) {
    if (playbackMode_ && !(playbackRequestedHistoryMask_ & rowBit(1))) {
        d_.latestTime = qMax(d_.latestTime, t);
        return;
    }
    d_.onTyre(t,
              surfFl, surfFr, surfRl, surfRr,
              innerFl, innerFr, innerRl, innerRr,
              brakeFl, brakeFr, brakeRl, brakeRr,
              wearFl, wearFr, wearRl, wearRr);
    if (playbackMode_) {
        if (LapBlock* lap = playbackStreamLap(t, rowBit(1)))
            lap->tyre.push_back({t, surfFl, surfFr, surfRl, surfRr,
                                 innerFl, innerFr, innerRl, innerRr,
                                 brakeFl, brakeFr, brakeRl, brakeRr});
    }
    tyreDirty_ = true;
    scheduleFlush();
}

void SessionModel::onLap(int lapNum, int currentLapMs, int lastLapMs, bool invalid,
                         int driverStatus, bool timedSession, float sessionTime,
                         float lapDistanceM, int sector, int pitStatus) {
    if (playbackMode_ && !playbackCatalogLaps_.isEmpty()) {
        d_.latestTime = qMax(d_.latestTime, sessionTime);
        if (LapBlock* lap = d_.lapByNum(lapNum)) {
            lap->invalid = invalid;
            // A streamed lap row is one point, not proof that a whole indexed
            // lap family was loaded. Only extend a current-lap history that an
            // actual seek/window response already installed (or that the
            // stream carried forward across the line, see playbackStreamLap).
            if (playbackStreamLap(sessionTime, rowBit(4)) == lap) {
                lap->progress.push_back({sessionTime, currentLapMs,
                                         qMax(0.0f, lapDistanceM), sector});
                if (pitStatus == 0) d_.trackLengthM = qMax(d_.trackLengthM, lapDistanceM);
            }
        }
        telemetryDirty_ = true;
        scheduleFlush();
        return;
    }
    const int before = d_.laps.size();
    d_.onLap(lapNum, currentLapMs, lastLapMs, invalid, driverStatus, timedSession,
             sessionTime, lapDistanceM, sector, pitStatus);
    if (d_.laps.size() != before) emit lapsChanged();
}

void SessionModel::applyLapState(const tnrp::LapStateRow& state) {
    if (playbackMode_) return;
    // SessionData files the samples into lap blocks; the engine's LapTracker
    // owns what the laps are worth.
    for (const tnrp::LapStateLap& tracked : state.laps) {
        LapBlock* lap = d_.lapByNum(tracked.lap);
        if (!lap && d_.curLapNum == tracked.lap) lap = &d_.curLap;
        if (!lap) continue;
        lap->invalid = !tracked.valid;
        if (tracked.time_ms) lap->lapTimeMs = *tracked.time_ms;
    }
    d_.fastestLapNum = state.fastest_lap.value_or(-1);
    d_.fastestLapMs = state.fastest_ms.value_or(INT_MAX);
    d_.sessionSectorSplits = {};
    for (int i = 0; i < 2; ++i)
        if (state.sector_ends[i])
            d_.sessionSectorSplits.push_back({0.0f, 0, *state.sector_ends[i], i + 1});
    d_.currentStintStartTime = state.stint_start.value_or(0.0f);
    d_.fuelUpperLimit = state.fuel_upper_limit ? static_cast<float>(*state.fuel_upper_limit) : -1.0f;
    telemetryDirty_ = true;
    scheduleFlush();
    emit lapsChanged();
}

void SessionModel::beginIngestBatch() { ++ingestBatchDepth_; }

void SessionModel::endIngestBatch() {
    if (ingestBatchDepth_ <= 0) return;
    if (--ingestBatchDepth_ != 0) return;
    d_.finishIngestBatch();
    scheduleFlush();
}

ChartWindow SessionModel::effectiveChartWindow(tnr::GraphSection section) const {
    const int i = static_cast<int>(section);
    ChartWindow result = i >= 0 && i < windowOverrides_.size() && windowOverrides_[i] >= 0
        ? static_cast<ChartWindow>(windowOverrides_[i]) : globalWindow_;
    if (!chartWindowIsAvailable(result, lapCoordinatesAvailable(), playbackMode_))
        return ChartWindow::Seconds30;
    return result;
}

void SessionModel::setGlobalChartWindow(ChartWindow window) {
    bool changed = globalWindow_ != window;
    globalWindow_ = window;
    saveSetting("ui/chartWindow/global", chartWindowKey(window));
    for (int i = 0; i < windowOverrides_.size(); ++i) {
        const auto section = static_cast<tnr::GraphSection>(i);
        if (windowOverrides_[i] >= 0) changed = true;
        if (referenceLaps_[i] > 0) changed = true;
        windowOverrides_[i] = -1;
        referenceLaps_[i] = 0;
        removeSetting(chartWindowOverrideKey(section));
        removeSetting(chartReferenceLapKey(section));
    }
    if (changed) emit chartConfigurationChanged();
}

void SessionModel::setChartWindow(tnr::GraphSection section, ChartWindow window) {
    const int i = static_cast<int>(section);
    if (i < 0 || i >= windowOverrides_.size()) return;
    const int value = window == globalWindow_ ? -1 : static_cast<int>(window);
    if (windowOverrides_[i] == value) return;
    windowOverrides_[i] = value;
    if (value < 0) removeSetting(chartWindowOverrideKey(section));
    else saveSetting(chartWindowOverrideKey(section), chartWindowKey(window));
    emit chartConfigurationChanged();
}

int SessionModel::referenceLap(tnr::GraphSection section) const {
    const int i = static_cast<int>(section);
    if (i < 0 || i >= referenceLaps_.size()) return globalReferenceLap_;
    return referenceLaps_[i] > 0 ? referenceLaps_[i] : globalReferenceLap_;
}

void SessionModel::setGlobalReferenceLap(int lapNum) {
    bool changed = globalReferenceLap_ != lapNum;
    globalReferenceLap_ = lapNum;
    saveSetting("ui/chartReferenceLap/global", lapNum);
    for (int i = 0; i < referenceLaps_.size(); ++i) {
        if (referenceLaps_[i] > 0) changed = true;
        referenceLaps_[i] = 0;
        removeSetting(chartReferenceLapKey(static_cast<tnr::GraphSection>(i)));
    }
    if (changed) emit chartConfigurationChanged();
}

void SessionModel::setReferenceLap(tnr::GraphSection section, int lapNum) {
    const int i = static_cast<int>(section);
    if (i < 0 || i >= referenceLaps_.size()) return;
    const int value = lapNum == globalReferenceLap_ ? 0 : lapNum;
    if (referenceLaps_[i] == value) return;
    referenceLaps_[i] = value;
    if (value > 0) saveSetting(chartReferenceLapKey(section), value);
    else removeSetting(chartReferenceLapKey(section));
    emit chartConfigurationChanged();
}

void SessionModel::setPlaybackMode(bool on) {
    if (playbackMode_ == on) return;
    playbackMode_ = on;
    // Playback installs separate session and lap histories; live stores each
    // sample once, in its lap. The model is cleared around every switch.
    d_.lapOwned = !on;
    discardUnavailableChartOverrides();
    emit chartConfigurationChanged();
}

bool SessionModel::lapCoordinatesAvailable() const {
    if (!playbackMode_) return true;
    // Electron keeps lap modes present while a recording's capability metadata
    // is still loading, then filters them only if the completed catalog is legacy.
    if (!playbackCatalogReady_) return true;
    if (playbackLapDistanceAvailable_ && d_.trackLengthM > 0.0f) return true;
    if (d_.trackLengthM <= 0.0f) return false;
    for (const LapBlock& lap : d_.laps)
        if (!lap.progress.isEmpty() && lap.progress.last().distanceM > 0.0f) return true;
    return d_.curLapNum >= 0 && !d_.curLap.progress.isEmpty() &&
           d_.curLap.progress.last().distanceM > 0.0f;
}

bool SessionModel::discardUnavailableChartOverrides() {
    bool changed = false;
    const bool coordinates = lapCoordinatesAvailable();
    for (int i = 0; i < windowOverrides_.size(); ++i) {
        const auto section = static_cast<tnr::GraphSection>(i);
        if (windowOverrides_[i] >= 0 && !chartWindowIsAvailable(
                static_cast<ChartWindow>(windowOverrides_[i]), coordinates, playbackMode_)) {
            windowOverrides_[i] = -1;
            removeSetting(chartWindowOverrideKey(section));
            changed = true;
        }
        const ChartWindow effective = windowOverrides_[i] >= 0
            ? static_cast<ChartWindow>(windowOverrides_[i]) : globalWindow_;
        if (referenceLaps_[i] > 0 &&
            (effective != ChartWindow::SelectedLap ||
             !chartWindowIsAvailable(effective, coordinates, playbackMode_))) {
            referenceLaps_[i] = 0;
            removeSetting(chartReferenceLapKey(section));
            changed = true;
        }
    }
    return changed;
}

void SessionModel::setSectorBoundaries(bool on) {
    if (sectorBoundaries_ == on) return;
    sectorBoundaries_ = on;
    saveSetting("ui/chartSectorBoundaries", on);
    emit chartConfigurationChanged();
}

void SessionModel::setCursorSync(bool on) {
    if (cursorSync_ == on) return;
    cursorSync_ = on;
    saveSetting("ui/chartCursorSync", on);
    emit chartConfigurationChanged();
}

void SessionModel::setSecondaryCrosshairs(bool vertical, bool horizontal) {
    secondaryVertical_ = vertical;
    secondaryHorizontal_ = horizontal;
    saveSetting("ui/chartSecondaryVertical", vertical);
    saveSetting("ui/chartSecondaryHorizontal", horizontal);
    emit chartConfigurationChanged();
}

bool SessionModel::dynamicYAxis(tnr::GraphSection section) const {
    const int i = static_cast<int>(section);
    return i >= 0 && i < dynamicYAxes_.size() && dynamicYAxes_[i];
}

void SessionModel::setDynamicYAxis(tnr::GraphSection section, bool dynamic) {
    const int i = static_cast<int>(section);
    if (i < 0 || i >= dynamicYAxes_.size() || dynamicYAxes_[i] == dynamic) return;
    dynamicYAxes_[i] = dynamic;
    saveSetting(chartYAxisKey(section), dynamic);
    emit chartConfigurationChanged();
}

void SessionModel::setAnalysisDynamicYAxis(const QString& scaleKey, bool dynamic) {
    if (scaleKey.isEmpty() || analysisDynamicYAxes_.contains(scaleKey) == dynamic) return;
    if (dynamic) analysisDynamicYAxes_.insert(scaleKey);
    else analysisDynamicYAxes_.remove(scaleKey);
    saveSetting(QStringLiteral("ui/chartYAxis/analysis/") + scaleKey, dynamic);
    emit chartConfigurationChanged();
}

void SessionModel::onSessionReset(float newTime) {
    if (playbackMode_) return;
    d_.onSessionReset(newTime);
    emit wasReset();
    emit lapsChanged();
}

void SessionModel::truncateAfter(float newTime) {
    if (playbackMode_) return;
    d_.truncateAfter(newTime);
    // Charts re-query the (now shorter) buffers; lap selectors re-read the laps.
    emit lapsChanged();
    emit telemetryAppended();
    emit tyreAppended();
}

// Electron's store keeps building the current lap from the stream when playback
// crosses the line. Here the laps' histories are installed by seek/window
// responses, so the finished lap's installed families are carried forward to
// the next lap: the continuous stream covers that lap from its first row.
// Without this the new lap had no progress, the lap-distance charts fell back
// to a scrolling 30 s window, and they only recovered once an indexed lap read
// for the new lap came back.
LapBlock* SessionModel::playbackStreamLap(float t, uint32_t familyBit) {
    LapBlock* lap = d_.lapAtTime(t);
    if (!lap) return nullptr;
    uint32_t mask = playbackActiveLapMasks_.value(lap->lapNum);
    if (mask == 0 && playbackStreamLapNum_ == lap->lapNum - 1) {
        mask = playbackActiveLapMasks_.value(lap->lapNum - 1);
        if (mask) {
            playbackActiveLapMasks_.insert(lap->lapNum, mask);
            // The catalog's summary points (a status point at the lap's end)
            // would sit ahead of every sample the stream appends from here,
            // and the charts read each family in time order.
            const auto dropFrom = [t](auto& rows) {
                rows.erase(std::remove_if(rows.begin(), rows.end(),
                                          [t](const auto& sample) { return sample.t >= t; }),
                           rows.end());
            };
            if (mask & rowBit(1)) { dropFrom(lap->tel); dropFrom(lap->tyre); }
            if (mask & rowBit(2)) dropFrom(lap->sts);
            if (mask & rowBit(3)) dropFrom(lap->damage);
            if (mask & rowBit(11)) dropFrom(lap->motion);
            if (mask & rowBit(12)) dropFrom(lap->motionEx);
            // The lap the stream leaves keeps its progress; its samples are in
            // the session buffers, and lap views read it from the lap cache.
            if (LapBlock* previous = d_.lapByNum(lap->lapNum - 1)) {
                const LapBlock* baseline = nullptr;
                for (const LapBlock& candidate : playbackCatalogLaps_)
                    if (candidate.lapNum == previous->lapNum) { baseline = &candidate; break; }
                previous->tel = baseline ? baseline->tel : QVector<TelSample>{};
                previous->sts = baseline ? baseline->sts : QVector<StsSample>{};
                previous->tyre = {};
                previous->damage = {};
                previous->motion = {};
                previous->motionEx = {};
                playbackActiveLapMasks_[previous->lapNum] &= rowBit(4) | rowBit(13);
            }
        }
    }
    if (mask) playbackStreamLapNum_ = lap->lapNum;
    return (mask & familyBit) ? lap : nullptr;
}

bool SessionModel::playbackLapCovered(int lapNum, uint32_t rowTypeMask) const {
    if ((playbackActiveLapMasks_.value(lapNum) & rowTypeMask) == rowTypeMask) return true;
    // The next lap is about to be carried forward by the stream.
    return playbackStreamLapNum_ == lapNum - 1 &&
           (playbackActiveLapMasks_.value(lapNum - 1) & rowTypeMask) == rowTypeMask;
}

void SessionModel::clear() {
    d_.clear();
    playbackCatalogLaps_.clear();
    playbackActiveLapMasks_.clear();
    playbackStreamLapNum_ = -1;
    playbackLapDataCache_.clear();
    playbackLapDataMasks_.clear();
    playbackLapLru_.clear();
    playbackHistoryMask_ = 0;
    playbackRequestedHistoryMask_ = 0;
    ++playbackDataRevision_;
    playbackCatalogReady_ = false;
    playbackLapDistanceAvailable_ = false;
    emit wasReset();
    emit lapsChanged();
}

void SessionModel::setPlaybackCatalog(const tnrp::PlaybackLapBlocksRow& catalog) {
    d_.clear();
    d_.trimBuffers = true;
    d_.fastestLapNum = catalog.fastestLapNum;
    d_.trackLengthM = static_cast<float>(catalog.trackLengthM);
    d_.fuelUpperLimit = catalog.initialFuelKg >= 0.0
        ? static_cast<float>(catalog.initialFuelKg + 1.0) : -1.0f;
    playbackCatalogReady_ = true;
    playbackLapDistanceAvailable_ = catalog.lapDistanceAvailable;

    QHash<int, int> lapTimes;
    for (const auto& lap : catalog.laps) lapTimes.insert(lap.lapNum, lap.lapTimeMs);
    d_.laps.reserve(static_cast<qsizetype>(catalog.blocks.size()));
    for (const auto& source : catalog.blocks) {
        LapBlock lap;
        lap.lapNum = source.lapNum;
        lap.startSessionTime = source.startSessionTime;
        lap.endSessionTime = source.endSessionTime;
        lap.lapTimeMs = lapTimes.value(source.lapNum, 0);
        lap.tel.reserve(static_cast<qsizetype>(source.telemetry.size()));
        for (const auto& point : source.telemetry)
            lap.tel.push_back({point.session_time, static_cast<float>(point.speed_kph),
                               static_cast<float>(point.rpm), float(qQNaN()), float(qQNaN()),
                               float(qQNaN()), float(qQNaN())});
        lap.sts.reserve(static_cast<qsizetype>(source.statusHistory.size()));
        for (const auto& point : source.statusHistory)
            lap.sts.push_back({point.session_time, static_cast<float>(point.ers_pct),
                               0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                               point.tyre_compound, point.visual_compound, 0});
        d_.laps.push_back(std::move(lap));
    }
    std::sort(d_.laps.begin(), d_.laps.end(), [](const LapBlock& a, const LapBlock& b) {
        return a.startSessionTime < b.startSessionTime;
    });
    d_.latestTime = d_.laps.isEmpty() ? 0.0f : d_.laps.first().startSessionTime;
    d_.fastestLapMs = INT_MAX;
    for (const LapBlock& lap : d_.laps)
        if (lap.lapNum == d_.fastestLapNum && lap.lapTimeMs > 0)
            d_.fastestLapMs = lap.lapTimeMs;

    // Electron resets an invalid/empty selected-lap value to Lap 1 (or the
    // first catalog lap) as soon as the asynchronous catalog arrives. Do the
    // same before any selector refresh or data request observes the model.
    auto catalogHasLap = [this](int lapNum) {
        return std::any_of(d_.laps.cbegin(), d_.laps.cend(), [lapNum](const LapBlock& lap) {
            return lap.lapNum == lapNum;
        });
    };
    const int defaultLap = catalogHasLap(1) ? 1 : (d_.laps.isEmpty() ? 0 : d_.laps.first().lapNum);
    bool referenceChanged = false;
    if (!catalogHasLap(globalReferenceLap_)) {
        globalReferenceLap_ = defaultLap;
        saveSetting("ui/chartReferenceLap/global", globalReferenceLap_);
        referenceChanged = true;
    }
    for (int i = 0; i < referenceLaps_.size(); ++i) {
        if (referenceLaps_[i] <= 0 || catalogHasLap(referenceLaps_[i])) continue;
        referenceLaps_[i] = 0;
        removeSetting(chartReferenceLapKey(static_cast<tnr::GraphSection>(i)));
        referenceChanged = true;
    }

    playbackCatalogLaps_ = d_.laps;
    playbackActiveLapMasks_.clear();
    playbackStreamLapNum_ = -1;
    playbackLapDataCache_.clear();
    playbackLapDataMasks_.clear();
    playbackLapLru_.clear();
    playbackHistoryMask_ = 0;
    ++playbackDataRevision_;
    telemetryDirty_ = false;
    tyreDirty_      = false;
    if (discardUnavailableChartOverrides()) referenceChanged = true;
    emit lapsChanged();
    emit telemetryAppended();
    emit tyreAppended();
    if (referenceChanged) emit chartConfigurationChanged();
}

void SessionModel::touchPlaybackLap(int lapNum) {
    if (lapNum <= 0 || !playbackLapDataMasks_.contains(lapNum)) return;
    playbackLapLru_.removeAll(lapNum);
    playbackLapLru_.push_back(lapNum);
    while (playbackLapLru_.size() > 6) {
        const int evicted = playbackLapLru_.takeFirst();
        playbackLapDataCache_.remove(evicted);
        playbackLapDataMasks_.remove(evicted);
    }
}

void SessionModel::installPlaybackHistory(SessionData&& incoming,
                                          QVector<LapProgressSample>&& progress,
                                          QVector<LapBlock>&& lapDetails,
                                          bool authoritative,
                                          bool isolatedLapRequest,
                                          uint32_t rowTypeMask,
                                          float historyStart,
                                          int requestedLapNum) {
    Q_UNUSED(historyStart);
    Q_UNUSED(progress);
    const uint32_t payloadMask = rowTypeMask;
    const uint32_t activeMask = payloadMask & playbackRequestedHistoryMask_;
    if (d_.lapOwned) {
        // Live: the engine backfills, from its own history store, the families
        // a page needs but which were not streamed while other pages were open.
        // Merge them into the lap blocks that own each sample's time.
        if (activeMask & rowBit(1)) {
            mergeLiveHistory(d_, std::move(incoming.telBuf), &LapBlock::tel);
            mergeLiveHistory(d_, std::move(incoming.tyreBuf), &LapBlock::tyre);
        }
        if (activeMask & rowBit(2)) mergeLiveHistory(d_, std::move(incoming.stsBuf), &LapBlock::sts);
        if (activeMask & rowBit(3)) mergeLiveHistory(d_, std::move(incoming.damageBuf), &LapBlock::damage);
        if (activeMask & rowBit(11)) mergeLiveHistory(d_, std::move(incoming.motionBuf), &LapBlock::motion);
        if (activeMask & rowBit(12)) mergeLiveHistory(d_, std::move(incoming.motionExBuf), &LapBlock::motionEx);
        ++playbackDataRevision_;
        telemetryDirty_ = false;
        tyreDirty_ = false;
        emit telemetryAppended();
        emit tyreAppended();
        return;
    }
    if (authoritative) {
        d_.laps = playbackCatalogLaps_;
        d_.curLap = {};
        d_.curLapNum = -1;
        playbackActiveLapMasks_.clear();
        // The stream resumes from the seek target's lap; roll forward from there.
        playbackStreamLapNum_ = requestedLapNum > 0 ? requestedLapNum : -1;
    }

    // Indexed lap reads are an independent cache in Electron. Never merge them
    // into the active timeline or catalog: a completed reference lap may contain
    // future rows relative to the playhead, and a seek must not invalidate it.
    if (isolatedLapRequest) {
        bool installedAny = false;
        for (LapBlock& detail : lapDetails) {
            installedAny = true;
            auto cachedIt = playbackLapDataCache_.find(detail.lapNum);
            if (cachedIt == playbackLapDataCache_.end()) {
                LapBlock cached;
                if (const LapBlock* meta = d_.lapByNum(detail.lapNum)) {
                    cached.lapNum = meta->lapNum;
                    cached.startSessionTime = meta->startSessionTime;
                    cached.endSessionTime = meta->endSessionTime;
                    cached.lapTimeMs = meta->lapTimeMs;
                    cached.invalid = meta->invalid;
                } else {
                    cached.lapNum = detail.lapNum;
                    cached.startSessionTime = detail.startSessionTime;
                    cached.endSessionTime = detail.endSessionTime;
                }
                cachedIt = playbackLapDataCache_.insert(detail.lapNum, std::move(cached));
            }
            LapBlock& cached = cachedIt.value();
            uint32_t& installedMask = playbackLapDataMasks_[detail.lapNum];
            auto install = [&installedMask](uint32_t bit, auto& target, auto& source) {
                if (!(installedMask & bit)) target = std::move(source);
                else mergeTimed(target, std::move(source));
                installedMask |= bit;
            };
            if (payloadMask & rowBit(1)) {
                install(rowBit(1), cached.tel, detail.tel);
                if (cached.tyre.isEmpty()) cached.tyre = std::move(detail.tyre);
                else mergeTimed(cached.tyre, std::move(detail.tyre));
            }
            if (payloadMask & rowBit(2)) install(rowBit(2), cached.sts, detail.sts);
            if (payloadMask & rowBit(3)) install(rowBit(3), cached.damage, detail.damage);
            if (payloadMask & rowBit(11)) install(rowBit(11), cached.motion, detail.motion);
            if (payloadMask & rowBit(12)) install(rowBit(12), cached.motionEx, detail.motionEx);
            if (payloadMask & rowBit(4)) {
                install(rowBit(4), cached.progress, detail.progress);
                for (const LapProgressSample& sample : cached.progress)
                    d_.trackLengthM = qMax(d_.trackLengthM, sample.distanceM);
            }
            if (payloadMask & rowBit(13)) install(rowBit(13), cached.positions, detail.positions);
            touchPlaybackLap(detail.lapNum);
        }
        if (installedAny) ++playbackDataRevision_;
        telemetryDirty_ = false;
        tyreDirty_ = false;
        emit telemetryAppended();
        emit tyreAppended();
        if (installedAny) emit referenceLapsInstalled();
        return;
    }

    // Seek/window history is the active timeline. The worker already partitioned
    // it by immutable catalog ranges; only these vectors back the current-lap
    // fallback while an indexed current-lap payload is still in flight. The
    // session buffers below hold the same samples, so only the lap under the
    // cursor takes its sample families; the others keep just their progress,
    // and lap views read them from the indexed-lap cache.
    int cursorLap = requestedLapNum;
    if (cursorLap <= 0)
        if (const LapBlock* lap = d_.currentLapAt(std::max(d_.latestTime, incoming.latestTime)))
            cursorLap = lap->lapNum;
    for (LapBlock& detail : lapDetails) {
        LapBlock* lap = d_.lapByNum(detail.lapNum);
        if (!lap) continue;
        uint32_t& installedMask = playbackActiveLapMasks_[lap->lapNum];
        auto install = [authoritative, &installedMask](uint32_t bit, auto& target, auto& source) {
            if (authoritative || !(installedMask & bit)) target = std::move(source);
            else mergeTimed(target, std::move(source));
            installedMask |= bit;
        };
        const bool samples = lap->lapNum == cursorLap;
        if (samples && (activeMask & rowBit(1))) {
            install(rowBit(1), lap->tel, detail.tel);
            if (authoritative || lap->tyre.isEmpty()) lap->tyre = std::move(detail.tyre);
            else mergeTimed(lap->tyre, std::move(detail.tyre));
        }
        if (samples && (activeMask & rowBit(2))) install(rowBit(2), lap->sts, detail.sts);
        if (samples && (activeMask & rowBit(3))) install(rowBit(3), lap->damage, detail.damage);
        if (samples && (activeMask & rowBit(11))) install(rowBit(11), lap->motion, detail.motion);
        if (samples && (activeMask & rowBit(12))) install(rowBit(12), lap->motionEx, detail.motionEx);
        if (activeMask & rowBit(4)) {
            install(rowBit(4), lap->progress, detail.progress);
            for (const LapProgressSample& sample : lap->progress)
                d_.trackLengthM = qMax(d_.trackLengthM, sample.distanceM);
        }
        if (activeMask & rowBit(13)) install(rowBit(13), lap->positions, detail.positions);
    }

    if (authoritative) {
        d_.telBuf = activeMask & rowBit(1) ? std::move(incoming.telBuf) : QVector<TelSample>{};
        d_.tyreBuf = activeMask & rowBit(1) ? std::move(incoming.tyreBuf) : QVector<TyreSample>{};
        d_.stsBuf = activeMask & rowBit(2) ? std::move(incoming.stsBuf) : QVector<StsSample>{};
        d_.damageBuf = activeMask & rowBit(3) ? std::move(incoming.damageBuf) : QVector<DamageSample>{};
        d_.motionBuf = activeMask & rowBit(11) ? std::move(incoming.motionBuf) : QVector<MotionSample>{};
        d_.motionExBuf = activeMask & rowBit(12) ? std::move(incoming.motionExBuf) : QVector<MotionExSample>{};
        playbackHistoryMask_ = activeMask;
    } else {
        if (activeMask & rowBit(1)) {
            mergeTimed(d_.telBuf, std::move(incoming.telBuf));
            mergeTimed(d_.tyreBuf, std::move(incoming.tyreBuf));
        }
        if (activeMask & rowBit(2)) mergeTimed(d_.stsBuf, std::move(incoming.stsBuf));
        if (activeMask & rowBit(3)) mergeTimed(d_.damageBuf, std::move(incoming.damageBuf));
        if (activeMask & rowBit(11)) mergeTimed(d_.motionBuf, std::move(incoming.motionBuf));
        if (activeMask & rowBit(12)) mergeTimed(d_.motionExBuf, std::move(incoming.motionExBuf));
        playbackHistoryMask_ |= activeMask;
    }
    d_.trimBuffers = true;
    d_.latestTime = std::max(d_.latestTime, incoming.latestTime);
    ++playbackDataRevision_;
    Q_UNUSED(requestedLapNum);
    telemetryDirty_ = false;
    tyreDirty_ = false;
    // The catalog did not change. Rebuilding every lap selector here caused a
    // selected-lap response to retrigger selection state while it was being
    // installed. Charts already refresh from the family signals below.
    emit telemetryAppended();
    emit tyreAppended();
}

void SessionModel::retainPlaybackHistoryMask(uint32_t rowTypeMask) {
    const uint32_t removed = (playbackHistoryMask_ | playbackRequestedHistoryMask_) & ~rowTypeMask;
    playbackRequestedHistoryMask_ = rowTypeMask;
    playbackHistoryMask_ &= rowTypeMask;
    // Only playback can drop a family: a seek reloads it from the recording.
    // A live session's history exists nowhere else, and the page requirements
    // that call this change on every page switch.
    if (!removed || !playbackMode_) return;
    // Assign empty vectors: Qt 6's clear() keeps the allocation.
    if (removed & rowBit(1)) { d_.telBuf = {}; d_.tyreBuf = {}; }
    if (removed & rowBit(2)) d_.stsBuf = {};
    if (removed & rowBit(3)) d_.damageBuf = {};
    if (removed & rowBit(11)) d_.motionBuf = {};
    if (removed & rowBit(12)) d_.motionExBuf = {};

    for (LapBlock& lap : d_.laps) {
        const LapBlock* baseline = nullptr;
        for (const LapBlock& candidate : playbackCatalogLaps_)
            if (candidate.lapNum == lap.lapNum) { baseline = &candidate; break; }
        if (removed & rowBit(1)) {
            lap.tel = baseline ? baseline->tel : QVector<TelSample>{};
            lap.tyre = {};
        }
        if (removed & rowBit(2)) lap.sts = baseline ? baseline->sts : QVector<StsSample>{};
        if (removed & rowBit(3)) lap.damage = {};
        if (removed & rowBit(4)) lap.progress = {};
        if (removed & rowBit(11)) lap.motion = {};
        if (removed & rowBit(12)) lap.motionEx = {};
        playbackActiveLapMasks_[lap.lapNum] &= ~removed;
        if (playbackActiveLapMasks_.value(lap.lapNum) == 0)
            playbackActiveLapMasks_.remove(lap.lapNum);
    }
    ++playbackDataRevision_;
    emit telemetryAppended();
    emit tyreAppended();
}

uint32_t SessionModel::missingPlaybackLapMask(int lapNum, uint32_t rowTypeMask) const {
    return rowTypeMask & ~playbackLapDataMasks_.value(lapNum, 0u);
}

const LapBlock* SessionModel::playbackLapData(int lapNum) const {
    const auto it = playbackLapDataCache_.constFind(lapNum);
    return it == playbackLapDataCache_.cend() ? nullptr : &it.value();
}

const LapBlock* SessionModel::chartPrimaryLap(float sessionTime) const {
    if (!playbackMode_)
        return d_.curLapNum >= 0 ? &d_.curLap : d_.currentLapAt(sessionTime);
    const LapBlock* catalogLap = d_.currentLapAt(sessionTime);
    if (!catalogLap) return nullptr;
    if (const LapBlock* cached = playbackLapData(catalogLap->lapNum)) return cached;
    return catalogLap;
}

const LapBlock* SessionModel::chartReferenceLap(ChartWindow window, int selectedLap,
                                                 float sessionTime) const {
    if (secondaryBackground_ && (window == ChartWindow::CurrentLap || chartWindowIsTime(window)))
        return secondaryBackgroundLap(window, sessionTime);
    const LapBlock* current = d_.currentLapAt(sessionTime);
    int lapNum = 0;
    if (window == ChartWindow::PreviousLap && current) lapNum = current->lapNum - 1;
    else if (window == ChartWindow::FastestLap) lapNum = d_.fastestLapNum;
    else if (window == ChartWindow::SelectedLap) lapNum = selectedLap;
    if (lapNum <= 0) return nullptr;
    // File B's lap, from B's model once read (MainWindow requests it).
    if (isSecondaryReferenceLap(lapNum)) {
        const SessionModel* b = secondaryReferenceModel_;
        return b && secondaryReferenceCatalog_ ? b->playbackLapData(lapNum - kSecondaryReferenceLapBase) : nullptr;
    }
    return playbackMode_ ? playbackLapData(lapNum) : d_.lapByNum(lapNum);
}

// Electron's background lap (chartCoordinates.tsx joinBackgroundLaps): B's
// rows land at A's lap start plus their time into B's lap; B's previous lap
// fills in from A's previous lap start, cut at the length of A's previous lap.
const LapBlock* SessionModel::secondaryBackgroundLap(ChartWindow window, float sessionTime) const {
    const SessionModel* b = secondaryReferenceModel_;
    const LapBlock* current = d_.currentLapAt(sessionTime);
    if (!b || !secondaryReferenceCatalog_ || !current) return nullptr;
    const LapBlock* lap = b->playbackLapData(current->lapNum);
    if (!lap || window == ChartWindow::CurrentLap) return lap;
    const LapBlock* aPrevious = d_.lapByNum(current->lapNum - 1);
    const float aPreviousLength = aPrevious ? current->startSessionTime - aPrevious->startSessionTime : 0.0f;
    const LapBlock* previous = aPreviousLength > 0.0f ? b->playbackLapData(current->lapNum - 1) : nullptr;
    const QString key = QStringLiteral("%1:%2:%3:%4:%5:%6")
        .arg(current->lapNum).arg(current->startSessionTime).arg(aPreviousLength)
        .arg(quintptr(lap)).arg(b->missingPlaybackLapMask(current->lapNum, ~0u))
        .arg(previous ? b->missingPlaybackLapMask(current->lapNum - 1, ~0u) : 0u);
    if (key == backgroundTimeKey_) return &backgroundTimeLap_;

    LapBlock joined;
    joined.lapNum = current->lapNum;
    joined.startSessionTime = current->startSessionTime;
    joined.endSessionTime = current->startSessionTime + (lap->endSessionTime - lap->startSessionTime);
    joined.lapTimeMs = lap->lapTimeMs;
    joined.invalid = lap->invalid;
    const auto place = [&](auto member) {
        auto& out = joined.*member;
        if (previous) {
            const float cut = previous->startSessionTime + aPreviousLength;
            for (auto sample : previous->*member) {
                if (sample.t >= cut) break;
                if (sample.t < previous->startSessionTime) continue;
                sample.t = aPrevious->startSessionTime + (sample.t - previous->startSessionTime);
                out.push_back(sample);
            }
        }
        for (auto sample : lap->*member) {
            if (sample.t < lap->startSessionTime) continue;
            sample.t = current->startSessionTime + (sample.t - lap->startSessionTime);
            out.push_back(sample);
        }
    };
    place(&LapBlock::tel);
    place(&LapBlock::sts);
    place(&LapBlock::tyre);
    place(&LapBlock::damage);
    place(&LapBlock::motion);
    place(&LapBlock::motionEx);
    place(&LapBlock::progress);
    place(&LapBlock::positions);
    backgroundTimeLap_ = std::move(joined);
    backgroundTimeKey_ = key;
    return &backgroundTimeLap_;
}

void SessionModel::setSecondaryBackground(bool on) {
    if (secondaryBackground_ == on) return;
    secondaryBackground_ = on;
    backgroundTimeKey_.clear();
    ++playbackDataRevision_;
    emit chartConfigurationChanged();
}

void SessionModel::setSecondaryReference(std::shared_ptr<const tnrp::PlaybackLapBlocksRow> catalog,
                                         const QString& primaryDate, const QString& date, SessionModel* model) {
    if (secondaryReferenceCatalog_ == catalog && secondaryReferenceModel_ == model && secondaryReferenceDate_ == date &&
        primaryReferenceDate_ == primaryDate) return;
    disconnect(secondaryReferenceConnection_);
    secondaryReferenceCatalog_ = catalog ? std::move(catalog) : nullptr;
    primaryReferenceDate_ = secondaryReferenceCatalog_ ? primaryDate : QString();
    secondaryReferenceDate_ = secondaryReferenceCatalog_ ? date : QString();
    secondaryReferenceModel_ = secondaryReferenceCatalog_ ? model : nullptr;
    backgroundTimeKey_.clear();
    // A B lap arriving redraws the charts that show it as their reference.
    if (secondaryReferenceModel_)
        secondaryReferenceConnection_ = connect(secondaryReferenceModel_, &SessionModel::referenceLapsInstalled, this, [this] {
            ++playbackDataRevision_;
            emit telemetryAppended();
            emit tyreAppended();
        });
    ++playbackDataRevision_;
    emit lapsChanged();
    emit chartConfigurationChanged();
}

void SessionModel::copyChartConfiguration(const SessionModel& other) {
    globalWindow_ = other.globalWindow_;
    windowOverrides_ = other.windowOverrides_;
    referenceLaps_ = other.referenceLaps_;
    globalReferenceLap_ = other.globalReferenceLap_;
    dynamicYAxes_ = other.dynamicYAxes_;
    analysisDynamicYAxes_ = other.analysisDynamicYAxes_;
    sectorBoundaries_ = other.sectorBoundaries_;
    cursorSync_ = other.cursorSync_;
    secondaryVertical_ = other.secondaryVertical_;
    secondaryHorizontal_ = other.secondaryHorizontal_;
    emit chartConfigurationChanged();
}

// The second file's model follows the primary one's configuration and never
// writes it, so nothing done on file B changes the saved chart settings.
void SessionModel::saveSetting(const QString& key, const QVariant& value) const {
    if (persistent_) QSettings("TrackNRace", "NativeRecorder").setValue(key, value);
}

void SessionModel::removeSetting(const QString& key) const {
    if (persistent_) QSettings("TrackNRace", "NativeRecorder").remove(key);
}
