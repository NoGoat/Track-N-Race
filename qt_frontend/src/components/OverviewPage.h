#pragma once

#include <QWidget>
#include <QHash>
#include <QSettings>
#include <QPointer>
#include <QVector>

#include <functional>
#include <optional>
#include <limits>

#include <tnrp/rows.h>

#include "OverviewLayout.h"
#include "../CompactSettings.h"

class QComboBox;
class QFrame;
class QLabel;
class QPushButton;
class QShowEvent;
class SessionModel;
class TelemetryChart;
class TyreCardsWidget;
class TyreChartsWidget;
class GraphTable;

// One Overview stat card filled with fixed text, built exactly as the page
// builds its own at `density`. First-time setup's Density previews use it.
QFrame* makeOverviewStatCardPreview(const QString& label, const QString& value,
                                    const QString& unit, const QString& sub,
                                    tnr::DensityMode density);

// Overview tab — key-driven stat cards, telemetry chart with mode bar and
// compare-lap selector, tyre cards/charts section, and the damage rows.
// Self-contained: owns its widgets, the data cache behind the cards, and the
// layout persistence. MainWindow calls the on*() methods synchronously from
// emitLiveData for every matching row (the cards refresh per packet, not on
// the coalesced dirty-flag tick), and forwards playback state via the setters.
class OverviewPage : public QWidget {
    Q_OBJECT

public:
    explicit OverviewPage(SessionModel* model, QWidget* parent = nullptr);

    // Direct per-row updates — these replaced the old telemetryUpdated /
    // statusUpdated / damageUpdated / lapUpdated MainWindow signals.
    void onTelemetry(const TelemetryRow& row);
    void onStatus(const StatusRow& row);
    void onDamage(const DamageRow& row);
    void onLap(const LapRow& row);
    // Drop the cached card values (playback open/close, session end) so the
    // cards return to Electron's no-data "-" state until telemetry resumes.
    void resetLiveData();
    void flushPending();

    // Refresh the per-corner tyre cards from the latest telemetry + damage rows
    // (nullptr = not yet seen).
    void updateTyreCards(const TelemetryRow* telemetry, const DamageRow* damage);

    // Re-label the stat-card titles from the i18n catalog. Called on format
    // change so the wing card flips DRS ↔ SLM with the active game year.
    void refreshTitles();

    // Playback plumbing — chart, tyre charts, compare/default buttons, lap combo.
    void setPlaybackMode(bool on, float currentTime = 0.0f);
    void setCurrentTime(float t);
    void setWindowSeconds(float secs);
    // Second file (Charts 1): the Speed + RPM + ERS chart and the tyre graphs
    // again, drawing file B's model beside file A's; null removes them.
    void setSecondaryModel(SessionModel* model);
    void setSecondaryTime(float t);
    // Cards 1: each stat and damage card gains file B's value a size smaller
    // under file A's; setSecondaryRows feeds B's newest rows.
    void setSecondaryCardsShown(bool on);
    void setSecondaryRows(const TelemetryRow* telemetry, const StatusRow* status,
                          const LapRow* lap, const DamageRow* damage);
    // Tyre tables 1: corners in the table view pair each row with file B's at
    // the same lap-synced moment (`bTimeForA`); null model: A alone.
    void setSecondaryTableSource(SessionModel* model, std::function<std::optional<float>(float)> bTimeForA);

    // Per-graph Chart/Table toggles (driven by the Settings "Graphs" tab via
    // MainWindow). The tyre strip shares the Tyres page's tyre-graph settings.
    void setTelemetryTable(bool table);              // Speed / RPM / ERS chart
    void setTyreGraphTable(int section, bool table); // tyre strip (surf/inner/brake/wear)
    void setCardTable(int corner, bool table);       // per-corner tyre card (FL/FR/RL/RR)

    // "Edit Layout" / Settings dialogs read/write through these (immediate-apply).
    OverviewLayout loadLayout();
    void applyAndSaveLayout(const OverviewLayout& layout);
    OverviewLayout::TyreView currentTyreView();
    void setTyreView(OverviewLayout::TyreView v);
    bool tyreGraphLifeMode() const { return settings_.value("ui/tyreWearMode", "life").toString() != "wear"; }
    void setTyreGraphLifeMode(bool life);

    // Per-section compact density (each rebuilds its row/cards in place). The
    // Settings dialog drives these independently via MainWindow.
    void setStatsCompact(bool on);
    void setDamageCompact(bool on);
    void setStatsDensity(tnr::DensityMode mode);
    void setDamageDensity(tnr::DensityMode mode);
    // Tyre cards have four density levels (see TyreCardsWidget::Level): 0 Full,
    // 1 Compact, 2 Ultra Compact 1, 3 Ultra Compact 2.
    void setTyresLevel(int level);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void refreshCards();   // recompute value + colour for every built card
    void refreshDamage();
    void layoutDamageCards(const OverviewLayout& layout);   // flow visible cards into 1–2 rows
    void refreshTelemetryTable();   // repopulate the Speed/RPM/ERS raw-values table(s)
    // One file's Speed/RPM/ERS table, up to `endTime` on that file's clock.
    static void fillTelemetryTable(GraphTable* table, SessionModel* model, float endTime);
    void buildStatCards();     // (re)populate the stats row with cards at the current density
    void buildDamageCards();   // (re)populate both damage rows at the current density
    void saveLayout(const OverviewLayout& layout);
    void applyLayout(const OverviewLayout& layout);

