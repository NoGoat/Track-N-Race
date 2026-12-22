#pragma once

#include <QObject>
#include <QVector>
#include <QTimer>
#include <QHash>
#include <QSet>
#include <QJsonObject>
#include <QVariant>
#include <climits>
#include <cstdint>
#include <limits>
#include <memory>
#include <QPointer>
#include <QString>
#include <tnrp/control_rows.h>
#include <tnrp/LapProgress.h>
#include <tnrp/LapTracker.h>
#include "ChartSettings.h"
#include "SampleRange.h"

// Slim per-sample records — only what the Speed/RPM/ERS chart needs.
struct TelSample { float t = 0; float speed = 0; float rpm = 0; float gear = 0; float throttle = 0; float brake = 0; float steering = 0; };

// Tyre wear is not kept here: it is the damage family's, and DamageSample holds
// it with its own timestamps. (Live used to copy the latest wear into every
// tyre sample, 16 of 68 bytes, and nothing read it.)
struct TyreSample {
    float t = 0;
    float surfFl=0, surfFr=0, surfRl=0, surfRr=0;
    float innerFl=0, innerFr=0, innerRl=0, innerRr=0;
    float brakeFl=0, brakeFr=0, brakeRl=0, brakeRr=0;
};
struct StsSample {
    float t = 0;
    float ers = 0;
    float fuel_kg = 0;
    float ice_kw = 0;
    float mguk_kw = 0;
    float mguk_harvest_j = 0;
    float mguh_harvest_j = 0;
    int tyre_compound = 0;
    int visual_compound = 0;
    int tyre_age_laps = 0;
    // Per-lap ERS deployment counter (J), reset at the line. NaN when unavailable.
    float ers_deployed_j = std::numeric_limits<float>::quiet_NaN();
};
struct DamageSample { float t = 0; float wearFl=0, wearFr=0, wearRl=0, wearRr=0; };
struct MotionSample { float t = 0; float g_lat = 0; float g_long = 0; };
struct MotionExSample { float t = 0; float front_aero = 0; float rear_aero = 0; };
struct LapProgressSample { float t = 0; int currentLapMs = 0; float distanceM = 0; int sector = 0; };
struct LapPositionSample { float t = 0; double x = 0; double z = 0; };

// One lap's telemetry/status, plus its timing. Mirrors the Electron
// SpeedRpmLapBlock used by the chart's per-lap and comparison modes.
struct LapBlock {
    int   lapNum = 0;
    float startSessionTime = 0;
    float endSessionTime   = 0;
    int   lapTimeMs = 0;          // last_lap_ms reported when the lap completed
    bool  invalid   = false;
    QVector<TelSample> tel;
    QVector<StsSample> sts;
    QVector<TyreSample> tyre;
    QVector<DamageSample> damage;
    QVector<MotionSample> motion;
    QVector<MotionExSample> motionEx;
    QVector<LapProgressSample> progress;   // the lap's raw Lap Data rows
    QVector<LapPositionSample> positions;

    // The lap's distance curve as libtnrp builds it from `progress`
    // (tnrp::LapProgressBuilder): what every distance axis and lap-distance
    // lookup reads. Kept in step with `progress` on each call; UI thread only.
    const QVector<LapProgressSample>& progressCurve() const;

private:
    mutable tnrp::LapProgressBuilder curveBuilder_;
    mutable QVector<LapProgressSample> curve_;
    mutable qsizetype curveFed_ = -1;      // rows of `progress` fed; -1 = none yet
    mutable float curveFirstT_ = 0, curveLastT_ = 0;
    mutable unsigned curveGeneration_ = 0;
};

