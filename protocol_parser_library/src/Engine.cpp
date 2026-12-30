#include "tnrp/Engine.h"
#include "tnrp/AnalysisMap.h"
#include "tnrp/AnalysisMapPaint.h"
#include "tnrp/BinaryRows.h"
#include "tnrp/DriverLapHistory.h"
#include "tnrp/LapDelta.h"
#include "tnrp/PhoneRecording.h"
#include "tnrp/TimeUtils.h"
#include "tnrp/TyreStints.h"
#include "tnrp/control_rows.h"
#include "tnrp/LapProgress.h"
#include "LiveV6Store.h"
#include "PairLapData.h"
#include "StrategyRollback.h"
#include "TrackMapTracker.h"
#include "tnrd/TNRD_V6.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <limits>
#include <set>
#include <string_view>
#include <thread>
#include <utility>

#define TRACE(msg) do { fprintf(stderr, "[native] " msg "\n"); fflush(stderr); } while (0)

namespace tnrp {

// Sparse panel-row type ids re-emitted each binary-playback tick so their
// panels track the playhead between native ~2 Hz updates. Damage (id 3) is
// excluded: TnrdReader reconstructs it independently at its specified 10 Hz.
// Lap rows (id 4) are measurements, not panel-only state. Re-emitting one with
// the playhead's session_time while retaining its recorded current_lap_ms and
// lap_distance_m creates a false timing sample and corrupts distance-based
// delta calculations. Only original recorded lap rows may advance lap data.
static constexpr uint8_t kDupTypeIds[] = { 2, 5, 7, 9, 13 };
static constexpr uint32_t kDupRowMask =
    (1u << 2) | (1u << 5) | (1u << 7) | (1u << 9) | (1u << 13);
// Seek history contains sampled/hot rows, not the rare Participants or tyre-set
// state. These families must always be reconstructed at the target even when
// the renderer's requested row mask includes them; otherwise paired clients
// have no current roster/set snapshot to receive or request after a seek.
static constexpr uint32_t kSeekPanelRestoreMask =
    kDupRowMask | (1u << 8) | (1u << 10);
static constexpr uint32_t kRestoreRowMask =
    (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 7) |
    (1u << 8) | (1u << 9) | (1u << 10) | (1u << 13) | (1u << 14);
static constexpr uint32_t kHistoricalRowMask =
    (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 11) |
    (1u << 12);
static constexpr uint32_t kRaceEventRowBit = 1u << 6;
// Sparse state families: a chart reads their value at a lap or window start
// from the newest row before it, so a restore range must carry that row.
static constexpr uint32_t kRestoreSeedRowMask = (1u << 2) | (1u << 3);
// Every family that travels as records. A host dropped records while hidden,
// and a car's record only goes out when the car changes, so a restore
// restates them all.
static constexpr uint32_t kRecordRowMask = [] {
    uint32_t mask = 0;
    for (const uint8_t rowType : bin::kRecordRowTypes) mask |= 1u << rowType;
    return mask;
}();
static constexpr std::chrono::milliseconds kStrategyPublishInterval{100};

static uint64_t steadyClockMilliseconds() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// For getters Electron's main thread polls: waits out the brief holds of a
// datagram or playback tick, but not a seek, which holds the lock for its
// whole extraction. Returns unlocked when the engine stays busy.
static std::unique_lock<std::mutex> lockUnlessBusy(std::mutex& mutex) {
    std::unique_lock<std::mutex> lock(mutex, std::try_to_lock);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
    while (!lock.owns_lock() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
        (void)lock.try_lock();
    }
    return lock;
}

template <typename T>
static void updateAtomicMaximum(std::atomic<T>& target, T value) {
    T current = target.load(std::memory_order_relaxed);
    while (current < value && !target.compare_exchange_weak(
        current, value, std::memory_order_relaxed, std::memory_order_relaxed)) {}
}

// Stay just before a line only while waiting to play another lap. At the
// finish the exact line time is needed to include the completed final lap.
static std::optional<float> mergedReadTime(const MergedLapTimelineRow& timeline,
                                           size_t segment, const MergedFilePosition& file,
                                           std::optional<MergedSpan> MergedSegment::*pick) {
    if (!file.time || !file.holding) return file.time;
    for (size_t i = segment + 1; i < timeline.segments.size(); ++i) {
        const auto& next = timeline.segments[i];
        if (next.kind == "lap" && next.*pick) return *file.time - 0.05f;
    }
    return file.time;
}

static uint8_t rowTypeOf(std::string_view json) {
    static constexpr std::pair<std::string_view, uint8_t> TYPES[] = {
        {"telemetry", 1}, {"status", 2}, {"damage", 3}, {"lap", 4},
        {"session", 5}, {"race_event", 6}, {"timing", 7},
        {"participants", 8}, {"all_status", 9}, {"tyre_sets", 10},
        {"motion", 11}, {"motion_ex", 12}, {"positions", 13},
        {"session_history_fastest", 14}, {"strategy", 15},
    };
    static constexpr std::string_view TYPE_KEY = "\"type\":\"";
    const size_t key = json.find(TYPE_KEY);
    if (key == std::string_view::npos) return 0;
    const std::string_view value = json.substr(key + TYPE_KEY.size());
    for (const auto& [name, type] : TYPES)
        if (value.starts_with(name) && value.size() > name.size() &&
            value[name.size()] == '\"') return type;
    return 0;
}

static std::vector<uint8_t> typesInMask(uint32_t mask) {
    std::vector<uint8_t> out;
    for (uint8_t type = 1; type < 16; ++type)
        if (mask & (1u << type)) out.push_back(type);
    return out;
}

// The V6 fields the reader must load, in its convention (empty = every field),
// as the union of the host UI's and the paired phones' requests. A host that
// declared row families but no fields, or a legacy all-rows host, wants every
// field; a host with no consumers yet wants none, so an idle desktop does not
// widen a phone's list to everything.
static std::vector<uint8_t> readerV6Types(uint32_t hostRowMask,
                                          const std::vector<uint8_t>& hostTypes,
                                          const std::vector<uint8_t>& pairTypes) {
    if (hostRowMask != 0 && hostTypes.empty()) return {};
    std::set<uint8_t> merged(hostTypes.begin(), hostTypes.end());
    merged.insert(pairTypes.begin(), pairTypes.end());
    return {merged.begin(), merged.end()};
}

static std::string byteList(const std::vector<uint8_t>& values) {
    std::string out{"["};
    for (size_t i = 0; i < values.size(); ++i) {
        if (i != 0) out.push_back(',');
        out += std::to_string(values[i]);
    }
    out.push_back(']');
    return out;
}

static double scanJsonNumber(std::string_view json, std::string_view key,
                             double fallback = 0.0) {
    const size_t at = json.find(key);
    if (at == std::string_view::npos) return fallback;
    const char* value = json.data() + at + key.size();
    char* end = nullptr;
    const double parsed = std::strtod(value, &end);
    return end == value ? fallback : parsed;
}

// Rewrites (or inserts, for row types that lack it, e.g. positions/session)
// the top-level "session_time" of a raw JSON row to the playhead. A targeted
// string splice — the row is otherwise re-emitted verbatim.
static void setSessionTime(std::string& line, float t) {
    char num[32];
    std::snprintf(num, sizeof(num), "%.9g", (double)t);
    static const char KEY[] = "\"session_time\":";
    size_t k = line.find(KEY);
    if (k != std::string::npos) {
        size_t vs = k + sizeof(KEY) - 1;
        size_t ve = vs;
        while (ve < line.size() && line[ve] != ',' && line[ve] != '}') ++ve;
        line.replace(vs, ve - vs, num);
    } else {
        size_t brace = line.find('{');
        if (brace == std::string::npos) return;
        std::string ins = std::string(KEY) + num + ",";
        line.insert(brace + 1, ins);
    }
}

Engine::Engine(const Config& config, Sink* sink)
    : config_(config), sink_(sink),
      parser_(config.protocol, config.teamColorOverrides),
      writer_([sink](const std::string& operation, const std::string& message,
                     const std::string& path) {
          if (!sink) return;
          RecordingErrorRow row;
          row.operation = operation;
          row.message   = message;
          row.path      = path;
          sink->onRow(writeJson(row));
      }, [sink](const RecordingFinishedRow& row) {
          if (sink) sink->onRow(writeJson(row));
      }) {
    TRACE("Engine ctor: start");
    config_.teamColorOverrides = sanitizeTeamColorOverrides(config.teamColorOverrides);
    teamColorOverrides_ = std::make_shared<const TeamColorOverrides>(
        config_.teamColorOverrides);
    // Electron declares its visible consumers immediately after renderer
    // mount. Start that host closed so no telemetry can slip through before
    // the first aggregate subscription; JSON-only/Qt hosts keep legacy-all.
    if (config_.binaryPlayback) {
        consumerRowMask_ = 0;
        hostConsumerRowMask_ = 0;
    }
    // Only the desktop hosts read live history. There the recorder's V6 writer
    // keeps the whole session in memory, recording or not, and live reads
    // take images of it; elsewhere it runs only while recording, as a file.
    const bool retainLiveSession = config_.binaryPlayback && config_.retainLiveSession;
    writer_.setRetainSession(retainLiveSession);
    if (retainLiveSession) {
        liveV6_ = std::make_unique<detail::LiveV6Store>(
            [this](const detail::V6ImageFilter& filter, detail::LiveV6Store::ImageCallback done) {
                writer_.requestMemoryImage(filter, std::move(done));
            });
    }
    trackMaps_ = std::make_shared<TrackMapLibrary>();
    trackMapTracker_ = std::make_unique<detail::TrackMapTracker>(trackMaps_,
        [this](const std::string& row) { emitRow(row); },
        [this]() -> std::unique_ptr<detail::TnrdV6Archive> {
            // Aero (DRS / SLM), Position and LapTiming, for every car.
            static const std::vector<uint8_t> kTrackMapTypes{7, 23, 24};
            return liveV6_ ? liveV6_->openArchive(kTrackMapTypes, true) : nullptr;
        });
    liveRetirementTimes_.fill(std::numeric_limits<float>::infinity());
    strategy_.setMinimumStops(config_.strategyMinimumStops);
    reader_.setStrategyMinimumStops(config_.strategyMinimumStops);
    strategy_.setTeamColorOverrides(config_.teamColorOverrides);
    reader_.setTeamColorOverrides(config_.teamColorOverrides);
    strategyThread_ = std::thread(&Engine::strategyLoop, this);
    enqueueLiveStrategyWork({StrategyWorkKind::Reset, liveStrategyGeneration_,
                             2025, config_.strategyMinimumStops, false, {}});
    writer_.setRecordingScopes(config_.recordingScopes);
    writer_.setRecordingDiscard(config_.recordingDiscard);
    writer_.setLogging(config.loggingEnabled, config.outputDirectory);
    TRACE("Engine ctor: writer_.setLogging done");
    pairServer_.setDriverLapHistoryCallback([this](int carIdx) {
        return driverLapHistoryJson(carIdx);
    });
    pairServer_.setAnalysisMapCallback(
        [this](const std::string& layer, int currentLap, int comparisonLap,
               int currentDriver, int comparisonDriver, bool dark,
               const std::string& currentColor, const std::string& comparisonColor) {
            return playerAnalysisMapJson(layer, currentLap, comparisonLap, currentDriver,
                                         comparisonDriver, dark, currentColor, comparisonColor);
        });
    pairServer_.configure({config.pairPort, config.pairName,
                           config.pairStateJson, config.pairEnabled},
        [this](const std::string& publicJson,
               const std::string& persistedJson) {
            if (sink_) sink_->onPairState(publicJson, persistedJson);
        },
        [this](uint32_t streamMask, const std::vector<uint8_t>& v6Types,
               bool refreshSnapshot) {
            setPairDataRequirements(streamMask, v6Types, refreshSnapshot);
        },
        [this](int currentLap, int comparisonLap, bool sectorDelta,
               int currentDriver, int comparisonDriver) {
            return playerLapDeltaJson(currentLap, comparisonLap, sectorDelta,
                                      currentDriver, comparisonDriver);
        },
        [this](int lapNum, const std::vector<std::string>& channels, int driverIndex) {
            return playerPhoneLapDataJson(lapNum, channels, false, driverIndex);
        },
        [this](int driverIndex) {
            return playerPhoneDriverLapsJson(driverIndex);
        },
        [this](int currentLap, int comparisonLap, int currentDriver, int comparisonDriver) {
            return playerBrakingZonesJson(currentLap, comparisonLap,
                                          currentDriver, comparisonDriver);
        },
        [this](const std::string& message) {
            if (sink_) sink_->onPairDiagnostic(message);
        });
    emitRow(parser_.statusRow());
    TRACE("Engine ctor: emitRow(statusRow) done");
}

Engine::~Engine() {
    // First: the receive thread calls into everything torn down below.
    udp_.stop();
    // Its thread reads liveV6_ and emits through the sink.
    trackMapTracker_.reset();
    pairServer_.stop(false);
    stopPlaybackThread();
    stopStrategyThread();
    liveV6_.reset();
    writer_.closeActiveStream("shutdown");
}

void Engine::emitRow(const std::string& json) {
    const uint8_t type = rowTypeOf(json);
    if (RecordStream::isRecordRow(type)) {
        std::vector<uint8_t> records;
        {
            std::lock_guard<std::mutex> lk(recordsMutex_);
            records_.addJson(json);
            records_.take(records);
        }
        emitRecords(records);
        return;
    }
    if (json.starts_with("{\"type\":\"timeline_reset\"")) clearRecords();
    const uint16_t format = emittedFormat_.load(std::memory_order_acquire);
    if (format != 0 && type == 8) {
        const auto overrides = std::atomic_load_explicit(
            &teamColorOverrides_, std::memory_order_acquire);
        const std::string resolved = applyTeamColorsToParticipantsJson(
            json, format, overrides ? *overrides : TeamColorOverrides{});
        pairServer_.publishRow(resolved);
        if (sink_) sink_->onRow(resolved);
        return;
    }
    pairServer_.publishRow(json);
    if (sink_) sink_->onRow(json);
}

void Engine::emitRows(const std::vector<std::string>& rows) {
    if (rows.empty()) return;
    std::vector<std::string> resolvedRows;
    resolvedRows.reserve(rows.size());
    std::vector<uint8_t> records;
    const uint16_t format = emittedFormat_.load(std::memory_order_acquire);
    const auto overrides = std::atomic_load_explicit(
        &teamColorOverrides_, std::memory_order_acquire);
    {
        std::lock_guard<std::mutex> lk(recordsMutex_);
        for (const auto& row : rows) {
            const uint8_t type = rowTypeOf(row);
            if (RecordStream::isRecordRow(type)) {
                records_.addJson(row);
                continue;
            }
            if (row.starts_with("{\"type\":\"timeline_reset\"")) records_.clear();
            if (format != 0 && type == 8) {
                resolvedRows.push_back(applyTeamColorsToParticipantsJson(
                    row, format, overrides ? *overrides : TeamColorOverrides{}));
            } else {
                resolvedRows.push_back(row);
            }
        }
        records_.take(records);
    }
    for (const auto& row : resolvedRows) pairServer_.publishRow(row);
    if (sink_ && !resolvedRows.empty()) sink_->onRows(resolvedRows);
    emitRecords(records);
}

void Engine::emitBinary(const uint8_t* data, size_t length) {
    std::vector<uint8_t> records;
    {
        std::lock_guard<std::mutex> lk(recordsMutex_);
        records_.addBinary(data, length);
        records_.take(records);
    }
    emitRecords(records);
}

void Engine::emitRecords(const std::vector<uint8_t>& records) {
    if (records.empty()) return;
    pairServer_.publishBinary(records.data(), records.size());
    if (sink_) sink_->onBinary(records.data(), records.size());
}

void Engine::clearRecords() {
    std::lock_guard<std::mutex> lk(recordsMutex_);
    records_.clear();
}

void Engine::restateRecords(uint32_t rowMask, float time) {
    std::vector<uint8_t> records;
    {
        std::lock_guard<std::mutex> lk(recordsMutex_);
        records_.restate(rowMask, time);
        records_.take(records);
    }
    emitRecords(records);
}

void Engine::trackLiveLapsLocked(uint8_t type, const std::string& row, float rowTime,
                                 std::vector<std::string>& out) {
    constexpr double kMissing = std::numeric_limits<double>::quiet_NaN();
    const auto optionalInt = [&](std::string_view key) -> std::optional<int> {
        const double value = scanJsonNumber(row, key, kMissing);
        if (!std::isfinite(value)) return std::nullopt;
        return static_cast<int>(value);
    };
    if (type == 5) {
        if (const auto sessionType = optionalInt("\"session_type\":"))
            liveLaps_.setSessionType(*sessionType);
        const double trackLength = scanJsonNumber(row, "\"track_length_m\":", kMissing);
        if (std::isfinite(trackLength)) liveLaps_.setTrackLength(static_cast<float>(trackLength));
        return;
    }
    if (type == 2) {
        const double fuel = scanJsonNumber(row, "\"fuel_kg\":", kMissing);
        if (liveLaps_.onStatus(rowTime, optionalInt("\"tyre_compound\":"),
                               optionalInt("\"visual_compound\":"),
                               optionalInt("\"tyre_age_laps\":"),
                               std::isfinite(fuel) ? std::optional<double>(fuel) : std::nullopt))
            liveLapStateDirty_ = true;
        return;
    }
    if (type != 4) return;
    LapRow lap;
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(lap, row)) return;
    if (liveLaps_.onLap(lap)) liveLapStateDirty_ = true;
    out.push_back(liveLaps_.deltaJson(rowTime));
}

