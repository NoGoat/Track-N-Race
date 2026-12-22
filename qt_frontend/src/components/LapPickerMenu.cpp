#include "LapPickerMenu.h"

#include "../SessionModel.h"
#include "CardColors.h"
#include "TyreHelpers.h"

#include <QApplication>
#include <QFrame>
#include <QHash>
#include <QKeyEvent>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QStyleOptionButton>
#include <QStyleOptionComboBox>
#include <QStyleOptionMenuItem>
#include <QStylePainter>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <vector>

namespace tnr {
namespace {

constexpr int kLapRoleNumber   = Qt::UserRole;        // the lap number (item data)
constexpr int kLapRoleTimeMs   = Qt::UserRole + 1;
constexpr int kLapRoleFastest  = Qt::UserRole + 2;
constexpr int kLapRoleCompound = Qt::UserRole + 3;    // actual compound, 0 = unknown
constexpr int kLapRoleVisual   = Qt::UserRole + 4;
constexpr int kLapRoleFileB    = Qt::UserRole + 5;    // one of file B's laps
constexpr int kLapRoleGroup    = Qt::UserRole + 6;    // its file's date, with two files open

// The open menu's own items: a lap (its row in the combo) or a file's header.
constexpr int kMenuRoleComboRow = Qt::UserRole + 20;
constexpr int kMenuRoleGroup    = Qt::UserRole + 21;

QString lapPickerTime(int ms) {
    if (ms <= 0) return QStringLiteral("–");
    return QStringLiteral("%1:%2.%3").arg(ms / 60000)
        .arg((ms % 60000) / 1000, 2, 10, QLatin1Char('0'))
        .arg(ms % 1000, 3, 10, QLatin1Char('0'));
}

bool isFileB(const QComboBox* combo, int row) { return combo->itemData(row, kLapRoleFileB).toBool(); }

int lapNumber(const QComboBox* combo, int row) {
    const int number = combo->itemData(row, kLapRoleNumber).toInt();
    return isFileB(combo, row) ? number - kSecondaryReferenceLapBase : number;
}

// One file's laps in the open menu.
struct LapGroup {
    QString label;
    QColor color;
    int count = 0;
    int headerRow = -1;
};

// The row's columns, sized from the font: lap · time · compound · check.
struct LapColumns {
    int pad = 0, gap = 0, number = 0, time = 0, tyre = 0, check = 0;
    int width() const { return 2 * pad + number + time + tyre + check + 3 * gap; }
};

LapColumns lapColumns(const QFont& font) {
    const QFontMetrics metrics(font);
    QFont bold = font;
    bold.setWeight(QFont::DemiBold);
    LapColumns c;
    c.pad = metrics.horizontalAdvance(QLatin1Char(' ')) * 2;
    c.gap = metrics.horizontalAdvance(QLatin1Char(' ')) * 2;
    c.number = metrics.horizontalAdvance(QStringLiteral("000"));
    c.time = metrics.horizontalAdvance(QStringLiteral("0:00.000"));
    c.tyre = QFontMetrics(bold).horizontalAdvance(QStringLiteral("INT"));
    c.check = metrics.height();
    return c;
}

// lucide's Check, in the row's text colour.
void drawCheck(QPainter& painter, const QRectF& box, const QColor& color) {
    const double size = std::min(box.width(), box.height()) * 0.8;
    const double s = size / 24.0;
    const QPointF origin = box.center() - QPointF(size / 2, size / 2);
    QPainterPath path;
    path.moveTo(origin + QPointF(20 * s, 6 * s));
    path.lineTo(origin + QPointF(9 * s, 17 * s));
    path.lineTo(origin + QPointF(4 * s, 12 * s));
    QPen pen(color, std::max(1.2, 2.5 * s));
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
    painter.restore();
}

// A file's header: its colour dot, date and lap count, on the list's background
// between two of the palette's rule lines.
void paintLapGroupHeader(QPainter& painter, const QRect& rect, const QPalette& palette, const QFont& font,
                         const LapGroup& group, bool topRule) {
    const LapColumns columns = lapColumns(font);
    const QFontMetrics metrics(font);
    painter.save();
    painter.fillRect(rect, palette.color(QPalette::Base));
    painter.setPen(palette.color(QPalette::Mid));
    if (topRule) painter.drawLine(rect.topLeft(), rect.topRight());
    painter.drawLine(rect.bottomLeft(), rect.bottomRight());
    const QRect text = rect.adjusted(columns.pad, 0, -columns.pad, 0);
    const int dot = std::max(5, metrics.height() / 3);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(group.color);
    painter.drawEllipse(QRectF(text.left(), text.center().y() + 1 - dot / 2.0, dot, dot));
    QFont bold = font;
    bold.setWeight(QFont::DemiBold);
    painter.setFont(bold);
    painter.setPen(palette.color(QPalette::Text));
    painter.drawText(text.adjusted(dot + metrics.horizontalAdvance(QLatin1Char(' ')), 0, 0, 0),
                     Qt::AlignLeft | Qt::AlignVCenter, group.label);
    painter.setFont(font);
    painter.setPen(palette.color(QPalette::PlaceholderText));
    painter.drawText(text, Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("%1 laps").arg(group.count));
    painter.restore();
}

// The rows: the style draws each row's background (hover, selection) as in any
// item view; the columns are drawn over it in the palette's colours.
class LapRowDelegate final : public QStyledItemDelegate {
public:
    LapRowDelegate(const QComboBox* combo, const std::vector<LapGroup>* groups, QObject* parent)
        : QStyledItemDelegate(parent), combo_(combo), groups_(groups) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        opt.text = QStringLiteral("0:00.000");
        opt.features |= QStyleOptionViewItem::HasDisplay;
        const QStyle* style = opt.widget ? opt.widget->style() : QApplication::style();
        QSize size = style->sizeFromContents(QStyle::CT_ItemViewItem, &opt, QSize(), opt.widget);
        size.setWidth(lapColumns(opt.font).width());
        if (index.data(kMenuRoleGroup).isValid()) size.setHeight(size.height() + 4);
        return size;
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const QVariant group = index.data(kMenuRoleGroup);
        if (group.isValid()) {
            paintLapGroupHeader(*painter, option.rect, option.palette, option.font,
                                (*groups_)[group.toInt()], index.row() > 0);
            return;
        }
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        opt.text.clear();
        const bool highlighted = opt.state & QStyle::State_Selected;
        opt.state &= ~(QStyle::State_Selected | QStyle::State_MouseOver | QStyle::State_HasFocus);
        const QStyle* style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);
        // The highlighted row wears the segmented controls' checked look: the
        // style's default-button bevel (see tnrui::SegmentButton).
        if (highlighted) {
            QStyleOptionButton bevel;
            bevel.direction = opt.direction;
            bevel.palette = opt.palette;
            bevel.fontMetrics = opt.fontMetrics;
            bevel.rect = opt.rect.adjusted(2, 1, -2, -1);
            bevel.features = QStyleOptionButton::DefaultButton;
            bevel.state = (opt.state | QStyle::State_Raised | QStyle::State_Enabled)
                          & ~(QStyle::State_On | QStyle::State_Sunken);
            style->drawControl(QStyle::CE_PushButtonBevel, &bevel, painter, opt.widget);
        }