// Plain (non-QObject) core of the session: rolling buffers, per-lap blocks,
// fastest-lap tracking, and the lap-segmentation state machine. Shared by both
// feeders — SessionModel mutates one of these live, and TnrdPlayer builds one on
// its background scan thread — so the lap-detection logic lives in exactly one
// place. Ported from useTelemetry.ts / sessionPlayer.ts.
struct SessionData {
    // Session-wide history, one family each. Read it through tel(), sts(), ...
    // below, which work in both storage modes.
    //
    // Playback (lapOwned false): these buffers hold the installed history,
    // separately from the laps' own vectors.
    // Live (lapOwned true): each sample is stored once, in the lap block it
    // belongs to, or in a loose block when it falls outside a lap (before the
    // first lap, in the garage). The buffers stay empty.
    QVector<TelSample> telBuf;
    QVector<StsSample> stsBuf;
    QVector<MotionSample> motionBuf;
    QVector<MotionExSample> motionExBuf;
    QVector<TyreSample> tyreBuf;
    QVector<DamageSample> damageBuf;
    bool lapOwned = false;
    QVector<LapBlock> loose;       // live: samples outside laps, time-ordered
    bool looseOpen = false;        // loose.last() is receiving samples

    SampleRange<TelSample> tel() const { return history(&LapBlock::tel, telBuf); }
    SampleRange<StsSample> sts() const { return history(&LapBlock::sts, stsBuf); }
    SampleRange<TyreSample> tyre() const { return history(&LapBlock::tyre, tyreBuf); }
    SampleRange<DamageSample> damage() const { return history(&LapBlock::damage, damageBuf); }
    SampleRange<MotionSample> motion() const { return history(&LapBlock::motion, motionBuf); }
    SampleRange<MotionExSample> motionEx() const { return history(&LapBlock::motionEx, motionExBuf); }

    QVector<LapBlock>  laps;       // completed (and, after load, the final) laps
    LapBlock           curLap;     // in-progress lap (live only)
    int   curLapNum     = -1;
    float lapStartTime  = 0;

    int   fastestLapNum = -1;
    int   fastestLapMs  = INT_MAX;
    float latestTime    = 0;
    uint64_t rewindRevision = 0;   // live rows dropped by a rewind
    float trackLengthM  = 0;
    float currentStintStartTime = 0;
    // Fuel chart ceiling (kg), as Electron: live = highest fuel seen + 1,
    // playback = the recording's initial fuel + 1. <= 0 means unknown.
    float fuelUpperLimit = -1;
    // Live only: the S1/S2 ends the engine learned (lap_state). Sector
    // positions are track geometry, so they hold for the whole session.
    QVector<LapProgressSample> sessionSectorSplits;
    bool  trimBuffers   = true;    // source histories use Electron's 750,000-row cap

    void onTelemetry(float t, float speed, float rpm, float gear, float throttle, float brake, float steering);
    void onStatus(float t, float ers, float fuel_kg, float ice_kw, float mguk_kw, float mguk_harvest_j, float mguh_harvest_j,
                  int tyre_compound = 0, int visual_compound = 0, int tyre_age_laps = 0,
                  float ers_deployed_j = std::numeric_limits<float>::quiet_NaN());
    void onDamage(float t, float wearFl, float wearFr, float wearRl, float wearRr);
    void onMotion(float t, float g_lat, float g_long);
    void onMotionEx(float t, float front_aero, float rear_aero);
    void onTyre(float t,
                float surfFl, float surfFr, float surfRl, float surfRr,
                float innerFl, float innerFr, float innerRl, float innerRr,
                float brakeFl, float brakeFr, float brakeRl, float brakeRr,
                float wearFl,  float wearFr,  float wearRl,  float wearRr);
    void onLap(int lapNum, int currentLapMs, int lastLapMs, bool invalid,
               int driverStatus = -1, bool timedSession = false,
               float sessionTime = -1, float lapDistanceM = 0, int sector = 0, int pitStatus = 0);
    void onSessionReset(float newTime);          // time went backward → fresh session
    void truncateAfter(float newTime);            // in-game rewind → drop samples newer than newTime
    void finalizeOpenLap();                       // push the trailing in-progress lap
    void finishIngestBatch();                     // prune rolling buffers once after a producer batch
    void clear();

