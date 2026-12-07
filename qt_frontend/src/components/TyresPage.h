#pragma once

#include <optional>

#include <QWidget>

#include <tnrp/rows.h>
#include <tnrp/control_rows.h>

class QTableWidget;
class QStackedWidget;
class QLabel;
class TyreCardsWidget;
class TyreChartsWidget;
class SessionModel;

// Tyres tab — dry/wet tyre-set tables plus a vertical strip of per-corner
// tyre cards, with a toggle to swap the whole page for the tyre trend graphs
// (the same TyreChartsWidget the Overview page uses). Self-contained: MainWindow
// feeds it the latest cached rows via updateTyreCards()/updateTyreSets().
class TyresPage : public QWidget {
    Q_OBJECT

public:
    explicit TyresPage(SessionModel* model, QWidget* parent = nullptr);

    // Refresh the per-corner cards from the latest telemetry + damage rows
    // (nullptr = not yet seen).
    void updateTyreCards(const TelemetryRow* telemetry, const DamageRow* damage);

    // Rebuild the dry/wet set tables from the latest tyre_sets row.
    void updateTyreSets(const tnrp::TyreSetsRow* tyreSets);

    // Playback + chart-window pass-through for the tyre graphs (mirrors OverviewPage).
    void setPlaybackMode(bool on, float currentTime = 0.0f);
    void setCurrentTime(float t);
    void setWindowSeconds(float secs);

    // Per-graph Chart/Table toggle (section: surface=0, inner=1, brake=2, wear=3).
    void setGraphSectionTable(int section, bool table);

    // Second file (Charts 1): file B's tyre graphs beside file A's; null removes them.
    void setSecondaryModel(SessionModel* model);
    void setSecondaryTime(float t);
    // Two files (Tyres, Electron's): Allocation is the tyre rack, file A's
    // shelf over file B's, and the Conditions cards show B a size smaller.
    void setSecondaryShown(bool on, const QString& dateA = {}, const QString& dateB = {});
    void updateSecondary(const tnrp::TyreSetsRow* tyreSets, const TelemetryRow* telemetry, const DamageRow* damage);

    // Per-corner tyre-card Card/Table toggle (corner: FL=0, FR=1, RL=2, RR=3),
    // driven from the Settings "Graphs" tab like every other graph section.
    void setCardTable(int corner, bool table);
    void setVerticalLayout(bool vertical);
    void showLayoutEditor();

    // What the page shows decides the history it needs: the graphs read the
    // tyre and damage history over their chart windows; the cards only the
    // latest rows, or the last cardWindowSeconds() of tyre history while a
    // corner shows its Table.
    bool graphsShown() const { return graphsShown_; }
    bool cardTablesShown() const;
    float cardWindowSeconds() const;
    void setGraphsShown(bool on);   // swap allocation ⇄ graphs views

signals:
    void dataNeedsChanged();

private:

    TyreCardsWidget*  tyreCards_    = nullptr;
    QTableWidget*     drySetsTable_ = nullptr;
    QTableWidget*     wetSetsTable_ = nullptr;
    TyreChartsWidget* tyreCharts_   = nullptr;
    TyreChartsWidget* tyreChartsB_  = nullptr;   // file B's, while a second file is open
    class SplitChartHost* tyreChartHost_ = nullptr;
    float             windowSeconds_ = 30.0f;
    void configureTyreCharts(TyreChartsWidget* charts);
    QStackedWidget*   stack_        = nullptr;
    QStackedWidget*   allocationStack_ = nullptr;   // the set lists, or the rack with two files
    class TyreRackWidget* rack_     = nullptr;
    std::optional<tnrp::TyreSetsRow> setsA_, setsB_;
    QString           dateA_, dateB_;
    void refreshRack();
    QLabel*           graphsFitted_ = nullptr;   // fitted-tyre summary in the graphs header
    bool              graphsShown_  = false;
};
