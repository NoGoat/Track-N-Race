#include "PlaybackController.h"
#include "TnrdPlayer.h"
#include "SessionModel.h"
#include "EngineSink.h"
#include "IconUtils.h"
#include "components/CardColors.h"

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QSizePolicy>
#include <QSlider>
#include <QStyle>
#include <QWheelEvent>
#include <QFont>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <functional>
#include <cmath>

namespace {

QIcon playPauseIcon(bool playing, QWidget* w, const QColor& tint) {
    return adaptThemeIcon(
        QIcon::fromTheme(playing ? QIcon::ThemeIcon::MediaPlaybackPause
                                 : QIcon::ThemeIcon::MediaPlaybackStart),
        tint,
        w->style()->standardIcon(playing ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
}

// No bundled SVG for these — prefer the OS/desktop theme icon (tinted to the
// foreground on Windows so the monochrome Breeze icons stay visible in dark
// mode), and fall back to Qt's own built-in standard-pixmap icon.
QIcon closeRecordingIcon(QWidget* w) {
    return adaptThemeIcon(
        QIcon::fromTheme("window-close", QIcon::fromTheme("process-stop")),
        w->palette().color(QPalette::WindowText),
        w->style()->standardIcon(QStyle::SP_DialogCloseButton));
}

QIcon seekBackwardIcon(QWidget* w, const QColor& tint) {
    return adaptThemeIcon(
        QIcon::fromTheme("media-seek-backward", QIcon::fromTheme("go-previous")),
        tint,
        w->style()->standardIcon(QStyle::SP_MediaSeekBackward));
}

QIcon seekForwardIcon(QWidget* w, const QColor& tint) {
    return adaptThemeIcon(
        QIcon::fromTheme("media-seek-forward", QIcon::fromTheme("go-next")),
        tint,
        w->style()->standardIcon(QStyle::SP_MediaSeekForward));
}

QIcon exportIcon(QWidget* w, const QColor& tint) {
    return adaptThemeIcon(
        QIcon::fromTheme("document-save", QIcon::fromTheme("document-export")),
        tint,
        w->style()->standardIcon(QStyle::SP_DialogSaveButton));
}

// QSlider's click behaviour is style-dependent: Windows' native style jumps the
// handle straight to the clicked position, but Linux styles (Breeze, Fusion,
// GTK) treat a groove click as a page step in that direction instead — hence
// the playback bar "jumping by a few seconds" instead of seeking to the click.
// Override to always seek to the clicked position, and ignore the wheel so
// scrolling over the bar doesn't nudge playback either.
class ScrubSlider : public QSlider {
public:
    using QSlider::QSlider;
protected:
    // Handled entirely ourselves rather than delegating to QSlider's built-in
    // press/move handling, whose drag-tracking only engages for clicks that
    // land exactly on the handle — clicking the groove wouldn't let a drag
    // that started there continue to track the cursor.
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) { QSlider::mousePressEvent(e); return; }
        dragging_ = true;
        seekToPos(e->pos().x());
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (!dragging_) { QSlider::mouseMoveEvent(e); return; }
        seekToPos(e->pos().x());
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (!dragging_) { QSlider::mouseReleaseEvent(e); return; }
        dragging_ = false;
        // The drag's seeks are throttled, so the final position may fall inside a
        // throttle window; signal release so the handler can commit an
        // authoritative seek to the exact drop point.
        emit sliderReleased();
        e->accept();
    }
    void wheelEvent(QWheelEvent* e) override { e->ignore(); }
private:
    void seekToPos(int x) {
        const double ratio = qBound(0.0, double(x) / qMax(1, width()), 1.0);
        setValue(minimum() + qRound(ratio * (maximum() - minimum())));
    }
    bool dragging_ = false;
};

// Formats playback time as M:SS.mmm (Electron's fmtLap).
QString fmtTime(float s) {
    if (!std::isfinite(s) || s < 0.0f) s = 0.0f;
    const int m = int(s / 60.0f);
    return QString("%1:%2").arg(m).arg(double(s) - m * 60.0, 6, 'f', 3, QChar('0'));
}

} // namespace