    const LapBlock* lapByNum(int n) const;
    LapBlock* lapByNum(int n);
    const LapBlock* fastestLap() const { return lapByNum(fastestLapNum); }
    const LapBlock* lapAtTime(float t) const;     // lap whose [start,end] spans t
    LapBlock* lapAtTime(float t);
    const LapBlock* currentLapAt(float t) const;
    const LapBlock* previousLap(const LapBlock* current) const;
    double distanceAtTime(const LapBlock* lap, float t) const;
    double timeAtDistance(const LapBlock* lap, double distance) const;
    QVector<LapProgressSample> sectorSplits(const LapBlock* lap) const;

private:
    void finalizeCurrentLap(int lastLapMs);
    void trim();
    template <typename T>
    SampleRange<T> history(QVector<T> LapBlock::* member, const QVector<T>& buffer) const;
    template <typename T>
    void record(QVector<T>& buffer, QVector<T> LapBlock::* member, const T& sample);
    template <typename T>
    void eraseFrom(QVector<T> LapBlock::* member, float t);   // every block's rows at or after t
    LapBlock& openLoose(float t);
    void closeLoose();
};

template <typename T>
SampleRange<T> SessionData::history(QVector<T> LapBlock::* member, const QVector<T>& buffer) const {
    if (!lapOwned) return SampleRange<T>(buffer);
    // Samples are appended to one block at a time, in arrival order, so the
    // blocks never interleave: merge completed laps and loose blocks by their
    // first sample, then the lap in progress.
    SampleRange<T> out;
    qsizetype a = 0, b = 0;
    while (a < laps.size() || b < loose.size()) {
        if (a < laps.size() && (laps[a].*member).isEmpty()) { ++a; continue; }
        if (b < loose.size() && (loose[b].*member).isEmpty()) { ++b; continue; }
        if (b >= loose.size() ||
            (a < laps.size() && (laps[a].*member).first().t <= (loose[b].*member).first().t))
            out.append(laps[a++].*member);
        else
            out.append(loose[b++].*member);
    }
    if (curLapNum >= 0) out.append(curLap.*member);
    return out;
}

// QObject wrapper: the chart and lap selectors hold a pointer to this, query it,
// and refresh on its signals. Multiple row families from one packet are
// coalesced, but the model does not impose a fixed telemetry-rate throttle.
// File B's laps in the Selected-lap menus and charts carry this plus their lap
// number (as Electron's and Android's SECONDARY_LAP_BASE).
inline constexpr int kSecondaryReferenceLapBase = 1000000;
inline bool isSecondaryReferenceLap(int lap) { return lap >= kSecondaryReferenceLapBase; }

class SessionModel : public QObject {
    Q_OBJECT
public:
    explicit SessionModel(QObject* parent = nullptr);

    // Live ingest.
    void beginIngestBatch();
    void endIngestBatch();
    void onTelemetry(float t, float speed, float rpm, float gear, float throttle, float brake, float steering);
    void onStatus(float t, float ers, float fuel_kg, float ice_kw, float mguk_kw, float mguk_harvest_j, float mguh_harvest_j,
                  int tyre_compound = 0, int visual_compound = 0, int tyre_age_laps = 0,
                  float ers_deployed_j = std::numeric_limits<float>::quiet_NaN());
    void onDamage(float t, float wearFl, float wearFr, float wearRl, float wearRr);
    void onMotion(float t, float g_lat, float g_long);
    void onMotionEx(float t, float front_aero, float rear_aero);
    void onTyre(float t,
                float surfFl, float surfFr, float surfRl, float surfRr,
                float innerFl, float innerFr, float innerRl, float innerRr,
                float brakeFl, float brakeFr, float brakeRl, float brakeRr,
                float wearFl,  float wearFr,  float wearRl,  float wearRr);
    void onLap(int lapNum, int currentLapMs, int lastLapMs, bool invalid,
               int driverStatus = -1, bool timedSession = false,
               float sessionTime = -1, float lapDistanceM = 0, int sector = 0, int pitStatus = 0);
    // Live: the lap facts the engine's LapTracker computed (lap_state).
    void applyLapState(const tnrp::LapStateRow& state);
    void onSessionReset(float newTime);
    void truncateAfter(float newTime);
    void clear();

