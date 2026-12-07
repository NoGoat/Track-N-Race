#include "TyresPage.h"
#include "SplitChartHost.h"
#include "TyreRackWidget.h"
#include "CardColors.h"
#include "PageUiHelpers.h"
#include "TyreCardsWidget.h"
#include "TyreChartsWidget.h"
#include "TyreHelpers.h"
#include "../IconUtils.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFrame>
#include <QLabel>
#include <QFont>
#include <QPalette>
#include <QSizePolicy>
#include <QTableWidget>
#include <QHeaderView>
#include <QProgressBar>
#include <QTableWidgetItem>
#include <QStackedWidget>
#include <QToolButton>
#include <QStyle>
#include <QSettings>
#include <QDialog>
#include <QDialogButtonBox>
#include <QCheckBox>
#include <QGridLayout>
#include <QStringList>

#include <algorithm>
#include <vector>

namespace {
constexpr const char* kChartKeys[] = {"surfaceTemp", "innerTemp", "brakeTemp", "tyreLife"};
}

// ── Tyres page builder ────────────────────────────────────────────────────

TyresPage::TyresPage(SessionModel* model, QWidget* parent)
    : QWidget(parent)
{
    // Allocation view (tyre-set tables + wheel cards) lives in its own widget so
    // the whole thing can be swapped for the graphs view via the stack below.
    QWidget* allocWidget = new QWidget;
    QHBoxLayout* hbox = new QHBoxLayout(allocWidget);
    hbox->setContentsMargins(0, 0, 0, 0);
    hbox->setSpacing(0);

    // ── Tyre sets table (left) ───────────────────────────────────
    QWidget* leftWidget = new QWidget;
    QVBoxLayout* leftLayout = new QVBoxLayout(leftWidget);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);

    auto createSetsTable = [&](QTableWidget*& outTable, int stretch) {
        outTable = new QTableWidget;
        outTable->setColumnCount(8);
        outTable->setHorizontalHeaderLabels({"#", "COMPOUND", "STATUS", "WEAR", "WEAR/LAP", "LIFE", "SESSION", "DELTA"});
        outTable->horizontalHeaderItem(4)->setToolTip(
            QStringLiteral("Average wear per lap on this set in the current session"));
        outTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        outTable->setSelectionMode(QAbstractItemView::NoSelection);
        outTable->setShowGrid(false);
        outTable->setAlternatingRowColors(true);
        outTable->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        outTable->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        outTable->verticalHeader()->setVisible(false);
        outTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        outTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
        const int colW[8] = { 36, 92, 72, 0, 68, 52, 84, 72 };
        for (int c = 0; c < 8; ++c)
            if (c != 3) outTable->setColumnWidth(c, colW[c]);
        QFont hf; hf.setPointSize(7);
        outTable->horizontalHeader()->setFont(hf);

        leftLayout->addWidget(outTable, stretch);
    };

    createSetsTable(drySetsTable_, 0);
    createSetsTable(wetSetsTable_, 1);

    drySetsTable_->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    drySetsTable_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    drySetsTable_->setMinimumHeight(0);

    wetSetsTable_->setMinimumHeight(0);

    allocationStack_ = new QStackedWidget;
    allocationStack_->addWidget(leftWidget);
    rack_ = new TyreRackWidget;
    allocationStack_->addWidget(rack_);
    hbox->addWidget(allocationStack_, 1);

    // Vertical divider
    hbox->addWidget(tnrui::vline());

    // Small uppercase section caption, matching the app's other panel headers.
    auto capLabel = [](const QString& t) {
        auto* l = new QLabel(t);
        QFont f; f.setPointSize(8); f.setBold(true);
        l->setFont(f);
        l->setForegroundRole(QPalette::PlaceholderText);
        return l;
    };
    // An icon+text toggle button styled like the toolbar's action buttons:
    // auto-raise gives the flat/transparent background with a hover highlight
    // (same as Open Recording / Edit Layout / Settings). toGraphs picks the view.
    auto toggleBtn = [this](const QString& text, const char* iconName,
                            QStyle::StandardPixmap fallback, bool toGraphs) {
        auto* b = new QToolButton;
        b->setAutoRaise(true);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setText(text);
        b->setIcon(adaptThemeIcon(QIcon::fromTheme(iconName),
                   palette().color(QPalette::WindowText), style()->standardIcon(fallback)));
        connect(b, &QToolButton::clicked, this, [this, toGraphs]{ setGraphsShown(toGraphs); });
        return b;
    };

    // ── Right panel: wheel cards under a slim header carrying the Graphs toggle ─
    tyreCards_ = new TyreCardsWidget(Qt::Vertical);
    tyreCards_->setModel(model);   // feeds the per-corner Table view from the session buffer
    QWidget* cardsCol = new QWidget;
    cardsCol->setFixedWidth(340);   // wide enough for the per-corner Table columns (Card or Table view)
    QVBoxLayout* cc = new QVBoxLayout(cardsCol);
    cc->setContentsMargins(0, 0, 0, 0);
    cc->setSpacing(0);
    {
        QWidget* hdr = new QWidget;
        QHBoxLayout* hh = new QHBoxLayout(hdr);
        hh->setContentsMargins(8, 4, 8, 4);
        hh->addWidget(capLabel("CONDITIONS"));
        hh->addStretch();
        hh->addWidget(toggleBtn("Graphs", "window-maximize-symbolic",
                                QStyle::SP_TitleBarMaxButton, /*toGraphs=*/true));
        cc->addWidget(hdr);
        cc->addWidget(tnrui::hline());
    }
    cc->addWidget(tyreCards_, 1);
    hbox->addWidget(cardsCol);

    // ── Graphs view: the Overview's tyre charts (2×2 here) under their own header ─
    tyreCharts_ = new TyreChartsWidget(/*grid=*/true);
    tyreCharts_->setModel(model);
    configureTyreCharts(tyreCharts_);
    tyreChartHost_ = new SplitChartHost(tyreCharts_);
    QWidget* graphsView = new QWidget;
    QVBoxLayout* gv = new QVBoxLayout(graphsView);
    gv->setContentsMargins(0, 0, 0, 0);
    gv->setSpacing(0);
    {
        QWidget* hdr = new QWidget;
        QHBoxLayout* hh = new QHBoxLayout(hdr);
        hh->setContentsMargins(8, 4, 8, 4);
        hh->addWidget(capLabel("TYRE GRAPHS"));
        hh->addStretch();
        // Centred fitted-tyre summary (compound · wear · life), like Electron's
        // expanded graph header. Updated from tyre_sets in updateTyreSets().
        graphsFitted_ = new QLabel;
        graphsFitted_->setTextFormat(Qt::RichText);
        hh->addWidget(graphsFitted_);
        hh->addStretch();
        hh->addWidget(toggleBtn("Allocation", "window-restore-symbolic",
                                QStyle::SP_TitleBarNormalButton, /*toGraphs=*/false));
        gv->addWidget(hdr);
        gv->addWidget(tnrui::hline());
    }
    gv->addWidget(tyreChartHost_, 1);

    stack_ = new QStackedWidget;
    stack_->addWidget(allocWidget);   // page 0 — allocation
    stack_->addWidget(graphsView);    // page 1 — graphs

    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(stack_, 1);

    setGraphsShown(false);   // start on allocation
}