// The lap-synced timeline (Electron's MergedLapTrack): one segment per merged
// lap, hatched where only one file has the lap; the played part tinted in file
// A's colour; the playhead a dot. Clicking or dragging seeks the merged clock.
class MergedTimelineBar : public QWidget {
public:
    explicit MergedTimelineBar(QWidget* parent) : QWidget(parent) {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(18);
        setCursor(Qt::PointingHandCursor);
        setMouseTracking(true);
    }
    std::function<void(double)> onSeek;

    void setTimeline(const tnrp::MergedLapTimelineRow* timeline) { timeline_ = timeline; update(); }
    void setTime(double time) {
        if (time == time_) return;
        time_ = time;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        if (!timeline_ || timeline_->total <= 0.0) return;
        QPainter p(this);
        const double pad = 8.0, inner = std::max(1.0, width() - 2 * pad);
        const double total = timeline_->total;
        // The recording's colour: file A's, or B's while a race file B leads.
        const QColor fileA = tnr::fileColor(true);
        const QColor panel = palette().color(QPalette::Window);
        auto mix = [&](const QColor& a, const QColor& b, double t) {
            return QColor::fromRgbF(a.redF() * t + b.redF() * (1 - t), a.greenF() * t + b.greenF() * (1 - t),
                                    a.blueF() * t + b.blueF() * (1 - t));
        };
        const QColor upcoming = mix(fileA, panel, 0.14), played = mix(fileA, panel, 0.30);
        QBrush hatch(mix(palette().color(QPalette::PlaceholderText), panel, 0.45), Qt::BDiagPattern);
        const double playheadX = pad + std::clamp(time_ / total, 0.0, 1.0) * inner;
        const int y = height() / 2 - 3;
        for (const tnrp::MergedSegment& segment : timeline_->segments) {
            const double x0 = pad + segment.start / total * inner;
            const double x1 = pad + (segment.start + segment.duration) / total * inner - 2.0;
            if (x1 <= x0) continue;
            const QRectF box(x0, y, x1 - x0, 6);
            // A compare-only file never plays, so its absence is not a gap.
            if (timeline_->compare_only.empty() && (!segment.a || !segment.b)) {
                p.fillRect(box, hatch);
                continue;
            }
            p.fillRect(box, upcoming);
            if (playheadX > x0) p.fillRect(QRectF(x0, y, std::min(x1, playheadX) - x0, 6), played);
        }
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        // The playhead takes the colour of the file the timeline follows.
        p.setBrush(timeline_->lead == "b" ? tnr::fileColor(false) : fileA);
        p.drawEllipse(QPointF(playheadX, height() / 2.0), 6, 6);
    }
    void mousePressEvent(QMouseEvent* e) override { seekAt(e->position().x()); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) seekAt(e->position().x());
        if (timeline_ && timeline_->total > 0.0) {
            const double t = std::clamp((e->position().x() - 8.0) / std::max(1.0, width() - 16.0), 0.0, 1.0) * timeline_->total;
            const auto position = tnrp::mergedPositionAt(*timeline_, t);
            const tnrp::MergedSegment& segment = timeline_->segments[position.segment];
            QString tip = segment.kind == "lap" ? QStringLiteral("Lap %1").arg(segment.lap_num)
                          : segment.kind == "pre" ? QStringLiteral("Before lap 1") : QStringLiteral("After the race");
            if (segment.kind == "lap" && timeline_->compare_only.empty()) {
                if (!segment.b) tip += QStringLiteral(" · not in file B");
                else if (!segment.a) tip += QStringLiteral(" · not in file A");
            }
            setToolTip(tip);
        }
    }