        const int row = index.data(kMenuRoleComboRow).toInt();
        const QColor text = opt.palette.color(highlighted ? QPalette::ButtonText : QPalette::Text);
        const QColor dim = opt.palette.color(QPalette::PlaceholderText);
        const LapColumns c = lapColumns(opt.font);
        const QRect r = opt.rect;
        int x = r.left() + c.pad;
        painter->save();
        painter->setFont(opt.font);
        painter->setPen(text);
        painter->drawText(QRect(x, r.top(), c.number, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                          QString::number(lapNumber(combo_, row)));
        x += c.number + c.gap;
        const bool fastest = combo_->itemData(row, kLapRoleFastest).toBool();
        painter->setPen(fastest ? themed("#BF5FFF", "#7C3BA6") : dim);
        painter->drawText(QRect(x, r.top(), c.time, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                          lapPickerTime(combo_->itemData(row, kLapRoleTimeMs).toInt()));
        x += c.time + c.gap;
        const int compound = combo_->itemData(row, kLapRoleCompound).toInt();
        if (compound > 0) {
            QFont bold = opt.font;
            bold.setWeight(QFont::DemiBold);
            painter->setFont(bold);
            const QColor tyre = tyreTextColor(compound, combo_->itemData(row, kLapRoleVisual).toInt());
            painter->setPen(tyre.isValid() ? tyre : text);
            painter->drawText(QRect(x, r.top(), c.tyre, r.height()), Qt::AlignLeft | Qt::AlignVCenter, tyreLabel(compound));
        }
        x += c.tyre + c.gap;
        if (row == combo_->currentIndex()) drawCheck(*painter, QRectF(x, r.top(), c.check, r.height()), text);
        painter->restore();
    }

private:
    const QComboBox* combo_;
    const std::vector<LapGroup>* groups_;
};

// The header of the file whose laps are at the top, pinned there over them.
class PinnedLapHeader final : public QWidget {
public:
    using QWidget::QWidget;
    const LapGroup* group = nullptr;

protected:
    void paintEvent(QPaintEvent*) override {
        if (!group) return;
        QPainter painter(this);
        paintLapGroupHeader(painter, rect(), palette(), font(), *group, false);
    }
};

} // namespace

// ── The open menu ──────────────────────────────────────────────────────────

class LapPickerPopup final : public QFrame {
public:
    explicit LapPickerPopup(LapPickerCombo* combo);
    void open();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void build();
    void updatePinnedHeader();
    void choose(const QModelIndex& index);

