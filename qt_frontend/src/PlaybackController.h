#pragma once

#include <optional>
#include <tnrp/MergedLapTimeline.h>

#include <QObject>
#include <QByteArray>
#include <QString>

#include <cstdint>
#include <memory>
#include <vector>

#include "CompactSettings.h"
#include <tnrp/control_rows.h>

class QComboBox;
class QFrame;
class QLabel;
class QPushButton;
class QSlider;
class QWidget;
class SessionModel;
class MergedTimelineBar;
class TnrdPlayer;
struct EngineSeekFlush;
struct PlaybackHistoryBatch;
namespace tnrp { class Engine; }

// Owns the .tnrd playback controls: the engine-backed TnrdPlayer facade and the bottom transport
// bar (seek buttons, play/pause, scrub slider, time label, lap/speed combos,
// close button). Handles the bar↔player sync internally — slider/label/lap
// tracking, scrub throttling, model load/clear on open/close — and raises the
// signals below for the app-level reactions (playback-mode fan-out, engine
// logging, window title, loading overlay).
class PlaybackController : public QObject {
    Q_OBJECT

public:
    PlaybackController(SessionModel* model, tnrp::Engine* engine, QWidget* barParent);
    ~PlaybackController() override;

    QWidget* bar() const { return bar_; }         // insert into the central vbox
    QFrame*  separator() const { return sep_; }   // hairline above the bar

    void load(const QString& path);               // open a recording asynchronously
    float currentTime() const;                    // absolute session_time playhead
    // The transport's own time base (what the time label shows, 0 at the start
    // of the recording). seekToDisplayTime goes through the scrubber's seek path.
    float displayTime() const { return displayTime_; }
    float displayTotal() const { return displayTotal_; }
    void seekToDisplayTime(float seconds);
    void play();
    void pause();
    bool handleControlRow(const QByteArray& json);
    void handleSeekFlush(const std::shared_ptr<EngineSeekFlush>& flush);
    // v6Types / v6HistoryTypes are Electron's TNRD V6 data-type lists: the
    // engine streams and extracts only those types for a V6 recording.
    void setDataRequirements(uint32_t streamMask, uint32_t historyMask,
                             float windowSeconds,
                             std::vector<uint8_t> v6Types = {},
                             std::vector<uint8_t> v6HistoryTypes = {});
    void requestLapData(int lapNum, uint32_t rowTypeMask);
    void requestAnalysisLapData(uint64_t generation, int driverIndex,
                                int lapNum, uint32_t rowTypeMask);
    void selectPlaybackDriver(int driverIndex, bool useRecordedRows);
    void setFocusDriver(int driverIndex);
    void rebuildCurrentCursor();
    void setEngine(tnrp::Engine* engine);
    void quiesce();
    void shutdown();

    // Path of the currently-loaded .tnrd (empty when none). Used by the Export-to-
    // Parquet export, whose exporter opens its own reader on this file.
    QString loadedPath() const { return loadedPath_; }
    QString tnrdVersion() const { return tnrdVersion_; }
    int originalPlaybackDriverIndex() const { return originalPlaybackDriverIndex_; }
    int currentPlaybackDriverIndex() const { return currentPlaybackDriverIndex_; }
    const std::vector<tnrp::AnalysisDriverLapCatalog>& playbackDriverCatalog() const {
        return playbackDriverCatalog_;
    }
    const tnrp::PlaybackLapBlocksRow& playbackLapCatalog() const {
        return playbackLapCatalog_;
    }

    // Follows the toolbar's "Show button labels" option: icon-only vs a labelled
    // "Close File" button (kept in sync from MainWindow::setToolbarLabels).
    void setShowLabels(bool on);
    // Lap-synced playback with a second file (Playback 1): the scrubber gives
    // way to the merged lap timeline, ‹ › step a lap, the time is the time into
    // the lap and the lap combo picks the lap for both files. nullopt: file A alone.
    void setMergedTimeline(std::optional<tnrp::MergedLapTimelineRow> timeline);
    const std::optional<tnrp::MergedLapTimelineRow>& mergedTimeline() const { return mergedTimeline_; }
    // The merged clock now (nullopt without a timeline).
    std::optional<double> mergedTime() const;
    void setDensityMode(tnr::DensityMode mode);

signals:
    void loadingStarted();                         // show the loading overlay
    void loadFailed(const QString& reason);        // hide overlay + warn
    // Recording opened: model loaded, bar shown. `header` is the .tnrd header
    // (protocol/track_name/session_name), `currentTime` the initial playhead.
    void entered(const tnrp::HeaderRow& header, float currentTime);
    void exited();                                 // recording closed, bar hidden
    void seeked();                                 // user seek (suppress SC toast once)
    void seekStarted(uint64_t requestId);          // freeze old-timeline presentation
    void historyInstalled(uint64_t requestId);     // authoritative model swap completed
    void lapCatalogInstalled();                    // lap-relative requests can now be resolved
    void playbackDriverCatalogChanged();           // V6 version/driver metadata changed
    void analysisLapDataReady(uint64_t generation, int driverIndex, int lapNum,
                              uint32_t rowTypeMask,
                              const std::shared_ptr<PlaybackHistoryBatch>& batch);
    void driverRestrictionChanged(int driverIndex, bool restricted, bool known);
    void activeLapChanged(int lapNum);             // refresh Current/Previous lap data
    void timeChanged(float absoluteTime);          // per playback tick / scrub
    void exportRequested();                        // Export-to-Parquet button clicked

private:
    SessionModel* model_  = nullptr;
    TnrdPlayer*   player_ = nullptr;

    QString loadedPath_;               // the .tnrd currently open (for the export action)
    QString tnrdVersion_;
    int originalPlaybackDriverIndex_ = -1;
    int currentPlaybackDriverIndex_ = -1;
    bool playbackDriverMetadataReady_ = false;
    std::vector<tnrp::AnalysisDriverLapCatalog> playbackDriverCatalog_;
    tnrp::PlaybackLapBlocksRow playbackLapCatalog_;

    float   displayTime_    = 0.0f;    // last transport time/total (time label base)
    float   displayTotal_   = 0.0f;
    bool    seekerUpdating_ = false;
    qint64  lastSeekMs_     = 0;       // leading-edge throttle for scrub-bar seeks
    bool    lastPlaying_    = false;   // only swap the play/pause icon on change
    qint64  lastTransportUiMs_ = 0;    // progress cosmetics are capped to 10 Hz
    int     lastActiveLapNum_ = -1;    // request lap-relative data only on transitions

    QWidget*     bar_         = nullptr;
    QFrame*      sep_         = nullptr;
    QPushButton* seekBackBtn_ = nullptr;
    QPushButton* playBtn_     = nullptr;
    QPushButton* seekFwdBtn_  = nullptr;
    QSlider*     slider_      = nullptr;
    QLabel*      timeLabel_   = nullptr;   // current time, left of the slider
    QLabel*      totalLabel_  = nullptr;   // total time, right of the slider
    QComboBox*   speedCombo_  = nullptr;
    QComboBox*   lapCombo_    = nullptr;
    MergedTimelineBar* mergedBar_ = nullptr;
    std::optional<tnrp::MergedLapTimelineRow> mergedTimeline_;
    void refreshMergedTransport();
    void rebuildLapCombo();
    void stepMergedLap(int direction);
    QPushButton* exportBtn_   = nullptr;
    QPushButton* closeRecBtn_ = nullptr;
    tnr::DensityMode density_ = tnr::DensityMode::Normal;
};