private:
    static bool isDark() { return QApplication::palette().color(QPalette::Window).lightness() < 128; }
    void seekAt(double x) {
        if (!timeline_ || !onSeek || timeline_->total <= 0.0) return;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - lastSeekMs_ < 50) return;   // Electron's 20 Hz scrub cadence
        lastSeekMs_ = now;
        onSeek(std::clamp((x - 8.0) / std::max(1.0, width() - 16.0), 0.0, 1.0) * timeline_->total);
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        lastSeekMs_ = 0;
        seekAt(e->position().x());
    }
    const tnrp::MergedLapTimelineRow* timeline_ = nullptr;
    double time_ = 0.0;
    qint64 lastSeekMs_ = 0;
};

PlaybackController::PlaybackController(SessionModel* model, tnrp::Engine* engine, QWidget* barParent)
    : QObject(barParent), model_(model)
{
    player_ = new TnrdPlayer(engine, this);
    connect(player_, &TnrdPlayer::analysisLapDecoded,
            this, &PlaybackController::analysisLapDataReady);
    bar_ = new QWidget(barParent);
    bar_->setAutoFillBackground(true);
    {
        QPalette pal = bar_->palette();
        pal.setColor(QPalette::Window, barParent->palette().color(QPalette::Window));
        bar_->setPalette(pal);
    }
    bar_->setFixedHeight(48);
    auto* pbLayout = new QHBoxLayout(bar_);
    pbLayout->setContentsMargins(12, 0, 12, 0);
    pbLayout->setSpacing(10);

    const QColor iconTint = barParent->palette().color(QPalette::Text);

    seekBackBtn_ = new QPushButton(bar_);
    seekBackBtn_->setIcon(seekBackwardIcon(bar_, iconTint));
    seekBackBtn_->setIconSize(QSize(20, 20));
    seekBackBtn_->setFixedSize(34, 34);
    seekBackBtn_->setFlat(true);
    seekBackBtn_->setToolTip("Skip Backward 5s");
    pbLayout->addWidget(seekBackBtn_);

    playBtn_ = new QPushButton(bar_);
    playBtn_->setIcon(playPauseIcon(false, bar_, iconTint));
    playBtn_->setIconSize(QSize(20, 20));
    playBtn_->setFixedSize(34, 34);
    playBtn_->setFlat(true);
    pbLayout->addWidget(playBtn_);

    seekFwdBtn_ = new QPushButton(bar_);
    seekFwdBtn_->setIcon(seekForwardIcon(bar_, iconTint));
    seekFwdBtn_->setIconSize(QSize(20, 20));
    seekFwdBtn_->setFixedSize(34, 34);
    seekFwdBtn_->setFlat(true);
    seekFwdBtn_->setToolTip("Skip Forward 5s");
    pbLayout->addWidget(seekFwdBtn_);

    // Electron's tracker: current time · slider · total time.
    timeLabel_ = new QLabel(fmtTime(0), bar_);
    timeLabel_->setForegroundRole(QPalette::PlaceholderText);
    pbLayout->addWidget(timeLabel_);

    slider_ = new ScrubSlider(Qt::Horizontal, bar_);
    slider_->setRange(0, 1000);
    slider_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    pbLayout->addWidget(slider_);
    mergedBar_ = new MergedTimelineBar(bar_);
    mergedBar_->hide();
    mergedBar_->onSeek = [this](double t) { if (player_) player_->seekMerged(t); };
    pbLayout->addWidget(mergedBar_);

    totalLabel_ = new QLabel(fmtTime(0), bar_);
    totalLabel_->setForegroundRole(QPalette::PlaceholderText);
    pbLayout->addWidget(totalLabel_);

    // Lap picker shows the current lap number ("—" between laps), as Electron.
    lapCombo_ = new QComboBox(bar_);
    lapCombo_->addItem(QString::fromUtf8("—"), -1.0f);
    lapCombo_->setToolTip("Lap");
    pbLayout->addWidget(lapCombo_);

    speedCombo_ = new QComboBox(bar_);
    speedCombo_->addItem("0.25×", 0.25f);
    speedCombo_->addItem("0.5×",  0.5f);
    speedCombo_->addItem("1×",    1.0f);
    speedCombo_->addItem("2×",    2.0f);
    speedCombo_->addItem("4×",    4.0f);
    speedCombo_->setCurrentIndex(2);
    pbLayout->addWidget(speedCombo_);

    // A normal (non-flat) button so it reads as a real "Export" action; icon-only by
    // default, gaining an "Export to Parquet" label when the toolbar's labels option is
    // on (see setShowLabels). The actual save dialog + off-thread export live in
    // MainWindow (mirrors the Electron renderer→main split), reached via exportRequested().
    exportBtn_ = new QPushButton(bar_);
    exportBtn_->setIcon(exportIcon(bar_, iconTint));
    exportBtn_->setIconSize(QSize(20, 20));
    exportBtn_->setToolTip("Export to Parquet");
    pbLayout->addWidget(exportBtn_);

    // A normal (non-flat) button so it reads as a real "Close" action; icon-only by
    // default, gaining a "Close File" label when the toolbar's labels option is on
    // (see setShowLabels). setShowLabels(false) below sets the compact square size.
    closeRecBtn_ = new QPushButton(bar_);
    closeRecBtn_->setIcon(closeRecordingIcon(bar_));
    closeRecBtn_->setIconSize(QSize(20, 20));
    closeRecBtn_->setToolTip("Close File");
    pbLayout->addWidget(closeRecBtn_);
    setShowLabels(false);

    bar_->hide();

    sep_ = new QFrame(barParent);
    sep_->setFrameShape(QFrame::HLine);
    sep_->setFrameShadow(QFrame::Sunken);
    sep_->hide();

    connect(player_, &TnrdPlayer::loadingStarted, this, &PlaybackController::loadingStarted);
    connect(player_, &TnrdPlayer::loadFailed, this, [this](const QString& reason) {
        loadedPath_.clear();
        emit loadFailed(reason);
    });

    connect(player_, &TnrdPlayer::loaded, this, [this](const tnrp::HeaderRow& hdr) {
        if (model_) model_->clear();
        tnrdVersion_.clear();
        originalPlaybackDriverIndex_ = -1;
        currentPlaybackDriverIndex_ = -1;
        playbackDriverMetadataReady_ = false;
        playbackDriverCatalog_.clear();
        playbackLapCatalog_ = {};
        emit playbackDriverCatalogChanged();
        sep_->show();
        bar_->show();
        playBtn_->setIcon(playPauseIcon(false, bar_, bar_->palette().color(QPalette::Text)));
        lastPlaying_ = false;
        slider_->setValue(0);
        speedCombo_->setCurrentIndex(2); // reset to 1×
        player_->setSpeed(1.0f);
        emit entered(hdr, player_->currentTime());
    });

    connect(player_, &TnrdPlayer::lapBlocksReady, this,
            [this](const tnrp::PlaybackLapBlocksRow& blocks) {
        tnrdVersion_ = QString::fromStdString(blocks.tnrdVersion);
        currentPlaybackDriverIndex_ = blocks.playbackDriverIndex;
        playbackDriverCatalog_ = blocks.analysisDrivers;
        playbackLapCatalog_ = blocks;
        if (!playbackDriverMetadataReady_) {
            originalPlaybackDriverIndex_ = blocks.playbackDriverIndex;
            if (originalPlaybackDriverIndex_ < 0) {
                const auto original = std::find_if(
                    blocks.analysisDrivers.cbegin(), blocks.analysisDrivers.cend(),
                    [](const tnrp::AnalysisDriverLapCatalog& driver) {
                        return driver.isPlayer;
                    });
                if (original != blocks.analysisDrivers.cend())
                    originalPlaybackDriverIndex_ = original->driverIndex;
            }
            playbackDriverMetadataReady_ = true;
        }
        if (model_) model_->setPlaybackCatalog(blocks);
        rebuildLapCombo();
        lastActiveLapNum_ = -1;
        emit playbackDriverCatalogChanged();
        emit lapCatalogInstalled();
    });

    connect(player_, &TnrdPlayer::historyDecoded, this,
            [this](const std::shared_ptr<PlaybackHistoryBatch>& batch) {
        if (!batch || !model_) return;
        model_->installPlaybackHistory(std::move(batch->data), std::move(batch->progress),
                                       std::move(batch->lapDetails),
                                       batch->authoritativeSeek, batch->isolatedLapRequest,
                                       batch->rowTypeMask,
                                       batch->historyStart, batch->lapNum);
        if (batch->authoritativeSeek) {
            emit historyInstalled(batch->requestId);
            player_->completeSeek(batch->requestId);
        }
    });

    connect(player_, &TnrdPlayer::seeked, this, &PlaybackController::seeked);
    connect(player_, &TnrdPlayer::seekStarted, this, &PlaybackController::seekStarted);
    connect(player_, &TnrdPlayer::driverRestrictionChanged,
            this, &PlaybackController::driverRestrictionChanged);

    connect(player_, &TnrdPlayer::stateChanged, this,
            [this](bool playing, float cur, float total, float /*speed*/) {
        displayTime_ = cur;
        displayTotal_ = total;
        // Charts receive the full-rate imperative cursor. Transport cosmetics are
        // deliberately limited to 10 Hz unless playback state changed.
        emit timeChanged(player_->currentTime());
        int activeLapNum = -1;
        if (model_) {
            if (const LapBlock* lap = model_->data().lapAtTime(player_->currentTime()))
                activeLapNum = lap->lapNum;
        }
        if (activeLapNum != lastActiveLapNum_) {
            lastActiveLapNum_ = activeLapNum;
            emit activeLapChanged(activeLapNum);
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const bool structural = playing != lastPlaying_ || cur <= 0.0f || cur >= total;
        if (!structural && now - lastTransportUiMs_ < 100) return;
        lastTransportUiMs_ = now;
        if (playing != lastPlaying_) {
            playBtn_->setIcon(playPauseIcon(playing, bar_, bar_->palette().color(QPalette::Text)));
            lastPlaying_ = playing;
        }
        if (mergedTimeline_) {
            refreshMergedTransport();
            return;
        }
        if (total > 0.0f) {
            seekerUpdating_ = true;
            slider_->setValue((int)(cur / total * 1000.0f));
            seekerUpdating_ = false;
        }
        QString current = fmtTime(cur);
        if (density_ == tnr::DensityMode::Spacious && total > 0.0f)
            current += QString(" (%1%)").arg(qRound(qBound(0.0f, cur / total, 1.0f) * 100.0f));
        timeLabel_->setText(current);
        totalLabel_->setText(fmtTime(total));
        if (model_ && lapCombo_) {
            const LapBlock* currentLap = model_->data().lapAtTime(player_->currentTime());
            if (currentLap) {
                for (int i = 1; i < lapCombo_->count(); ++i) {
                    if (lapCombo_->itemData(i).toFloat() == currentLap->startSessionTime) {
                        if (lapCombo_->currentIndex() != i) {
                            lapCombo_->blockSignals(true);
                            lapCombo_->setCurrentIndex(i);
                            lapCombo_->blockSignals(false);
                        }
                        break;
                    }
                }
            } else {
                if (lapCombo_->currentIndex() != 0) {
                    lapCombo_->blockSignals(true);
                    lapCombo_->setCurrentIndex(0);
                    lapCombo_->blockSignals(false);
                }
            }
        }
    });

    connect(player_, &TnrdPlayer::finished, this, [this] {
        playBtn_->setIcon(playPauseIcon(false, bar_, bar_->palette().color(QPalette::Text)));
        lastPlaying_ = false;
    });

    connect(player_, &TnrdPlayer::closed, this, [this] {
        if (model_) model_->clear();
        lastActiveLapNum_ = -1;
        loadedPath_.clear();
        tnrdVersion_.clear();
        originalPlaybackDriverIndex_ = -1;
        currentPlaybackDriverIndex_ = -1;
        playbackDriverMetadataReady_ = false;
        playbackDriverCatalog_.clear();
        playbackLapCatalog_ = {};
        emit playbackDriverCatalogChanged();
        sep_->hide();
        bar_->hide();
        emit exited();
    });

    connect(seekBackBtn_, &QPushButton::clicked, this, [this] {
        if (mergedTimeline_) return stepMergedLap(-1);
        player_->seekToTime(player_->currentTime() - 5.0f);
    });

    connect(playBtn_, &QPushButton::clicked, this, [this] {
        if (player_->isPlaying()) player_->pause();
        else player_->play();
    });

    connect(seekFwdBtn_, &QPushButton::clicked, this, [this] {
        if (mergedTimeline_) return stepMergedLap(1);
        player_->seekToTime(player_->currentTime() + 5.0f);
    });

    connect(slider_, &QSlider::valueChanged, this, [this](int val) {
        if (seekerUpdating_) return;
        // Leading-edge throttle: the handle already tracks the cursor via setValue
        // on every drag event, but the seek itself is heavy (per-row disk reads in
        // the reader snapshot + JSON parse of the big 20-car rows). Running it on
        // every mouse-move floods the UI thread and makes scrubbing lag, so cap it
        // to Electron's 20 Hz cadence. The exact drop point is committed on
        // sliderReleased.
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - lastSeekMs_ < 50) return;
        lastSeekMs_ = now;
        player_->seek(val / 1000.0f);
    });

    connect(slider_, &QSlider::sliderReleased, this, [this] {
        // Authoritative final seek: lands the playhead exactly where the drag ended,
        // even if the last move fell inside a throttle window.
        lastSeekMs_ = QDateTime::currentMSecsSinceEpoch();
        player_->seek(slider_->value() / 1000.0f);
    });

    connect(speedCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        player_->setSpeed(speedCombo_->itemData(idx).toFloat());
    });

    connect(lapCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx > 0 && mergedTimeline_) {
            player_->seekMerged(lapCombo_->itemData(idx).toDouble());
            return;
        }
        if (idx > 0) {
            float targetTime = lapCombo_->itemData(idx).toFloat();
            if (targetTime >= 0) {
                player_->seekToTime(targetTime);
            }
        }
    });

    connect(exportBtn_, &QPushButton::clicked, this, [this] {
        emit exportRequested();
    });

    connect(closeRecBtn_, &QPushButton::clicked, this, [this] {
        player_->close();
    });
}

