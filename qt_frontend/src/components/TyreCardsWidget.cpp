#include "TyreCardsWidget.h"
#include "TyreHelpers.h"
#include "GraphTable.h"
#include "../SessionModel.h"
#include "../PresentationScheduler.h"

#include <QBoxLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QLayout>
#include <QFrame>
#include <QFont>
#include <QPalette>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QShowEvent>
#include <QVector>
#include <algorithm>
#include <cmath>
#include <limits>

static const char* kCornerNames[]  = { "FRONT LEFT", "FRONT RIGHT", "REAR LEFT", "REAR RIGHT" };
static const char* kCornerAbbrev[] = { "FL", "FR", "RL", "RR" };

// Remove and delete every item in a layout so the cards can be rebuilt in place
// when compact mode toggles at runtime.
static void clearLayout(QLayout* lay) {
    if (!lay) return;
    while (QLayoutItem* item = lay->takeAt(0)) {
        if (QWidget* w = item->widget()) delete w;
        else if (QLayout* child = item->layout()) clearLayout(child);
        delete item;
    }
}

TyreCardsWidget::TyreCardsWidget(Qt::Orientation orientation, QWidget* parent)
    : QWidget(parent), orientation_(orientation)
{
    QBoxLayout* outer = (orientation == Qt::Horizontal)
        ? static_cast<QBoxLayout*>(new QHBoxLayout(this))
        : static_cast<QBoxLayout*>(new QVBoxLayout(this));
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    buildCards();
}