bool Engine::pairStart(std::string* errorOut) {
    return pairServer_.start(errorOut);
}

void Engine::pairStop(bool persistDisabled) {
    pairServer_.stop(persistDisabled);
}

void Engine::pairOpenWindow() { pairServer_.openPairingWindow(); }
void Engine::pairCloseWindow() { pairServer_.closePairingWindow(); }
void Engine::pairRespond(bool approve) { pairServer_.respondToPairing(approve); }

void Engine::pairRemoveDevice(const std::string& id) {
    pairServer_.removeDevice(id);
}

std::string Engine::pairStateJson() const {
    return pairServer_.publicStateJson();
}

std::string Engine::pairPersistedStateJson() const {
    return pairServer_.persistedStateJson();
}

// ── Live ─────────────────────────────────────────────────────────────────────

bool Engine::startUdp() {
    TRACE("Engine::startUdp: start");
    std::lock_guard<std::mutex> control(udpControlMutex_);
    bool ok = udp_.start(config_.port, config_.bindAddress,
                      [this](const uint8_t* d, int n) { onDatagram(d, n); },
                      config_.udpForwardTargets);
    TRACE("Engine::startUdp: udp_.start returned");
    return ok;
}

bool Engine::restartUdp(uint16_t port, const std::string& bindAddress,
                        std::vector<UdpForwardTarget> forwardTargets) {
    std::lock_guard<std::mutex> control(udpControlMutex_);
    udp_.stop();
    config_.port              = port;
    config_.bindAddress       = bindAddress;
    config_.udpForwardTargets = std::move(forwardTargets);
    return udp_.start(config_.port, config_.bindAddress,
                      [this](const uint8_t* d, int n) { onDatagram(d, n); },
                      config_.udpForwardTargets);
}

void Engine::stopUdp() {
    std::lock_guard<std::mutex> control(udpControlMutex_);
    udp_.stop();
}

std::string Engine::udpLastError() const {
    auto lk = lockUnlessBusy(mutex_);
    std::lock_guard<std::mutex> cached(diagnosticSnapshotMutex_);
    if (lk.owns_lock()) lastUdpError_ = udp_.lastError();
    return lastUdpError_;
}

void Engine::rewindLiveTimeline(float sessionTime, uint16_t format) {
    // The V6 writer takes the FLBK rewind itself, in packet order (onDatagram).
    if (liveV6_) liveV6_->invalidateReads();
    StrategyWork rollback;
    rollback.kind = StrategyWorkKind::Rollback;
    rollback.generation = ++liveStrategyGeneration_;
    rollback.format = format;
    rollback.minimumStops = config_.strategyMinimumStops;
    rollback.rebuildThrough = sessionTime;
    enqueueLiveStrategyWork(std::move(rollback));
    liveLatestRows_[kStrategyRowType].clear();
    lastStrategyJson_.clear();

    // State rows newer than the target must not leak back into a page restored
    // after the rewind. The next packet of each family states it again.
    for (size_t typeIndex = 1; typeIndex < liveLatestRows_.size(); ++typeIndex) {
        const auto type = static_cast<uint8_t>(typeIndex);
        if (!((kHistoricalRowMask | kStrategyDependencyMask) & (1u << type))) continue;
        auto& latest = liveLatestRows_[typeIndex];
        if (!latest.empty() && scanJsonNumber(latest, "\"session_time\":", -1.0) > sessionTime)
            latest.clear();
    }
    // Laps that started after the target are gone; the one holding it is the
    // current lap again.
    for (auto lap = liveLapStarts_.begin(); lap != liveLapStarts_.end();)
        lap = lap->second > sessionTime ? liveLapStarts_.erase(lap) : std::next(lap);
    liveLapNum_ = liveLapStarts_.empty() ? 0 : liveLapStarts_.rbegin()->first;
    liveLapStart_ = liveLapStarts_.empty() ? 0.0f : liveLapStarts_.rbegin()->second;
    liveLapMeasures_.rewind(sessionTime);
    if (liveLaps_.rewind(sessionTime)) liveLapStateDirty_ = true;
    {
        char row[96];
        std::snprintf(row, sizeof(row), "{\"type\":\"truncate_after\",\"session_time\":%.9g}",
                      static_cast<double>(sessionTime));
        emitRow(row);
    }
    liveSessionTime_ = sessionTime;
    for (float& retirementTime : liveRetirementTimes_)
        if (retirementTime > sessionTime)
            retirementTime = std::numeric_limits<float>::infinity();
    noteHostTimelineMovedLocked(sessionTime);
}

void Engine::resetLiveSessionHistoryLocked() {
    liveLatestRows_ = {};
    writer_.resetSession();
    if (liveV6_) liveV6_->invalidateReads();
    liveLapStarts_.clear();
    liveLapMeasures_.clear();
    liveLaps_.reset();
    liveLapStateDirty_ = true;
    clearRecords();
    liveRetirementTimes_.fill(std::numeric_limits<float>::infinity());
    liveSessionTime_ = 0.0f;
    liveLapStart_ = 0.0f;
    liveLapNum_ = 0;
    noteHostTimelineMovedLocked(0.0f);
}

void Engine::enqueueLiveStrategyWork(StrategyWork work) {
    work.queuedAtMs = steadyClockMilliseconds();
    size_t incomingJsonBytes = 0;
    for (const auto& row : work.rows)
        if (row.json) incomingJsonBytes += row.json->size();
    strategyInputRowsEnqueued_.fetch_add(work.rows.size(), std::memory_order_relaxed);
    strategyInputJsonBytesEnqueued_.fetch_add(incomingJsonBytes, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(strategyWorkMutex_);
        if (strategyStop_) return;
        const auto updateQueuePeaks = [this] {
            size_t rows = 0;
            size_t retainedBytes = 0;
            for (const auto& queued : strategyWorkQueue_) {
                rows += queued.rows.size();
                retainedBytes += queued.rows.capacity() * sizeof(LiveJsonHistoryRow) +
                    queued.playbackPath.capacity() + 1;
                for (const auto& row : queued.rows)
                    if (row.json) retainedBytes += row.json->capacity() + 1;
            }
            updateAtomicMaximum(strategyPeakQueuedRows_, rows);
            updateAtomicMaximum(strategyPeakQueuedRetainedBytes_, retainedBytes);
        };
        // Rollback needs the preceding inputs and checkpoints, even when the
        // worker is behind UDP. Preserve that prefix and process it in order.
        // Only a reset supersedes all queued work from the old live session.
        // Playback rebuilds are also latest-only: a newer seek must not wait
        // behind reconstruction for a cursor that can no longer be displayed.
        if (work.kind == StrategyWorkKind::Reset ||
            work.kind == StrategyWorkKind::PlaybackRebuild) {
            strategyWorkQueue_.erase(
                std::remove_if(strategyWorkQueue_.begin(), strategyWorkQueue_.end(),
                    [&](const StrategyWork& queued) {
                        return work.kind == StrategyWorkKind::PlaybackRebuild
                            ? queued.kind == StrategyWorkKind::PlaybackRebuild &&
                                queued.generation < work.generation
                            : queued.kind != StrategyWorkKind::PlaybackRebuild &&
                                queued.generation < work.generation;
                    }),
                strategyWorkQueue_.end());
        }
        if (work.kind == StrategyWorkKind::Update &&
            !strategyWorkQueue_.empty() &&
            strategyWorkQueue_.back().kind == StrategyWorkKind::Update &&
            strategyWorkQueue_.back().generation == work.generation) {
            auto& pending = strategyWorkQueue_.back();
            for (auto& incoming : work.rows) {
                const uint8_t incomingType = incoming.json
                    ? rowTypeOf(*incoming.json) : 0;
                // Race events are edge-triggered and must never be coalesced.
                if (incomingType != 6) {
                    auto previous = std::find_if(pending.rows.rbegin(), pending.rows.rend(),
                        [&](const LiveJsonHistoryRow& row) {
                            return row.json && rowTypeOf(*row.json) == incomingType;
                        });
                    if (previous != pending.rows.rend()) {
                        const bool crossedLap = incomingType == 4 &&
                            scanJsonNumber(*previous->json, "\"lap_num\":", -1) !=
                            scanJsonNumber(*incoming.json, "\"lap_num\":", -1);
                        if (!crossedLap) {
                            *previous = std::move(incoming);
                            continue;
                        }
                    }
                }
                pending.rows.push_back(std::move(incoming));
            }
            pending.format = work.format;
            pending.minimumStops = work.minimumStops;
            pending.forceSnapshot = pending.forceSnapshot || work.forceSnapshot;
            updateQueuePeaks();
            strategyWorkCv_.notify_one();
            return;
        }
        strategyWorkQueue_.push_back(std::move(work));
        updateQueuePeaks();
    }
    strategyWorkCv_.notify_one();
}

void Engine::strategyLoop() {
    detail::StrategyRollback liveRollback;
    auto& liveStrategy = liveRollback.processor();
    const auto publishMemoryStats = [&] {
        const auto rollback = liveRollback.memoryStats();
        std::lock_guard<std::mutex> lock(strategyMemoryStatsMutex_);
        publishedLiveStrategyMemoryStats_ = liveStrategy.memoryStats();
        publishedStrategyRollbackMemoryStats_ = {
            rollback.retainedBytes, rollback.checkpoints, rollback.rows,
            rollback.rollbacks, rollback.replayedRows, rollback.fallbacks};
    };
    TnrdReader playbackReader;
    std::string playbackReaderPath;
    uint64_t activeGeneration = 0;
    auto lastPublished = std::chrono::steady_clock::time_point::min();

    for (;;) {
        std::deque<StrategyWork> work;
        {
            std::unique_lock<std::mutex> lock(strategyWorkMutex_);
            strategyWorkCv_.wait(lock, [this] {
                return strategyStop_ || !strategyWorkQueue_.empty();
            });
            if (strategyStop_ && strategyWorkQueue_.empty()) return;
            work.swap(strategyWorkQueue_);
        }

        size_t activeRows = 0;
        size_t activeJsonBytes = 0;
        size_t activeRetainedBytes = 0;
        for (const auto& item : work) {
            activeRows += item.rows.size();
            activeRetainedBytes += item.rows.capacity() * sizeof(LiveJsonHistoryRow) +
                item.playbackPath.capacity() + 1;
            for (const auto& row : item.rows) {
                if (!row.json) continue;
                activeJsonBytes += row.json->size();
                activeRetainedBytes += row.json->capacity() + 1;
            }
        }
        strategyActiveWorkItems_.store(work.size(), std::memory_order_relaxed);
        strategyActiveRows_.store(activeRows, std::memory_order_relaxed);
        strategyActiveJsonBytes_.store(activeJsonBytes, std::memory_order_relaxed);
        strategyActiveRetainedBytes_.store(activeRetainedBytes, std::memory_order_relaxed);

        bool changed = false;
        bool forceSnapshot = false;
        for (auto& item : work) {
            size_t processedJsonBytes = 0;
            for (const auto& row : item.rows)
                if (row.json) processedJsonBytes += row.json->size();
            strategyRowsProcessed_.fetch_add(item.rows.size(), std::memory_order_relaxed);
            strategyJsonBytesProcessed_.fetch_add(processedJsonBytes, std::memory_order_relaxed);
            if (item.kind == StrategyWorkKind::PlaybackRebuild) {
                const auto cancelled = [this, generation = item.generation,
                                        seekRequestId = item.seekRequestId] {
                    return playbackStrategyGeneration_.load(std::memory_order_acquire) != generation ||
                        (seekRequestId != 0 && latestSeekRequestId_.load(std::memory_order_acquire) != seekRequestId);
                };
                if (cancelled()) continue;

                if (playbackReaderPath != item.playbackPath) {
                    playbackReader.close();
                    HeaderRow header;
                    if (!playbackReader.load(item.playbackPath, header)) {
                        playbackReaderPath.clear();
                        std::lock_guard<std::mutex> lock(mutex_);
                        if (playbackStrategyPendingGeneration_ == item.generation) {
                            playbackStrategyPending_ = false;
                            playbackStrategyPendingRows_.clear();
                        }
                        continue;
                    }
                    playbackReaderPath = item.playbackPath;
                }
                playbackReader.setStrategyMinimumStops(item.minimumStops);
                const auto teamColors = std::atomic_load_explicit(
                    &teamColorOverrides_, std::memory_order_acquire);
                playbackReader.setTeamColorOverrides(
                    teamColors ? *teamColors : TeamColorOverrides{});

                StrategyProcessor rebuilt;
                // An exception escaping this thread would abort the process
                // (on a phone, the whole app), so a failed rebuild only drops
                // this snapshot; the next seek or setting change retries.
                try {
                    (void)playbackReader.strategySnapshotAt(
                        item.rebuildThrough, &rebuilt, cancelled);
                } catch (const std::exception& error) {
                    std::fprintf(stderr, "[strategy] playback rebuild failed: %s\n", error.what());
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (playbackStrategyPendingGeneration_ == item.generation) {
                        playbackStrategyPending_ = false;
                        playbackStrategyPendingRows_.clear();
                    }
                    continue;
                }
                if (cancelled()) continue;

                std::string json;
                bool emit = false;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (!inPlayback_.load() || !playbackStrategyPending_ ||
                        playbackStrategyPendingGeneration_ != item.generation ||
                        playbackStrategyGeneration_.load(std::memory_order_acquire) != item.generation ||
                        (item.seekRequestId != 0 &&
                         (latestSeekRequestId_.load(std::memory_order_acquire) != item.seekRequestId ||
                          appliedSeekRequestId_ != item.seekRequestId))) {
                        continue;
                    }
                    // Playback may already have advanced beyond the requested
                    // cursor. Fold every dependency row delivered since the
                    // rebuild was queued into the new processor before making
                    // it authoritative, so the asynchronous result never
                    // rewinds Strategy relative to the playhead.
                    for (const auto& row : playbackStrategyPendingRows_)
                        rebuilt.ingestJson(row);
                    playbackStrategyPendingRows_.clear();
                    strategy_ = std::move(rebuilt);
                    json = strategy_.snapshotJson();
                    strategySnapshotsGenerated_.fetch_add(1, std::memory_order_relaxed);
                    strategySnapshotJsonBytesGenerated_.fetch_add(json.size(), std::memory_order_relaxed);
                    strategyLastSnapshotJsonBytes_.store(json.size(), std::memory_order_relaxed);
                    strategyLastSnapshotJsonCapacityBytes_.store(json.capacity() + 1, std::memory_order_relaxed);
                    updateAtomicMaximum(strategyPeakSnapshotJsonBytes_, json.size());
                    liveLatestRows_[kStrategyRowType] = json;
                    lastStrategyJson_ = json;
                    playbackStrategyPending_ = false;
                    emit = (consumerRowMask_ & kStrategyRowBit) != 0;
                }
                if (emit) {
                    strategySnapshotsEmitted_.fetch_add(1, std::memory_order_relaxed);
                    emitRow(json);
                }
                continue;
            }
            if (item.generation < activeGeneration) continue;
            if (item.kind == StrategyWorkKind::Reset ||
                (item.generation > activeGeneration &&
                 item.kind != StrategyWorkKind::Rollback)) {
                liveRollback.reset();
            }
            activeGeneration = item.generation;
            const auto teamColors = std::atomic_load_explicit(
                &teamColorOverrides_, std::memory_order_acquire);
            const auto configure = [&] {
                liveStrategy.setFormat(item.format);
                liveStrategy.setTeamColorOverrides(
                    teamColors ? *teamColors : TeamColorOverrides{});
                liveStrategy.setMinimumStops(item.minimumStops);
            };
            configure();
            if (item.kind == StrategyWorkKind::Rollback) {
                if (!liveRollback.rollback(item.rebuildThrough)) {
                    // A rewind deeper than the journal replays the session
                    // from the live V6 store, as a V6 recording's playback
                    // rebuild does.
                    liveRollback.reset();
                    configure();
                    StrategyProcessor rebuilt;
                    if (liveV6_ && liveV6_->rebuildStrategy(item.rebuildThrough, item.minimumStops,
                            teamColors ? *teamColors : TeamColorOverrides{}, rebuilt)) {
                        liveRollback.adopt(std::move(rebuilt), item.rebuildThrough);
                    }
                }
                // A checkpoint may have been saved before a settings change.
                configure();
                liveRollback.configurationChanged();
                changed = true;
                forceSnapshot = true;
            }
            if (item.kind == StrategyWorkKind::Configure)
                liveRollback.configurationChanged();
            if (item.rows.size() > 1) {
                std::stable_sort(item.rows.begin(), item.rows.end(),
                    [](const LiveJsonHistoryRow& a, const LiveJsonHistoryRow& b) {
                        return a.sequence < b.sequence;
                    });
            }
            for (const auto& row : item.rows) {
                liveRollback.ingest(row.sessionTime, row.json);
                changed = true;
            }
            forceSnapshot = forceSnapshot || item.forceSnapshot;
            if (item.kind == StrategyWorkKind::Configure) changed = true;
        }
        publishMemoryStats();
        strategyActiveWorkItems_.store(0, std::memory_order_relaxed);
        strategyActiveRows_.store(0, std::memory_order_relaxed);
        strategyActiveJsonBytes_.store(0, std::memory_order_relaxed);
        strategyActiveRetainedBytes_.store(0, std::memory_order_relaxed);

        bool visible = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            visible = !inPlayback_.load() &&
                activeGeneration == liveStrategyGeneration_ &&
                (consumerRowMask_ & kStrategyRowBit) != 0;
        }
        const auto now = std::chrono::steady_clock::now();
        if (!changed || !visible) continue;
        if (!forceSnapshot &&
            lastPublished != std::chrono::steady_clock::time_point::min() &&
            now - lastPublished < kStrategyPublishInterval) {
            // This is the Strategy worker, never the UDP thread. Waiting here
            // provides a true trailing-edge publish: the last update before a
            // pause is not silently discarded merely because it arrived inside
            // the display cadence window. New UDP work coalesces in the queue.
            std::this_thread::sleep_until(lastPublished + kStrategyPublishInterval);
        }

        std::string json = liveRollback.snapshotJson();
        publishMemoryStats();
        strategySnapshotsGenerated_.fetch_add(1, std::memory_order_relaxed);
        strategySnapshotJsonBytesGenerated_.fetch_add(json.size(), std::memory_order_relaxed);
        strategyLastSnapshotJsonBytes_.store(json.size(), std::memory_order_relaxed);
        strategyLastSnapshotJsonCapacityBytes_.store(json.capacity() + 1, std::memory_order_relaxed);
        updateAtomicMaximum(strategyPeakSnapshotJsonBytes_, json.size());
        bool emit = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!inPlayback_.load() && activeGeneration == liveStrategyGeneration_ &&
                (consumerRowMask_ & kStrategyRowBit)) {
                liveLatestRows_[kStrategyRowType] = json;
                if (forceSnapshot || json != lastStrategyJson_) {
                    lastStrategyJson_ = json;
                    emit = true;
                }
            }
        }
        if (emit) {
            strategySnapshotsEmitted_.fetch_add(1, std::memory_order_relaxed);
            emitRow(json);
        }
        lastPublished = std::chrono::steady_clock::now();
    }
}