PlaybackController::~PlaybackController() { shutdown(); }

void PlaybackController::setShowLabels(bool on) {
    if (!closeRecBtn_) return;
    closeRecBtn_->setText(on ? "Close File" : QString());
    if (on) {
        // Let the button size to icon + label.
        closeRecBtn_->setMinimumSize(0, 34);
        closeRecBtn_->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    } else {
        // Compact square, icon-only.
        closeRecBtn_->setFixedSize(34, 34);
    }

    if (!exportBtn_) return;
    exportBtn_->setText(on ? "Export to Parquet" : QString());
    if (on) {
        exportBtn_->setMinimumSize(0, 34);
        exportBtn_->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    } else {
        exportBtn_->setFixedSize(34, 34);
    }
}

void PlaybackController::setDensityMode(tnr::DensityMode mode) {
    density_ = mode;
    const bool compact = mode == tnr::DensityMode::Compact;
    const bool spacious = mode == tnr::DensityMode::Spacious;
    bar_->setFixedHeight(compact ? 38 : spacious ? 62 : 48);
    if (auto* layout = qobject_cast<QHBoxLayout*>(bar_->layout())) {
        layout->setContentsMargins(spacious ? 16 : compact ? 8 : 12, 0,
                                   spacious ? 16 : compact ? 8 : 12, 0);
        layout->setSpacing(compact ? 6 : spacious ? 14 : 10);
    }
    const int button = compact ? 28 : spacious ? 42 : 34;
    const int icon = compact ? 16 : spacious ? 24 : 20;
    for (QPushButton* control : {seekBackBtn_, playBtn_, seekFwdBtn_}) {
        control->setFixedSize(button, button);
        control->setIconSize(QSize(icon, icon));
    }
    exportBtn_->setIconSize(QSize(icon, icon));
    closeRecBtn_->setIconSize(QSize(icon, icon));
    const bool labels = !closeRecBtn_->text().isEmpty();
    if (!labels) {
        exportBtn_->setFixedSize(button, button);
        closeRecBtn_->setFixedSize(button, button);
    } else {
        exportBtn_->setMinimumHeight(button);
        closeRecBtn_->setMinimumHeight(button);
    }
    QFont font = timeLabel_->font();
    font.setPointSize(compact ? 8 : spacious ? 11 : 9);
    font.setFeature(QFont::Tag("tnum"), 1);
    font.setBold(spacious);
    timeLabel_->setFont(font);
    totalLabel_->setFont(font);
    timeLabel_->setForegroundRole(spacious ? QPalette::WindowText : QPalette::PlaceholderText);
    lapCombo_->setMinimumHeight(compact ? 26 : spacious ? 38 : 32);
    speedCombo_->setMinimumHeight(compact ? 26 : spacious ? 38 : 32);
}

