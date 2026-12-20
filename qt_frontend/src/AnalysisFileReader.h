#pragma once

#include <QObject>
#include <QString>

#include <cstdint>
#include <memory>

#include <tnrp/AnalysisMap.h>
#include <tnrp/RpmAxis.h>
#include <tnrp/control_rows.h>

struct PlaybackHistoryBatch;

struct AnalysisFileCatalog {
    uint64_t generation = 0;
    QString path;
    QString filename;
    QString trackName;
    int trackId = 0;
    // The header's session type (15–17 race; 0 unknown): which file leads the
    // lap-synced timeline (tnrp/MergedLapTimeline.h).
    int sessionType = 0;
    // The recording's RPM axis top (16k/20k/24k from its followed car's peak,
    // tnrp/RpmAxis.h): file B's charts share the higher of A's and B's.
    int rpmAxisMax = tnrp::kRpmAxisDefault;
    tnrp::PlaybackLapBlocksRow laps;
};

// Independent, lazy TNRD reader used only by Analysis. All blocking archive
// work stays on one worker thread; results are returned on the GUI thread.
class AnalysisFileReader : public QObject {
    Q_OBJECT
public:
    explicit AnalysisFileReader(QObject* parent = nullptr);
    ~AnalysisFileReader() override;

    void load(const QString& path);
    void acceptLoaded(uint64_t generation);
    void rejectLoaded(uint64_t generation);
    void requestLapData(int driverIndex, int lapNum, uint32_t rowTypeMask);
    void close();
    // Reads the accepted recording under its lock from any thread, for the
    // Analysis map (tnrp/AnalysisMap.h); false when none is open.
    tnrp::RecordingAccess recordingAccess() const;

signals:
    void catalogLoaded(const std::shared_ptr<AnalysisFileCatalog>& catalog);
    void loadFailed(const QString& reason);
    void lapDataReady(uint64_t generation, int driverIndex, int lapNum,
                      uint32_t rowTypeMask,
                      const std::shared_ptr<PlaybackHistoryBatch>& batch);

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};