void Engine::stopStrategyThread() {
    playbackStrategyGeneration_.fetch_add(1, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(strategyWorkMutex_);
        strategyStop_ = true;
        strategyWorkQueue_.clear();
    }
    strategyWorkCv_.notify_all();
    if (strategyThread_.joinable()) strategyThread_.join();
}

void Engine::emitStrategy(bool force) {
    std::string json = strategy_.snapshotJson();
    liveLatestRows_[kStrategyRowType] = json;
    if ((consumerRowMask_ & kStrategyRowBit) && (force || json != lastStrategyJson_)) {
        lastStrategyJson_ = json;
        emitRow(json);
    }
}

bool Engine::preparePlaybackStrategyRebuildLocked(float target, StrategyWork& work) {
    const uint64_t generation = playbackStrategyGeneration_.fetch_add(
        1, std::memory_order_acq_rel) + 1;
    playbackStrategyPendingRows_.clear();
    playbackStrategyPendingGeneration_ = generation;
    playbackStrategyPending_ = inPlayback_.load() &&
        !playbackPath_.empty() && (consumerRowMask_ & kStrategyRowBit) != 0;
    if (!playbackStrategyPending_) return false;

    work.kind = StrategyWorkKind::PlaybackRebuild;
    work.generation = generation;
    work.seekRequestId = appliedSeekRequestId_;
    work.format = emittedFormat_.load(std::memory_order_acquire);
    work.minimumStops = config_.strategyMinimumStops;
    work.rebuildThrough = target;
    work.playbackPath = playbackPath_;
    return true;
}

void Engine::requestPlaybackStrategyRebuildLocked(float target) {
    StrategyWork work;
    if (!preparePlaybackStrategyRebuildLocked(target, work)) return;
    enqueueLiveStrategyWork(std::move(work));
}

Engine::LiveDiagnostics Engine::liveDiagnostics() const {
    // Polled from Electron's main thread: a busy engine answers with the
    // previous snapshot rather than blocking it (see lastLiveDiagnostics_).
    auto lk = lockUnlessBusy(mutex_);
    std::lock_guard<std::mutex> cached(diagnosticSnapshotMutex_);
    if (!lk.owns_lock()) return lastLiveDiagnostics_;
    LiveDiagnostics snapshot = liveDiagnostics_;
    snapshot.udpRunning = udp_.isRunning();
    snapshot.inPlayback = inPlayback_.load();
    snapshot.recording = writer_.isRecording();
    snapshot.consumerRowMask = consumerRowMask_;
    snapshot.consumerHistoryMask = consumerHistoryMask_;
    snapshot.consumerWindowSeconds = consumerWindowSeconds_;
    lastLiveDiagnostics_ = snapshot;
    return snapshot;
}

Engine::LiveHistoryMemoryStats Engine::liveHistoryMemoryStats() const {
    LiveHistoryMemoryStats result;
    if (!liveV6_) return result;
    const auto writer = writer_.memoryStats();
    result.sessionRetained = writer.sessionRetained;
    result.fileAttached = writer.sessionFileAttached;
    result.builderCount = writer.v6BuilderCount;
    result.builderBytes = writer.v6BuilderPlainBytes;
    result.builderCapacityBytes = writer.v6BuilderPlainCapacityBytes;
    result.pendingLapCount = writer.v6PendingLapCount;
    result.pendingLapBytes = writer.v6PendingLapBytes;
    result.committedLapCount = writer.v6LapCount;
    result.chunkCount = writer.v6ChunkCount;
    result.chunkBytes = writer.v6MemoryChunkBytes;
    result.sharedRecords = writer.v6MemorySharedRecords;
    result.sharedBytes = writer.v6MemorySharedBytes;
    result.uncommittedLaps = writer.v6UncommittedLaps;
    result.chunkWrites = writer.v6ChunkWrites;
    result.chunkPlainBytesProcessed = writer.v6ChunkPlainBytesProcessed;
    result.chunkCompressedBytes = writer.v6ChunkCompressedBytesWritten;
    result.compressionScratchCapacityBytes = writer.v6CompressionScratchCapacityBytes;
    result.compressionContextBytes = writer.v6CompressionContextBytes;
    result.queuedJobs = writer.queuedEvents;
    result.queuedRows = writer.queuedRecordEvents;
    result.queuedRowBytes = writer.queuedJsonBytes;
    const auto reads = liveV6_->readStats();
    result.queuedReads = reads.queuedReads;
    result.imagesReceived = reads.imagesReceived;
    result.readsCompleted = reads.readsCompleted;
    result.lastImageEncodedBytes = reads.lastImageEncodedBytes;
    result.peakImageEncodedBytes = reads.peakImageEncodedBytes;
    return result;
}

Engine::StrategyMemoryStats Engine::strategyMemoryStats() const {
    StrategyMemoryStats stats;
    {
        // Polled from Electron's main thread; see liveDiagnostics().
        auto lock = lockUnlessBusy(mutex_);
        std::lock_guard<std::mutex> cached(diagnosticSnapshotMutex_);
        if (lock.owns_lock()) {
            StrategyLockedStats locked;
            locked.subscribed = (consumerRowMask_ & kStrategyRowBit) != 0;
            locked.cacheCapacityBytes = lastStrategyJson_.capacity() + 1 +
                liveLatestRows_[kStrategyRowType].capacity() + 1 +
                playbackStrategyPendingRows_.capacity() * sizeof(std::string);
            for (const auto& row : playbackStrategyPendingRows_)
                locked.cacheCapacityBytes += row.capacity() + 1;
            if (inPlayback_.load()) locked.processor = strategy_.memoryStats();
            lastStrategyLockedStats_ = std::move(locked);
        }
        stats.subscribed = lastStrategyLockedStats_.subscribed;
        stats.cacheCapacityBytes = lastStrategyLockedStats_.cacheCapacityBytes;
        if (inPlayback_.load()) stats.processor = lastStrategyLockedStats_.processor;
    }
    {
        std::lock_guard<std::mutex> lock(strategyMemoryStatsMutex_);
        if (!inPlayback_.load()) stats.processor = publishedLiveStrategyMemoryStats_;
        stats.rollback = publishedStrategyRollbackMemoryStats_;
    }
    {
        std::lock_guard<std::mutex> lock(strategyWorkMutex_);
        const uint64_t now = steadyClockMilliseconds();
        uint64_t oldest = 0;
        stats.queuedWorkItems = strategyWorkQueue_.size();
        for (const auto& work : strategyWorkQueue_) {
            stats.queuedRows += work.rows.size();
            stats.queuedRetainedBytes +=
                work.rows.capacity() * sizeof(LiveJsonHistoryRow) +
                work.playbackPath.capacity() + 1;
            for (const auto& row : work.rows) {
                if (!row.json) continue;
                stats.queuedJsonBytes += row.json->size();
                stats.queuedRetainedBytes += row.json->capacity() + 1;
            }
            if (work.queuedAtMs != 0 && (oldest == 0 || work.queuedAtMs < oldest))
                oldest = work.queuedAtMs;
        }
        if (oldest != 0 && now >= oldest) stats.oldestQueuedWorkAgeMs = now - oldest;
    }
    stats.peakQueuedRows = strategyPeakQueuedRows_.load(std::memory_order_relaxed);
    stats.peakQueuedRetainedBytes =
        strategyPeakQueuedRetainedBytes_.load(std::memory_order_relaxed);
    stats.activeWorkItems = strategyActiveWorkItems_.load(std::memory_order_relaxed);
    stats.activeRows = strategyActiveRows_.load(std::memory_order_relaxed);
    stats.activeJsonBytes = strategyActiveJsonBytes_.load(std::memory_order_relaxed);
    stats.activeRetainedBytes = strategyActiveRetainedBytes_.load(std::memory_order_relaxed);
    stats.inputRowsEnqueued = strategyInputRowsEnqueued_.load(std::memory_order_relaxed);
    stats.inputJsonBytesEnqueued =
        strategyInputJsonBytesEnqueued_.load(std::memory_order_relaxed);
    stats.rowsProcessed = strategyRowsProcessed_.load(std::memory_order_relaxed);
    stats.jsonBytesProcessed = strategyJsonBytesProcessed_.load(std::memory_order_relaxed);
    stats.snapshotsGenerated = strategySnapshotsGenerated_.load(std::memory_order_relaxed);
    stats.snapshotsEmitted = strategySnapshotsEmitted_.load(std::memory_order_relaxed);
    stats.snapshotJsonBytesGenerated =
        strategySnapshotJsonBytesGenerated_.load(std::memory_order_relaxed);
    stats.lastSnapshotJsonBytes =
        strategyLastSnapshotJsonBytes_.load(std::memory_order_relaxed);
    stats.lastSnapshotJsonCapacityBytes =
        strategyLastSnapshotJsonCapacityBytes_.load(std::memory_order_relaxed);
    stats.peakSnapshotJsonBytes =
        strategyPeakSnapshotJsonBytes_.load(std::memory_order_relaxed);
    stats.retainedBytes = stats.cacheCapacityBytes + stats.queuedRetainedBytes +
        stats.activeRetainedBytes + stats.processor.retainedBytes + stats.rollback.retainedBytes;
    return stats;
}

Engine::RuntimeMemoryStats Engine::runtimeMemoryStats() const {
    RuntimeMemoryStats stats;
    // Polled from Electron's main thread; see liveDiagnostics().
    auto lock = lockUnlessBusy(mutex_);
    std::lock_guard<std::mutex> cached(diagnosticSnapshotMutex_);
    if (!lock.owns_lock()) return lastRuntimeMemoryStats_;
    for (const auto& row : dupCache_) {
        stats.duplicateCacheUsedBytes += row.size();
        stats.duplicateCacheCapacityBytes += row.capacity() + 1;
    }
    for (size_t type = 0; type < liveLatestRows_.size(); ++type) {
        // Strategy's latest row is already included in StrategyMemoryStats.
        if (type == kStrategyRowType) continue;
        stats.latestRowCacheUsedBytes += liveLatestRows_[type].size();
        stats.latestRowCacheCapacityBytes += liveLatestRows_[type].capacity() + 1;
    }
    stats.playbackPathCapacityBytes = playbackPath_.capacity() + 1;
    stats.datagramsProcessed = runtimeDatagramsProcessed_;
    stats.datagramBytesProcessed = runtimeDatagramBytesProcessed_;
    stats.parserRowsProduced = runtimeParserRowsProduced_;
    stats.parserControlRowsProduced = runtimeParserControlRowsProduced_;
    stats.parserHotJsonRowsProduced = runtimeParserHotJsonRowsProduced_;
    stats.parserJsonBytesProduced = runtimeParserJsonBytesProduced_;
    stats.parserBinaryBytesProduced = runtimeParserBinaryBytesProduced_;
    stats.parserResultCapacityBytesAllocated = runtimeParserResultCapacityAllocated_;
    stats.lastParserResultCapacityBytes = runtimeLastParserResultCapacity_;
    stats.peakParserResultCapacityBytes = runtimePeakParserResultCapacity_;
    stats.filteredBinaryBatches = runtimeFilteredBinaryBatches_;
    stats.filteredBinaryBytesProduced = runtimeFilteredBinaryBytesProduced_;
    stats.filteredBinaryCapacityBytesAllocated = runtimeFilteredBinaryCapacityAllocated_;
    stats.lastFilteredBinaryCapacityBytes = runtimeLastFilteredBinaryCapacity_;
    stats.peakFilteredBinaryCapacityBytes = runtimePeakFilteredBinaryCapacity_;
    stats.retainedBytes = stats.duplicateCacheCapacityBytes +
        stats.latestRowCacheCapacityBytes + stats.playbackPathCapacityBytes;
    lastRuntimeMemoryStats_ = stats;
    return stats;
}

TnrdWriter::MemoryStats Engine::writerMemoryStats() const {
    return writer_.memoryStats();
}

void Engine::setDiagnosticsEnabled(bool enabled) {
    std::lock_guard<std::mutex> lk(mutex_);
    if (enabled && !liveDiagnosticsEnabled_) liveDiagnostics_ = {};
    liveDiagnosticsEnabled_ = enabled;
}

