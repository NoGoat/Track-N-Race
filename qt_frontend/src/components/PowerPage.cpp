#include "PowerPage.h"
#include "SplitChartHost.h"
#include "../CompactSettings.h"
#include "PageUiHelpers.h"
#include "PowerChartsWidget.h"
#include "CardColors.h"

#include <iterator>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLayout>
#include <QFrame>
#include <QLabel>
#include <QFont>
#include <QPalette>

#include <cmath>

namespace {
    // Remove and delete every item in a layout so the card row can be rebuilt in
    // place when compact mode toggles at runtime.
    void clearLayout(QLayout* lay) {
        if (!lay) return;
        while (QLayoutItem* item = lay->takeAt(0)) {
            if (QWidget* w = item->widget()) delete w;
            delete item;
        }
    }

    // compact collapses the card to one line — label left, value+unit centred —
    // instead of the two-line label-over-value block.
    QWidget* makeStatCard(const QString& labelTxt, QLabel** valPtr, const QString& unitTxt,
                          const QColor& color, tnr::DensityMode density, QLabel** secondaryOut = nullptr) {
        QWidget* w = new QWidget;
        const bool compact = density == tnr::DensityMode::Compact;
        const bool spacious = density == tnr::DensityMode::Spacious;

        QLabel* label = new QLabel(labelTxt);
        QFont f; f.setPointSize(spacious ? 10 : 8); f.setBold(true);
        label->setFont(f);
        label->setForegroundRole(QPalette::PlaceholderText);

        *valPtr = new QLabel("—");
        QFont vf; vf.setPointSize(compact ? 13 : spacious ? 24 : 18); vf.setBold(true);
        (*valPtr)->setFont(vf);
        if (color.isValid()) {
            QPalette p = (*valPtr)->palette();
            p.setColor(QPalette::WindowText, color);
            (*valPtr)->setPalette(p);
        }

        // Second file (Cards 1): file B's value a size smaller under file A's.
        if (secondaryOut) {
            *secondaryOut = new QLabel("—");
            QFont bf; bf.setPointSize(compact ? 9 : spacious ? 14 : 11); bf.setBold(true);
            (*secondaryOut)->setFont(bf);
        }

        QLabel* unit = new QLabel(unitTxt);
        QFont uf; uf.setPointSize(compact ? 8 : spacious ? 11 : 9);
        unit->setFont(uf);
        unit->setForegroundRole(QPalette::PlaceholderText);

        if (compact) {
            // Two-value card: label left, value+unit pinned right.
            QHBoxLayout* cl = new QHBoxLayout(w);
            cl->setContentsMargins(12, 3, 12, 3);
            cl->setSpacing(4);
            cl->addWidget(label);
            cl->addStretch();
            QHBoxLayout* valueRow = new QHBoxLayout;
            valueRow->setContentsMargins(0, 0, 0, 0);
            valueRow->setSpacing(4);
            valueRow->addWidget(*valPtr);
            if (!unitTxt.isEmpty()) valueRow->addWidget(unit);
            if (secondaryOut) {
                // File B's value stacked under file A's.
                QVBoxLayout* stack = new QVBoxLayout;
                stack->setContentsMargins(0, 0, 0, 0);
                stack->setSpacing(0);
                stack->addLayout(valueRow);
                stack->addWidget(*secondaryOut, 0, Qt::AlignRight);
                cl->addLayout(stack);
            } else {
                cl->addLayout(valueRow);
            }
            return w;
        }

        QVBoxLayout* l = new QVBoxLayout(w);
        l->setContentsMargins(spacious ? 16 : 12, spacious ? 12 : 8,
                              spacious ? 16 : 12, spacious ? 12 : 8);
        l->setSpacing(spacious ? 4 : 2);
        if (spacious) w->setMinimumHeight(96);

        QWidget* valRow = new QWidget;
        QHBoxLayout* hl = new QHBoxLayout(valRow);
        hl->setContentsMargins(0, 0, 0, 0);
        hl->setSpacing(4);
        hl->addWidget(*valPtr);
        if (!unitTxt.isEmpty()) hl->addWidget(unit);
        hl->addStretch();

        l->addWidget(label);
        l->addWidget(valRow);
        if (secondaryOut) l->addWidget(*secondaryOut);
        l->addStretch();
        return w;
    }
}