    QPointer<LapPickerCombo> combo_;
    QListView* view_ = nullptr;
    QStandardItemModel* items_ = nullptr;
    PinnedLapHeader* pinned_ = nullptr;
    std::vector<LapGroup> groups_;
};

LapPickerPopup::LapPickerPopup(LapPickerCombo* combo) : QFrame(combo, Qt::Popup), combo_(combo) {
    setAttribute(Qt::WA_DeleteOnClose);
    // The style's menu panel and frame (as QMenu's), around a plain list.
    const int panel = style()->pixelMetric(QStyle::PM_MenuPanelWidth, nullptr, this);
    const int hMargin = style()->pixelMetric(QStyle::PM_MenuHMargin, nullptr, this);
    const int vMargin = style()->pixelMetric(QStyle::PM_MenuVMargin, nullptr, this);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(panel + hMargin, panel + vMargin, panel + hMargin, panel + vMargin);
    layout->setSpacing(0);

    QFont font = combo->font();
    font.setFeature(QFont::Tag("tnum"), 1);   // lap times line up
    items_ = new QStandardItemModel(this);
    view_ = new QListView(this);
    view_->setFont(font);
    view_->setFrameShape(QFrame::NoFrame);
    view_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view_->setSelectionMode(QAbstractItemView::SingleSelection);
    view_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view_->setMouseTracking(true);
    view_->viewport()->setAttribute(Qt::WA_Hover);
    view_->setItemDelegate(new LapRowDelegate(combo, &groups_, view_));
    view_->setModel(items_);
    view_->installEventFilter(this);
    layout->addWidget(view_);

    pinned_ = new PinnedLapHeader(view_->viewport());
    pinned_->setFont(font);
    pinned_->hide();

    // As a combo box's list: the highlight follows the pointer; the check marks the chosen lap.
    connect(view_, &QAbstractItemView::entered, this, [this](const QModelIndex& index) {
        if (index.flags() & Qt::ItemIsSelectable) view_->setCurrentIndex(index);
    });
    connect(view_, &QAbstractItemView::clicked, this, &LapPickerPopup::choose);
    connect(view_->verticalScrollBar(), &QScrollBar::valueChanged, this, &LapPickerPopup::updatePinnedHeader);
}

void LapPickerPopup::build() {
    groups_.clear();
    items_->clear();
    const int count = combo_->count();
    bool grouped = false;
    for (int row = 0; row < count && !grouped; ++row) grouped = isFileB(combo_, row);
    const auto addLap = [&](int row) {
        auto* item = new QStandardItem(combo_->itemText(row));
        item->setData(row, kMenuRoleComboRow);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        items_->appendRow(item);
    };
    if (!grouped) {
        for (int row = 0; row < count; ++row) addLap(row);
        return;
    }
    // A's laps, then B's, each under its file's header.
    for (const bool fileB : {false, true}) {
        LapGroup group;
        group.color = fileColor(!fileB);
        for (int row = 0; row < count; ++row) {
            if (isFileB(combo_, row) != fileB) continue;
            if (group.label.isEmpty()) group.label = combo_->itemData(row, kLapRoleGroup).toString();
            ++group.count;
        }
        if (group.count == 0) continue;
        if (group.label.isEmpty()) group.label = fileLabel(!fileB);
        group.headerRow = items_->rowCount();
        auto* header = new QStandardItem(group.label);
        header->setData(static_cast<int>(groups_.size()), kMenuRoleGroup);
        header->setFlags(Qt::NoItemFlags);
        items_->appendRow(header);
        groups_.push_back(group);
        for (int row = 0; row < count; ++row)
            if (isFileB(combo_, row) == fileB) addLap(row);
    }
}

void LapPickerPopup::open() {
    build();
    QModelIndex current;
    int contentH = 0, rowH = 0;
    for (int row = 0; row < items_->rowCount(); ++row) {
        const int h = view_->sizeHintForRow(row);
        contentH += h;
        rowH = std::max(rowH, h);
        const QModelIndex index = items_->index(row, 0);
        if (index.data(kMenuRoleComboRow).isValid() && index.data(kMenuRoleComboRow).toInt() == combo_->currentIndex())
            current = index;
    }
    const QMargins margins = layout()->contentsMargins();
    const int chromeW = margins.left() + margins.right();
    const int chromeH = margins.top() + margins.bottom();
    const int scrollBar = style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, view_);
    int contentW = view_->sizeHintForColumn(0);
    for (const LapGroup& group : groups_) {
        const QFontMetrics metrics(view_->font());
        contentW = std::max(contentW, lapColumns(view_->font()).width() + metrics.horizontalAdvance(group.label));
    }