void TyresPage::setVerticalLayout(bool vertical) {
    QSettings settings("TrackNRace", "NativeRecorder");
    settings.setValue("pageLayouts/tyres", vertical ? "vertical" : "grid");
    tyreCharts_->setVerticalLayout(vertical);
    if (tyreChartsB_) tyreChartsB_->setVerticalLayout(vertical);
}

void TyresPage::showLayoutEditor() {
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle(QStringLiteral("Edit Tyres Layout"));
    dialog->setWindowModality(Qt::ApplicationModal);
    auto* root = new QVBoxLayout(dialog);
    root->setSizeConstraint(QLayout::SetFixedSize);
    auto* grid = new QGridLayout;
    QSettings settings("TrackNRace", "NativeRecorder");
    const bool vertical = settings.value("pageLayouts/tyres", "grid").toString() == "vertical";
    const bool life = settings.value("ui/tyreWearMode", "life").toString() != "wear";
    const QStringList labels{QStringLiteral("Surface Temp"), QStringLiteral("Inner Temp"),
        QStringLiteral("Brake Temp"), life ? QStringLiteral("Tyre Life") : QStringLiteral("Tyre Wear")};
    for (int i = 0; i < 4; ++i) {
        const QString key = QStringLiteral("tyresLayout/charts/") + kChartKeys[i];
        auto* toggle = new QCheckBox(labels[i]);
        toggle->setChecked(settings.value(key, true).toBool());
        connect(toggle, &QCheckBox::toggled, this, [this, i, key](bool on) {
            QSettings settings("TrackNRace", "NativeRecorder");
            settings.setValue(key, on);
            tyreCharts_->setChartSectionVisible(i, on);
            if (tyreChartsB_) tyreChartsB_->setChartSectionVisible(i, on);
        });
        grid->addWidget(toggle, vertical ? i : i / 2, vertical ? 0 : i % 2);
    }
    root->addLayout(grid);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    root->addWidget(buttons);
    connect(dialog, &QDialog::finished, dialog, &QObject::deleteLater);
    dialog->show();
}