    // Playback control metadata and generation-safe history installation. The
    // catalog is small and complete at load; detailed family histories remain
    // bounded and are populated only when requested by a visible consumer.
    void setPlaybackCatalog(const tnrp::PlaybackLapBlocksRow& catalog);
    void installPlaybackHistory(SessionData&& data,
                                QVector<LapProgressSample>&& progress,
                                QVector<LapBlock>&& lapDetails,
                                bool authoritative, bool isolatedLapRequest,
                                uint32_t rowTypeMask,
                                float historyStart, int requestedLapNum);
    void retainPlaybackHistoryMask(uint32_t rowTypeMask);
    uint32_t missingPlaybackLapMask(int lapNum, uint32_t rowTypeMask) const;
    // True when the active (seek/window/stream) timeline already holds these
    // families for the lap, so no indexed lap read is needed for it.
    bool playbackLapCovered(int lapNum, uint32_t rowTypeMask) const;
    const LapBlock* playbackLapData(int lapNum) const;
    // File B's laps as Selected laps (kSecondaryReferenceLapBase + lap): B's
    // catalog for the lap menus, each file's date for their headers, and B's
    // model, which holds the laps read for the charts. Null catalog: none.
    void setSecondaryReference(std::shared_ptr<const tnrp::PlaybackLapBlocksRow> catalog,
                               const QString& primaryDate, const QString& date, SessionModel* model);
    const tnrp::PlaybackLapBlocksRow* secondaryReferenceCatalog() const { return secondaryReferenceCatalog_.get(); }
    const QString& primaryReferenceDate() const { return primaryReferenceDate_; }
    const QString& secondaryReferenceDate() const { return secondaryReferenceDate_; }
    SessionModel* secondaryReferenceModel() const { return secondaryReferenceModel_; }
    // Side-by-side off with file B playing: Current Lap and the time windows
    // take B's lap with A's lap number as their comparison (B's laps come
    // through setSecondaryReference). Current Lap lines it up by lap distance;
    // a time window by time into the lap, B's previous lap filling the window
    // back across the line.
    void setSecondaryBackground(bool on);
    bool secondaryBackground() const { return secondaryBackground_; }
    const LapBlock* chartPrimaryLap(float sessionTime) const;
    const LapBlock* chartReferenceLap(ChartWindow window, int selectedLap,
                                      float sessionTime) const;
    // Also advances when live history loses rows (a rewind), so charts that
    // only append rebuild instead of keeping the dropped samples.
    uint64_t playbackDataRevision() const { return playbackDataRevision_ + d_.rewindRevision; }

    // Pause/resume the per-frame signal flush without affecting ingest. When paused
    // (window hidden/minimized), onTelemetry() etc. keep accumulating samples but
    // no telemetryAppended() is emitted, so charts don't repaint. Resuming forces
    // one flush so charts rebuild from the full retained history (no gap).
    void setLiveFlushActive(bool on);

    const SessionData& data() const { return d_; }
    // Cheap capacity/count snapshot for the optional one-second memory log.
    // The estimate covers retained sample/container storage and intentionally
    // does not allocate or copy any telemetry payloads.
    QJsonObject retentionDiagnostics() const;

