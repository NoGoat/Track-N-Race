#include "SessionPage.h"
#include "../CompactSettings.h"
#include "../Labels.h"
#include "CardColors.h"
#include "PageUiHelpers.h"
#include "ToastEvents.h"
#include "TrackMapWidget.h"
#include "../IconUtils.h"

#include <cstdint>
#include <limits>

#include <QApplication>
#include <QIcon>
#include <QPixmap>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLayout>
#include <QFrame>
#include <QLabel>
#include <QFont>
#include <QPalette>
#include <QSizePolicy>
#include <QListWidget>
#include <QListWidgetItem>
#include <QRegularExpression>
#include <QStringList>
#include <QFontMetrics>
#include <QPainter>
#include <QMetaType>
#include <QVariant>

#include <algorithm>
#include <optional>
#include <vector>
#include <utility>

namespace {

// Remove and delete every item in a layout so the stat-card row can be rebuilt in
// place when compact mode toggles at runtime.
void clearLayout(QLayout* lay) {
    if (!lay) return;
    while (QLayoutItem* item = lay->takeAt(0)) {
        if (QWidget* w = item->widget()) delete w;
        delete item;
    }
}

void setLabelText(QLabel* label, const QString& text) {
    if (label && label->text() != text) label->setText(text);
}

void setLabelStyle(QLabel* label, const QString& style) {
    if (label && label->styleSheet() != style) label->setStyleSheet(style);
}

// ── Marshal zones strip widget ────────────────────────────────────────────

class MarshalStripWidget : public QWidget {
public:
    std::vector<std::pair<float, int>> zones;

    explicit MarshalStripWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedHeight(4);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const int w = width(), h = height();

        if (zones.empty()) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, 18));
            p.drawRoundedRect(0, 0, w, h, h / 2.0, h / 2.0);
            return;
        }

        // The first zone's raw zone_start is often > 0, which with absolute
        // positioning leaves a gap on the left. Normalise [firstStart, 1.0] → the
        // full width so the bar fills edge-to-edge (the first zone anchored left,
        // the last extending to the right), like the Electron MarshalStrip.
        const float base = zones.front().first;
        const float span = std::max(1.0f - base, 1e-4f);
        const int gap = 2;
        p.setPen(Qt::NoPen);
        for (size_t i = 0; i < zones.size(); ++i) {
            float start = (zones[i].first - base) / span;
            float end   = ((i + 1 < zones.size() ? zones[i + 1].first : 1.0f) - base) / span;
            int x0 = (int)(start * w);
            int x1 = (int)(end   * w);
            if (x1 <= x0) x1 = x0 + 1;

            if (i + 1 < zones.size() && x1 - x0 > gap) {
                x1 -= gap;
            }

            QColor c;
            switch (zones[i].second) {
                case 1:  c = QColor("#00c853"); break; // green
                case 2:  c = QColor("#2196f3"); break; // blue
                case 3:  c = QColor("#fdd835"); break; // yellow
                case 4:  c = QColor("#e53935"); break; // red
                default: c = QColor(255, 255, 255, 18); break;
            }
            p.setBrush(c);
            p.drawRoundedRect(x0, 0, x1 - x0, h, h / 2.0, h / 2.0);
        }
    }
};

// ── Lookup tables ─────────────────────────────────────────────────────────

const char* weatherLabel(int w) {
    static const char* l[] = { "Clear", "Light Cloud", "Overcast", "Light Rain", "Heavy Rain", "Storm" };
    if (w >= 0 && w < 6) return l[w];
    return "—";
}

// Bundled Breeze icon name + tint (dark / light theme) per F1 weather code
// (0..5), matching the Electron weather panel's icon + colour choices.
struct WeatherVis { const char* icon; const char* dark; const char* light; };
const WeatherVis kWeatherVis[] = {
    { "weather-clear-symbolic",             "#fde047", "#ca8a04" },  // 0 Clear
    { "weather-clouds-symbolic",            "#fb923c", "#c2410c" },  // 1 Light Cloud
    { "weather-overcast-symbolic",          "#94a3b8", "#475569" },  // 2 Overcast
    { "weather-showers-scattered-symbolic", "#7dd3fc", "#0284c7" },  // 3 Light Rain
    { "weather-showers-symbolic",           "#2563eb", "#1d4ed8" },  // 4 Heavy Rain
    { "weather-storm-symbolic",             "#c084fc", "#7c3aed" },  // 5 Storm
};

// Sets a tinted Breeze weather icon on `lbl` for weather code `w` at `px` logical
// px, device-pixel-ratio aware for crisp HiDPI output. Clears the label if the
// icon can't be resolved (e.g. Breeze not bundled), so text-only builds degrade.
void applyWeatherIcon(QLabel* lbl, int w, int px) {
    if (!lbl) return;
    if (w < 0 || w > 5) w = 2;
    const WeatherVis& v = kWeatherVis[w];
    const bool dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
    const QString cacheKey = QStringLiteral("%1:%2:%3")
        .arg(w).arg(px).arg(dark ? 1 : 0);
    if (lbl->property("tnrWeatherIcon").toString() == cacheKey) return;
    lbl->setProperty("tnrWeatherIcon", cacheKey);
    QIcon ic = breezeIcon(v.icon, QColor(dark ? v.dark : v.light));
    QPixmap pm = ic.isNull() ? QPixmap() : ic.pixmap(QSize(px, px), lbl->devicePixelRatioF());
    if (pm.isNull()) lbl->clear();
    else             lbl->setPixmap(pm);
}

// The theme-aware tint used for weather code `w` — the same colour applyWeatherIcon
// gives the icon, reused to colour the weather-name text in the compact strip.
QColor weatherColor(int w) {
    if (w < 0 || w > 5) w = 2;
    const WeatherVis& v = kWeatherVis[w];
    const bool dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
    return QColor(dark ? v.dark : v.light);
}

QString enumLabel(const QString& group, int id) {
    const QString key = group + QChar('.') + QString::number(id);
    const QString label = tnr::L(key);
    return label == key ? QString() : label;
}

// Electron's driverName(): the surname in capitals, else "Car N".
QString eventDriverName(const tnrp::ParticipantsRow* participants, int carIdx) {
    if (participants) {
        for (const tnrp::Driver& d : participants->drivers) {
            if (d.idx != carIdx) continue;
            const QStringList parts = QString::fromStdString(d.name).trimmed()
                .split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            if (!parts.isEmpty()) return parts.last().toUpper();
            break;
        }
    }
    return QStringLiteral("Car %1").arg(carIdx);
}

// Electron's formatEvent() (SessionPanel.tsx): one label in the event colour,
// or nullopt for codes the list does not show (FLBK, SPTP, unlabelled PENA, …).
struct FormattedEvent { QString label; QColor color; };
std::optional<FormattedEvent> formatEvent(const tnrp::RaceEventRow& ev,
                                          const tnrp::ParticipantsRow* participants) {
    const QString dash = QString::fromUtf8(" — ");
    const auto name = [&] { return eventDriverName(participants, ev.car_idx.value_or(0)); };
    const auto grey = [] { return tnr::themed("#a0a8b8", "#565B70"); };
    const std::string& code = ev.code;
    if (code == "FTLP") {
        const double s = ev.lap_time_s.value_or(0.0f);
        const int m = int(s / 60.0);
        const QString lap = QStringLiteral("%1:%2").arg(m).arg(s - m * 60.0, 6, 'f', 3, QChar('0'));
        return FormattedEvent{ QStringLiteral("Fastest Lap") + dash + name() + QStringLiteral("  ") + lap,
                               tnr::themed("#BF5FFF", "#7C3BA6") };
    }
    if (code == "DRSE") return FormattedEvent{ QStringLiteral("DRS Enabled"), tnr::themed("#37872D", "#137333") };
    if (code == "DRSD") return FormattedEvent{ QStringLiteral("DRS Disabled"), tnr::themed("#6e7177", "#565B70") };
    if (code == "RDFL") return FormattedEvent{ QStringLiteral("Red Flag"), QColor("#e10600") };
    if (code == "CHQF") return FormattedEvent{ QStringLiteral("Chequered Flag"), grey() };
    if (code == "LGOT") return FormattedEvent{ QStringLiteral("Lights Out"), tnr::themed("#37872D", "#137333") };
    if (code == "SSTA") return FormattedEvent{ QStringLiteral("Session Start"), tnr::themed("#5794F2", "#0B57D0") };
    if (code == "SEND") return FormattedEvent{ QStringLiteral("Session End"), tnr::themed("#5794F2", "#0B57D0") };
    if (code == "RTMT") return FormattedEvent{ QStringLiteral("Retired") + dash + name(), grey() };
    if (code == "RCWN") return FormattedEvent{ QStringLiteral("Race Winner") + dash + name(), tnr::themed("#FFD700", "#765900") };
    if (code == "DTSV") return FormattedEvent{ QStringLiteral("DT Served") + dash + name(), grey() };
    if (code == "SGSV") return FormattedEvent{ QStringLiteral("SG Served") + dash + name(), grey() };
    if (code == "SCAR") {
        const int type = ev.safety_car_type.value_or(0);
        const QString action = safetyCarActionLabel(type, ev.event_type.value_or(0));
        const QString label = safetyCarTypeLabel(type);
        return FormattedEvent{ action.isEmpty() ? label : label + dash + action,
                               tnr::themed("#ffd700", "#765900") };
    }
    if (code == "PENA") {
        const int pt = ev.penalty_type.value_or(0);
        const QString penalty = enumLabel(QStringLiteral("penalty"), pt);
        if (penalty.isEmpty()) return std::nullopt;
        const QColor color = pt == 5 ? tnr::themed("#ffd700", "#765900")
                           : (pt == 2 || pt == 4) ? tnr::themed("#c47d0e", "#A04300")
                           : tnr::themed("#e10600", "#C4162A");
        const QString time = (pt == 1 || pt == 4) && ev.penalty_time_s.value_or(0)
            ? QStringLiteral(" %1s").arg(*ev.penalty_time_s) : QString();
        const QString infringement = ev.infringement_type
            ? enumLabel(QStringLiteral("infringe"), *ev.infringement_type) : QString();
        return FormattedEvent{ penalty + time + dash + name()
                                   + (infringement.isEmpty() ? QString() : dash + infringement),
                               color };
    }
    return std::nullopt;
}

} // namespace