PowerPage::PowerPage(SessionModel* model, QWidget* parent)
    : QWidget(parent)
{
    density_ = tnr::densityFromValue(
        settings_.value(tnr::compactKey(tnr::CompactSection::PowerCards), "normal"));

    QVBoxLayout* vbox = new QVBoxLayout(this);
    vbox->setContentsMargins(0, 0, 0, 0);
    vbox->setSpacing(0);

    // ── Top Bar ───────────────────────────────────────────────────
    topBar_ = new QWidget;
    QHBoxLayout* topLay = new QHBoxLayout(topBar_);
    topLay->setContentsMargins(0, 0, 0, 0);
    topLay->setSpacing(0);
    buildCards();   // populates topBar_'s layout (rebuilt on compact toggle)

    vbox->addWidget(topBar_);
    hdiv_ = tnrui::hline();
    vbox->addWidget(hdiv_);

    // ── Charts ───────────────────────────────────────────────
    // Split / harvest / store / fuel are now panels of one ChartView (a single
    // QRhi render target / repaint), laid out 2×2 — see PowerChartsWidget.
    charts_ = new PowerChartsWidget;
    charts_->setVerticalLayout(verticalLayout());
    charts_->setModel(model);
    chartHost_ = new SplitChartHost(charts_);
    vbox->addWidget(chartHost_, 1);

    applyLayout(loadLayout());
}

// Build (or rebuild in place) the key-driven stat cards into topBar_'s row.
// Called from the ctor and again on a compact-mode toggle: it clears the row and
// the pointer maps first so the new cards fully replace the old ones.
void PowerPage::buildCards() {
    QHBoxLayout* topLay = qobject_cast<QHBoxLayout*>(topBar_->layout());
    clearLayout(topLay);
    cardValue_.clear();
    cardValueB_.clear();
    for (int i = 0; i < PowerLayout::CardCount; ++i)     cardFrames_[i] = nullptr;
    for (int i = 0; i < PowerLayout::CardCount - 1; ++i) cardDivs_[i]   = nullptr;

    // Key-driven cards: { key, label, unit }. Colours are applied per-update from
    // the shared library spec (update), so none are set here.
    struct PCardDef { const char* key; const char* label; const char* unit; };
    static const PCardDef defs[] = {
        { "total",    "TOTAL POWER", "kW" }, { "ice",      "ICE",   "kW" },
        { "mguk",     "MGU-K",       "kW" }, { "split",    "SPLIT", ""   },
        { "ersStore", "ERS STORE",   "MJ" }, { "ersPct",   "ERS %", "%"  },
        { "fuel",     "FUEL",        "kg" },
    };
    const int n = (int)(sizeof(defs) / sizeof(defs[0]));
    for (int i = 0; i < n; ++i) {
        QLabel* val = nullptr;
        QLabel* valB = nullptr;
        topLay->addWidget(cardFrames_[i] = makeStatCard(defs[i].label, &val, defs[i].unit, QColor(), density_,
                                                        secondaryCards_ ? &valB : nullptr), 1);
        cardValue_[defs[i].key] = val;
        if (valB) cardValueB_[defs[i].key] = valB;
        if (i < n - 1) {
            cardDivs_[i] = tnrui::vline();
            topLay->addWidget(cardDivs_[i]);
        }
    }
}

// Live compact-mode toggle. Rebuilds the cards at the new density and re-applies
// the layout visibility; MainWindow re-feeds the latest status row so the fresh
// labels repaint (see MainWindow::setCompactMode).
void PowerPage::setCompactMode(bool on) {
    setDensityMode(on ? tnr::DensityMode::Compact : tnr::DensityMode::Normal);
}

void PowerPage::setDensityMode(tnr::DensityMode mode) {
    if (density_ == mode) return;
    density_ = mode;
    buildCards();
    applyLayout(loadLayout());
}

bool PowerPage::verticalLayout() const {
    return settings_.value("pageLayouts/power", "grid").toString() == "vertical";
}

void PowerPage::setVerticalLayout(bool vertical) {
    settings_.setValue("pageLayouts/power", vertical ? "vertical" : "grid");
    eachChart([&](PowerChartsWidget* charts) { charts->setVerticalLayout(vertical); });
}

