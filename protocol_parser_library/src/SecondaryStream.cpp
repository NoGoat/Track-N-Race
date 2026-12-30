#include "tnrp/SecondaryStream.h"

#include "tnrp/Capabilities.h"
#include "tnrp/DriverLapHistory.h"
#include "tnrp/RpmAxis.h"
#include "tnrp/control_rows.h"

#include <glaze/glaze.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace tnrp {

SecondaryStream::SecondaryStream() : thread_([this] { loop(); }) {}

SecondaryStream::~SecondaryStream() {
    run_.store(false);
    if (thread_.joinable()) thread_.join();
}

void SecondaryStream::setBatchCallback(BatchCallback callback) {
    std::lock_guard<std::mutex> lock(callbackMutex_);
    callback_ = std::move(callback);
}

bool SecondaryStream::open(const std::string& path, HeaderRow* outHeader, std::string* outError) {
    std::lock_guard<std::mutex> lock(mutex_);
    history_.reset();
    reader_.close();
    // Loaded as the engine loads file A in Electron (binaryPlayback and
    // sparseV6Playback), so pullUntilSplit() hands out the same rows A's
    // playback does: packed hot rows, sparse per-car patches.
    reader_.setBinaryPlayback(true);
    reader_.setSparseV6Playback(true);
    reader_.setPlaybackRowMask(streamMask_, 0.0f);
    HeaderRow header;
    loaded_ = reader_.load(path, header);
    hasMguh_ = loaded_ && hasMguh(presentationFormat(
        header.protocol >= 2024 ? static_cast<uint16_t>(header.protocol) : 2025,
        header.regulations_2026, header.formula));
    if (outHeader && loaded_) *outHeader = header;
    if (outError && !loaded_) *outError = reader_.lastError();
    if (!loaded_) {
        std::fprintf(stderr, "[secondary] second file stream did not open: %s\n", reader_.lastError().c_str());
    } else {
        std::string error;
        history_ = reader_.openHistoryReader(&error);
        if (!history_ && !error.empty())
            std::fprintf(stderr, "[secondary] second file stream has no column history: %s\n", error.c_str());
        if (driver_ >= 0) reader_.setPlaybackDriver(driver_, false, reader_.startTime());
    }
    cursor_ = NAN;
    trendsLap_ = -1;
    records_.clear();
    lastLapHistoryJson_.clear();
    lapHistoryForce_ = true;
    // A load starts with no focus car; the one selected is applied again.
    focusPending_ = true;
    return loaded_;
}

bool SecondaryStream::readRecording(const std::function<void(const TnrdReader&)>& read) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!loaded_) return false;
    read(reader_);
    return true;
}

int SecondaryStream::rpmAxisMax() {
    std::lock_guard<std::mutex> lock(mutex_);
    return loaded_ ? tnrp::rpmAxisMax(reader_.peakRpm()) : kRpmAxisDefault;
}

void SecondaryStream::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    history_.reset();
    reader_.close();
    loaded_ = false;
    cursor_ = NAN;
    target_.store(NAN);
}

void SecondaryStream::configure(bool enabled, int driver, uint32_t longMask, float longSeconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    longMask &= kHistoryMask;
    if (longMask == 0 || longSeconds == 0.0f) { longMask = 0; longSeconds = 0.0f; }
    if (driver != driver_) {
        driver_ = driver;
        if (loaded_) reader_.setPlaybackDriver(driver, false, std::isfinite(cursor_) ? cursor_ : reader_.startTime());
        cursor_ = NAN;
        trendsLap_ = -1;
    }
    if (longMask != longMask_ || longSeconds != longSeconds_) {
        longMask_ = longMask;
        longSeconds_ = longSeconds;
        cursor_ = NAN;
        applyRowMask();
    }
    if (enabled && !enabled_) cursor_ = NAN;
    enabled_ = enabled;
}