void PlaybackController::load(const QString& path) {
    loadedPath_ = path;
    player_->load(path);
}

float PlaybackController::currentTime() const {
    return player_->currentTime();
}

void PlaybackController::seekToDisplayTime(float seconds) {
    if (!player_ || displayTotal_ <= 0.0f) return;
    lastSeekMs_ = QDateTime::currentMSecsSinceEpoch();
    // The scrubber's own mapping: slider position = displayed time / total.
    player_->seek(qBound(0.0f, seconds / displayTotal_, 1.0f));
}

void PlaybackController::play() {
    if (player_) player_->play();
}

void PlaybackController::pause() {
    if (player_) player_->pause();
}

bool PlaybackController::handleControlRow(const QByteArray& json) {
    return player_ && player_->handleControlRow(json);
}

void PlaybackController::handleSeekFlush(const std::shared_ptr<EngineSeekFlush>& flush) {
    if (player_) player_->handleSeekFlush(flush);
}

void PlaybackController::setDataRequirements(uint32_t streamMask,
                                             uint32_t historyMask,
                                             float windowSeconds,
                                             std::vector<uint8_t> v6Types,
                                             std::vector<uint8_t> v6HistoryTypes) {
    // Lap progress is a coordinate dependency of every retained chart family,
    // but is unnecessary for state/table-only pages. Its V6 type (24, lap
    // timing) follows the lap family into the V6 type lists.
    const uint32_t effectiveHistory = historyMask == 0
        ? 0u : historyMask | (1u << 4);
    if (effectiveHistory) {
        v6Types.push_back(24);
        v6HistoryTypes.push_back(24);
    }
    const auto normalize = [](std::vector<uint8_t>& types) {
        std::sort(types.begin(), types.end());
        types.erase(std::unique(types.begin(), types.end()), types.end());
    };
    normalize(v6Types);
    normalize(v6HistoryTypes);
    if (model_) model_->retainPlaybackHistoryMask(effectiveHistory);
    if (player_) player_->setDataRequirements(streamMask, effectiveHistory, windowSeconds,
                                              std::move(v6Types), std::move(v6HistoryTypes));
}

