#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <optional>

#include "tnrp/RecordingDiscard.h"
#include "tnrp/RecordingScope.h"
#include "tnrp/TnrdFormat.h"
#include "tnrp/control_rows.h"

namespace tnrp::detail {
class TnrdOutputStream; class TnrdV6Writer; struct V6MemoryImage; struct V6ImageFilter;
}

namespace tnrp {

// Records parsed rows to .tnrd files. TNRD V6/chunked Zstandard is the default;
// TNRD V1/gzip remains available for legacy compatibility. Owns:
//   - per-session file rotation (new track/session => new file),
//   - a 30s rolling buffer so common short flashbacks avoid disk-side branching,
//   - V6 wall-clock branch cuts for append-only rewind/flashback recording,
//   - per-type dedup of state rows.
//
// With setRetainSession() it is also the live session's V6 store: its one V6
// writer keeps the whole session in memory whether or not anything is
// recorded, and a recording attaches a file to that writer, starting with
// everything held so far. Live history reads its memory images. A retained
// session's recording follows the RecordingScopes: one file of all drivers,
// one of the player alone, or both side by side.
//
// Not thread-safe; the engine serializes all calls.
class TnrdWriter {
public:
    using ErrorHandler = std::function<void(const std::string& operation,
                                            const std::string& message,
                                            const std::string& path)>;
    // A retained session's recording finished (see RecordingFinishedRow).
    using FinishedHandler = std::function<void(const RecordingFinishedRow&)>;

    struct MemoryStats {
        bool streamActive{};
        size_t retainedBytes{};
        size_t queuedEvents{};
        size_t queuedRetainedBytes{};
        size_t queuedRecordEvents{};
        size_t queuedNotePacketEvents{};
        size_t queuedControlEvents{};
        size_t queuedJsonBytes{};
        size_t queuedPacketBytes{};
        uint64_t oldestQueuedEventAgeMs{};
        size_t rollingEntries{};
        size_t rollingPayloadBytes{};
        size_t rollingPayloadCapacityBytes{};
        size_t rollingContainerCapacityBytes{};
        uint64_t rollingFlushBatches{};
        uint64_t rollingFlushEntriesProcessed{};
        uint64_t rollingFlushPayloadBytesProcessed{};
        size_t lastRollingFlushEntries{};
        size_t lastRollingFlushPayloadBytes{};
        size_t lastRollingFlushCopyCapacityBytes{};
        size_t peakRollingFlushEntries{};
        size_t peakRollingFlushPayloadBytes{};
        size_t peakRollingFlushCopyCapacityBytes{};
        uint64_t v6AppendBatches{};
        uint64_t v6AppendRowsProcessed{};
        uint64_t v6AppendPayloadBytesProcessed{};
        // Historical diagnostic key names retained for existing frontends;
        // these counters now describe the default V6 backend.
        size_t lastV6AppendRows{};
        size_t lastV6AppendPayloadBytes{};
        size_t lastV6SourceRowCapacityBytes{};
        size_t peakV6AppendRows{};
        size_t peakV6AppendPayloadBytes{};
        size_t peakV6SourceRowCapacityBytes{};
        size_t dedupeEntries{};
        size_t dedupePayloadBytes{};
        size_t dedupePayloadCapacityBytes{};
        size_t v6RetainedBytes{};
        size_t v6BuilderCount{};
        size_t v6BuilderPlainBytes{};
        size_t v6BuilderPlainCapacityBytes{};
        size_t v6BuilderRowIndexEntries{};
        size_t v6BuilderRowIndexCapacityBytes{};
        size_t v6ChunkCount{};
        size_t v6ChunkContainerCapacityBytes{};
        size_t v6ChunkRowIndexEntries{};
        size_t v6ChunkRowIndexCapacityBytes{};
        size_t v6BranchCount{};
        size_t v6BranchCapacityBytes{};
        size_t v6LapCount{};
        size_t v6StatusLapCount{};
        size_t v6EventCount{};
        size_t v6EventPayloadBytes{};
        size_t v6EventPayloadCapacityBytes{};
        size_t v6EventContainerCapacityBytes{};
        size_t v6LapStatusCapacityBytes{};
        uint64_t v6ChunkWrites{};
        uint64_t v6ChunkPlainBytesProcessed{};
        uint64_t v6ChunkCompressedBytesWritten{};
        uint64_t v6CompressionBufferBytesAllocated{};
        size_t v6CompressionScratchCapacityBytes{};
        size_t v6CompressionContextBytes{};
        size_t v6LastChunkPlainBytes{};
        size_t v6LastChunkCompressedBytes{};
        size_t v6LastCompressionBufferCapacityBytes{};
        size_t v6PeakCompressionBufferCapacityBytes{};
        uint64_t v6CheckpointWrites{};
        uint64_t v6CheckpointScratchBytesAllocated{};
        size_t v6LastCheckpointScratchBytes{};
        size_t v6PeakCheckpointScratchBytes{};
        size_t v6LastCheckpointDirectoryBytes{};
        size_t v6PeakCheckpointDirectoryBytes{};
        size_t v6LastCheckpointRowIndexBytes{};
        size_t v6PeakCheckpointRowIndexBytes{};
        // The retained live session (setRetainSession), when there is one. Its
        // memory is part of v6RetainedBytes.
        bool sessionRetained{};
        bool sessionFileAttached{};
        size_t v6PendingLapCount{};
        size_t v6PendingLapBytes{};
        size_t v6MemoryChunkBytes{};
        size_t v6MemorySharedRecords{};
        size_t v6MemorySharedBytes{};
        uint64_t v6UncommittedLaps{};
    };
    using MemoryImageCallback = std::function<void(std::shared_ptr<const detail::V6MemoryImage>)>;