// Build (or rebuild in place) the four corner cards + dividers. The default (full)
// card stacks Surface/Inner/Brake/Wear label-value rows over a wear bar. Compact —
// used only by the Overview page (see OverviewPage) — centres the corner name over
// a Surface/Inner/Brake/Wear header row and a matching value row, dropping the wear
// bar and blister line. The value labels are recreated, so update() repaints them.
void TyreCardsWidget::buildCards() {
    QBoxLayout* outer = qobject_cast<QBoxLayout*>(layout());
    clearLayout(outer);
    for (int i = 0; i < 4; ++i) {
        cards_[i] = nullptr;
        surfaceTemp_[i] = innerTemp_[i] = brakeTemp_[i] = wearLabel_[i] = nullptr;
        surfaceTempB_[i] = innerTempB_[i] = brakeTempB_[i] = wearLabelB_[i] = nullptr;
        wear_[i] = nullptr;
        compactCorner_[i].clear();
        // clearLayout() above deleted the cards (and any table/stack children); drop
        // the dangling pointers. cornerTableMode_ persists across the rebuild.
        cornerTable_[i]  = nullptr;
        cornerStack_[i]  = nullptr;
    }
    for (int d = 0; d < 3; ++d) dividers_[d] = nullptr;
    compactGrid_ = nullptr;

    if (level_ == Compact)        { buildCompactGrid(outer, /*showHeading*/ true);  return; }
    if (level_ == UltraCompact1)  { buildCompactGrid(outer, /*showHeading*/ false); return; }
    if (level_ == UltraCompact2)  { buildOneLine(outer, /*abbrev*/ false, /*showLabels*/ false); return; }
    if (level_ == UltraCompact3)  { buildOneLine(outer, /*abbrev*/ true,  /*showLabels*/ true);  return; }

    auto makeRow = [&](const QString& label, QLabel*& valueOut, QLabel** secondaryOut = nullptr) {
        const bool spacious = level_ == Spacious;
        QWidget* row = new QWidget;
        QHBoxLayout* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        QLabel* lbl = new QLabel(label);
        QFont lf; lf.setPointSize(spacious ? 10 : 8); lbl->setFont(lf);
        lbl->setForegroundRole(QPalette::PlaceholderText);
        valueOut = new QLabel("—");
        QFont vf; vf.setPointSize(spacious ? 11 : 8); vf.setBold(true);
        valueOut->setFont(vf);
        valueOut->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        h->addWidget(lbl);
        h->addStretch();
        if (secondary_ && secondaryOut) {
            // File B's value a size smaller under file A's.
            auto* column = new QVBoxLayout;
            column->setContentsMargins(0, 0, 0, 0);
            column->setSpacing(0);
            column->addWidget(valueOut, 0, Qt::AlignRight);
            *secondaryOut = new QLabel("—");
            QFont bf; bf.setPointSize(spacious ? 9 : 7); bf.setBold(true);
            (*secondaryOut)->setFont(bf);
            (*secondaryOut)->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            column->addWidget(*secondaryOut, 0, Qt::AlignRight);
            h->addLayout(column);
        } else {
            h->addWidget(valueOut);
        }
        return row;
    };

    // The card body, as Electron's WheelCard: Surface / Inner, a rule, Brake,
    // then the wear bar. Normal and Spacious put "Wear  12.3% · 4% blisters"
    // above the bar; the compact column puts the bare percentage below it.
    // Spacious spells the temperature labels out ("Surface Temp").
    auto buildBody = [&](int i, QVBoxLayout* bl) {
        const bool spacious = level_ == Spacious;
        const bool compactColumn = level_ == CompactColumn;
        bl->addWidget(makeRow(spacious ? "Surface Temp" : "Surface", surfaceTemp_[i], &surfaceTempB_[i]));
        bl->addWidget(makeRow(spacious ? "Inner Temp" : "Inner",     innerTemp_[i], &innerTempB_[i]));
        if (!compactColumn) {
            QFrame* rule = new QFrame;
            rule->setFrameShape(QFrame::HLine);
            rule->setFrameShadow(QFrame::Sunken);
            bl->addWidget(rule);
        }
        bl->addWidget(makeRow(spacious ? "Brake Temp" : "Brake", brakeTemp_[i], &brakeTempB_[i]));

        wearLabel_[i] = new QLabel("—");
        QFont wf; wf.setPointSize(spacious ? 8 : 7); wf.setBold(spacious || compactColumn);
        wearLabel_[i]->setFont(wf);
        if (!compactColumn) {
            bl->addSpacing(spacious ? 6 : 3);
            QWidget* header = new QWidget;
            QHBoxLayout* h = new QHBoxLayout(header);
            h->setContentsMargins(0, 0, 0, 0);
            QLabel* lbl = new QLabel("Wear");
            lbl->setFont(wf);
            lbl->setForegroundRole(QPalette::PlaceholderText);
            wearLabel_[i]->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            h->addWidget(lbl);
            h->addStretch();
            h->addWidget(wearLabel_[i]);
            if (secondary_) {
                wearLabelB_[i] = new QLabel("—");
                QFont bf = wf; bf.setBold(true);
                wearLabelB_[i]->setFont(bf);
                h->addWidget(wearLabelB_[i]);
            }
            bl->addWidget(header);
        }

        auto* wearBar = new QProgressBar;
        wearBar->setRange(0, 1000);   // tenths of a percent, for the 1-decimal readout
        wearBar->setValue(0);
        wearBar->setTextVisible(false);
        wearBar->setFixedHeight(spacious ? 10 : compactColumn ? 6 : 8);
        wearBar->setStyleSheet(
            "QProgressBar { border: none; background: palette(mid); border-radius: 3px; }"
            "QProgressBar::chunk { background: #73BF69; border-radius: 3px; }"
        );
        wear_[i] = wearBar;
        bl->addWidget(wearBar);
        if (compactColumn) bl->addWidget(wearLabel_[i]);
    };

    for (int i = 0; i < 4; ++i) {
        QWidget* card = new QWidget;
        card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        // No padding on the card itself: the Table view (page 1) fills it edge to
        // edge. The card body (page 0) carries its own inset + the corner title.
        QVBoxLayout* cv = new QVBoxLayout(card);
        cv->setContentsMargins(0, 0, 0, 0);
        cv->setSpacing(0);

        // Card body: corner title + temp rows + wear bar + blisters, inset as before.
        // The title lives here so the Table view stays title-less and edge to edge.
        QWidget* body = new QWidget;
        QVBoxLayout* bl = new QVBoxLayout(body);
        const bool spacious = level_ == Spacious;
        const bool compactColumn = level_ == CompactColumn;
        bl->setContentsMargins(spacious ? 16 : compactColumn ? 8 : 10,
                               spacious ? 14 : compactColumn ? 5 : 8,
                               spacious ? 16 : compactColumn ? 8 : 10,
                               spacious ? 14 : compactColumn ? 5 : 8);
        bl->setSpacing(spacious ? 5 : compactColumn ? 1 : 2);

        QLabel* title = new QLabel(kCornerNames[i]);
        QFont tf; tf.setPointSize(spacious ? 10 : compactColumn ? 7 : 7); tf.setBold(true);
        title->setFont(tf);
        title->setForegroundRole(QPalette::PlaceholderText);
        bl->addWidget(title);

        buildBody(i, bl);

        // Body and the (lazy) table share one stacked cell, so the table replaces
        // the card body in place when Settings flips this corner to Table view.
        cornerStack_[i] = new QStackedWidget;
        cornerStack_[i]->addWidget(body);   // page 0 = card body
        cv->addWidget(cornerStack_[i], 1);

        // Re-apply the current mode after a rebuild (e.g. an Overview density switch),
        // so the card comes back up in the view Settings last chose.
        if (cornerTableMode_[i]) {
            ensureCornerTable(i);
            cornerStack_[i]->setCurrentWidget(cornerTable_[i]);
        }

        cards_[i] = card;
        // addWidget (reparent) before setVisible — otherwise setVisible(true) on the
        // still-unparented card briefly shows it as its own top-level window, which
        // flashes on screen during startup.
        outer->addWidget(card, 1);
        card->setVisible(cornerVisible_[i]);

        if (i < 3) {
            QFrame* div = new QFrame;
            div->setFrameShape(orientation_ == Qt::Horizontal ? QFrame::VLine : QFrame::HLine);
            div->setFrameShadow(QFrame::Sunken);
            dividers_[i] = div;
            outer->addWidget(div);
        }
    }
    updateDividers();
}

