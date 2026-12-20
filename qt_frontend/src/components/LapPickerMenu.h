#pragma once

#include <QStyledItemDelegate>

class QComboBox;
class SessionModel;
struct LapBlock;

// The Selected-lap menus (Electron's lapPickerMenu), in the chart headers and
// the tool bar: one row per lap — lap · time · compound · check — with the
// fastest lap's time in purple. The closed control reads "Lap N" (the item
// text) and the item data is the lap number.
namespace tnr {

class LapPickerDelegate final : public QStyledItemDelegate {
public:
    explicit LapPickerDelegate(QComboBox* combo);

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
    QComboBox* combo_;
};

// The width a lap menu's open list needs for its rows.
constexpr int kLapPickerMenuWidth = 190;

// Adds one lap's row: its number, time, the fastest flag and the compound it
// finished on (the last status sample the lap holds, when any).
void addLapPickerItem(QComboBox* combo, const LapBlock& lap, int fastestLapNum);

// File B's laps after A's, while B's laps are Selected laps (a race file A
// against a non-race file B, SessionModel::setSecondaryReference): each reads
// "Lap N · <B's date>" with its number in B's colour, and its item data is
// kSecondaryReferenceLapBase + N. Nothing without them.
void addSecondaryLapPickerItems(QComboBox* combo, const SessionModel& model);

} // namespace tnr