    explicit TnrdWriter(ErrorHandler errorHandler = {}, FinishedHandler finishedHandler = {});
    ~TnrdWriter();

    // Source-compatible default recording entry point: writes TNRD V6.
    void setLogging(bool enabled, const std::string& outputDir);
    void setLoggingZstd(bool enabled, const std::string& outputDir);
    // Zstandard level applied to V6 recordings opened after this call. The
    // default is 9; callers that need cheaper writes can lower it.
    void setCompressionLevel(int level);
    int compressionLevel() const { return compressionLevel_; }
    [[deprecated("TNRD V1/gzip writing is retained only for compatibility; use setLoggingZstd")]]
    void setLoggingGzip(bool enabled, const std::string& outputDir);
    bool loggingEnabled() const { return wantRecord_; }
    // Which drivers each session category records. Applies from the next
    // recording file; one already open keeps the scope it started with.
    // Only a retained session honours it; other recordings keep every driver.
    void setRecordingScopes(const RecordingScopes& scopes);
    // Which finished recordings are deleted, judged as each file closes, for
    // any reason. Only V6 files that closed without an error are judged.
    void setRecordingDiscard(const RecordingDiscard& discard);
    // Exempts one file from that rule (see Engine::keepRecording).
    void keepRecording(const std::string& path);

    // Cheap atomic mirror of "logging enabled" intent, updated synchronously in
    // setLogging(). The engine checks this before doing any per-packet recording
    // work (datagram copy, per-row json enqueue); when logging is off it skips the
    // whole pipeline. Mirrors intent rather than stream-open state so behaviour is
    // identical to before whenever logging is on (no dropped packets at session start).
    bool isRecording() const { return recording_.load(std::memory_order_relaxed); }

    // Called for every parsed packet selected for recording BEFORE its rows are
    // recorded. Handles flashback truncation and starts a new file when the
    // session packet reports a new track/session.
    void notePacket(uint16_t format, uint8_t packetId, float sessionTime,
                    const uint8_t* data, int length);

    // Apply an authoritative FLBK target before recording the event/new V6 branch.
    void rewind(float sessionTime);

    // Append one serialised JSON row to the rolling buffer (deduped, flushed lazily).
    void record(const std::string& json, float sessionTime);

    // Synchronous writer-thread barriers. They first drain all events queued by
    // the UDP thread. flushToDisk keeps the stream open; closeActiveStream also
    // finalizes it. Both are safe to call from Engine control/shutdown threads.
    // A retained session survives closeActiveStream; only its file closes.
    // `reason` is reported in RecordingFinishedRow; "shutdown" reports nothing.
    void flushToDisk();
    void closeActiveStream(const std::string& reason = "closed");
    MemoryStats memoryStats() const;