void Engine::onDatagram(const uint8_t* data, int length) {
    if (inPlayback_.load()) return;
    datagramsReceived_.fetch_add(1, std::memory_order_relaxed);

    std::lock_guard<std::mutex> lk(mutex_);
    const bool collectDiagnostics = liveDiagnosticsEnabled_;
    if (collectDiagnostics) {
        liveDiagnostics_.datagrams++;
        if (length > 0) liveDiagnostics_.bytes += static_cast<uint64_t>(length);
        liveDiagnostics_.lastDatagramLength = length;
        if (length < 29) {
            liveDiagnostics_.tooShort++;
        } else {
            const uint16_t incoming = static_cast<uint16_t>(data[0]) |
                (static_cast<uint16_t>(data[1]) << 8);
            const uint8_t packetId = data[6];
            liveDiagnostics_.lastIncomingFormat = incoming;
            liveDiagnostics_.lastPacketId = packetId;
            liveDiagnostics_.packetIds[packetId <= 16 ? packetId : 17]++;
            if (incoming == 2024) liveDiagnostics_.format2024++;
            else if (incoming == 2025) liveDiagnostics_.format2025++;
            else if (incoming == 2026) liveDiagnostics_.format2026++;
            else liveDiagnostics_.unsupportedFormat++;
        }
    }
    std::string ts = isoTimestamp();

    // Only touch the recording pipeline when it records or keeps the live
    // session (TnrdWriter::setRetainSession). Otherwise this skips a full
    // datagram copy + per-row json enqueue + disk-thread wakeup per packet.
    const bool recording   = writer_.isRecording();
    // The pipeline's V6 writer keeps every family for every car, the hot rows
    // included as JSON (their all-car arrays exist only there). Without it the
    // hot rows are never serialised to JSON at all unless a consumer asked
    // for them (config_.hotRowsAsJson), and packet bodies no consumer or
    // Strategy reads are skipped.
    const bool fullParse   = recording || writer_.retainsSession();
    const bool wantHotJson = fullParse || config_.hotRowsAsJson;
    const uint32_t parserMask = fullParse ? 0xFFFFFFFFu : consumerRowMask_ | kStrategyDependencyMask;
    Parser::Result r = parser_.feed(data, length, ts, wantHotJson, parserMask);
    size_t parserJsonBytes = 0;
    size_t parserResultCapacity =
        r.rows.capacity() * sizeof(std::string) +
        r.control.capacity() * sizeof(std::string) +
        r.hotJson.capacity() * sizeof(std::string) +
        r.binary.capacity();
    const auto countParserStrings = [&](const std::vector<std::string>& rows) {
        for (const auto& row : rows) {
            parserJsonBytes += row.size();
            parserResultCapacity += row.capacity() + 1;
        }
    };
    countParserStrings(r.rows);
    countParserStrings(r.control);
    countParserStrings(r.hotJson);
    ++runtimeDatagramsProcessed_;
    if (length > 0) runtimeDatagramBytesProcessed_ += static_cast<uint64_t>(length);
    runtimeParserRowsProduced_ += r.rows.size();
    runtimeParserControlRowsProduced_ += r.control.size();
    runtimeParserHotJsonRowsProduced_ += r.hotJson.size();
    runtimeParserJsonBytesProduced_ += parserJsonBytes;
    runtimeParserBinaryBytesProduced_ += r.binary.size();
    runtimeParserResultCapacityAllocated_ += parserResultCapacity;
    runtimeLastParserResultCapacity_ = parserResultCapacity;
    runtimePeakParserResultCapacity_ = std::max(
        runtimePeakParserResultCapacity_, parserResultCapacity);
    if (r.format != 0) emittedFormat_.store(r.format, std::memory_order_release);
    if (r.format != 0) liveStrategyFormat_ = r.format;
    if (r.format != 0) pairServer_.noteSession(r.sessionUid);
    if (collectDiagnostics) {
        liveDiagnostics_.lastSessionTime = r.sessionTime;
        liveDiagnostics_.rowsProduced += static_cast<uint64_t>(r.rows.size());
        liveDiagnostics_.binaryBytesProduced += static_cast<uint64_t>(r.binary.size());
    }

    for (const auto& c : r.control) emitRow(c);
    if (r.dropped) {
        if (collectDiagnostics) liveDiagnostics_.parserDropped++;
        return;
    }
    if (collectDiagnostics) {
        liveDiagnostics_.accepted++;
        if (r.rows.empty() && r.binary.empty() && r.control.empty())
            liveDiagnostics_.noOutput++;
    }

    // Every packet header carries m_sessionUID (F1 24, F1 25 and the 2026
    // Season Pack). A new UID is a new session whose times restart near zero.
    // The rewind path below cannot trim the old session for it, because no
    // old lap starts that early, so drop the old history here. A zero UID
    // identifies no session: the game sends it around a session's start and
    // interleaves it with the real UID after SEND (seen in F1 25 2026
    // captures), so it must neither reset history nor become the identity.
    if (r.format != 0 && r.sessionUid != 0) {
        const bool newSession = liveSessionUid_ != 0 && r.sessionUid != liveSessionUid_;
        if (liveSessionUidKnown_) {
            if (newSession) resetLiveSessionHistoryLocked();
        } else if (newSession || r.sessionTime < liveLaps_.latestTime() - 0.2f) {
            // The first packet since a recording was open. Loading one drops
            // everything live except the laps, which stay in case their
            // session goes on. It did not, or it went back in the meantime.
            if (newSession) liveLaps_.reset();
            else liveLaps_.rewind(r.sessionTime);
            liveLapStateDirty_ = true;
        }
        liveSessionUid_ = r.sessionUid;
        liveSessionUidKnown_ = true;
    }

    const float timelineTime = r.rewindSessionTime.value_or(r.sessionTime);
    if (std::isfinite(timelineTime) && timelineTime >= 0.0f) {
        // Prefer FLBK's exact target. If the event is absent/lost, retain the
        // session-time regression detector with a grace window for slightly
        // stale packets delivered after a pause or scheduling stall.
        if (r.rewindSessionTime || timelineTime < liveSessionTime_ - 0.2f)
            rewindLiveTimeline(timelineTime, r.format);
        else
            liveSessionTime_ = std::max(liveSessionTime_, timelineTime);
    }

    // RTMT is a state transition, not a repeatable notification: a car can
    // retire only once on a surviving timeline. Filter repeats before they
    // reach recording, live history, Strategy, paired clients, or the UI.
    r.rows.erase(std::remove_if(r.rows.begin(), r.rows.end(),
        [this](const std::string& row) {
            if (rowTypeOf(row) != 6 ||
                row.find("\"code\":\"RTMT\"") == std::string::npos) return false;
            const int carIdx = static_cast<int>(scanJsonNumber(
                row, "\"car_idx\":", -1.0));
            const float rowTime = static_cast<float>(scanJsonNumber(
                row, "\"session_time\":", -1.0));
            if (carIdx < 0 || carIdx >= static_cast<int>(liveRetirementTimes_.size()) ||
                !std::isfinite(rowTime) || rowTime < 0.0f) return false;
            if (std::isfinite(liveRetirementTimes_[carIdx])) return true;
            liveRetirementTimes_[carIdx] = rowTime;
            return false;
        }), r.rows.end());

    // One V6 writer takes each packet once: it holds the live session in
    // memory where that is retained, and records it while logging is on.
    if (fullParse) {
        if (r.rewindSessionTime) writer_.rewind(*r.rewindSessionTime);
        writer_.notePacket(r.format, r.packetId, timelineTime, data, length);
        for (const auto& row : r.rows)    writer_.record(row, timelineTime);
        for (const auto& hj  : r.hotJson) writer_.record(hj, timelineTime);
    }

    // Keep one native latest-state row even while its page is hidden, then only
    // forward subscribed families. Recording above remains completely unmasked.
    bool strategyInput = false;
    std::vector<LiveJsonHistoryRow> strategyRows;
    std::vector<std::string> outRows;
    std::vector<std::string> lapRows;
    bool lapHistoryChanged = false;
    if (r.format != 0 && r.sessionUid != liveLapHistorySessionUid_) {
        liveLapHistoryRows_ = {};
        liveLapHistorySessionUid_ = r.sessionUid;
        lapHistoryChanged = true;
    }
    for (const auto& row : r.rows) {
        const uint8_t type = rowTypeOf(row);
        if (type == 14) {
            // The game resends each car's history continuously; it only
            // differs when a lap or sector has been completed.
            const int carIdx = static_cast<int>(scanJsonNumber(row, "\"car_idx\":", -1.0));
            if (carIdx >= 0 && carIdx < static_cast<int>(liveLapHistoryRows_.size()) &&
                liveLapHistoryRows_[carIdx] != row) {
                liveLapHistoryRows_[carIdx] = row;
                lapHistoryChanged = true;
            }
        }
        const bool isStrategyInput = (kStrategyDependencyMask & (1u << type)) != 0;
        strategyInput = strategyInput || isStrategyInput;
        const float rowTime = static_cast<float>(scanJsonNumber(
            row, "\"session_time\":", r.sessionTime));
        if (type == 5) {
            trackMapTracker_->noteLiveSession(r.sessionUid,
                static_cast<int>(scanJsonNumber(row, "\"track_id\":", -1.0)),
                scanJsonNumber(row, "\"track_length_m\":", 0.0));
        } else if (type == 7) {
            trackMapTracker_->noteLiveTiming(row);
        }
        if (type == 2 || type == 4 || type == 5) trackLiveLapsLocked(type, row, rowTime, lapRows);
        if (type == 2 || type == 4) {
            const int car = static_cast<int>(scanJsonNumber(row, "\"player_idx\":", -1.0));
            constexpr double kMissing = std::numeric_limits<double>::quiet_NaN();
            if (type == 2) {
                liveLapMeasures_.addStatus(car, {rowTime,
                    scanJsonNumber(row, "\"ers_deployed_j\":", kMissing),
                    scanJsonNumber(row, "\"ers_harvested_mguk_j\":", kMissing),
                    scanJsonNumber(row, "\"ers_harvested_mguh_j\":", kMissing),
                    scanJsonNumber(row, "\"fuel_kg\":", kMissing)});
            } else {
                liveLapMeasures_.addLap(car, rowTime,
                    static_cast<int>(scanJsonNumber(row, "\"lap_num\":", 0.0)),
                    scanJsonNumber(row, "\"current_lap_ms\":", 0.0));
            }
        }
        if (config_.binaryPlayback && type == 4) {
            const int nextLap = static_cast<int>(scanJsonNumber(
                row, "\"lap_num\":", liveLapNum_));
            const double currentLapMs = scanJsonNumber(
                row, "\"current_lap_ms\":", 0.0);
            const float nextLapStart = rowTime >= 0.0f && currentLapMs >= 0.0
                ? rowTime - static_cast<float>(currentLapMs / 1000.0)
                : rowTime;
            if (nextLap > 0 && nextLap != liveLapNum_ &&
                (liveLapStarts_.empty() || nextLap > liveLapStarts_.rbegin()->first))
                liveLapStarts_[nextLap] = nextLapStart;
            if (nextLap > 0) liveLapNum_ = nextLap;
            if (nextLapStart >= 0.0f) {
                liveLapStart_ = nextLapStart;
                if (const auto lap = liveLapStarts_.find(liveLapNum_); lap != liveLapStarts_.end())
                    lap->second = nextLapStart;
            }
        }
        if (isStrategyInput && rowTime >= 0.0f) {
            strategyRows.push_back({rowTime, ++liveStrategySequence_,
                                    std::make_shared<const std::string>(row)});
        }
        // A live race event carries the lap the streamed car was on when it
        // happened, so a phone replaying the paired event backlog can file
        // each event under its own lap rather than the lap it received it on.
        // Recording above keeps the row as the game produced it.
        static constexpr std::string_view kRaceEventPrefix = "{\"type\":\"race_event\"";
        const std::string* out = &row;
        std::string stamped;
        if (type == 6 && config_.binaryPlayback && row.starts_with(kRaceEventPrefix)) {
            stamped.reserve(row.size() + 16);
            stamped.append(kRaceEventPrefix);
            stamped.append(",\"lap_num\":").append(std::to_string(liveLapNum_));
            stamped.append(row, kRaceEventPrefix.size());
            out = &stamped;
        }
        if (type < liveLatestRows_.size()) liveLatestRows_[type] = *out;
        if (r.rewindSessionTime || type == 0 || (consumerRowMask_ & (1u << type)))
            outRows.push_back(*out);
    }
    if (liveLapStateDirty_) {
        liveLapStateDirty_ = false;
        outRows.push_back(liveLaps_.stateJson(liveSessionTime_));
    }
    for (auto& row : lapRows) outRows.push_back(std::move(row));
    if (lapHistoryChanged && lapHistoryCar_ >= 0) {
        if (std::string row = lapHistoryRowLocked(false); !row.empty()) outRows.push_back(std::move(row));
    }
    if (liveLapMeasures_.revision() != sentLiveLapMeasuresRevision_ ||
        hasMguh(parser_.displayFormat()) != sentLiveLapMeasuresMguh_) {
        if (std::string row = lapMeasuresRowLocked(false); !row.empty()) outRows.push_back(std::move(row));
    }
    emitRows(outRows);
    if (strategyInput) {
        enqueueLiveStrategyWork({StrategyWorkKind::Update, liveStrategyGeneration_,
                                 liveStrategyFormat_, config_.strategyMinimumStops, false,
                                 std::move(strategyRows)});
    }
    for (const auto& hj : r.hotJson)
        if (rowTypeOf(hj) == 13) trackMapTracker_->noteLivePositions(hj, r.sessionTime);
    if (config_.hotRowsAsJson) {
        for (const auto& hj : r.hotJson) {
            const uint8_t type = rowTypeOf(hj);
            if (type == 0 || (consumerRowMask_ & (1u << type))) emitRow(hj);
        }
    } else if (!r.binary.empty()) {
        std::vector<uint8_t> selected;
        selected.reserve(r.binary.size());
        const bool filtered = bin::appendFilteredBatch(
            selected, r.binary.data(), r.binary.size(), consumerRowMask_);
        ++runtimeFilteredBinaryBatches_;
        runtimeFilteredBinaryBytesProduced_ += selected.size();
        runtimeFilteredBinaryCapacityAllocated_ += selected.capacity();
        runtimeLastFilteredBinaryCapacity_ = selected.capacity();
        runtimePeakFilteredBinaryCapacity_ = std::max(
            runtimePeakFilteredBinaryCapacity_, selected.capacity());
        if (filtered && !selected.empty())
            emitBinary(selected.data(), selected.size());
    }
}

void Engine::setOverride(Override ovr) {
    std::string status;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        parser_.setOverride(ovr);
        config_.protocol = ovr;
        status = parser_.statusRow();
    }
    emitRow(status);
}

void Engine::setStrategyMinimumStops(int stops) {
    std::string snapshot;
    bool shouldEmit = false;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        config_.strategyMinimumStops = std::clamp(stops, 0, 8);
        strategy_.setMinimumStops(config_.strategyMinimumStops);
        reader_.setStrategyMinimumStops(config_.strategyMinimumStops);
        if (inPlayback_.load()) {
            if (!liveLatestRows_[kStrategyRowType].empty()) {
                snapshot = strategy_.snapshotJson();
                liveLatestRows_[kStrategyRowType] = snapshot;
                lastStrategyJson_ = snapshot;
                shouldEmit = (consumerRowMask_ & kStrategyRowBit) != 0;
            }
            requestPlaybackStrategyRebuildLocked(currentTime_);
        } else if (!inPlayback_.load()) {
            enqueueLiveStrategyWork({StrategyWorkKind::Configure,
                                     liveStrategyGeneration_, liveStrategyFormat_,
                                     config_.strategyMinimumStops, true, {}});
        }
    }
    if (shouldEmit) emitRow(snapshot);
}

void Engine::setLogging(bool enabled, const std::string& outputDir) {
    setLoggingZstd(enabled, outputDir);
}

void Engine::setLoggingZstd(bool enabled, const std::string& outputDir) {
    std::lock_guard<std::mutex> lk(mutex_);
    config_.loggingEnabled  = enabled;
    config_.outputDirectory = outputDir;
    writer_.setLoggingZstd(enabled, outputDir);
}

void Engine::setRecordingScopes(const RecordingScopes& scopes) {
    std::lock_guard<std::mutex> lk(mutex_);
    config_.recordingScopes = scopes;
    writer_.setRecordingScopes(scopes);
}

void Engine::setRecordingDiscard(const RecordingDiscard& discard) {
    std::lock_guard<std::mutex> lk(mutex_);
    config_.recordingDiscard = discard;
    writer_.setRecordingDiscard(discard);
}

void Engine::keepRecording(const std::string& path) {
    std::lock_guard<std::mutex> lk(mutex_);
    writer_.keepRecording(path);
}

void Engine::setLoggingGzip(bool enabled, const std::string& outputDir) {
    std::lock_guard<std::mutex> lk(mutex_);
    config_.loggingEnabled  = enabled;
    config_.outputDirectory = outputDir;
#if defined(__clang__) || defined(__GNUC__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
#  pragma warning(push)
#  pragma warning(disable: 4996)
#endif
    writer_.setLoggingGzip(enabled, outputDir);
#if defined(__clang__) || defined(__GNUC__)
#  pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#  pragma warning(pop)
#endif
}

void Engine::flushRecording() {
    std::lock_guard<std::mutex> lk(mutex_);
    writer_.flushToDisk();
}

void Engine::requestDataRequirements(uint64_t requestId) {
    if (requestId == 0) return;
    uint64_t current = latestRequirementsRequestId_.load(std::memory_order_relaxed);
    while (current < requestId &&
           !latestRequirementsRequestId_.compare_exchange_weak(
               current, requestId, std::memory_order_release,
               std::memory_order_relaxed)) {}
}

std::string Engine::playerLapDeltaJson(int currentLap, int comparisonLap, bool sectorDelta,
                                       int currentDriver, int comparisonDriver) {
    AnalysisLapProgress current;
    AnalysisLapProgress comparison;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!inPlayback_.load() ||
            !reader_.getAnalysisLapProgress(currentLap, current, currentDriver) ||
            !reader_.getAnalysisLapProgress(comparisonLap, comparison, comparisonDriver)) {
            return std::string{};
        }
    }
    return phoneLapDeltaJson(current, comparison, sectorDelta);
}

std::string Engine::playerPhoneLapDataJson(int lapNum, const std::vector<std::string>& channels,
                                           bool forCharts, int driverIndex) {
    // The driver's indexed lap, read without moving the shared playback
    // cursor; the phone only chooses which columns. The reduction to those
    // columns runs after the lock is released.
    std::string lapData;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!inPlayback_.load()) return std::string{};
        // The column path reads the playback driver's laps only.
        if (forCharts && driverIndex < 0) {
            std::string columns = reader_.phoneChartLapJson(lapNum, channels);
            if (!columns.empty()) return columns;
        }
        lapData = reader_.getLapDataMessage(lapNum, pairLapDataRowMask(channels), driverIndex);
    }
    return pairLapDataJson(lapData, channels);
}

std::string Engine::playerPhoneDriverLapsJson(int driverIndex) {
    std::string lapBlocks;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!inPlayback_.load()) return std::string{};
        lapBlocks = reader_.lapBlocksMessage();
    }
    return pairPhoneDriverLaps(lapBlocks, driverIndex);
}

std::string Engine::playerBrakingZonesJson(int currentLap, int comparisonLap,
                                           int currentDriver, int comparisonDriver) const {
    if (!inPlayback_.load() || currentLap <= 0) return std::string{};
    // Each read takes the engine lock for itself, as the desktop's map does.
    const RecordingAccess access =
        [this](const std::function<void(const TnrdReader&)>& read) {
            return playerReadRecording(read);
        };
    const AnalysisMapLap current{access, currentLap, currentDriver};
    const AnalysisMapLap comparison{access, comparisonLap, comparisonDriver};
    const AnalysisMapResult result = buildAnalysisMap(
        "braking", current, comparisonLap > 0 ? &comparison : nullptr);
    if (!result.hasCurrent) return std::string{};
    return writeJson(result.braking);
}

