#include "TyreRackWidget.h"

#include "CardColors.h"
#include "TyreHelpers.h"

#include <QPainter>
#include <QPainterPath>
#include <QPalette>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {
// Electron's sizes: the sideways date column, the smallest and largest ring,
// and per row of rings its stripe, set numbers and gap.
constexpr int kHeader = 32;
constexpr int kDateWidth = 28;
constexpr int kSide = 16;
constexpr int kMinRing = 56;
constexpr int kMaxRing = 132;
constexpr int kRowChrome = 50;
constexpr int kFileChrome = 32;
constexpr double kRingStack = 1.45;   // ring plus the status and wear labels under it

QColor mix(const QColor& a, const QColor& b, double t) {
    return QColor::fromRgbF(a.redF() * t + b.redF() * (1 - t), a.greenF() * t + b.greenF() * (1 - t),
                            a.blueF() * t + b.blueF() * (1 - t));
}

// Electron's rack status labels and colours.
QString rackLabel(const QString& status) {
    if (status == QLatin1String("RESERVED")) return QStringLiteral("RES");
    if (status == QLatin1String("RETURNED")) return QStringLiteral("RET");
    return status;
}

QColor rackColor(const QString& status) {
    if (status == QLatin1String("FITTED")) return tnr::themed("#8db6f7", "#0B57D0");
    if (status == QLatin1String("NEW")) return tnr::themed("#4fbf5f", "#137333");
    if (status == QLatin1String("USED")) return tnr::themed("#e8c33a", "#8B5200");
    if (status == QLatin1String("RESERVED")) return tnr::themed("#a78bfa", "#6d28d9");
    return tnr::themed("#4a4e62", "#565B70");
}

// A file's valid sets in allocation order: slicks, then wets.
std::vector<tnrp::TyreSet> orderedSets(const std::optional<tnrp::TyreSetsRow>& row) {
    std::vector<tnrp::TyreSet> dry, wet;
    if (row) {
        std::vector<tnrp::TyreSet> all;
        for (const tnrp::TyreSet& set : row->sets)
            if (set.actual_compound != 0 && tyreTextColor(set.actual_compound, set.visual_compound).isValid())
                all.push_back(set);
        std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.idx < b.idx; });
        for (const auto& set : all) (isWetTyreCompound(set.actual_compound) ? wet : dry).push_back(set);
    }
    dry.insert(dry.end(), wet.begin(), wet.end());
    return dry;
}
} // namespace