    // Value / sub / title QLabels keyed by card key (speed, rpm, …, drs, …).
    // A card is a { key, label } pair: the title comes from the i18n catalog,
    // the value from a per-key resolver over the latest data cache below.
    QHash<QString, QLabel*> cardValue_;
    QHash<QString, QLabel*> cardSub_;
    QHash<QString, QLabel*> cardTitle_;
    QHash<QString, QLabel*> cardUnit_;   // hidden while the value is missing, as Electron
    // Latest values the card resolvers read; updated per row by the on*()
    // methods, then refreshCards() recomputes every visible card.
    struct OvCache {
        static constexpr float missingFloat = std::numeric_limits<float>::quiet_NaN();
        static constexpr int missingInt = std::numeric_limits<int>::min();
        float speed = missingFloat; int rpm = missingInt; int gear = missingInt;
        float throttle = missingFloat; float brake = missingFloat;
        int drs = missingInt; int slm = missingInt; int engineTemp = missingInt;
        float ersPct = missingFloat; int ersMode = missingInt;
        int ersFault = missingInt; int drsFault = missingInt;
        float fuelKg = missingFloat; float fuelLaps = missingFloat;
        int tyreCompound = missingInt; int visualCompound = missingInt;
        int tyreAgeLaps = missingInt; int fuelMix = missingInt;
        int pos = missingInt; int lapNum = missingInt;
    } cache_;
    OvCache cacheB_;                         // file B's, while a second file is open
    std::optional<DamageRow> lastDamageB_;
    bool haveTelemetryB_ = false;
    bool secondaryCards_ = false;
    QHash<QString, QLabel*> cardValueB_;     // each stat card's file B line
    void refreshCardSet(const OvCache& cache, bool haveTelemetry, bool secondary);
    std::optional<DamageRow> lastDamage_;   // last damage row, replayed after a compact rebuild
    // Electron's "connected" state: a telemetry row has arrived since the last
    // reset. Until then every stat card reads "-" and damage cards read "—".
    bool haveTelemetry_ = false;
    bool cardsDirty_ = true;
    bool damageDirty_ = false;
    tnr::DensityMode statsDensity_ = tnr::DensityMode::Normal;
    tnr::DensityMode damageDensity_ = tnr::DensityMode::Normal;
    int  tyresLevel_    = 0;       // TyreCardsWidget::Level (0 Full … 3 Ultra Compact 2)

    TelemetryChart* chart_       = nullptr;
    TelemetryChart* chartB_      = nullptr;   // file B's, while a second file is open
    class SplitChartHost* chartHost_ = nullptr;
    GraphTable*     telemetryTable_ = nullptr;   // shares chart_'s grid cell (toggled)
    GraphTable*     telemetryTableB_ = nullptr;  // file B's, sharing chartB_'s cell
    QPointer<SessionModel> modelB_;              // file B's, while a second file is open
    float           currentTimeB_ = 0.0f;        // file B's playhead
    bool            telemetryTableMode_ = false;
    QPointer<SessionModel> model_;            // for the telemetry table's raw values
    float           windowS_     = 30.0f;     // chart window (toolbar default 30s)
    bool            playback_    = false;
    float           currentTime_ = 0.0f;
    QComboBox*      lapCombo_    = nullptr;   // compare-lap selector
    QPushButton*    compareBtn_  = nullptr;   // enabled only while a file is loaded
    QPushButton*    defaultBtn_  = nullptr;   // re-selected when a recording closes
    QWidget*        modeBar_     = nullptr;   // chart-mode row; hidden together with the chart
    QFrame*         statsFrame_  = nullptr;   // stats row container; hidden if all stat cards are hidden
    QFrame*         sep1_        = nullptr;   // separator below the stats row
    QFrame*         sep2_        = nullptr;   // separator above the damage rows
    QFrame*         dmgFrame_    = nullptr;   // damage rows container; hidden if both rows are hidden
    QFrame*         dmgRowA_     = nullptr;   // first damage row (all cards when 8 or fewer)
    QFrame*         dmgRowB_     = nullptr;   // second damage row (only when more than 8)
    QFrame*         dmgHdiv_     = nullptr;   // separator between the two damage rows
    // Tyre section
    QFrame*           tyreSep_    = nullptr;
    TyreCardsWidget*  tyreCards_  = nullptr;
    TyreChartsWidget* tyreCharts_ = nullptr;
    TyreChartsWidget* tyreChartsB_ = nullptr;
    // Each tyre graph's Chart / Table choice, so file B's half follows it.
    bool tyreGraphTable_[8] = {};
    class SplitChartHost* tyreChartHost_ = nullptr;
    QFrame*         statCardFrame_[OverviewLayout::StatCardCount] = {};
    // Separator preceding each stat card (index 0 has none). Tracked so a hidden
    // card's flanking separators can be hidden too — otherwise they stack into a
    // double line between the surrounding visible cards.
    QFrame*         statCardSep_[OverviewLayout::StatCardCount]   = {};
    // Damage cards, indexed by OverviewLayout::DmgCard. Separators are rebuilt
    // whenever the visible set reflows (see layoutDamageCards).
    QFrame*         dmgCardFrame_[OverviewLayout::DmgCardCount]   = {};
    QLabel*         dmgValue_[OverviewLayout::DmgCardCount]       = {};
    QLabel*         dmgUnit_[OverviewLayout::DmgCardCount]        = {};
    QLabel*         dmgStatus_[OverviewLayout::DmgCardCount]      = {};   // Spacious only
    QLabel*         dmgValueB_[OverviewLayout::DmgCardCount]      = {};   // file B's line
    QVector<QFrame*> dmgSeps_;

    QSettings settings_{ "TrackNRace", "NativeRecorder" };
};
