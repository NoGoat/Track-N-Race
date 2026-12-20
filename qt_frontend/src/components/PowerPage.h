#pragma once

#include <QWidget>
#include <QHash>
#include <QSettings>

#include <tnrp/rows.h>

#include "PowerLayout.h"
#include "../CompactSettings.h"

class QFrame;
class QLabel;
class PowerChartsWidget;
class SessionModel;

// Power tab — key-driven stat cards over four PowerCharts bound to the
// SessionModel. Self-contained: owns its widgets and layout persistence;
// MainWindow feeds it the latest status row via update() and forwards
// playback state through the setters below.
class PowerPage : public QWidget {
    Q_OBJECT

public:
    explicit PowerPage(SessionModel* model, QWidget* parent = nullptr);

    // Recompute the stat cards from the latest status row (nullptr = none yet).
    void update(const StatusRow* status);

    // 4 MJ → 8 MJ harvest axis in 2026; forwarded to the harvest chart.
    void applyHarvestScale(uint16_t format);
    void setMguhVisible(bool visible);

    // "Edit Layout" dialog reads/writes through these (immediate-apply).
    PowerLayout loadLayout();
    void applyAndSaveLayout(const PowerLayout& layout);
    void setVerticalLayout(bool vertical);
    bool verticalLayout() const;

    // Playback plumbing — forwarded to the charts.
    void setPlaybackMode(bool on, float currentTime = 0.0f);
    void setCurrentTime(float t);
    void setWindowSeconds(float secs);

    // Per-graph Chart/Table toggle (section: split=0, harvest=1, store=2, fuel=3).
    void setGraphSectionTable(int section, bool table);

    // Second file (Charts 1): file B's charts beside file A's; null removes them.
    void setSecondaryModel(SessionModel* model);
    void setSecondaryTime(float t);
    // Cards 1: each card gains file B's value a size smaller under file A's.
    void setSecondaryCardsShown(bool on);
    void updateSecondary(const StatusRow* status);

    // Collapse the info cards to a single line (label · value · unit). Rebuilds the
    // card row in place; MainWindow re-feeds the latest status row to repaint it.
    void setCompactMode(bool on);
    void setDensityMode(tnr::DensityMode mode);

private:
    void buildCards();   // (re)populate the card row at the current density
    void saveLayout(const PowerLayout& layout);
    void applyLayout(const PowerLayout& layout);

    tnr::DensityMode density_ = tnr::DensityMode::Normal;
    QHash<QString, QLabel*> cardValue_;
    QHash<QString, QLabel*> cardValueB_;   // each card's file B line
    bool secondaryCards_ = false;
    void fillCards(const StatusRow* status, const QHash<QString, QLabel*>& labels);
    QWidget* topBar_      = nullptr;
    QWidget* cardFrames_[PowerLayout::CardCount] = {};
    QFrame*  cardDivs_[PowerLayout::CardCount - 1] = {};
    QFrame*  hdiv_        = nullptr;

    PowerChartsWidget* charts_ = nullptr;   // split / harvest / store / fuel, one plot
    PowerChartsWidget* chartsB_ = nullptr;  // file B's copy, while a second file is open
    // Each graph section's Chart / Table choice, so file B's half follows it.
    bool sectionTable_[8] = {};
    class SplitChartHost* chartHost_ = nullptr;
    float windowSeconds_ = 30.0f;
    uint16_t harvestFormat_ = 0;
    bool mguhVisible_ = true;
    template <typename F> void eachChart(F f) { if (charts_) f(charts_); if (chartsB_) f(chartsB_); }

    QSettings settings_{ "TrackNRace", "NativeRecorder" };
};