void SecondaryStream::setRowMask(uint32_t rowMask) {
    std::lock_guard<std::mutex> lock(mutex_);
    rowMask_ = rowMask & kRowMask;
    applyRowMask();
}

void SecondaryStream::applyRowMask() {
    const uint32_t mask = streamedRows(rowMask_, longMask_);
    if (mask == streamMask_) return;
    const bool gained = (mask & ~streamMask_) != 0;
    streamMask_ = mask;
    float at = std::isfinite(cursor_) ? cursor_ : target_.load();
    if (!std::isfinite(at)) at = 0.0f;
    reader_.setPlaybackRowMask(mask, at);
    if (gained) cursor_ = NAN;
}

void SecondaryStream::setFocusDriver(int driverIndex) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (driverIndex == focusDriver_) return;
    focusDriver_ = driverIndex;
    focusPending_ = true;
}

void SecondaryStream::setLapHistoryCar(int carIdx) {
    std::lock_guard<std::mutex> lock(mutex_);
    lapHistoryCar_ = carIdx >= 0 && carIdx < kCarSlots ? carIdx : -1;
    lastLapHistoryJson_.clear();
    lapHistoryForce_ = true;
}

void SecondaryStream::readHistory(float from, float to, uint32_t mask, std::vector<uint8_t>& out) {
    TnrdReader::HistoryRequest request;
    if (!history_ || mask == 0 || !reader_.rangeHistoryRequest(from, to, mask, driver_, {}, request)) return;
    std::string error;
    if (!history_->read(request, out, &error, {})) {
        std::fprintf(stderr, "[secondary] second file flush read failed: %s\n", error.c_str());
        out.clear();
    }
}

void SecondaryStream::readFlush(float target, float lapStart, uint32_t mask, bool all, float windowSeconds, SecondaryStreamBatch& out) {
    if (mask == 0) return;
    const auto flush = reader_.seekFlush(target, lapStart, all, mask, windowSeconds, false);
    if (flush.binaryStore && flush.binaryEnd > flush.binaryBegin)
        out.historyBinary.insert(out.historyBinary.end(), flush.binaryStore->begin() + flush.binaryBegin,
                                 flush.binaryStore->begin() + flush.binaryEnd);
    out.historyJson += flush.coldJson;
    if (!out.historyJson.empty() && out.historyJson.back() != '\n') out.historyJson.push_back('\n');
}

void SecondaryStream::flushTo(float target, SecondaryStreamBatch& out) {
    out.flush = true;
    const uint32_t lapMask = kHistoryMask & streamMask_ & ~longMask_;
    if (longMask_)
        out.longFrom = longSeconds_ < 0.0f ? reader_.startTime()
            : std::max(reader_.startTime(), std::min(out.lapStart, target - longSeconds_));
    if (history_) {
        readHistory(out.lapStart, target, lapMask, out.history);
        if (longMask_) readHistory(out.longFrom, target, longMask_, out.longHistory);
    } else {
        readFlush(target, out.lapStart, lapMask, false, 0.0f, out);
        if (longMask_) readFlush(target, out.lapStart, longMask_, longSeconds_ < 0.0f,
                                 longSeconds_ > 0.0f ? target - out.longFrom : 0.0f, out);
    }
    std::vector<uint8_t> types;
    for (uint8_t type = 1; type < 16; ++type)
        if (streamMask_ & (1u << type)) types.push_back(type);
    for (auto& [type, line] : reader_.latestOfTypesTagged(target, types)) {
        out.json += line;
        out.json.push_back('\n');
    }
    reader_.setCursor(target);
}