// Named (not anonymous): glaze reflection needs these types to have linkage.
namespace phone_map {

// A corner's slowest speed, for the phone's apex labels on the Speed layer.
struct PhoneMapApex {
    float distanceM{};
    float speedKph{};
    int side{};
};

// One lap's layer, painted: a colour per binM metres from the timing line, or
// spread evenly over the lap when binM is 0 (Track Dominance).
struct PhoneMapLap {
    float binM{};
    float trackLengthM{};
    std::vector<std::string> colors;
    bool restricted{};
    std::vector<PhoneMapApex> apexes;
};

// request_analysis_map's data. The scales are for the phone's legend.
struct PhoneAnalysisMap {
    std::string layer;
    std::optional<PhoneMapLap> current;
    std::optional<PhoneMapLap> comparison;
    float speedMinKph{};
    float speedMaxKph{};
    float ersPeakKw{};
    float harvestPeakKw{};
};

} // namespace phone_map

using phone_map::PhoneMapApex;
using phone_map::PhoneMapLap;
using phone_map::PhoneAnalysisMap;

std::string Engine::playerAnalysisMapJson(const std::string& layer, int currentLap,
                                          int comparisonLap, int currentDriver,
                                          int comparisonDriver, bool dark,
                                          const std::string& currentColor,
                                          const std::string& comparisonColor) const {
    if (!inPlayback_.load() || currentLap <= 0) return std::string{};
    if (layer != "dominance" && layer != "ers" && layer != "harvest" &&
        layer != "inputs" && layer != "speed") return std::string{};
    const RecordingAccess access =
        [this](const std::function<void(const TnrdReader&)>& read) {
            return playerReadRecording(read);
        };
    const AnalysisMapLap current{access, currentLap, currentDriver};
    const AnalysisMapLap comparison{access, comparisonLap, comparisonDriver};
    const AnalysisMapResult result = buildAnalysisMap(
        layer, current, comparisonLap > 0 ? &comparison : nullptr);
    if (!result.hasCurrent) return std::string{};

    PhoneAnalysisMap out;
    out.layer = layer;
    out.speedMinKph = result.speedScaleMinKph;
    out.speedMaxKph = result.speedScaleMaxKph;
    out.ersPeakKw = std::max(result.current.normalPeakKw, result.current.reducedPeakKw);
    out.harvestPeakKw = result.currentHarvest.peakKw;
    const auto lapOf = [&](int lap) -> std::optional<PhoneMapLap> {
        const AnalysisMapPaint paint = analysisMapPaint(result, lap, dark, currentColor, comparisonColor);
        if (paint.colors.empty()) {
            // Restricted ERS still says so, so the phone can explain the blank map.
            const bool restricted = layer == "ers"
                ? (lap == 0 ? result.current : result.comparison).restricted
                : layer == "harvest"
                    ? (lap == 0 ? result.currentHarvest : result.comparisonHarvest).restricted
                    : false;
            if (!restricted) return std::nullopt;
            PhoneMapLap blank;
            blank.restricted = true;
            return blank;
        }
        PhoneMapLap entry;
        entry.binM = paint.binM;
        entry.trackLengthM = paint.trackLengthM;
        entry.colors = paint.colors;
        if (layer == "speed") {
            const SpeedMap& speed = lap == 0 ? result.currentSpeed : result.comparisonSpeed;
            for (const CornerApex& apex : speed.apexes)
                entry.apexes.push_back({apex.distanceM, apex.speedKph, apex.side});
        }
        return entry;
    };
    out.current = lapOf(0);
    if (comparisonLap > 0 && result.hasComparison) out.comparison = lapOf(1);
    return writeJson(out);
}

void Engine::setPhoneRequirements(uint32_t streamRowMask, const std::vector<uint8_t>& v6Types) {
    applyDataRequirements(streamRowMask, 0, 0.0f, 0, v6Types, {}, streamRowMask, false);
}

void Engine::setDataRequirements(uint32_t streamRowMask,
                                 uint32_t historyRowMask,
                                 float windowSeconds,
                                 uint64_t requestId,
                                 const std::vector<uint8_t>& v6Types,
                                 const std::vector<uint8_t>& v6HistoryTypes) {
    applyDataRequirements(streamRowMask, historyRowMask, windowSeconds, requestId,
                          v6Types, v6HistoryTypes, 0, false);
}

void Engine::applyDataRequirements(uint32_t streamRowMask,
                                   uint32_t historyRowMask,
                                   float windowSeconds,
                                   uint64_t requestId,
                                   const std::vector<uint8_t>& v6Types,
                                   const std::vector<uint8_t>& v6HistoryTypes,
                                   uint32_t forceRestoreMask,
                                   bool pairInitiated) {
    std::vector<std::string> restore;
    float liveBackfillLapStart = 0.0f;
    float liveBackfillStart = 0.0f;
    float liveBackfillThrough = 0.0f;
    int liveBackfillLapNum = 0;
    uint32_t liveBackfillMask = 0;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (requestId != 0 && requestId !=
            latestRequirementsRequestId_.load(std::memory_order_acquire)) return;
        hostConsumerRowMask_ = streamRowMask;
        hostConsumerHistoryMask_ = historyRowMask & streamRowMask;
        hostConsumerWindowSeconds_ = std::max(-1.0f, windowSeconds);
        hostConsumerV6Types_ = v6Types;
        hostConsumerV6HistoryTypes_ = v6HistoryTypes;
        const uint32_t aggregateStreamMask =
            hostConsumerRowMask_ | pairConsumerRowMask_;
        const uint32_t newlyEnabled = aggregateStreamMask & ~consumerRowMask_;
        const uint32_t oldHistoryMask = consumerHistoryMask_;
        const float oldWindowSeconds = consumerWindowSeconds_;
        consumerRowMask_ = aggregateStreamMask;
        // Paired displays need latest state, never chart-history backfills.
        consumerHistoryMask_ = hostConsumerHistoryMask_;
        consumerWindowSeconds_ = hostConsumerWindowSeconds_;
        const uint32_t backfillMask = oldWindowSeconds == consumerWindowSeconds_
            ? consumerHistoryMask_ & ~oldHistoryMask
            : consumerHistoryMask_;
        const uint32_t playbackMask = consumerRowMask_ |
            ((consumerRowMask_ & kStrategyRowBit) ? kStrategyDependencyMask : 0u);
        reader_.setPlaybackRowMask(playbackMask, currentTime_);
        // The reader loads the union of the desktop's and the phones' fields.
        // Re-priming the cursor is not free, so a phone that re-subscribes with
        // a field set the reader already holds leaves it alone. Comparing with
        // the reader's own state (which close() resets) stays correct across
        // file loads. Desktop-initiated calls keep their existing behaviour.
        const std::vector<uint8_t> loadedV6Types = readerV6Types(
            hostConsumerRowMask_, v6Types, pairConsumerV6Types_);
        if (!(pairInitiated && loadedV6Types == reader_.playbackV6Types() &&
              v6HistoryTypes == reader_.playbackV6HistoryTypes()))
            reader_.setPlaybackV6Types(loadedV6Types, v6HistoryTypes, currentTime_);

        // Strategy dependencies are retained while hidden. Materialize one fresh
        // derived row at subscription time so opening the tab never waits for the
        // next UDP packet (or playback tick).
        if (newlyEnabled & kStrategyRowBit) {
            if (inPlayback_.load()) {
                requestPlaybackStrategyRebuildLocked(currentTime_);
            } else {
                enqueueLiveStrategyWork({StrategyWorkKind::Configure,
                                         liveStrategyGeneration_, liveStrategyFormat_,
                                         config_.strategyMinimumStops, true, {}});
            }
        }

        // Historical families are restored by the indexed range request. Only
        // current-state/stream-only families need a latest-row snapshot here.
        // A phone's baseline is its own: it needs the latest value of every
        // family it subscribed to, not just families nobody else had enabled.
        // Telemetry is only restorable from a V6 recording, whose reader can
        // return a field's latest sample; live telemetry is a continuous
        // binary stream and other formats have no JSON latest row for it.
        uint32_t forcedRestore = forceRestoreMask & aggregateStreamMask;
        if (!inPlayback_.load() || reader_.loadedFormat() != TnrdFormat::ChunkedV6)
            forcedRestore &= ~(1u << 1);
        const uint32_t restoreMask =
            (newlyEnabled | forcedRestore) & ~consumerHistoryMask_ & ~kStrategyRowBit;
        if (restoreMask != 0) {
            if (inPlayback_.load()) {
                auto tagged = reader_.latestOfTypesTagged(
                    currentTime_, typesInMask(restoreMask));
                for (auto& [type, row] : tagged) {
                    if (type < dupCache_.size()) dupCache_[type] = row;
                    restore.push_back(std::move(row));
                }
            } else {
                for (size_t type = 1; type < liveLatestRows_.size(); ++type)
                    if ((restoreMask & (1u << type)) &&
                        !liveLatestRows_[type].empty())
                        restore.push_back(liveLatestRows_[type]);
            }
        }

        // The live V6 store holds the session by driver, lap and type. A newly
        // visible chart requests only its families; committed laps are
        // decompressed by the store's read worker, never this control/UI thread.
        if (liveV6_ && !inPlayback_.load() && backfillMask != 0 &&
            liveSessionTime_ > 0.0f) {
            const float fromTime = consumerWindowSeconds_ < 0.0f
                ? 0.0f
                : consumerWindowSeconds_ == 0.0f
                    ? liveLapStart_
                    : std::max(0.0f, liveSessionTime_ - consumerWindowSeconds_);
            liveBackfillLapStart = liveLapStart_;
            liveBackfillStart = fromTime;
            liveBackfillThrough = liveSessionTime_;
            liveBackfillLapNum = liveLapNum_;
            liveBackfillMask = backfillMask;
        }
        appliedRequirementsRequestId_ = std::max(appliedRequirementsRequestId_, requestId);
        if (liveDiagnosticsEnabled_) {
            const std::string streamTypes = byteList(hostConsumerV6Types_);
            const std::string historyTypes = byteList(hostConsumerV6HistoryTypes_);
            std::fprintf(stderr,
                "[playback-debug] requirements-applied request=%llu latest=%llu streamMask=0x%08x historyMask=0x%08x window=%.3f v6Stream=%s v6History=%s\n",
                static_cast<unsigned long long>(requestId),
                static_cast<unsigned long long>(latestRequirementsRequestId_.load(std::memory_order_acquire)),
                hostConsumerRowMask_, hostConsumerHistoryMask_, hostConsumerWindowSeconds_,
                streamTypes.c_str(), historyTypes.c_str());
            std::fflush(stderr);
        }
    }
    requirementsCv_.notify_all();
    emitRows(restore);
    if (sink_ && liveBackfillMask != 0) {
        Sink* const sink = sink_;
        // Chart families arrive as V6 column blocks, the payload a V6
        // recording's seek carries; race events as JSON lines beside them.
        detail::LiveV6Store::HistoryRequest request;
        request.chartMask = liveBackfillMask & kHistoricalRowMask;
        request.chartFrom = liveBackfillStart;
        if (liveBackfillMask & kRaceEventRowBit) request.eventsFrom = liveBackfillStart;
        request.through = liveBackfillThrough;
        liveV6_->requestHistory(request,
            [this, sink, liveBackfillLapStart,
             liveBackfillLapNum, liveBackfillMask, liveBackfillStart]
            (detail::LiveV6History history) mutable {
                // A newer subscription that still shows these families asks
                // for none of them again (only newly shown families are
                // backfilled), so the reply must not be dropped merely for
                // being older; the renderer merges it with what it holds.
                {
                    std::lock_guard<std::mutex> lk(mutex_);
                    if (inPlayback_.load() || (liveBackfillMask & consumerHistoryMask_) == 0) return;
                }
                if (!history.columnar && history.events.empty()) return;
                const size_t binarySize = history.columnar ? history.columnar->size() : 0;
                sink->onSeekFlush(std::move(history.columnar), 0, binarySize,
                                  std::move(history.events), liveBackfillLapStart,
                                  liveBackfillLapNum, true, 0, false,
                                  liveBackfillMask, liveBackfillStart);
            });
    }
}

void Engine::setTeamColorOverrides(TeamColorOverrides overrides) {
    TeamColorOverrides sanitized = sanitizeTeamColorOverrides(overrides);
    auto snapshot = std::make_shared<const TeamColorOverrides>(sanitized);
    std::atomic_store_explicit(&teamColorOverrides_, snapshot,
                               std::memory_order_release);

    std::string participants;
    std::string strategy;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        config_.teamColorOverrides = std::move(sanitized);
        parser_.setTeamColorOverrides(config_.teamColorOverrides);
        strategy_.setTeamColorOverrides(config_.teamColorOverrides);
        reader_.setTeamColorOverrides(config_.teamColorOverrides);
        participants = inPlayback_.load() ? dupCache_[8] : liveLatestRows_[8];
        if (inPlayback_.load()) {
            if (!liveLatestRows_[kStrategyRowType].empty()) {
                strategy = strategy_.snapshotJson();
                liveLatestRows_[kStrategyRowType] = strategy;
                lastStrategyJson_ = strategy;
            }
            requestPlaybackStrategyRebuildLocked(currentTime_);
        } else if (!inPlayback_.load()) {
            enqueueLiveStrategyWork({StrategyWorkKind::Configure,
                                     liveStrategyGeneration_, liveStrategyFormat_,
                                     config_.strategyMinimumStops, true, {},
                                     liveSessionTime_});
        }
    }
    // Refresh the currently visible roster immediately, including while a
    // recording is paused in playback. Future participant packets/rows use the
    // same resolver automatically.
    if (!participants.empty()) emitRow(participants);
    if (!strategy.empty()) emitRow(strategy);
}

std::string Engine::teamColorCatalogJson() const {
    return tnrp::teamColorCatalogJson();
}

void Engine::setPairDataRequirements(uint32_t streamRowMask,
                                     const std::vector<uint8_t>& v6Types,
                                     bool refreshSnapshot) {
    uint32_t hostStreamMask = 0;
    uint32_t hostHistoryMask = 0;
    float hostWindowSeconds = 0.0f;
    std::vector<uint8_t> hostV6Types;
    std::vector<uint8_t> hostV6HistoryTypes;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        pairConsumerRowMask_ = streamRowMask;
        pairConsumerV6Types_ = v6Types;
        hostStreamMask = hostConsumerRowMask_;
        hostHistoryMask = hostConsumerHistoryMask_;
        hostWindowSeconds = hostConsumerWindowSeconds_;
        hostV6Types = hostConsumerV6Types_;
        hostV6HistoryTypes = hostConsumerV6HistoryTypes_;
    }
    applyDataRequirements(hostStreamMask, hostHistoryMask, hostWindowSeconds, 0,
                          hostV6Types, hostV6HistoryTypes,
                          refreshSnapshot ? streamRowMask : 0, true);
}

// ── Playback ─────────────────────────────────────────────────────────────────