    // Shared ordinary-chart configuration. Per-chart selectors always show their
    // effective value, matching Electron: choosing the global value removes the
    // internal override, and changing a global selector resets every graph to it.
    ChartWindow globalChartWindow() const { return globalWindow_; }
    ChartWindow effectiveChartWindow(tnr::GraphSection section) const;
    void setGlobalChartWindow(ChartWindow window);
    void setChartWindow(tnr::GraphSection section, ChartWindow window);
    int referenceLap(tnr::GraphSection section) const;
    int globalReferenceLap() const { return globalReferenceLap_; }
    void setGlobalReferenceLap(int lapNum);
    void setReferenceLap(tnr::GraphSection section, int lapNum);
    bool playbackMode() const { return playbackMode_; }
    bool playbackCatalogHasLapDistance() const { return playbackLapDistanceAvailable_; }
    // Live always exposes lap-relative modes. For playback, mirror Electron's
    // legacy-recording gate: require an actual lap-distance coordinate stream.
    bool lapCoordinatesAvailable() const;
    void setPlaybackMode(bool on);
    bool sectorBoundaries() const { return sectorBoundaries_; }
    void setSectorBoundaries(bool on);
    bool cursorSync() const { return cursorSync_; }
    void setCursorSync(bool on);
    bool secondaryVerticalCrosshair() const { return secondaryVertical_; }
    bool secondaryHorizontalCrosshair() const { return secondaryHorizontal_; }
    void setSecondaryCrosshairs(bool vertical, bool horizontal);
    bool dynamicYAxis(tnr::GraphSection section) const;
    void setDynamicYAxis(tnr::GraphSection section, bool dynamic);
    // Analysis value axes, one per AnalyzeScale key (see analyzeScales()).
    bool analysisDynamicYAxis(const QString& scaleKey) const { return analysisDynamicYAxes_.contains(scaleKey); }
    void setAnalysisDynamicYAxis(const QString& scaleKey, bool dynamic);
    // Takes another model's chart configuration (windows, reference laps,
    // sectors, sync, crosshairs, Y axes) without saving it: the second file's
    // model follows the primary one's.
    void copyChartConfiguration(const SessionModel& other);
    // False: chart configuration changes are kept in memory only (file B's model).
    void setPersistent(bool persistent) { persistent_ = persistent; }

signals:
    void telemetryAppended();   // coalesced per event-loop pass — default/current-lap views refresh
    void tyreAppended();        // coalesced per event-loop pass — tyre chart views refresh
    void lapsChanged();         // a lap completed or a session loaded — selectors refresh
    void wasReset();
    void chartConfigurationChanged();
    // Laps read on request (Selected/Previous/Fastest, file B's reference laps) arrived.
    void referenceLapsInstalled();
private:
    std::shared_ptr<const tnrp::PlaybackLapBlocksRow> secondaryReferenceCatalog_;
    QString primaryReferenceDate_;
    QString secondaryReferenceDate_;
    QPointer<SessionModel> secondaryReferenceModel_;
    QMetaObject::Connection secondaryReferenceConnection_;
    bool secondaryBackground_ = false;
    const LapBlock* secondaryBackgroundLap(ChartWindow window, float sessionTime) const;
    // A time window's background lap, its rows on A's clock; rebuilt when its key changes.
    mutable LapBlock backgroundTimeLap_;
    mutable QString backgroundTimeKey_;
    bool discardUnavailableChartOverrides();
    // Coalesces the several per-packet ingest setters into a single
    // telemetryAppended()/tyreAppended() emission per event-loop pass (once per
    // arriving packet — 20..60 Hz — with no fixed cap). See scheduleFlush().
    void scheduleFlush();
    void touchPlaybackLap(int lapNum);

    SessionData d_;
    QVector<LapBlock> playbackCatalogLaps_;
    // Electron keeps these three stores independent. Catalog laps own only
    // immutable selector/boundary metadata; active masks describe seek/window
    // history installed into d_.laps; the indexed cache owns complete requested
    // laps used by Selected/Previous/Fastest and Analyze.
    QHash<int, uint32_t> playbackActiveLapMasks_;
    int playbackStreamLapNum_ = -1;   // lap the continuous stream is extending
    LapBlock* playbackStreamLap(float t, uint32_t familyBit);
    QHash<int, LapBlock> playbackLapDataCache_;
    QHash<int, uint32_t> playbackLapDataMasks_;
    QVector<int> playbackLapLru_;
    uint32_t playbackHistoryMask_ = 0;
    uint32_t playbackRequestedHistoryMask_ = 0;
    uint64_t playbackDataRevision_ = 0;
    bool        telemetryDirty_ = false;
    bool        tyreDirty_      = false;
    bool        flushScheduled_ = false;   // a singleShot(0) flush is already queued
    int         ingestBatchDepth_ = 0;
    bool        flushActive_    = true;    // emission enabled (paused when hidden)
    ChartWindow globalWindow_ = ChartWindow::Seconds30;
    QVector<int> windowOverrides_;          // -1 = global value, otherwise ChartWindow
    QVector<int> referenceLaps_;            // 0 = global reference lap
    int globalReferenceLap_ = 0;
    QVector<bool> dynamicYAxes_;
    QSet<QString> analysisDynamicYAxes_;
    bool playbackMode_ = false;
    bool playbackCatalogReady_ = false;
    bool playbackLapDistanceAvailable_ = false;
    bool sectorBoundaries_ = false;
    bool cursorSync_ = false;
    bool secondaryVertical_ = true;
    bool secondaryHorizontal_ = false;
    bool persistent_ = true;
    void saveSetting(const QString& key, const QVariant& value) const;
    void removeSetting(const QString& key) const;
};