// Compact (Overview) layout. Built as ONE grid of 8 half-width columns (0,2,…,14,
// stretch 1) + 7 divider columns (1,3,…,13, a vline each) — structurally identical
// to the damage row's 8 cards + 7 dividers. Because both are 8 equal stretch units
// separated by 7 same-width dividers, Qt computes the exact same column boundaries
// for each, so every tyre separator lands pixel-perfect on a damage-card boundary.
//
// Each corner owns 2 half-columns (left = Surface/Inner, right = Brake/Wear); the
// divider column between them is the Inner/Brake separator (= the corner's midpoint
// = a damage boundary). The divider column after a corner is the between-corner
// separator (full height). The Surface/Inner and Brake/Wear splits live nested
// inside a half-column, so they don't shift the shared column boundaries.
//
// showHeading draws the corner-name title + rule above the value cells (Compact);
// UltraCompact1 passes false to drop that heading row, leaving just the value row.
void TyreCardsWidget::buildCompactGrid(QBoxLayout* outer, bool showHeading) {
    QWidget* host = new QWidget;
    QGridLayout* g = new QGridLayout(host);
    compactGrid_ = g;
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(0);
    g->setVerticalSpacing(0);
    const int cellRow = showHeading ? 2 : 0;         // value cells sit below the heading, or at the top
    g->setRowStretch(cellRow, 1);                    // body row fills the height
    for (int c = 0; c <= 14; c += 2) g->setColumnStretch(c, 1);   // 8 half-width columns

    auto vline = [] {
        QFrame* f = new QFrame; f->setFrameShape(QFrame::VLine); f->setFrameShadow(QFrame::Sunken); return f;
    };
    // One-line cell: uppercase label on the left, value pinned right (matching the
    // other compact cards).
    // Second file (Cards 1): file B's value a size smaller under A's.
    auto subCol = [this](const char* text, QLabel*& out, QLabel*& outB) {
        QWidget* w = new QWidget;
        QHBoxLayout* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0); h->setSpacing(4);
        QLabel* l = new QLabel(QString(text).toUpper());
        QFont lf; lf.setPointSize(7); l->setFont(lf);
        l->setForegroundRole(QPalette::PlaceholderText);
        out = new QLabel("—");
        QFont vf; vf.setPointSize(9); vf.setBold(true); out->setFont(vf);
        out->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        h->addWidget(l);
        h->addStretch();
        if (secondary_) {
            outB = new QLabel("—");
            QFont bf; bf.setPointSize(7); bf.setBold(true); outB->setFont(bf);
            outB->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            QVBoxLayout* stack = new QVBoxLayout;
            stack->setContentsMargins(0, 0, 0, 0); stack->setSpacing(0);
            stack->addWidget(out, 0, Qt::AlignRight);
            stack->addWidget(outB, 0, Qt::AlignRight);
            h->addLayout(stack);
        } else {
            h->addWidget(out);
        }
        return w;
    };
    // A half-column widget: two sub-columns split by their own (non-aligning) line.
    auto halfCell = [&](const char* t0, QLabel*& v0, QLabel*& b0, const char* t1, QLabel*& v1, QLabel*& b1) {
        QWidget* w = new QWidget;
        QHBoxLayout* h = new QHBoxLayout(w);
        h->setContentsMargins(8, 0, 8, 0); h->setSpacing(8);
        h->addWidget(subCol(t0, v0, b0), 1);
        h->addWidget(vline());
        h->addWidget(subCol(t1, v1, b1), 1);
        return w;
    };

    for (int k = 0; k < 4; ++k) {
        const int c0 = 4 * k;        // left half-column
        const int c1 = 4 * k + 2;    // right half-column

        QLabel* title = nullptr;
        QFrame* rule  = nullptr;
        if (showHeading) {
            title = new QLabel(kCornerNames[k]);
            QFont tf; tf.setPointSize(7); tf.setBold(true); title->setFont(tf);
            title->setForegroundRole(QPalette::PlaceholderText);
            title->setAlignment(Qt::AlignHCenter);
            title->setContentsMargins(0, 4, 0, 3);
            g->addWidget(title, 0, c0, 1, 3);        // spans the corner's 2 halves + mid divider

            rule = new QFrame; rule->setFrameShape(QFrame::HLine); rule->setFrameShadow(QFrame::Sunken);
            g->addWidget(rule, 1, c0, 1, 3);
        }

        QWidget* left  = halfCell("Surface", surfaceTemp_[k], surfaceTempB_[k], "Inner", innerTemp_[k], innerTempB_[k]);
        QWidget* right = halfCell("Brake",   brakeTemp_[k],   brakeTempB_[k],   "Wear",  wearLabel_[k],  wearLabelB_[k]);
        g->addWidget(left,  cellRow, c0);
        g->addWidget(right, cellRow, c1);

        // Inner/Brake separator: divider column between the halves, body row only
        // (starts at the rule, runs to the bottom edge).
        QFrame* mid = vline();
        g->addWidget(mid, cellRow, c0 + 1);

        compactCorner_[k] = { title, rule, left, right, mid };

        if (k < 3) {
            QFrame* bc = vline();                    // between-corner separator, spans all built rows
            g->addWidget(bc, 0, c1 + 1, cellRow + 1, 1);
            dividers_[k] = bc;
        }
    }

    outer->addWidget(host, 1);
    for (int k = 0; k < 4; ++k) {
        for (QWidget* w : compactCorner_[k]) if (w) w->setVisible(cornerVisible_[k]);
        // Collapse a hidden corner's two half-columns so the visible corners grow.
        g->setColumnStretch(4 * k,     cornerVisible_[k] ? 1 : 0);
        g->setColumnStretch(4 * k + 2, cornerVisible_[k] ? 1 : 0);
    }
    updateDividers();
}