PowerLayout PowerPage::loadLayout()
{
    PowerLayout L;
    settings_.beginGroup("powerLayout");
    settings_.beginGroup("cards");
    for (int i = 0; i < PowerLayout::CardCount; ++i)
        L.cards[i] = settings_.value(PowerLayout::cardKey(i), true).toBool();
    settings_.endGroup();
    L.showSplit = settings_.value("showSplit", true).toBool();
    L.showHarvest = settings_.value("showHarvest", true).toBool();
    L.showStore = settings_.value("showStore", true).toBool();
    L.showFuel = settings_.value("showFuel", true).toBool();
    settings_.endGroup();
    return L;
}

void PowerPage::saveLayout(const PowerLayout& L)
{
    settings_.beginGroup("powerLayout");
    settings_.beginGroup("cards");
    for (int i = 0; i < PowerLayout::CardCount; ++i)
        settings_.setValue(PowerLayout::cardKey(i), L.cards[i]);
    settings_.endGroup();
    settings_.setValue("showSplit", L.showSplit);
    settings_.setValue("showHarvest", L.showHarvest);
    settings_.setValue("showStore", L.showStore);
    settings_.setValue("showFuel", L.showFuel);
    settings_.endGroup();
}

void PowerPage::applyLayout(const PowerLayout& L)
{
    bool anyCard = false;
    for (int i = 0; i < PowerLayout::CardCount; ++i) {
        if (cardFrames_[i]) cardFrames_[i]->setVisible(L.cards[i]);
        anyCard = anyCard || L.cards[i];
    }

    int lastVisibleIdx = -1;
    for (int i = 0; i < PowerLayout::CardCount; ++i) {
        if (i > 0 && cardDivs_[i - 1]) {
            cardDivs_[i - 1]->setVisible(false);
        }
        if (L.cards[i]) {
            if (lastVisibleIdx != -1 && i > 0) {
                if (cardDivs_[i - 1]) cardDivs_[i - 1]->setVisible(true);
            }
            lastVisibleIdx = i;
        }
    }

    if (topBar_) topBar_->setVisible(anyCard);

    // Chart sections are panels of the combined widget; it reflows internally.
    eachChart([&](PowerChartsWidget* charts) {
        charts->setSectionVisible(0, L.showSplit);     // SPLIT
        charts->setSectionVisible(1, L.showHarvest);   // HARVEST
        charts->setSectionVisible(2, L.showStore);     // STORE
        charts->setSectionVisible(3, L.showFuel);      // FUEL
    });

    const bool anyChart = L.showSplit || L.showHarvest || L.showStore || L.showFuel;
    if (hdiv_) hdiv_->setVisible(anyCard && anyChart);   // divider below the cards
}

void PowerPage::applyAndSaveLayout(const PowerLayout& L)
{
    applyLayout(L);
    saveLayout(L);
}

void PowerPage::update(const StatusRow* status) {
    fillCards(status, cardValue_);
}

void PowerPage::setSecondaryCardsShown(bool on) {
    if (secondaryCards_ == on) return;
    secondaryCards_ = on;
    buildCards();
    applyLayout(loadLayout());
}

void PowerPage::updateSecondary(const StatusRow* status) {
    if (secondaryCards_) fillCards(status, cardValueB_);
}

