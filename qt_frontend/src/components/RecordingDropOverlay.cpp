#include "RecordingDropOverlay.h"

#include "CardColors.h"

#include <QPainter>
#include <QPainterPath>
#include <QPalette>

namespace {
constexpr int kMargin = 48;
constexpr int kGap = 24;
} // namespace

RecordingDropOverlay::RecordingDropOverlay(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
}

void RecordingDropOverlay::begin(const QString& fileName, const QString& openName) {
    fileName_ = fileName;
    openName_ = openName;
    hovered_ = Target::None;
    if (parentWidget()) setGeometry(parentWidget()->rect());
    raise();
    show();
    update();
}

void RecordingDropOverlay::hover(const QPoint& position) {
    const Target target = targetAt(position);
    if (target == hovered_) return;
    hovered_ = target;
    update();
}

RecordingDropOverlay::Target RecordingDropOverlay::targetAt(const QPoint& position) const {
    if (openRect().contains(position)) return Target::Open;
    if (compareOffered() && compareRect().contains(position)) return Target::Compare;
    return Target::None;
}

void RecordingDropOverlay::end() {
    hovered_ = Target::None;
    hide();
}

QRect RecordingDropOverlay::openRect() const {
    const QRect area = rect().adjusted(kMargin, kMargin, -kMargin, -kMargin);
    if (!compareOffered()) return area;
    return QRect(area.left(), area.top(), (area.width() - kGap) / 2, area.height());
}

QRect RecordingDropOverlay::compareRect() const {
    const QRect area = rect().adjusted(kMargin, kMargin, -kMargin, -kMargin);
    const int width = (area.width() - kGap) / 2;
    return QRect(area.right() - width + 1, area.top(), width, area.height());
}

void RecordingDropOverlay::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QColor shade = palette().color(QPalette::Base);
    shade.setAlpha(220);
    p.fillRect(rect(), shade);

    const QColor text = palette().color(QPalette::WindowText);
    const QColor muted = palette().color(QPalette::PlaceholderText);
    const QColor rim = palette().color(QPalette::Mid);
    const QColor fileB = tnr::themed("#f29a2e", "#b45309");

    auto target = [&](const QRect& box, Target kind, const QString& title, const QString& detail, const QColor& accent) {
        const bool hot = hovered_ == kind;
        QPainterPath path;
        path.addRoundedRect(QRectF(box).adjusted(1, 1, -1, -1), 8, 8);
        if (hot) {
            QColor fill = accent;
            fill.setAlpha(28);
            p.fillPath(path, fill);
        }
        p.setPen(QPen(hot ? accent : rim, 2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);

        QFont titleFont = font();
        titleFont.setPixelSize(20);
        titleFont.setBold(true);
        QFont detailFont = font();
        const int centre = box.center().y();
        p.setFont(titleFont);
        p.setPen(text);
        p.drawText(QRect(box.left(), centre - 30, box.width(), 30), Qt::AlignCenter, title);
        p.setFont(detailFont);
        p.setPen(muted);
        p.drawText(QRect(box.left() + 16, centre + 4, box.width() - 32, 24), Qt::AlignCenter,
                   QFontMetrics(detailFont).elidedText(detail, Qt::ElideMiddle, box.width() - 32));
    };

    target(openRect(), Target::Open, QStringLiteral("Open"),
           compareOffered() ? QStringLiteral("Replace %1").arg(openName_) : QStringLiteral("Open this recording"),
           palette().color(QPalette::Highlight));
    if (compareOffered())
        target(compareRect(), Target::Compare, QStringLiteral("Compare"),
               QStringLiteral("Open it beside %1 as file B").arg(openName_), fileB);

    if (!fileName_.isEmpty()) {
        p.setFont(font());
        p.setPen(muted);
        p.drawText(QRect(kMargin, height() - kMargin + 8, width() - 2 * kMargin, kMargin - 16), Qt::AlignCenter,
                   QFontMetrics(font()).elidedText(fileName_, Qt::ElideMiddle, width() - 2 * kMargin));
    }
}