void PlaybackController::requestLapData(int lapNum, uint32_t rowTypeMask) {
    if (player_) player_->requestLapData(lapNum, rowTypeMask | (1u << 4));
}

void PlaybackController::requestAnalysisLapData(uint64_t generation, int driverIndex,
                                                int lapNum, uint32_t rowTypeMask) {
    if (player_)
        player_->requestAnalysisLapData(generation, driverIndex, lapNum,
                                        rowTypeMask | (1u << 4));
}

void PlaybackController::selectPlaybackDriver(int driverIndex, bool useRecordedRows) {
    if (player_) player_->selectDriver(driverIndex, useRecordedRows);
}

void PlaybackController::setFocusDriver(int driverIndex) {
    if (player_) player_->setFocusDriver(driverIndex);
}

void PlaybackController::rebuildCurrentCursor() {
    if (player_) player_->seekToTime(player_->currentTime());
}

void PlaybackController::setEngine(tnrp::Engine* engine) {
    if (player_) player_->setEngine(engine);
}

void PlaybackController::quiesce() {
    if (player_) player_->quiesce();
}

void PlaybackController::shutdown() {
    if (player_) player_->shutdown();
}

// ── Lap-synced playback (second file) ──────────────────────────────────────

void PlaybackController::rebuildLapCombo() {
    if (!lapCombo_) return;
    lapCombo_->blockSignals(true);
    lapCombo_->clear();
    lapCombo_->addItem(QString::fromUtf8("—"), -1.0f);
    if (mergedTimeline_) {
        // One entry per merged lap; its data is the lap's merged start.
        for (const tnrp::MergedSegment& segment : mergedTimeline_->segments)
            if (segment.kind == "lap")
                lapCombo_->addItem(QStringLiteral("Lap %1").arg(segment.lap_num), segment.start);
    } else if (model_) {
        for (const LapBlock& lap : model_->data().laps)
            if (lap.lapNum > 0)   // lap 0 is the formation lap
                lapCombo_->addItem(QString::number(lap.lapNum), lap.startSessionTime);
    }
    lapCombo_->setCurrentIndex(0);
    lapCombo_->blockSignals(false);
}