// ── Color helpers ─────────────────────────────────────────────────────────

// Track/air temp colours come from the shared library spec (session.trackTemp /
// session.airTemp) via tnr::cardColor — see updateSession.

// ── Session page builder ──────────────────────────────────────────────────

SessionPage::SessionPage(QWidget* parent)
    : QWidget(parent)
{
    const auto cardsDensity = tnr::densityFromValue(settings_.value(
        tnr::compactKey(tnr::CompactSection::SessionCards), "normal"));
    cardsCompact_ = cardsDensity == tnr::DensityMode::Compact;
    cardsSpacious_ = cardsDensity == tnr::DensityMode::Spacious;
    const QVariant weatherDensity = settings_.value(
        tnr::compactKey(tnr::CompactSection::SessionWeather), 0);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const bool legacyWeatherBool = weatherDensity.metaType().id() == QMetaType::Bool;
#else
    const bool legacyWeatherBool = weatherDensity.type() == QVariant::Bool;
#endif
    // Preserve the former boolean Compact appearance as the new Compact 2.
    weatherCompactLevel_ = legacyWeatherBool
        ? (weatherDensity.toBool() ? 2 : 0)
        : qBound(0, weatherDensity.toInt(), 4);
    const QVariant headerDensity = settings_.value(tnr::compactKey(tnr::CompactSection::SessionHeader), 0);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const bool legacyHeaderBool = headerDensity.metaType().id() == QMetaType::Bool;
#else
    const bool legacyHeaderBool = headerDensity.type() == QVariant::Bool;
#endif
    headerCompactLevel_ = legacyHeaderBool
        ? (headerDensity.toBool() ? 1 : 0)
        : qBound(0, headerDensity.toInt(), 3);
    const auto eventsDensity = tnr::densityFromValue(settings_.value(
        tnr::compactKey(tnr::CompactSection::SessionEvents), "normal"));
    eventsCompact_ = eventsDensity == tnr::DensityMode::Compact;
    eventsSpacious_ = eventsDensity == tnr::DensityMode::Spacious;
    const auto proximityDensity = tnr::densityFromValue(settings_.value(
        tnr::compactKey(tnr::CompactSection::SessionProximity), "normal"));
    proximityCompact_ = proximityDensity == tnr::DensityMode::Compact;
    proximitySpacious_ = proximityDensity == tnr::DensityMode::Spacious;

    QVBoxLayout* root = new QVBoxLayout(this);
    // No left/top padding here so the full-width separator lines reach the left edge
    // and the header's vertical separators reach the toolbar above; the left inset
    // is re-added to the inner text rows below instead.
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ── Header ───────────────────────────────────────────────────
    sp_header_ = new QWidget;
    QHBoxLayout* hh = new QHBoxLayout(sp_header_);
    hh->setContentsMargins(10, 0, 0, 0);   // left inset for the header text
    buildHeader();   // populates the header (rebuilt on compact toggle)

    root->addWidget(sp_header_);
    mapFsHide_.push_back(sp_header_);

    sp_headerSep_ = tnrui::hline();
    root->addWidget(sp_headerSep_);
    mapFsHide_.push_back(sp_headerSep_);

    // ── Stat cards ───────────────────────────────────────────────
    spStatsRow_ = new QWidget;
    QHBoxLayout* sh = new QHBoxLayout(spStatsRow_);
    sh->setContentsMargins(10, 0, 0, 0);   // left inset for the first stat card
    sh->setSpacing(0);
    buildSessionCards();   // populates spStatsRow_'s layout (rebuilt on compact toggle)

    root->addWidget(spStatsRow_);
    mapFsHide_.push_back(spStatsRow_);

    sp_statsSep_ = tnrui::hline();
    root->addWidget(sp_statsSep_);
    mapFsHide_.push_back(sp_statsSep_);

    // ── Content ──────────────────────────────────────────────────
    QWidget* content = new QWidget;
    QHBoxLayout* ch = new QHBoxLayout(content);
    ch->setContentsMargins(0, 0, 0, 0);
    ch->setSpacing(0);

    // ── Left area: map placeholder + weather strip at bottom ──────
    leftArea_ = new QWidget;
    QVBoxLayout* lv = new QVBoxLayout(leftArea_);
    lv->setContentsMargins(0, 0, 0, 0);
    lv->setSpacing(0);

    // Live track map fills the central area.
    trackMap_ = new TrackMapWidget;
    mapRow_ = new QWidget;
    auto* mapRowLayout = new QHBoxLayout(mapRow_);
    mapRowLayout->setContentsMargins(0, 0, 0, 0);
    mapRowLayout->setSpacing(0);
    mapRowLayout->addWidget(trackMap_, 1);
    lv->addWidget(mapRow_, 1);
    connect(trackMap_, &TrackMapWidget::fullscreenToggled, this,
            [this]{ setMapFullscreen(!mapFullscreen_); });
    // Enlarge/Restore Map button label follows the global toolbar-labels setting.
    trackMap_->setShowLabels(settings_.value("ui/toolbarShowLabels", false).toBool());
    // These settings change only through MainWindow's live setters. Applying
    // them once avoids four QSettings lookups on every positions frame.
    trackMap_->setLabelMode(static_cast<TrackMapWidget::LabelMode>(
        settings_.value("ui/trackMapLabelMode", 0).toInt()));
    trackMap_->setSectorColors(settings_.value("ui/trackMapSectorColors", false).toBool());
    trackMap_->setMapOpacity(settings_.value("ui/trackMapOpacity", 100).toInt() / 100.0);
    trackMap_->setIdleTimeout(settings_.value("ui/trackMapIdleTimeout", 10).toInt());
    trackMap_->setReduceAnimations(settings_.value("ui/reduceAnimations", false).toBool());

    // Weather strip pinned to bottom
    sp_weatherSep_ = tnrui::hline();
    lv->addWidget(sp_weatherSep_);
    mapFsHide_.push_back(sp_weatherSep_);

    sp_weatherStrip_ = new QWidget;
    mapFsHide_.push_back(sp_weatherStrip_);
    QHBoxLayout* wh = new QHBoxLayout(sp_weatherStrip_);
    // No outer padding: the inter-card vlines are children of this layout, so any
    // top/bottom margin here would inset them and leave a gap to the strip's
    // horizontal border. The padding lives on each card instead (see buildWeatherStrip).
    wh->setContentsMargins(0, 0, 0, 0);
    wh->setSpacing(0);
    buildWeatherStrip();   // populates the strip (rebuilt on compact toggle)

    lv->addWidget(sp_weatherStrip_);
    ch->addWidget(leftArea_, 1);

    // VLine between map and right panel
    midVLine_ = tnrui::vline();
    ch->addWidget(midVLine_);
    mapFsHide_.push_back(midVLine_);

    // ── Right panel: Proximity + Events ──────────────────────────
    rightPanel_ = new QWidget;
    rightPanel_->setFixedWidth(240);
    mapFsHide_.push_back(rightPanel_);
    QVBoxLayout* rv = new QVBoxLayout(rightPanel_);
    rv->setContentsMargins(0, 0, 0, 0);
    rv->setSpacing(6);

    // PROXIMITY
    if (proximityCompact_) {
        sp_proxHeader = new QLabel("PROXIMITY");
        QFont f; f.setPointSize(8); f.setBold(true); f.setLetterSpacing(QFont::AbsoluteSpacing, 1.0);
        sp_proxHeader->setFont(f);
        sp_proxHeader->setForegroundRole(QPalette::PlaceholderText);
        sp_proxHeader->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        sp_proxHeader->setFixedHeight(32);
        sp_proxHeader->setContentsMargins(14, 0, 14, 0);
    } else {
        sp_proxHeader = tnrui::makeSectionLabel("PROXIMITY",
            proximitySpacious_ ? 18 : 14, proximitySpacious_ ? 16 : 10);
        if (proximitySpacious_) {
            QFont f = sp_proxHeader->font(); f.setPointSize(10); sp_proxHeader->setFont(f);
        }
    }
    rv->addWidget(sp_proxHeader);

    for (int i = 0; i < 3; ++i) {
        QWidget* row = new QWidget;
        sp_proxRow[i] = row;
        if (proximityCompact_) row->setFixedHeight(32);
        else if (proximitySpacious_) row->setMinimumHeight(46);
        QHBoxLayout* ph = new QHBoxLayout(row);
        ph->setContentsMargins(proximitySpacious_ ? 18 : 14,
            proximityCompact_ ? 0 : proximitySpacious_ ? 8 : 4,
            proximitySpacious_ ? 18 : 14,
            proximityCompact_ ? 0 : proximitySpacious_ ? 8 : 4);
        ph->setSpacing(6);

        sp_proxPos[i] = new QLabel("—");
        QFont pf; pf.setPointSize(proximitySpacious_ ? 10 : 8); pf.setBold(true); sp_proxPos[i]->setFont(pf);
        sp_proxPos[i]->setFixedWidth(28);
        sp_proxPos[i]->setForegroundRole(QPalette::PlaceholderText);

        sp_proxName[i] = new QLabel("—");
        QFont nmf; nmf.setPointSize(proximityCompact_ ? 9 : proximitySpacious_ ? 12 : 10); nmf.setBold(true); sp_proxName[i]->setFont(nmf);

        sp_proxGap[i] = new QLabel("—");
        QFont gf; gf.setPointSize(proximitySpacious_ ? 10 : 8); sp_proxGap[i]->setFont(gf);
        sp_proxGap[i]->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        sp_proxGap[i]->setForegroundRole(QPalette::PlaceholderText);

        ph->addWidget(sp_proxPos[i]);
        ph->addWidget(sp_proxName[i], 1);
        ph->addWidget(sp_proxGap[i]);
        rv->addWidget(row);
    }

    sp_proxSep_ = tnrui::hline();
    rv->addWidget(sp_proxSep_);

    // EVENTS
    if (eventsCompact_) {
        sp_eventsHeader = new QLabel("EVENTS");
        QFont f; f.setPointSize(8); f.setBold(true); f.setLetterSpacing(QFont::AbsoluteSpacing, 1.0);
        sp_eventsHeader->setFont(f);
        sp_eventsHeader->setForegroundRole(QPalette::PlaceholderText);
        sp_eventsHeader->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        sp_eventsHeader->setFixedHeight(32);
        sp_eventsHeader->setContentsMargins(14, 0, 14, 0);
    } else {
        sp_eventsHeader = tnrui::makeSectionLabel("EVENTS", eventsSpacious_ ? 18 : 14,
                                                   eventsSpacious_ ? 12 : 0);
        if (eventsSpacious_) {
            QFont f = sp_eventsHeader->font(); f.setPointSize(10); sp_eventsHeader->setFont(f);
        }
    }
    rv->addWidget(sp_eventsHeader);
    sp_eventsList = new QListWidget;
    sp_eventsList->setSelectionMode(QAbstractItemView::NoSelection);
    sp_eventsList->setFocusPolicy(Qt::NoFocus);
    sp_eventsList->setAlternatingRowColors(false);
    sp_eventsList->setFrameShape(QFrame::NoFrame);
    sp_eventsList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sp_eventsList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    sp_eventsList->setSpacing(0);
    sp_eventsList->setUniformItemSizes(false);
    sp_eventsList->setStyleSheet(
        "QListWidget{background:transparent;}"
        "QListWidget::item{border-bottom:1px solid rgba(255,255,255,0.06);}");
    sp_eventsList->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    sp_eventsList->hide();   // until something is listed
    rv->addWidget(sp_eventsList, 1);
    sp_eventsEmpty = new QLabel(QStringLiteral("No events yet"));
    {
        QFont f; f.setPointSize(7);   // Electron: text-[10px], secondary
        sp_eventsEmpty->setFont(f);
    }
    sp_eventsEmpty->setForegroundRole(QPalette::PlaceholderText);
    sp_eventsEmpty->setAlignment(Qt::AlignCenter);
    sp_eventsEmpty->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    rv->addWidget(sp_eventsEmpty, 1);
    ch->addWidget(rightPanel_);
    root->addWidget(content, 1);

    applyLayout(loadLayout());
}

