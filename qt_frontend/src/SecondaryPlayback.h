#pragma once

#include "PlaybackPatchMerger.h"
#include "TnrdPlayer.h"

#include <QObject>
#include <QThreadPool>
#include <QString>
#include <QVector>

#include <limits>
#include <memory>
#include <optional>
#include <utility>

#include <tnrp/AnyRow.h>
#include <tnrp/RecordRowState.h>
#include <tnrp/SecondaryStream.h>
#include <tnrp/control_rows.h>

class SessionModel;

// File B playing beside file A on the lap-synced timeline (the second-file
// comparison). tnrp::SecondaryStream reads B forward to its place on the
// engine's merged clock; this decodes what it sends exactly as file A's rows
// are decoded: a flush's history (the seek-flush format) and the followed
// car's streamed rows go into B's own SessionModel, which B's chart halves
// draw; the newest row of every family is kept for the cards and pages.
class SecondaryPlayback : public QObject {
    Q_OBJECT
public:
    explicit SecondaryPlayback(QObject* parent = nullptr);
    ~SecondaryPlayback() override;

    // The stream object the engine's merged-playhead callback feeds.
    std::shared_ptr<tnrp::SecondaryStream> stream() const { return stream_; }
    SessionModel* model() const { return model_; }

    // Opens B (the stream reads it on a worker thread). `catalog` is B's lap
    // catalog, for its lap boundaries.
    void open(const QString& path, const tnrp::PlaybackLapBlocksRow& catalog);
    void close();
    bool isOpen() const { return open_; }

    // Streams while pages show B. `driver`: the car followed in B (-1: its player).
    void setEnabled(bool enabled, int driver = -1);
    // How far back B's flushes reach for the longer windows (row type bits and
    // seconds, -1 the whole race), as file A's history covers its widest window.
    void setHistory(uint32_t rowTypeMask, float seconds);
    // The row families the open page shows from B (row type bits), as file A's
    // stream mask: B's stream reads and sends only those (SecondaryStream::setRowMask).
    void setRowMask(uint32_t rowTypeMask);

    // B's position: its session time at the playhead and the followed car's lap.
    float time() const { return time_; }
    int lapNum() const { return lapNum_; }

    // The newest row of each family at B's playhead (empty before the first flush).
    const std::optional<TelemetryRow>& telemetry() const { return telemetry_; }
    const std::optional<StatusRow>& status() const { return status_; }
    const std::optional<DamageRow>& damage() const { return damage_; }
    const std::optional<LapRow>& lap() const { return lap_; }
    const std::optional<MotionRow>& motion() const { return motion_; }
    const std::optional<TimingRow>& timing() const { return timing_; }
    const std::optional<AllStatusRow>& allStatus() const { return allStatus_; }
    const std::optional<PositionsRow>& positions() const { return positions_; }
    const std::optional<tnrp::SessionRow>& session() const { return session_; }
    const std::optional<tnrp::ParticipantsRow>& participants() const { return participants_; }
    const std::optional<tnrp::TyreSetsRow>& tyreSets() const { return tyreSets_; }
    // The followed car's completed laps and their ERS and fuel (lap_trends).
    const std::optional<tnrp::DriverLapHistoryRow>& lapHistory() const { return lapHistory_; }
    const std::optional<tnrp::LapMeasuresRow>& lapMeasures() const { return lapMeasures_; }

    // Which of the rows above changed since the last call (row type bits as
    // the stream's, kLapTrendsChanged for lapHistory/lapMeasures); a flush
    // changes them all.
    static constexpr uint32_t kLapTrendsChanged = 1u << 16;
    static constexpr uint32_t kAllChanged = ~0u;
    uint32_t takeChanged() { return std::exchange(changed_, 0u); }

signals:
    // Rows arrived (once for the batches the event loop had waiting).
    void updated();
    void closed();

private:
    struct DecodeContext;
    struct Delivery;
    static std::unique_ptr<Delivery> decode(std::unique_ptr<tnrp::SecondaryStreamBatch> batch,
                                            DecodeContext& context);
    void deliver(std::unique_ptr<Delivery> delivery);
    void apply(tnrp::AnyRow&& row);
    void ingest(const tnrp::AnyRow& row);
    void reset();

    std::shared_ptr<DecodeContext> decode_;
    std::shared_ptr<tnrp::SecondaryStream> stream_;
    QThreadPool loader_;   // one thread: B's opens and closes in order
    bool updatePending_ = false;
    uint32_t changed_ = 0;
    SessionModel* model_ = nullptr;
    // B's records (tag 6) as typed rows.
    tnrp::bin::RecordRowState records_{{kPlaybackMissingInt, std::numeric_limits<double>::quiet_NaN()}};
    bool open_ = false;
    bool enabled_ = false;
    int driver_ = -1;
    uint32_t historyMask_ = 0;
    float historySeconds_ = 0.0f;
    uint32_t rowMask_ = tnrp::SecondaryStream::kRowMask;
    uint64_t generation_ = 0;
    float time_ = 0.0f;
    int lapNum_ = 0;
    int sessionType_ = 0;

    std::optional<TelemetryRow> telemetry_;
    std::optional<StatusRow> status_;
    std::optional<DamageRow> damage_;
    std::optional<LapRow> lap_;
    std::optional<MotionRow> motion_;
    std::optional<TimingRow> timing_;
    std::optional<AllStatusRow> allStatus_;
    std::optional<PositionsRow> positions_;
    std::optional<tnrp::SessionRow> session_;
    std::optional<tnrp::ParticipantsRow> participants_;
    std::optional<tnrp::TyreSetsRow> tyreSets_;
    std::optional<tnrp::DriverLapHistoryRow> lapHistory_;
    std::optional<tnrp::LapMeasuresRow> lapMeasures_;
};