bool Engine::playerLoad(const std::string& path, std::string* errorOut) {
    playbackStrategyGeneration_.fetch_add(1, std::memory_order_release);
    stopPlaybackThread();

    bool ok = false;
    HeaderRow header;
    std::string lapBlocksMsg;
    std::string restrictionMsg;
    std::string statusMsg;
    std::vector<std::string> initState;
    std::vector<std::pair<uint8_t, std::string>> initPanels;
    StrategyWork strategyWork;
    bool queueStrategyWork = false;
    std::string fastestLapRow;
    std::string lapHistoryRow;
    std::string lapMeasuresRow;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        // The selected file may be the recording currently being written.
        // Drain queued rows and make its newest buffered data recoverable before
        // the reader snapshots/decompresses it. Closing it below must not
        // delete what is being opened.
        writer_.keepRecording(path);
        writer_.flushToDisk();
        reader_.setBinaryPlayback(config_.binaryPlayback);
        reader_.setSparseV6Playback(config_.sparseV6Playback);
        ok = reader_.load(path, header);
        if (!ok && errorOut) *errorOut = reader_.lastError();
        if (ok) {
            reader_.startErsPeakSweep();
            reader_.startTrackCornerSweep();
            ++liveStrategyGeneration_;
            enqueueLiveStrategyWork({StrategyWorkKind::Reset,
                                     liveStrategyGeneration_, liveStrategyFormat_,
                                     config_.strategyMinimumStops, false, {}});
            strategy_.reset();
            strategy_.setFormat(header.protocol >= 2024 ? (uint16_t)header.protocol : 2025);
            emittedFormat_.store(
                header.protocol >= 2024 ? static_cast<uint16_t>(header.protocol) : 2025,
                std::memory_order_release);
            lastStrategyJson_.clear();
            inPlayback_.store(true);
            playing_     = false;
            currentTime_ = reader_.startTime();
            merged_.reset();
            mergedTime_  = 0.0;
            speed_       = 1.0f;
            appliedSeekRequestId_ = latestSeekRequestId_.load(std::memory_order_acquire);
            playbackPath_ = path;
            playbackStrategyPending_ = false;
            playbackStrategyPendingRows_.clear();
            // Playback suspends live ingest. Finalize the live recording on its
            // owner thread so it is complete and a later return to live starts
            // a fresh stream on the next session packet.
            writer_.closeActiveStream("playback");
            liveLatestRows_ = {};
            liveLapHistoryRows_ = {};
            writer_.resetSession();
            if (liveV6_) liveV6_->invalidateReads();
            liveLapStarts_.clear();
            liveLapMeasures_.clear();
            liveRetirementTimes_.fill(std::numeric_limits<float>::infinity());
            liveStrategySequence_ = 0;
            liveSessionTime_ = 0.0f;
            liveLapStart_ = 0.0f;
            liveLapNum_ = 0;
            liveSessionUidKnown_ = false;
            noteHostTimelineMovedLocked(-std::numeric_limits<float>::infinity());
            lapBlocksMsg = reader_.lapBlocksMessage();
            restrictionMsg = reader_.driverRestrictionMessage(reader_.startTime());
            lastDriverRestriction_ = restrictionMsg;
            playbackHasMguh_ = hasMguh(presentationFormat(
                header.protocol >= 2024 ? static_cast<uint16_t>(header.protocol) : 2025,
                header.regulations_2026, header.formula));
            if (config_.binaryPlayback) {
                // Label the clip with its recorded format's catalog (the TS
                // glue caches/rebroadcasts protocol_status rows as usual).
                uint16_t fmt = header.protocol >= 2024 ? (uint16_t)header.protocol : 2025;
                statusMsg = Parser::statusRowForFormat(fmt, header.formula, header.regulations_2026,
                                                       reader_.peakRpm());
                // Seed the dup cache and restore the panels the snapshot
                // doesn't cover (status/damage/positions).
                dupCache_ = {};
                initPanels = reader_.latestOfTypesTagged(reader_.startTime(),
                    typesInMask(consumerRowMask_ & kRestoreRowMask));
                for (auto& [tid, line] : initPanels) dupCache_[tid] = line;
            } else {
                initState = reader_.stateSnapshot(reader_.startTime());
            }
            queueStrategyWork = preparePlaybackStrategyRebuildLocked(
                reader_.startTime(), strategyWork);
            fastestLapRow = playbackFastestLapRowLocked(true);
            nextLapHistoryCheck_ = reader_.v6NextLapEndAfter(currentTime_);
            lapHistoryRow = lapHistoryRowLocked(true);
            nextLapMeasuresCheck_ = nextLapHistoryCheck_;
            lapMeasuresRow = lapMeasuresRowLocked(true);
        } else {
            playbackPath_.clear();
            lastDriverRestriction_.clear();
            playbackStrategyPending_ = false;
            playbackStrategyPendingRows_.clear();
        }
    }

    // The history handle is opened after the reader so both see the same file
    // state; it is a separate FILE* and cache, never touched under mutex_.
    historyEpoch_.fetch_add(1, std::memory_order_acq_rel);
    {
        std::lock_guard<std::mutex> hl(historyMutex_);
        historyArchiveReady_.store(false, std::memory_order_release);
        historyArchive_.reset();
        if (ok && config_.columnarV6History) {
            // Null without an error when the recording has no column history.
            std::string error;
            historyArchive_ = reader_.openHistoryReader(&error);
            if (historyArchive_) {
                historyArchiveReady_.store(true, std::memory_order_release);
            } else if (!error.empty()) {
                std::fprintf(stderr, "[playback] could not open the history handle, using the JSON history path: %s\n",
                             error.c_str());
                std::fflush(stderr);
            }
        }
    }

    PlaybackLoadedRow loaded;
    loaded.ok = ok;
    if (ok) loaded.header = header;
    clearRecords();
    emitRow(writeJsonNullable(loaded));
    if (ok) {
        if (!statusMsg.empty()) emitRow(statusMsg);
        emitRow(lapBlocksMsg);
        if (!restrictionMsg.empty()) emitRow(restrictionMsg);
        for (const auto& row : initState) emitRow(row);
        std::vector<std::string> panelRows;
        panelRows.reserve(initPanels.size() + 1);
        for (const auto& [tid, line] : initPanels) panelRows.push_back(line);
        if (!fastestLapRow.empty()) panelRows.push_back(std::move(fastestLapRow));
        if (!lapHistoryRow.empty()) panelRows.push_back(std::move(lapHistoryRow));
        if (!lapMeasuresRow.empty()) panelRows.push_back(std::move(lapMeasuresRow));
        emitRows(panelRows);
        if (queueStrategyWork) enqueueLiveStrategyWork(std::move(strategyWork));
        playRun_.store(true);
        playThread_ = std::thread(&Engine::playbackLoop, this);
        emitPlaybackState();
        trackMapTracker_->notePlayback(path, header.track_id, header.track_length_m.value_or(0));
    }
    return ok;
}

void Engine::playerPlay() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (!inPlayback_.load()) return;
        // Lap-synced, playback ends with the merged timeline, not file A.
        const bool ended = merged_ ? mergedTime_ >= merged_->total
                                   : currentTime_ >= reader_.totalTime();
        if (ended) {
            // Replay from the top: the cursor has to rewind with the clock, or
            // the drained index never yields another row.
            currentTime_ = reader_.startTime();
            if (merged_) {
                mergedTime_ = 0.0;
                if (auto a = mergedATimeLocked(mergedPositionAt(*merged_, 0.0)))
                    currentTime_ = std::clamp(*a, reader_.startTime(), reader_.totalTime());
            }
            reader_.beginCursorPrime(currentTime_);
            reader_.primeCursor();
            requestPlaybackStrategyRebuildLocked(currentTime_);
        }
        playing_ = true;
    }
    emitPlaybackState();
}

void Engine::playerPause() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        playing_ = false;
    }
    emitPlaybackState();
}

void Engine::playerRequestSeek(uint64_t requestId) {
    if (requestId == 0) return;
    uint64_t current = latestSeekRequestId_.load(std::memory_order_relaxed);
    while (current < requestId &&
           !latestSeekRequestId_.compare_exchange_weak(
               current, requestId, std::memory_order_release, std::memory_order_relaxed)) {}
}

bool Engine::prepareHistoryReadLocked(float from, float to, uint32_t mask,
                                        HistoryRead& out) const {
    if (!config_.columnarV6History || !historyArchiveReady_.load(std::memory_order_acquire)) return false;
    // The reader decides whether this recording and its playback settings can
    // serve the range column-wise, and which fields it loads.
    if (!reader_.historyRequest(from, to, mask, out.request)) return false;
    out.epoch = historyEpoch_.load(std::memory_order_acquire);
    return true;
}

std::shared_ptr<std::vector<uint8_t>> Engine::runHistoryRead(
    const HistoryRead& read, const std::function<bool()>& cancelled, bool respectEpoch) {
    const auto stale = [&] {
        return (respectEpoch && historyEpoch_.load(std::memory_order_acquire) != read.epoch) ||
            (cancelled && cancelled());
    };
    std::lock_guard<std::mutex> hl(historyMutex_);
    if (stale()) return nullptr;
    auto out = std::make_shared<std::vector<uint8_t>>();
    if (!historyArchive_) return out;
    std::string error;
    if (!historyArchive_->read(read.request, *out, &error, stale)) {
        if (stale()) return nullptr;
        std::fprintf(stderr, "[playback] columnar history read failed: %s\n", error.c_str());
        std::fflush(stderr);
        out->clear();
    }
    return stale() ? nullptr : out;
}

void Engine::playerSeek(float pct, bool allHistory, uint64_t requestId,
                        uint32_t rowTypeMask, float windowSeconds, double mergedTime) {
    std::vector<std::string> state;
    float lapStart = 0.0f;
    int   lapNum   = 0;
    float target   = 0.0f;
    float historyStart = 0.0f;
    TnrdReader::SeekFlush binFlush;
    std::vector<std::pair<uint8_t, std::string>> panels;
    StrategyWork strategyWork;
    bool queueStrategyWork = false;
    std::string seekRestrictionMsg;
    HistoryRead historyRead;
    bool columnarHistory = false;
    std::vector<std::pair<uint8_t, std::string>> pairRows;
    std::optional<double> mergedTarget;
    const auto cancelled = [this, requestId] {
        return requestId != 0 && requestId !=
            latestSeekRequestId_.load(std::memory_order_acquire);
    };
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (!inPlayback_.load()) return;
        if (requestId != 0 && requestId != latestSeekRequestId_.load(std::memory_order_acquire)) return;
        float start  = reader_.startTime();
        float dur    = std::max(0.0f, reader_.totalTime() - start);
        target = start + std::clamp(pct, 0.0f, 1.0f) * dur;
        if (merged_) {
            if (std::isfinite(mergedTime)) {
                // A seek on the merged timeline: file A goes where it is then,
                // just before its line when it holds there.
                const MergedPosition pos = mergedPositionAt(*merged_, mergedTime);
                if (auto a = mergedATimeLocked(pos)) target = std::clamp(*a, start, start + dur);
                mergedTarget = pos.time;
            } else if (std::fabs(target - currentTime_) < 0.01f) {
                // A re-seek in place (a driver or window change) keeps the
                // merged clock, which may be running a hold.
                mergedTarget = mergedTime_;
            } else {
                mergedTarget = mergedTimeForA(*merged_, target);
            }
        }
        lapStart = target;
        reader_.currentLapAt(target, lapStart, lapNum);
        historyStart = allHistory ? start
            : windowSeconds > 0.0f ? std::max(start, target - windowSeconds)
            : lapStart;
        if (config_.binaryPlayback) {
            // Start the archive target frontier before extracting the prefix. The
            // archive executor can now decompress both sets concurrently, and
            // its in-flight table shares target-containing chunks between them.
            reader_.beginCursorPrime(target);
            // V6 history is extracted after this lock is released, on the
            // separate history handle; only its parameters are captured here.
            columnarHistory = prepareHistoryReadLocked(historyStart, target, rowTypeMask, historyRead);
            if (columnarHistory) {
                // Paired displays want only the newest row of each family at
                // the cursor, which the columnar payload does not carry.
                pairRows = reader_.latestOfTypesTagged(
                    target, typesInMask(rowTypeMask & (detail::v4TypeBit(1) | detail::v4TypeBit(2) | detail::v4TypeBit(3) |
                        detail::v4TypeBit(4) | detail::v4TypeBit(11) | detail::v4TypeBit(12))), cancelled);
            } else {
                binFlush = reader_.seekFlush(target, lapStart, allHistory, rowTypeMask,
                                             windowSeconds, false, cancelled);
            }
            if (cancelled()) return;
            // The sampled families (telemetry, status, damage, lap, motion) are
            // restored too, not only charted from the history: the history
            // carries the charts' fields, and the cards read others (a paused
            // seek otherwise left them blank until playback streamed them).
            // Stamped at the target, as the dup re-emits are, so they land
            // after the history instead of rewinding it.
            const uint32_t restoreMask = consumerRowMask_ &
                ((kRestoreRowMask & (~rowTypeMask | kSeekPanelRestoreMask)) | kHistoricalRowMask);
            panels = reader_.latestOfTypesTagged(target, typesInMask(restoreMask), cancelled);
            if (cancelled()) return;
            for (auto& [tid, line] : panels)
                if (kHistoricalRowMask & (1u << tid)) setSessionTime(line, target);
        } else {
            state = reader_.stateSnapshot(target, cancelled);
            if (cancelled()) return;
        }

        // A newer request may have arrived while this worker was extracting a
        // large history prefix. An overtaken worker must not move
        // the cursor or seed playback rows from its obsolete target.
        if (requestId != 0 && requestId != latestSeekRequestId_.load(std::memory_order_acquire)) return;
        currentTime_ = target;
        if (merged_ && mergedTarget) mergedTime_ = *mergedTarget;
        noteHostTimelineMovedLocked(target);
        if (config_.binaryPlayback) {
            // beginCursorPrime() already positioned the lanes. This wait is
            // normally a cache/in-flight join because it overlapped the
            // backfill; future chunks remain background-prefetched.
            reader_.primeCursor();
        } else {
            reader_.setCursor(target);
        }
        if (config_.binaryPlayback) {
            dupCache_ = {};
            for (auto& [tid, line] : panels) dupCache_[tid] = line;
        }
        // A seek can cross a restriction change while paused, when no tick
        // follows to notice it.
        if (std::string next = reader_.driverRestrictionMessage(target);
            !next.empty() && next != lastDriverRestriction_) {
            lastDriverRestriction_ = next;
            seekRestrictionMsg = next;
        }
        appliedSeekRequestId_ = requestId;
        queueStrategyWork = preparePlaybackStrategyRebuildLocked(target, strategyWork);
        // A seek can move either way past a fastest lap, so restate it.
        if (std::string row = playbackFastestLapRowLocked(true); !row.empty())
            panels.emplace_back(0, std::move(row));
        nextLapHistoryCheck_ = reader_.v6NextLapEndAfter(target);
    }

    if (columnarHistory) {
        // Only a newer seek cancels this read: the renderer holds its timeline
        // until this flush arrives.
        auto payload = runHistoryRead(historyRead, cancelled, false);
        if (!payload) return;
        std::string pairJson;
        for (const auto& [_, row] : pairRows) { pairJson += row; pairJson.push_back('\n'); }
        pairServer_.publishSeekSnapshot(nullptr, 0, pairJson);
        binFlush.binaryBegin = 0;
        binFlush.binaryEnd = payload->size();
        binFlush.binaryStore = std::move(payload);
    } else if (config_.binaryPlayback) {
        const size_t pairLength = binFlush.binaryStore &&
                binFlush.binaryEnd > binFlush.binaryBegin
            ? binFlush.binaryEnd - binFlush.binaryBegin : 0;
        pairServer_.publishSeekSnapshot(
            pairLength > 0
                ? binFlush.binaryStore->data() + binFlush.binaryBegin
                : nullptr,
            pairLength, binFlush.coldJson);
    }
    if (config_.binaryPlayback) {
        if (sink_) sink_->onSeekFlush(std::move(binFlush.binaryStore), binFlush.binaryBegin,
                                      binFlush.binaryEnd, std::move(binFlush.coldJson),
                                      lapStart, lapNum, allHistory, requestId, true,
                                      rowTypeMask, historyStart);
    } else {
        PlaybackSeekFlushRow flush;
        flush.currentLapStart = lapStart;
        flush.lapNum          = lapNum;
        clearRecords();
        emitRow(writeJson(flush));
        for (const auto& s : state) emitRow(s);
    }
    // A driver can claim lap history while the archive read runs. Resolve the
    // latest claim after the flush, when consumers accept panel rows again.
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (cancelled() || !inPlayback_.load()) return;
        if (std::string row = lapHistoryRowLocked(true); !row.empty())
            panels.emplace_back(0, std::move(row));
        nextLapMeasuresCheck_ = nextLapHistoryCheck_;
        if (std::string row = lapMeasuresRowLocked(true); !row.empty())
            panels.emplace_back(0, std::move(row));
    }
    if (config_.binaryPlayback) {
        std::vector<std::string> panelRows;
        panelRows.reserve(panels.size());
        for (const auto& [tid, line] : panels) panelRows.push_back(line);
        clearRecords();
        emitRows(panelRows);
    } else {
        for (const auto& [_, line] : panels) emitRow(line);
    }
    if (!seekRestrictionMsg.empty()) emitRow(seekRestrictionMsg);
    // Queue only after the authoritative flush has crossed the Sink boundary.
    // Electron will then buffer an early Strategy result behind its
    // waiting-renderer barrier instead of discarding it as pre-seek state.
    if (queueStrategyWork) enqueueLiveStrategyWork(std::move(strategyWork));
    emitPlaybackState();
}

void Engine::playerSetSpeed(float mult) {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        speed_ = mult;
    }
    emitPlaybackState();
}

void Engine::playerSetDriver(int driverIndex, bool useRecordedRows) {
    std::string lapBlocks;
    std::string lapMeasures;
    std::string restriction;
    std::vector<std::pair<uint8_t, std::string>> panels;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (!inPlayback_.load()) return;
        reader_.setPlaybackDriver(driverIndex, useRecordedRows, currentTime_);
        // History reads captured for the previous driver stop at their next
        // chunk. The renderer re-requests on the lap catalog emitted below.
        historyEpoch_.fetch_add(1, std::memory_order_acq_rel);
        lapBlocks = reader_.lapBlocksMessage();
        lapMeasures = lapMeasuresRowLocked(true);
        // Restated unconditionally on a driver change: a paired client has no
        // other way to learn that the new driver's private data is withheld.
        restriction = reader_.driverRestrictionMessage(currentTime_);
        lastDriverRestriction_ = restriction;
        panels = reader_.latestOfTypesTagged(currentTime_,
            typesInMask(consumerRowMask_ & kRestoreRowMask));
        dupCache_ = {};
        for (const auto& [type, row] : panels)
            if (type < dupCache_.size()) dupCache_[type] = row;
    }
    emitRow(lapBlocks);
    if (!lapMeasures.empty()) emitRow(lapMeasures);
    if (!restriction.empty()) emitRow(restriction);
    std::vector<std::string> panelRows;
    panelRows.reserve(panels.size());
    for (const auto& panel : panels) panelRows.push_back(panel.second);
    clearRecords();
    emitRows(panelRows);
}

std::string Engine::playbackFastestLapRowLocked(bool force) {
    FastestLapRow row;
    if (!inPlayback_.load() || !reader_.v6FastestLapAt(currentTime_, row)) return {};
    if (!force && row.car_idx == playbackFastestLapCar_) return {};
    playbackFastestLapCar_ = row.car_idx;
    std::string json;
    (void)glz::write_json(row, json);
    return json;
}