// ── Event log maintenance ─────────────────────────────────────────────────

void SessionPage::setEvents(const std::vector<tnrp::RaceEventRow>& events) {
    const auto sameEvent = [](const tnrp::RaceEventRow& x, const tnrp::RaceEventRow& y) {
        return x.code == y.code && x.session_time == y.session_time && x.car_idx == y.car_idx &&
               x.event_type == y.event_type && x.penalty_type == y.penalty_type;
    };
    const std::size_t old = eventLog_.size();
    const bool extends = events.size() >= old &&
        (old == 0 || sameEvent(eventLog_.back(), events[old - 1]));
    if (extends && events.size() == old) return;   // unchanged
    // Anything but an append (flashback truncation, a retirement replaced by its
    // reason, a backwards seek, the 1000-event cap) rebuilds the list.
    if (!extends) renderedEventCount_ = 0;
    eventLog_ = events;
}

void SessionPage::setRenderingActive(bool on) {
    if (trackMap_) trackMap_->setRenderingActive(on);
}

// Build (or rebuild in place) the top header: GP block, ZONES + marshal strip +
// legend, and the session clock. Compact mode drops the circuit name, folds the
// zones label, strip and legend onto a single row, and shrinks the clock. The full
// layout stacks the label+legend over the strip and shows the circuit name.
void SessionPage::buildHeader() {
    QHBoxLayout* hh = qobject_cast<QHBoxLayout*>(sp_header_->layout());
    clearLayout(hh);
    sp_gpBlock_ = nullptr;
    sp_zoneBlock_ = nullptr;
    sp_tmBlock_ = nullptr;
    sp_headerDiv1_ = nullptr;
    sp_headerDiv2_ = nullptr;
    const bool spacious = headerCompactLevel_ == 3;
    const bool compact = headerCompactLevel_ > 0 && !spacious;
    const bool compact2 = headerCompactLevel_ == 2;
    sp_header_->setFixedHeight(compact ? 32 : spacious ? 78 : 58);
    hh->setSpacing(compact ? 12 : spacious ? 22 : 16);

    // GP block — name always; the circuit name only in the full layout.
    QWidget* gpBlock = new QWidget;
    sp_gpBlock_ = gpBlock;
    QVBoxLayout* gpv = new QVBoxLayout(gpBlock);
    gpv->setContentsMargins(0, 0, 0, 0);
    gpv->setSpacing(3);
    gpv->setAlignment(Qt::AlignVCenter);
    sp_gpName = new QLabel("—");
    QFont gnf; gnf.setPointSize(compact ? 11 : spacious ? 17 : 13); gnf.setBold(true);
    sp_gpName->setFont(gnf);
    gpv->addWidget(sp_gpName);
    if (compact) {
        sp_circuitName = nullptr;   // dropped in compact; updateSession guards on it
    } else {
        sp_circuitName = new QLabel("—");
        QFont cnf; cnf.setPointSize(spacious ? 11 : 9);
        sp_circuitName->setFont(cnf);
        sp_circuitName->setForegroundRole(QPalette::PlaceholderText);
        gpv->addWidget(sp_circuitName);
    }
    hh->addWidget(gpBlock);

    sp_headerDiv1_ = tnrui::vline();
    hh->addWidget(sp_headerDiv1_);   // Heading | Marshal Strip

    // Shared pieces: the ZONES label and the marshal strip.
    QLabel* zonesLbl = new QLabel("ZONES");
    QFont zlf; zlf.setPointSize(7); zlf.setBold(true);
    zonesLbl->setFont(zlf);
    zonesLbl->setForegroundRole(QPalette::PlaceholderText);

    auto* strip = new MarshalStripWidget;
    sp_marshalStrip = strip;

    if (compact) {
        // One line: ZONES · [marshal strip] (or just [marshal strip] stretching full width in Compact 2).
        QWidget* zoneRow = new QWidget;
        sp_zoneBlock_ = zoneRow;
        QHBoxLayout* zl = new QHBoxLayout(zoneRow);
        zl->setContentsMargins(0, 0, 0, 0);
        zl->setSpacing(12);
        zl->setAlignment(Qt::AlignVCenter);
        if (!compact2) {
            zl->addWidget(zonesLbl);
        }
        zl->addWidget(strip, 1);   // strip stretches to fill the rest of the row
        hh->addWidget(zoneRow, 1);
    } else {
        // ZONES on top row, the marshal strip below it.
        QWidget* zoneWrap = new QWidget;
        sp_zoneBlock_ = zoneWrap;
        QVBoxLayout* zv = new QVBoxLayout(zoneWrap);
        zv->setContentsMargins(16, 6, 16, 6);
        zv->setSpacing(8);
        zv->setAlignment(Qt::AlignVCenter);

        QWidget* headerWrap = new QWidget;
        QHBoxLayout* headerL = new QHBoxLayout(headerWrap);
        headerL->setContentsMargins(0, 0, 0, 0);
        headerL->addWidget(zonesLbl);

        zv->addWidget(headerWrap);
        zv->addWidget(strip);
        hh->addWidget(zoneWrap, 1);
    }

    sp_headerDiv2_ = tnrui::vline();
    hh->addWidget(sp_headerDiv2_);   // Marshal Strip | Timer

    // Clock — no session-type sub-line, so it centres on its own.
    QWidget* tmBlock = new QWidget;
    sp_tmBlock_ = tmBlock;
    QVBoxLayout* tmv = new QVBoxLayout(tmBlock);
    tmv->setContentsMargins(0, 0, 16, 0);   // right padding so the timer isn't flush to the edge
    tmv->setSpacing(0);
    tmv->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    sp_timeLeft = new QLabel("—:——");
    QFont tlf; tlf.setPointSize(compact ? 15 : spacious ? 28 : 22); tlf.setBold(true);
    sp_timeLeft->setFont(tlf);
    sp_timeLeft->setAlignment(Qt::AlignRight);
    tmv->addWidget(sp_timeLeft);
    hh->addWidget(tmBlock);

    applyLayout(layout_);
}