void PlaybackController::setMergedTimeline(std::optional<tnrp::MergedLapTimelineRow> timeline) {
    if (timeline && timeline->segments.empty()) timeline.reset();
    mergedTimeline_ = timeline;
    if (player_) player_->setMergedTimeline(std::move(timeline));
    const bool merged = mergedTimeline_.has_value();
    slider_->setVisible(!merged);
    totalLabel_->setVisible(!merged);
    mergedBar_->setVisible(merged);
    mergedBar_->setTimeline(merged ? &*mergedTimeline_ : nullptr);
    seekBackBtn_->setToolTip(merged ? QStringLiteral("Previous lap") : QStringLiteral("Skip Backward 5s"));
    seekFwdBtn_->setToolTip(merged ? QStringLiteral("Next lap") : QStringLiteral("Skip Forward 5s"));
    rebuildLapCombo();
    if (merged) refreshMergedTransport();
}

std::optional<double> PlaybackController::mergedTime() const {
    if (!mergedTimeline_ || !player_) return std::nullopt;
    if (auto t = player_->mergedTime()) return t;
    return tnrp::mergedTimeForA(*mergedTimeline_, player_->currentTime());
}

void PlaybackController::refreshMergedTransport() {
    if (!mergedTimeline_) return;
    const double t = mergedTime().value_or(0.0);
    mergedBar_->setTime(t);
    const auto position = tnrp::mergedPositionAt(*mergedTimeline_, t);
    // Time into the merged lap, as Electron's readout ("0:09.0").
    const int tenths = qMax(0, qRound(position.offset * 10.0));
    timeLabel_->setText(QStringLiteral("%1:%2.%3").arg(tenths / 600).arg((tenths / 10) % 60, 2, 10, QChar('0')).arg(tenths % 10));
    const tnrp::MergedSegment& segment = mergedTimeline_->segments[position.segment];
    int index = 0;
    if (segment.kind == "lap") index = lapCombo_->findData(segment.start);
    if (index >= 0 && lapCombo_->currentIndex() != index) {
        lapCombo_->blockSignals(true);
        lapCombo_->setCurrentIndex(index);
        lapCombo_->blockSignals(false);
    }
}

void PlaybackController::stepMergedLap(int direction) {
    if (!mergedTimeline_ || !player_) return;
    const auto position = tnrp::mergedPositionAt(*mergedTimeline_, mergedTime().value_or(0.0));
    long index = long(position.segment);
    // Back: to this lap's start, or the previous lap's when already near it.
    if (direction < 0) index = position.offset > 2.0 ? index : index - 1;
    else index += 1;
    index = std::clamp(index, 0L, long(mergedTimeline_->segments.size()) - 1);
    player_->seekMerged(mergedTimeline_->segments[size_t(index)].start);
}