TyreRackWidget::TyreRackWidget(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void TyreRackWidget::setShelves(const QVector<Shelf>& shelves) {
    shelves_ = shelves;
    update();
}

void TyreRackWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette pal = palette();
    const QColor panel = pal.color(QPalette::Window), text = pal.color(QPalette::WindowText);
    const QColor muted = pal.color(QPalette::PlaceholderText), border = mix(text, panel, 0.18);

    // Heading.
    QFont heading = font();
    heading.setPixelSize(11);
    heading.setLetterSpacing(QFont::PercentageSpacing, 108);
    p.setFont(heading);
    p.setPen(muted);
    p.drawText(QRect(kSide, 0, width() - 2 * kSide, kHeader), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("ALLOCATION"));
    p.setPen(border);
    p.drawLine(0, kHeader - 1, width(), kHeader - 1);

    std::vector<std::vector<tnrp::TyreSet>> files;
    size_t most = 0;
    for (const Shelf& shelf : shelves_) {
        files.push_back(orderedSets(shelf.sets));
        most = std::max(most, files.back().size());
    }
    const int columns = int((most + 1) / 2);
    if (columns == 0) {
        p.setPen(muted);
        p.drawText(QRect(kSide, kHeader + 12, width(), 20), Qt::AlignLeft, QStringLiteral("No tyre allocation recorded yet."));
        return;
    }
    // Electron's dualRackRingSize: as large as the page allows, both files' sets on two rows.
    const int fileCount = shelves_.size();
    const double widthLimit = (width() - (kDateWidth + 12 + 2 * kSide)) / double(columns) * 0.8;
    const double chrome = fileCount * (kFileChrome + 2 * kRowChrome);
    const double heightLimit = (height() - kHeader - chrome) / (fileCount * 2 * kRingStack);
    const int ring = int(std::floor(std::max<double>(kMinRing, std::min({widthLimit, heightLimit, double(kMaxRing)}))));
    const double rowHeight = kRowChrome + ring * kRingStack;
    const int rackLeft = kSide + kDateWidth + 12;
    const double columnWidth = double(width() - rackLeft - kSide) / columns;
    const double ringRadius = 18.4;

    double y = kHeader;
    for (int f = 0; f < fileCount; ++f) {
        const Shelf& shelf = shelves_[f];
        const auto& sets = files[f];
        const double shelfHeight = kFileChrome + 2 * rowHeight;
        // The date, sideways (reads bottom to top), set off by a rule.
        p.save();
        QFont dateFont = font();
        dateFont.setPixelSize(14);
        dateFont.setBold(true);
        p.setFont(dateFont);
        p.setPen(shelf.color);
        p.translate(kSide + kDateWidth / 2.0, y + shelfHeight / 2);
        p.rotate(-90);
        p.drawText(QRectF(-shelfHeight / 2, -10, shelfHeight, 20), Qt::AlignCenter, shelf.date);
        p.restore();
        p.setPen(border);
        p.drawLine(QPointF(kSide + kDateWidth, y), QPointF(kSide + kDateWidth, y + shelfHeight));

        for (int strip = 0; strip < 2; ++strip) {
            const int first = strip * columns;
            const double top = y + 12 + strip * (rowHeight + 8);
            // Compound stripes over runs of one compound.
            int start = first;
            while (start < first + columns && start < int(sets.size())) {
                int end = start;
                while (end + 1 < first + columns && end + 1 < int(sets.size()) &&
                       sets[size_t(end + 1)].actual_compound == sets[size_t(start)].actual_compound)
                    ++end;
                const tnrp::TyreSet& set = sets[size_t(start)];
                const QColor color = tyreTextColor(set.actual_compound, set.visual_compound);
                const double x0 = rackLeft + (start - first) * columnWidth + 4;
                const double x1 = rackLeft + (end - first + 1) * columnWidth - 4;
                QFont runFont = font();
                runFont.setPixelSize(12);
                runFont.setBold(true);
                p.setFont(runFont);
                p.setPen(color);
                p.drawText(QRectF(x0, top, x1 - x0, 16), Qt::AlignCenter, tyreLabel(set.actual_compound));
                p.fillRect(QRectF(x0, top + 18, x1 - x0, 2), color);
                start = end + 1;
            }
            QFont numberFont = font();
            numberFont.setPixelSize(10);
            for (int c = 0; c < columns; ++c) {
                const int index = first + c;
                const double cx = rackLeft + (c + 0.5) * columnWidth;
                p.setFont(numberFont);
                p.setPen(muted);
                p.drawText(QRectF(cx - columnWidth / 2, top + 22, columnWidth, 14), Qt::AlignCenter,
                           QStringLiteral("#%1").arg(index + 1));
                if (index >= int(sets.size())) continue;
                const tnrp::TyreSet& set = sets[size_t(index)];
                const QString status = setStatusText(set);
                const bool returned = status == QLatin1String("RETURNED");
                const double scale = ring / 60.0;
                const QPointF centre(cx, top + 44 + ring / 2.0);
                p.save();
                p.translate(centre);
                p.scale(scale, scale);
                if (set.fitted) {
                    QColor info = tnr::themed("#5794F2", "#0B57D0");
                    info.setAlphaF(0.8);
                    p.setPen(QPen(info, 2));
                    p.setBrush(Qt::NoBrush);
                    p.drawEllipse(QPointF(0, 0), 28, 28);
                }
                p.setOpacity(returned ? 0.35 : 1.0);
                p.setPen(QPen(border, 1));
                p.setBrush(mix(panel, Qt::white, 0.92));
                p.drawEllipse(QPointF(0, 0), 23, 23);
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(mix(muted, panel, 0.22), 2.5));
                p.drawEllipse(QPointF(0, 0), ringRadius, ringRadius);
                const double tread = std::clamp((100 - set.wear) / 100.0, 0.0, 1.0);
                if (tread > 0) {
                    QPen arc(tyreTextColor(set.actual_compound, set.visual_compound), 2.5);
                    arc.setCapStyle(Qt::RoundCap);
                    p.setPen(arc);
                    // From the top, clockwise, the tread left.
                    p.drawArc(QRectF(-ringRadius, -ringRadius, 2 * ringRadius, 2 * ringRadius), 90 * 16,
                              -int(std::round(tread * 360 * 16)));
                }
                p.setPen(QPen(mix(muted, panel, 0.30), 1.2));
                p.setBrush(mix(panel, Qt::black, 0.80));
                p.drawEllipse(QPointF(0, 0), 13.3, 13.3);
                p.setOpacity(1.0);
                QFont life = font();
                life.setPixelSize(10);
                life.setBold(true);
                p.setFont(life);
                p.setPen(returned ? muted : text);
                p.drawText(QRectF(-13, -8, 26, 16), Qt::AlignCenter, QString::number(set.life_span));
                p.restore();
                QFont statusFont = font();
                statusFont.setPixelSize(int(std::max(8.5, ring * 0.14)));
                p.setFont(statusFont);
                p.setPen(rackColor(status));
                const double below = centre.y() + ring / 2.0 + 2;
                p.drawText(QRectF(cx - columnWidth / 2, below, columnWidth, ring * 0.2), Qt::AlignCenter, rackLabel(status));
                QFont wearFont = font();
                wearFont.setPixelSize(int(std::max(9.0, ring * 0.15)));
                p.setFont(wearFont);
                p.setPen(muted);
                p.drawText(QRectF(cx - columnWidth / 2, below + ring * 0.2, columnWidth, ring * 0.22), Qt::AlignCenter,
                           QStringLiteral("%1%").arg(set.wear));
            }
        }
        y += shelfHeight;
        p.setPen(border);
        p.drawLine(QPointF(0, y), QPointF(width(), y));
    }
}