// Build (or rebuild in place) the key-driven stat cards into spStatsRow_. Called
// from the ctor and again on a compact-mode toggle: it clears the row and the
// value map first so the new cards fully replace the old ones. Compact collapses
// each card to one line — label left, value (with its embedded units) centred.
void SessionPage::buildSessionCards() {
    QHBoxLayout* sh = qobject_cast<QHBoxLayout*>(spStatsRow_->layout());
    clearLayout(sh);
    spCardValue_.clear();
    spCardValueB_.clear();
    spCardUnit_.clear();
    for (int i = 0; i < SessionLayout::StatCardCount; ++i) sp_statCardFrames_[i] = nullptr;
    for (int i = 0; i < SessionLayout::StatCardCount - 1; ++i) sp_statCardDivs_[i] = nullptr;
    spStatsRow_->setFixedHeight((cardsCompact_ ? 34 : cardsSpacious_ ? 100 : 68) +
                                (secondary_ ? (cardsCompact_ ? 16 : 18) : 0));
    // Compact cards carry their own 12px left margin, so the row's extra left inset
    // would over-indent the first card ("TOTAL LAPS") relative to the rest — drop it
    // in compact mode; the full two-line layout keeps its original inset.
    sh->setContentsMargins(cardsCompact_ ? 0 : cardsSpacious_ ? 14 : 10, 0, 0, 0);

    const bool compact = cardsCompact_;
    // Key-driven cards: registered into spCardValue_ by key. Unconditional colours
    // come from the shared library spec at build; conditional ones (temps) are
    // applied per-update in updateSession. `out` is kept as a convenience alias
    // for this page's bespoke per-card value formatting.
    // Electron's session cards: a unit (Pit Speed's km/h) sits under the value
    // in Normal and inline otherwise; Spacious adds a descriptive sub-line.
    static const QHash<QString, QString> kSubText = {
        { "totalLaps", "Total distance" }, { "remaining", "Laps to flag" },
        { "pitSpeed", "Pitlane limit" },   { "pitWindow", "Optimal window" },
        { "rejoin", "Projected pos" },     { "trackTemp", "Tarmac surface" },
        { "airTemp", "Ambient air" },      { "trackLen", "Lap distance" },
        { "timeOfDay", "Circuit local" },
    };
    auto makeStatCard = [&](const QString& key, const QString& cap, QLabel*& out,
                            const QString& colorSpec = "") -> QWidget* {
        const QString unit = key == QLatin1String("pitSpeed") ? QStringLiteral("km/h") : QString();
        QLabel* unitLbl = nullptr;
        if (!unit.isEmpty()) {
            unitLbl = new QLabel(unit);
            QFont uf; uf.setPointSize(cardsSpacious_ ? 9 : 7); unitLbl->setFont(uf);
            unitLbl->setForegroundRole(QPalette::PlaceholderText);
            unitLbl->hide();   // shown once there is a value
            spCardUnit_[key] = unitLbl;
        }
        QWidget* card = new QWidget;
        QLabel* capLbl = new QLabel(cap);
        QFont capf; capf.setPointSize(compact ? 8 : cardsSpacious_ ? 10 : 7); capLbl->setFont(capf);
        capLbl->setForegroundRole(QPalette::PlaceholderText);
        out = new QLabel("—");
        QFont valf; valf.setPointSize(compact ? 13 : cardsSpacious_ ? 22 : 16); valf.setBold(true); out->setFont(valf);
        if (!colorSpec.isEmpty()) {
            const QColor c = tnr::cardColor(colorSpec.toStdString());
            if (c.isValid()) out->setStyleSheet("color:" + c.name() + ";");
        }
        spCardValue_[key] = out;
        // Second file (Session 1): file B's value a size smaller under A's.
        QLabel* outB = nullptr;
        if (secondary_) {
            outB = new QLabel("—");
            QFont bf; bf.setPointSize(compact ? 8 : cardsSpacious_ ? 13 : 9); bf.setBold(true);
            outB->setFont(bf);
            spCardValueB_[key] = outB;
        }
        if (compact) {
            // Two-value card: label left, value (+ unit) pinned right.
            QHBoxLayout* cl = new QHBoxLayout(card);
            cl->setContentsMargins(8, 3, 8, 3);
            cl->setSpacing(4);
            cl->addWidget(capLbl);
            cl->addStretch();
            QHBoxLayout* valueRow = new QHBoxLayout;
            valueRow->setContentsMargins(0, 0, 0, 0);
            valueRow->setSpacing(4);
            valueRow->addWidget(out);
            if (unitLbl) valueRow->addWidget(unitLbl, 0, Qt::AlignBottom);
            if (outB) {
                // File B's value stacked under file A's.
                QVBoxLayout* stack = new QVBoxLayout;
                stack->setContentsMargins(0, 0, 0, 0);
                stack->setSpacing(0);
                stack->addLayout(valueRow);
                stack->addWidget(outB, 0, Qt::AlignRight);
                cl->addLayout(stack);
            } else {
                cl->addLayout(valueRow);
            }
        } else {
            QVBoxLayout* v = new QVBoxLayout(card);
            v->setContentsMargins(12, 6, 12, 6);
            v->setSpacing(2);
            v->addWidget(capLbl);
            if (cardsSpacious_) {
                QHBoxLayout* valueRow = new QHBoxLayout;
                valueRow->setContentsMargins(0, 0, 0, 0);
                valueRow->setSpacing(4);
                valueRow->addWidget(out);
                if (unitLbl) valueRow->addWidget(unitLbl, 0, Qt::AlignBottom);
                valueRow->addStretch();
                v->addLayout(valueRow);
                QLabel* sub = new QLabel(kSubText.value(key));
                QFont sf; sf.setPointSize(8); sub->setFont(sf);
                sub->setForegroundRole(QPalette::PlaceholderText);
                v->addWidget(sub);
            } else {
                v->addWidget(out);
                if (unitLbl) v->addWidget(unitLbl);
            }
            if (outB) v->addWidget(outB);
            v->addStretch();
        }
        return card;
    };

    auto addCard = [&](int idx, const QString& key, const QString& cap, QLabel*& out, const QString& colorSpec = "") {
        if (idx > 0) {
            sp_statCardDivs_[idx - 1] = tnrui::vline();
            sh->addWidget(sp_statCardDivs_[idx - 1]);
        }
        sp_statCardFrames_[idx] = makeStatCard(key, cap, out, colorSpec);
        sh->addWidget(sp_statCardFrames_[idx], 1);
    };

    addCard(0, "totalLaps", "TOTAL LAPS", sp_statTotalLaps);
    addCard(1, "remaining", "REMAINING",  sp_statRemain);
    addCard(2, "pitSpeed",  "PIT SPEED",  sp_statPitSpeed, "session.pitSpeed");
    addCard(3, "pitWindow", "PIT WINDOW", sp_statPitWin,   "session.pitWindow");
    addCard(4, "rejoin",    "REJOIN",     sp_statRejoin,   "session.rejoin");
    addCard(5, "trackTemp", "TRACK TEMP", sp_trackTemp);
    addCard(6, "airTemp",   "AIR TEMP",   sp_airTemp);
    addCard(7, "trackLen",  compact ? "LENGTH" : "TRACK LENGTH", sp_trackLen);
    addCard(8, "timeOfDay", compact ? "TIME" : "TIME OF DAY", sp_timeOfDay);

    applyLayout(layout_);
}

