#pragma once

#include "tnrp/RecordStream.h"
#include "tnrp/TnrdReader.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace tnrp {

// One tick's rows from the second file's stream (SecondaryStream).
struct SecondaryStreamBatch {
    std::string json;                 // newline-joined rows that are not records
    std::vector<uint8_t> binary;      // records (tag 6) of the sampled families
    // The followed car's lap at the batch's end, and where it started.
    int lapNum = 0;
    float lapStart = 0.0f;
    float time = 0.0f;
    // A flush: the lap's history from lapStart to `time`, and the longer
    // families' from longFrom; the stream's rows carry on after it.
    bool flush = false;
    std::vector<uint8_t> history;     // V6 column blocks; empty without V6 history
    std::vector<uint8_t> longHistory;
    float longFrom = 0.0f;
    // A recording without column history (before V6) flushes as file A's seek
    // does for those: packed hot rows and the rest as JSON, both spans.
    std::vector<uint8_t> historyBinary;
    std::string historyJson;
};

// File B's rows at its moment on the lap-synced playhead (the second-file
// comparison), streamed the way the engine streams file A's
// (Engine::playbackLoop). The engine's merged clock sets where B is
// (Engine::setMergedPlayheadCallback → setTarget); this keeps a playback cursor
// on its own handle on B's file, reads forward to there with pullUntilSplit()
// every 16 ms, and hands what it read to the batch callback as one batch per
// tick, on its own thread.
//
// Like A's seek, a jump (backwards, more than a second ahead, a new driver, a
// restart, a longer history wanted) first sends a flush: the followed car's
// history to the new time as column blocks (the seek flush's format) and the
// newest row of every family at that time; the stream then carries on from
// there. The history starts at the followed car's lap, or, for the families
// B's longer windows show (time windows, Stint and All Laps, Trends), as far
// back as those need, as A's history covers its widest visible window.
// Rows: session, timing, participants and positions for every car; the
// followed car's telemetry, status, damage, lap, motion and tyre sets; and its
// completed laps with their ERS and fuel (lap_trends), at each lap end, as the
// engine pushes A's lap history. setRowMask narrows them to the open page's.
class SecondaryStream {
public:
    using BatchCallback = std::function<void(std::unique_ptr<SecondaryStreamBatch>)>;

    SecondaryStream();
    ~SecondaryStream();
    SecondaryStream(const SecondaryStream&) = delete;
    SecondaryStream& operator=(const SecondaryStream&) = delete;

    // Loads B (blocking: call off the UI thread). False when it did not open;
    // [error] then says why. [header]: B's header, when it opened.
    bool open(const std::string& path, HeaderRow* header = nullptr, std::string* error = nullptr);
    void close();

    // Runs [read] with B's reader under the stream's lock, so B's lap reads
    // (charts, Analysis, lap pickers) use the reader that streams it instead
    // of loading B a second time. False, without calling it, when B is not loaded.
    bool readRecording(const std::function<void(const TnrdReader&)>& read);

    // B's RPM axis top (16000/20000/24000, tnrp/RpmAxis.h) from its recorded
    // player's peak; kRpmAxisDefault when B is not loaded. Frontends draw both
    // files' charts on the higher of A's and B's.
    int rpmAxisMax();

    // B's session time at the playhead (the engine's merged clock).
    void setTarget(float t) { target_.store(std::isfinite(t) ? t : NAN); }

    // Whether a page shows B's streamed rows; the car followed in B (-1: its
    // recorded player); and the families B's longer windows show (row type
    // bits) with how far back (seconds; -1 the whole race; 0 none). Turning
    // it on, another car or another history starts with a flush.
    void configure(bool enabled, int driver, uint32_t longMask, float longSeconds);

    // The families the open page shows from B (row type bits), as the engine's
    // stream mask does for A: B reads and sends only those (see streamedRows).
    // kRowMask, the default, sends every family. Families it adds start with a
    // flush, so their newest rows arrive at once.
    void setRowMask(uint32_t rowMask);

    // The car selected in B's Standings tower (-1 when none), as
    // Engine::playerSetFocusDriver for A.
    void setFocusDriver(int driverIndex);

    // The car whose lap-times view is open on B (-1 when none), as
    // Engine::setLapHistoryCar for A.
    void setLapHistoryCar(int carIdx);

    // Called on the stream's thread with each batch; replaces any earlier one.
    void setBatchCallback(BatchCallback callback);

    // Row type bits (Engine.cpp rowTypeOf). The followed car's chart families
    // (telemetry, status, damage, lap, motion, motion_ex), flushed as history
    // on a jump.
    static constexpr uint32_t kHistoryMask = (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 11) | (1u << 12);
    // ...and session, timing, participants, every car's status, tyre sets,
    // positions and each car's lap history.
    static constexpr uint32_t kRowMask = kHistoryMask | (1u << 5) | (1u << 7) | (1u << 8) | (1u << 9) | (1u << 10) | (1u << 13) | (1u << 14);
    // Sent whatever the page: the followed car's lap (B's lap number and lap
    // start), the session and the driver names.
    static constexpr uint32_t kAlwaysMask = (1u << 4) | (1u << 5) | (1u << 8);

    // What B streams for a page's [rowMask] and the families its longer
    // windows hold ([longMask]).
    static constexpr uint32_t streamedRows(uint32_t rowMask, uint32_t longMask) {
        return (rowMask | longMask | kAlwaysMask) & kRowMask;
    }

private:
    static constexpr int kCarSlots = 24;

    void readHistory(float from, float to, uint32_t mask, std::vector<uint8_t>& out);
    void readFlush(float target, float lapStart, uint32_t mask, bool all, float windowSeconds, SecondaryStreamBatch& out);
    void flushTo(float target, SecondaryStreamBatch& out);
    // Points the reader at streamedRows(); a flush when that gained families.
    void applyRowMask();
    void loop();

    std::mutex mutex_;
    TnrdReader reader_;
    RecordStream records_;        // the sampled rows' merged state (batch.binary)
    std::unique_ptr<TnrdReader::HistoryReader> history_;
    bool loaded_ = false;
    bool enabled_ = false;
    bool hasMguh_ = false;
    int driver_ = -1;
    uint32_t longMask_ = 0;
    float longSeconds_ = 0.0f;
    uint32_t rowMask_ = kRowMask;       // the page's families (setRowMask)
    uint32_t streamMask_ = kRowMask;    // what the reader streams (streamedRows)
    int trendsLap_ = -1;          // lap number at the last Trends check
    int fastestCar_ = -2;         // the fastest-lap holder last sent (-2: none)
    int lapHistoryCar_ = -1;      // the lap-times view's car (-1: none)
    int focusDriver_ = -1;        // the car selected in B's tower (-1: none)
    bool focusPending_ = false;   // apply focusDriver_ on the next tick
    bool lapHistoryForce_ = false;  // send its row on the next tick
    float nextLapHistoryCheck_ = std::numeric_limits<float>::infinity();
    std::string lastLapHistoryJson_;
    std::string lastTrendsJson_;
    float cursor_ = NAN;         // the time the stream has delivered through
    std::atomic<float> target_{NAN};
    std::atomic<bool> run_{true};
    std::mutex callbackMutex_;
    BatchCallback callback_;
    std::thread thread_;          // last: starts once everything above exists
};

} // namespace tnrp
