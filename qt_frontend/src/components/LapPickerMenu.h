#pragma once

#include <QComboBox>
#include <QPointer>

class SessionModel;
struct LapBlock;

// The Selected-lap menus (Electron's lapPickerMenu), in the chart headers and
// the tool bar: one row per lap — lap · time · compound · check — with the
// fastest lap's time in purple. With two files open each file's laps sit under
// its header (dot, date, lap count), which stays pinned at the top while its
// laps scroll and is pushed off by the next file's. The closed control reads
// "Lap N", with the file's date beside it when two files are open; B's laps
// keep B's colour. The item data is the lap number.
namespace tnr {

class LapPickerPopup;

class LapPickerCombo final : public QComboBox {
public:
    explicit LapPickerCombo(QWidget* parent = nullptr);

    // Extra room before the closed control's label (frameless header controls).
    void setTextInset(int px);

    void showPopup() override;
    void hidePopup() override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    friend class LapPickerPopup;
    void scheduleFit();
    void fitWidth();
    int labelWidth(int row) const;
    void drawLabel(QPainter& painter, const QRect& rect, int row) const;

    QPointer<LapPickerPopup> popup_;
    int textInset_ = 0;
    int width_ = 0;
    bool fitPending_ = false;
};

// Adds one lap's row: its number, time, the fastest flag and the compound it
// finished on (the last status sample the lap holds, when any).
void addLapPickerItem(QComboBox* combo, const LapBlock& lap, int fastestLapNum);

// File B's laps after A's, while B's laps are Selected laps (SessionModel::
// setSecondaryReference): the menu then groups each file's laps under its
// date, and B's item data is kSecondaryReferenceLapBase + N. Nothing without them.
void addSecondaryLapPickerItems(QComboBox* combo, const SessionModel& model);

} // namespace tnr