// Build (or rebuild in place) the bottom weather strip: a NOW card plus five
// forecast cards. Compact 1 uses a medium-height horizontal row with a smaller
// icon. Compact 2 is the original short icon-free row: time (left) · weather name
// in the icon's colour (centre) · rain % (right). Compact 3 is the single-line layout:
// icon + weather (left) · time + rain % (right).
// The leaf labels are recreated, so updateSession repaints them (and tints compact weather names).
void SessionPage::buildWeatherStrip() {
    QHBoxLayout* wh = qobject_cast<QHBoxLayout*>(sp_weatherStrip_->layout());
    clearLayout(wh);
    // Icons are dropped in Compact 2 — null the members so updateSession skips
    // them and they aren't left dangling after clearLayout freed the old labels.
    sp_weatherNowIcon = nullptr;
    sp_weatherNowAccuracy = nullptr;
    for (int i = 0; i < 5; ++i) sp_fcIcon[i] = nullptr;

    const bool spacious = weatherCompactLevel_ == 4;
    const bool compact = weatherCompactLevel_ > 0 && !spacious;
    const bool compact2 = weatherCompactLevel_ == 2;
    const bool compact3 = weatherCompactLevel_ == 3;
    sp_weatherStrip_->setFixedHeight(compact2 || compact3 ? 32 : compact ? 58 : spacious ? 118 : 92);
    const int padX   = compact ? 8 : spacious ? 16 : 12;
    const int padY   = (compact2 || compact3) ? 3 : compact ? 6 : spacious ? 16 : 12;
    const int gap    = compact ? 7 : spacious ? 14 : 10;
    const int iconSz = compact3 ? 18 : compact ? 30 : spacious ? 54 : 44;

    // NOW card — current reading, so no forecast rain %.
    QWidget* nowCard = new QWidget;
    QHBoxLayout* nh = new QHBoxLayout(nowCard);
    nh->setContentsMargins(padX, padY, padX, padY);
    nh->setSpacing(compact3 ? 6 : gap);

    QLabel* nowCap = new QLabel("NOW");
    QFont nowCapF; nowCapF.setPointSize(7); nowCapF.setBold(true);
    nowCap->setFont(nowCapF);
    nowCap->setForegroundRole(QPalette::PlaceholderText);

    sp_weatherNow = new QLabel("—");
    QFont wnf; wnf.setPointSize(compact && !compact2 ? 10 : 9); wnf.setBold(true);
    sp_weatherNow->setFont(wnf);

    if (compact2) {
        // Single row: caption (left) · status (centre). No icon, no percentage.
        nh->addWidget(nowCap);
        nh->addStretch();
        nh->addWidget(sp_weatherNow);
        nh->addStretch();
    } else if (compact3) {
        // Single row: icon + weather (left) · NOW (right).
        sp_weatherNowIcon = new QLabel;
        sp_weatherNowIcon->setFixedSize(iconSz, iconSz);
        sp_weatherNowIcon->setAlignment(Qt::AlignCenter);

        nh->addWidget(sp_weatherNowIcon);
        nh->addWidget(sp_weatherNow);
        nh->addStretch();
        nh->addWidget(nowCap);
    } else {
        sp_weatherNowIcon = new QLabel;
        sp_weatherNowIcon->setFixedSize(iconSz, iconSz);
        sp_weatherNowIcon->setAlignment(Qt::AlignCenter);

        if (compact) {
            nh->addWidget(nowCap);
            nh->addStretch();
            nh->addWidget(sp_weatherNowIcon);
            nh->addWidget(sp_weatherNow);
            nh->addStretch();
        } else {
            // Electron: forecast accuracy as a third line — "Exact" when
            // forecast_accuracy == 0, else "Approx" (semibold in Spacious).
            sp_weatherNowAccuracy = new QLabel("—");
            QFont naf; naf.setPointSize(spacious ? 8 : 7);
            if (spacious) naf.setWeight(QFont::DemiBold);
            sp_weatherNowAccuracy->setFont(naf);
            sp_weatherNowAccuracy->setForegroundRole(QPalette::PlaceholderText);

            QWidget* nowInfo = new QWidget;
            QVBoxLayout* niv = new QVBoxLayout(nowInfo);
            niv->setContentsMargins(0, 0, 0, 0);
            niv->setSpacing(1);
            niv->addStretch();
            niv->addWidget(nowCap);
            niv->addWidget(sp_weatherNow);
            niv->addWidget(sp_weatherNowAccuracy);
            niv->addStretch();

            nh->addStretch();
            nh->addWidget(sp_weatherNowIcon);
            nh->addWidget(nowInfo);
            nh->addStretch();
        }
    }
    wh->addWidget(nowCard, 1);
    wh->addWidget(tnrui::vline());

    for (int i = 0; i < 5; ++i) {
        if (i > 0) wh->addWidget(tnrui::vline());   // separator between forecast cards

        QWidget* fcCard = new QWidget;
        QHBoxLayout* fh = new QHBoxLayout(fcCard);
        fh->setContentsMargins(padX, padY, padX, padY);
        fh->setSpacing(compact3 ? 6 : gap);

        sp_fcTime[i] = new QLabel("");
        QFont ftf; ftf.setPointSize(compact && !compact2 && !compact3 ? 9 : 7);
        sp_fcTime[i]->setFont(ftf);
        sp_fcTime[i]->setForegroundRole(QPalette::PlaceholderText);

        sp_fcWeather[i] = new QLabel("");
        QFont fwf; fwf.setPointSize(compact && !compact2 && !compact3 ? 10 : 9); fwf.setBold(true);
        sp_fcWeather[i]->setFont(fwf);

        sp_fcRain[i] = new QLabel("");
        QFont frf; frf.setPointSize(compact && !compact2 && !compact3 ? 9 : 8);
        if (compact3) frf.setBold(true);
        sp_fcRain[i]->setFont(frf);

        if (compact2) {
            // Single row: time (left) · weather in icon colour (centre) · rain % (right).
            fh->addWidget(sp_fcTime[i]);
            fh->addStretch();
            fh->addWidget(sp_fcWeather[i]);
            fh->addStretch();
            fh->addWidget(sp_fcRain[i]);
        } else if (compact3) {
            // Single row: icon + weather (left) · time + rain % (right).
            sp_fcIcon[i] = new QLabel;
            sp_fcIcon[i]->setFixedSize(iconSz, iconSz);
            sp_fcIcon[i]->setAlignment(Qt::AlignCenter);

            fh->addWidget(sp_fcIcon[i]);
            fh->addWidget(sp_fcWeather[i]);
            fh->addStretch();
            fh->addWidget(sp_fcTime[i]);
            fh->addWidget(sp_fcRain[i]);
        } else {
            sp_fcIcon[i] = new QLabel;
            sp_fcIcon[i]->setFixedSize(iconSz, iconSz);
            sp_fcIcon[i]->setAlignment(Qt::AlignCenter);

            if (compact) {
                fh->addWidget(sp_fcTime[i]);
                fh->addStretch();
                fh->addWidget(sp_fcIcon[i]);
                fh->addWidget(sp_fcWeather[i]);
                fh->addStretch();
                fh->addWidget(sp_fcRain[i]);
            } else {
                // Three stacked rows — time offset, weather name, rain %.
                QWidget* info = new QWidget;
                QVBoxLayout* iv = new QVBoxLayout(info);
                iv->setContentsMargins(0, 0, 0, 0);
                iv->setSpacing(1);
                iv->addStretch();
                iv->addWidget(sp_fcTime[i]);
                iv->addWidget(sp_fcWeather[i]);
                iv->addWidget(sp_fcRain[i]);
                iv->addStretch();

                fh->addStretch();
                fh->addWidget(sp_fcIcon[i]);
                fh->addWidget(info);
                fh->addStretch();
            }
        }
        wh->addWidget(fcCard, 1);
    }
}

// Live per-section compact toggles. Each rebuilds only its part; MainWindow re-feeds
// the latest session row so the fresh labels repaint (see MainWindow::setCompactSection).
void SessionPage::setCardsCompact(bool on) {
    setCardsDensity(on ? tnr::DensityMode::Compact : tnr::DensityMode::Normal);
}
void SessionPage::setCardsDensity(tnr::DensityMode mode) {
    const bool compact = mode == tnr::DensityMode::Compact;
    const bool spacious = mode == tnr::DensityMode::Spacious;
    if (cardsCompact_ == compact && cardsSpacious_ == spacious) return;
    cardsCompact_ = compact; cardsSpacious_ = spacious;
    buildSessionCards();
}

void SessionPage::setWeatherCompactLevel(int level) {
    level = qBound(0, level, 4);
    if (weatherCompactLevel_ == level) return;
    weatherCompactLevel_ = level;
    buildWeatherStrip();
}

void SessionPage::setHeaderCompactLevel(int level) {
    level = qBound(0, level, 3);
    if (headerCompactLevel_ == level) return;
    headerCompactLevel_ = level;
    buildHeader();
}

void SessionPage::setEventsCompact(bool on) {
    setEventsDensity(on ? tnr::DensityMode::Compact : tnr::DensityMode::Normal);
}
void SessionPage::setEventsDensity(tnr::DensityMode mode) {
    const bool on = mode == tnr::DensityMode::Compact;
    const bool spacious = mode == tnr::DensityMode::Spacious;
    if (eventsCompact_ == on && eventsSpacious_ == spacious) return;
    eventsCompact_ = on; eventsSpacious_ = spacious;
    if (sp_eventsHeader) {
        QFont f = sp_eventsHeader->font();
        f.setPointSize(on ? 8 : spacious ? 10 : 9);
        sp_eventsHeader->setFont(f);
        if (on) {
            sp_eventsHeader->setFixedHeight(32);
            sp_eventsHeader->setContentsMargins(14, 0, 14, 0);
            sp_eventsHeader->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        } else {
            sp_eventsHeader->setMinimumHeight(0);
            sp_eventsHeader->setMaximumHeight(QWIDGETSIZE_MAX);
            sp_eventsHeader->setContentsMargins(spacious ? 18 : 14, spacious ? 12 : 0,
                                                spacious ? 18 : 14, 0);
            sp_eventsHeader->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        }
    }
    // Existing rows use a different widget structure at each density. Rebuild
    // them once on the next event refresh, then return to incremental inserts.
    renderedEventCount_ = 0;
}