    const QRect anchor(combo_->mapToGlobal(QPoint(0, 0)), combo_->size());
    const QScreen* screen = combo_->screen();
    const QRect available = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
    const int wantedH = std::min(contentH, rowH * combo_->maxVisibleItems()) + chromeH;
    const int below = available.bottom() - anchor.bottom();
    const int above = anchor.top() - available.top();
    const bool openAbove = below < wantedH && above > below;
    const int height = std::min(wantedH, openAbove ? above : below);
    const int width = std::max(anchor.width(), contentW + chromeW + (contentH + chromeH > height ? scrollBar : 0));
    const int x = std::clamp(anchor.left(), available.left(), std::max(available.left(), available.right() + 1 - width));
    const int y = openAbove ? anchor.top() - height : anchor.bottom() + 1;
    setGeometry(x, y, width, height);
    show();
    view_->setFocus(Qt::PopupFocusReason);
    if (current.isValid()) {
        view_->setCurrentIndex(current);
        view_->scrollTo(current, QAbstractItemView::PositionAtCenter);
    }
    updatePinnedHeader();
}

void LapPickerPopup::updatePinnedHeader() {
    if (groups_.empty()) return;
    const QModelIndex top = view_->indexAt(QPoint(0, 0));
    int group = -1;
    for (int i = 0; i < static_cast<int>(groups_.size()); ++i)
        if (top.isValid() && groups_[i].headerRow <= top.row()) group = i;
    // Its own header row is still in view: nothing to pin.
    if (group < 0 || view_->visualRect(items_->index(groups_[group].headerRow, 0)).top() >= 0) {
        pinned_->hide();
        return;
    }
    const int height = view_->sizeHintForRow(groups_[group].headerRow);
    int y = 0;
    // The next file's header pushes it off.
    if (group + 1 < static_cast<int>(groups_.size())) {
        const int next = view_->visualRect(items_->index(groups_[group + 1].headerRow, 0)).top();
        if (next < height) y = next - height;
    }
    pinned_->group = &groups_[group];
    pinned_->setGeometry(0, y, view_->viewport()->width(), height);
    pinned_->show();
    pinned_->raise();
    pinned_->update();
}