    // Keep the live session's V6 writer in memory (see the class comment).
    // The engine then feeds every packet, recording or not. Set it before the
    // first packet.
    void setRetainSession(bool retain);
    bool retainsSession() const { return retainRequested_.load(std::memory_order_relaxed); }
    // A new live session: the retained one is dropped, its file finished.
    void resetSession();
    // A memory image of the retained session, built on the writer thread
    // after every event queued before this call, and handed to `done` there.
    // Null when no session is retained.
    void requestMemoryImage(const detail::V6ImageFilter& filter, MemoryImageCallback done);

private:
    struct BufferEntry { std::string line; float sessionTime; };

    enum class EventType { SetLogging, Rewind, NotePacket, Record, Flush, Close,
                           SetRetain, ResetSession, MemoryImage, SetScopes,
                           SetDiscard, KeepRecording };

    struct WriterEvent {
        EventType             type;
        bool                  enabled;
        std::string           outputDir;  // KeepRecording: the file
        TnrdFormat            tnrdFormat{TnrdFormat::ChunkedV6};
        uint16_t              format;
        uint8_t               packetId;
        float                 sessionTime;
        uint64_t              wallClockMs{};
        uint64_t              queuedAtMs{};
        std::vector<uint8_t>  packetData;
        // 2026 Car Telemetry 2 m_2026Regulations, read on the receive thread.
        std::optional<bool>   regulations2026;
        std::string           json;   // serialised JSON row
        std::shared_ptr<std::promise<void>> completion;
        std::shared_ptr<const detail::V6ImageFilter> imageFilter;
        MemoryImageCallback   imageDone;
        RecordingScopes       scopes;
        RecordingDiscard      discard;
        std::string           reason;  // Close: why, for RecordingFinishedRow
    };

    static constexpr float BUFFER_WINDOW_S = 30.0f;
    static constexpr uint64_t ROLLING_DRAIN_INTERVAL_MS = 250;
    static constexpr size_t ROLLING_DRAIN_ROW_THRESHOLD = 512;

    void writerLoop();

    mutable std::mutex      mu_;
    std::condition_variable cv_;
    std::queue<WriterEvent> queue_;
    size_t                  queuedRetainedBytes_{}; // guarded by mu_
    size_t                  queuedRecordEvents_{};  // guarded by mu_
    size_t                  queuedNotePacketEvents_{}; // guarded by mu_
    size_t                  queuedJsonBytes_{};     // guarded by mu_
    size_t                  queuedPacketBytes_{};   // guarded by mu_
    std::thread             diskThread_;
    std::atomic<bool>       stop_{false};
    std::atomic<bool>       recording_{false};  // mirrors "logging enabled" intent
    std::atomic<bool>       retainRequested_{false};  // mirrors setRetainSession

    bool        wantRecord_         = false;
    // Writer thread: v6Writer_ is the retained session's memory writer, open
    // for the whole session, rather than one per file.
    bool        retainSession_      = false;
    float       sessionLatest_      = -std::numeric_limits<float>::infinity();
    // The retained session sent SEND. Its recording is finished, and a new
    // file would only repeat all of it, so none starts until the next session.
    bool        sessionEnded_       = false;
    int         compressionLevel_   = 9;
    TnrdFormat  writeFormat_        = TnrdFormat::ChunkedV6;
    std::string outputDirectory_;
    std::unique_ptr<detail::TnrdOutputStream> activeStream_;
    std::unique_ptr<detail::TnrdV6Writer> v6Writer_;
    std::string activePath_;
    // A retained session's recording: its files (empty when not written),
    // the scope it started with, and what the finished row reports.
    RecordingScopes scopes_;
    RecordingScope activeScope_ = RecordingScope::AllDrivers;
    // Deleting recordings not worth keeping. A file with an error reported
    // against it is kept, since what it holds cannot be judged.
    RecordingDiscard discard_;
    std::string keepPath_;
    std::unordered_set<std::string> failedPaths_;
    std::string activeAllPath_;
    std::string activeDriverPath_;
    int         activeSessionType_  = -1;
    std::string activeSessionName_;
    std::string activeTrackName_;
    int         currentTrackId_     = -1;
    int         currentSessionType_ = -1;
    float       lastSessionTime_    = -1.0f;
    float       v4LastCheckpointTime_ = -1.0f;