void SessionPage::setProximityCompact(bool on) {
    setProximityDensity(on ? tnr::DensityMode::Compact : tnr::DensityMode::Normal);
}
void SessionPage::setProximityDensity(tnr::DensityMode mode) {
    const bool on = mode == tnr::DensityMode::Compact;
    const bool spacious = mode == tnr::DensityMode::Spacious;
    if (proximityCompact_ == on && proximitySpacious_ == spacious) return;
    proximityCompact_ = on; proximitySpacious_ = spacious;
    if (sp_proxHeader) {
        QFont f = sp_proxHeader->font();
        f.setPointSize(on ? 8 : spacious ? 10 : 9);
        sp_proxHeader->setFont(f);
        if (on) {
            sp_proxHeader->setFixedHeight(32);
            sp_proxHeader->setContentsMargins(14, 0, 14, 0);
            sp_proxHeader->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        } else {
            sp_proxHeader->setMinimumHeight(0);
            sp_proxHeader->setMaximumHeight(QWIDGETSIZE_MAX);
            sp_proxHeader->setContentsMargins(spacious ? 18 : 14, spacious ? 16 : 10,
                                              spacious ? 18 : 14, 0);
            sp_proxHeader->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (sp_proxRow[i]) {
            if (on) {
                sp_proxRow[i]->setFixedHeight(32);
                if (auto* ph = sp_proxRow[i]->layout()) ph->setContentsMargins(14, 0, 14, 0);
            } else {
                sp_proxRow[i]->setMinimumHeight(0);
                sp_proxRow[i]->setMaximumHeight(QWIDGETSIZE_MAX);
                if (spacious) sp_proxRow[i]->setMinimumHeight(46);
                if (auto* ph = sp_proxRow[i]->layout())
                    ph->setContentsMargins(spacious ? 18 : 14, spacious ? 8 : 4,
                                           spacious ? 18 : 14, spacious ? 8 : 4);
            }
        }
        if (sp_proxPos[i]) {
            QFont pf = sp_proxPos[i]->font(); pf.setPointSize(spacious ? 10 : 8); sp_proxPos[i]->setFont(pf);
        }
        if (sp_proxName[i]) {
            QFont nmf = sp_proxName[i]->font(); nmf.setPointSize(on ? 9 : spacious ? 12 : 10); sp_proxName[i]->setFont(nmf);
        }
        if (sp_proxGap[i]) {
            QFont gf = sp_proxGap[i]->font(); gf.setPointSize(spacious ? 10 : 8); sp_proxGap[i]->setFont(gf);
        }
    }
}

// ── Session page updater ──────────────────────────────────────────────────

void SessionPage::updateSession(const tnrp::SessionRow* session, const TimingRow* timing) {
    if (!sp_gpName || !session) return;

    int trackId   = session->track_id;
    int timeLeft  = session->session_time_left;
    int totalLaps = session->total_laps;
    int pitSpeed  = session->pit_speed_limit;
    int idealLap  = session->pit_stop_window_ideal_lap;
    int latestLap = session->pit_stop_window_latest_lap;
    int rejoin    = session->pit_stop_rejoin_position;
    int weather   = session->weather;
    int trackTemp = session->track_temp;
    int airTemp   = session->air_temp;
    int trackLenM = session->track_length_m;
    uint32_t todS = (uint32_t)session->time_of_day;

    // The bundled map JSON is the default source for both display names. The
    // library catalog contains only per-format overrides for names that change
    // between game years (track.<id>.track_name / circuit_name).
    if (trackMap_ && trackId >= 0 && trackId != mapTrackId_) {
        trackMap_->setTrack(trackId);
        mapTrackId_ = trackId;
    }
    const auto resolvedMapName = [trackId](const char* field, const QString& fallback) {
        const QString key = QString("track.%1.%2").arg(trackId).arg(field);
        const QString overridden = tnr::L(key);
        return overridden == key ? fallback : overridden;
    };
    const QString mapTrackName = trackMap_ && trackMap_->hasTrack()
        ? trackMap_->trackName() : QStringLiteral("Grand Prix");
    const QString mapCircuitName = trackMap_ && trackMap_->hasTrack()
        ? trackMap_->circuitName() : QStringLiteral("—");
    setLabelText(sp_gpName, resolvedMapName("track_name", mapTrackName));
    if (sp_circuitName)
        setLabelText(sp_circuitName, resolvedMapName("circuit_name", mapCircuitName));

    // Electron: M:SS, "0:00" once the clock runs out.
    setLabelText(sp_timeLeft, timeLeft <= 0 ? QStringLiteral("0:00")
        : QString("%1:%2").arg(timeLeft / 60).arg(timeLeft % 60, 2, 10, QChar('0')));

    setLabelText(sp_statTotalLaps, totalLaps > 0 ? QString::number(totalLaps) : "—");
    setLabelText(sp_statPitSpeed, QString::number(pitSpeed));
    if (QLabel* unit = spCardUnit_.value("pitSpeed")) unit->show();

    if (idealLap > 0 && latestLap > 0)
        setLabelText(sp_statPitWin, QString("L%1–%2").arg(idealLap).arg(latestLap));
    else
        setLabelText(sp_statPitWin, "—");

    setLabelText(sp_statRejoin, rejoin > 0 ? QString("P%1").arg(rejoin) : "—");

    setLabelText(sp_trackTemp, QString::number(trackTemp) + "°C");
    setLabelStyle(sp_trackTemp, "color:" + tnr::cardColor("session.trackTemp", trackTemp).name() + ";");

    setLabelText(sp_airTemp, QString::number(airTemp) + "°C");
    setLabelStyle(sp_airTemp, "color:" + tnr::cardColor("session.airTemp", airTemp).name() + ";");

    setLabelText(sp_trackLen, trackLenM > 0 ? QString::number(trackLenM / 1000.0, 'f', 3) + " km" : "—");

    // time_of_day is minutes since midnight; show 12-hour clock like the app.
    const int tod  = (int)todS;
    const int h24  = (tod / 60) % 24;
    const int mins = tod % 60;
    const int h12  = (h24 % 12) ? (h24 % 12) : 12;
    setLabelText(sp_timeOfDay, QString("%1:%2 %3")
        .arg(h12)
        .arg(mins, 2, 10, QChar('0'))
        .arg(h24 >= 12 ? "PM" : "AM"));

    setLabelText(sp_weatherNow, weatherLabel(weather));
    if (sp_weatherNowAccuracy)
        setLabelText(sp_weatherNowAccuracy, session->forecast_accuracy == 0
            ? QStringLiteral("Exact") : QStringLiteral("Approx"));
    // Compact 1 uses the standard card text colour beside its tinted icon.
    // Compact 2 has no icon, so the name carries the weather tint instead.
    if (weatherCompactLevel_ == 2) setLabelStyle(sp_weatherNow, "color:" + weatherColor(weather).name() + ";");
    applyWeatherIcon(sp_weatherNowIcon, weather, weatherCompactLevel_ == 3 ? 18 : weatherCompactLevel_ == 1 ? 26 : 40);

    {
        // Electron drops the time_offset == 0 sample (that is "Now") and shows
        // the next five of this session's forecast (the same block Strategy
        // plans with).
        const auto forecast = currentSessionForecast(*session);
        std::vector<const tnrp::WeatherSample*> fc;
        for (const auto& sample : forecast)
            if (sample.time_offset > 0 && fc.size() < 5) fc.push_back(&sample);
        const int count = (int)fc.size();
        for (int i = 0; i < 5; ++i) {
            if (i < count) {
                const auto& sample = *fc[i];
                const int fw = sample.weather;
                setLabelText(sp_fcTime[i], QString("+%1m").arg(sample.time_offset));
                setLabelText(sp_fcWeather[i], weatherLabel(fw));
                if (weatherCompactLevel_ == 2) setLabelStyle(sp_fcWeather[i], "color:" + weatherColor(fw).name() + ";");
                applyWeatherIcon(sp_fcIcon[i], fw, weatherCompactLevel_ == 3 ? 18 : weatherCompactLevel_ == 1 ? 26 : 40);
                const int rain = sample.rain_percentage;
                setLabelText(sp_fcRain[i], QString("%1%").arg(rain));
                setLabelStyle(sp_fcRain[i], rain > 50 ? QStringLiteral("color:#5794F2;")
                                          : rain > 20 ? QStringLiteral("color:#73BF69;")
                                          : QStringLiteral("color:palette(placeholder-text);"));
            } else {
                setLabelText(sp_fcTime[i], "");
                setLabelText(sp_fcWeather[i], "");
                if (sp_fcIcon[i] && sp_fcIcon[i]->property("tnrWeatherIcon").isValid()) {
                    sp_fcIcon[i]->clear();
                    sp_fcIcon[i]->setProperty("tnrWeatherIcon", QVariant());
                }
                setLabelText(sp_fcRain[i], "");
            }
        }
    }

    {
        auto* ms = static_cast<MarshalStripWidget*>(sp_marshalStrip);
        std::vector<std::pair<float, int>> zones;
        for (const tnrp::MarshalZone& z : session->marshal_zones) {
            if (z.flag != -1) {
                zones.push_back({(float)z.zone_start, z.flag});
            }
        }
        if (ms->zones != zones) {
            ms->zones = std::move(zones);
            ms->update();
        }
    }

    if (timing) {
        for (const TimingCar& car : timing->cars) {
            if (car.idx == timing->player_idx) {
                int lap = car.lap_num;
                setLabelText(sp_statRemain, (totalLaps > 0 && lap > 0)
                    ? QString::number(std::max(totalLaps - lap + 1, 0)) : "—");
                break;
            }
        }
    }
}

// ── Session events updater ────────────────────────────────────────────────

void SessionPage::updateEvents(const tnrp::ParticipantsRow* participants) {
    if (!sp_eventsList) return;

    const bool rebuild = renderedEventCount_ == 0 || renderedEventCount_ > eventLog_.size();
    if (!rebuild && renderedEventCount_ == eventLog_.size()) return;
    if (rebuild) sp_eventsList->clear();

    // While nothing is listed the list is hidden and the placeholder holds its slot.
    int avail = sp_eventsList->isVisible() ? sp_eventsList->viewport()->width()
              : sp_eventsEmpty ? sp_eventsEmpty->width() : 0;
    if (avail <= 0) avail = sp_eventsList->width() - 4;
    if (avail <= 0) avail = 240;

    // Initial population is newest-first. Later calls create only the newly
    // arrived rows and insert each at the front, preserving that same order.
    const int first = rebuild ? (int)eventLog_.size() - 1 : (int)renderedEventCount_;
    const int step = rebuild ? -1 : 1;
    auto installRow = [this, rebuild](QListWidgetItem* item, QWidget* widget) {
        if (rebuild) sp_eventsList->addItem(item);
        else         sp_eventsList->insertItem(0, item);
        sp_eventsList->setItemWidget(item, widget);
    };
    // Electron's event-colour alpha on the time: 0xaa (67%), 0xcc (80%) in Spacious.
    const auto timeStyle = [](QColor c, int alpha) {
        return QStringLiteral("color: rgba(%1, %2, %3, %4); background: transparent;")
            .arg(c.red()).arg(c.green()).arg(c.blue()).arg(alpha);
    };
    for (int i = first; rebuild ? i >= 0 : i < (int)eventLog_.size(); i += step) {
        const tnrp::RaceEventRow& ev = eventLog_[i];
        const std::optional<FormattedEvent> fmt = formatEvent(ev, participants);
        if (!fmt) continue;
        const QColor c = fmt->color;

        // Electron's fmtSessionTime(): MM:SS, "00:00" for no time.
        const int totalSecs = std::max(0, (int)ev.session_time);
        const QString timeStr = QString("%1:%2")
            .arg(totalSecs / 60, 2, 10, QChar('0'))
            .arg(totalSecs % 60, 2, 10, QChar('0'));

        QFont tf; tf.setStyleHint(QFont::Monospace); tf.setFamily("monospace");
        QFont lf;

        if (eventsCompact_) {
            // One row, h-[32px] px-3: label (truncated) · time.
            constexpr int hPad = 12, rowH = 32, gap = 8;
            QWidget* rowW = new QWidget;
            QHBoxLayout* hl = new QHBoxLayout(rowW);
            hl->setContentsMargins(hPad, 0, hPad, 0);
            hl->setSpacing(gap);

            tf.setPointSize(7); tf.setWeight(QFont::DemiBold);
            QLabel* timeLbl = new QLabel(timeStr);
            timeLbl->setFont(tf);
            timeLbl->setStyleSheet(timeStyle(c, 0xaa));
            timeLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

            lf.setPointSize(8); lf.setBold(true);
            const int labelW = avail - 2 * hPad - gap - QFontMetrics(tf).horizontalAdvance(timeStr);
            QLabel* label = new QLabel(QFontMetrics(lf).elidedText(fmt->label, Qt::ElideRight,
                                                                    std::max(0, labelW)));
            label->setFont(lf);
            label->setToolTip(fmt->label);
            label->setStyleSheet("color: " + c.name() + "; background: transparent;");
            label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

            hl->addWidget(label, 1);
            hl->addWidget(timeLbl);

            auto* item = new QListWidgetItem;
            item->setSizeHint(QSize(avail, rowH));
            installRow(item, rowW);
        } else {
            // Time above label: px-3 py-1.5 gap-0.5 (Normal), px-4 py-3 gap-1 (Spacious).
            const int hPad = eventsSpacious_ ? 16 : 12;
            const int vPad = eventsSpacious_ ? 12 : 6;
            const int gap = eventsSpacious_ ? 4 : 2;
            QWidget* rowW = new QWidget;
            QVBoxLayout* vl = new QVBoxLayout(rowW);
            vl->setContentsMargins(hPad, vPad, hPad, vPad);
            vl->setSpacing(gap);

            tf.setPointSize(eventsSpacious_ ? 9 : 7);
            tf.setWeight(eventsSpacious_ ? QFont::Bold : QFont::DemiBold);
            QLabel* timeLbl = new QLabel(timeStr);
            timeLbl->setFont(tf);
            timeLbl->setStyleSheet(timeStyle(c, eventsSpacious_ ? 0xcc : 0xaa));

            lf.setPointSize(eventsSpacious_ ? 11 : 8);
            lf.setWeight(eventsSpacious_ ? QFont::Black : QFont::Bold);
            QLabel* label = new QLabel(fmt->label);
            label->setFont(lf);
            label->setWordWrap(true);
            label->setStyleSheet("color: " + c.name() + "; background: transparent;");

            vl->addWidget(timeLbl);
            vl->addWidget(label);

            const int labelH = QFontMetrics(lf).boundingRect(
                QRect(0, 0, avail - 2 * hPad, 10000), Qt::TextWordWrap, fmt->label).height();
            const int rowH = 2 * vPad + QFontMetrics(tf).height() + gap + labelH;

            auto* item = new QListWidgetItem;
            item->setSizeHint(QSize(avail, rowH));
            installRow(item, rowW);
        }
    }
    renderedEventCount_ = eventLog_.size();
    refreshEventsVisibility();
}

void SessionPage::refreshEventsVisibility() {
    const bool any = sp_eventsList && sp_eventsList->count() > 0;
    if (sp_eventsList) sp_eventsList->setVisible(showEvents_ && any);
    if (sp_eventsEmpty) sp_eventsEmpty->setVisible(showEvents_ && !any);
}

// ── Proximity widget updater ──────────────────────────────────────────────

void SessionPage::updateProximity(const TimingRow* timing, const tnrp::ParticipantsRow* participants) {
    if (!sp_proxPos[0] || !timing) return;

    int playerIdx = timing->player_idx;
    if (playerIdx < 0) {
        for (int i = 0; i < 3; ++i)
            if (sp_proxRow[i]->isVisible()) sp_proxRow[i]->setVisible(false);
        return;
    }

    // Electron: only running cars (result_status 2); the gap shown is the
    // interval to the player — green "-x.xxx" ahead, grey "+x.xxx" behind.
    struct CarEntry { int idx; int pos; int gapMs; };
    std::vector<CarEntry> cars;
    for (const TimingCar& car : timing->cars)
        if (car.result_status == 2 && car.position > 0)
            cars.push_back({car.idx, car.position, car.gap_ms});
    std::sort(cars.begin(), cars.end(), [](const CarEntry& a, const CarEntry& b){ return a.pos < b.pos; });

    const auto playerIt = std::find_if(cars.begin(), cars.end(),
        [playerIdx](const CarEntry& c) { return c.idx == playerIdx; });
    if (playerIt == cars.end()) {
        for (int i = 0; i < 3; ++i)
            if (sp_proxRow[i]->isVisible()) sp_proxRow[i]->setVisible(false);
        return;
    }
    const CarEntry player = *playerIt;
    const auto atPos = [&cars](int pos) -> const CarEntry* {
        for (const CarEntry& c : cars) if (c.pos == pos) return &c;
        return nullptr;
    };
    struct Row { CarEntry car; bool isPlayer; int deltaMs; bool ahead; };
    // 0 (no gap shown) when either car's gap is missing (INT_MIN).
    const auto between = [](int behindMs, int aheadMs) {
        constexpr int kMissing = std::numeric_limits<int>::min();
        if (behindMs == kMissing || aheadMs == kMissing) return 0;
        return static_cast<int>(static_cast<int64_t>(behindMs) - aheadMs);
    };
    std::vector<Row> rows;
    if (player.pos == 1) {
        rows.push_back({player, true, 0, false});
        if (const CarEntry* c = atPos(2)) rows.push_back({*c, false, between(c->gapMs, player.gapMs), false});
        if (const CarEntry* c = atPos(3)) rows.push_back({*c, false, between(c->gapMs, player.gapMs), false});
    } else if (player.pos == (int)cars.size()) {
        if (const CarEntry* c = atPos(player.pos - 2)) rows.push_back({*c, false, between(player.gapMs, c->gapMs), true});
        if (const CarEntry* c = atPos(player.pos - 1)) rows.push_back({*c, false, between(player.gapMs, c->gapMs), true});
        rows.push_back({player, true, 0, false});
    } else {
        if (const CarEntry* c = atPos(player.pos - 1)) rows.push_back({*c, false, between(player.gapMs, c->gapMs), true});
        rows.push_back({player, true, 0, false});
        if (const CarEntry* c = atPos(player.pos + 1)) rows.push_back({*c, false, between(c->gapMs, player.gapMs), false});
    }

    auto driverName = [&](int carIdx) -> QString {
        if (participants) {
            for (const tnrp::Driver& d : participants->drivers) {
                if (d.idx == carIdx) {
                    const QStringList parts = QString::fromStdString(d.name).trimmed()
                        .split(' ', Qt::SkipEmptyParts);
                    if (!parts.isEmpty()) return parts.last().toUpper();
                }
            }
        }
        return QString("Car %1").arg(carIdx);
    };

    for (int i = 0; i < 3; ++i) {
        if (i >= (int)rows.size()) {
            if (sp_proxRow[i]->isVisible()) sp_proxRow[i]->setVisible(false);
            continue;
        }
        if (!sp_proxRow[i]->isVisible()) sp_proxRow[i]->setVisible(true);
        const Row& row = rows[i];
        setLabelText(sp_proxPos[i], QString("P%1").arg(row.car.pos));
        setLabelText(sp_proxName[i], driverName(row.car.idx));
        setLabelStyle(sp_proxPos[i], "");
        setLabelStyle(sp_proxName[i], row.isPlayer ? QString() : QStringLiteral("color: palette(placeholder-text);"));
        if (!row.isPlayer && row.deltaMs > 0) {
            setLabelText(sp_proxGap[i], QString("%1%2").arg(row.ahead ? "-" : "+")
                .arg(row.deltaMs / 1000.0, 0, 'f', 3));
            setLabelStyle(sp_proxGap[i], row.ahead ? QStringLiteral("color:#73BF69;")
                                                   : QStringLiteral("color:#6e7177;"));
        } else {
            setLabelText(sp_proxGap[i], QString());
            setLabelStyle(sp_proxGap[i], "");
        }
    }
}

// ── Track map updater ─────────────────────────────────────────────────────
// The map widget lives in the central area of this page; this pushes live
// data into it and re-reads the map display settings.

void SessionPage::updateTrackMap(const tnrp::SessionRow* session,
                                 const tnrp::ParticipantsRow* participants,
                                 const PositionsRow* positions) {
    if (!trackMap_) return;

    // Load the circuit geometry when the track changes.
    if (session) {
        int tid = session->track_id;
        if (tid >= 0 && tid != mapTrackId_) {
            trackMap_->setTrack(tid);
            mapTrackId_ = tid;
        }
        // 2026 SLM track status (0 = Full, 1 = Partial, -1 = n/a) selects which
        // SLM zone set the overlay draws. Absent on F1 24/25 sessions.
        trackMap_->setSlmTrackStatus(session->active_aero_track_status);
    }

    // Theme can change at runtime; the map setter is guarded and rebuilds only
    // when the effective palette actually changed.
    const bool dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
    trackMap_->setDark(dark);

    if (participants)
        trackMap_->setParticipants(*participants);
    if (positions)
        trackMap_->setPositions(*positions);
}

void SessionPage::setMapFullscreen(bool on) {
    if (mapFullscreen_ == on) return;
    mapFullscreen_ = on;
    // Hide every sibling so the map's left area (and the map within it) expands to
    // fill the whole session view; restore them on exit according to layout_.
    if (on) {
        for (QWidget* w : mapFsHide_)
            if (w) w->setVisible(false);
    } else {
        applyLayout(layout_);
    }
    if (trackMap_) trackMap_->setFullscreenState(on);
}

SessionLayout SessionPage::loadLayout() {
    SessionLayout L;
    settings_.beginGroup("sessionLayout");
    L.showGpName       = settings_.value("showGpName", true).toBool();
    L.showMarshalZones = settings_.value("showMarshalZones", true).toBool();
    L.showTimeLeft     = settings_.value("showTimeLeft", true).toBool();
    L.showMap          = settings_.value("showMap", true).toBool();
    L.showProximity    = settings_.value("showProximity", true).toBool();
    L.showEvents       = settings_.value("showEvents", true).toBool();
    L.showWeather      = settings_.value("showWeather", true).toBool();
    L.sidebarPct       = qBound(15, settings_.value("sidebarPct", 28).toInt(), 60);
    for (int i = 0; i < SessionLayout::StatCardCount; ++i) {
        L.cards[i] = settings_.value(SessionLayout::cardKey(i), true).toBool();
    }
    settings_.endGroup();
    return L;
}

void SessionPage::saveLayout(const SessionLayout& L) {
    settings_.beginGroup("sessionLayout");
    settings_.setValue("showGpName", L.showGpName);
    settings_.setValue("showMarshalZones", L.showMarshalZones);
    settings_.setValue("showTimeLeft", L.showTimeLeft);
    settings_.setValue("showMap", L.showMap);
    settings_.setValue("showProximity", L.showProximity);
    settings_.setValue("showEvents", L.showEvents);
    settings_.setValue("showWeather", L.showWeather);
    settings_.setValue("sidebarPct", L.sidebarPct);
    for (int i = 0; i < SessionLayout::StatCardCount; ++i) {
        settings_.setValue(SessionLayout::cardKey(i), L.cards[i]);
    }
    settings_.endGroup();
}

void SessionPage::applyLayout(const SessionLayout& L) {
    layout_ = L;
    if (mapFullscreen_) return;

    bool anyHeader = L.showHeader();
    if (sp_header_) sp_header_->setVisible(anyHeader);
    if (sp_headerSep_) sp_headerSep_->setVisible(anyHeader);

    if (sp_gpBlock_) sp_gpBlock_->setVisible(L.showGpName);
    if (sp_zoneBlock_) sp_zoneBlock_->setVisible(L.showMarshalZones);
    if (sp_tmBlock_) sp_tmBlock_->setVisible(L.showTimeLeft);

    if (sp_headerDiv1_) sp_headerDiv1_->setVisible(L.showGpName && (L.showMarshalZones || L.showTimeLeft));
    if (sp_headerDiv2_) sp_headerDiv2_->setVisible(L.showMarshalZones && L.showTimeLeft);

    bool anyCard = false;
    for (int i = 0; i < SessionLayout::StatCardCount; ++i) {
        if (sp_statCardFrames_[i]) sp_statCardFrames_[i]->setVisible(L.cards[i]);
        anyCard = anyCard || L.cards[i];
    }
    int lastVisibleIdx = -1;
    for (int i = 0; i < SessionLayout::StatCardCount; ++i) {
        if (i > 0 && sp_statCardDivs_[i - 1]) {
            sp_statCardDivs_[i - 1]->setVisible(false);
        }
        if (L.cards[i]) {
            if (lastVisibleIdx != -1 && i > 0) {
                if (sp_statCardDivs_[i - 1]) sp_statCardDivs_[i - 1]->setVisible(true);
            }
            lastVisibleIdx = i;
        }
    }
    if (spStatsRow_) spStatsRow_->setVisible(anyCard);
    if (sp_statsSep_) sp_statsSep_->setVisible(anyCard);

    if (trackMap_) trackMap_->setVisible(L.showMap);
    if (sp_weatherStrip_) sp_weatherStrip_->setVisible(L.showWeather);
    if (sp_weatherSep_) sp_weatherSep_->setVisible(L.showWeather && L.showMap);
    if (leftArea_) leftArea_->setVisible(L.showMap || L.showWeather);

    if (sp_proxHeader) sp_proxHeader->setVisible(L.showProximity);
    for (int i = 0; i < 3; ++i) {
        if (sp_proxRow[i]) sp_proxRow[i]->setVisible(L.showProximity);
    }
    if (sp_proxSep_) sp_proxSep_->setVisible(L.showProximity && L.showEvents);

    if (sp_eventsHeader) sp_eventsHeader->setVisible(L.showEvents);
    showEvents_ = L.showEvents;
    refreshEventsVisibility();

    if (rightPanel_) {
        rightPanel_->setVisible(L.showProximity || L.showEvents);
        if (leftArea_ && (L.showMap || L.showWeather) && (L.showProximity || L.showEvents)) {
            int totalW = width() > 0 ? width() : 1000;
            int pw = qBound(180, totalW * L.sidebarPct / 100, 600);
            rightPanel_->setFixedWidth(pw);
        } else {
            rightPanel_->setMinimumWidth(0);
            rightPanel_->setMaximumWidth(QWIDGETSIZE_MAX);
        }
    }
    if (midVLine_) midVLine_->setVisible((L.showMap || L.showWeather) && (L.showProximity || L.showEvents));
}

void SessionPage::applyAndSaveLayout(const SessionLayout& L) {
    applyLayout(L);
    saveLayout(L);
}

// ── Second file ────────────────────────────────────────────────────────────

void SessionPage::setSecondaryShown(bool on) {
    if (secondary_ == on) return;
    secondary_ = on;
    buildSessionCards();
    if (on && !trackMapB_) {
        mapDividerB_ = new QFrame(mapRow_);
        mapDividerB_->setFrameShape(QFrame::VLine);
        mapDividerB_->setFrameShadow(QFrame::Plain);
        mapDividerB_->setForegroundRole(QPalette::Mid);
        trackMapB_ = new TrackMapWidget(mapRow_);
        trackMapB_->setDark(QApplication::palette().color(QPalette::Window).lightness() < 128);
        auto* row = static_cast<QHBoxLayout*>(mapRow_->layout());
        row->addWidget(mapDividerB_);
        row->addWidget(trackMapB_, 1);
        mapTrackIdB_ = -1;
    } else if (!on && trackMapB_) {
        trackMapB_->deleteLater();
        mapDividerB_->deleteLater();
        trackMapB_ = nullptr;
        mapDividerB_ = nullptr;
    }
}

void SessionPage::updateSecondary(const tnrp::SessionRow* session, const TimingRow* timing,
                                  const tnrp::ParticipantsRow* participants, const PositionsRow* positions) {
    if (!secondary_) return;
    auto set = [this](const QString& key, const QString& text, const QColor& color = QColor()) {
        if (QLabel* label = spCardValueB_.value(key)) {
            setLabelText(label, text);
            // Setting a style sheet re-polishes the label even when it is the same.
            const QString style = color.isValid() ? "color:" + color.name() + ";" : QString();
            if (label->styleSheet() != style) label->setStyleSheet(style);
        }
    };
    if (session) {
        const int totalLaps = session->total_laps;
        set("totalLaps", totalLaps > 0 ? QString::number(totalLaps) : "—");
        set("pitSpeed", QString::number(session->pit_speed_limit) + " km/h", tnr::cardColor("session.pitSpeed"));
        set("pitWindow", session->pit_stop_window_ideal_lap > 0 && session->pit_stop_window_latest_lap > 0
            ? QString("L%1–%2").arg(session->pit_stop_window_ideal_lap).arg(session->pit_stop_window_latest_lap) : "—",
            tnr::cardColor("session.pitWindow"));
        set("rejoin", session->pit_stop_rejoin_position > 0 ? QString("P%1").arg(session->pit_stop_rejoin_position) : "—",
            tnr::cardColor("session.rejoin"));
        set("trackTemp", QString::number(session->track_temp) + "°C", tnr::cardColor("session.trackTemp", session->track_temp));
        set("airTemp", QString::number(session->air_temp) + "°C", tnr::cardColor("session.airTemp", session->air_temp));
        set("trackLen", session->track_length_m > 0 ? QString::number(session->track_length_m / 1000.0, 'f', 3) + " km" : "—");
        const int tod = int(session->time_of_day), h24 = (tod / 60) % 24, h12 = (h24 % 12) ? (h24 % 12) : 12;
        set("timeOfDay", QString("%1:%2 %3").arg(h12).arg(tod % 60, 2, 10, QChar('0')).arg(h24 >= 12 ? "PM" : "AM"));
        QString remaining = QStringLiteral("—");
        if (timing)
            for (const TimingCar& car : timing->cars)
                if (car.idx == timing->player_idx) {
                    if (totalLaps > 0 && car.lap_num > 0) remaining = QString::number(std::max(totalLaps - car.lap_num + 1, 0));
                    break;
                }
        set("remaining", remaining);
        if (trackMapB_ && session->track_id >= 0 && session->track_id != mapTrackIdB_) {
            trackMapB_->setTrack(session->track_id);
            mapTrackIdB_ = session->track_id;
        }
    }
    if (trackMapB_) {
        if (participants) trackMapB_->setParticipants(*participants);
        if (positions) trackMapB_->setPositions(*positions);
    }
}