void LapPickerPopup::choose(const QModelIndex& index) {
    if (!index.isValid() || !index.data(kMenuRoleComboRow).isValid()) return;
    const int row = index.data(kMenuRoleComboRow).toInt();
    QPointer<LapPickerCombo> combo = combo_;
    close();
    if (!combo) return;
    combo->setCurrentIndex(row);
    emit combo->activated(row);
    emit combo->textActivated(combo->itemText(row));
}

void LapPickerPopup::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    QStyleOptionMenuItem panel;
    panel.initFrom(this);
    panel.state = QStyle::State_None;
    panel.checkType = QStyleOptionMenuItem::NotCheckable;
    panel.maxIconWidth = 0;
    panel.reservedShortcutWidth = 0;
    style()->drawPrimitive(QStyle::PE_PanelMenu, &panel, &painter, this);
    QStyleOptionFrame frame;
    frame.initFrom(this);
    frame.rect = rect();
    frame.lineWidth = style()->pixelMetric(QStyle::PM_MenuPanelWidth, nullptr, this);
    frame.midLineWidth = 0;
    style()->drawPrimitive(QStyle::PE_FrameMenu, &frame, &painter, this);
}

void LapPickerPopup::mousePressEvent(QMouseEvent* event) {
    if (!rect().contains(event->position().toPoint())) {
        // A click on the control closes the menu without reopening it.
        const QRect anchor = combo_ ? QRect(combo_->mapToGlobal(QPoint(0, 0)), combo_->size()) : QRect();
        if (anchor.contains(event->globalPosition().toPoint())) setAttribute(Qt::WA_NoMouseReplay);
        close();
        return;
    }
    QFrame::mousePressEvent(event);
}

bool LapPickerPopup::eventFilter(QObject* watched, QEvent* event) {
    if (watched == view_ && event->type() == QEvent::KeyPress) {
        switch (static_cast<QKeyEvent*>(event)->key()) {
            case Qt::Key_Return:
            case Qt::Key_Enter:
            case Qt::Key_Space:
                choose(view_->currentIndex());
                return true;
            case Qt::Key_Escape:
            case Qt::Key_Tab:
            case Qt::Key_Backtab:
                close();
                return true;
            default:
                break;
        }
    }
    return QFrame::eventFilter(watched, event);
}

// ── The closed control ─────────────────────────────────────────────────────

LapPickerCombo::LapPickerCombo(QWidget* parent) : QComboBox(parent) {
    setMaxVisibleItems(14);
    QAbstractItemModel* items = model();
    connect(items, &QAbstractItemModel::rowsInserted, this, [this] { scheduleFit(); });
    connect(items, &QAbstractItemModel::rowsRemoved, this, [this] { scheduleFit(); });
    connect(items, &QAbstractItemModel::modelReset, this, [this] { scheduleFit(); });
    connect(items, &QAbstractItemModel::dataChanged, this, [this] { scheduleFit(); });
}

void LapPickerCombo::setTextInset(int px) {
    textInset_ = px;
    scheduleFit();
    update();
}

void LapPickerCombo::showPopup() {
    if (popup_ || count() == 0) return;
    popup_ = new LapPickerPopup(this);
    connect(popup_, &QObject::destroyed, this, [this] { update(); });
    popup_->open();
    update();
}

void LapPickerCombo::hidePopup() {
    if (popup_) popup_->close();
}

void LapPickerCombo::scheduleFit() {
    if (fitPending_) return;
    fitPending_ = true;
    QTimer::singleShot(0, this, [this] {
        fitPending_ = false;
        fitWidth();
    });
}

int LapPickerCombo::labelWidth(int row) const {
    const QFontMetrics metrics = fontMetrics();
    int width = metrics.horizontalAdvance(QStringLiteral("Lap %1").arg(lapNumber(this, row)));
    const QString date = itemData(row, kLapRoleGroup).toString();
    if (!date.isEmpty()) width += metrics.horizontalAdvance(QStringLiteral(" · ")) + metrics.horizontalAdvance(date);
    return width;
}