void SecondaryStream::loop() {
    while (run_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        const float target = target_.load();
        if (!std::isfinite(target)) continue;
        auto batch = std::make_unique<SecondaryStreamBatch>();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!loaded_ || !enabled_) continue;
            // A new focus car: its private families join the playback lanes
            // from where the stream is, and its status is sent at once, as
            // Engine::playerSetFocusDriver does (v6FocusStatusSnapshot).
            const bool focusChanged = focusPending_;
            if (focusPending_) {
                focusPending_ = false;
                reader_.setV6FocusDriver(focusDriver_, std::isfinite(cursor_) ? cursor_ : target);
            }
            const bool jump = !std::isfinite(cursor_) || target < cursor_ || target > cursor_ + 1.0f;
            batch->time = target;
            batch->lapStart = target;
            reader_.currentLapAt(target, batch->lapStart, batch->lapNum);
            if (jump) {
                flushTo(target, *batch);
            } else if (target > cursor_) {
                uint32_t seen = 0;
                reader_.pullUntilSplit(target, batch->json, batch->binary, seen);
            }
            cursor_ = target;
            if (focusChanged) {
                for (auto& row : reader_.v6FocusStatusSnapshot(target)) {
                    batch->json += row;
                    batch->json.push_back('\n');
                }
            }
            // The fastest-lap holder, which V6 recordings derive from their
            // lap summaries, as the engine sends A's
            // (Engine::playbackFastestLapRowLocked): on a flush and when it
            // changes. Other formats find it from session_history_fastest.
            FastestLapRow fastest;
            if (reader_.v6FastestLapAt(target, fastest) && (jump || fastest.car_idx != fastestCar_)) {
                fastestCar_ = fastest.car_idx;
                std::string row;
                (void)glz::write_json(fastest, row);
                batch->json += row;
                batch->json.push_back('\n');
            }
            // A final lap can complete without the current lap number changing.
            const bool lapEnded = target >= nextLapHistoryCheck_;
            if (jump || lapEnded)
                nextLapHistoryCheck_ = reader_.v6NextLapEndAfter(target);
            // The lap-times view's car: its driver_lap_history row, as the
            // engine pushes A's (Engine::lapHistoryRowLocked): when claimed or
            // on a jump, and when the cursor passes a lap end if it changed.
            if (lapHistoryCar_ >= 0 && (jump || lapHistoryForce_ || lapEnded)) {
                const bool force = jump || lapHistoryForce_;
                lapHistoryForce_ = false;
                const auto history = buildDriverLapHistory(lapHistoryCar_, kCarSlots,
                    [&](int car, int* stintStartLap) {
                        auto row = reader_.driverLapHistory(car, target);
                        if (stintStartLap) *stintStartLap = row.stint_start_lap;
                        return std::move(row.laps);
                    });
                std::string row;
                (void)glz::write_json(history, row);
                if (force || row != lastLapHistoryJson_) {
                    lastLapHistoryJson_ = row;
                    batch->json += row;
                    batch->json.push_back('\n');
                }
            }
            // The lap-end index covers every car. Suppress unchanged updates
            // when another car crosses the line.
            if (jump || lapEnded || batch->lapNum != trendsLap_) {
                trendsLap_ = batch->lapNum;
                auto row = reader_.lapTrendsMessage(driver_, target, hasMguh_);
                if (jump || row != lastTrendsJson_) {
                    lastTrendsJson_ = std::move(row);
                    batch->json += lastTrendsJson_;
                    batch->json.push_back('\n');
                }
            }
            // Sampled rows leave as records, as file A's do (Engine::emitRecords).
            if (jump) records_.clear();
            records_.addBinary(batch->binary.data(), batch->binary.size());
            std::string other;
            size_t start = 0;
            while (start < batch->json.size()) {
                size_t end = batch->json.find('\n', start);
                if (end == std::string::npos) end = batch->json.size();
                const std::string_view row(batch->json.data() + start, end - start);
                if (!row.empty() && !records_.addJson(row)) {
                    other += row;
                    other.push_back('\n');
                }
                start = end + 1;
            }
            batch->json = std::move(other);
            batch->binary.clear();
            records_.take(batch->binary);
        }
        if (!batch->flush && batch->json.empty() && batch->binary.empty()) continue;
        std::lock_guard<std::mutex> lock(callbackMutex_);
        if (callback_) callback_(std::move(batch));
    }
}

} // namespace tnrp
