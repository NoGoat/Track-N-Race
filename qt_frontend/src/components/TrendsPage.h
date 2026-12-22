#pragma once

#include <QHash>
#include <QPointer>
#include <QSettings>
#include <QVector>
#include <QWidget>

#include <optional>

#include <tnrp/control_rows.h>
#include <tnrp/rows.h>

#include "TrendsLayout.h"
#include "../CompactSettings.h"
#include "../TrendMeasures.h"

class QComboBox;
class QFrame;
class QHBoxLayout;
class QVBoxLayout;
class SessionModel;
class SummaryCard;
class TrendChart;
class TrendTyreChart;

// Trends tab (Electron TrendPanel.tsx): the streamed driver's current tyre
// stint — the player live, the driver selector's car in V6 playback. A strip
// of summary cards over the current stint, then the lap-time, ERS and tyre
// graphs as separate charts, one combined chart or one bar chart (Settings ▸
// Layout ▸ Trends). Each graph can show the stint or all laps.
//
// Completed laps and the stint start come from the engine's driver lap
// history push (MainWindow claims the car while the page is shown); per-lap
// ERS and fuel from the engine's lap_measures push; tyre wear from the model's
// damage history. MainWindow feeds the latest status, tyre-set and lap rows.
class TrendsPage : public QWidget {
    Q_OBJECT

public:
    explicit TrendsPage(SessionModel* model, QWidget* parent = nullptr);

    // The streamed driver (-1 = not known yet). A change drops its lap history.
    void setDriver(int carIdx);
    int driver() const { return driver_; }
    // A pushed lap history; one for another car is ignored.
    void setLapHistory(const tnrp::DriverLapHistoryRow& history);
    // The engine's per-lap ERS and fuel; one for another car is ignored.
    void setLapMeasures(const tnrp::LapMeasuresRow& measures);
    // A new claim's rows may still describe another car or cursor.
    void clearLapHistory();
    // Latest rows (nullptr = none yet).
    void update(const StatusRow* status, const tnrp::TyreSetsRow* tyreSets, const LapRow* lap);
    void setTyreLifeMode(bool life);

    void setPlaybackMode(bool on, float currentTime = 0.0f);
    void setCurrentTime(float t);

    // "Edit Layout" dialog and Settings read/write through these (immediate-apply).
    TrendsLayout loadLayout();
    void applyAndSaveLayout(const TrendsLayout& layout);
    TrendsChartLayout chartLayout() const;
    void setChartLayout(TrendsChartLayout layout);
    bool tyreLifeMode() const { return life_; }
    void setDensityMode(tnr::DensityMode mode);

    // Second file (Trends 6): file B's page, whose charts sit beside A's under
    // A's cards, each chart split A | B; the cards show B's value a size
    // smaller under A's. Takes ownership; nullptr removes (and deletes) it.
    void setSecondaryPage(TrendsPage* page);
    TrendsPage* secondaryPage() const { return secondary_; }
    // Side-by-side off (Charts 1): file B's page, kept hidden and fed as
    // usual. This page draws B's values dimmed behind its own on the same
    // charts, named by `label` (B's date), and its cards show B's value a size
    // smaller under A's. Takes ownership; nullptr removes (and deletes) it.
    void setBackgroundPage(TrendsPage* page, const QString& label);
    TrendsPage* backgroundPage() const { return background_; }

signals:
    // The card values changed (refreshCards ran).
    void cardsChanged();
    // Rows this page draws changed; a page drawing it in the background redraws.
    void sourceChanged();

protected:
    void showEvent(QShowEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void buildCards();
    void buildCharts();   // (re)create the chart area for the chart layout
    void applyLayout(const TrendsLayout& layout);
    void saveLayout(const TrendsLayout& layout);
    QComboBox* makeRangeSelect(const QString& name, const char* settingsKey);
    void requestRefresh();
    void refresh();
    void refreshCards(const QVector<tnrp::SessionHistoryLap>& stintLaps, int stintStart,
                      const QHash<int, TrendLapMeasure>& measures);
    // Copies file B's card values under A's.
    void copySecondaryCards();
    // What the cards and charts read: the streamed driver's lap starts, lap
    // history and per-lap measures.
    struct Source {
        QVector<TrendLapBoundary> boundaries;
        QVector<tnrp::SessionHistoryLap> allLaps;
        QVector<tnrp::SessionHistoryLap> stintLaps;
        int stintStart = 1;
        bool haveHistory = false;
        QHash<int, TrendLapMeasure> measures;
    };
    Source source() const;

    QPointer<SessionModel> model_;
    QSettings settings_{ "TrackNRace", "NativeRecorder" };
    tnr::DensityMode density_ = tnr::DensityMode::Normal;
    TrendsLayout layout_;
    TrendsChartLayout chartLayout_ = TrendsChartLayout::Separate;
    bool life_ = true;
    bool playback_ = false;
    float currentTime_ = 0.0f;
    bool dirty_ = false;

    int driver_ = -1;
    std::optional<tnrp::DriverLapHistoryRow> history_;
    std::optional<StatusRow> status_;
    std::optional<tnrp::TyreSetsRow> tyreSets_;
    std::optional<int> currentLap_;
    std::optional<tnrp::LapMeasuresRow> measures_;

    QWidget* cardsBar_ = nullptr;
    QFrame* cardsDivider_ = nullptr;
    SummaryCard* cards_[TrendsLayout::StatCount] = {};
    QFrame* cardSeps_[TrendsLayout::StatCount] = {};

    QVBoxLayout* chartsLayout_ = nullptr;
    QHBoxLayout* chartsRow_ = nullptr;      // A's charts, then B's page while a second file is open
    QFrame* secondaryDivider_ = nullptr;
    QPointer<TrendsPage> secondary_;        // file B's page (its cards hidden)
    QPointer<TrendsPage> background_;       // file B's hidden page, drawn behind A's
    QString backgroundLabel_;
    bool embedded_ = false;                 // this is file B's page, inside A's
    QWidget* chartsArea_ = nullptr;
    // Separate layout
    TrendChart* lapChart_ = nullptr;
    TrendChart* usedChart_ = nullptr;
    TrendChart* rechargeChart_ = nullptr;
    TrendTyreChart* tyreChart_ = nullptr;
    QWidget* ersRow_ = nullptr;
    QFrame* ersDivider_ = nullptr;      // between ERS usage and recharge
    // Combined / bar layouts
    TrendChart* singleChart_ = nullptr;
    QComboBox* lapRange_ = nullptr;
    QComboBox* usedRange_ = nullptr;
    QComboBox* rechargeRange_ = nullptr;
    QComboBox* tyreRange_ = nullptr;
    QComboBox* combinedRange_ = nullptr;
};
