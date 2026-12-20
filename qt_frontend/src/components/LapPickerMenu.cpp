#include "LapPickerMenu.h"

#include "../SessionModel.h"
#include "CardColors.h"
#include "TyreHelpers.h"

#include <QComboBox>
#include <QPainter>

#include <algorithm>

namespace tnr {
namespace {

constexpr int kLapRoleNumber   = Qt::UserRole;        // the lap number (item data)
constexpr int kLapRoleTimeMs   = Qt::UserRole + 1;
constexpr int kLapRoleFastest  = Qt::UserRole + 2;
constexpr int kLapRoleCompound = Qt::UserRole + 3;    // actual compound, 0 = unknown
constexpr int kLapRoleVisual   = Qt::UserRole + 4;
constexpr int kLapRoleFileB    = Qt::UserRole + 5;    // one of file B's laps

QString lapPickerTime(int ms) {
    if (ms <= 0) return QStringLiteral("–");
    return QStringLiteral("%1:%2.%3").arg(ms / 60000)
        .arg((ms % 60000) / 1000, 2, 10, QLatin1Char('0'))
        .arg(ms % 1000, 3, 10, QLatin1Char('0'));
}

} // namespace

LapPickerDelegate::LapPickerDelegate(QComboBox* combo) : QStyledItemDelegate(combo), combo_(combo) {}

QSize LapPickerDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    QSize size = QStyledItemDelegate::sizeHint(option, index);
    size.setHeight(std::max(size.height(), 22));
    return size;
}

void LapPickerDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);
    opt.text.clear();
    QStyle* style = opt.widget ? opt.widget->style() : combo_->style();
    style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);
    const QRect r = opt.rect.adjusted(10, 0, -8, 0);
    const bool selected = combo_ && index.row() == combo_->currentIndex();
    const QPalette::ColorRole textRole = (opt.state & QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::Text;
    const QColor text = opt.palette.color(textRole);
    painter->save();
    QFont mono = opt.font;
    mono.setFeature(QFont::Tag("tnum"), 1);
    painter->setFont(mono);
    const int numberW = 28, timeW = 72, tyreW = 26;
    const bool fileB = index.data(kLapRoleFileB).toBool();
    const int number = index.data(kLapRoleNumber).toInt();
    painter->setPen(fileB ? tnr::fileColor(false) : text);
    painter->drawText(QRect(r.left(), r.top(), numberW, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                      QString::number(fileB ? number - kSecondaryReferenceLapBase : number));
    const bool fastest = index.data(kLapRoleFastest).toBool();
    painter->setPen(fastest ? tnr::themed("#BF5FFF", "#7C3BA6") : text);
    painter->drawText(QRect(r.left() + numberW, r.top(), timeW, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                      lapPickerTime(index.data(kLapRoleTimeMs).toInt()));
    const int compound = index.data(kLapRoleCompound).toInt();
    if (compound > 0) {
        const QColor tyre = tyreTextColor(compound, index.data(kLapRoleVisual).toInt());
        painter->setPen(tyre.isValid() ? tyre : text);
        painter->drawText(QRect(r.left() + numberW + timeW, r.top(), tyreW, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                          tyreLabel(compound));
    }
    if (selected) {
        painter->setPen(text);
        painter->drawText(QRect(r.right() - 14, r.top(), 14, r.height()), Qt::AlignRight | Qt::AlignVCenter,
                          QString::fromUtf8("✓"));
    }
    painter->restore();
}

void addSecondaryLapPickerItems(QComboBox* combo, const SessionModel& model) {
    const tnrp::PlaybackLapBlocksRow* catalog = model.secondaryReferenceCatalog();
    if (!combo || !catalog) return;
    QHash<int, int> times;
    for (const tnrp::LapMeta& lap : catalog->laps) times.insert(lap.lapNum, lap.lapTimeMs);
    const QString date = model.secondaryReferenceDate();
    for (const tnrp::LapBlockMeta& block : catalog->blocks) {
        if (block.lapNum <= 0) continue;
        const QString label = date.isEmpty() ? QStringLiteral("Lap %1 · %2").arg(block.lapNum).arg(tnr::fileLabel(false))
                                             : QStringLiteral("Lap %1 · %2").arg(block.lapNum).arg(date);
        combo->addItem(label, kSecondaryReferenceLapBase + block.lapNum);
        const int row = combo->count() - 1;
        combo->setItemData(row, times.value(block.lapNum), kLapRoleTimeMs);
        combo->setItemData(row, block.lapNum == catalog->fastestLapNum, kLapRoleFastest);
        combo->setItemData(row, true, kLapRoleFileB);
        if (!block.statusHistory.empty()) {
            combo->setItemData(row, block.statusHistory.back().tyre_compound, kLapRoleCompound);
            combo->setItemData(row, block.statusHistory.back().visual_compound, kLapRoleVisual);
        }
    }
}

void addLapPickerItem(QComboBox* combo, const LapBlock& lap, int fastestLapNum) {
    combo->addItem(QStringLiteral("Lap %1").arg(lap.lapNum), lap.lapNum);
    const int row = combo->count() - 1;
    combo->setItemData(row, lap.lapTimeMs, kLapRoleTimeMs);
    combo->setItemData(row, lap.lapNum == fastestLapNum, kLapRoleFastest);
    if (!lap.sts.isEmpty()) {
        combo->setItemData(row, lap.sts.last().tyre_compound, kLapRoleCompound);
        combo->setItemData(row, lap.sts.last().visual_compound, kLapRoleVisual);
    }
}

} // namespace tnr