// Sized for its longest label, so the control keeps its width from lap to lap.
void LapPickerCombo::fitWidth() {
    int text = 0;
    for (int row = 0; row < count(); ++row) text = std::max(text, labelWidth(row));
    if (text == 0) text = fontMetrics().horizontalAdvance(QStringLiteral("Lap 00"));
    QStyleOptionComboBox option;
    initStyleOption(&option);
    option.currentText.clear();
    const QSize content(text + textInset_ + 2, fontMetrics().height());
    const int width = style()->sizeFromContents(QStyle::CT_ComboBox, &option, content, this).width();
    if (width == width_) return;
    width_ = width;
    setFixedWidth(width_);
    updateGeometry();
}

QSize LapPickerCombo::sizeHint() const {
    QSize size = QComboBox::sizeHint();
    if (width_ > 0) size.setWidth(width_);
    return size;
}

QSize LapPickerCombo::minimumSizeHint() const {
    QSize size = QComboBox::minimumSizeHint();
    if (width_ > 0) size.setWidth(width_);
    return size;
}

void LapPickerCombo::drawLabel(QPainter& painter, const QRect& rect, int row) const {
    const bool enabled = isEnabled();
    const QPalette::ColorGroup group = enabled ? QPalette::Active : QPalette::Disabled;
    const QFontMetrics metrics = fontMetrics();
    const QString lap = QStringLiteral("Lap %1").arg(lapNumber(this, row));
    int x = rect.left();
    painter.setPen(isFileB(this, row) && enabled ? fileColor(false) : palette().color(group, QPalette::Text));
    painter.drawText(QRect(x, rect.top(), rect.right() - x + 1, rect.height()), Qt::AlignLeft | Qt::AlignVCenter, lap);
    const QString date = itemData(row, kLapRoleGroup).toString();
    if (date.isEmpty()) return;
    x += metrics.horizontalAdvance(lap);
    painter.setPen(palette().color(group, QPalette::PlaceholderText));
    painter.drawText(QRect(x, rect.top(), rect.right() - x + 1, rect.height()), Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral(" · ") + date);
}

void LapPickerCombo::paintEvent(QPaintEvent*) {
    QStylePainter painter(this);
    QStyleOptionComboBox option;
    initStyleOption(&option);
    option.currentText.clear();
    option.currentIcon = QIcon();
    if (popup_) option.state |= QStyle::State_On;
    painter.drawComplexControl(QStyle::CC_ComboBox, option);
    if (currentIndex() < 0) return;
    QRect field = style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, this);
    field.adjust(textInset_ + 1, 0, 0, 0);
    painter.setClipRect(field);
    drawLabel(painter, field, currentIndex());
}

// ── Items ──────────────────────────────────────────────────────────────────

void addSecondaryLapPickerItems(QComboBox* combo, const SessionModel& model) {
    const tnrp::PlaybackLapBlocksRow* catalog = model.secondaryReferenceCatalog();
    if (!combo || !catalog) return;
    // Two files: A's laps sit under A's date.
    const QString dateA = model.primaryReferenceDate().isEmpty() ? fileLabel(true) : model.primaryReferenceDate();
    for (int row = 0; row < combo->count(); ++row) {
        if (isFileB(combo, row)) continue;
        combo->setItemData(row, dateA, kLapRoleGroup);
        combo->setItemText(row, QStringLiteral("Lap %1 · %2").arg(lapNumber(combo, row)).arg(dateA));
    }
    QHash<int, int> times;
    for (const tnrp::LapMeta& lap : catalog->laps) times.insert(lap.lapNum, lap.lapTimeMs);
    const QString dateB = model.secondaryReferenceDate().isEmpty() ? fileLabel(false) : model.secondaryReferenceDate();
    for (const tnrp::LapBlockMeta& block : catalog->blocks) {
        if (block.lapNum <= 0) continue;
        combo->addItem(QStringLiteral("Lap %1 · %2").arg(block.lapNum).arg(dateB), kSecondaryReferenceLapBase + block.lapNum);
        const int row = combo->count() - 1;
        combo->setItemData(row, times.value(block.lapNum), kLapRoleTimeMs);
        combo->setItemData(row, block.lapNum == catalog->fastestLapNum, kLapRoleFastest);
        combo->setItemData(row, true, kLapRoleFileB);
        combo->setItemData(row, dateB, kLapRoleGroup);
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
