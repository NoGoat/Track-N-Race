#pragma once

#include "ChartView.h"
#include "../SampleRange.h"
#include "../TrendMeasures.h"

#include <QString>

#include <functional>

class QLabel;
struct DamageSample;
struct SessionData;

// The Trends page's tyre graph (Electron StintTyreWearChart): the Tyres page
// wear chart — four corners of wear or life over session time — scoped to the
// current stint or all laps by its own header control rather than the chart
// window, with lap numbers at the lap lines. It joins the page's shared
// tooltip after the per-lap graphs.
class TrendTyreChart : public ChartView {
    Q_OBJECT

public:
    explicit TrendTyreChart(QWidget* parent = nullptr);

    void setLifeMode(bool life);
    void refreshColors();
    // Draws the damage history from `lower` (the stint start, or the first
    // lap) to the cursor. `revision` changes whenever held rows were rewritten.
    void refresh(const SessionData& data, const QVector<TrendLapBoundary>& boundaries,
                 float endTime, double lower, bool dynamicY, quint64 revision);
    // File B's wear behind A's (side-by-side off): `rows` placed on this
    // chart's clock by `toA` (NaN: not drawn), dimmed beneath A's corners. A
    // changed `key` redraws every row; otherwise only rows after the last drawn
    // are added. Call before refresh(), which fits the axis to both.
    void setComparison(const SampleRange<DamageSample>& rows, const std::function<double(double)>& toA,
                       const QString& key);
    void clearComparison();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    int xId_ = -1;
    int yId_ = -1;
    int ids_[4] = {-1, -1, -1, -1};
    int comparisonIds_[4] = {-1, -1, -1, -1};
    QString comparisonKey_;
    float comparisonLastTime_ = 0.0f;
    bool comparisonShown_ = false;
    QLabel* empty_ = nullptr;   // Electron's "No data" while there is no line to draw
    bool life_ = true;
    QString dataKey_;
    float lastAddedTime_ = -1.0f;
    float prevEndTime_ = -1.0f;
};