void PowerPage::fillCards(const StatusRow* status, const QHash<QString, QLabel*>& labels) {
    if (!status) return;

    float iceKw  = (float)status->engine_power_ice_kw;
    float mgukKw = (float)status->engine_power_mguk_kw;
    const bool haveIce = std::isfinite(iceKw);
    const bool haveMguk = std::isfinite(mgukKw);
    const bool havePower = haveIce && haveMguk;
    float totalKw = havePower ? iceKw + mgukKw : NAN;

    float icePct = totalKw > 0 ? (iceKw / totalKw * 100.0f) : 0.0f;
    float ersPctS= totalKw > 0 ? (mgukKw / totalKw * 100.0f) : 0.0f;

    float ersPct = (float)status->ers_pct;
    float ersMj  = (ersPct / 100.0f) * 4.0f;
    float fuelKg = (float)status->fuel_kg;

    // Per-key resolver: value text + colour-spec key + the value the conditional
    // rules test against (NAN where the colour is unconditional).
    const auto number = [](float value, int precision) {
        return std::isfinite(value) ? QString::number(value, 'f', precision)
                                    : QStringLiteral("—");
    };
    struct PCard { const char* key; QString value; const char* colorSpec; double self; bool available; };
    const PCard cards[] = {
        { "total",    havePower ? QString::number(std::round(totalKw)) : QStringLiteral("—"), "power.total", totalKw, havePower },
        { "ice",      haveIce ? QString::number(std::round(iceKw)) : QStringLiteral("—"), "power.ice", NAN, haveIce },
        { "mguk",     haveMguk ? QString::number(std::round(mgukKw)) : QStringLiteral("—"), "power.mguk", NAN, haveMguk },
        // Electron shows the ratio only while the car is making power (total > 0).
        { "split",    havePower && totalKw > 0 ? QString("%1:%2").arg(std::round(icePct)).arg(std::round(ersPctS)) : QStringLiteral("—"), "power.split", NAN, havePower && totalKw > 0 },
        { "ersStore", number(ersMj, 2), "power.ers", ersPct, std::isfinite(ersPct) },
        { "ersPct",   std::isfinite(ersPct) ? QString::number(std::round(ersPct)) : QStringLiteral("—"), "power.ers", ersPct, std::isfinite(ersPct) },
        { "fuel",     number(fuelKg, 1), "power.fuel", NAN, std::isfinite(fuelKg) },
    };
    for (const PCard& pc : cards) {
        QLabel* l = labels.value(pc.key);
        if (!l) continue;
        if (l->text() != pc.value) l->setText(pc.value);
        const QColor c = pc.available ? tnr::cardColor(pc.colorSpec, pc.self) : QColor();
        const QColor desired = c.isValid() ? c : palette().color(QPalette::WindowText);
        if (l->palette().color(QPalette::WindowText) != desired) {
            QPalette p = l->palette();
            p.setColor(QPalette::WindowText, desired);
            l->setPalette(p);
        }
    }
}

void PowerPage::applyHarvestScale(uint16_t format)
{
    harvestFormat_ = format;
    eachChart([&](PowerChartsWidget* charts) { charts->applyHarvestScale(format); });
}

void PowerPage::setMguhVisible(bool visible)
{
    mguhVisible_ = visible;
    eachChart([&](PowerChartsWidget* charts) { charts->setMguhVisible(visible); });
}

void PowerPage::setPlaybackMode(bool on, float currentTime)
{
    if (charts_) charts_->setPlaybackMode(on);
    if (on) setCurrentTime(currentTime);
}

void PowerPage::setCurrentTime(float t)
{
    if (charts_) charts_->setCurrentTime(t);
}

void PowerPage::setWindowSeconds(float secs)
{
    windowSeconds_ = secs;
    eachChart([&](PowerChartsWidget* charts) { charts->setWindowSeconds(secs); });
}

void PowerPage::setGraphSectionTable(int section, bool table)
{
    if (section >= 0 && section < int(std::size(sectionTable_))) sectionTable_[section] = table;
    // File B's half shows its own table beside A's.
    eachChart([&](PowerChartsWidget* charts) { charts->setSectionViewMode(section, table); });
}

void PowerPage::setSecondaryModel(SessionModel* model)
{
    if (!model) {
        chartsB_ = nullptr;
        chartHost_->setSecondary(nullptr);
        return;
    }
    if (chartsB_) return;
    chartsB_ = new PowerChartsWidget;
    chartsB_->setVerticalLayout(verticalLayout());
    chartsB_->setModel(model);
    chartsB_->setPlaybackMode(true);
    chartsB_->setWindowSeconds(windowSeconds_);
    if (harvestFormat_) chartsB_->applyHarvestScale(harvestFormat_);
    chartsB_->setMguhVisible(mguhVisible_);
    for (int section = 0; section < int(std::size(sectionTable_)); ++section)
        if (sectionTable_[section]) chartsB_->setSectionViewMode(section, true);
    chartHost_->setSecondary(chartsB_);
    applyLayout(loadLayout());
}

void PowerPage::setSecondaryTime(float t)
{
    if (chartsB_) chartsB_->setCurrentTime(t);
}
