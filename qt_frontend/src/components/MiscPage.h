#pragma once

#include <QWidget>
#include <QSettings>

#include "MiscLayout.h"
#include "../GraphViewSettings.h"
#include <QVector>

class MiscChartsWidget;
class SessionModel;

// Misc tab — G-force and ride-height charts bound to the SessionModel.
// Self-contained: owns its widgets and layout persistence; MainWindow only
// forwards playback state through the setters below.
class MiscPage : public QWidget {
    Q_OBJECT

public:
    explicit MiscPage(SessionModel* model, QWidget* parent = nullptr);

    // "Edit Layout" dialog reads/writes through these (immediate-apply).
    MiscLayout loadLayout();
    void applyAndSaveLayout(const MiscLayout& layout);
    bool splitLayout(bool gForce) const;
    void setSplitLayout(bool gForce, bool split);
    QVector<tnr::GraphSection> chartSections();

    // Playback plumbing — forwarded to the charts.
    void setPlaybackMode(bool on, float currentTime = 0.0f);
    void setCurrentTime(float t);
    void setWindowSeconds(float secs);

    // Combined G/ride=0/1, lateral/longitudinal/front/rear=2..5.
    void setGraphSectionTable(int section, bool table);

    // Second file (Charts 1): file B's charts beside file A's; null removes them.
    void setSecondaryModel(SessionModel* model);
    void setSecondaryTime(float t);

signals:
    void layoutChanged();

private:
    void saveLayout(const MiscLayout& layout);
    void applyLayout(const MiscLayout& layout);

    MiscChartsWidget* charts_ = nullptr;   // G-force / ride-height, one plot
    MiscChartsWidget* chartsB_ = nullptr;  // file B's copy, while a second file is open
    // Each graph section's Chart / Table choice, so file B's half follows it.
    bool sectionTable_[8] = {};
    class SplitChartHost* chartHost_ = nullptr;
    float windowSeconds_ = 30.0f;
    template <typename F> void eachChart(F f) { if (charts_) f(charts_); if (chartsB_) f(chartsB_); }

    QSettings settings_{ "TrackNRace", "NativeRecorder" };
};
