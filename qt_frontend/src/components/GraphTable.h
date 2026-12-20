#pragma once

#include <QTableView>
#include <QElapsedTimer>
#include <QString>
#include <QVector>
#include <functional>

class QGridLayout;
class ChartView;
class GraphTableModel;
class QToolButton;

// A read-only raw-values table used to replace a telemetry graph (see the
// per-graph Chart/Table toggle in the Settings "Graphs" tab). One column per
// series plus a leading time/distance column; oldest sample at the top, newest at the
// bottom, holding every sample in the visible window (no row cap — the toolbar's
// time window is the only bound). Auto-scrolls to the newest row unless the user
// has scrolled up to inspect history.
//
// As Electron's GraphTable: scrolling more than 1.5 rows above the bottom unpins
// the table and freezes it (rebuilds stop accepting rows, so nothing shifts under
// the reader). Only the floating "Scroll to Bottom" button re-pins it — scrolling
// back down by hand does not — as do a column/coordinate change and a lap or
// history change (the requested range jumping rather than sliding).
//
// It's a QTableView over a lightweight model that stores rows as raw numbers and
// formats a cell only when it's actually on screen — so only the handful of
// visible rows are ever painted or turned into strings. (The previous QTableWidget
// built an item object for every cell of every row on each rebuild, which collapsed
// on a 10-minute window of streaming data.)
//
// Feeding pattern (called from a chart widget's refresh(), newest sample first):
//   t->beginRebuild();
//   for (samples newest-first, within the window) t->addRow(s.t, valueA, valueB);
//   t->endRebuild();
// The first value of every row is the active chart coordinate; each column's Fmt
// decides how its raw value renders. Rows are fed newest-
// first; the table shows them oldest-first (newest last).
class GraphTable : public QTableView {
    Q_OBJECT
public:
    // How a column's raw value renders: Time -> "m:ss.mmm"; FixedN -> N decimals.
    enum Fmt { Time, Fixed0, Fixed1, Fixed2 };
    struct Column { QString header; Fmt fmt; };

    explicit GraphTable(const QVector<Column>& columns, QWidget* parent = nullptr);

    // Replace the visible schema in place (used when protocol capabilities
    // enable/disable a chart series).
    void setColumns(const QVector<Column>& columns);

    // Keep the leading coordinate column aligned with the chart domain. Lap
    // modes show distance; time/all-laps modes show absolute session time.
    void setDistanceMode(bool distance);

    // Format a session time (seconds) as "m:ss.mmm".
    static QString fmtTime(float t);

    // Rebuild cycle — see the class comment. Pass the selected coordinate range,
    // then each row's values (coordinate first) as numbers; they're stored raw and
    // formatted lazily. Electron only throttles the continuously growing All
    // Laps table (to 5 Hz); ordinary time and lap-relative tables rebuild on
    // every published data frame. full() is true on skipped All Laps frames so
    // callers avoid walking the source history.
    void beginRebuild(double lowerTime, double upperTime, bool allLapsMode = false);
    template <typename... Ts>
    void addRow(Ts... values) {
        const double v[] = { static_cast<double>(values)... };
        addRowImpl(v, int(sizeof...(values)));
    }
    bool full() const { return !acceptingRows_; }
    void endRebuild();

    // Second file (Tyre tables 1, Electron's secondaryValues): each value cell
    // gains file B's value a size smaller under A's, the rows twice as tall.
    // While on, feed rows with addPairedRow; `b` (null: none) holds B's values
    // for the columns after the coordinate.
    void setSecondaryRows(bool on);
    bool secondaryRows() const { return secondaryRows_; }
    void addPairedRow(const double* a, const double* b, int n);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void addRowImpl(const double* values, int n);
    void setPinned(bool pinned);
    void onScrolled();
    void placeScrollButton();
    void styleScrollButton();
    GraphTableModel* model_ = nullptr;
    QToolButton* scrollButton_ = nullptr;   // "Scroll to Bottom", shown while unpinned
    bool pinned_ = true;
    bool autoScrolling_ = false;            // our own scrollToBottom(), not the user
    bool haveSeenRange_ = false;
    double seenUpperTime_ = 0.0;            // last requested range, frozen or not
    QElapsedTimer refreshClock_;
    double lastLowerTime_ = 0.0;
    double lastUpperTime_ = 0.0;
    double pendingLowerTime_ = 0.0;
    double pendingUpperTime_ = 0.0;
    bool haveCommittedRange_ = false;
    bool acceptingRows_ = true;
    bool distanceMode_ = false;
    bool secondaryRows_ = false;
};

namespace tnr {

// Lay chart-mode and table-mode sections out in ONE grid so a table occupies the
// same cell its chart would, replacing it in place (rather than stacking below).
//
// `rows` lists the VISIBLE sections in their natural grid order — each inner list
// is one grid row, left-to-right (section index == the ChartView panel id). For
// each section, tableMode[s] selects table vs chart. Chart-mode sections stay in
// the single spanning ChartView (one GL context); table-mode cells become blank
// holes in the chart that the section's GraphTable is overlaid on top of, so the
// two align. `tables[s]` is the section's table (built on demand via ensureTable);
// sectionCount sizes both arrays.
void layoutSectionGrid(QGridLayout* outer, ChartView* chart,
                       const QVector<QVector<int>>& rows, int sectionCount,
                       const bool* tableMode, GraphTable* const* tables,
                       const std::function<void(int)>& ensureTable);

}  // namespace tnr