    // Durability: force a codec flush on a cadence so a crash/power-loss leaves
    // a stream that is still decodable up to the last complete flushed row.
    int         rowsSinceFlush_     = 0;
    static constexpr int FLUSH_EVERY_ROWS = 300;  // ~5 s at buffered cadence
    static constexpr float V4_CHECKPOINT_INTERVAL_S = 30.0f;

    std::deque<BufferEntry>                      rollingBuffer_;
    std::vector<std::pair<std::string_view, float>> v6SourceRowViews_;
    uint64_t                                      lastRollingDrainMs_{};
    std::unordered_map<std::string, std::string> dedupeCache_;
    ErrorHandler                                  errorHandler_;
    FinishedHandler                               finishedHandler_;
    std::string                                   lastReportedError_;
    mutable std::mutex                            memoryStatsMutex_;
    MemoryStats                                   publishedMemoryStats_;
    uint64_t                                      lastMemoryStatsPublishMs_{};
    uint64_t                                      rollingFlushBatches_{};
    uint64_t                                      rollingFlushEntriesProcessed_{};
    uint64_t                                      rollingFlushPayloadBytesProcessed_{};
    size_t                                        lastRollingFlushEntries_{};
    size_t                                        lastRollingFlushPayloadBytes_{};
    size_t                                        lastRollingFlushCopyCapacityBytes_{};
    size_t                                        peakRollingFlushEntries_{};
    size_t                                        peakRollingFlushPayloadBytes_{};
    size_t                                        peakRollingFlushCopyCapacityBytes_{};
    uint64_t                                      v6AppendBatches_{};
    uint64_t                                      v6AppendRowsProcessed_{};
    uint64_t                                      v6AppendPayloadBytesProcessed_{};
    size_t                                        lastV6AppendRows_{};
    size_t                                        lastV6AppendPayloadBytes_{};
    size_t                                        lastV6SourceRowCapacityBytes_{};
    size_t                                        peakV6AppendRows_{};
    size_t                                        peakV6AppendPayloadBytes_{};
    size_t                                        peakV6SourceRowCapacityBytes_{};
    struct V6ActivityTotals {
        uint64_t chunkWrites{};
        uint64_t chunkPlainBytesProcessed{};
        uint64_t chunkCompressedBytesWritten{};
        uint64_t compressionBufferBytesAllocated{};
        size_t lastChunkPlainBytes{};
        size_t lastChunkCompressedBytes{};
        size_t lastCompressionBufferCapacityBytes{};
        size_t peakCompressionBufferCapacityBytes{};
        uint64_t checkpointWrites{};
        uint64_t checkpointScratchBytesAllocated{};
        size_t lastCheckpointScratchBytes{};
        size_t peakCheckpointScratchBytes{};
        size_t lastCheckpointDirectoryBytes{};
        size_t peakCheckpointDirectoryBytes{};
        size_t lastCheckpointRowIndexBytes{};
        size_t peakCheckpointRowIndexBytes{};
    } closedV6Activity_;

    static const std::unordered_set<std::string>& dedupeTypes();
    static size_t eventRetainedBytes(const WriterEvent& event);
    void pushEventLocked(WriterEvent event);
    void publishMemoryStatsOnWriterThread(bool force = false);

    void startNewStream(int trackId, int trackLengthM, int formula, int sessionType, int format);
    bool flushBufferToDisk(size_t entryCount, bool allowV4Checkpoint = true);
    void discardRollingPrefix(size_t entryCount);
    void flushToDiskOnWriterThread();
    void closeActiveStreamOnWriterThread(const char* reason = "closed");
    void reportFinished(const char* reason, bool intact);
    bool discardIfUnwanted(const std::string& path);
    void flushOldBufferEntries();
    void truncateTimeline(float newSessionTime, uint64_t wallClockMs);
    bool isDuplicate(const std::string& type, const std::string& json);
    void reportError(const std::string& operation, const std::string& message,
                     const std::string& path);
    void clearReportedError();

    void setLoggingForFormat(bool enabled, const std::string& outputDir, TnrdFormat format);
    // A file is being written: a legacy stream, a V6 file of its own, or a
    // file attached to the retained session.
    bool streamActive() const;
    void ensureSessionWriter(uint16_t format);
    void noteV6FileError();
    void dropSession(bool damaged);
    void accumulateV6Activity();
};

} // namespace tnrp