// One line per corner: the corner name on the left, then the four values pinned to
// the right. No dividers inside a corner — just the between-corner separators (as in
// the other layouts). abbrev shortens the name (FL/FR/…); showLabels prefixes each
// value with its metric (Surface/Inner/Brake/Wear).
//   UltraCompact2 — full name, bare values
//   UltraCompact3 — abbreviated name, labelled values
void TyreCardsWidget::buildOneLine(QBoxLayout* outer, bool abbrev, bool showLabels) {
    for (int k = 0; k < 4; ++k) {
        QWidget* cell = new QWidget;
        QHBoxLayout* h = new QHBoxLayout(cell);
        h->setContentsMargins(10, 0, 10, 0);
        h->setSpacing(showLabels ? 6 : 10);

        QLabel* name = new QLabel(abbrev ? kCornerAbbrev[k] : kCornerNames[k]);
        QFont tf; tf.setPointSize(7); tf.setBold(true); name->setFont(tf);
        name->setForegroundRole(QPalette::PlaceholderText);
        h->addWidget(name);
        h->addStretch();

        // Optional metric label + value; labelled values get extra left padding so
        // the four groups read as Surface 80°C  Inner 89°C  … rather than running on.
        auto valueLabel = [&](const char* metric, QLabel*& out, QLabel*& outB) {
            if (showLabels) {
                QLabel* l = new QLabel(metric);
                QFont lf; lf.setPointSize(8); l->setFont(lf);
                l->setForegroundRole(QPalette::PlaceholderText);
                l->setContentsMargins(8, 0, 0, 0);
                h->addWidget(l);
            }
            out = new QLabel("—");
            QFont vf; vf.setPointSize(9); vf.setBold(true); out->setFont(vf);
            out->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (!secondary_) {
                h->addWidget(out);
                return;
            }
            // Second file (Cards 1): file B's value a size smaller under A's.
            outB = new QLabel("—");
            QFont bf; bf.setPointSize(7); bf.setBold(true); outB->setFont(bf);
            outB->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            QVBoxLayout* stack = new QVBoxLayout;
            stack->setContentsMargins(0, 0, 0, 0); stack->setSpacing(0);
            stack->addWidget(out, 0, Qt::AlignRight);
            stack->addWidget(outB, 0, Qt::AlignRight);
            h->addLayout(stack);
        };
        valueLabel("Surface", surfaceTemp_[k], surfaceTempB_[k]);
        valueLabel("Inner",   innerTemp_[k],   innerTempB_[k]);
        valueLabel("Brake",   brakeTemp_[k],   brakeTempB_[k]);
        valueLabel("Wear",    wearLabel_[k],   wearLabelB_[k]);

        compactCorner_[k] = { cell };
        // Reparent before setVisible (see buildCards) so a still-unparented cell is
        // never briefly shown as its own top-level window at startup.
        outer->addWidget(cell, 1);
        cell->setVisible(cornerVisible_[k]);

        if (k < 3) {
            QFrame* div = new QFrame;
            div->setFrameShape(orientation_ == Qt::Horizontal ? QFrame::VLine : QFrame::HLine);
            div->setFrameShadow(QFrame::Sunken);
            dividers_[k] = div;
            outer->addWidget(div);
        }
    }
    updateDividers();
}

