#pragma once

#include <QFrame>
#include <QHBoxLayout>
#include <QPointer>
#include <QWidget>

// A page's chart widget and, while a second file is open, its twin drawing
// file B beside it (Charts 1: A on the left, B on the right, a hairline
// between). With no twin it lays the primary widget out exactly as before.
class SplitChartHost : public QWidget {
public:
    explicit SplitChartHost(QWidget* primary, QWidget* parent = nullptr) : QWidget(parent) {
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(0);
        row->addWidget(primary, 1);
        divider_ = new QFrame(this);
        divider_->setFrameShape(QFrame::VLine);
        divider_->setFrameShadow(QFrame::Plain);
        divider_->setForegroundRole(QPalette::Mid);
        divider_->hide();
        row->addWidget(divider_);
    }

    // Takes ownership of `secondary`; nullptr removes (and deletes) the twin.
    void setSecondary(QWidget* secondary) {
        if (secondary_ == secondary) return;
        if (secondary_) secondary_->deleteLater();
        secondary_ = secondary;
        if (secondary_) {
            secondary_->setParent(this);
            static_cast<QHBoxLayout*>(layout())->addWidget(secondary_, 1);
            secondary_->show();
        }
        divider_->setVisible(secondary_ != nullptr);
    }
    QWidget* secondary() const { return secondary_; }

private:
    QFrame* divider_ = nullptr;
    QPointer<QWidget> secondary_;
};
