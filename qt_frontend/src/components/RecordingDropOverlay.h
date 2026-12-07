#pragma once

#include <QString>
#include <QWidget>

// Shown over the pages while a recording is dragged onto the window: an Open
// target (replaces file A) and, once a recording is open, a Compare target
// (opens it as file B). It takes no events itself; the main window passes it
// the drag position and asks which target is under it.
class RecordingDropOverlay : public QWidget {
public:
    enum class Target { None, Open, Compare };

    explicit RecordingDropOverlay(QWidget* parent);

    // `openName`: the open recording's short name, or empty when none is open
    // (then only Open is offered).
    void begin(const QString& fileName, const QString& openName);
    void hover(const QPoint& position);
    Target targetAt(const QPoint& position) const;
    void end();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString fileName_;
    QString openName_;
    Target hovered_ = Target::None;

    QRect openRect() const;
    QRect compareRect() const;
    bool compareOffered() const { return !openName_.isEmpty(); }
};