// Live density switch (Overview page only). Rebuilds the cards at the new level;
// the Overview page re-applies corner visibility and re-feeds update().
void TyreCardsWidget::setLevel(Level level) {
    if (level_ == level) return;
    level_ = level;
    buildCards();
}

void TyreCardsWidget::setCornerVisible(int i, bool on)
{
    if (i < 0 || i >= 4) return;
    cornerVisible_[i] = on;
    if (cards_[i]) cards_[i]->setVisible(on);                 // non-compact: single card widget
    for (QWidget* w : compactCorner_[i]) if (w) w->setVisible(on);   // compact grid: the corner's cells
    if (compactGrid_) {
        // Collapse the hidden corner's half-columns so the visible corners expand.
        compactGrid_->setColumnStretch(4 * i,     on ? 1 : 0);
        compactGrid_->setColumnStretch(4 * i + 2, on ? 1 : 0);
    }
    updateDividers();
}

void TyreCardsWidget::updateDividers()
{
    // Use the logical visibility we track, NOT cards_[]->isVisible(): this runs from
    // applyLayout during construction (before the page is ever shown), when every
    // card's realized isVisible() is false — which would otherwise hide every
    // divider permanently.
    //
    // dividers_[d] sits between corner d and d+1, i.e. it precedes corner d+1. Show
    // it only when corner d+1 is visible AND some earlier corner is visible — so
    // there's exactly one separator between consecutive visible corners (no leading
    // separator, and none stranded next to a hidden corner).
    bool anyEarlier = false;
    for (int k = 0; k < 4; ++k) {
        if (k > 0 && dividers_[k - 1])
            dividers_[k - 1]->setVisible(cornerVisible_[k] && anyEarlier);
        anyEarlier = anyEarlier || cornerVisible_[k];
    }
}

// ── Per-corner Table view (vertical/Tyres page) ───────────────────────────────

void TyreCardsWidget::setModel(SessionModel* m) {
    model_ = m;
    if (!m) return;
    connect(m, &SessionModel::tyreAppended, this, &TyreCardsWidget::requestRefresh);
    connect(m, &SessionModel::wasReset,     this, &TyreCardsWidget::requestRefresh);
    requestRefresh();
}

void TyreCardsWidget::setSecondarySource(SessionModel* model, std::function<std::optional<float>(float)> bTimeForA) {
    if (modelB_) disconnect(modelB_, nullptr, this, nullptr);
    modelB_ = model;
    bTimeForA_ = model ? std::move(bTimeForA) : nullptr;
    if (model) connect(model, &SessionModel::tyreAppended, this, &TyreCardsWidget::requestRefresh);
    for (GraphTable* table : cornerTable_)
        if (table) table->setSecondaryRows(modelB_ && bTimeForA_);
    requestRefresh();
}

