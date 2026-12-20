#pragma once

#include <QWidget>
#include <QSettings>
#include <QVector>

#include "InputLayout.h"
#include "../GraphViewSettings.h"

class InputChartsWidget;
class SessionModel;

// Input tab — gear / throttle-brake / steering charts bound to the
// SessionModel. Self-contained: owns its widgets and layout persistence;
// MainWindow only forwards playback state through the setters below.
class InputPage : public QWidget {
    Q_OBJECT

public:
    explicit InputPage(SessionModel* model, QWidget* parent = nullptr);

    // "Edit Layout" dialog reads/writes through these (immediate-apply).
    InputLayout loadLayout();
    void applyAndSaveLayout(const InputLayout& layout);
    InputPageLayout pageLayout() const;
    InputPedalLayout pedalLayout() const;
    void setPageLayout(InputPageLayout layout);
    void setPedalLayout(InputPedalLayout layout);
    QVector<tnr::GraphSection> chartSections();

    // Playback plumbing — forwarded to the charts.
    void setPlaybackMode(bool on, float currentTime = 0.0f);
    void setCurrentTime(float t);
    void setWindowSeconds(float secs);

    // Per-graph Chart/Table toggle (section: gear=0, inputs=1, steering=2).
    void setGraphSectionTable(int section, bool table);

    // Second file (Charts 1): the charts again, drawing file B's model beside
    // file A's; null removes them. B's charts follow B's playhead.
    void setSecondaryModel(SessionModel* model);
    void setSecondaryTime(float t);

signals:
    void layoutChanged();

private:
    void saveLayout(const InputLayout& layout);
    void applyLayout(const InputLayout& layout);

    InputChartsWidget* charts_ = nullptr;   // gear / throttle-brake / steering, one plot
    InputChartsWidget* chartsB_ = nullptr;  // file B's copy, while a second file is open
    // Each graph section's Chart / Table choice, so file B's half follows it.
    bool sectionTable_[8] = {};
    class SplitChartHost* chartHost_ = nullptr;
    float windowSeconds_ = 30.0f;
    template <typename F> void eachChart(F f) { if (charts_) f(charts_); if (chartsB_) f(chartsB_); }

    QSettings settings_{ "TrackNRace", "NativeRecorder" };
};