void TyresPage::setGraphsShown(bool on) {
    const bool changed = graphsShown_ != on;
    graphsShown_ = on;
    if (stack_) stack_->setCurrentIndex(on ? 1 : 0);
    if (changed) emit dataNeedsChanged();
}

bool TyresPage::cardTablesShown() const { return tyreCards_ && tyreCards_->anyCornerTable(); }

float TyresPage::cardWindowSeconds() const { return tyreCards_ ? tyreCards_->windowSeconds() : 30.0f; }

void TyresPage::setPlaybackMode(bool on, float currentTime) {
    if (tyreCharts_) {
        tyreCharts_->setPlaybackMode(on);
        if (on) tyreCharts_->setCurrentTime(currentTime);
    }
    if (tyreCards_) {
        tyreCards_->setPlaybackMode(on);
        if (on) tyreCards_->setCurrentTime(currentTime);
    }
}

void TyresPage::setCurrentTime(float t) {
    if (tyreCharts_) tyreCharts_->setCurrentTime(t);
    if (tyreCards_)  tyreCards_->setCurrentTime(t);
}

void TyresPage::setWindowSeconds(float secs) {
    windowSeconds_ = secs;
    if (tyreCharts_) tyreCharts_->setWindowSeconds(secs);
    if (tyreChartsB_) tyreChartsB_->setWindowSeconds(secs);
    if (tyreCards_)  tyreCards_->setWindowSeconds(secs);
}

void TyresPage::setGraphSectionTable(int section, bool table) {
    if (tyreCharts_) tyreCharts_->setSectionViewMode(section, table);
}

void TyresPage::setCardTable(int corner, bool table) {
    if (!tyreCards_) return;
    const bool before = tyreCards_->anyCornerTable();
    tyreCards_->setCornerTable(corner, table);
    if (tyreCards_->anyCornerTable() != before) emit dataNeedsChanged();
}

// ── Tyres page updater ────────────────────────────────────────────────────

void TyresPage::updateTyreCards(const TelemetryRow* telemetry, const DamageRow* damage) {
    if (tyreCards_) tyreCards_->update(telemetry, damage);
}

// ── Tyre sets table updater ───────────────────────────────────────────────