void Engine::playerSetFocusDriver(int driverIndex) {
    std::vector<std::string> rows;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (!inPlayback_.load()) return;
        reader_.setV6FocusDriver(driverIndex, currentTime_);
        // The newly selected car's status is shown at once rather than after
        // its next recorded edge.
        rows = reader_.v6FocusStatusSnapshot(currentTime_);
    }
    emitRows(rows);
}

void Engine::liveGetFastestLap(uint64_t requestId, LiveLapCallback done) {
    // Lap 0 asks the store for the fastest completed lap.
    liveGetLapData(requestId, 0, std::move(done));
}

void Engine::liveGetLapData(uint64_t requestId, int lapNum, LiveLapCallback done) {
    if (!done) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (inPlayback_.load() || !liveV6_ || lapNum < 0) return;
    }
    const char* type = lapNum == 0 ? "live_fastest_lap_data" : "live_lap_data";
    liveV6_->requestLap(lapNum,
        [requestId, type, done = std::move(done)](int lap, int ms, float start, float end,
                                                  std::shared_ptr<std::vector<uint8_t>> columnar,
                                                  LapProgressMapRow progressMap) {
            // The lap's chart families travel as binary beside this header.
            std::string header = std::string("{\"type\":\"") + type + "\",\"requestId\":" +
                std::to_string(requestId) + ",\"lapNum\":" + std::to_string(lap) +
                ",\"lapTimeMs\":" + std::to_string(ms) +
                ",\"startSessionTime\":" + std::to_string(start) +
                ",\"endSessionTime\":" + std::to_string(end);
            if (!progressMap.t.empty()) header += ",\"progressMap\":" + writeJson(progressMap);
            header += "}";
            done(std::move(header), std::move(columnar));
        });
}

void Engine::playerGetLapData(int lapNum, uint32_t rowTypeMask) {
    std::string msg;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (!inPlayback_.load()) return;
        msg = reader_.getLapDataMessage(lapNum, rowTypeMask);
    }
    if (!msg.empty()) emitRow(msg);
}

std::string Engine::playerGetAnalysisLapData(int lapNum, uint32_t rowTypeMask,
                                             int driverIndex) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return inPlayback_.load()
        ? reader_.getLapDataMessage(lapNum, rowTypeMask, driverIndex)
        : std::string{};
}

DriverLapHistoryRow Engine::driverLapHistoryLocked(int carIdx) const {
    const bool playback = inPlayback_.load();
    return buildDriverLapHistory(carIdx, static_cast<int>(liveLapHistoryRows_.size()),
        [&](int car, int* stintStartLap) {
            if (playback) {
                auto row = reader_.driverLapHistory(car, currentTime_);
                if (stintStartLap) *stintStartLap = row.stint_start_lap;
                return std::move(row.laps);
            }
            std::vector<SessionHistoryLap> laps;
            SessionHistoryFastestRow history;
            if (!liveLapHistoryRows_[car].empty() &&
                !glz::read<glz::opts{.error_on_unknown_keys = false}>(
                    history, liveLapHistoryRows_[car])) {
                for (const auto& lap : history.laps)
                    if (lap.lap_time_ms > 0) laps.push_back(lap);
                // Live Session History ends with the stint in use.
                if (stintStartLap) *stintStartLap = tyreStintStartLap(
                    tyreStintRanges(history.tyre_stints), std::numeric_limits<int>::max());
            }
            return laps;
        });
}

std::string Engine::lapHistoryRowLocked(bool force) {
    if (lapHistoryCar_ < 0) return {};
    std::string json;
    (void)glz::write_json(driverLapHistoryLocked(lapHistoryCar_), json);
    if (!force && json == lastLapHistoryJson_) return {};
    lastLapHistoryJson_ = json;
    return json;
}

std::string Engine::lapMeasuresRowLocked(bool force) {
    LapMeasuresRow row;
    if (inPlayback_.load()) {
        row = reader_.lapMeasures(reader_.effectivePlaybackDriver(), currentTime_, playbackHasMguh_);
    } else {
        sentLiveLapMeasuresRevision_ = liveLapMeasures_.revision();
        sentLiveLapMeasuresMguh_ = hasMguh(parser_.displayFormat());
        row = liveLapMeasures_.row(sentLiveLapMeasuresMguh_);
    }
    std::string json;
    (void)glz::write_json(row, json);
    if (!force && json == lastLapMeasuresJson_) return {};
    lastLapMeasuresJson_ = json;
    return json;
}

std::string Engine::driverLapHistoryJson(int carIdx) const {
    std::lock_guard<std::mutex> lk(mutex_);
    if (carIdx < 0 || carIdx >= static_cast<int>(liveLapHistoryRows_.size())) return {};
    std::string json;
    (void)glz::write_json(driverLapHistoryLocked(carIdx), json);
    return json;
}

void Engine::setLapHistoryCar(int carIdx) {
    std::string row;
    std::string measures;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        lapHistoryCar_ = carIdx >= 0 && carIdx < static_cast<int>(liveLapHistoryRows_.size())
            ? carIdx : -1;
        lastLapHistoryJson_.clear();
        nextLapHistoryCheck_ = inPlayback_.load()
            ? reader_.v6NextLapEndAfter(currentTime_)
            : std::numeric_limits<float>::infinity();
        row = lapHistoryRowLocked(true);
        // A page claiming the lap history is a new consumer of the measures too.
        measures = lapMeasuresRowLocked(true);
    }
    if (!row.empty()) emitRow(row);
    if (!measures.empty()) emitRow(measures);
}

bool Engine::playerGetAnalysisLapProgress(int lapNum, AnalysisLapProgress& out,
                                          int driverIndex) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return inPlayback_.load() && reader_.getAnalysisLapProgress(lapNum, out, driverIndex);
}

bool Engine::playerReadRecording(const std::function<void(const TnrdReader&)>& read) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!inPlayback_.load()) return false;
    read(reader_);
    return true;
}

void Engine::playerGetAllLapsData(uint64_t requestId, uint32_t rowTypeMask) {
    float lapStart = 0.0f;
    int lapNum = 0;
    TnrdReader::SeekFlush flush;
    float historyStart = 0.0f;
    HistoryRead historyRead;
    bool columnarHistory = false;
    {
        std::unique_lock<std::mutex> lk(mutex_);
        requirementsCv_.wait(lk, [this] {
            return !inPlayback_.load() ||
                appliedRequirementsRequestId_ >= latestRequirementsRequestId_.load(std::memory_order_acquire);
        });
        if (!inPlayback_.load() || !config_.binaryPlayback) return;
        const float target = currentTime_;
        lapStart = target;
        reader_.currentLapAt(target, lapStart, lapNum);
        if (liveDiagnosticsEnabled_) {
            const std::string historyTypes = byteList(hostConsumerV6HistoryTypes_);
            std::fprintf(stderr,
                "[playback-debug] history-read-start mode=all request=%llu requirements=%llu target=%.3f lapStart=%.3f rowMask=0x%08x v6History=%s\n",
                static_cast<unsigned long long>(requestId),
                static_cast<unsigned long long>(appliedRequirementsRequestId_),
                target, lapStart, rowTypeMask, historyTypes.c_str());
            std::fflush(stderr);
        }
        historyStart = reader_.startTime();
        columnarHistory = prepareHistoryReadLocked(historyStart, target, rowTypeMask, historyRead);
        if (!columnarHistory) flush = reader_.seekFlush(target, lapStart, true, rowTypeMask);
        if (liveDiagnosticsEnabled_) {
            const size_t binaryBytes = flush.binaryStore && flush.binaryEnd > flush.binaryBegin
                ? flush.binaryEnd - flush.binaryBegin : 0;
            std::fprintf(stderr,
                "[playback-debug] history-read-finish mode=all request=%llu binary=%zu json=%zu historyStart=%.3f\n",
                static_cast<unsigned long long>(requestId), binaryBytes,
                flush.coldJson.size(), historyStart);
            std::fflush(stderr);
        }
    }
    if (columnarHistory) {
        // Read outside mutex_: playback, seeks and driver changes proceed
        // meanwhile, and a driver change abandons this read via the epoch.
        auto payload = runHistoryRead(historyRead, {}, true);
        if (!payload) return;
        flush.binaryBegin = 0;
        flush.binaryEnd = payload->size();
        flush.binaryStore = std::move(payload);
    }
    if (sink_) sink_->onSeekFlush(std::move(flush.binaryStore), flush.binaryBegin,
                                  flush.binaryEnd, std::move(flush.coldJson),
                                  lapStart, lapNum, true, requestId, false,
                                  rowTypeMask, historyStart);
}

void Engine::playerGetWindowData(float windowSeconds, uint64_t requestId,
                                 uint32_t rowTypeMask) {
    float lapStart = 0.0f;
    int lapNum = 0;
    TnrdReader::SeekFlush flush;
    float historyStart = 0.0f;
    HistoryRead historyRead;
    bool columnarHistory = false;
    {
        std::unique_lock<std::mutex> lk(mutex_);
        requirementsCv_.wait(lk, [this] {
            return !inPlayback_.load() ||
                appliedRequirementsRequestId_ >= latestRequirementsRequestId_.load(std::memory_order_acquire);
        });
        if (!inPlayback_.load() || !config_.binaryPlayback || windowSeconds < 0.0f) return;
        const float target = currentTime_;
        lapStart = target;
        reader_.currentLapAt(target, lapStart, lapNum);
        if (liveDiagnosticsEnabled_) {
            const std::string historyTypes = byteList(hostConsumerV6HistoryTypes_);
            std::fprintf(stderr,
                "[playback-debug] history-read-start mode=window request=%llu requirements=%llu target=%.3f lapStart=%.3f window=%.3f rowMask=0x%08x v6History=%s\n",
                static_cast<unsigned long long>(requestId),
                static_cast<unsigned long long>(appliedRequirementsRequestId_),
                target, lapStart, windowSeconds, rowTypeMask, historyTypes.c_str());
            std::fflush(stderr);
        }
        historyStart = windowSeconds > 0.0f
            ? std::max(reader_.startTime(), target - windowSeconds)
            : lapStart;
        columnarHistory = prepareHistoryReadLocked(historyStart, target, rowTypeMask, historyRead);
        if (!columnarHistory)
            flush = reader_.seekFlush(target, lapStart, false, rowTypeMask, windowSeconds, false);
        if (liveDiagnosticsEnabled_) {
            const size_t binaryBytes = flush.binaryStore && flush.binaryEnd > flush.binaryBegin
                ? flush.binaryEnd - flush.binaryBegin : 0;
            std::fprintf(stderr,
                "[playback-debug] history-read-finish mode=window request=%llu binary=%zu json=%zu historyStart=%.3f\n",
                static_cast<unsigned long long>(requestId), binaryBytes,
                flush.coldJson.size(), historyStart);
            std::fflush(stderr);
        }
    }
    // Finite-window backfill is additive at the renderer just like an AL family
    // request; it does not move the playhead or replace newer buffered rows.
    if (columnarHistory) {
        // Read outside mutex_: playback, seeks and driver changes proceed
        // meanwhile, and a driver change abandons this read via the epoch.
        auto payload = runHistoryRead(historyRead, {}, true);
        if (!payload) return;
        flush.binaryBegin = 0;
        flush.binaryEnd = payload->size();
        flush.binaryStore = std::move(payload);
    }
    if (sink_) sink_->onSeekFlush(std::move(flush.binaryStore), flush.binaryBegin,
                                  flush.binaryEnd, std::move(flush.coldJson),
                                  lapStart, lapNum, true, requestId, false,
                                  rowTypeMask, historyStart);
}

void Engine::playerClose() {
    std::fprintf(stderr, "[close-trace] Engine::playerClose entry; stopping playback thread\n");
    std::fflush(stderr);
    // Cancel any off-thread reconstruction before invalidating the playback
    // timeline. The strategy worker owns a separate reader, so cancellation is
    // non-blocking and does not delay closing the main playback reader.
    playbackStrategyGeneration_.fetch_add(1, std::memory_order_release);
    stopPlaybackThread();
    // In-flight history reads see the epoch change between chunks and return,
    // which releases historyMutex_ for the reset below.
    historyEpoch_.fetch_add(1, std::memory_order_acq_rel);
    {
        std::lock_guard<std::mutex> hl(historyMutex_);
        historyArchiveReady_.store(false, std::memory_order_release);
        historyArchive_.reset();
    }
    std::fprintf(stderr, "[close-trace] playback thread stopped; waiting for engine mutex\n");
    std::fflush(stderr);
    std::string liveStatus;
    std::string liveLapState;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        std::fprintf(stderr, "[close-trace] engine mutex acquired; closing reader\n");
        std::fflush(stderr);
        reader_.close();
        std::fprintf(stderr, "[close-trace] reader close returned\n");
        std::fflush(stderr);
        inPlayback_.store(false);
        emittedFormat_.store(parser_.activeFormat(), std::memory_order_release);
        playing_ = false;
        merged_.reset();
        mergedTime_ = 0.0;
        appliedSeekRequestId_ = latestSeekRequestId_.load(std::memory_order_acquire);
        playbackStrategyPending_ = false;
        playbackStrategyPendingRows_.clear();
        playbackPath_.clear();
        noteHostTimelineMovedLocked(-std::numeric_limits<float>::infinity());
        if (config_.binaryPlayback) {
            dupCache_ = {};
            // Restore the live format's labels — playback may have switched
            // them (e.g. a 2026 clip while the live game is 2025). Before any
            // live packet was seen the parser falls back to the 2025 catalog.
            liveStatus = parser_.statusRow();
        }
        strategy_.reset();
        ++liveStrategyGeneration_;
        enqueueLiveStrategyWork({StrategyWorkKind::Reset,
                                 liveStrategyGeneration_, liveStrategyFormat_,
                                 config_.strategyMinimumStops, false, {}});
        lastStrategyJson_.clear();
        liveLapState = liveLaps_.stateJson(liveSessionTime_);
    }
    requirementsCv_.notify_all();
    clearRecords();
    emitRow(writeJson(TypeOnlyRow{"playback_close"}));
    if (!liveStatus.empty()) emitRow(liveStatus);
    if (!liveLapState.empty()) emitRow(liveLapState);
    trackMapTracker_->noteLive();
    std::fprintf(stderr, "[close-trace] Engine::playerClose complete\n");
    std::fflush(stderr);
}

// ── Track maps ───────────────────────────────────────────────────────────────

TrackMapLibrary& Engine::trackMaps() { return *trackMaps_; }

void Engine::setTrackMapOptions(bool moddedMaps, bool generateMaps) {
    trackMapTracker_->setOptions(moddedMaps, generateMaps);
}

void Engine::refreshTrackMap() { trackMapTracker_->refresh(); }

std::string Engine::trackMapStateJson() const { return trackMapTracker_->currentJson(); }

std::string Engine::generateTrackMap(const std::string& path, std::string* errorOut) {
    TrackMapData map;
    if (!generateTrackMapFromRecording(path, map, errorOut)) return {};
    std::string id = trackMaps_->saveGenerated(std::move(map), errorOut);
    if (id.empty()) return id;
    emitRow(R"({"type":"track_maps_changed"})");
    trackMapTracker_->refresh();
    return id;
}

std::string Engine::resolveTrackMapForRecording(const std::string& path) const {
    TnrdReader::Summary summary;
    if (!TnrdReader::summarize(path, summary)) return {};
    TrackMapResolution resolution = trackMaps_->resolve(summary.header.track_id,
        summary.header.track_length_m.value_or(0), recordingFitSamples(path));
    resolution.scope = "recording";
    return writeJson(resolution);
}

// ── Host restore ─────────────────────────────────────────────────────────────

void Engine::noteHostTimelineMovedLocked(float sessionTime) {
    if (hostHidden_) hiddenRestoreFrom_ = std::min(hiddenRestoreFrom_, sessionTime);
    if (restorePending_) pendingRestoreFrom_ = std::min(pendingRestoreFrom_, sessionTime);
}

std::vector<std::string> Engine::hostLatestRowsLocked() {
    std::vector<std::string> rows;
    // Chart-history families come with the restore flush. Replaying an older
    // latest row of one would read as a timeline reversal in the host's tables
    // and truncate the rows streamed since the window was shown.
    const uint32_t mask = hostConsumerRowMask_ &
        (kRestoreRowMask | kStrategyRowBit) & ~kHistoricalRowMask;
    if (inPlayback_.load()) {
        auto tagged = reader_.latestOfTypesTagged(currentTime_, typesInMask(mask));
        for (auto& [type, row] : tagged) {
            if (type < dupCache_.size()) dupCache_[type] = row;
            rows.push_back(std::move(row));
        }
    } else {
        for (size_t type = 1; type < liveLatestRows_.size(); ++type)
            if ((mask & (1u << type)) && !liveLatestRows_[type].empty())
                rows.push_back(liveLatestRows_[type]);
        rows.push_back(liveLaps_.stateJson(liveSessionTime_));
    }
    return rows;
}

