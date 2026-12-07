#pragma once

#include <QColor>
#include <QString>
#include <QVector>
#include <QWidget>

#include <optional>

#include <tnrp/control_rows.h>

// The tyre rack with two files open (Electron's TyreRack · FileRackSection ·
// TyreRing): one shelf per file, file A's above file B's. Each shelf has the
// file's date written sideways beside a rule, then its sets split evenly over
// two rows on columns shared by both files, each row with its compound
// stripes, set numbers and rings. A ring's coloured arc is the tread left
// (100 − wear), its centre the laps of life left, under it the status and the
// wear; a blue outer ring marks the fitted set, returned sets are faded.
class TyreRackWidget : public QWidget {
public:
    struct Shelf {
        QString date;
        QColor color;
        std::optional<tnrp::TyreSetsRow> sets;
    };

    explicit TyreRackWidget(QWidget* parent = nullptr);
    void setShelves(const QVector<Shelf>& shelves);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVector<Shelf> shelves_;
};