void TyresPage::updateTyreSets(const tnrp::TyreSetsRow* tyreSets) {
    if (tyreSets) setsA_ = *tyreSets;
    if (allocationStack_ && allocationStack_->currentWidget() == rack_) refreshRack();
    if (!drySetsTable_ || !wetSetsTable_ || !tyreSets) return;
    if (tyreSets->sets.empty()) {
        drySetsTable_->setRowCount(0);
        wetSetsTable_->setRowCount(0);
        if (graphsFitted_) graphsFitted_->setText(QStringLiteral("—"));
        return;
    }

    // Fitted-tyre summary for the graphs header: compound · wear · life remaining.
    if (graphsFitted_) {
        QString txt;
        for (const tnrp::TyreSet& s : tyreSets->sets) {
            if (!s.fitted) continue;
            const QColor cmp   = tyreTextColor(s.actual_compound, s.visual_compound);
            const QString cmpCol  = (cmp.isValid() ? cmp : palette().color(QPalette::WindowText)).name();
            const QString wearCol = wearPctColor(s.wear).name();
            const QString secCol  = palette().color(QPalette::PlaceholderText).name();
            txt = "<span style='color:" + cmpCol + ";font-weight:bold;'>" + tyreLabel(s.actual_compound) + "</span>"
                + " <span style='color:" + secCol + ";'>&middot;</span> "
                + "<span style='color:" + wearCol + ";'>" + QString::number(s.wear) + "% wear</span>"
                + " <span style='color:" + secCol + ";'>&middot; " + QString::number(s.life_span) + "L remaining</span>";
            break;
        }
        graphsFitted_->setText(txt);
    }

    std::vector<const tnrp::TyreSet*> drySets;
    std::vector<const tnrp::TyreSet*> wetSets;
    for (const tnrp::TyreSet& s : tyreSets->sets) {
        if (s.actual_compound != 0) {
            if (isWetTyreCompound(s.actual_compound)) {
                wetSets.push_back(&s);
            } else {
                drySets.push_back(&s);
            }
        }
    }

    auto sortDrySets = [](std::vector<const tnrp::TyreSet*>& vec) {
        std::sort(vec.begin(), vec.end(), [&](const tnrp::TyreSet* a, const tnrp::TyreSet* b) {
            const int orderA = dryTyreCompoundOrder(a->actual_compound, a->visual_compound);
            const int orderB = dryTyreCompoundOrder(b->actual_compound, b->visual_compound);
            if (orderA != orderB) return orderA < orderB;
            return a->idx < b->idx;
        });
    };
    auto sortWetSets = [](std::vector<const tnrp::TyreSet*>& vec) {
        std::sort(vec.begin(), vec.end(), [](const tnrp::TyreSet* a, const tnrp::TyreSet* b) {
            const int orderA = wetTyreCompoundOrder(a->actual_compound);
            const int orderB = wetTyreCompoundOrder(b->actual_compound);
            if (orderA != orderB) return orderA < orderB;
            return a->idx < b->idx;
        });
    };
    sortDrySets(drySets);
    sortWetSets(wetSets);

    drySetsTable_->setRowCount(drySets.size());
    wetSetsTable_->setRowCount(wetSets.size());

    static const char* sessionLabels[] = {
        "—", "FP1", "FP2", "FP3", "Short P",
        "Q1", "Q2", "Q3", "Short Q", "1-Shot Q",
        "SS1", "SS2", "SS3", "SS Short", "SS 1-Shot",
        "Race", "Race 2", "Race 3", "Time Trial"
    };

    auto makeItem = [](const QString& text) { return new QTableWidgetItem(text); };

    auto populateTable = [&](QTableWidget* table, const std::vector<const tnrp::TyreSet*>& setsList) {
        for (int row = 0; row < (int)setsList.size(); ++row) {
            const tnrp::TyreSet& s = *setsList[row];
            int idx        = s.idx;
            int compound   = s.actual_compound;
            int visual     = s.visual_compound;
            int wear       = s.wear;
            int lifeSpan   = s.life_span;
            int usable     = s.usable_life;
            int recSess    = s.recommended_session;
            int deltaMs    = s.lap_delta_ms;

            QString status    = setStatusText(s);
            QColor  statusCol = setStatusColor(s);
            QColor  cmpFg     = tyreTextColor(compound, visual);

            auto* idxItem = makeItem(QString::number(idx + 1));
            idxItem->setTextAlignment(Qt::AlignCenter);
            table->setItem(row, 0, idxItem);

            auto* cmpItem = makeItem(tyreLabel(compound));
            if (cmpFg.isValid()) cmpItem->setForeground(cmpFg);
            cmpItem->setTextAlignment(Qt::AlignCenter);
            table->setItem(row, 1, cmpItem);

            auto* stItem = makeItem(status);
            stItem->setForeground(statusCol);
            table->setItem(row, 2, stItem);

            {
                const QString wc = wearPctColor(wear).name();
                QWidget* cell = new QWidget;
                cell->setStyleSheet("background: transparent;");
                QHBoxLayout* wh = new QHBoxLayout(cell);
                wh->setContentsMargins(4, 0, 4, 0);
                wh->setSpacing(4);

                auto* bar = new QProgressBar;
                bar->setRange(0, 100);
                bar->setValue(wear);
                bar->setTextVisible(false);
                bar->setFixedHeight(6);
                bar->setStyleSheet(QString(
                    "QProgressBar { border: none; background: rgba(128, 128, 128, 0.3); border-radius: 3px; }"
                    "QProgressBar::chunk { background: %1; border-radius: 3px; }"
                ).arg(wc));

                auto* wearLbl = new QLabel(QString::number(wear) + "%");
                wearLbl->setStyleSheet("color: " + wc + "; font-weight: bold; background: transparent;");
                QFont wf; wf.setPointSize(8);
                wearLbl->setFont(wf);
                wearLbl->setFixedWidth(36);
                wearLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

                wh->addWidget(bar, 1);
                wh->addWidget(wearLbl);
                table->setCellWidget(row, 3, cell);
            }

            auto* perLapItem = makeItem(s.avg_wear_per_lap
                ? QString::number(*s.avg_wear_per_lap, 'f', 2) + "%" : QStringLiteral("—"));
            perLapItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            table->setItem(row, 4, perLapItem);

            QString lifeText = (lifeSpan > 0 || usable > 0)
                ? QString("%1/%2L").arg(lifeSpan).arg(usable) : "—";
            table->setItem(row, 5, makeItem(lifeText));

            int rsIdx = (recSess >= 0 && recSess < 19) ? recSess : 0;
            table->setItem(row, 6, makeItem(sessionLabels[rsIdx]));

            QString deltaText;
            if (deltaMs != 0)
                deltaText = QString("%1%2").arg(deltaMs > 0 ? "+" : "").arg(deltaMs / 1000.0, 0, 'f', 3);
            auto* deltaItem = makeItem(deltaText);
            if (deltaMs > 0)      deltaItem->setForeground(QColor("#C4162A"));
            else if (deltaMs < 0) deltaItem->setForeground(tnr::themed("#37872D", "#137333"));
            table->setItem(row, 7, deltaItem);

            table->setRowHeight(row, 22);
        }
    };

    populateTable(drySetsTable_, drySets);
    populateTable(wetSetsTable_, wetSets);

    int hh = drySetsTable_->horizontalHeader()->height();
    if (hh <= 0) hh = drySetsTable_->horizontalHeader()->sizeHint().height();
    if (hh <= 0) hh = 30; // Better fallback for Breeze

    int totalH = hh + (drySetsTable_->frameWidth() * 2);
    for (int r = 0; r < drySetsTable_->rowCount(); ++r) {
        totalH += drySetsTable_->rowHeight(r);
    }
    drySetsTable_->setMaximumHeight(totalH);
}