void Engine::setHostVisible(bool visible, uint64_t sequence) {
    bool playbackRestore = false;
    float playbackRestoreFrom = 0.0f;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (sequence != 0 && sequence <= hostVisibilitySequence_) return;
        if (sequence != 0) hostVisibilitySequence_ = sequence;
        const bool playback = inPlayback_.load();
        const float now = playback ? currentTime_ : liveSessionTime_;
        if (!visible) {
            if (hostHidden_) return;
            hostHidden_ = true;
            // A live restore that never reached the host leaves its gap open,
            // and so does a session change it was going to report.
            hiddenRestoreFrom_ = restorePending_ ? std::min(pendingRestoreFrom_, now) : now;
            if (!(restorePending_ && pendingSessionChanged_)) {
                hiddenSessionUid_ = liveSessionUid_;
                hiddenSessionUidKnown_ = liveSessionUidKnown_;
            }
            ++restoreGeneration_;
            restorePending_ = false;
            return;
        }

        // Without a recorded hide (the first call, or a hide that lost the
        // race to this show) the host may be missing anything.
        const float restoreFrom = hostHidden_
            ? hiddenRestoreFrom_ : -std::numeric_limits<float>::infinity();
        const bool sessionChanged = hostHidden_ && !playback &&
            (hiddenSessionUidKnown_ != liveSessionUidKnown_ ||
             hiddenSessionUid_ != liveSessionUid_);
        hostHidden_ = false;
        if (!config_.binaryPlayback) return;

        if (playback) {
            playbackRestore = true;
            playbackRestoreFrom = restoreFrom;
        } else {
            pendingRestoreFrom_ = sessionChanged ? 0.0f : std::max(0.0f, restoreFrom);
            pendingSessionChanged_ = sessionChanged;
            restorePending_ = true;
            issueLiveRestoreLocked();
        }
    }
    if (playbackRestore) runPlaybackRestore(playbackRestoreFrom);
}

void Engine::issueLiveRestoreLocked() {
    const uint64_t generation = ++restoreGeneration_;
    const float through = liveSessionTime_;
    const float from = pendingRestoreFrom_;
    const float windowFrom = hostConsumerWindowSeconds_ < 0.0f ? 0.0f
        : hostConsumerWindowSeconds_ == 0.0f ? liveLapStart_
        : std::max(0.0f, through - hostConsumerWindowSeconds_);
    const uint32_t chartMask = hostConsumerHistoryMask_ & kHistoricalRowMask;

    Sink::RestoreFlushInfo info;
    info.chartFrom = std::max(windowFrom, from);
    info.includesEvents = (hostConsumerRowMask_ & kRaceEventRowBit) != 0;
    info.eventsFrom = from;
    info.rowTypeMask = chartMask | (info.includesEvents ? kRaceEventRowBit : 0u);
    info.through = through;
    info.sessionChanged = pendingSessionChanged_;
    info.currentLapStart = liveLapStart_;
    info.lapNum = liveLapNum_;

    // Events ignore the chart window: in current-lap mode the host still needs
    // the events of every lap it missed. The chart columns carry each field's
    // value at chartFrom, so a range starting between samples still knows it.
    detail::LiveV6Store::HistoryRequest request;
    request.chartMask = chartMask;
    request.chartFrom = info.chartFrom;
    if (info.includesEvents) request.eventsFrom = info.eventsFrom;
    request.through = through;
    if (liveDiagnosticsEnabled_) {
        std::fprintf(stderr,
            "[playback-debug] host-restore-requested mode=live generation=%llu chartMask=0x%08x chartFrom=%.3f events=%d eventsFrom=%.3f through=%.3f sessionChanged=%d\n",
            static_cast<unsigned long long>(generation), chartMask, info.chartFrom,
            info.includesEvents ? 1 : 0, info.eventsFrom, through,
            info.sessionChanged ? 1 : 0);
        std::fflush(stderr);
    }

    Sink* const sink = sink_;
    if (!liveV6_) return;
    liveV6_->requestHistory(request,
        [this, sink, generation, info](detail::LiveV6History history) mutable {
            std::vector<std::string> latestRows;
            float restateTime = 0.0f;
            {
                std::lock_guard<std::mutex> lk(mutex_);
                if (generation != restoreGeneration_ || !restorePending_) return;
                restorePending_ = false;
                latestRows = hostLatestRowsLocked();
                restateTime = liveSessionTime_;
            }
            if (!sink) return;
            const size_t binarySize = history.columnar ? history.columnar->size() : 0;
            sink->onRestoreFlush(std::move(history.columnar), 0, binarySize,
                                 std::move(history.events), info);
            // After the flush: a session-changed restore resets the host, and
            // these rows must land on the new session, not be wiped by it.
            emitRows(latestRows);
            restateRecords(kRecordRowMask, restateTime);
        },
        // A rewind or new session replaced the timeline while the worker was
        // gathering; rewinds have already moved pendingRestoreFrom_ back.
        [this, generation] {
            std::lock_guard<std::mutex> lk(mutex_);
            if (generation != restoreGeneration_ || !restorePending_) return;
            issueLiveRestoreLocked();
        });
}

void Engine::runPlaybackRestore(float restoreFrom) {
    TnrdReader::SeekFlush flush;
    HistoryRead historyRead;
    bool columnarHistory = false;
    Sink::RestoreFlushInfo info;
    std::vector<std::string> latestRows;
    float restateTime = 0.0f;
    {
        std::unique_lock<std::mutex> lk(mutex_);
        requirementsCv_.wait(lk, [this] {
            return !inPlayback_.load() ||
                appliedRequirementsRequestId_ >= latestRequirementsRequestId_.load(std::memory_order_acquire);
        });
        if (!inPlayback_.load() || !config_.binaryPlayback) return;
        const float target = currentTime_;
        float lapStart = target;
        int lapNum = 0;
        reader_.currentLapAt(target, lapStart, lapNum);
        const float start = reader_.startTime();
        const float windowFrom = hostConsumerWindowSeconds_ < 0.0f ? start
            : hostConsumerWindowSeconds_ == 0.0f ? lapStart
            : std::max(start, target - hostConsumerWindowSeconds_);
        info.rowTypeMask = hostConsumerHistoryMask_ & kHistoricalRowMask;
        info.chartFrom = std::max(windowFrom, restoreFrom);
        info.through = target;
        info.currentLapStart = lapStart;
        info.lapNum = lapNum;
        if (liveDiagnosticsEnabled_) {
            std::fprintf(stderr,
                "[playback-debug] host-restore-requested mode=playback chartMask=0x%08x chartFrom=%.3f through=%.3f\n",
                info.rowTypeMask, info.chartFrom, target);
            std::fflush(stderr);
        }
        // Playback events come from the lap-blocks catalog the host already
        // holds in full; only chart history needs reading.
        if (info.rowTypeMask != 0 && target > info.chartFrom) {
            columnarHistory = prepareHistoryReadLocked(
                info.chartFrom, target, info.rowTypeMask, historyRead);
            if (!columnarHistory)
                flush = reader_.seekFlush(target, lapStart, false, info.rowTypeMask,
                                          target - info.chartFrom, false);
            // V6 history already seeds each field at the range start. V1-V5
            // status is cut strictly at it and their damage is resampled from
            // it onwards, so add the state in force just before the start.
            const uint32_t seedMask = info.rowTypeMask & kRestoreSeedRowMask;
            if (!columnarHistory && seedMask != 0 &&
                reader_.loadedFormat() != TnrdFormat::ChunkedV6) {
                const float before = std::nextafter(
                    info.chartFrom, -std::numeric_limits<float>::infinity());
                std::string seeds;
                for (auto& [type, row] : reader_.latestOfTypesTagged(before, typesInMask(seedMask))) {
                    (void)type;
                    seeds += row;
                    seeds.push_back('\n');
                }
                if (!seeds.empty()) {
                    if (flush.coldJson.empty()) seeds.pop_back();
                    flush.coldJson.insert(0, seeds);
                }
            }
        }
        latestRows = hostLatestRowsLocked();
        restateTime = target;
    }
    if (columnarHistory) {
        // A driver change or close abandons the read via the epoch.
        auto payload = runHistoryRead(historyRead, {}, true);
        if (!payload) return;
        flush.binaryBegin = 0;
        flush.binaryEnd = payload->size();
        flush.binaryStore = std::move(payload);
    }
    if (sink_) sink_->onRestoreFlush(std::move(flush.binaryStore), flush.binaryBegin,
                                     flush.binaryEnd, std::move(flush.coldJson), info);
    emitRows(latestRows);
    restateRecords(kRecordRowMask, restateTime);
}

void Engine::stopPlaybackThread() {
    playRun_.store(false);
    if (playThread_.joinable()) {
        std::fprintf(stderr, "[close-trace] joining playback thread\n");
        std::fflush(stderr);
        playThread_.join();
        std::fprintf(stderr, "[close-trace] playback thread joined\n");
        std::fflush(stderr);
    }
}

void Engine::emitPlaybackState() {
    std::string st;
    std::optional<float> secondTime;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        float start = reader_.startTime();
        PlaybackStateRow s;
        s.playing      = playing_;
        s.current_time = currentTime_ - start;
        s.total_time   = std::max(0.0f, reader_.totalTime() - start);
        s.speed        = speed_;
        s.start_time   = start;
        if (merged_) {
            const MergedPosition pos = mergedPositionAt(*merged_, mergedTime_);
            s.merged_time = pos.time;
            secondTime = mergedReadTime(*merged_, pos.segment, pos.b, &MergedSegment::b);
        }
        st = writeJson(s);
    }
    emitRow(st);
    if (secondTime) {
        std::lock_guard<std::mutex> lk(mergedCallbackMutex_);
        if (mergedPlayhead_) mergedPlayhead_(*secondTime);
    }
}

void Engine::playerSetMergedTimeline(std::optional<MergedLapTimelineRow> timeline) {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (timeline && timeline->segments.empty()) timeline.reset();
        merged_ = std::move(timeline);
        // Pick up from where file A is; a hold starts over from A's line.
        mergedTime_ = merged_ ? mergedTimeForA(*merged_, currentTime_).value_or(0.0) : 0.0;
    }
    emitPlaybackState();
}

void Engine::setMergedPlayheadCallback(MergedPlayheadCallback callback) {
    std::lock_guard<std::mutex> lk(mergedCallbackMutex_);
    mergedPlayhead_ = std::move(callback);
}

std::optional<float> Engine::mergedATimeLocked(const MergedPosition& pos) const {
    return mergedReadTime(*merged_, pos.segment, pos.a, &MergedSegment::a);
}

void Engine::playbackLoop() {
    using clock = std::chrono::steady_clock;
    auto last = clock::now();

    // Reused across ticks to avoid a per-tick allocation churn in binary mode.
    std::string          jsonBatch;
    std::vector<uint8_t> binBatch;
    std::vector<uint8_t> records;
    std::vector<std::string> otherRows;
    std::vector<std::string> strategyRows;

    while (playRun_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        auto now = clock::now();
        double dt = std::chrono::duration<double>(now - last).count();
        last = now;

        std::vector<std::string> batch;
        jsonBatch.clear();
        binBatch.clear();
        records.clear();
        otherRows.clear();
        strategyRows.clear();
        std::string strategyMsg;
        std::string restrictionMsg;
        std::string fastestLapMsg;
        std::string lapHistoryMsg;
        std::string lapMeasuresMsg;
        uint64_t tickSeekRequestId = 0;
        bool finished = false;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            if (!playing_) continue;
            if (latestSeekRequestId_.load(std::memory_order_acquire) != appliedSeekRequestId_) continue;
            tickSeekRequestId = appliedSeekRequestId_;
            double step = dt * speed_;
            if (step > 0.10) step = 0.10;
            float total = reader_.totalTime();
            bool  mergedEnded = false;
            if (merged_) {
                // Lap-synced: the merged clock runs and file A follows it,
                // holding just before its line while the slower file finishes.
                mergedTime_ = std::min(merged_->total, mergedTime_ + step);
                mergedEnded = mergedTime_ >= merged_->total;
                if (auto a = mergedATimeLocked(mergedPositionAt(*merged_, mergedTime_))) {
                    const float next = std::min(*a, total);
                    // Its next lap starting well past where it held (a stoppage
                    // between them): move the cursor there rather than playing
                    // the gap's rows in one tick.
                    if (next > currentTime_ + 1.0f) {
                        currentTime_ = next;
                        reader_.beginCursorPrime(currentTime_);
                        reader_.primeCursor();
                    } else if (next > currentTime_) {
                        currentTime_ = next;
                    }
                }
            } else {
                currentTime_ += (float)step;
            }

            bool  atEnd = currentTime_ >= total;
            if (atEnd) currentTime_ = total;

            // The setting can change mid-session, so the cursor can cross a
            // change without a driver switch. Silent unless the row differs.
            if (std::string next = reader_.driverRestrictionMessage(currentTime_);
                !next.empty() && next != lastDriverRestriction_) {
                lastDriverRestriction_ = next;
                restrictionMsg = std::move(next);
            }

            if (config_.binaryPlayback) {
                uint32_t seen = 0;
                reader_.pullUntilSplit(atEnd ? INFINITY : currentTime_,
                                       jsonBatch, binBatch, seen, &dupCache_);
                // Re-emit the session row when it delivered nothing this tick,
                // session_time moved to the playhead (only on ticks that
                // delivered something — a fully idle tick stays silent). The
                // record families need no repeat: hosts hold their state.
                if (seen != 0) {
                    for (uint8_t tid : kDupTypeIds) {
                        if (RecordStream::isRecordRow(tid)) continue;
                        if (!(consumerRowMask_ & (1u << tid))) continue;
                        if ((seen & (1u << tid)) || dupCache_[tid].empty()) continue;
                        std::string dup = dupCache_[tid];
                        setSessionTime(dup, currentTime_);
                        jsonBatch += dup;
                        jsonBatch.push_back('\n');
                    }
                }
            } else if (atEnd) {
                batch = reader_.drainRest();
            } else {
                batch = reader_.pullUntil(currentTime_);
            }

            // Sampled rows become records; the strategy calculation reads the
            // complete rows of the merged state, never a sparse sample.
            {
                std::lock_guard<std::mutex> rl(recordsMutex_);
                records_.addBinary(binBatch.data(), binBatch.size());
                const auto sort = [&](std::string_view row) {
                    const uint8_t type = rowTypeOf(row);
                    if (RecordStream::isRecordRow(type)) {
                        records_.addJson(row);
                        return;
                    }
                    if (type != 0 && (kStrategyDependencyMask & (1u << type)))
                        strategyRows.emplace_back(row);
                    if (type == 0 || (consumerRowMask_ & (1u << type)))
                        otherRows.emplace_back(row);
                };
                for (const auto& row : batch) sort(row);
                size_t start = 0;
                while (start < jsonBatch.size()) {
                    size_t nl = jsonBatch.find('\n', start);
                    if (nl == std::string::npos) nl = jsonBatch.size();
                    if (nl > start) sort(std::string_view(jsonBatch.data() + start, nl - start));
                    start = nl + 1;
                }
                records_.take(records, consumerRowMask_);
                records_.takeCompleteRows(kStrategyDependencyMask, strategyRows);
            }

            // While an asynchronous seek reconstruction is running, retain its
            // subsequent dependency rows instead of applying them to the stale
            // pre-seek reducer. The worker folds this catch-up tail into its
            // result atomically before committing it.
            bool strategyUpdated = false;
            for (auto& row : strategyRows) {
                if (playbackStrategyPending_) {
                    playbackStrategyPendingRows_.push_back(std::move(row));
                } else {
                    strategy_.ingestJson(row);
                    strategyUpdated = true;
                }
            }
            if (strategyUpdated) {
                std::string row = strategy_.snapshotJson();
                liveLatestRows_[kStrategyRowType] = row;
                if ((consumerRowMask_ & kStrategyRowBit) && row != lastStrategyJson_)
                    strategyMsg = row;
                lastStrategyJson_ = std::move(row);
            }
            fastestLapMsg = playbackFastestLapRowLocked(false);
            if (lapHistoryCar_ >= 0 && currentTime_ >= nextLapHistoryCheck_) {
                lapHistoryMsg = lapHistoryRowLocked(false);
                nextLapHistoryCheck_ = reader_.v6NextLapEndAfter(currentTime_);
            }
            if (currentTime_ >= nextLapMeasuresCheck_) {
                lapMeasuresMsg = lapMeasuresRowLocked(false);
                nextLapMeasuresCheck_ = reader_.v6NextLapEndAfter(currentTime_);
            }

            // Lap-synced, the slower file may still be finishing after A's end.
            if (merged_ ? mergedEnded : atEnd) {
                playing_ = false;
                finished = true;
            }
        }
        // A request registered after this tick was decoded owns the renderer
        // from here on. Drop the old batch and let its seek flush replace it.
        if (latestSeekRequestId_.load(std::memory_order_acquire) != tickSeekRequestId)
            continue;
        emitRows(otherRows);
        emitRecords(records);
        if (!restrictionMsg.empty()) emitRow(restrictionMsg);
        if (!fastestLapMsg.empty()) emitRow(fastestLapMsg);
        if (!lapHistoryMsg.empty()) emitRow(lapHistoryMsg);
        if (!lapMeasuresMsg.empty()) emitRow(lapMeasuresMsg);
        if (!strategyMsg.empty()) emitRow(strategyMsg);
        emitPlaybackState();
        if (finished) emitRow(writeJson(TypeOnlyRow{"playback_finished"}));
    }
}

} // namespace tnrp
