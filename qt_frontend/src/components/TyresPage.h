#pragma once

#include <functional>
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
    // File B's model while a second file is open (nullptr: none). `bTimeForA`
    // maps A's session time to B's at the same lap-synced moment, for the
    // corner tables' paired rows. `charts` false keeps the graphs file A's
    // alone; the cards and tables still pair B.
    void setSecondaryModel(SessionModel* model, std::function<std::optional<float>(float)> bTimeForA = {}, bool charts = true);
    void setSecondaryTime(float t);
    // Two files (Tyres, Electron's): the allocation list puts file A's sets
    // beside file B's (List 6), or the tyre rack puts A's shelf over B's, and
    // the Conditions cards show B a size smaller (`cards` false: A only).
    void setSecondaryShown(bool on, const QString& dateA = {}, const QString& dateB = {}, bool cards = true);
    void updateSecondary(const tnrp::TyreSetsRow* tyreSets, const TelemetryRow* telemetry, const DamageRow* damage);

    // Per-corner tyre-card Card/Table toggle (corner: FL=0, FR=1, RL=2, RR=3),
    // driven from the Settings "Graphs" tab like every other graph section.
    void setCardTable(int corner, bool table);
    // Settings ▸ Layout ▸ Tyres ▸ Allocation: the list (default) or the tyre rack.
    void setAllocationRack(bool rack);
    bool allocationRack() const { return rackView_; }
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
    // Each graph section's Chart / Table choice, so file B's half follows it.
    bool sectionTable_[8] = {};
    class SplitChartHost* tyreChartHost_ = nullptr;
    float             windowSeconds_ = 30.0f;
    void configureTyreCharts(TyreChartsWidget* charts);
    QStackedWidget*   stack_        = nullptr;
    QStackedWidget*   allocationStack_ = nullptr;   // the set lists, the rack, or the two-file list
    class TyreRackWidget* rack_     = nullptr;
    // Two files, list view: each file's dry and wet tables under its date.
    QWidget*          twoFileList_  = nullptr;
    QLabel*           twoFileDate_[2] = {};
    QTableWidget*     twoFileDry_[2]  = {};
    QTableWidget*     twoFileWet_[2]  = {};
    std::optional<tnrp::TyreSetsRow> setsA_, setsB_;
    QString           dateA_, dateB_;
    bool              rackView_       = false;
    bool              secondaryShown_ = false;
    bool              secondaryCards_ = false;   // the cards show B too
    void refreshRack();
    void refreshTwoFileList();
    void updateAllocationPage();   // the list, the rack or the two-file list
    QLabel*           graphsFitted_ = nullptr;   // fitted-tyre summary in the graphs header
    bool              graphsShown_  = false;
};