// The tyre graphs' saved options: wear or life, grid or vertical, and which graphs show.
void TyresPage::configureTyreCharts(TyreChartsWidget* charts) {
    QSettings s{ "TrackNRace", "NativeRecorder" };
    charts->setTyreLifeMode(s.value("ui/tyreWearMode", "life").toString() != "wear");
    charts->setVerticalLayout(s.value("pageLayouts/tyres", "grid").toString() == "vertical");
    for (int i = 0; i < 4; ++i)
        charts->setChartSectionVisible(i,
            s.value(QStringLiteral("tyresLayout/charts/") + kChartKeys[i], true).toBool());
}

void TyresPage::setSecondaryModel(SessionModel* model) {
    if (!model) {
        tyreChartsB_ = nullptr;
        tyreChartHost_->setSecondary(nullptr);
        return;
    }
    if (tyreChartsB_) return;
    tyreChartsB_ = new TyreChartsWidget(/*grid=*/true);
    tyreChartsB_->setModel(model);
    configureTyreCharts(tyreChartsB_);
    tyreChartsB_->setPlaybackMode(true);
    tyreChartsB_->setWindowSeconds(windowSeconds_);
    tyreChartHost_->setSecondary(tyreChartsB_);
}

void TyresPage::setSecondaryTime(float t) {
    if (tyreChartsB_) tyreChartsB_->setCurrentTime(t);
}

void TyresPage::setSecondaryShown(bool on, const QString& dateA, const QString& dateB) {
    dateA_ = dateA;
    dateB_ = dateB;
    if (!on) setsB_.reset();
    allocationStack_->setCurrentIndex(on ? 1 : 0);
    tyreCards_->setSecondaryShown(on);
    if (on) refreshRack();
}

void TyresPage::updateSecondary(const tnrp::TyreSetsRow* tyreSets, const TelemetryRow* telemetry, const DamageRow* damage) {
    if (allocationStack_->currentWidget() != rack_) return;
    if (tyreSets) setsB_ = *tyreSets;
    tyreCards_->updateSecondary(telemetry, damage);
    refreshRack();
}

void TyresPage::refreshRack() {
    rack_->setShelves({ { dateA_, tnr::themed("#5794F2", "#0B57D0"), setsA_ },
                        { dateB_, tnr::themed("#f29a2e", "#b45309"), setsB_ } });
}