void TyreCardsWidget::setPlaybackMode(bool on)  { playback_ = on;    requestRefresh(); }
void TyreCardsWidget::setCurrentTime(float t)   { currentTime_ = t;  requestRefresh(); }
void TyreCardsWidget::setWindowSeconds(float s) { windowS_ = s;      requestRefresh(); }

void TyreCardsWidget::requestRefresh() {
    dirty_ = true;
    if (!isVisible() || refreshQueued_) return;
    refreshQueued_ = true;
    PresentationScheduler::instance().request(this, [this] {
        refreshQueued_ = false;
        if (dirty_ && isVisible()) { dirty_ = false; refresh(); }
    });
}

void TyreCardsWidget::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    requestRefresh();   // repopulate any table-mode corners when the page is shown
}

float TyreCardsWidget::currentTime() const {
    if (playback_) return currentTime_;
    return model_ ? model_->data().latestTime : 0.0f;
}

void TyreCardsWidget::ensureCornerTable(int i) {
    if (i < 0 || i >= 4 || cornerTable_[i] || !cornerStack_[i]) return;
    const QVector<GraphTable::Column> cols = {
        { "Time",         GraphTable::Time },
        { "Surface (°C)", GraphTable::Fixed0 },
        { "Inner (°C)",   GraphTable::Fixed0 },
        { "Brake (°C)",   GraphTable::Fixed0 } };
    cornerTable_[i] = new GraphTable(cols, cornerStack_[i]);   // frameless/edge-to-edge by default
    cornerTable_[i]->setSecondaryRows(modelB_ && bTimeForA_);
    cornerStack_[i]->addWidget(cornerTable_[i]);               // page 1 = table
}

// Card ⇄ Table swap for corner i, driven from the Settings "Graphs" tab (persisted
// there like every other graph's Chart/Table mode). No-op unless this is a vertical
// Full card (the Overview strip has no table view).
void TyreCardsWidget::setCornerTable(int i, bool table) {
    if (i < 0 || i >= 4) return;
    cornerTableMode_[i] = table;
    if (!cornerStack_[i]) return;   // horizontal / compact levels: no table view
    if (table) {
        ensureCornerTable(i);
        cornerStack_[i]->setCurrentWidget(cornerTable_[i]);
    } else {
        cornerStack_[i]->setCurrentIndex(0);   // back to the card body
    }
    requestRefresh();
}

void TyreCardsWidget::refresh() {
    if (!model_) return;
    bool any = false;
    for (int i = 0; i < 4; ++i)
        if (cornerTableMode_[i] && cornerTable_[i]) { any = true; break; }
    if (!any) return;

    const SessionData& d = model_->data();
    const float endTime = currentTime();
    const float left    = endTime - windowS_;

    for (int i = 0; i < 4; ++i)
        if (cornerTableMode_[i] && cornerTable_[i]) cornerTable_[i]->beginRebuild(left, endTime);

    bool acceptingRows = false;
    for (int i = 0; i < 4; ++i)
        if (cornerTableMode_[i] && cornerTable_[i] && !cornerTable_[i]->full()) {
            acceptingRows = true;
            break;
        }

    // Feed newest-first over the visible window (the table renders oldest→newest);
    // stop once we walk past the window's start. Mirrors TyreChartsWidget's table feed.
    const SampleRange<TyreSample> tyreHistory = d.tyre();
    // File B's sample at the same lap-synced moment as A's row: its nearest
    // within the stream's lag (Electron's useSecondaryPairing), else none.
    constexpr float kStreamLagS = 0.25f;
    SessionModel* const modelB = bTimeForA_ ? modelB_.data() : nullptr;
    const auto bSampleFor = [&](float aTime) -> const TyreSample* {
        if (!modelB) return nullptr;
        const std::optional<float> bTime = bTimeForA_(aTime);
        const SampleRange<TyreSample> rows = modelB->data().tyre();
        if (!bTime || rows.isEmpty()) return nullptr;
        const auto it = std::lower_bound(rows.cbegin(), rows.cend(), *bTime,
            [](const TyreSample& sample, float value) { return sample.t < value; });
        const TyreSample* after = it != rows.cend() ? &*it : nullptr;
        const TyreSample* before = it != rows.cbegin() ? &*(it - 1) : nullptr;
        const TyreSample* nearest = !before ? after : !after ? before
            : (*bTime - before->t <= after->t - *bTime ? before : after);
        return nearest && std::abs(nearest->t - *bTime) <= kStreamLagS ? nearest : nullptr;
    };
    for (qsizetype k = tyreHistory.size() - 1; acceptingRows && k >= 0; --k) {
        const TyreSample& s = tyreHistory[k];
        if (s.t > endTime) continue;
        if (s.t < left)    break;
        const TyreSample* b = bSampleFor(s.t);
        auto add = [&](int i, float surf, float inner, float brake, float surfB, float innerB, float brakeB) {
            if (!cornerTableMode_[i] || !cornerTable_[i]) return;
            const double a[] = { s.t, surf, inner, brake };
            const double bValues[] = { surfB, innerB, brakeB };
            cornerTable_[i]->addPairedRow(a, b ? bValues : nullptr, 4);
        };
        const TyreSample none;
        const TyreSample& o = b ? *b : none;
        add(0, s.surfFl, s.innerFl, s.brakeFl, o.surfFl, o.innerFl, o.brakeFl);
        add(1, s.surfFr, s.innerFr, s.brakeFr, o.surfFr, o.innerFr, o.brakeFr);
        add(2, s.surfRl, s.innerRl, s.brakeRl, o.surfRl, o.innerRl, o.brakeRl);
        add(3, s.surfRr, s.innerRr, s.brakeRr, o.surfRr, o.innerRr, o.brakeRr);
    }

    for (int i = 0; i < 4; ++i)
        if (cornerTableMode_[i] && cornerTable_[i]) cornerTable_[i]->endRebuild();
}

void TyreCardsWidget::update(const TelemetryRow* telemetry, const DamageRow* damage) {
    auto setLabel = [](QLabel* label, const QString& text, const QString& style) {
        if (!label) return;
        if (label->text() != text) label->setText(text);
        if (label->styleSheet() != style) label->setStyleSheet(style);
    };
    // Per-corner values in FL, FR, RL, RR order (matching the card slots).
    constexpr int missing = std::numeric_limits<int>::min();
    int surf[4] = {missing, missing, missing, missing};
    int inner[4] = {missing, missing, missing, missing};
    int brake[4] = {missing, missing, missing, missing};
    if (telemetry) {
        const int s[4] = { telemetry->tyre_temp_surface_fl, telemetry->tyre_temp_surface_fr,
                           telemetry->tyre_temp_surface_rl, telemetry->tyre_temp_surface_rr };
        const int n[4] = { telemetry->tyre_temp_inner_fl, telemetry->tyre_temp_inner_fr,
                           telemetry->tyre_temp_inner_rl, telemetry->tyre_temp_inner_rr };
        const int b[4] = { telemetry->brake_temp_fl, telemetry->brake_temp_fr,
                           telemetry->brake_temp_rl, telemetry->brake_temp_rr };
        std::copy(s, s + 4, surf); std::copy(n, n + 4, inner); std::copy(b, b + 4, brake);
    }
    const double noWear = std::numeric_limits<double>::quiet_NaN();
    double wear[4] = {noWear, noWear, noWear, noWear};
    int blisters[4] = {missing, missing, missing, missing};
    if (damage) {
        const double w[4] = { damage->tyre_wear_fl, damage->tyre_wear_fr,
                              damage->tyre_wear_rl, damage->tyre_wear_rr };
        const int bl[4] = { damage->blisters_fl, damage->blisters_fr,
                            damage->blisters_rl, damage->blisters_rr };
        std::copy(w, w + 4, wear); std::copy(bl, bl + 4, blisters);
    }
    // Electron: the full cards read wear to 1 decimal (plus blisters above the
    // bar); the single-row compact levels use a whole percent.
    const bool fullCard = level_ == Full || level_ == Spacious || level_ == CompactColumn;

    for (int i = 0; i < 4; ++i) {
        if (telemetry) {
            setLabel(surfaceTemp_[i], surf[i] != missing ? QString::number(surf[i]) + "°C" : "—",
                     surf[i] != missing ? "color: " + tyreTempColor(surf[i]).name() + "; font-weight: bold;" : QString());
            setLabel(innerTemp_[i], inner[i] != missing ? QString::number(inner[i]) + "°C" : "—",
                     inner[i] != missing ? "color: " + tyreTempColor(inner[i]).name() + "; font-weight: bold;" : QString());
            setLabel(brakeTemp_[i], brake[i] != missing ? QString::number(brake[i]) + "°C" : "—",
                     brake[i] != missing ? "color: " + brakeTempColor(brake[i]).name() + "; font-weight: bold;" : QString());
        }

        if (damage) {
            const bool haveWear = std::isfinite(wear[i]);
            const QString wearCol = haveWear ? wearPctColor(qRound(wear[i])).name() : QString();
            QString wearText = QStringLiteral("—");
            if (haveWear) {
                wearText = fullCard ? QString::number(wear[i], 'f', 1) + "%"
                                    : QString::number(qRound(wear[i])) + "%";
                if (fullCard && level_ != CompactColumn && blisters[i] != missing && blisters[i] > 0)
                    wearText += QString(" · %1% blisters").arg(blisters[i]);
            }
            setLabel(wearLabel_[i], wearText,
                     haveWear ? "color: " + wearCol + "; font-weight: bold;" : QString());
            if (wear_[i]) {   // no wear bar in the single-row compact levels
                const int barValue = haveWear ? qBound(0, qRound(wear[i] * 10.0), 1000) : 0;
                if (wear_[i]->value() != barValue) wear_[i]->setValue(barValue);
                const QString wearStyle = haveWear ? QString(
                    "QProgressBar { border: none; background: palette(mid); border-radius: 3px; }"
                    "QProgressBar::chunk { background: %1; border-radius: 3px; }"
                ).arg(wearCol) : QString();
                if (wear_[i]->styleSheet() != wearStyle) wear_[i]->setStyleSheet(wearStyle);
            }
        }
    }
}

void TyreCardsWidget::setSecondaryShown(bool on) {
    if (secondary_ == on) return;
    secondary_ = on;
    buildCards();
}

void TyreCardsWidget::updateSecondary(const TelemetryRow* telemetry, const DamageRow* damage) {
    if (!secondary_) return;
    auto set = [](QLabel* label, int value) {
        if (!label) return;
        const bool have = value != std::numeric_limits<int>::min();
        const QString text = have ? QString::number(value) + "°C" : QStringLiteral("—");
        const QString style = have ? "color: " + tyreTempColor(value).name() + ";" : QString();
        if (label->text() != text) label->setText(text);
        if (label->styleSheet() != style) label->setStyleSheet(style);
    };
    for (int i = 0; i < 4; ++i) {
        const int surface[4] = { telemetry ? telemetry->tyre_temp_surface_fl : std::numeric_limits<int>::min(),
                                 telemetry ? telemetry->tyre_temp_surface_fr : std::numeric_limits<int>::min(),
                                 telemetry ? telemetry->tyre_temp_surface_rl : std::numeric_limits<int>::min(),
                                 telemetry ? telemetry->tyre_temp_surface_rr : std::numeric_limits<int>::min() };
        const int inner[4] = { telemetry ? telemetry->tyre_temp_inner_fl : std::numeric_limits<int>::min(),
                               telemetry ? telemetry->tyre_temp_inner_fr : std::numeric_limits<int>::min(),
                               telemetry ? telemetry->tyre_temp_inner_rl : std::numeric_limits<int>::min(),
                               telemetry ? telemetry->tyre_temp_inner_rr : std::numeric_limits<int>::min() };
        const int brake[4] = { telemetry ? telemetry->brake_temp_fl : std::numeric_limits<int>::min(),
                               telemetry ? telemetry->brake_temp_fr : std::numeric_limits<int>::min(),
                               telemetry ? telemetry->brake_temp_rl : std::numeric_limits<int>::min(),
                               telemetry ? telemetry->brake_temp_rr : std::numeric_limits<int>::min() };
        set(surfaceTempB_[i], surface[i]);
        set(innerTempB_[i], inner[i]);
        set(brakeTempB_[i], brake[i]);
        if (QLabel* w = wearLabelB_[i]) {
            const double wear[4] = { damage ? damage->tyre_wear_fl : NAN, damage ? damage->tyre_wear_fr : NAN,
                                     damage ? damage->tyre_wear_rl : NAN, damage ? damage->tyre_wear_rr : NAN };
            const QString text = std::isfinite(wear[i]) ? QString::number(wear[i], 'f', 1) + "%" : QStringLiteral("—");
            if (w->text() != text) w->setText(text);
        }
    }
}
