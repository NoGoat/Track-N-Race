#include "MainWindow.h"
#include "RpmAxis.h"

#include <cmath>
#include "AppToolbar.h"
#include "PlaybackController.h"
#include "SessionModel.h"
#include "EngineSink.h"
#include "PairStateVault.h"
#include "Labels.h"
#include "components/EditOverviewLayoutDialog.h"
#include "components/SeekLoadingOverlay.h"
#include "components/EditInputLayoutDialog.h"
#include "components/EditPowerLayoutDialog.h"
#include "components/EditMiscLayoutDialog.h"
#include "components/EditSessionLayoutDialog.h"
#include "components/EditTrendsLayoutDialog.h"
#include "components/EditDamageLayoutDialog.h"
#include "components/OverviewPage.h"
#include "components/analysis/AnalysisPage.h"
#include "components/StandingsPage.h"
#include "components/DriverLapsDialog.h"
#include <QPointer>
#include <QThreadPool>
#include "components/SessionPage.h"
#include "components/TyresPage.h"
#include "components/InputPage.h"
#include "components/PowerPage.h"
#include "components/MiscPage.h"
#include "components/StrategyPage.h"
#include "components/TrendsPage.h"
#include "components/SplitChartHost.h"
#include "components/DamagePage.h"
#include "components/SettingsDialog.h"
#include "components/FirstTimeSetup.h"
#include "components/TrackMapWidget.h"
#include "components/ChartView.h"   // ChartView::reapplyRenderSettings (chart GPU settings)
#include "components/ToastEvents.h"
#include "components/Toast.h"
#include "components/ToastHost.h"
#include "components/ParquetExportWorker.h"
#include "BreezePalette.h"
#include "IconUtils.h"   // setApplicationStyle (style swap in setStyleName)
#include "PresentationScheduler.h"
#include "TrackMapService.h"
#include "UpdateChecker.h"
#include "SecondaryFile.h"
#include "SecondaryPlayback.h"
#include "components/RecordingDropOverlay.h"
#include "components/CardColors.h"
#include "Diagnostics.h"
#include "IdleMemory.h"
#include <tnrp/Capabilities.h>
#include <tnrp/RecordingNames.h>

#include <QApplication>
#include <QClipboard>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QLabel>
#include <QHBoxLayout>
#include <QWidgetAction>
#include <QFrame>
#include <QWidget>
#include <QFileDialog>
#include <QMessageBox>
#include <QAbstractButton>
#include <QFile>
#include <QPushButton>
#include <QFileInfo>
#include <QDir>
#include <QProgressBar>
#include <QThread>
#include <QSizePolicy>
#include <QStyleHints>
#include <QCoreApplication>
#include <QDateTime>
#include <QTimer>
#include <QtMath>
#include <QMetaType>
#include <QVariant>
#include <QResizeEvent>
#include <QCloseEvent>
#include <QMoveEvent>
#include <QWindowStateChangeEvent>
#include <QGuiApplication>
#include <QScreen>
#include <QSet>
#include <QWindow>
#include <QProgressBar>
#include <QStyleFactory>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHostInfo>
#include <QRegularExpression>
#include <QShortcut>
#include <QDragEnterEvent>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QUrl>
#include <QKeySequence>

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <limits>
#include <map>
#include <set>

#include <tnrp/Engine.h>
#include <tnrp/Config.h>
#include <tnrp/TeamColors.h>
#include <tnrp/AeroMode.h>
#include <tnrp/BinaryRows.h>

namespace {
tnrp::TeamColorOverrides parseTeamColorOverrides(const QByteArray& json) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) return {};

    tnrp::TeamColorOverrides parsed;
    static const QRegularExpression teamIdPattern(QStringLiteral("^[0-9]+$"));
    static const QRegularExpression colorPattern(
        QStringLiteral("^#[0-9A-Fa-f]{6}$"));
    const QJsonObject root = document.object();
    for (const int format : {2024, 2025, 2026}) {
        const QJsonValue teamsValue = root.value(QString::number(format));
        if (!teamsValue.isObject()) continue;
        const QJsonObject teams = teamsValue.toObject();
        for (auto it = teams.constBegin(); it != teams.constEnd(); ++it) {
            if (!teamIdPattern.match(it.key()).hasMatch() || !it.value().isString())
                continue;
            bool idOk = false;
            const uint teamId = it.key().toUInt(&idOk);
            if (!idOk || teamId > std::numeric_limits<uint16_t>::max()) continue;
            const QString value = it.value().toString();
            if (value == QStringLiteral("livery") && format != 2024) {
                parsed[static_cast<uint16_t>(format)][static_cast<uint16_t>(teamId)] =
                    "livery";
            } else if (colorPattern.match(value).hasMatch()) {
                parsed[static_cast<uint16_t>(format)][static_cast<uint16_t>(teamId)] =
                    value.toUpper().toStdString();
            }
        }
    }
    return tnrp::sanitizeTeamColorOverrides(parsed);
}

QByteArray serializeTeamColorOverrides(const tnrp::TeamColorOverrides& overrides) {
    QJsonObject root;
    for (const auto& [format, teams] : overrides) {
        QJsonObject serializedTeams;
        for (const auto& [teamId, value] : teams)
            serializedTeams.insert(QString::number(teamId),
                                   QString::fromStdString(value));
        if (!serializedTeams.isEmpty())
            root.insert(QString::number(format), serializedTeams);
    }
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}
}

// std::optional cache → nullable pointer for the page update methods.
template <class T>
static const T* optPtr(const std::optional<T>& o) { return o ? &*o : nullptr; }

// Electron's SESSION_TYPES (SessionPanel.tsx).
static QString sessionTypeName(int t) {
    static const char* const kNames[] = {
        "Unknown", "Practice 1", "Practice 2", "Practice 3", "Short Practice",
        "Qualifying 1", "Qualifying 2", "Qualifying 3", "Short Qualifying",
        "One-Shot Qualifying", "Sprint Shootout 1", "Sprint Shootout 2",
        "Sprint Shootout 3", "Short Sprint Shootout", "One-Shot Sprint Shootout",
        "Race", "Race 2", "Race 3", "Time Trial",
    };
    if (t < 0 || t >= int(std::size(kNames))) return QStringLiteral("Unknown");
    return QString::fromLatin1(kNames[t]);
}

static float playbackNumber(int value) {
    return value == kPlaybackMissingInt
        ? std::numeric_limits<float>::quiet_NaN()
        : static_cast<float>(value);
}

// Packet IDs, header layout, duplicate-frame tables and the F1 24/25 packet
// parsers used to live here; they now belong to libtnrp (tnrp::Parser /
// tnrp::TnrdWriter), which the engine drives. See onEngineRow().

// A geometry "looks maximized" if it (nearly) fills the screen's available area.
// Such a value must never be treated as the windowed/normal size: an earlier bug
// recorded the maximized size as the normal geometry, and restoring to it makes
// un-maximize look like a no-op. Rejecting it (on load and while tracking) both
// clears any already-poisoned saved value and stops it from regenerating.
static bool looksMaximized(const QRect& g, const QScreen* s) {
    if (!g.isValid()) return false;
    const QScreen* scr = s ? s : QGuiApplication::primaryScreen();
    if (!scr) return false;
    const QRect avail = scr->availableGeometry();
    return g.width() >= avail.width() - 12 && g.height() >= avail.height() - 12;
}

// ── Construction ───────────────────────────────────────────────────────────

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    setWindowTitle("Track N Race - Qt");
    setMinimumSize(1200, 700);  // match the Electron frontend's minimum window size
    // Restore the last windowed size/position, then maximize directly if we were
    // closed maximized — setting the state before the first show maps the window
    // maximized straight away (no small-window flash). Un-maximizing afterwards is
    // corrected back to normalGeometry_ in changeEvent (the WM has no pre-maximize
    // geometry to restore to when we launch already maximized). See closeEvent.
    QRect saved = settings.value("window/normalGeometry").toRect();
    if (!saved.isValid() || looksMaximized(saved, nullptr)) {
        // First run, or a poisoned saved value (the maximized size stored as the
        // windowed geometry) — fall back to a sane centred default so un-maximize
        // always lands on a real window.
        const QScreen* scr = QGuiApplication::primaryScreen();
        const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1280, 800);
        saved = QRect(QPoint(0, 0), QSize(780, 580));
        saved.moveCenter(avail.center());
    }
    normalGeometry_ = saved;
    setGeometry(saved);
    if (settings.value("window/maximized", false).toBool()) {
        // Lay the window out at the maximized size *before* it's shown. setWindowState
        // alone maps the frame maximized but leaves the central widget sized to `saved`
        // (the small windowed geometry) until the first real resize event — that lag
        // paints the content shrunk into the top-left corner over a white margin for a
        // frame at launch. Sizing to the screen's available area here makes the first
        // layout already fill the frame. normalGeometry_ still holds `saved` for the
        // un-maximize restore (changeEvent), so overriding the on-screen geometry is safe.
        // Maximize on the screen the window was on, not always the primary one.
        const QScreen* scr = QGuiApplication::screenAt(saved.center());
        if (!scr) scr = QGuiApplication::primaryScreen();
        if (scr) setGeometry(scr->availableGeometry());
        setWindowState(windowState() | Qt::WindowMaximized);
    }

    outputDirectory = settings.value("outputDirectory").toString();
    wantRecord      = settings.value("autoRecord", false).toBool();

    const QString theme = settings.value("theme", "system").toString();
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    if (theme == "light")
        QApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
    else if (theme == "dark")
        QApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
#endif

    // Match Electron's TimeChart defaults before any chart can enqueue work:
    // display refresh while focused, 30 Hz while another app has focus.
    PresentationScheduler::instance().configureChartFrameRates(
        chartFpsInFocus(), chartFpsOutOfFocus());

    // Lap-aware session model is also the single source of truth for ordinary
    // chart configuration, so create it before wiring the toolbar.
    model_ = new SessionModel(this);

    // Self-contained toolbar: page dropdown, session timer, chart-window dropdown,
    // Open/Edit Layout/Settings actions, ⋯ overflow. Page names must match the
    // Page enum and the stack->addWidget() order below.
    toolbar_ = new AppToolbar(
        { "Overview", "Analyze", "Standings", "Session", "Tyres", "Strategy", "Trends", "Damage", "Input", "Power", "Misc" },
        settings.value("ui/toolbarShowLabels", false).toBool(), this);
    addToolBar(Qt::TopToolBarArea, toolbar_);
    toolbar_->setReduceAnimations(reduceAnimations());
    // Side-by-side Charts (Electron's Columns2 toggle, off by default): file
    // B's charts beside A's, or B drawn behind A on the same charts.
    fileSplitEnabled_ = settings.value("ui/fileSplitEnabled", false).toBool();
    connect(toolbar_, &AppToolbar::fileSplitChanged, this, [this](bool on) {
        if (fileSplitEnabled_ == on) return;
        fileSplitEnabled_ = on;
        settings.setValue("ui/fileSplitEnabled", on);
        applyMergedTimeline();
        applySecondaryPages();
        schedulePlaybackDataRequirements();
        scheduleUiRefresh();
    });
    // QMainWindow draws its own separator line between the toolbar area and the
    // central widget — a different element from QToolBar's own borders; keep it
    // suppressed so no stray line shows under the toolbar.
    setStyleSheet("QMainWindow::separator { width: 0px; height: 0px; background: transparent; }");

    connect(toolbar_, &AppToolbar::chartWindowChanged, model_, &SessionModel::setGlobalChartWindow);
    connect(toolbar_, &AppToolbar::chartReferenceLapChanged, model_, &SessionModel::setGlobalReferenceLap);
    connect(toolbar_, &AppToolbar::sectorBoundariesChanged, model_, &SessionModel::setSectorBoundaries);
    connect(toolbar_, &AppToolbar::cursorSyncChanged, model_, &SessionModel::setCursorSync);
    const auto computeToolbarDelta = [this] {
        const SessionData& data = model_->data();
        const ChartWindow mode = model_->globalChartWindow();
        const LapBlock* current = model_->chartPrimaryLap(data.latestTime);
        const LapBlock* comparison = chartWindowIsComparison(mode)
            ? model_->chartReferenceLap(mode, model_->globalReferenceLap(), data.latestTime)
            : nullptr;
        if (!current || !comparison || current->progressCurve().size() < 2 ||
            comparison->progressCurve().size() < 2) {
            toolbar_->updateSessionDelta(qQNaN());
            return;
        }
        // Lap packets own the authoritative current_lap_ms/distance pair. Other
        // packet families can advance latestTime between lap packets, so sample
        // the latest progress point at the cursor instead of making the readout
        // disappear until the next lap packet arrives.
        auto progressIt = std::upper_bound(
            current->progressCurve().cbegin(), current->progressCurve().cend(), data.latestTime,
            [](float time, const LapProgressSample& point) { return time < point.t; });
        if (progressIt == current->progressCurve().cbegin()) {
            toolbar_->updateSessionDelta(qQNaN());
            return;
        }
        --progressIt;
        const double distance = progressIt->distanceM;
        if (!std::isfinite(distance) ||
            distance < comparison->progressCurve().first().distanceM ||
            distance > comparison->progressCurve().last().distanceM) {
            toolbar_->updateSessionDelta(qQNaN());
            return;
        }
        const double currentTime = data.timeAtDistance(current, distance);
        const double comparisonTime = data.timeAtDistance(comparison, distance);
        toolbar_->updateSessionDelta(
            (currentTime - current->startSessionTime) -
            (comparisonTime - comparison->startSessionTime));
    };
    const auto updateToolbarDelta = [this, computeToolbarDelta] {
        const int interval = qBound(0, deltaUpdateInterval(), 1000);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (interval > 0 && lastToolbarDeltaUpdateMs_ >= 0 &&
            now - lastToolbarDeltaUpdateMs_ < interval)
            return;
        lastToolbarDeltaUpdateMs_ = now;
        computeToolbarDelta();
    };
    connect(model_, &SessionModel::telemetryAppended, this, updateToolbarDelta);
    connect(model_, &SessionModel::chartConfigurationChanged, this, [this] {
        QVector<const LapBlock*> laps;
        for (const LapBlock& lap : model_->data().laps)
            if (!lap.progress.isEmpty() || model_->playbackCatalogHasLapDistance())
                laps.push_back(&lap);
        if (model_->data().curLapNum >= 0 && !model_->data().curLap.progress.isEmpty()) laps.push_back(&model_->data().curLap);
        toolbar_->setChartLapAvailability(laps, model_->data().fastestLapNum, model_->playbackMode(),
                                          model_->lapCoordinatesAvailable(), model_);
        toolbar_->setChartOptions(model_->globalChartWindow(), model_->globalReferenceLap(),
                                  model_->sectorBoundaries(), model_->cursorSync());
        updatePlaybackDataRequirements();
    });
    connect(model_, &SessionModel::chartConfigurationChanged, this, computeToolbarDelta);
    connect(model_, &SessionModel::lapsChanged, this, [this] {
        QVector<const LapBlock*> laps;
        for (const LapBlock& lap : model_->data().laps)
            if (!lap.progress.isEmpty() || model_->playbackCatalogHasLapDistance())
                laps.push_back(&lap);
        if (model_->data().curLapNum >= 0 && !model_->data().curLap.progress.isEmpty()) laps.push_back(&model_->data().curLap);
        toolbar_->setChartLapAvailability(laps, model_->data().fastestLapNum, model_->playbackMode(),
                                          model_->lapCoordinatesAvailable(), model_);
        toolbar_->setChartOptions(model_->globalChartWindow(), model_->globalReferenceLap(),
                                  model_->sectorBoundaries(), model_->cursorSync());
    });
    toolbar_->setChartLapAvailability({}, 0, false, true);
    toolbar_->setChartOptions(model_->globalChartWindow(), model_->globalReferenceLap(),
                              model_->sectorBoundaries(), model_->cursorSync());
    connect(toolbar_, &AppToolbar::editLayoutRequested, this, [this] {
        if (currentPage_ == Overview) {
            EditOverviewLayoutDialog* dlg = new EditOverviewLayoutDialog(overviewPage_, this);
            connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
            dlg->show();
        } else if (currentPage_ == Input) {
            EditInputLayoutDialog* dlg = new EditInputLayoutDialog(inputPage_, this);
            connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
            dlg->show();
        } else if (currentPage_ == Power) {
            EditPowerLayoutDialog* dlg = new EditPowerLayoutDialog(powerPage_, this);
            connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
            dlg->show();
        } else if (currentPage_ == Tyres) {
            tyresPage_->showLayoutEditor();
        } else if (currentPage_ == Standings) {
            standingsPage_->showLayoutEditor();
        } else if (currentPage_ == Misc) {
            EditMiscLayoutDialog* dlg = new EditMiscLayoutDialog(miscPage_, this);
            connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
            dlg->show();
        } else if (currentPage_ == Session) {
            EditSessionLayoutDialog* dlg = new EditSessionLayoutDialog(sessionPage_, this);
            connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
            dlg->show();
        } else if (currentPage_ == Trends) {
            EditTrendsLayoutDialog* dlg = new EditTrendsLayoutDialog(trendsPage_, this);
            connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
            dlg->show();
        } else if (currentPage_ == Damage) {
            EditDamageLayoutDialog* dlg = new EditDamageLayoutDialog(damagePage_, this);
            connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
            dlg->show();
        }
    });
    auto openSettings = [this](bool connectionPage) {
        SettingsDialog* dlg = new SettingsDialog(this, this);
        connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
        if (connectionPage) dlg->showConnectionPage();
        dlg->show();
    };
    connect(toolbar_, &AppToolbar::settingsRequested, this, [openSettings] { openSettings(false); });
    connect(toolbar_, &AppToolbar::connectionSettingsRequested, this, [openSettings] { openSettings(true); });

    // Order must match the Page enum and the AppToolbar page-name list above.
    QStackedWidget* stack = new QStackedWidget(this);
    stack->addWidget(overviewPage_ = new OverviewPage(model_));   // Overview
    stack->addWidget(analyzePage_ = new AnalysisPage(model_));    // Analyze
    stack->addWidget(standingsPage_ = new StandingsPage);   // Standings
    // A row click changed the selection; re-feed the cached rows immediately
    // (same synchronous rebuild as the old in-page click handler).
    connect(standingsPage_, &StandingsPage::refreshRequested, this, [this] {
        if (standingsPage_->shownFile() == 1 && secondaryPlayback_ && secondaryPlayback_->isOpen()) {
            // File B's tower: its selected car's private status streams instead.
            secondaryPlayback_->stream()->setFocusDriver(standingsPage_->selectedCarIdx());
            dirtyTiming_ = dirtyRacePanel_ = true;
            scheduleUiRefresh();
            return;
        }
        // V6 playback reads private status (ERS, fuel, DRS, brake bias) only
        // for the selected car; the rest of the grid streams timing and tyres.
        if (inPlayback_ && playback_) playback_->setFocusDriver(standingsPage_->selectedCarIdx());
        standingsPage_->updateTimingTable(optPtr(lastTimingData), optPtr(lastParticipantsData),
                                          optPtr(lastAllStatusData));
        standingsPage_->updateRacePanel(optPtr(lastTimingData), optPtr(lastParticipantsData),
                                        optPtr(lastPlayerLapData), optPtr(lastPlayerStatusData),
                                        optPtr(lastAllStatusData), playerStatusDrsAvailable_,
                                        &allStatusDrsAvailable_);
    });
    connect(standingsPage_, &StandingsPage::shownFileChanged, this, [this] {
        dirtyTiming_ = dirtyRacePanel_ = true;
        scheduleUiRefresh();
    });
    connect(standingsPage_, &StandingsPage::driverLapsRequested, this, [this](int carIdx) {
        QString name = QStringLiteral("Car %1").arg(carIdx + 1);
        if (lastParticipantsData) {
            for (const auto& driver : lastParticipantsData->drivers) {
                if (driver.idx != carIdx) continue;
                if (!driver.name.empty()) name = QString::fromStdString(driver.name);
                break;
            }
        }
        auto* dialog = new DriverLapsDialog(name, carIdx,
            [page = QPointer<StandingsPage>(standingsPage_), carIdx] {
                return page && page->fastestLapCarIdx() == carIdx;
            }, this);
        lapsDialog_ = dialog;
        // The engine pushes this car's laps now and whenever they change,
        // until the dialog closes; then the car goes back to any earlier claim.
        const int claim = claimLapHistoryCar(carIdx);
        connect(dialog, &QObject::destroyed, this, [this, claim] { releaseLapHistoryCar(claim); });
        dialog->show();
    });
    stack->addWidget(sessionPage_ = new SessionPage);   // Session
    stack->addWidget(tyresPage_ = new TyresPage(model_));   // Tyres
    connect(tyresPage_, &TyresPage::dataNeedsChanged, this, [this] {
        if (currentPage_ == Tyres) schedulePlaybackDataRequirements();
    });
    stack->addWidget(buildStrategyPage());  // Strategy
    trendsPage_ = new TrendsPage(model_);
    stack->addWidget(trendsHost_ = new SplitChartHost(trendsPage_));   // Trends
    stack->addWidget(damagePage_ = new DamagePage);   // Damage
    stack->addWidget(inputPage_ = new InputPage(model_));   // Input
    connect(inputPage_, &InputPage::layoutChanged,
            this, &MainWindow::schedulePlaybackDataRequirements);
    stack->addWidget(powerPage_ = new PowerPage(model_));   // Power
    stack->addWidget(miscPage_ = new MiscPage(model_));   // Misc
    connect(miscPage_, &MiscPage::layoutChanged,
            this, &MainWindow::schedulePlaybackDataRequirements);

    // Apply persisted per-graph Chart/Table choices now that every page exists.
    applyGraphViews();

    // ── Bottom playback bar ────────────────────────────────────────────────────
    // Owns the shared-engine command facade and transport bar. The engine is
    // attached after recreateEngine() below.
    playback_ = new PlaybackController(model_, nullptr, this);
    playback_->setShowLabels(toolbarLabelsEnabled());   // match the toolbar labels option
    playback_->setDensityMode(densitySection(tnr::CompactSection::PlaybackBar));
    connect(playback_, &PlaybackController::playbackDriverCatalogChanged,
            this, [this] {
        refreshPlaybackDriverSelector();
        if (inPlayback_ && analyzePage_ && playback_)
            analyzePage_->setPrimaryCatalog(playback_->playbackLapCatalog());
        syncTrendsDriver();   // a driver switch arrives with its catalog
    });
    connect(analyzePage_, &AnalysisPage::primaryLapDataRequested,
            playback_, &PlaybackController::requestAnalysisLapData);
    // The Analysis map layers read the playback recording on the thread pool.
    // engine_ is read per call: it is only replaced on this thread after the
    // pool has drained (recreateEngine).
    analyzePage_->setPrimaryRecordingAccess(
        [this](const std::function<void(const tnrp::TnrdReader&)>& read) {
            return engine_ && engine_->playerReadRecording(read);
        });
    connect(playback_, &PlaybackController::analysisLapDataReady,
            analyzePage_, &AnalysisPage::installPrimaryLap);
    secondaryFile_ = new SecondaryFile(this);
    analyzePage_->setSecondaryFile(secondaryFile_);
    secondaryPlayback_ = new SecondaryPlayback(this);
    // File B's laps read as Selected laps (updatePlaybackDataRequirements asks
    // for them) go into B's model, where the charts take their reference lap.
    // Copied: Analysis reads the same batch.
    connect(secondaryFile_->reader(), &AnalysisFileReader::lapDataReady, this,
            [this](uint64_t generation, int driverIndex, int lapNum, uint32_t mask,
                   const std::shared_ptr<PlaybackHistoryBatch>& batch) {
        const auto catalog = secondaryFile_->catalog();
        SessionModel* b = model_->secondaryReferenceModel();
        if (!batch || driverIndex != -1 || !b || !catalog || catalog->generation != generation) return;
        SessionData data = batch->data;
        QVector<LapProgressSample> progress = batch->progress;
        QVector<LapBlock> details = batch->lapDetails;
        b->installPlaybackHistory(std::move(data), std::move(progress), std::move(details),
                                  false, true, mask, batch->historyStart, lapNum);
    });
    connect(secondaryFile_, &SecondaryFile::opened, this,
            [this](const std::shared_ptr<const AnalysisFileCatalog>& catalog) {
        secondaryPlayback_->open(catalog->path, catalog->laps);
        applyMergedTimeline();
    });
    connect(secondaryFile_, &SecondaryFile::closed, this, [this] {
        secondaryPlayback_->close();
        applyMergedTimeline();
    });
    // File A's laps decide the timeline too (a new file A, another driver).
    connect(playback_, &PlaybackController::lapCatalogInstalled, this, &MainWindow::applyMergedTimeline);
    // B's chart halves follow B's playhead, and A's chart settings.
    // As A's playhead: only the page on screen takes B's rows; the others
    // catch up when shown (catchUpSecondaryPage).
    connect(secondaryPlayback_, &SecondaryPlayback::updated, this, [this] {
        uint32_t changed = secondaryPlayback_->takeChanged();
        if (standingsPage_ && standingsPage_->shownFile() == 1) {
            dirtyTiming_ = dirtyRacePanel_ = true;
            scheduleUiRefresh();
        }
        if (!renderingActive_) {
            secondaryStalePages_ = ~0u;
            return;
        }
        const uint32_t page = 1u << currentPage_;
        if (secondaryStalePages_ & page) changed = SecondaryPlayback::kAllChanged;
        secondaryStalePages_ = ~page;
        feedSecondaryPage(changed);
    });
    connect(model_, &SessionModel::chartConfigurationChanged, this, [this] {
        if (playback_->mergedTimeline()) secondaryPlayback_->model()->copyChartConfiguration(*model_);
    });
    connect(toolbar_, &AppToolbar::playbackDriverChanged, this, [this](int driverIndex) {
        if (!inPlayback_ || !playback_ ||
            playback_->tnrdVersion() != QStringLiteral("TNRD_V6") ||
            driverIndex == selectedPlaybackDriverIndex_)
            return;
        const int original = playback_->originalPlaybackDriverIndex();
        selectedPlaybackDriverIndex_ = driverIndex;
        playbackDriverRestricted_ = driverIndex != original;
        if (lastParticipantsData) {
            const auto participant = std::find_if(
                lastParticipantsData->drivers.cbegin(), lastParticipantsData->drivers.cend(),
                [driverIndex](const tnrp::Driver& driver) { return driver.idx == driverIndex; });
            if (participant != lastParticipantsData->drivers.cend())
                playbackDriverRestricted_ = driverIndex != original &&
                    (!participant->your_telemetry || *participant->your_telemetry != 1);
        }
        dirtyStrategy_ = true;
        scheduleUiRefresh();
        refreshPlaybackDriverSelector();
        if (standingsPage_) standingsPage_->selectDriver(driverIndex);
        playback_->selectPlaybackDriver(driverIndex, driverIndex == original);
        playback_->setFocusDriver(driverIndex);
    });

    // Stack + separator + playback bar stacked vertically as the central widget
    container_ = new QWidget(this);
    auto* vbox = new QVBoxLayout(container_);
    vbox->setContentsMargins(0, 0, 0, 0);
    vbox->setSpacing(0);
    vbox->addWidget(stack);
    // Covers the pages only, so the playback bar stays usable during a seek.
    seekOverlay_ = new SeekLoadingOverlay(stack);
    dropOverlay_ = new RecordingDropOverlay(stack);
    setAcceptDrops(true);
    vbox->addWidget(playback_->separator());
    vbox->addWidget(playback_->bar());
    setCentralWidget(container_);

    // Website screenshot helpers (see MainWindow.h).
    connect(new QShortcut(QKeySequence(Qt::Key_F7), this), &QShortcut::activated,
            this, &MainWindow::captureScreenshot);
    connect(new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F7), this), &QShortcut::activated,
            this, &MainWindow::sizeForScreenshot);
    // The screenshot tour stays wired up but its shortcut is off; setEnabled(true)
    // brings F8 back for the next round of website screenshots.
    auto* tourShortcut = new QShortcut(QKeySequence(Qt::Key_F8), this);
    tourShortcut->setEnabled(false);
    connect(tourShortcut, &QShortcut::activated, this, &MainWindow::toggleScreenshotTour);

    // Event toast notifications, rendered inside the central content widget.
    toasts_ = new ToastHost(container_);

    // Loading overlay (shown over the entire central area while decompressing/indexing)
    loadingOverlay_ = new QWidget(container_);
    loadingOverlay_->setAutoFillBackground(true);
    {
        QPalette pal = loadingOverlay_->palette();
        pal.setColor(QPalette::Window, palette().color(QPalette::Window));
        loadingOverlay_->setPalette(pal);
    }
    auto* ol = new QVBoxLayout(loadingOverlay_);
    ol->setAlignment(Qt::AlignCenter);
    ol->setSpacing(12);
    loadingLabel_ = new QLabel("Loading recording…", loadingOverlay_);
    loadingLabel_->setAlignment(Qt::AlignCenter);
    ol->addWidget(loadingLabel_);
    auto* spinner = new QProgressBar(loadingOverlay_);
    spinner->setRange(0, 0);
    spinner->setFixedWidth(300);
    spinner->setTextVisible(false);
    ol->addWidget(spinner);
    loadingOverlay_->hide();

    // Export overlay: same full-central-area cover as the loading overlay, but with a
    // *determinate* progress bar + stage label, driven by the off-thread ParquetExportWorker.
    exportOverlay_ = new QWidget(container_);
    exportOverlay_->setAutoFillBackground(true);
    {
        QPalette pal = exportOverlay_->palette();
        pal.setColor(QPalette::Window, palette().color(QPalette::Window));
        exportOverlay_->setPalette(pal);
    }
    auto* eol = new QVBoxLayout(exportOverlay_);
    eol->setAlignment(Qt::AlignCenter);
    eol->setSpacing(12);
    exportStageLabel_ = new QLabel("Exporting to Parquet…", exportOverlay_);
    exportStageLabel_->setAlignment(Qt::AlignCenter);
    eol->addWidget(exportStageLabel_);
    exportProgressBar_ = new QProgressBar(exportOverlay_);
    exportProgressBar_->setRange(0, 100);
    exportProgressBar_->setFixedWidth(300);
    eol->addWidget(exportProgressBar_);
    exportOverlay_->hide();

    connect(toolbar_, &AppToolbar::pageSelected, stack, &QStackedWidget::setCurrentIndex);
    toolbar_->setAnalyzePageWidgets(analyzePage_->viewControls(), analyzePage_->panelControls());
    connect(toolbar_, &AppToolbar::analyzeZoomInRequested, analyzePage_, &AnalysisPage::zoomIn);
    connect(toolbar_, &AppToolbar::analyzeZoomOutRequested, analyzePage_, &AnalysisPage::zoomOut);
    connect(toolbar_, &AppToolbar::analyzePanLeftRequested, analyzePage_, &AnalysisPage::panLeft);
    connect(toolbar_, &AppToolbar::analyzePanRightRequested, analyzePage_, &AnalysisPage::panRight);
    connect(toolbar_, &AppToolbar::analyzeResetZoomRequested, analyzePage_, &AnalysisPage::resetZoom);
    connect(analyzePage_, &AnalysisPage::navigationEnabledChanged,
            toolbar_, &AppToolbar::setAnalyzeControlsEnabled);
    connect(analyzePage_, &AnalysisPage::dataRequirementsChanged,
            this, &MainWindow::updatePlaybackDataRequirements);
    connect(toolbar_, &AppToolbar::pageSelected, this, [this](int i) {
        currentPage_ = static_cast<Page>(i);   // refresh the newly-shown page from any pending data
        if (currentPage_ == Overview || currentPage_ == Tyres) dirtyTyres_ = true;
        if (currentPage_ == Trends) dirtyTrends_ = true;
        if (currentPage_ == Damage) dirtyDamage_ = true;
        toolbar_->setEditLayoutEnabled(currentPage_ == Overview || currentPage_ == Input ||
                                       currentPage_ == Power || currentPage_ == Misc ||
                                       currentPage_ == Session || currentPage_ == Tyres ||
                                       currentPage_ == Standings || currentPage_ == Trends ||
                                       currentPage_ == Damage);
        toolbar_->setAnalyzeControlsVisible(currentPage_ == Analyze);
        const bool sectorBoundaries = currentPage_ == Overview || currentPage_ == Input ||
                                      currentPage_ == Misc || currentPage_ == Power ||
                                      currentPage_ == Tyres;
        // Trends plots per-lap graphs: no sectors, but its graphs share a tooltip.
        toolbar_->setChartToolsEnabled(sectorBoundaries, sectorBoundaries || currentPage_ == Trends);
        updateFileSplitTool();
        // The Trends page claims the streamed driver's lap history while shown.
        syncTrendsDriver();
        catchUpSecondaryPage();
        // Return from the click handler before pruning/requesting history or
        // rebuilding the newly visible page.  This lets the tab selection paint
        // immediately and collapses rapid tab changes onto the final page.
        schedulePlaybackDataRequirements();
        scheduleUiRefresh();
    });

    connect(toolbar_, &AppToolbar::openRecordingRequested, this, [this] {
        QString path = QFileDialog::getOpenFileName(
            this, "Open File", lastDialogDirectory(),
            "TNRD Recordings (*.tnrd *.trnd)");
        rememberDialogDirectory(path);
        offerRecordingFile(path);
    });
    connect(toolbar_, &AppToolbar::compareRequested, this, &MainWindow::compareWithRecording);
    connect(toolbar_, &AppToolbar::fileMenuAboutToShow, this, &MainWindow::fillFileMenu);
    connect(secondaryFile_, &SecondaryFile::stateChanged, this, &MainWindow::refreshFileButton);
    connect(secondaryFile_, &SecondaryFile::stateChanged, this, &MainWindow::updateLoadingOverlay);
    connect(new QShortcut(QKeySequence::Open, this), &QShortcut::activated,
            toolbar_, &AppToolbar::openRecordingRequested);
    connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O), this), &QShortcut::activated,
            this, &MainWindow::compareWithRecording);

    connect(playback_, &PlaybackController::loadingStarted, this, [this] {
        recordingLoading_ = true;
        updateLoadingOverlay();
    });

    connect(playback_, &PlaybackController::loadFailed, this, [this](const QString& reason) {
        pendingSecondaryPath_.clear();
        qWarning("[open] load failed — surfacing 'Load Failed' dialog (see [player]/[tnrd] logs above)");
        recordingLoading_ = false;
        updateLoadingOverlay();
        QMessageBox::critical(
            this, "Load Failed",
            QStringLiteral("Could not open the recording file.\n\n") +
                (reason.isEmpty() ? QStringLiteral("The file could not be read.") : reason));
    });

    connect(playback_, &PlaybackController::exportRequested, this, &MainWindow::onExportParquetRequested);

    connect(playback_, &PlaybackController::entered, this,
            [this](const tnrp::HeaderRow& hdr, float currentTime) {
        recordingLoading_ = false;
        updateLoadingOverlay();
        inPlayback_ = true;
        // The catalog (and with it the events list) arrives after this.
        streamedEvents_.clear();
        playbackEvents_.clear();
        playbackEventCount_ = 0;
        dirtyEvents_ = true;
        refreshSafetyCarBanner();
        recordRows_.clear();
        newParticipantsRoster_ = true;   // the recording brings its own grid
        playerStatusDrsAvailable_ = true;
        allStatusDrsAvailable_.clear();
        playbackDriverRestricted_ = false;
        strategyRebuilding_ = false;
        resetPlaybackDriverSelection();
        // Resolve labels against the recorded clip's presentation format
        // (regulations, else Formula; DRS vs Straight Line Mode, etc.).
        if (hdr.protocol > 0) {
            const uint16_t fmt = tnrp::presentationFormat(
                (uint16_t)hdr.protocol, hdr.regulations_2026, hdr.formula);
            tnr::Labels::instance().setFormat(fmt);
            if (overviewPage_) overviewPage_->refreshTitles();   // re-label all stat cards (wing flips DRS↔SLM)
            if (sessionPage_) sessionPage_->updateSession(optPtr(lastSessionData), optPtr(lastTimingData));
            if (powerPage_) powerPage_->applyHarvestScale(fmt);  // 4 MJ → 8 MJ in 2026
            if (powerPage_) powerPage_->setMguhVisible(tnrp::hasMguh(fmt));
            if (damagePage_) damagePage_->refreshTitles();   // DRS ↔ Rear Wing fault card
            // Overtaking-aid overlay follows the clip's format: DRS (F1 24/25) vs
            // SLM (F1 26). The live protocol_status handler is skipped in playback.
            const bool slm = tnrp::aeroMode(fmt) == "slm";
            if (TrackMapWidget* map = sessionPage_ ? sessionPage_->trackMap() : nullptr)
                map->setAeroMode(slm);
            if (analyzePage_) analyzePage_->setAeroMode(slm);
        }
        // Clear any frozen live value; the first replayed packet sets it afresh.
        if (toolbar_) toolbar_->resetSessionTimer();
        if (overviewPage_) { overviewPage_->resetLiveData(); overviewPage_->setPlaybackMode(true, currentTime); }
        if (analyzePage_) {
            analyzePage_->setPrimaryRecording(hdr.track_id, QString::fromStdString(hdr.track_name));
            analyzePage_->resetPlaybackSelections();
            analyzePage_->setPlaybackMode(true, currentTime);
        }
        if (tyresPage_) tyresPage_->setPlaybackMode(true, currentTime);
        if (trendsPage_) trendsPage_->setPlaybackMode(true, currentTime);
        if (inputPage_) inputPage_->setPlaybackMode(true, currentTime);
        if (powerPage_) powerPage_->setPlaybackMode(true, currentTime);
        if (miscPage_) miscPage_->setPlaybackMode(true, currentTime);
        model_->setPlaybackMode(true);
        syncTrendsDriver();
        updatePlaybackDataRequirements();
        lastRaceLeader_.reset();
        applyEngineLogging();   // inPlayback_ is set → stops live recording while reviewing
        playbackTrackName_ = hdr.track_name.empty()
            ? QStringLiteral("Unknown") : QString::fromStdString(hdr.track_name);
        playbackSessionName_ = hdr.session_name.empty()
            ? QStringLiteral("Unknown") : QString::fromStdString(hdr.session_name);
        titleSessionType_ = -1;   // the recording's own session rows take over
        updateWindowTitle();
        playbackSessionType_ = hdr.session_type;
        // File B stays open across a new file A; its circuit is checked against A.
        secondaryFile_->setPrimary(hdr.track_id, QString::fromStdString(hdr.track_name));
        secondaryFile_->rememberRecent(playback_->loadedPath());
        if (!pendingSecondaryPath_.isEmpty()) {
            const QString swapped = pendingSecondaryPath_;
            pendingSecondaryPath_.clear();
            secondaryFile_->open(swapped);
        }
        refreshFileButton();
    });

    connect(playback_, &PlaybackController::lapCatalogInstalled,
            this, &MainWindow::updatePlaybackDataRequirements);
    connect(playback_, &PlaybackController::lapCatalogInstalled,
            this, &MainWindow::syncTrendsDriver);
    // The events list follows the recording's catalog up to the playhead.
    connect(playback_, &PlaybackController::lapCatalogInstalled,
            this, &MainWindow::loadPlaybackEvents);
    connect(playback_, &PlaybackController::activeLapChanged,
            this, [this](int) { updatePlaybackDataRequirements(); });
    connect(playback_, &PlaybackController::driverRestrictionChanged,
            this, [this](int driverIndex, bool restricted, bool) {
        if (selectedPlaybackDriverIndex_ >= 0 &&
            driverIndex != selectedPlaybackDriverIndex_)
            return;
        if (playbackDriverRestricted_ == restricted) return;
        playbackDriverRestricted_ = restricted;
        dirtyStrategy_ = true;
        scheduleUiRefresh();
    });
    connect(playback_, &PlaybackController::seekStarted, this, [this](uint64_t generation) {
        resetSeekGate();
        playbackSeekInstalling_ = true;   // waiting-flush: drop old-cursor rows
        if (seekOverlay_) seekOverlay_->arm();
        playbackSeekGeneration_ = generation;
        recordRows_.clear();
        // Strategy rebuilds asynchronously after the seek installs; keep the
        // old snapshot visible with the plans marked as recalculating.
        strategyRebuilding_ = true;
        dirtyStrategy_ = true; scheduleUiRefresh();
    });
    connect(playback_, &PlaybackController::historyInstalled, this, [this](uint64_t generation) {
        if (!playbackSeekInstalling_ || generation != playbackSeekGeneration_) return;
        // Electron's releaseSeekForwarding(): the history is installed, so the
        // new cursor's rows held since the flush are released in engine order.
        QVector<SeekReplayItem> replay;
        replay.swap(playbackSeekReplay_);
        resetSeekGate();
        for (const SeekReplayItem& item : replay) {
            if (item.binary) onEngineBinary(item.data);
            else onEngineRow(item.data);
        }
        updatePlaybackEventCursor();
        // The active seek window changed, while the independent indexed-lap
        // cache remains valid. Re-evaluate current/selected dependencies so a
        // newly active lap is materialised immediately.
        updatePlaybackDataRequirements();
        const float t = playback_->currentTime();
        switch (currentPage_) {
            case Overview: if (overviewPage_) overviewPage_->setCurrentTime(t); break;
            case Analyze: if (analyzePage_) analyzePage_->setCurrentTime(t); break;
            case Tyres: if (tyresPage_) tyresPage_->setCurrentTime(t); break;
            case Trends: if (trendsPage_) trendsPage_->setCurrentTime(t); break;
            case Input: if (inputPage_) inputPage_->setCurrentTime(t); break;
            case Power: if (powerPage_) powerPage_->setCurrentTime(t); break;
            case Misc: if (miscPage_) miscPage_->setCurrentTime(t); break;
            default: break;
        }
    });

    connect(playback_, &PlaybackController::timeChanged, this, [this](float t) {
        if (playbackSeekInstalling_) return;
        updatePlaybackEventCursor();
        if (!renderingActive_) return;
        switch (currentPage_) {
            case Overview: if (overviewPage_) overviewPage_->setCurrentTime(t); break;
            case Analyze: if (analyzePage_) analyzePage_->setCurrentTime(t); break;
            case Tyres: if (tyresPage_) tyresPage_->setCurrentTime(t); break;
            case Trends: if (trendsPage_) trendsPage_->setCurrentTime(t); break;
            case Input: if (inputPage_) inputPage_->setCurrentTime(t); break;
            case Power: if (powerPage_) powerPage_->setCurrentTime(t); break;
            case Misc: if (miscPage_) miscPage_->setCurrentTime(t); break;
            default: break;
        }
    });

    connect(playback_, &PlaybackController::exited, this, [this] {
        inPlayback_ = false;
        playbackSessionType_ = 0;
        // File B goes with file A (a swap keeps its path to reopen).
        secondaryFile_->setPrimary(-1, {});
        secondaryFile_->close();
        refreshFileButton();
        TrackMapService::instance().clearPlaybackSession();
        // Electron's resetSession(): no session, no events until live rows arrive.
        streamedEvents_.clear();
        playbackEvents_.clear();
        playbackEventCount_ = 0;
        lastSessionData.reset();
        refreshSafetyCarBanner();
        dirtyEvents_ = true;
        resetPlaybackDriverSelection();
        lastRaceLeader_.reset();
        applyEngineLogging();   // back to live: resume recording if it was enabled
        // Drop the playback timer value; live packets (if any) repopulate it.
        if (toolbar_) toolbar_->resetSessionTimer();
        if (overviewPage_) { overviewPage_->resetLiveData(); overviewPage_->setPlaybackMode(false); }
        if (analyzePage_) analyzePage_->setPlaybackMode(false);
        if (tyresPage_) tyresPage_->setPlaybackMode(false);
        if (trendsPage_) trendsPage_->setPlaybackMode(false);
        if (inputPage_) inputPage_->setPlaybackMode(false);
        if (powerPage_) powerPage_->setPlaybackMode(false);
        if (miscPage_) miscPage_->setPlaybackMode(false);
        model_->setPlaybackMode(false);
        syncTrendsDriver();
        resetSeekGate();
        recordRows_.clear();
        newParticipantsRoster_ = true;   // live rows bring their own grid
        playerStatusDrsAvailable_ = true;
        allStatusDrsAvailable_.clear();
        playbackDriverRestricted_ = false;
        strategyRebuilding_ = false;
        dirtyStrategy_ = true;
        titleSessionType_ = -1;
        playbackTrackName_.clear();
        playbackSessionName_.clear();
        updateWindowTitle();
    });

    // ── Telemetry engine (libtnrp) ────────────────────────────────────────
    // The engine owns the UDP socket, F1 24/25 parsing and .tnrd recording. Its
    // rows arrive as JSON on the GUI thread via EngineSink → onEngineRow(). The
    // sink connection must exist before the engine is constructed, because the
    // engine emits an initial protocol_status row from its constructor.
    engineSink_ = new EngineSink(this);
    connect(engineSink_, &EngineSink::rowsReady, this, &MainWindow::onEngineRow);
    connect(engineSink_, &EngineSink::binaryReady, this, &MainWindow::onEngineBinary);
    connect(engineSink_, &EngineSink::seekFlushReady, this,
            [this](const std::shared_ptr<EngineSeekFlush>& flush) {
        // The authoritative flush for the pending seek separates old-cursor rows
        // (dropped) from new-cursor rows (held until the history is installed).
        if (flush && flush->authoritativeSeek && playbackSeekInstalling_ &&
            flush->requestId == playbackSeekGeneration_)
            playbackSeekFlushReceived_ = true;
        if (playback_) playback_->handleSeekFlush(flush);
    });
    connect(engineSink_, &EngineSink::pairStateReady, this,
            [this](const QByteArray& publicState, const QByteArray& persistedState) {
        receivePairState(publicState, persistedState);
    });
    connect(engineSink_, &EngineSink::pairDiagnosticReady, this,
            [this](const QString& message) {
        if (additionalLoggingEnabled())
            qInfo("[pair] %s", qUtf8Printable(message));
    });

    const QString udpError = recreateEngine();
    // Like Electron, listener and bridge failures surface as the titlebar's
    // "UDP ERROR"; only the engine-startup failure also gets a dialog.
    showUdpListenerStatus(udpError);
    if (udpError.startsWith("engine-startup:")) {
        const QString detail = udpError.mid(QStringLiteral("engine-startup:").size());
        const QString report = tnr::diagnostics::failureReport(
            "Track N Race native telemetry engine startup failure", detail);
        QApplication::clipboard()->setText(report);
        QMessageBox::critical(this, "Telemetry Bridge Failed to Load",
            "Track N Race will continue without the native telemetry engine. However, "
            "pretty much nothing will work.\n\nThe full diagnostic report has been copied "
            "to your clipboard. Paste it into a message to the developer.\n\n" + report);
    }

    tnr::diagnostics::setFatalFlushHandler([this] {
        if (engine_) engine_->flushRecording();
    });

    diagnosticTimer_ = new QTimer(this);
    diagnosticTimer_->setInterval(10'000);
    connect(diagnosticTimer_, &QTimer::timeout, this,
            [this] { logAdditionalDiagnostics(QStringLiteral("periodic")); });
    if (additionalLoggingEnabled()) {
        resetAdditionalDiagnostics();
        diagnosticTimer_->start();
        QTimer::singleShot(0, this, [this] {
            if (additionalLoggingEnabled())
                logAdditionalDiagnostics(QStringLiteral("bridge-started"));
        });
    }
    tnr::diagnostics::setMemorySnapshotProvider(
        [this] { return memoryDiagnosticsSnapshot(); });
    tnr::diagnostics::setMemoryLoggingEnabled(memoryLogEnabled());

    // Discovery is deliberately deferred until the main window is fully built;
    // the checker itself enforces the persisted enable flag and 24-hour cadence.
    auto* updateChecker = new UpdateChecker(this);
    QTimer::singleShot(0, updateChecker, &UpdateChecker::checkOnStartup);
}

void MainWindow::offerRecordingFile(const QString& path) {
    if (path.isEmpty()) return;

    const QFileInfo fi(path);
    const QString suffix = fi.suffix().toLower();
    if (!fi.exists() || !fi.isFile() || (suffix != "tnrd" && suffix != "trnd")) return;

    const QString absolutePath = fi.absoluteFilePath();
    QMessageBox msgBox(this);
    msgBox.setWindowTitle("Open Session File");
    msgBox.setText("Are you sure you want to open this file?");
    msgBox.setInformativeText("Opening it will stop the event bridge and if you have an session right now with the game, it will be closed.\n\nSelected file: " + fi.fileName());
    msgBox.setIcon(QMessageBox::Warning);
    msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msgBox.setDefaultButton(QMessageBox::No);
    if (msgBox.exec() != QMessageBox::Yes) return;

    qInfo("[open] recording requested: '%s' exists=%d readable=%d size=%lld bytes",
          qUtf8Printable(absolutePath), fi.exists(), fi.isReadable(),
          static_cast<long long>(fi.size()));
    playback_->load(absolutePath);
}

QString MainWindow::lastDialogDirectory() const {
    const QString directory = settings.value("dialogs/lastDirectory").toString();
    return !directory.isEmpty() && QFileInfo::exists(directory) ? directory : QString();
}

void MainWindow::rememberDialogDirectory(const QString& path, bool isDirectory) {
    if (path.isEmpty()) return;
    settings.setValue("dialogs/lastDirectory",
                      isDirectory ? path : QFileInfo(path).absolutePath());
}

// Tyre view/graph settings used by the Settings dialog — the Overview page owns
// the widgets and persistence.
OverviewLayout::TyreView MainWindow::currentTyreView() {
    return overviewPage_ ? overviewPage_->currentTyreView() : OverviewLayout::TyreCards;
}

void MainWindow::setTyreView(OverviewLayout::TyreView v) {
    if (overviewPage_) overviewPage_->setTyreView(v);
}

bool MainWindow::tyreGraphLifeMode() const {
    return overviewPage_ ? overviewPage_->tyreGraphLifeMode() : true;
}

void MainWindow::setTyreGraphLifeMode(bool life) {
    if (overviewPage_) overviewPage_->setTyreGraphLifeMode(life);
    if (trendsPage_) trendsPage_->setTyreLifeMode(life);
    if (trendsPageB_) trendsPageB_->setTyreLifeMode(life);
}

MainWindow::~MainWindow() {
    if (diagnosticTimer_) diagnosticTimer_->stop();
    tnr::diagnostics::setMemoryLoggingEnabled(false);
    tnr::diagnostics::setMemorySnapshotProvider({});
    tnr::diagnostics::setFatalFlushHandler({});
    if (playback_) playback_->shutdown();
    persistPairStateFromEngine();
    TrackMapService::instance().setEngine(nullptr);
    // A lap-times dialog, map change or Analysis map may still be reading the
    // engine on the pool.
    QThreadPool::globalInstance()->waitForDone();
    // The engine's destructor stops the UDP thread and flushes/closes any active
    // .tnrd stream. Reset explicitly so it tears down before the sink it points at.
    engine_.reset();
}

// Export the currently-loaded .tnrd clip to Parquet. Mirrors the Electron flow
// (renderer button → main-process folder dialog + off-thread export + progress).
// tnrp::exportTnrdFileToParquet opens its own reader on the file, so this is
// independent of the live SessionModel and works while a clip is loaded. The
// library creates "<recording>_parquet" (numbered when taken) inside the folder
// the user picks.
void MainWindow::onExportParquetRequested() {
    if (exporting_) return;   // one export at a time (the overlay is up meanwhile)

    const QString src = playback_ ? playback_->loadedPath() : QString();
    if (src.isEmpty()) {
        QMessageBox::warning(this, "Export to Parquet", "No session file is loaded.");
        return;
    }

    const QFileInfo srcInfo(src);
    const QString lastDirectory = lastDialogDirectory();
    const QString startDirectory = lastDirectory.isEmpty() ? srcInfo.absolutePath() : lastDirectory;
    const QString destDir = QFileDialog::getExistingDirectory(
        this, "Export to Parquet", startDirectory, QFileDialog::ShowDirsOnly);
    if (destDir.isEmpty()) return;   // cancelled
    rememberDialogDirectory(destDir, true);

    exporting_ = true;
    exportStageLabel_->setText("Preparing export…");
    exportProgressBar_->setValue(0);
    exportOverlay_->setGeometry(container_->rect());
    exportOverlay_->raise();
    exportOverlay_->show();

    // Run off the GUI thread; progress()/finished() arrive here as queued signals.
    exportThread_ = new QThread(this);
    auto* worker = new ParquetExportWorker(src, destDir);
    worker->moveToThread(exportThread_);
    connect(exportThread_, &QThread::started, worker, &ParquetExportWorker::run);
    connect(worker, &ParquetExportWorker::progress, this, [this](int pct, const QString& stage) {
        exportProgressBar_->setValue(pct);
        exportStageLabel_->setText(stage);
    });
    connect(worker, &ParquetExportWorker::finished, this,
            [this](bool ok, const QString& folder, const QString& error) {
        exportOverlay_->hide();
        exporting_ = false;
        exportThread_ = nullptr;   // deleted below via the thread's finished() chain
        if (ok) {
            ToastSpec spec;
            spec.label = "Exported to Parquet";
            spec.sub   = QFileInfo(folder).fileName();
            spec.color = QColor("#37872D");
            spec.persistent = false;
            spec.dismissesPersistent = false;
            if (toasts_) toasts_->show(spec);
        } else if (error != "cancelled") {
            QMessageBox::warning(this, "Export Failed",
                error.isEmpty() ? "Could not export the session to Parquet." : error);
        }
    });
    // Tear-down: stop the thread's loop once the export finishes, then delete both.
    connect(worker, &ParquetExportWorker::finished, exportThread_, &QThread::quit);
    connect(exportThread_, &QThread::finished, worker, &QObject::deleteLater);
    connect(exportThread_, &QThread::finished, exportThread_, &QObject::deleteLater);
    exportThread_->start();
}

void MainWindow::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    scheduleNormalGeometryCapture();
    if (loadingOverlay_ && loadingOverlay_->isVisible() && container_)
        loadingOverlay_->setGeometry(container_->rect());
    if (exportOverlay_ && exportOverlay_->isVisible() && container_)
        exportOverlay_->setGeometry(container_->rect());
    // Keep any visible toasts pinned to the content area's top-right corner.
    Toast::updateAllPositions();
}

void MainWindow::moveEvent(QMoveEvent* e) {
    QMainWindow::moveEvent(e);
    scheduleNormalGeometryCapture();
}

// Cache the windowed geometry, but DEFERRED to the next event-loop turn. A resize
// from a maximize/minimize can arrive while isMaximized()/isMinimized() still read
// false (the state flag updates a beat later); reading the state synchronously here
// would record the maximized size as the windowed geometry — the root cause of the
// "maximized geometry gets stored" bug. By the time the deferred slot runs, the
// state is settled, so we only ever record a genuine windowed rect. Coalesced via
// captureScheduled_ so a burst of resize/move events triggers one capture.
void MainWindow::scheduleNormalGeometryCapture() {
    if (captureScheduled_) return;
    captureScheduled_ = true;
    QTimer::singleShot(0, this, [this] {
        captureScheduled_ = false;
        if (isVisible() && !isMaximized() && !isMinimized() && !isFullScreen()
            && !looksMaximized(geometry(), screen()))
            normalGeometry_ = geometry();
    });
}

bool MainWindow::eventFilter(QObject* obj, QEvent* e) {
    // Expose on our backing QWindow: the platform tells us when the window becomes
    // fully obscured (e.g. covered by another window) or visible again. On X11 and
    // Windows isExposed() flips with occlusion; on Wayland occlusion isn't reported
    // so this just no-ops there (minimize/hide still handled via changeEvent).
    if (obj == windowHandle() && e->type() == QEvent::Expose)
        updateRenderingState();
    return QMainWindow::eventFilter(obj, e);
}

void MainWindow::showEvent(QShowEvent* e) {
    QMainWindow::showEvent(e);
    // The backing QWindow only exists once the widget has been shown — install the
    // expose filter on first show so we can detect occlusion thereafter.
    if (!windowFilterHooked_) {
        if (QWindow* wh = windowHandle()) {
            wh->installEventFilter(this);
            windowFilterHooked_ = true;
        }
    }
    updateRenderingState();
}

void MainWindow::hideEvent(QHideEvent* e) {
    QMainWindow::hideEvent(e);
    updateRenderingState();
}

void MainWindow::closeEvent(QCloseEvent* e) {
    // normalGeometry_ always holds the windowed bounds (never the maximized rect),
    // so persist it as-is plus the maximized flag. Neither carries the minimized
    // state, so quitting minimized still reopens at the normal/maximized size.
    if (normalGeometry_.isValid())
        settings.setValue("window/normalGeometry", normalGeometry_);
    settings.setValue("window/maximized", isMaximized());
    QMainWindow::closeEvent(e);
}

// Computes whether the window is actually being displayed, and pauses/resumes the
// rendering subsystems accordingly. Recording (.tnrd writing) is unaffected.
void MainWindow::updateRenderingState() {
    const QWindow* wh = windowHandle();
    const bool active = isVisible()
                     && !(windowState() & Qt::WindowMinimized)
                     && (!wh || wh->isExposed());
    if (active != renderingActive_)
        setRenderingActive(active);
}

void MainWindow::setRenderingActive(bool on) {
    renderingActive_ = on;
    if (!idleMemoryTimer_) {
        idleMemoryTimer_ = new QTimer(this);
        connect(idleMemoryTimer_, &QTimer::timeout, this, [this] {
            if (renderingActive_) { idleMemoryTimer_->stop(); return; }
            tnr::idlememory::release();
            // The first pass waits out a quick alt-tab; later ones keep up
            // with what ingest touches while the window stays hidden.
            idleMemoryTimer_->setInterval(60000);
        });
    }
    if (on) {
        idleMemoryTimer_->stop();
        // Electron keeps the renderer's current publication intact while it is
        // hidden and catches presentation up on return.  Qt has no IPC boundary,
        // so keep ingesting into the same bounded model while presentation is
        // suspended, then publish the accumulated state once on resume.
        updatePlaybackDataRequirements();
        if (model_)    model_->setLiveFlushActive(true);
        if (sessionPage_) sessionPage_->setRenderingActive(true);
        // Playback state keeps advancing while presentation is suspended. Wake
        // the visible page at the latest cursor immediately instead of waiting
        // for another state packet (which may never arrive while paused).
        if (inPlayback_ && playback_) {
            const float t = playback_->currentTime();
            switch (currentPage_) {
                case Overview: if (overviewPage_) overviewPage_->setCurrentTime(t); break;
                case Analyze: if (analyzePage_) analyzePage_->setCurrentTime(t); break;
                case Tyres: if (tyresPage_) tyresPage_->setCurrentTime(t); break;
                case Trends: if (trendsPage_) trendsPage_->setCurrentTime(t); break;
                case Input: if (inputPage_) inputPage_->setCurrentTime(t); break;
                case Power: if (powerPage_) powerPage_->setCurrentTime(t); break;
                case Misc: if (miscPage_) miscPage_->setCurrentTime(t); break;
                default: break;
            }
        }
        catchUpSecondaryPage();
        flushUiRefresh();
    } else {
        // Pause presentation only. Do not zero the engine requirements: doing so
        // pruned the published playback history and made refocus look like a
        // rewind to an empty session.
        PresentationScheduler::instance().cancel(this);
        uiRefreshPending_ = false;
        idleMemoryTimer_->start(3000);
        if (model_)    model_->setLiveFlushActive(false);
        if (sessionPage_) sessionPage_->setRenderingActive(false);
    }
}

void MainWindow::changeEvent(QEvent* e) {
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::WindowStateChange) {
        auto* se = static_cast<QWindowStateChangeEvent*>(e);
        const bool wasMaximized = se->oldState() & Qt::WindowMaximized;
        const bool nowMaximized = isMaximized();

        if (!wasMaximized && nowMaximized) {
            // Entering maximized: normalGeometry_ still holds the geometry from just
            // BEFORE this maximize (tracking never records a maximized-sized rect).
            // Persist it right here so that closing while maximized restores to this
            // windowed geometry — never the maximized one.
            if (normalGeometry_.isValid())
                settings.setValue("window/normalGeometry", normalGeometry_);
        } else if (wasMaximized && !nowMaximized && !isMinimized() && !isFullScreen()
                   && normalGeometry_.isValid()) {
            // Un-maximizing: force our remembered windowed geometry (the WM may
            // otherwise restore a wrong size). Capture first — a WM restore-resize
            // could overwrite the member before the singleShot runs.
            const QRect target = normalGeometry_;
            QTimer::singleShot(0, this, [this, target] { setGeometry(target); });
        }
        updateRenderingState();            // minimize/restore toggles rendering
    }
}

// ── Slots ──────────────────────────────────────────────────────────────────

bool MainWindow::verticalChartLayout(Page page) const {
    const char* key = page == Input ? "pageLayouts/input"
        : page == Power ? "pageLayouts/power"
        : page == Tyres ? "pageLayouts/tyres" : nullptr;
    return key && settings.value(key, "grid").toString() == "vertical";
}

void MainWindow::setVerticalChartLayout(Page page, bool vertical) {
    if (page == Input && inputPage_)
        inputPage_->setPageLayout(vertical ? InputPageLayout::Vertical : InputPageLayout::Grid);
    if (page == Power && powerPage_) powerPage_->setVerticalLayout(vertical);
    if (page == Tyres && tyresPage_) tyresPage_->setVerticalLayout(vertical);
}

QString MainWindow::inputPedalLayout() const {
    const QString value = settings.value("pageLayouts/inputPedals", "combined").toString();
    return value == "split" || value == "combined2" ? value : "combined";
}

void MainWindow::setInputPedalLayout(const QString& layout) {
    if (!inputPage_) return;
    inputPage_->setPedalLayout(layout == "split" ? InputPedalLayout::Split
        : layout == "combined2" ? InputPedalLayout::Combined2
        : InputPedalLayout::Combined);
    schedulePlaybackDataRequirements();
}

bool MainWindow::tyresAllocationRack() const {
    return tyresPage_ ? tyresPage_->allocationRack()
                      : settings.value("pageLayouts/tyresAllocation", "list").toString() == "rack";
}

void MainWindow::setTyresAllocationRack(bool rack) {
    if (tyresPage_) tyresPage_->setAllocationRack(rack);
    else settings.setValue("pageLayouts/tyresAllocation", rack ? "rack" : "list");
}

QString MainWindow::trendsChartLayout() const {
    return trendsChartLayoutKey(trendsPage_ ? trendsPage_->chartLayout()
        : trendsChartLayoutFromKey(settings.value("pageLayouts/trends", "separate").toString()));
}

void MainWindow::setTrendsChartLayout(const QString& layout) {
    if (trendsPage_) trendsPage_->setChartLayout(trendsChartLayoutFromKey(layout));
    if (trendsPageB_) trendsPageB_->setChartLayout(trendsChartLayoutFromKey(layout));
}

bool MainWindow::miscSplitLayout(bool gForce) const {
    return miscPage_ && miscPage_->splitLayout(gForce);
}

void MainWindow::setMiscSplitLayout(bool gForce, bool split) {
    if (miscPage_) miscPage_->setSplitLayout(gForce, split);
}

void MainWindow::setOutputDirectory(const QString& dir) {
    outputDirectory = dir;
    settings.setValue("outputDirectory", dir);
    applyEngineLogging();
}

void MainWindow::setAutoRecord(bool checked) {
    wantRecord = checked;
    settings.setValue("autoRecord", checked);
    applyEngineLogging();
}

QString MainWindow::recordingScope(const QString& category) const {
    const QString value = settings.value(QStringLiteral("recording/scope/") + category).toString();
    // Round-trip through the library so an unknown value reads as its default.
    return QString::fromLatin1(tnrp::toString(tnrp::recordingScopeFromString(value.toStdString())));
}

void MainWindow::setRecordingScope(const QString& category, const QString& scope) {
    settings.setValue(QStringLiteral("recording/scope/") + category, scope);
    if (engine_) engine_->setRecordingScopes(recordingScopes());
}

tnrp::RecordingDiscard MainWindow::recordingDiscard() const {
    tnrp::RecordingDiscard discard;
    discard.rule = tnrp::recordingDiscardRuleFromString(
        settings.value(QStringLiteral("recording/discard/rule")).toString().toStdString());
    discard.minimumSeconds = tnrp::clampDiscardSeconds(
        settings.value(QStringLiteral("recording/discard/seconds"), tnrp::kDefaultDiscardSeconds).toInt());
    return discard;
}

void MainWindow::setRecordingDiscard(const tnrp::RecordingDiscard& discard) {
    settings.setValue(QStringLiteral("recording/discard/rule"),
                      QString::fromLatin1(tnrp::toString(discard.rule)));
    settings.setValue(QStringLiteral("recording/discard/seconds"), discard.minimumSeconds);
    if (engine_) engine_->setRecordingDiscard(discard);
}

tnrp::RecordingScopes MainWindow::recordingScopes() const {
    const auto read = [this](const char* category) {
        return tnrp::recordingScopeFromString(recordingScope(QString::fromLatin1(category)).toStdString());
    };
    tnrp::RecordingScopes scopes;
    scopes.practice   = read("practice");
    scopes.qualifying = read("qualifying");
    scopes.race       = read("race");
    scopes.timeTrial  = read("time_trial");
    return scopes;
}

// Push the current record intent to the engine's writer. Recording is suppressed
// while a clip is loaded for playback (matching the old "live UDP ignored during
// playback" behaviour) and resumed when the clip is closed.
void MainWindow::applyEngineLogging() {
    if (!engine_) return;
    const bool on = wantRecord && !outputDirectory.isEmpty() && !inPlayback_;
    engine_->setLogging(on, outputDirectory.toStdString());
}

void MainWindow::setTheme(const QString& theme) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    if (theme == "light")
        QApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
    else if (theme == "dark")
        QApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
    else
        QApplication::styleHints()->setColorScheme(Qt::ColorScheme::Unknown);
#endif
    settings.setValue("theme", theme);
    // Only reload Breeze's light/dark palette if Breeze is the active style; other
    // styles follow the theme via setColorScheme above.
    if (currentStyleName().compare("breeze", Qt::CaseInsensitive) == 0)
        applyBreezePalette(theme);
    // Re-evaluate whether the toolbar needs the window-colour override for the new
    // mode (forced light/dark over an opposite OS scheme).
    if (toolbar_) toolbar_->updateColorScheme();
    refreshAnalysisMapTheme();
}

// Tells the Analysis map directly once the palette is in place, and again on
// the next event-loop pass for styles whose palette follows the theme later.
void MainWindow::refreshAnalysisMapTheme() {
    if (!analyzePage_) return;
    analyzePage_->refreshMapTheme();
    QTimer::singleShot(0, this, [this] { analyzePage_->refreshMapTheme(); });
}

void MainWindow::setStyleName(const QString& name) {
    // Swap the active QStyle live — Qt repolishes every existing widget, so no
    // restart is needed. "system" restores the platform default captured at
    // startup (main.cpp), since by now it may already have been overridden.
    const bool breeze = name.compare("breeze", Qt::CaseInsensitive) == 0;
    // Leaving Breeze: give the palette back to the platform *before* the new style
    // polishes, so a style that sets its own palette (e.g. Kvantum) or relies on
    // the platform one (windows11) isn't left wearing Breeze's colours. Restore the
    // platform font and icon theme too, since Breeze swapped in Noto Sans + the
    // bundled Breeze icons.
    if (!breeze) {
        restoreDefaultPalette();
        restoreDefaultFont();
        restoreDefaultIconTheme();
    }

    // Breeze reloads its animation/window/shadow machinery when its application
    // palette is installed below. The compatibility hook is now a no-op for the
    // QRhi renderer, which safely survives widget repolishing.
    if (breeze)
        ChartView::suspendOpenGlForStyleChange();

    if (name == "system") {
        const QString def = qApp->property("defaultStyleName").toString();
        if (!def.isEmpty())
            setApplicationStyle(QStyleFactory::create(def),
                                def.compare("breeze", Qt::CaseInsensitive) == 0);
    } else {
        setApplicationStyle(QStyleFactory::create(name), breeze);
    }
    settings.setValue("style", name);
    // Breeze's plugin draws shapes but never sets a palette — apply the KDE one
    // after the style is in place, along with Breeze's default font (Noto Sans)
    // and the bundled Breeze icon theme. (No-ops in non-bundled builds.)
    if (breeze) {
        applyBreezePalette(currentTheme());
        applyBreezeFont();
        applyBreezeIconTheme();
    }
    if (breeze) {
        QTimer::singleShot(0, qApp, [] {
            ChartView::reapplyRenderSettings();
        });
    }
    // The toolbar override only applies under Breeze, so re-evaluate on style change.
    if (toolbar_) toolbar_->updateColorScheme();
    refreshAnalysisMapTheme();
}

void MainWindow::setToolbarLabels(bool checked) {
    settings.setValue("ui/toolbarShowLabels", checked);
    if (toolbar_) toolbar_->setShowLabels(checked);
    if (playback_) playback_->setShowLabels(checked);   // playback bar's Close File button
    // The map's Enlarge/Restore button follows the same toggle.
    if (TrackMapWidget* map = sessionPage_ ? sessionPage_->trackMap() : nullptr)
        map->setShowLabels(checked);
}

int MainWindow::weatherCompactLevel() const {
    const QVariant value = settings.value(
        tnr::compactKey(tnr::CompactSection::SessionWeather), 0);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const bool legacyBool = value.metaType().id() == QMetaType::Bool;
#else
    const bool legacyBool = value.type() == QVariant::Bool;
#endif
    // The former boolean Compact layout is now named Compact 2.
    if (legacyBool) return value.toBool() ? 2 : 0;
    return qBound(0, value.toInt(), 4);
}

void MainWindow::setWeatherCompactLevel(int level) {
    level = qBound(0, level, 4);
    settings.setValue(tnr::compactKey(tnr::CompactSection::SessionWeather), level);
    if (sessionPage_) sessionPage_->setWeatherCompactLevel(level);
    dirtySession_ = true;
    scheduleUiRefresh();
}

int MainWindow::headerCompactLevel() const {
    const QVariant value = settings.value(
        tnr::compactKey(tnr::CompactSection::SessionHeader), 0);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const bool legacyBool = value.metaType().id() == QMetaType::Bool;
#else
    const bool legacyBool = value.type() == QVariant::Bool;
#endif
    if (legacyBool) return value.toBool() ? 1 : 0;
    return qBound(0, value.toInt(), 3);
}

void MainWindow::setHeaderCompactLevel(int level) {
    level = qBound(0, level, 3);
    settings.setValue(tnr::compactKey(tnr::CompactSection::SessionHeader), level);
    if (sessionPage_) sessionPage_->setHeaderCompactLevel(level);
    dirtySession_ = true;
    scheduleUiRefresh();
}

void MainWindow::setAllDensity(tnr::DensityMode mode) {
    for (int i = 0; i < static_cast<int>(tnr::CompactSection::Count_); ++i)
        setDensitySection(static_cast<tnr::CompactSection>(i), mode);
}

std::optional<tnr::DensityMode> MainWindow::uniformDensity() const {
    using CS = tnr::CompactSection;
    std::optional<tnr::DensityMode> shared;
    for (int i = 0; i < static_cast<int>(CS::Count_); ++i) {
        const auto section = static_cast<CS>(i);
        if (section == CS::OverviewTyres || section == CS::SessionWeather ||
            section == CS::SessionHeader)
            continue;
        const tnr::DensityMode mode = densitySection(section);
        if (shared && *shared != mode) return std::nullopt;
        shared = mode;
    }
    return shared;
}

quint64 MainWindow::udpDatagramsReceived() const {
    return engine_ ? engine_->datagramsReceived() : 0;
}

void MainWindow::showFirstTimeSetup() {
    if (firstTimeSetup_) {
        firstTimeSetup_->raise();
        return;
    }
    auto* setup = new FirstTimeSetup(this, this);
    firstTimeSetup_ = setup;
    setup->open();
}

void MainWindow::setCompactSection(tnr::CompactSection s, bool on) {
    setDensitySection(s, on ? tnr::DensityMode::Compact : tnr::DensityMode::Normal);
}

tnr::DensityMode MainWindow::densitySection(tnr::CompactSection s) const {
    return tnr::densityFromValue(settings.value(tnr::compactKey(s), "normal"));
}

void MainWindow::setDensitySection(tnr::CompactSection s, tnr::DensityMode mode) {
    if (s == tnr::CompactSection::SessionWeather) {
        setWeatherCompactLevel(mode == tnr::DensityMode::Compact ? 1
                               : mode == tnr::DensityMode::Spacious ? 4 : 0);
        return;
    }
    if (s == tnr::CompactSection::SessionHeader) {
        setHeaderCompactLevel(mode == tnr::DensityMode::Compact ? 1
                              : mode == tnr::DensityMode::Spacious ? 3 : 0);
        return;
    }
    if (s == tnr::CompactSection::OverviewTyres) {
        setTyresCompactLevel(mode == tnr::DensityMode::Compact ? 1
                              : mode == tnr::DensityMode::Spacious ? 6 : 0);
        return;
    }
    settings.setValue(tnr::compactKey(s), tnr::densityValue(mode));
    // Rebuild only the affected section, then repaint. Overview stats/damage repaint
    // themselves in their setters (their cards refresh per-packet, not on the dirty
    // tick); the rest are repopulated via the coalesced refresh below (only the
    // visible page runs now, the others refresh when next shown).
    using CS = tnr::CompactSection;
    switch (s) {
        case CS::OverviewStats:   if (overviewPage_) overviewPage_->setStatsDensity(mode);  break;
        case CS::OverviewDamage:  if (overviewPage_) overviewPage_->setDamageDensity(mode); break;
        case CS::OverviewTyres:   break;
        case CS::StandingsTable:  if (standingsPage_) standingsPage_->setTableDensity(mode); dirtyTiming_ = true; break;
        case CS::StandingsTiming: if (standingsPage_) standingsPage_->setCardDensity(0, mode); dirtyRacePanel_ = true; break;
        case CS::StandingsErs: if (standingsPage_) standingsPage_->setCardDensity(1, mode); dirtyRacePanel_ = true; break;
        case CS::StandingsStrategy: if (standingsPage_) standingsPage_->setCardDensity(2, mode); dirtyRacePanel_ = true; break;
        case CS::SessionCards:    if (sessionPage_)  sessionPage_->setCardsDensity(mode);   dirtySession_  = true; break;
        case CS::SessionProximity: if (sessionPage_) sessionPage_->setProximityDensity(mode); dirtySession_ = true; break;
        case CS::SessionEvents:   if (sessionPage_)  sessionPage_->setEventsDensity(mode);  dirtyEvents_   = true; break;
        case CS::SessionWeather:  break; // handled by the integer-level path above
        case CS::SessionHeader:   break; // handled by the integer-level path above
        case CS::PowerCards:      if (powerPage_)    powerPage_->setDensityMode(mode);      dirtyPower_    = true; break;
        case CS::StrategySummary: if (strategyPage_) strategyPage_->setDensityMode(mode);   dirtyStrategy_ = true; break;
        case CS::TrendsSummary:   if (trendsPage_)   trendsPage_->setDensityMode(mode);     dirtyTrends_   = true; break;
        case CS::DamageSummary:   if (damagePage_)   damagePage_->setDensityMode(mode);     dirtyDamage_   = true; break;
        case CS::PlaybackBar:     if (playback_) playback_->setDensityMode(mode); break;
        default: break;
    }
    scheduleUiRefresh();
}

void MainWindow::setTyresCompactLevel(int level) {
    level = qBound(0, level, 6);
    settings.setValue(tnr::compactKey(tnr::CompactSection::OverviewTyres), level);
    if (overviewPage_) overviewPage_->setTyresLevel(level);
    dirtyTyres_ = true;
    scheduleUiRefresh();
}

void MainWindow::dispatchGraphView(tnr::GraphSection s, bool table) {
    using GS = tnr::GraphSection;
    switch (s) {
        case GS::OverviewTelemetry:  if (overviewPage_) overviewPage_->setTelemetryTable(table); break;
        // Tyre graphs are chosen independently for the Overview strip and the Tyres page.
        case GS::OverviewTyreSurface: if (overviewPage_) overviewPage_->setTyreGraphTable(0, table); break;
        case GS::OverviewTyreInner:   if (overviewPage_) overviewPage_->setTyreGraphTable(1, table); break;
        case GS::OverviewTyreBrake:   if (overviewPage_) overviewPage_->setTyreGraphTable(2, table); break;
        case GS::OverviewTyreWear:    if (overviewPage_) overviewPage_->setTyreGraphTable(3, table); break;
        case GS::OverviewTyreCardFL:  if (overviewPage_) overviewPage_->setCardTable(0, table); break;
        case GS::OverviewTyreCardFR:  if (overviewPage_) overviewPage_->setCardTable(1, table); break;
        case GS::OverviewTyreCardRL:  if (overviewPage_) overviewPage_->setCardTable(2, table); break;
        case GS::OverviewTyreCardRR:  if (overviewPage_) overviewPage_->setCardTable(3, table); break;
        case GS::TyreSurface:        if (tyresPage_) tyresPage_->setGraphSectionTable(0, table); break;
        case GS::TyreInner:          if (tyresPage_) tyresPage_->setGraphSectionTable(1, table); break;
        case GS::TyreBrake:          if (tyresPage_) tyresPage_->setGraphSectionTable(2, table); break;
        case GS::TyreWear:           if (tyresPage_) tyresPage_->setGraphSectionTable(3, table); break;
        case GS::TyreCardFL:         if (tyresPage_) tyresPage_->setCardTable(0, table); break;
        case GS::TyreCardFR:         if (tyresPage_) tyresPage_->setCardTable(1, table); break;
        case GS::TyreCardRL:         if (tyresPage_) tyresPage_->setCardTable(2, table); break;
        case GS::TyreCardRR:         if (tyresPage_) tyresPage_->setCardTable(3, table); break;
        case GS::InputGear:          if (inputPage_) inputPage_->setGraphSectionTable(0, table); break;
        case GS::InputThrottleBrake: if (inputPage_) inputPage_->setGraphSectionTable(1, table); break;
        case GS::InputThrottleBrakeOverlay: if (inputPage_) inputPage_->setGraphSectionTable(3, table); break;
        case GS::InputAccelerator:   if (inputPage_) inputPage_->setGraphSectionTable(4, table); break;
        case GS::InputBrake:         if (inputPage_) inputPage_->setGraphSectionTable(5, table); break;
        case GS::InputSteering:      if (inputPage_) inputPage_->setGraphSectionTable(2, table); break;
        case GS::PowerSplit:         if (powerPage_) powerPage_->setGraphSectionTable(0, table); break;
        case GS::PowerHarvest:       if (powerPage_) powerPage_->setGraphSectionTable(1, table); break;
        case GS::PowerStore:         if (powerPage_) powerPage_->setGraphSectionTable(2, table); break;
        case GS::PowerFuel:          if (powerPage_) powerPage_->setGraphSectionTable(3, table); break;
        case GS::MiscGForce:         if (miscPage_) miscPage_->setGraphSectionTable(0, table); break;
        case GS::MiscRideHeight:     if (miscPage_) miscPage_->setGraphSectionTable(1, table); break;
        case GS::MiscGLateral:       if (miscPage_) miscPage_->setGraphSectionTable(2, table); break;
        case GS::MiscGLongitudinal:  if (miscPage_) miscPage_->setGraphSectionTable(3, table); break;
        case GS::MiscRideFront:      if (miscPage_) miscPage_->setGraphSectionTable(4, table); break;
        case GS::MiscRideRear:       if (miscPage_) miscPage_->setGraphSectionTable(5, table); break;
        default: break;
    }
}

void MainWindow::setGraphView(tnr::GraphSection s, bool table) {
    settings.setValue(tnr::graphViewKey(s), table);
    dispatchGraphView(s, table);
}

void MainWindow::applyGraphViews() {
    for (int i = 0; i < (int)tnr::GraphSection::Count_; ++i) {
        const tnr::GraphSection s = (tnr::GraphSection)i;
        dispatchGraphView(s, graphView(s));
    }
}

void MainWindow::setContrastThreshold(float val) {
    settings.setValue("ui/contrastThreshold", val);
    dirtyTiming_ = true;
    scheduleUiRefresh();
}

void MainWindow::setChartMsaaSamples(int samples) {
    settings.setValue("ui/chartMsaaSamples", samples);
    ChartView::reapplyRenderSettings();   // live re-apply to every chart, no restart
}

void MainWindow::setChartGraphicsBackend(const QString& backend) {
    settings.setValue("ui/chartGraphicsBackend", backend);
}

void MainWindow::setChartFpsInFocus(int fps) {
    settings.setValue("ui/chartFpsInFocus", fps);
    PresentationScheduler::instance().configureChartFrameRates(
        chartFpsInFocus(), chartFpsOutOfFocus());
}

void MainWindow::setChartFpsOutOfFocus(int fps) {
    settings.setValue("ui/chartFpsOutOfFocus", fps);
    PresentationScheduler::instance().configureChartFrameRates(
        chartFpsInFocus(), chartFpsOutOfFocus());
}

void MainWindow::setDeltaUpdateInterval(int ms) {
    if (ms != 0 && ms != 250 && ms != 500 && ms != 1000) ms = 0;
    settings.setValue("ui/deltaUpdateInterval", ms);
    lastToolbarDeltaUpdateMs_ = -1;
}

void MainWindow::resetAdditionalDiagnostics() {
    diagnosticStartedAtMs_ = QDateTime::currentMSecsSinceEpoch();
    diagnosticJsonRows_ = 0;
    diagnosticJsonBytes_ = 0;
    diagnosticBinaryCallbacks_ = 0;
    diagnosticBinaryBytes_ = 0;
    diagnosticWarnedNoDatagrams_ = false;
    diagnosticWarnedNoOutput_ = false;
    diagnosticWarnedNoConsumerMask_ = false;
}

void MainWindow::setAdditionalLoggingEnabled(bool on) {
    const bool changed = additionalLoggingEnabled() != on;
    additionalLogging_ = on;
    settings.setValue("debug/additionalLogging", on);
    if (engine_) engine_->setDiagnosticsEnabled(on);
    if (!diagnosticTimer_) return;

    if (on) {
        resetAdditionalDiagnostics();
        diagnosticTimer_->start();
        logAdditionalDiagnostics(changed ? QStringLiteral("settings-enabled")
                                         : QStringLiteral("settings-applied"));
    } else {
        diagnosticTimer_->stop();
        if (changed)
            qInfo("[telemetry-diagnostics][qt] additional logging disabled");
    }
}

void MainWindow::setMemoryLogEnabled(bool on) {
    settings.setValue("debug/memoryLog", on);
    tnr::diagnostics::setMemoryLoggingEnabled(on);
}

QJsonObject MainWindow::memoryDiagnosticsSnapshot() const {
    // Same split as Electron's ram_usage.log telemetry_data: "main" is the
    // native engine side, "renderer" is what the UI holds (session model and
    // chart buffers). Diagnostics wraps this into the shared sample layout.
    const auto number = [](auto value) { return static_cast<double>(value); };
    const QString sampledAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    const QString mode = inPlayback_ ? QStringLiteral("playback")
                                     : QStringLiteral("realtime");

    QJsonObject renderer;
    renderer["sampled_at"] = sampledAt;
    renderer["mode"] = mode;
    renderer["active_page"] = static_cast<int>(currentPage_);
    const QJsonObject session = model_ ? model_->retentionDiagnostics() : QJsonObject{};
    renderer["session_model"] = session;
    const QJsonObject charts = ChartView::retentionDiagnostics();
    renderer["chart_buffers"] = charts;
    const quint64 rendererBytes =
        static_cast<quint64>(session.value("estimated_retained_bytes").toDouble()) +
        static_cast<quint64>(charts.value("cpu_bytes").toDouble()) +
        static_cast<quint64>(charts.value("gpu_buffer_bytes").toDouble());
    renderer["estimated_retained_bytes"] = number(rendererBytes);
    renderer["estimate_basis"] = QStringLiteral(
        "session-model QVector/QHash allocated capacity, chart series sample capacity and staging caches; QRhi buffer sizes are exact");

    QJsonObject snapshot;
    snapshot["sampled_at"] = sampledAt;
    snapshot["mode"] = mode;
    snapshot["renderer_visible"] = renderingActive_;
    quint64 retainedBytes = 0;

    if (engine_) {
        const auto runtime = engine_->runtimeMemoryStats();
        const auto history = engine_->liveHistoryMemoryStats();
        const auto strategy = engine_->strategyMemoryStats();
        const auto writer = engine_->writerMemoryStats();

        QJsonObject runtimeJson;
        runtimeJson["retained_bytes"] = number(runtime.retainedBytes);
        runtimeJson["duplicate_cache_used_bytes"] = number(runtime.duplicateCacheUsedBytes);
        runtimeJson["duplicate_cache_capacity_bytes"] = number(runtime.duplicateCacheCapacityBytes);
        runtimeJson["latest_row_cache_used_bytes"] = number(runtime.latestRowCacheUsedBytes);
        runtimeJson["latest_row_cache_capacity_bytes"] = number(runtime.latestRowCacheCapacityBytes);
        runtimeJson["playback_path_capacity_bytes"] = number(runtime.playbackPathCapacityBytes);
        runtimeJson["datagrams_processed"] = number(runtime.datagramsProcessed);
        runtimeJson["parser_rows_produced"] = number(runtime.parserRowsProduced);
        runtimeJson["parser_binary_bytes_produced"] = number(runtime.parserBinaryBytesProduced);
        snapshot["native_engine_runtime"] = runtimeJson;

        // The engine's live V6 store: laps being built, and committed chunks.
        // It is the recording writer's V6 writer, so its bytes are counted
        // under native_recording_writer and retained_bytes here is 0.
        QJsonObject historyJson;
        historyJson["retained_bytes"] = number(history.retainedBytes);
        historyJson["builder_capacity_bytes"] = number(history.builderCapacityBytes);
        historyJson["pending_lap_count"] = number(history.pendingLapCount);
        historyJson["pending_lap_bytes"] = number(history.pendingLapBytes);
        historyJson["committed_lap_count"] = number(history.committedLapCount);
        historyJson["chunk_count"] = number(history.chunkCount);
        historyJson["chunk_bytes"] = number(history.chunkBytes);
        historyJson["shared_records"] = number(history.sharedRecords);
        historyJson["shared_bytes"] = number(history.sharedBytes);
        historyJson["queued_jobs"] = number(history.queuedJobs);
        historyJson["queued_row_bytes"] = number(history.queuedRowBytes);
        historyJson["queued_reads"] = number(history.queuedReads);
        snapshot["native_live_history"] = historyJson;

        QJsonObject strategyJson;
        strategyJson["subscribed"] = strategy.subscribed;
        strategyJson["retained_bytes"] = number(strategy.retainedBytes);
        strategyJson["cache_capacity_bytes"] = number(strategy.cacheCapacityBytes);
        strategyJson["queued_work_items"] = number(strategy.queuedWorkItems);
        strategyJson["queued_rows"] = number(strategy.queuedRows);
        strategyJson["queued_retained_bytes"] = number(strategy.queuedRetainedBytes);
        strategyJson["active_retained_bytes"] = number(strategy.activeRetainedBytes);
        strategyJson["processor_retained_bytes"] = number(strategy.processor.retainedBytes);
        strategyJson["rollback_retained_bytes"] = number(strategy.rollback.retainedBytes);
        snapshot["native_strategy"] = strategyJson;

        QJsonObject writerJson;
        writerJson["stream_active"] = writer.streamActive;
        writerJson["retained_bytes"] = number(writer.retainedBytes);
        writerJson["queued_events"] = number(writer.queuedEvents);
        writerJson["queued_retained_bytes"] = number(writer.queuedRetainedBytes);
        writerJson["rolling_entries"] = number(writer.rollingEntries);
        writerJson["rolling_payload_bytes"] = number(writer.rollingPayloadBytes);
        writerJson["rolling_payload_capacity_bytes"] = number(writer.rollingPayloadCapacityBytes);
        snapshot["native_recording_writer"] = writerJson;

        retainedBytes += static_cast<quint64>(runtime.retainedBytes) +
            static_cast<quint64>(history.retainedBytes) +
            static_cast<quint64>(strategy.retainedBytes) +
            static_cast<quint64>(writer.retainedBytes);
    }

    snapshot["retained_bytes"] = number(retainedBytes);
    snapshot["byte_basis"] = QStringLiteral(
        "estimated native engine-cache, live-history, Strategy, and recording-writer allocation capacity; parser and writer activity counters are reported separately");

    QJsonObject result;
    result["mode"] = mode;
    result["attribution_scope"] = QStringLiteral(
        "Qt session model, chart CPU samples/staging and QRhi GPU buffers, native engine-cache/recording-writer/Strategy allocation capacity, and native live-history allocation capacity; "
        "parser/writer activity counters and native allocator counters are reported separately from retained totals");
    result["main"] = snapshot;
    result["renderer"] = renderer;
    return result;
}

void MainWindow::logAdditionalDiagnostics(const QString& reason) {
    if (!additionalLoggingEnabled()) return;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 elapsed = qMax<qint64>(0, now - diagnosticStartedAtMs_);
    QJsonObject native;
    tnrp::Engine::LiveDiagnostics live{};
    if (engine_) {
        live = engine_->liveDiagnostics();
        native["udp_running"] = live.udpRunning;
        native["in_playback"] = live.inPlayback;
        native["recording"] = live.recording;
        native["datagrams"] = static_cast<double>(live.datagrams);
        native["bytes"] = static_cast<double>(live.bytes);
        native["too_short"] = static_cast<double>(live.tooShort);
        native["unsupported_format"] = static_cast<double>(live.unsupportedFormat);
        native["parser_dropped"] = static_cast<double>(live.parserDropped);
        native["accepted"] = static_cast<double>(live.accepted);
        native["rows_produced"] = static_cast<double>(live.rowsProduced);
        native["binary_bytes_produced"] = static_cast<double>(live.binaryBytesProduced);
        native["no_output"] = static_cast<double>(live.noOutput);
        native["last_incoming_format"] = live.lastIncomingFormat;
        native["last_packet_id"] = live.lastPacketId;
        native["last_datagram_length"] = live.lastDatagramLength;
        native["last_session_time"] = live.lastSessionTime;
        native["consumer_row_mask"] = static_cast<double>(live.consumerRowMask);
        native["consumer_history_mask"] = static_cast<double>(live.consumerHistoryMask);
        native["consumer_window_seconds"] = live.consumerWindowSeconds;
        native["udp_error"] = QString::fromStdString(engine_->udpLastError());
    }

    QJsonObject frontend;
    frontend["json_rows"] = static_cast<double>(diagnosticJsonRows_);
    frontend["json_bytes"] = static_cast<double>(diagnosticJsonBytes_);
    frontend["binary_callbacks"] = static_cast<double>(diagnosticBinaryCallbacks_);
    frontend["binary_bytes"] = static_cast<double>(diagnosticBinaryBytes_);
    frontend["rendering_active"] = renderingActive_;
    frontend["active_page"] = static_cast<int>(currentPage_);
    frontend["playback_seek_installing"] = playbackSeekInstalling_;
    frontend["ui_refresh_pending"] = uiRefreshPending_;

    QJsonObject health;
    health["reason"] = reason;
    health["elapsed_ms"] = static_cast<double>(elapsed);
    health["engine_ready"] = engine_ != nullptr;
    health["mode"] = inPlayback_ ? QStringLiteral("playback")
                                  : QStringLiteral("realtime");
    health["native"] = native;
    health["frontend"] = frontend;
    const QByteArray encoded = QJsonDocument(health).toJson(QJsonDocument::Compact);
    qInfo("[telemetry-diagnostics][qt] health: %s", encoded.constData());

    const quint64 produced = live.rowsProduced + live.binaryBytesProduced;
    if (engine_ && !inPlayback_ && elapsed >= 10'000 && live.datagrams == 0 &&
        !diagnosticWarnedNoDatagrams_) {
        diagnosticWarnedNoDatagrams_ = true;
        qWarning("[telemetry-diagnostics][qt] Listener is running but has received zero UDP datagrams. Check the game UDP destination IP/port, network interface, firewall, and whether UDP telemetry is enabled.");
    } else if (engine_ && !inPlayback_ && live.datagrams > 0 && produced == 0 &&
               !diagnosticWarnedNoOutput_) {
        diagnosticWarnedNoOutput_ = true;
        qWarning("[telemetry-diagnostics][qt] UDP datagrams are reaching the native socket but the parser has produced no telemetry output. Inspect formats, packet IDs, short/unsupported packets, parser drops, and the consumer masks in the health snapshot.");
    }
    if (engine_ && elapsed >= 10'000 && live.consumerRowMask == 0 &&
        !diagnosticWarnedNoConsumerMask_) {
        diagnosticWarnedNoConsumerMask_ = true;
        qWarning("[telemetry-diagnostics][qt] Native consumerRowMask is still zero; no visible Qt page has declared telemetry requirements.");
    }
}

void MainWindow::setReduceAnimations(bool on) {
    settings.setValue("ui/reduceAnimations", on);
    if (toolbar_) toolbar_->setReduceAnimations(on);
    if (TrackMapWidget* map = sessionPage_ ? sessionPage_->trackMap() : nullptr)
        map->setReduceAnimations(on);
}

void MainWindow::setTrackMapLabelMode(int mode) {
    settings.setValue("ui/trackMapLabelMode", mode);
    if (TrackMapWidget* map = sessionPage_ ? sessionPage_->trackMap() : nullptr) {
        map->setLabelMode(static_cast<TrackMapWidget::LabelMode>(mode));
    }
}

void MainWindow::setTrackMapSectorColors(bool on) {
    settings.setValue("ui/trackMapSectorColors", on);
    if (TrackMapWidget* map = sessionPage_ ? sessionPage_->trackMap() : nullptr)
        map->setSectorColors(on);
    if (analyzePage_) analyzePage_->setMapAppearance(on, trackMapOpacity());
}

void MainWindow::setTrackMapOpacity(int pct) {
    settings.setValue("ui/trackMapOpacity", pct);
    if (TrackMapWidget* map = sessionPage_ ? sessionPage_->trackMap() : nullptr)
        map->setMapOpacity(pct / 100.0);
    if (analyzePage_) analyzePage_->setMapAppearance(trackMapSectorColors(), pct);
}

void MainWindow::setTrackMapIdleTimeout(int secs) {
    settings.setValue("ui/trackMapIdleTimeout", secs);
    if (TrackMapWidget* map = sessionPage_ ? sessionPage_->trackMap() : nullptr)
        map->setIdleTimeout(secs);
}

void MainWindow::setProtocolOverride(const QString& ovr) {
    settings.setValue("protocolOverride", ovr);
    if (engine_) engine_->setOverride(tnrp::overrideFromString(ovr.toStdString()));
}

QByteArray MainWindow::teamColorCatalogJson() const {
    return engine_ ? QByteArray::fromStdString(engine_->teamColorCatalogJson())
                   : QByteArrayLiteral("{}");
}

QByteArray MainWindow::teamColorOverridesJson() const {
    return serializeTeamColorOverrides(parseTeamColorOverrides(
        settings.value("teamColorOverrides", QByteArrayLiteral("{}"))
            .toByteArray()));
}

void MainWindow::setTeamColorOverridesJson(const QByteArray& json) {
    const tnrp::TeamColorOverrides overrides = parseTeamColorOverrides(json);
    settings.setValue("teamColorOverrides", serializeTeamColorOverrides(overrides));
    if (engine_) engine_->setTeamColorOverrides(overrides);
}

bool MainWindow::chartDynamicYAxis(tnr::GraphSection section) const {
    return model_ && model_->dynamicYAxis(section);
}

void MainWindow::setChartDynamicYAxis(tnr::GraphSection section, bool dynamic) {
    if (model_) model_->setDynamicYAxis(section, dynamic);
}

bool MainWindow::chartAnalysisDynamicYAxis(const QString& scaleKey) const {
    return model_ && model_->analysisDynamicYAxis(scaleKey);
}

void MainWindow::setChartAnalysisDynamicYAxis(const QString& scaleKey, bool dynamic) {
    if (model_) model_->setAnalysisDynamicYAxis(scaleKey, dynamic);
}

bool MainWindow::chartSecondaryVerticalCrosshair() const {
    return model_ && model_->secondaryVerticalCrosshair();
}

bool MainWindow::chartSecondaryHorizontalCrosshair() const {
    return model_ && model_->secondaryHorizontalCrosshair();
}

void MainWindow::setChartSecondaryCrosshairs(bool vertical, bool horizontal) {
    if (model_) model_->setSecondaryCrosshairs(vertical, horizontal);
}

QVector<UdpForwardTargetSetting> MainWindow::udpForwardTargets() const {
    QVector<UdpForwardTargetSetting> targets;
    const QJsonDocument document = QJsonDocument::fromJson(
        settings.value("udp/forwardTargets", "[]").toByteArray());
    if (!document.isArray()) return targets;

    const QJsonArray array = document.array();
    const qsizetype count = std::min<qsizetype>(
        array.size(), static_cast<qsizetype>(tnrp::kMaxUdpForwardTargets));
    targets.reserve(count);
    for (qsizetype i = 0; i < count; ++i) {
        const QJsonObject object = array.at(i).toObject();
        if (!object.value("address").isString() || !object.value("port").isDouble())
            continue;
        targets.push_back({object.value("address").toString(), object.value("port").toInt()});
    }
    return targets;
}

// The saved forwarding channels as the engine takes them; none while forwarding is off.
static std::vector<tnrp::UdpForwardTarget> engineForwardTargets(
    bool forwardingEnabled, const QVector<UdpForwardTargetSetting>& targets)
{
    std::vector<tnrp::UdpForwardTarget> result;
    if (!forwardingEnabled) return result;
    for (const UdpForwardTargetSetting& target : targets) {
        const QString address = target.address.trimmed();
        if (address.isEmpty() || target.port < 1 || target.port > 65535)
            continue;
        result.push_back({address.toStdString(), static_cast<uint16_t>(target.port)});
    }
    return result;
}

// As Electron: a failed bind leaves the engine running unbound, so file
// analysis, playback and pairing still work; only UDP status reports it.
static QString udpBindError(const tnrp::Engine& engine, int port) {
    const QString nativeError = QString::fromStdString(engine.udpLastError());
    if (!nativeError.isEmpty()) return nativeError;
    return QString("Failed to bind to UDP port %1.\n"
                   "Is another telemetry tool or Track-N-Race already open?")
        .arg(port);
}

QString MainWindow::applyUdpConfiguration(
    int port, const QString& bindAddress, bool forwardingEnabled,
    const QVector<UdpForwardTargetSetting>& targets)
{
    // Match Electron's apply order exactly: the draft becomes persisted state
    // before restart, and a bind/start failure does not roll those values back.
    QJsonArray serializedTargets;
    for (const UdpForwardTargetSetting& target : targets) {
        if (serializedTargets.size() >= static_cast<qsizetype>(tnrp::kMaxUdpForwardTargets))
            break;
        QJsonObject object;
        object.insert("address", target.address.trimmed());
        object.insert("port", target.port);
        serializedTargets.append(object);
    }
    settings.setValue("udp/port", port);
    settings.setValue("udp/bindAddress", bindAddress);
    settings.setValue("udp/forwardingEnabled", forwardingEnabled);
    settings.setValue("udp/forwardTargets",
                      QJsonDocument(serializedTargets).toJson(QJsonDocument::Compact));

    // Only the listener is rebound: the engine keeps its live session, the
    // pages' data requirements, an open recording and paired devices. Without
    // an engine (its startup failed) there is one to create first.
    QString error;
    if (!engine_) {
        error = recreateEngine();
    } else if (!engine_->restartUdp(static_cast<uint16_t>(udpPort()),
                                    udpBindAddress().toStdString(),
                                    engineForwardTargets(udpForwardingEnabled(),
                                                         udpForwardTargets()))) {
        error = udpBindError(*engine_, udpPort());
    }
    showUdpListenerStatus(error);
    return error;
}

void MainWindow::showUdpListenerStatus(const QString& error) {
    if (error != udpListenerError_) {
        udpListenerError_ = error;
        emit udpListenerStatusChanged(error);
    }
    if (!toolbar_) return;
    static const QString kEnginePrefix = QStringLiteral("engine-startup:");
    toolbar_->setUdpError(error.startsWith(kEnginePrefix) ? error.mid(kEnginePrefix.size()) : error);
}

void MainWindow::receivePairState(const QByteArray& publicStateJson,
                                  const QByteArray& persistedStateJson,
                                  const QString& fallbackError) {
    if (!persistedStateJson.isEmpty()) {
        storePairEngineState(persistedStateJson);
        QJsonParseError persistedError;
        const QJsonDocument persisted = QJsonDocument::fromJson(
            persistedStateJson, &persistedError);
        if (persistedError.error == QJsonParseError::NoError &&
            persisted.isObject() && persisted.object().value("enabled").isBool()) {
            settings.setValue("pairing/enabled",
                              persisted.object().value("enabled").toBool());
        }
    }

    PairServiceState next;
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(publicStateJson, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        next.error = fallbackError.isEmpty()
            ? QStringLiteral("The native paired-display state was invalid.")
            : fallbackError;
        pairServiceState_ = std::move(next);
        emit pairServiceStateChanged();
        return;
    }

    const QJsonObject object = document.object();
    next.enabled = object.value("enabled").toBool(false);
    next.serverId = object.value("serverId").toString();
    const int port = object.value("port").toInt(20779);
    next.port = port >= 1 && port <= 65535 ? port : 20779;
    next.pairingOpen = object.value("pairingOpen").toBool(false);
    next.pairingExpiresAt = object.value("pairingExpiresAt").toInteger(0);
    next.matchingCode = object.value("matchingCode").toString();
    next.qrPayload = object.value("qrPayload").toString();
    const QJsonObject pending = object.value("pendingDevice").toObject();
    next.pendingDeviceId = pending.value("id").toString();
    next.pendingDeviceName = pending.value("name").toString();
    next.error = object.value("error").toString();
    if (next.error.isEmpty()) next.error = fallbackError;
    const QJsonArray devices = object.value("devices").toArray();
    next.devices.reserve(devices.size());
    for (const QJsonValue& value : devices) {
        if (!value.isObject()) continue;
        const QJsonObject device = value.toObject();
        const QString id = device.value("id").toString();
        if (id.isEmpty()) continue;
        next.devices.push_back({
            id,
            device.value("name").toString(),
            device.value("pairedAt").toInteger(0),
            device.value("lastSeenAt").toInteger(0),
            device.value("connected").toBool(false),
        });
    }
    pairServiceState_ = std::move(next);
    emit pairServiceStateChanged();
}

void MainWindow::syncPairStateFromEngine(const QString& fallbackError) {
    if (!engine_) {
        pairServiceState_.error = fallbackError.isEmpty()
            ? QStringLiteral("The telemetry engine is not available.")
            : fallbackError;
        emit pairServiceStateChanged();
        return;
    }
    const std::string publicState = engine_->pairStateJson();
    const std::string persistedState = engine_->pairPersistedStateJson();
    receivePairState(
        QByteArray(publicState.data(), static_cast<qsizetype>(publicState.size())),
        QByteArray(persistedState.data(), static_cast<qsizetype>(persistedState.size())),
        fallbackError);
}

void MainWindow::persistPairStateFromEngine() {
    if (!engine_) return;
    const std::string persistedState = engine_->pairPersistedStateJson();
    if (persistedState.empty()) return;
    const QByteArray encoded(persistedState.data(),
                             static_cast<qsizetype>(persistedState.size()));
    storePairEngineState(encoded);
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(encoded, &parseError);
    if (parseError.error == QJsonParseError::NoError && document.isObject() &&
        document.object().value("enabled").isBool()) {
        settings.setValue("pairing/enabled",
                          document.object().value("enabled").toBool());
    }
}

void MainWindow::storePairEngineState(const QByteArray& json) {
    if (keepStoredPairState_ || json == storedPairEngineState_) return;
    settings.setValue("pairing/engineState", PairStateVault::seal(json));
    storedPairEngineState_ = json;
}

void MainWindow::setPairServiceEnabled(bool enabled) {
    if (!engine_) {
        syncPairStateFromEngine();
        return;
    }
    QString error;
    if (enabled) {
        std::string nativeError;
        engine_->pairStart(&nativeError);
        error = QString::fromStdString(nativeError);
    } else {
        engine_->pairStop(true);
    }
    syncPairStateFromEngine(error);
}

void MainWindow::openPairingWindow() {
    if (!engine_) {
        syncPairStateFromEngine();
        return;
    }
    engine_->pairOpenWindow();
    syncPairStateFromEngine();
}

void MainWindow::closePairingWindow() {
    if (!engine_) return;
    engine_->pairCloseWindow();
    syncPairStateFromEngine();
}

void MainWindow::respondToPairing(bool approve) {
    if (!engine_) return;
    engine_->pairRespond(approve);
    syncPairStateFromEngine();
}

void MainWindow::removePairDevice(const QString& id) {
    if (!engine_ || id.isEmpty()) return;
    engine_->pairRemoveDevice(id.toStdString());
    syncPairStateFromEngine();
}

// Engine calls take its lock, which playback holds, so they run off the GUI
// thread. The pool is drained before the engine is destroyed.
void MainWindow::setLapHistoryCar(int carIdx) {
    tnrp::Engine* engine = engine_.get();
    if (!engine) return;
    QThreadPool::globalInstance()->start([engine, carIdx] { engine->setLapHistoryCar(carIdx); });
}

int MainWindow::claimLapHistoryCar(int carIdx) {
    const int id = nextLapHistoryClaim_++;
    lapHistoryClaims_.push_back({id, carIdx});
    setLapHistoryCar(carIdx);
    return id;
}

void MainWindow::releaseLapHistoryCar(int claimId) {
    const auto it = std::find_if(lapHistoryClaims_.begin(), lapHistoryClaims_.end(),
        [claimId](const LapHistoryClaim& claim) { return claim.id == claimId; });
    if (it == lapHistoryClaims_.end()) return;
    const bool newest = it + 1 == lapHistoryClaims_.end();
    lapHistoryClaims_.erase(it);
    if (newest) setLapHistoryCar(lapHistoryClaims_.isEmpty() ? -1 : lapHistoryClaims_.last().carIdx);
}

// Electron: the playback driver index, else the timing row's player.
int MainWindow::streamedDriverIndex() const {
    if (inPlayback_ && playback_ && playback_->currentPlaybackDriverIndex() >= 0)
        return playback_->currentPlaybackDriverIndex();
    return lastTimingData ? lastTimingData->player_idx : -1;
}

// The Trends page claims its driver's lap history while it is shown. A new
// claim drops the page's held history: a row left from an earlier claim may
// describe another car or cursor.
void MainWindow::syncTrendsDriver() {
    if (!trendsPage_) return;
    const int driver = streamedDriverIndex();
    const bool wanted = currentPage_ == Trends && driver >= 0;
    if (driver != trendsPage_->driver()) {
        trendsPage_->setDriver(driver);
        if (trendsLapHistoryClaim_) { releaseLapHistoryCar(trendsLapHistoryClaim_); trendsLapHistoryClaim_ = 0; }
    }
    if (wanted && !trendsLapHistoryClaim_) {
        trendsPage_->clearLapHistory();
        trendsLapHistoryClaim_ = claimLapHistoryCar(driver);
    } else if (!wanted && trendsLapHistoryClaim_) {
        releaseLapHistoryCar(trendsLapHistoryClaim_);
        trendsLapHistoryClaim_ = 0;
    }
}

QString MainWindow::recreateEngine() {
    lastRaceLeader_.reset();
    // Startup, and the fallback when no engine exists. A changed UDP
    // configuration rebinds the running engine instead (applyUdpConfiguration).
    if (playback_) playback_->setEngine(nullptr);
    if (engine_) engine_->flushRecording();
    persistPairStateFromEngine();
    TrackMapService::instance().setEngine(nullptr);
    // A lap-times subscription call, map change or Analysis map may still be
    // using the engine on the pool.
    QThreadPool::globalInstance()->waitForDone();
    engine_.reset();

    tnrp::Config cfg;
    cfg.port            = static_cast<uint16_t>(udpPort());
    cfg.bindAddress     = udpBindAddress().toStdString();
    cfg.protocol        = tnrp::overrideFromString(currentProtocolOverride().toStdString());
    cfg.teamColorOverrides = parseTeamColorOverrides(
        settings.value("teamColorOverrides", QByteArrayLiteral("{}"))
            .toByteArray());
    settings.setValue("teamColorOverrides",
                      serializeTeamColorOverrides(cfg.teamColorOverrides));
    cfg.binaryPlayback  = true;
    cfg.sparseV6Playback = true;
    // As Electron: V6 seek/history payloads arrive as typed column blocks read
    // on a second archive handle, instead of per-row JSON patches.
    cfg.columnarV6History = true;
    cfg.hotRowsAsJson   = false;
    cfg.pairEnabled     = settings.value("pairing/enabled", false).toBool();
    cfg.pairPort        = 20779;
    const QString hostName = QHostInfo::localHostName().trimmed();
    cfg.pairName        = (hostName.isEmpty() ? QStringLiteral("Track N Race") : hostName)
                              .toStdString();
    {
        const auto opened = PairStateVault::open(
            settings.value("pairing/engineState").toByteArray());
        keepStoredPairState_ = !opened.has_value();
        if (keepStoredPairState_)
            qWarning("[pair] saved pairings could not be decrypted; kept but unused this session");
        storedPairEngineState_ = opened.value_or(QByteArray());
        cfg.pairStateJson = storedPairEngineState_.toStdString();
    }
    cfg.loggingEnabled  = wantRecord && !outputDirectory.isEmpty() && !inPlayback_;
    cfg.outputDirectory = outputDirectory.toStdString();
    cfg.recordingScopes = recordingScopes();
    cfg.recordingDiscard = recordingDiscard();
    cfg.udpForwardTargets = engineForwardTargets(udpForwardingEnabled(), udpForwardTargets());

    try {
        engine_ = std::make_unique<tnrp::Engine>(cfg, engineSink_);
        engine_->setDiagnosticsEnabled(additionalLoggingEnabled());
        if (playback_) playback_->setEngine(engine_.get());
        applyMergedTimeline();
        TrackMapService::instance().setEngine(engine_.get());
        updatePlaybackDataRequirements();
        if (engine_->startUdp()) return {};
    } catch (const std::exception& error) {
        if (playback_) playback_->setEngine(nullptr);
        TrackMapService::instance().setEngine(nullptr);
        engine_.reset();
        return QStringLiteral("engine-startup:") + QString::fromUtf8(error.what());
    } catch (...) {
        if (playback_) playback_->setEngine(nullptr);
        TrackMapService::instance().setEngine(nullptr);
        engine_.reset();
        return QStringLiteral("engine-startup:Unknown native engine exception");
    }

    return udpBindError(*engine_, udpPort());
}

bool MainWindow::handleRecordingErrorRow(const QByteArray& json) {
    // recording_error deliberately is not part of AnyRow: intercept the raw
    // host-control row before parseRow, just as Electron main does before it
    // forwards telemetry to the renderer.
    if (!json.contains("recording_error")) return false;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return false;
    const QJsonObject object = document.object();
    if (object.value("type").toString() != QStringLiteral("recording_error"))
        return false;

    const QString operation = object.value("operation").isString()
        ? object.value("operation").toString() : QStringLiteral("unknown operation");
    const QString message = object.value("message").isString()
        ? object.value("message").toString() : QStringLiteral("Unknown recording error");
    const QString path = object.value("path").isString()
        ? object.value("path").toString() : QString();
    qCritical("[recording] Native writer error: operation='%s' message='%s' path='%s'",
              qUtf8Printable(operation), qUtf8Printable(message), qUtf8Printable(path));
    showRecordingError(operation, message, path);
    return true;
}

bool MainWindow::handleRecordingFinishedRow(const QByteArray& json) {
    // Like recording_error, a host-control row outside AnyRow.
    if (!json.contains("recording_finished")) return false;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return false;
    const QJsonObject object = document.object();
    if (object.value("type").toString() != QStringLiteral("recording_finished"))
        return false;

    RecordingChoice choice;
    choice.allPath     = object.value("all_path").toString();
    choice.driverPath  = object.value("driver_path").toString();
    choice.sessionName = object.value("session_name").toString();
    choice.trackName   = object.value("track_name").toString();
    qInfo("[recording] Finished (%s): all='%s' driver='%s'",
          qUtf8Printable(object.value("reason").toString()),
          qUtf8Printable(choice.allPath), qUtf8Printable(choice.driverPath));
    for (const QJsonValue& path : object.value("discarded_paths").toArray())
        qInfo("[recording] Deleted by the delete rule: '%s'", qUtf8Printable(path.toString()));
    if (!object.value("ask").toBool() || choice.allPath.isEmpty() || choice.driverPath.isEmpty())
        return true;
    pendingRecordingChoices_.append(choice);
    showNextRecordingChoice();
    return true;
}

void MainWindow::showNextRecordingChoice() {
    if (recordingChoiceDialog_ || pendingRecordingChoices_.isEmpty()) return;
    const RecordingChoice choice = pendingRecordingChoices_.takeFirst();

    QString session = choice.sessionName;
    if (!choice.trackName.isEmpty())
        session = session.isEmpty() ? choice.trackName : choice.trackName + QStringLiteral(" – ") + session;
    auto* box = new QMessageBox(QMessageBox::Question,
        QStringLiteral("Save Recording"),
        session.isEmpty() ? QStringLiteral("Which recording do you want to keep?")
                          : QStringLiteral("Which recording of %1 do you want to keep?").arg(session),
        QMessageBox::NoButton, this);
    box->setInformativeText(QStringLiteral(
        "Driver Only keeps just your car's telemetry. All Drivers keeps every car's. "
        "The file you don't keep is deleted."));
    // No escape button: Esc and the title-bar close do nothing, so a choice
    // is always made.
    QPushButton* driverOnly = box->addButton(QStringLiteral("Driver Only"), QMessageBox::AcceptRole);
    QPushButton* allDrivers = box->addButton(QStringLiteral("All Drivers"), QMessageBox::AcceptRole);
    QPushButton* both       = box->addButton(QStringLiteral("Both"), QMessageBox::AcceptRole);
    box->setDefaultButton(both);
    box->setWindowModality(Qt::ApplicationModal);
    box->setAttribute(Qt::WA_DeleteOnClose);
    recordingChoiceDialog_ = box;

    connect(box, &QMessageBox::buttonClicked, this,
            [this, box, choice, driverOnly, allDrivers](QAbstractButton* clicked) {
        QString discard;
        if (clicked == driverOnly) discard = choice.allPath;
        else if (clicked == allDrivers) discard = choice.driverPath;
        if (!discard.isEmpty() && QFile::exists(discard) && !QFile::remove(discard)) {
            qWarning("[recording] Could not delete '%s'", qUtf8Printable(discard));
            showRecordingError(QStringLiteral("delete"),
                               QStringLiteral("The recording you chose not to keep could not be deleted."),
                               discard);
        }
        if (recordingChoiceDialog_ == box) recordingChoiceDialog_ = nullptr;
        QTimer::singleShot(0, this, [this] { showNextRecordingChoice(); });
    });
    (void)both;
    box->open();
    box->raise();
    box->activateWindow();
}

void MainWindow::showRecordingError(const QString& operation, const QString& message,
                                    const QString& path)
{
    QString details = QStringLiteral("Operation: ") + operation + QStringLiteral("\n\n") + message;
    if (!path.isEmpty())
        details += QStringLiteral("\n\nDestination\n") + path;

    // Maintain one current modal. A newer writer error replaces its contents;
    // errors are neither queued nor deduplicated.
    if (!recordingErrorDialog_) {
        recordingErrorDialog_ = new QMessageBox(QMessageBox::Critical,
            QStringLiteral("Session Recording Failed"),
            QStringLiteral("Track N Race could not write the session recording."),
            QMessageBox::Ok, this);
        recordingErrorDialog_->setWindowModality(Qt::ApplicationModal);
        recordingErrorDialog_->setDefaultButton(QMessageBox::Ok);
        QMessageBox* dialog = recordingErrorDialog_;
        connect(dialog, &QMessageBox::finished, this, [this, dialog] {
            if (recordingErrorDialog_ == dialog) recordingErrorDialog_ = nullptr;
            dialog->deleteLater();
        });
    }
    recordingErrorDialog_->setInformativeText(details);
    if (!recordingErrorDialog_->isVisible()) recordingErrorDialog_->open();
    recordingErrorDialog_->raise();
    recordingErrorDialog_->activateWindow();
}

// Electron's mergeRaceEventHistory(): identical events once, one retirement per
// car (a PENA 16 reason replacing a plain RTMT), sorted by session time and
// capped at the newest 1000.
void MainWindow::loadPlaybackEvents() {
    playbackEvents_.clear();
    std::set<std::string> seen;
    std::map<int, std::size_t> retiredCars;
    std::vector<std::string> identities;
    for (const glz::raw_json& raw : playback_->playbackLapCatalog().events) {
        tnrp::RaceEventRow event;
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(event, raw.str)) continue;
        const bool retirement = event.code == "RTMT" ||
            (event.code == "PENA" && event.penalty_type == 16);
        if (retirement && event.car_idx) {
            const auto previous = retiredCars.find(*event.car_idx);
            if (previous != retiredCars.end()) {
                if (playbackEvents_[previous->second].code == "RTMT" && event.code == "PENA") {
                    seen.erase(identities[previous->second]);
                    playbackEvents_[previous->second] = event;
                    identities[previous->second] = raw.str;
                    seen.insert(raw.str);
                }
                continue;
            }
            retiredCars[*event.car_idx] = playbackEvents_.size();
        }
        if (!seen.insert(raw.str).second) continue;
        playbackEvents_.push_back(std::move(event));
        identities.push_back(raw.str);
    }
    std::stable_sort(playbackEvents_.begin(), playbackEvents_.end(),
        [](const tnrp::RaceEventRow& a, const tnrp::RaceEventRow& b) {
            return a.session_time < b.session_time;
        });
    constexpr std::size_t kMaxRaceEvents = 1000;
    if (playbackEvents_.size() > kMaxRaceEvents)
        playbackEvents_.erase(playbackEvents_.begin(),
                              playbackEvents_.end() - static_cast<std::ptrdiff_t>(kMaxRaceEvents));
    playbackEventCount_ = std::numeric_limits<std::size_t>::max();   // force a refresh
    updatePlaybackEventCursor();
}

// Electron shows every recorded event at or before the playhead, so the list is
// right after any seek without relying on streamed rows.
void MainWindow::updatePlaybackEventCursor() {
    if (!inPlayback_ || !playback_) return;
    const float t = playback_->currentTime();
    const auto end = std::upper_bound(playbackEvents_.begin(), playbackEvents_.end(), t,
        [](float time, const tnrp::RaceEventRow& e) { return time < e.session_time; });
    const std::size_t count = static_cast<std::size_t>(end - playbackEvents_.begin());
    if (count == playbackEventCount_) return;
    playbackEventCount_ = count;
    refreshSafetyCarBanner();
    dirtyEvents_ = true; scheduleUiRefresh();
}

std::vector<tnrp::RaceEventRow> MainWindow::shownEvents() const {
    if (!inPlayback_) return streamedEvents_;
    const std::size_t count = std::min(playbackEventCount_, playbackEvents_.size());
    return {playbackEvents_.begin(),
            playbackEvents_.begin() + static_cast<std::ptrdiff_t>(count)};
}

void MainWindow::updateWindowTitle() {
    QString session = titleSessionType_ >= 0 ? sessionTypeName(titleSessionType_) : QString();
    if (inPlayback_) {
        if (session.isEmpty()) session = playbackSessionName_;
        setWindowTitle(QStringLiteral("Track N Race — %1 %2 [Playback]").arg(playbackTrackName_, session));
    } else {
        setWindowTitle(session.isEmpty() ? QStringLiteral("Track N Race - Qt")
                                         : QStringLiteral("Track N Race - Qt — %1").arg(session));
    }
}

void MainWindow::refreshSafetyCarBanner() {
    if (!toasts_) return;
    const tnrp::RaceEventRow* latestScar = nullptr;
    if (inPlayback_) {
        const std::size_t count = std::min(playbackEventCount_, playbackEvents_.size());
        for (std::size_t i = count; i-- > 0;)
            if (playbackEvents_[i].code == "SCAR") { latestScar = &playbackEvents_[i]; break; }
    } else {
        for (auto it = streamedEvents_.rbegin(); it != streamedEvents_.rend(); ++it)
            if (it->code == "SCAR") { latestScar = &*it; break; }
    }
    const std::optional<int> status = lastSessionData
        ? std::optional<int>(lastSessionData->safety_car_status) : std::nullopt;
    const std::optional<ToastSpec> banner = safetyCarBanner(status, latestScar);

    std::optional<std::pair<QString, QString>> text;
    if (banner) text = std::make_pair(banner->label, banner->sub);
    if (text == shownSafetyCarBanner_) return;
    shownSafetyCarBanner_ = text;
    if (banner) toasts_->show(*banner);   // persistent: replaces the previous one
    else        toasts_->dismissPersistent();
}

void MainWindow::resetSeekGate() {
    // Every path that ends a pending seek (install, gate reset, playback exit)
    // comes through here.
    if (seekOverlay_) seekOverlay_->disarm();
    playbackSeekInstalling_ = false;
    playbackSeekFlushReceived_ = false;
    playbackSeekReplay_.clear();
    playbackSeekReplayBytes_ = 0;
}

// Electron caps the held seek rows at 64 MiB, dropping the oldest first.
void MainWindow::bufferSeekReplay(const QByteArray& data, bool binary) {
    constexpr qsizetype kMaxSeekReplayBytes = 64 * 1024 * 1024;
    playbackSeekReplay_.push_back({data, binary});
    playbackSeekReplayBytes_ += data.size();
    qsizetype drop = 0;
    while (playbackSeekReplayBytes_ > kMaxSeekReplayBytes && drop < playbackSeekReplay_.size())
        playbackSeekReplayBytes_ -= playbackSeekReplay_[drop++].data.size();
    if (drop > 0) playbackSeekReplay_.remove(0, drop);
}

// The value of a row's "type", which every engine row starts with.
static std::string_view engineRowType(const QByteArray& json) {
    const std::string_view source(json.constData(), static_cast<size_t>(json.size()));
    constexpr std::string_view key = "\"type\":\"";
    const size_t begin = source.find(key);
    if (begin == std::string_view::npos) return {};
    const size_t value = begin + key.size();
    const size_t end = source.find('"', value);
    return end == std::string_view::npos ? std::string_view{} : source.substr(value, end - value);
}

void MainWindow::onEngineRow(const QByteArray& json) {
    // EngineSink coalesces cold/control traffic into JSONL. Process each row in
    // order while retaining only one GUI callback for the whole producer burst.
    if (json.contains('\n')) {
        qsizetype offset = 0;
        while (offset < json.size()) {
            qsizetype end = json.indexOf('\n', offset);
            if (end < 0) end = json.size();
            if (end > offset) onEngineRow(json.mid(offset, end - offset));
            offset = end + 1;
        }
        return;
    }
    if (additionalLoggingEnabled()) {
        ++diagnosticJsonRows_;
        diagnosticJsonBytes_ += static_cast<quint64>(json.size());
    }
    // Read the type once rather than searching the row for each kind below.
    const std::string_view type = engineRowType(json);
    if (type == "recording_error" && handleRecordingErrorRow(json)) return;
    if (type == "recording_finished" && handleRecordingFinishedRow(json)) return;
    // Modded maps: the session's map choice, and changes to the saved maps.
    if ((type == "track_map" || type == "track_maps_changed") &&
        TrackMapService::instance().handleRow(json)) return;

    // Playback lifecycle/state payloads belong to the engine-backed player
    // facade, not AnyRow. Handling playback_loaded synchronously flips
    // inPlayback_ before the following initial snapshot rows are routed.
    if (playback_ && playback_->handleControlRow(json)) return;

    // Playback seek barrier (see playbackSeekInstalling_). Protocol rows describe
    // the loaded file, not the cursor, and are never held back.
    // Pushed for the lap-history claims (the lap-times dialog, the Trends
    // page); it describes one car, not a panel. Each ignores other cars.
    if (type == "driver_lap_history") {
        tnrp::DriverLapHistoryRow history;
        if ((lapsDialog_ || trendsPage_) && !glz::read<glz::opts{.error_on_unknown_keys = false}>(
                history, std::string_view(json.constData(), static_cast<size_t>(json.size())))) {
            if (lapsDialog_) lapsDialog_->apply(history);
            if (trendsPage_) trendsPage_->setLapHistory(history);
        }
        return;
    }
    // The streamed driver's per-lap ERS and fuel, pushed when a lap completes.
    if (type == "lap_measures") {
        tnrp::LapMeasuresRow measures;
        if (trendsPage_ && !glz::read<glz::opts{.error_on_unknown_keys = false}>(
                measures, std::string_view(json.constData(), static_cast<size_t>(json.size()))))
            trendsPage_->setLapMeasures(measures);
        return;
    }

    if (inPlayback_ && playbackSeekInstalling_ &&
        type != "protocol_status" && type != "protocol_warning") {
        if (playbackSeekFlushReceived_) bufferSeekReplay(json, false);
        return;
    }

    if (handleLapRow(type, json)) return;

    std::optional<tnrp::AnyRow> parsed =
        tnrp::parseRow(std::string_view(json.constData(), (size_t)json.size()));
    if (!parsed) return;
    tnrp::AnyRow& row = *parsed;

    // Track the active packet format so UI labels resolve through the library's
    // i18n catalog (tnr::Labels). The engine emits protocol_status on connect and
    // on every format change, so labels re-theme when 2025↔2026 switches.
    if (const auto* ps = std::get_if<tnrp::ProtocolStatusRow>(&row)) {
        if (ps->detected_format) lastDetectedProtocolFormat_ = *ps->detected_format;
        tnr::setRpmAxisMax(ps->rpm_axis_max);   // 16k, or 20k/24k past it; charts read it on refresh
        if (ps->active_format) {
            const uint16_t fmt = (uint16_t)ps->presentation_format.value_or(
                *ps->active_format);
            tnr::Labels::instance().setFormat(fmt);
            if (overviewPage_) overviewPage_->refreshTitles();   // re-label all stat cards (wing flips DRS↔SLM)
            if (sessionPage_) sessionPage_->updateSession(optPtr(lastSessionData), optPtr(lastTimingData));
            if (powerPage_) powerPage_->applyHarvestScale(fmt);  // 4 MJ → 8 MJ in 2026
            if (powerPage_) powerPage_->setMguhVisible(ps->capabilities.hasMguh);
            if (damagePage_) damagePage_->refreshTitles();   // DRS ↔ Rear Wing fault card
            // Overtaking-aid overlay follows the format: DRS (F1 24/25) vs SLM (F1 26).
            const bool slm = tnrp::aeroMode(fmt) == "slm";
            if (TrackMapWidget* map = sessionPage_ ? sessionPage_->trackMap() : nullptr)
                map->setAeroMode(slm);
            if (analyzePage_) analyzePage_->setAeroMode(slm);
        }
        if (!inPlayback_) return;
    }

    if (const auto* warning = std::get_if<tnrp::ProtocolWarningRow>(&row)) {
        const int detected = warning->detected_format && warning->forced_format
            ? *warning->detected_format : 0;
        const int forced = warning->detected_format && warning->forced_format
            ? *warning->forced_format : 0;
        if (detected != detectedProtocolWarningFormat_ ||
            forced != forcedProtocolWarningFormat_) {
            detectedProtocolWarningFormat_ = detected;
            forcedProtocolWarningFormat_ = forced;
            emit protocolWarningChanged(detected, forced);
        }
        if (!inPlayback_) return;
    }

    // The same typed path serves live and playback. In playback, histories are
    // bounded by SessionModel and authoritative seeks replace them atomically.
    routeLiveRow(row);
}

// The sampled families as records (tag 6), live and in playback — decoded
// straight into typed structs, no JSON anywhere on this path. Each record holds
// its family's whole state; per-car records update their car in the tables.
void MainWindow::onEngineBinary(const QByteArray& batch) {
    if (additionalLoggingEnabled()) {
        ++diagnosticBinaryCallbacks_;
        diagnosticBinaryBytes_ += static_cast<quint64>(batch.size());
    }
    if (inPlayback_ && playbackSeekInstalling_) {
        if (playbackSeekFlushReceived_) bufferSeekReplay(batch, true);
        return;
    }

    // Every sample still enters SessionModel, but panel widgets need only the
    // newest telemetry/position snapshot from a producer burst.  Publishing a
    // panel update per packed record made catch-up batches monopolise the GUI
    // thread without changing anything the user could see.
    std::optional<TelemetryRow> latestTelemetry;
    bool timingChanged = false;
    bool allStatusChanged = false;
    bool positionsChanged = false;
    if (model_) model_->beginIngestBatch();
    tnrp::bin::forEachRecord(reinterpret_cast<const uint8_t*>(batch.constData()),
                             (size_t)batch.size(),
                             [&](const tnrp::bin::Record& record) {
        auto row = recordRows_.apply(record);
        switch (record.rowType) {
            case 7: timingChanged = true; return;
            case 9: allStatusChanged = true; return;
            case 13: positionsChanged = true; return;
            default: break;
        }
        if (!row) return;
        if (auto* telemetry = std::get_if<TelemetryRow>(&*row)) {
            // Every sample enters SessionModel; the panels need only the
            // newest of a producer burst.
            ingestForModel(*row);
            latestTelemetry = std::move(*telemetry);
        } else if (std::holds_alternative<MotionRow>(*row) ||
                   std::holds_alternative<MotionExRow>(*row)) {
            ingestForModel(*row);
        } else {
            if (std::holds_alternative<StatusRow>(*row))
                playerStatusDrsAvailable_ = recordRows_.has(2, "drs_allowed");
            routeLiveRow(*row);
        }
    });
    recordRows_.endBatch();
    if (model_) model_->endIngestBatch();
    if (latestTelemetry) emitLiveData(*latestTelemetry);
    if (timingChanged) routeLiveRow(recordRows_.timing());
    if (allStatusChanged) {
        allStatusDrsAvailable_.clear();
        for (const auto& car : recordRows_.allStatus().cars)
            if (recordRows_.carHas(car.idx, "drs_allowed")) allStatusDrsAvailable_.insert(car.idx);
        routeLiveRow(recordRows_.allStatus());
    }
    if (positionsChanged) routeLiveRow(recordRows_.positions());
}

// Shared tail of the live paths: panels + SessionModel.
void MainWindow::routeLiveRow(const tnrp::AnyRow& row) {
    emitLiveData(row);
    ingestForModel(row);
}

// ── Live data extraction → signals ─────────────────────────────────────────

void MainWindow::emitLiveData(const tnrp::AnyRow& row) {
    // Every packet that carries the header session_time drives the toolbar timer.
    const float st = tnrp::rowSessionTime(row);
    if (st >= 0.0f && toolbar_) toolbar_->updateSessionTimer(st);

    if (const auto* tel = std::get_if<TelemetryRow>(&row)) {
        if (overviewPage_) overviewPage_->onTelemetry(*tel);
        lastPlayerTelemetryData = *tel;
        dirtyTyres_ = true; scheduleUiRefresh();
    } else if (const auto* status = std::get_if<StatusRow>(&row)) {
        if (overviewPage_) overviewPage_->onStatus(*status);
        lastPlayerStatusData = *status;
        dirtyRacePanel_ = true; dirtyPower_ = true; dirtyTrends_ = true; scheduleUiRefresh();
    } else if (const auto* dmg = std::get_if<DamageRow>(&row)) {
        if (overviewPage_) overviewPage_->onDamage(*dmg);
        lastPlayerDamageData = *dmg;
        dirtyTyres_ = true; dirtyDamage_ = true; scheduleUiRefresh();
    } else if (const auto* ts = std::get_if<tnrp::TyreSetsRow>(&row)) {
        // The game sends Tyre Sets for every car in turn. Live, keep each car's
        // and show the player's, as Electron does; playback and rows without a
        // car index are already the selected driver's.
        if (inPlayback_ || ts->car_idx < 0) {
            lastTyreSetsData = *ts;
        } else {
            liveTyreSetsByCar_.insert(ts->car_idx, *ts);
            if (!lastTimingData || ts->car_idx != lastTimingData->player_idx) return;
            lastTyreSetsData = *ts;
        }
        dirtyTyreSets_ = true; dirtyTrends_ = true; scheduleUiRefresh();
    } else if (const auto* lap = std::get_if<LapRow>(&row)) {
        if (overviewPage_) overviewPage_->onLap(*lap);
        lastPlayerLapData = *lap;
        dirtyRacePanel_ = true; dirtyTrends_ = true; scheduleUiRefresh();
    } else if (const auto* pos = std::get_if<PositionsRow>(&row)) {
        lastPositionsData = *pos;
        dirtyTrackMapPositions_ = true; scheduleUiRefresh();
    } else if (const auto* session = std::get_if<tnrp::SessionRow>(&row)) {
        lastSessionData = *session;
        if (titleSessionType_ != session->session_type) {
            titleSessionType_ = session->session_type;
            updateWindowTitle();
        }
        refreshSafetyCarBanner();
        dirtySession_ = true; dirtyTrackMapSession_ = true; scheduleUiRefresh();
    } else if (const auto* ev = std::get_if<tnrp::RaceEventRow>(&row)) {
        if (ev->code == "SSTA") {
            if (standingsPage_) standingsPage_->resetForNewSession();
            // Electron keeps Strategy across SSTA; in playback the engine's
            // rebuilt snapshot is what replaces it.
            if (strategyPage_ && !inPlayback_) strategyPage_->resetForNewSession();
            lastRaceLeader_.reset();
        }
        // Electron truncates the old event timeline before publishing the FLBK
        // event itself, so the flashback remains (hidden from the list) but later
        // events do not.
        if (!inPlayback_ && ev->code == "FLBK" && ev->flashback_session_time &&
            std::isfinite(*ev->flashback_session_time) &&
            *ev->flashback_session_time >= 0.0f) {
            const float target = *ev->flashback_session_time;
            std::erase_if(streamedEvents_, [target](const tnrp::RaceEventRow& e) {
                return e.session_time > target;
            });
        }
        // One retirement per car: a later PENA 16 (the retirement reason)
        // replaces an earlier plain RTMT; any other repeat is dropped, toast too.
        const auto isRetirement = [](const tnrp::RaceEventRow& e) {
            return e.code == "RTMT" || (e.code == "PENA" && e.penalty_type == 16);
        };
        if (isRetirement(*ev) && ev->car_idx) {
            const auto prior = std::find_if(streamedEvents_.begin(), streamedEvents_.end(),
                [&](const tnrp::RaceEventRow& e) { return isRetirement(e) && e.car_idx == ev->car_idx; });
            if (prior != streamedEvents_.end()) {
                if (prior->code == "RTMT" && ev->code == "PENA") {
                    streamedEvents_.erase(prior);
                    streamedEvents_.push_back(*ev);
                    dirtyEvents_ = true; scheduleUiRefresh();
                }
                return;
            }
        }
        // Transient notification for the event, both live and during playback.
        // race_events are never replayed on seek, so scrubbing won't re-fire them.
        if (auto spec = buildToast(*ev, optPtr(lastParticipantsData))) toasts_->show(*spec);
        constexpr std::size_t kMaxRaceEvents = 1000;
        streamedEvents_.push_back(*ev);
        if (streamedEvents_.size() > kMaxRaceEvents)
            streamedEvents_.erase(streamedEvents_.begin());
        // Electron resets its live store on session end: cards blank, the
        // title drops the session and the events list empties.
        if (ev->code == "SEND" && !inPlayback_) {
            if (overviewPage_) overviewPage_->resetLiveData();
            titleSessionType_ = -1;
            updateWindowTitle();
            streamedEvents_.clear();
            newParticipantsRoster_ = true;   // the next session brings its own grid
        }
        if (ev->code == "SCAR" || ev->code == "SEND" || ev->code == "FLBK") refreshSafetyCarBanner();
        dirtyEvents_ = true; scheduleUiRefresh();
    } else if (const auto* timing = std::get_if<TimingRow>(&row)) {
        const int previousPlayer = lastTimingData ? lastTimingData->player_idx : -1;
        lastTimingData = *timing;
        // Trends follows the player live (and before a playback catalog names a driver).
        if (timing->player_idx != previousPlayer) syncTrendsDriver();
        // The player's Tyre Sets may have arrived before the player index.
        if (!inPlayback_ && timing->player_idx != previousPlayer) {
            const auto sets = liveTyreSetsByCar_.constFind(timing->player_idx);
            if (sets != liveTyreSetsByCar_.cend()) {
                lastTyreSetsData = sets.value();
                dirtyTyreSets_ = true; dirtyTrends_ = true; scheduleUiRefresh();
            }
        }
        if (!inPlayback_) {
            const auto leader = std::find_if(timing->cars.begin(), timing->cars.end(),
                [](const auto& car) { return car.position == 1 && car.result_status == 2; });
            if (leader != timing->cars.end()) {
                if (lastRaceLeader_ && *lastRaceLeader_ != leader->idx && toasts_)
                    toasts_->show(raceLeaderToast(leader->idx, optPtr(lastParticipantsData)));
                lastRaceLeader_ = leader->idx;
            }
        }
        dirtyTiming_ = true; dirtyProximity_ = true; scheduleUiRefresh();
    } else if (const auto* part = std::get_if<tnrp::ParticipantsRow>(&row)) {
        // Participant packets can report fewer active slots while timing still
        // references the established grid (recordings replay every stored
        // roster). Retain known identities by car index and apply incoming
        // changes instead of replacing the whole roster.
        if (newParticipantsRoster_ || !lastParticipantsData) {
            lastParticipantsData = *part;
            newParticipantsRoster_ = false;
        } else {
            std::map<int, tnrp::Driver> drivers;
            for (const tnrp::Driver& driver : lastParticipantsData->drivers) drivers[driver.idx] = driver;
            for (const tnrp::Driver& driver : part->drivers) drivers[driver.idx] = driver;
            tnrp::ParticipantsRow merged = *part;
            merged.drivers.clear();
            merged.drivers.reserve(drivers.size());
            for (auto& entry : drivers) merged.drivers.push_back(std::move(entry.second));
            lastParticipantsData = std::move(merged);
        }
        if (inPlayback_) {
            playbackParticipantsReady_ = true;
            refreshPlaybackDriverSelector();
        }
        dirtyTiming_ = true; dirtyTrackMapParticipants_ = true; scheduleUiRefresh();
    } else if (const auto* as = std::get_if<AllStatusRow>(&row)) {
        lastAllStatusData = *as;
        dirtyTiming_ = true; scheduleUiRefresh();
    } else if (const auto* strategy = std::get_if<tnrp::StrategySnapshotRow>(&row)) {
        lastStrategyData = *strategy;
        strategyRebuilding_ = false;
        dirtyStrategy_ = true; scheduleUiRefresh();
    } else if (const auto* fl = std::get_if<tnrp::FastestLapRow>(&row)) {
        if (standingsPage_) standingsPage_->noteFastestLap(fl->car_idx);
        dirtyTiming_ = true; scheduleUiRefresh();
    } else if (const auto* shf = std::get_if<tnrp::SessionHistoryFastestRow>(&row)) {
        if (standingsPage_ && standingsPage_->noteSessionHistoryFastest(
                shf->car_idx, (int)shf->best_lap_time_ms)) {
            dirtyTiming_ = true; scheduleUiRefresh();
        }
    }
}

void MainWindow::resetPlaybackDriverSelection() {
    selectedPlaybackDriverIndex_ = -1;
    playbackParticipantsReady_ = false;
    playbackDriverRestricted_ = false;
    if (toolbar_) toolbar_->clearPlaybackDrivers();
    if (standingsPage_) standingsPage_->selectDriver(-1);
}

void MainWindow::refreshPlaybackDriverSelector() {
    if (!toolbar_ || !playback_ || !inPlayback_ ||
        playback_->tnrdVersion() != QStringLiteral("TNRD_V6")) {
        if (toolbar_) toolbar_->clearPlaybackDrivers();
        selectedPlaybackDriverIndex_ = -1;
        return;
    }

    const int original = playback_->originalPlaybackDriverIndex();
    if (selectedPlaybackDriverIndex_ < 0) {
        selectedPlaybackDriverIndex_ = playback_->currentPlaybackDriverIndex();
        if (selectedPlaybackDriverIndex_ < 0) selectedPlaybackDriverIndex_ = original;
    }

    QVector<PlaybackDriverOption> options;
    const auto& catalog = playback_->playbackDriverCatalog();
    options.reserve(static_cast<qsizetype>(catalog.size()));
    for (const tnrp::AnalysisDriverLapCatalog& entry : catalog) {
        QString name = QString::fromStdString(entry.driverName);
        bool publicDataOnly = entry.driverIndex != original;
        if (playbackParticipantsReady_ && lastParticipantsData) {
            const auto participant = std::find_if(
                lastParticipantsData->drivers.cbegin(), lastParticipantsData->drivers.cend(),
                [&entry](const tnrp::Driver& driver) {
                    return driver.idx == entry.driverIndex;
                });
            if (participant != lastParticipantsData->drivers.cend()) {
                if (!participant->name.empty()) name = QString::fromStdString(participant->name);
                publicDataOnly = entry.driverIndex != original &&
                    (!participant->your_telemetry || *participant->your_telemetry != 1);
            }
        }
        if (name.isEmpty()) name = QStringLiteral("Car %1").arg(entry.driverIndex);
        if (publicDataOnly) name += QStringLiteral(" · Public data only");
        options.push_back({entry.driverIndex, name});
    }
    toolbar_->setPlaybackDrivers(options, selectedPlaybackDriverIndex_);
}

QWidget* MainWindow::buildStrategyPage() {
    strategyPage_ = new StrategyPage(this);
    connect(strategyPage_, &StrategyPage::minimumStopsChanged, this, [this](int stops) {
        if (engine_) engine_->setStrategyMinimumStops(stops);
    });
    return strategyPage_;
}

void MainWindow::updateStrategyPage() {
    if (!strategyPage_) return;
    strategyPage_->update(playbackDriverRestricted_ ? nullptr : optPtr(lastStrategyData),
                          strategyRebuilding_);
}

// The Overview and Tyres pages show the same per-corner tyre cards, refreshed
// together off the single dirtyTyres_ flag so neither goes stale while hidden.
void MainWindow::updateTyreCards() {
    if (currentPage_ == Tyres && tyresPage_)
        tyresPage_->updateTyreCards(optPtr(lastPlayerTelemetryData), optPtr(lastPlayerDamageData));
    else if (currentPage_ == Overview && overviewPage_)
        overviewPage_->updateTyreCards(optPtr(lastPlayerTelemetryData), optPtr(lastPlayerDamageData));
}

void MainWindow::scheduleUiRefresh() {
    // While paused (window hidden/minimized/occluded) packets still set the dirty
    // flags, but we don't run the timer — the visible page is rebuilt once on
    // resume (see setRenderingActive).
    if (!renderingActive_ || uiRefreshPending_) return;
    uiRefreshPending_ = true;
    PresentationScheduler::instance().request(this, [this] {
        uiRefreshPending_ = false;
        flushUiRefresh();
    });
}

void MainWindow::flushUiRefresh() {
    // Only rebuild the panels on the visible page; others stay marked dirty and
    // refresh when shown (see the page-switch handler). This keeps hidden pages
    // (e.g. the 20-row standings table) from hitching the visible page's
    // animations on the shared UI thread.
    switch (currentPage_) {
        case Overview:
            if (overviewPage_) overviewPage_->flushPending();
            if (dirtyTyres_)     { updateTyreCards();        dirtyTyres_     = false; }
            break;
        case Standings:
            if (standingsPage_->shownFile() == 1 && secondaryPlayback_->isOpen()) {
                // File B's tab: its tower and panel from B's stream.
                const SecondaryPlayback* b = secondaryPlayback_;
                auto ptr = [](const auto& row) { return row ? &*row : nullptr; };
                if (dirtyTiming_) standingsPage_->updateTimingTable(ptr(b->timing()), ptr(b->participants()), ptr(b->allStatus()));
                if (dirtyRacePanel_) standingsPage_->updateRacePanel(ptr(b->timing()), ptr(b->participants()), ptr(b->lap()),
                                                                   ptr(b->status()), ptr(b->allStatus()), true, nullptr);
                dirtyTiming_ = dirtyRacePanel_ = false;
                break;
            }
            if (dirtyTiming_)    { standingsPage_->updateTimingTable(optPtr(lastTimingData), optPtr(lastParticipantsData), optPtr(lastAllStatusData)); dirtyTiming_ = false; }
            if (dirtyRacePanel_) { standingsPage_->updateRacePanel(optPtr(lastTimingData), optPtr(lastParticipantsData), optPtr(lastPlayerLapData), optPtr(lastPlayerStatusData), optPtr(lastAllStatusData), playerStatusDrsAvailable_, &allStatusDrsAvailable_); dirtyRacePanel_ = false; }
            break;
        case Session:
            if (dirtyProximity_) { sessionPage_->updateProximity(optPtr(lastTimingData), optPtr(lastParticipantsData)); dirtyProximity_ = false; }
            if (dirtySession_)   { sessionPage_->updateSession(optPtr(lastSessionData), optPtr(lastTimingData));        dirtySession_   = false; }
            if (dirtyEvents_) {
                sessionPage_->setEvents(shownEvents());
                sessionPage_->updateEvents(optPtr(lastParticipantsData));
                dirtyEvents_ = false;
            }
            if (dirtyTrackMapSession_ || dirtyTrackMapParticipants_ || dirtyTrackMapPositions_) {
                sessionPage_->updateTrackMap(
                    dirtyTrackMapSession_ ? optPtr(lastSessionData) : nullptr,
                    dirtyTrackMapParticipants_ ? optPtr(lastParticipantsData) : nullptr,
                    dirtyTrackMapPositions_ ? optPtr(lastPositionsData) : nullptr);
                dirtyTrackMapSession_ = dirtyTrackMapParticipants_ = dirtyTrackMapPositions_ = false;
            }
            break;
        case Tyres:
            if (dirtyTyres_)     { updateTyreCards();        dirtyTyres_     = false; }
            if (dirtyTyreSets_)  { if (tyresPage_) tyresPage_->updateTyreSets(optPtr(lastTyreSetsData)); dirtyTyreSets_ = false; }
            break;
        case Strategy:
            if (dirtyStrategy_)  { updateStrategyPage();     dirtyStrategy_  = false; }
            break;
        case Power:
            if (dirtyPower_)     { if (powerPage_) powerPage_->update(optPtr(lastPlayerStatusData)); dirtyPower_ = false; }
            break;
        case Trends:
            if (dirtyTrends_) {
                if (trendsPage_) trendsPage_->update(optPtr(lastPlayerStatusData), optPtr(lastTyreSetsData),
                                                     optPtr(lastPlayerLapData));
                dirtyTrends_ = false;
            }
            break;
        case Damage:
            if (dirtyDamage_)    { if (damagePage_) damagePage_->update(optPtr(lastPlayerDamageData)); dirtyDamage_ = false; }
            break;
        default:
            break;
    }
}

// The engine's truncate_after: an in-game flashback/rewind or the clock reset
// at a race start. Drop only the samples newer than it and keep the rest (not
// a full reset, which wiped all live data).
void MainWindow::rewindLiveClock(float sessionTime) {
    if (inPlayback_) return;
    std::erase_if(streamedEvents_, [sessionTime](const tnrp::RaceEventRow& e) {
        return e.session_time > sessionTime;
    });
    dirtyEvents_ = true;
    model_->truncateAfter(sessionTime);
}

bool MainWindow::handleLapRow(std::string_view type, const QByteArray& json) {
    const std::string_view text(json.constData(), static_cast<size_t>(json.size()));
    if (type == "lap_state") {
        tnrp::LapStateRow state;
        if (model_ && !glz::read<glz::opts{.error_on_unknown_keys = false}>(state, text))
            model_->applyLapState(state);
        return true;
    }
    if (type == "truncate_after") {
        constexpr std::string_view key = "\"session_time\":";
        const size_t at = text.find(key);
        if (at != std::string_view::npos && model_) {
            const float target = std::strtof(json.constData() + at + key.size(), nullptr);
            if (std::isfinite(target) && target >= 0.0f) rewindLiveClock(target);
        }
        return true;
    }
    // Qt shows no live delta.
    return type == "live_delta";
}

// Routes a parsed row into the lap-aware SessionModel. The model — not the
// chart — owns chart state; the chart re-queries the model on its change signals.
void MainWindow::ingestForModel(const tnrp::AnyRow& row) {
    if (!model_) return;
    if (const auto* t = std::get_if<TelemetryRow>(&row)) {
        model_->onTelemetry(t->session_time, playbackNumber(t->speed_kph),
                            playbackNumber(t->rpm), playbackNumber(t->gear),
                            t->throttle, t->brake, (float)t->steering);
        // Combine live tyre temps with last-seen wear from the damage packet.
        const DamageRow* d = optPtr(lastPlayerDamageData);
        model_->onTyre(t->session_time,
            playbackNumber(t->tyre_temp_surface_fl), playbackNumber(t->tyre_temp_surface_fr),
            playbackNumber(t->tyre_temp_surface_rl), playbackNumber(t->tyre_temp_surface_rr),
            playbackNumber(t->tyre_temp_inner_fl),   playbackNumber(t->tyre_temp_inner_fr),
            playbackNumber(t->tyre_temp_inner_rl),   playbackNumber(t->tyre_temp_inner_rr),
            playbackNumber(t->brake_temp_fl),        playbackNumber(t->brake_temp_fr),
            playbackNumber(t->brake_temp_rl),        playbackNumber(t->brake_temp_rr),
            d ? (float)d->tyre_wear_fl : std::numeric_limits<float>::quiet_NaN(),
            d ? (float)d->tyre_wear_fr : std::numeric_limits<float>::quiet_NaN(),
            d ? (float)d->tyre_wear_rl : std::numeric_limits<float>::quiet_NaN(),
            d ? (float)d->tyre_wear_rr : std::numeric_limits<float>::quiet_NaN());
    }
    else if (const auto* s = std::get_if<StatusRow>(&row))
        model_->onStatus(s->session_time,
                         (float)s->ers_pct,
                         (float)s->fuel_kg,
                         (float)s->engine_power_ice_kw,
                         (float)s->engine_power_mguk_kw,
                         playbackNumber(s->ers_harvested_mguk_j),
                         playbackNumber(s->ers_harvested_mguh_j),
                         s->tyre_compound, s->visual_compound, s->tyre_age_laps,
                         playbackNumber(s->ers_deployed_j));
    else if (const auto* d = std::get_if<DamageRow>(&row))
        model_->onDamage(d->session_time,
                         (float)d->tyre_wear_fl, (float)d->tyre_wear_fr,
                         (float)d->tyre_wear_rl, (float)d->tyre_wear_rr);
    else if (const auto* l = std::get_if<LapRow>(&row)) {
        const int sessionType = lastSessionData ? lastSessionData->session_type : 0;
        model_->onLap(l->lap_num, l->current_lap_ms, l->last_lap_ms, l->lap_invalid,
                      l->driver_status, sessionType >= 1 && sessionType <= 14,
                      l->session_time, (float)l->lap_distance_m, l->sector, l->pit_status);
    }
    else if (const auto* m = std::get_if<MotionRow>(&row))
        model_->onMotion(m->session_time, (float)m->g_lat, (float)m->g_long);
    else if (const auto* me = std::get_if<MotionExRow>(&row))
        model_->onMotionEx(me->session_time,
                           (float)me->front_aero_height_mm,
                           (float)me->rear_aero_height_mm);
}

void MainWindow::schedulePlaybackDataRequirements() {
    if (playbackRequirementsPending_) return;
    playbackRequirementsPending_ = true;
    QTimer::singleShot(0, this, [this] {
        playbackRequirementsPending_ = false;
        updatePlaybackDataRequirements();
    });
}

void MainWindow::updatePlaybackDataRequirements() {
    if (!playback_ || !model_) return;
    constexpr auto bit = [](uint8_t type) { return 1u << type; };
    // Preserve the last visible subscription while hidden. This matches
    // Electron's visibility gate, which pauses presentation/forwarding without
    // clearing the renderer's current history publication.
    if (!renderingActive_) return;

    // Global clock/session banners plus the active page. These are logical TNRD
    // row-family bits, not UDP packet ids. History is narrower than streaming:
    // cards and tables need only their latest state.
    uint32_t stream = bit(4) | bit(5) | bit(6) | bit(8) | bit(14);
    uint32_t history = 0;
    bool fullSessionHistory = false;   // the page reads the whole session (All Laps)
    float pageWindowSeconds = 0.0f;    // > 0: the page's own history window, with no sections
    QVector<tnr::GraphSection> sections;
    // TNRD V6 data types, as Electron's DATA_CONSUMERS (historyDependencies.ts):
    // the engine streams only `v6Types` and extracts only `v6HistoryTypes`, so
    // a V6 seek decodes the visible charts' fields rather than every type.
    std::vector<uint8_t> v6Types{1, 24};   // global clock
    std::vector<uint8_t> v6HistoryTypes;
    const auto addTypes = [&](std::initializer_list<uint8_t> types, bool withHistory) {
        v6Types.insert(v6Types.end(), types);
        if (withHistory) v6HistoryTypes.insert(v6HistoryTypes.end(), types);
    };
    // Electron's v6TypesForRowMask.
    const auto typesForRowMask = [&](uint32_t mask, bool withHistory) {
        if (mask & bit(1)) addTypes({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, withHistory);
        if (mask & bit(2)) addTypes({7, 13, 15, 16, 17, 18, 19, 20}, withHistory);
        if (mask & bit(3)) addTypes({12, 14}, withHistory);
        if (mask & bit(10)) addTypes({13}, withHistory);
        if (mask & (bit(4) | bit(7))) addTypes({24}, withHistory);
        if (mask & bit(11)) addTypes({21}, withHistory);
        if (mask & bit(12)) addTypes({22}, withHistory);
        if (mask & bit(13)) addTypes({23}, withHistory);
    };
    switch (currentPage_) {
        case Overview: {
            stream |= bit(1) | bit(2) | bit(3) | bit(4);
            history |= bit(1) | bit(2) | bit(3);
            sections = {tnr::GraphSection::OverviewTelemetry,
                        tnr::GraphSection::OverviewTyreSurface,
                        tnr::GraphSection::OverviewTyreInner,
                        tnr::GraphSection::OverviewTyreBrake,
                        tnr::GraphSection::OverviewTyreWear};
            const OverviewLayout layout = overviewPage_ ? overviewPage_->loadLayout() : OverviewLayout{};
            const auto any = [](const auto& flags) {
                return std::any_of(flags.begin(), flags.end(), [](bool on) { return on; });
            };
            if (any(layout.statCards))
                for (uint8_t type = 1; type <= 24; ++type) v6Types.push_back(type);
            if (layout.showChart) addTypes({1, 2, 16}, true);
            if (layout.tyreView == OverviewLayout::TyreCharts) {
                const auto& charts = layout.tyreChartVisible;
                if (charts[0] || charts[1] || charts[2]) addTypes({8, 9, 10}, true);
                if (charts[3]) addTypes({12}, true);
            } else if (any(layout.tyreCardVisible)) {
                addTypes({8, 9, 10}, false);
                addTypes({14}, false);
            }
            if (any(layout.dmgCards)) addTypes({14}, false);
            break;
        }
        case Analyze:
            history |= analyzePage_ ? analyzePage_->playbackRowMask()
                                    : bit(1) | bit(2) | bit(4);
            stream |= history;
            typesForRowMask(history, true);
            break;
        case Standings:
            stream |= bit(2) | bit(4) | bit(7) | bit(8) | bit(9);
            addTypes({24, 13, 7, 15, 16, 17, 18, 20}, false);
            break;
        case Session:
            stream |= bit(5) | bit(6) | bit(7) | bit(8) | bit(13);
            addTypes({24, 23}, false);
            break;
        case Tyres:
            // The cards stream their latest values. History only for what is
            // shown: the graphs over their chart windows, or the last
            // seconds of tyre temperatures while a card shows its Table. The
            // allocation view alone used to pull the whole race's history.
            stream |= bit(1) | bit(3) | bit(5) | bit(10);
            addTypes({13, 8, 9, 10, 12, 14}, false);
            if (tyresPage_ && tyresPage_->graphsShown()) {
                history |= bit(1) | bit(3);
                sections = {tnr::GraphSection::TyreSurface, tnr::GraphSection::TyreInner,
                            tnr::GraphSection::TyreBrake, tnr::GraphSection::TyreWear};
                addTypes({8, 9, 10, 12}, true);
            } else if (tyresPage_ && tyresPage_->cardTablesShown()) {
                history |= bit(1);
                addTypes({8, 9, 10}, true);
                pageWindowSeconds = tyresPage_->cardWindowSeconds();
            }
            break;
        case Strategy:
            stream |= bit(15);
            addTypes({15, 13, 12, 24}, false);
            break;
        case Trends:
            // Electron's stintPage consumer: per-lap ERS/fuel come from the
            // whole status history and the tyre graphs from damage history,
            // over the full session whatever the title-bar window; the
            // summary cards read current status, tyre-set and lap rows.
            stream |= bit(2) | bit(3) | bit(4) | bit(10) | bit(5);
            history |= bit(2) | bit(3) | bit(4);
            addTypes({15, 17, 18, 13, 12, 24}, true);
            fullSessionHistory = true;
            break;
        case Damage:
            // Current damage and wear only; the page draws no history.
            stream |= bit(3);
            addTypes({14}, false);
            break;
        case Input:
            stream |= bit(1); history |= bit(1);
            if (inputPage_) sections = inputPage_->chartSections();
            addTypes({3, 4, 5, 6}, true);
            break;
        case Power:
            stream |= bit(2); history |= bit(2);
            sections = {tnr::GraphSection::PowerSplit,
                        tnr::GraphSection::PowerHarvest,
                        tnr::GraphSection::PowerStore,
                        tnr::GraphSection::PowerFuel};
            addTypes({15, 16, 17, 18, 19, 20}, false);
            addTypes({15, 16, 17, 18, 19}, true);
            break;
        case Misc:
            stream |= bit(11) | bit(12); history |= bit(11) | bit(12);
            if (miscPage_) sections = miscPage_->chartSections();
            addTypes({21, 22}, true);
            break;
        default:
            break;
    }

    float windowSeconds = currentPage_ == Analyze ? 0.0f : 30.0f;
    bool sawFinite = false;
    bool sawLap = currentPage_ == Analyze;
    bool sawStint = false;
    for (tnr::GraphSection section : sections)
        sawStint = sawStint || model_->effectiveChartWindow(section) == ChartWindow::StintLaps;
    for (tnr::GraphSection section : sections) {
        const ChartWindow window = model_->effectiveChartWindow(section);
        if (window == ChartWindow::AllLaps || window == ChartWindow::StintLaps) {
            windowSeconds = -1.0f;
            sawFinite = false;
            sawLap = false;
            break;
        }
        if (chartWindowIsTime(window)) {
            windowSeconds = sawFinite ? qMax(windowSeconds, chartWindowSeconds(window))
                                      : chartWindowSeconds(window);
            sawFinite = true;
        } else {
            sawLap = true;
        }
    }
    if (!sawFinite && sawLap) windowSeconds = 0.0f;
    if (fullSessionHistory) windowSeconds = -1.0f;
    if (pageWindowSeconds > 0.0f) windowSeconds = pageWindowSeconds;
    // Electron's AppShell extras. Aero (7), tyre state (13) and brake bias (20)
    // are edge-encoded in V6 — recorded only on change — so any history request
    // carries them or a value last changed laps ago would stay missing after a
    // seek. Stint Laps needs tyre state and fuel (13, 15) to find the stint.
    if (history) v6HistoryTypes.insert(v6HistoryTypes.end(), {7, 13, 20});
    if (sawStint) addTypes({13, 15}, true);
    playback_->setDataRequirements(stream, history, windowSeconds,
                                   std::move(v6Types), std::move(v6HistoryTypes));
    // File B's half shows the same windows, so its flushes reach as far back.
    if (secondaryPlayback_) {
        secondaryPlayback_->setHistory(history, windowSeconds < 0.0f ? -1.0f : windowSeconds);
        // B's half of a page reads the families A's does.
        secondaryPlayback_->setRowMask(stream | history);
    }

    if (!inPlayback_) return;
    QSet<int> requestedLaps;
    const LapBlock* currentLap = model_->data().currentLapAt(playback_->currentTime());
    if (currentPage_ == Analyze && analyzePage_) {
        // Electron materialises the current playback lap in the same indexed
        // cache used by fixed/compare laps. Analyze must do that too: its active
        // seek window is only a fallback and may not contain the full lap.
        if (currentLap) requestedLaps.insert(currentLap->lapNum);
    }
    const uint32_t lapMask = history == 0 ? 0u : history | bit(4);
    for (tnr::GraphSection section : sections) {
        const ChartWindow window = model_->effectiveChartWindow(section);
        // Distance/lap-relative charts read their primary lap from LapBlock.
        // The seek/window history (and the stream carrying it across the line)
        // normally installs that lap already; Electron reads indexed lap data
        // only for comparison laps. Fetch the current lap only when the active
        // timeline does not hold it — an indexed lap read renders the whole lap
        // as JSON under the engine lock, which made every seek and lap change slow.
        if (chartWindowIsDistance(window) && currentLap &&
            !model_->playbackLapCovered(currentLap->lapNum, lapMask))
            requestedLaps.insert(currentLap->lapNum);
        // Side-by-side off: B's lap with A's lap number plays behind Current Lap
        // and the time windows; a time window reaches back into B's lap before it.
        if (model_->secondaryBackground() && currentLap &&
            (window == ChartWindow::CurrentLap || chartWindowIsTime(window))) {
            requestedLaps.insert(kSecondaryReferenceLapBase + currentLap->lapNum);
            if (chartWindowIsTime(window) && currentLap->lapNum > 1)
                requestedLaps.insert(kSecondaryReferenceLapBase + currentLap->lapNum - 1);
        }
        int lap = 0;
        if (window == ChartWindow::SelectedLap) lap = model_->referenceLap(section);
        else if (window == ChartWindow::FastestLap) lap = model_->data().fastestLapNum;
        else if (window == ChartWindow::PreviousLap && currentLap)
            lap = currentLap->lapNum - 1;
        if (lap > 0) requestedLaps.insert(lap);
    }
    for (int lap : requestedLaps) {
        // File B's lap picked as a Selected lap: read from B's file into B's model.
        if (isSecondaryReferenceLap(lap)) {
            SessionModel* b = model_->secondaryReferenceModel();
            const int lapNum = lap - kSecondaryReferenceLapBase;
            if (!b || !secondaryFile_->isOpen() || lapMask == 0) continue;
            const uint32_t missing = b->missingPlaybackLapMask(lapNum, lapMask);
            if (missing) secondaryFile_->reader()->requestLapData(-1, lapNum, missing | bit(4));
            continue;
        }
        const uint32_t missing = model_->missingPlaybackLapMask(lap, lapMask);
        if (missing) playback_->requestLapData(lap, missing);
    }
}

// ── Second recording (file B) ───────────────────────────────────────────────

// A file date button's menu (Files 9): what the file is, then Open or Replace,
// Swap, Close File B and the recent recordings.
void MainWindow::fillFileMenu(QMenu* menu, int file) {
    const QString pathA = inPlayback_ && playback_ ? playback_->loadedPath() : QString();
    const bool twoFiles = secondaryFile_->isOpen();
    // Breeze's monochrome glyphs, tinted to the menu text as the toolbar's are.
    auto icon = [menu](const char* name) {
        return adaptThemeIcon(QIcon::fromTheme(QLatin1String(name)),
                              menu->palette().color(QPalette::WindowText), QIcon());
    };
    // Recordings to compare with: recent ones other than the open files.
    auto addRecent = [this, menu, &pathA] {
        if (pathA.isEmpty()) return;
        const QString pathB = secondaryFile_->path();
        QStringList recent;
        for (const QString& path : secondaryFile_->recentFiles())
            if (QFileInfo(path) != QFileInfo(pathA) && (pathB.isEmpty() || QFileInfo(path) != QFileInfo(pathB)))
                recent << path;
        if (recent.isEmpty()) return;
        menu->addSection(QStringLiteral("Compare with a recent recording"));
        for (const QString& path : recent) {
            const std::string name = QFileInfo(path).fileName().toStdString();
            QStringList parts;
            const std::string date = tnrp::recordingDateLabel(name), time = tnrp::recordingTimeLabel(name);
            const std::string session = tnrp::recordingSessionLabel(name);
            if (!date.empty()) parts << QString::fromStdString(time.empty() ? date : date + ' ' + time);
            if (!session.empty()) parts << QString::fromStdString(session);
            QAction* action = menu->addAction(parts.isEmpty() ? QFileInfo(path).fileName() : parts.join(QStringLiteral(" · ")),
                                              this, [this, path] { secondaryFile_->open(path); });
            action->setToolTip(path);
            action->setEnabled(!secondaryFile_->isLoading());
        }
        menu->setToolTipsVisible(true);
    };
    auto addCompare = [this, menu, &pathA, twoFiles, &icon] {
        QAction* compare = menu->addAction(icon("view-split-left-right"),
                                           twoFiles ? (filesSwapped() ? QStringLiteral("Replace File A…\tCtrl+Shift+O")
                                                                      : QStringLiteral("Replace File B…\tCtrl+Shift+O"))
                                                    : QStringLiteral("Compare With Recording…\tCtrl+Shift+O"),
                                           this, &MainWindow::compareWithRecording);
        compare->setEnabled(!pathA.isEmpty() && !secondaryFile_->isLoading());
    };
    auto addSwap = [this, menu, &icon] {
        menu->addAction(icon("exchange-positions"), QStringLiteral("Swap A and B"),
                        this, &MainWindow::swapFiles);
    };

    if (!twoFiles) return;

    // A file's date button: what the file is (Grand Prix · session, and the
    // driver it follows), then what applies to it. The buttons are in label
    // order: while a race file B leads, the first (A) button is the compared file.
    const bool fileB = (file == 1) != filesSwapped();
    const QString letter = file == 1 ? QStringLiteral("B") : QStringLiteral("A");
    const QString name = fileB ? secondaryFile_->filename() : QFileInfo(pathA).fileName();
    QString track = playbackTrackName_;
    if (fileB) {
        const auto catalog = secondaryFile_->catalog();
        track = catalog ? catalog->trackName : QString();
    }
    QStringList parts;
    if (!track.isEmpty()) parts << track;
    const std::string session = tnrp::recordingSessionLabel(name.toStdString());
    if (!session.empty()) parts << QString::fromStdString(session);
    QString driver;
    {
        const auto& participants = fileB ? secondaryPlayback_->participants() : lastParticipantsData;
        const auto& timing = fileB ? secondaryPlayback_->timing() : lastTimingData;
        // B's lap row always streams; its timing only on pages that show it.
        const auto* lapB = fileB && secondaryPlayback_->lap() ? &*secondaryPlayback_->lap() : nullptr;
        const int followed = !fileB && selectedPlaybackDriverIndex_ >= 0 ? selectedPlaybackDriverIndex_
                           : lapB && lapB->player_idx >= 0 ? lapB->player_idx
                           : timing ? timing->player_idx : -1;
        if (participants && followed >= 0)
            for (const tnrp::Driver& entry : participants->drivers)
                if (entry.idx == followed) driver = QString::fromStdString(entry.name);
    }
    auto* row = new QWidget(menu);
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(12, 6, 12, 6);
    rowLayout->setSpacing(24);
    rowLayout->addWidget(new QLabel(parts.isEmpty() ? name : parts.join(QStringLiteral(" · ")), row));
    rowLayout->addStretch(1);
    if (!driver.isEmpty()) {
        auto* driverLabel = new QLabel(driver, row);
        driverLabel->setForegroundRole(QPalette::PlaceholderText);
        rowLayout->addWidget(driverLabel);
    }
    row->setToolTip(name);
    auto* info = new QWidgetAction(menu);
    info->setDefaultWidget(row);
    menu->addAction(info);
    menu->addSeparator();

    if (!fileB) {
        menu->addAction(icon("document-open"), QStringLiteral("Open Recording…\tCtrl+O"),
                        toolbar_, &AppToolbar::openRecordingRequested);
        addSwap();
        return;
    }
    addCompare();
    addSwap();
    menu->addAction(icon("window-close"), QStringLiteral("Close File %1").arg(letter),
                    secondaryFile_, &SecondaryFile::close);
    addRecent();
}

void MainWindow::compareWithRecording() {
    if (!inPlayback_ || secondaryFile_->isLoading()) return;
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Compare With Recording"),
                                                      lastDialogDirectory(),
                                                      QStringLiteral("TNRD Recordings (*.tnrd *.trnd)"));
    if (path.isEmpty()) return;
    rememberDialogDirectory(path);
    secondaryFile_->open(path);
}

// File B becomes file A and A becomes B: B is reopened as the playback file,
// then A is opened as the second file once it is in (see entered).
void MainWindow::swapFiles() {
    if (!inPlayback_ || !playback_ || !secondaryFile_->isOpen()) return;
    // A race against a non-race session: the race always leads, so Swap only
    // trades the labels (which file is called A).
    const auto catalog = secondaryFile_->catalog();
    if (raceAgainstNonRace() && catalog && tnrp::isRaceSession(playbackSessionType_)) {
        if (filesSwapped()) {
            swapRecordingPath_.clear();
            swapComparedPath_.clear();
        } else {
            swapRecordingPath_ = playback_->loadedPath();
            swapComparedPath_ = secondaryFile_->path();
        }
        syncFilesSwapped();
        applyMergedTimeline();
        refreshFileButton();
        return;
    }
    reloadSwapped();
}

bool MainWindow::raceAgainstNonRace() const {
    const auto catalog = secondaryFile_ ? secondaryFile_->catalog() : nullptr;
    if (!catalog || playbackSessionType_ <= 0 || catalog->sessionType <= 0) return false;
    return tnrp::isRaceSession(playbackSessionType_) != tnrp::isRaceSession(catalog->sessionType);
}

bool MainWindow::filesSwapped() const {
    if (swapRecordingPath_.isEmpty() || !inPlayback_ || !playback_) return false;
    if (QFileInfo(playback_->loadedPath()) != QFileInfo(swapRecordingPath_)) return false;
    // While the swap reopens the compared file, its path waits in pendingSecondaryPath_.
    if (!secondaryFile_->isOpen())
        return QFileInfo(pendingSecondaryPath_) == QFileInfo(swapComparedPath_) || secondaryFile_->isLoading();
    return QFileInfo(secondaryFile_->path()) == QFileInfo(swapComparedPath_);
}

void MainWindow::syncFilesSwapped() {
    const bool swapped = filesSwapped();
    // A pair stays while the swap is under way (A closed, B reloading).
    const bool swapping = !pendingSecondaryPath_.isEmpty() || !inPlayback_ || secondaryFile_->isLoading();
    if (!swapped && !swapping) {
        swapRecordingPath_.clear();
        swapComparedPath_.clear();
    }
    tnr::filesSwappedFlag() = swapped;
}

void MainWindow::reloadSwapped() {
    if (!inPlayback_ || !playback_ || !secondaryFile_->isOpen()) return;
    const QString pathA = playback_->loadedPath();
    const QString pathB = secondaryFile_->path();
    if (pathA.isEmpty() || pathB.isEmpty()) return;
    pendingSecondaryPath_ = pathA;
    secondaryFile_->close();
    playback_->load(pathB);
}

// Electron's loading scrim: over the whole window while the recording or the
// second file is being read.
void MainWindow::updateLoadingOverlay() {
    if (!loadingOverlay_ || !loadingLabel_ || !container_) return;
    const bool secondLoading = secondaryFile_ && secondaryFile_->isLoading();
    if (!recordingLoading_ && !secondLoading) {
        loadingOverlay_->hide();
        return;
    }
    loadingLabel_->setText(recordingLoading_ ? QStringLiteral("Loading recording…")
                                             : QStringLiteral("Loading second file…"));
    loadingOverlay_->setGeometry(container_->rect());
    loadingOverlay_->raise();
    loadingOverlay_->show();
}

void MainWindow::refreshFileButton() {
    if (!toolbar_) return;
    const QString nameA = inPlayback_ && playback_ ? QFileInfo(playback_->loadedPath()).fileName() : QString();
    const bool twoFiles = secondaryFile_ && secondaryFile_->isOpen();
    toolbar_->setOpenTarget(nameA.isEmpty() ? AppToolbar::OpenTarget::Recording
                            : twoFiles      ? AppToolbar::OpenTarget::None
                                            : AppToolbar::OpenTarget::SecondFile,
                            secondaryFile_ && secondaryFile_->isLoading());
    if (!twoFiles) {
        toolbar_->setFileDates({}, {}, {});
        return;
    }
    const auto [dateA, dateB] = tnrp::fileDateLabels(nameA.toStdString(), secondaryFile_->filename().toStdString());
    syncFilesSwapped();
    const QString recording = QString::fromStdString(dateA);
    const QString compared = dateB.empty() ? secondaryFile_->filename() : QString::fromStdString(dateB);
    // In label order: while a race file B leads, the compared file is the first (A) button.
    if (filesSwapped())
        toolbar_->setFileDates(compared, recording.isEmpty() ? nameA : recording,
                               secondaryFile_->filename() + QLatin1Char('\n') + nameA);
    else
        toolbar_->setFileDates(recording, compared, nameA + QLatin1Char('\n') + secondaryFile_->filename());
}

QString MainWindow::droppedRecording(const QMimeData* mime) {
    if (!mime || !mime->hasUrls() || mime->urls().size() != 1) return {};
    const QString path = mime->urls().first().toLocalFile();
    const QString suffix = QFileInfo(path).suffix().toLower();
    return QFileInfo(path).isFile() && (suffix == QLatin1String("tnrd") || suffix == QLatin1String("trnd"))
        ? path : QString();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    const QString path = droppedRecording(e->mimeData());
    if (path.isEmpty()) return QMainWindow::dragEnterEvent(e);
    const QString openName = inPlayback_ && playback_
        ? QStringLiteral("%1 %2").arg(playbackTrackName_, playbackSessionName_) : QString();
    dropOverlay_->begin(QFileInfo(path).fileName(), openName);
    dropOverlay_->hover(dropOverlay_->mapFrom(this, e->position().toPoint()));
    e->acceptProposedAction();
}

void MainWindow::dragMoveEvent(QDragMoveEvent* e) {
    if (!dropOverlay_->isVisible()) return QMainWindow::dragMoveEvent(e);
    const QPoint at = dropOverlay_->mapFrom(this, e->position().toPoint());
    dropOverlay_->hover(at);
    if (dropOverlay_->targetAt(at) == RecordingDropOverlay::Target::None) e->ignore();
    else e->acceptProposedAction();
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent* e) {
    dropOverlay_->end();
    QMainWindow::dragLeaveEvent(e);
}

void MainWindow::dropEvent(QDropEvent* e) {
    const QString path = droppedRecording(e->mimeData());
    const auto target = dropOverlay_->isVisible()
        ? dropOverlay_->targetAt(dropOverlay_->mapFrom(this, e->position().toPoint()))
        : RecordingDropOverlay::Target::None;
    dropOverlay_->end();
    if (path.isEmpty() || target == RecordingDropOverlay::Target::None) return QMainWindow::dropEvent(e);
    e->acceptProposedAction();
    // After the drop returns, so the dialogs do not run inside the drag loop.
    QTimer::singleShot(0, this, [this, path, target] {
        if (target == RecordingDropOverlay::Target::Compare && inPlayback_) secondaryFile_->open(path);
        else offerRecordingFile(path);
    });
}

// Lap-synced playback (Playback 1): with file B open, the engine plays both
// files on one merged lap timeline (tnrp/MergedLapTimeline.h) and places B's
// stream from its clock; without B, file A alone.
void MainWindow::applyMergedTimeline() {
    if (!playback_ || !secondaryPlayback_) return;
    const auto catalog = secondaryFile_ ? secondaryFile_->catalog() : nullptr;
    std::optional<tnrp::MergedLapTimelineRow> timeline;
    if (inPlayback_ && catalog) {
        auto laps = [](const std::vector<tnrp::LapBlockMeta>& blocks) {
            std::vector<tnrp::TimelineLap> out;
            for (const tnrp::LapBlockMeta& block : blocks)
                if (block.lapNum >= 1 && block.endSessionTime > block.startSessionTime)
                    out.push_back({block.lapNum, block.startSessionTime, block.endSessionTime});
            return out;
        };
        tnrp::TimelineFile a;
        a.laps = laps(playback_->playbackLapCatalog().blocks);
        if (playback_->displayTotal() > 0.0f) {
            const float start = playback_->currentTime() - playback_->displayTime();
            a.recording_start = start;
            a.recording_end = start + playback_->displayTotal();
        }
        tnrp::TimelineFile b;
        b.laps = laps(catalog->laps.blocks);
        // The sessions decide which file leads (Race vs Race, a race against
        // another session, or neither a race).
        if (playbackSessionType_ > 0) a.session_type = playbackSessionType_;
        if (catalog->sessionType > 0) b.session_type = catalog->sessionType;
        if (!a.laps.empty() && !b.laps.empty()) {
            // B behind A on the same charts: A's laps set the pace.
            auto built = tnrp::buildMergedLapTimeline(a, b, !fileSplitEnabled_);
            if (!built.segments.empty()) timeline = std::move(built);
        }
    }
    // A race file B against a non-race file A leads: B reopens as the
    // recording and A as the compared file, keeping their labels.
    if (timeline && timeline->compare_only == "a" && pendingSecondaryPath_.isEmpty()) {
        swapRecordingPath_ = secondaryFile_->path();
        swapComparedPath_ = playback_->loadedPath();
        QTimer::singleShot(0, this, &MainWindow::reloadSwapped);
        return;
    }
    syncFilesSwapped();
    if (engine_) {
        if (timeline)
            engine_->setMergedPlayheadCallback([stream = secondaryPlayback_->stream()](float secondTime) {
                stream->setTarget(secondTime);
            });
        else
            engine_->setMergedPlayheadCallback({});
    }
    const bool had = playback_->mergedTimeline().has_value();
    if (!timeline && !had) return;
    playback_->setMergedTimeline(timeline);
    secondaryPlayback_->setEnabled(timeline.has_value());
    applySecondaryPages();
}

// File B's place on every page while both files play, by the merged timeline
// and the Side-by-side Charts toggle.
void MainWindow::applySecondaryPages() {
    if (!playback_ || !secondaryPlayback_) return;
    const auto catalog = secondaryFile_ ? secondaryFile_->catalog() : nullptr;
    const auto& timeline = playback_->mergedTimeline();
    SessionModel* modelB = timeline && secondaryFile_ ? secondaryPlayback_->model() : nullptr;
    if (modelB) modelB->copyChartConfiguration(*model_);
    // A race file A against a non-race file B: B never plays. It sits at its
    // final frame, which the Session, Damage, Standings and Tyres pages show;
    // the chart pages and their cards stay file A's alone.
    const bool compareOnly = modelB && timeline->compare_only == "b";
    // Charts 1, side-by-side on: every telemetry chart gets file B's half. Off
    // (Electron's default): B's lap is drawn behind A's on the same charts.
    // Either way, and compared only, the cards show B under A.
    const bool split = modelB && !compareOnly && fileSplitEnabled_;
    const bool background = modelB && !compareOnly && !fileSplitEnabled_;
    SessionModel* chartModelB = split ? modelB : nullptr;
    QString dateA, dateB;
    if (modelB) {
        const auto dates = tnrp::fileDateLabels(QFileInfo(playback_->loadedPath()).fileName().toStdString(),
                                                secondaryFile_->filename().toStdString());
        dateA = QString::fromStdString(dates.first);
        dateB = QString::fromStdString(dates.second);
    }
    // B's laps are Selected laps on file A's charts unless they sit beside them.
    if ((compareOnly || background) && catalog) {
        model_->setSecondaryReference(std::shared_ptr<const tnrp::PlaybackLapBlocksRow>(catalog, &catalog->laps),
                                      dateA, dateB, modelB);
    } else {
        model_->setSecondaryReference(nullptr, {}, {}, nullptr);
    }
    model_->setSecondaryBackground(background && catalog);
    // The tyre corner tables pair A's rows with B's at the same lap-synced moment.
    const auto bTimeForA = [this](float aTime) -> std::optional<float> {
        if (!playback_) return std::nullopt;
        const auto& merged = playback_->mergedTimeline();
        if (!merged || merged->segments.empty()) return std::nullopt;
        const std::optional<double> at = tnrp::mergedTimeForA(*merged, aTime);
        if (!at) return std::nullopt;
        return tnrp::mergedPositionAt(*merged, *at).b.time;
    };
    const auto tableTimeB = modelB ? std::function<std::optional<float>(float)>(bTimeForA)
                                   : std::function<std::optional<float>(float)>();
    if (overviewPage_) {
        overviewPage_->setSecondaryModel(chartModelB);
        overviewPage_->setSecondaryCardsShown(modelB != nullptr);
        overviewPage_->setSecondaryTableSource(modelB, tableTimeB);
    }
    if (sessionPage_) sessionPage_->setSecondaryShown(modelB != nullptr);
    // The Damage page shows both cars whenever B is open, as Session does.
    if (damagePage_) {
        if (modelB) damagePage_->setSecondaryShown(true, dateA, dateB);
        else damagePage_->setSecondaryShown(false);
    }
    if (trendsPage_) {
        const auto newPageB = [&] {
            auto* page = new TrendsPage(modelB);
            page->setChartLayout(trendsPage_->chartLayout());
            page->setPlaybackMode(true, secondaryPlayback_->time());
            page->setTyreLifeMode(trendsPage_->tyreLifeMode());
            return page;
        };
        if (split) {
            if (!trendsPage_->secondaryPage()) {
                trendsPageB_ = nullptr;
                trendsPage_->setBackgroundPage(nullptr, {});
                trendsPageB_ = newPageB();
                // Trends 6: B's charts beside A's under A's cards, which show B's values too.
                trendsPage_->setSecondaryPage(trendsPageB_);
                feedTrendsPageB(SecondaryPlayback::kAllChanged);
            }
        } else if (background) {
            if (!trendsPage_->backgroundPage()) {
                trendsPageB_ = nullptr;
                trendsPage_->setSecondaryPage(nullptr);
                trendsPageB_ = newPageB();
                trendsPage_->setBackgroundPage(trendsPageB_, dateB);
                feedTrendsPageB(SecondaryPlayback::kAllChanged);
            } else {
                trendsPage_->setBackgroundPage(trendsPage_->backgroundPage(), dateB);
            }
        } else {
            trendsPageB_ = nullptr;
            trendsPage_->setSecondaryPage(nullptr);
            trendsPage_->setBackgroundPage(nullptr, {});
        }
    }
    if (standingsPage_) {
        QString labelA, labelB;
        if (modelB) {
            const auto label = [](const QString& date, const QString& file) {
                const std::string session = tnrp::recordingSessionLabel(file.toStdString());
                QString text = date.isEmpty() ? file : date;
                if (!session.empty()) text += QStringLiteral(" · ") + QString::fromStdString(session);
                return text;
            };
            labelA = label(dateA, QFileInfo(playback_->loadedPath()).fileName());
            labelB = label(dateB, secondaryFile_->filename());
        }
        standingsPage_->setFileTabs(labelA, labelB);
    }
    if (tyresPage_) {
        // The sets and the cards always show both files.
        if (modelB) tyresPage_->setSecondaryShown(true, dateA, dateB);
        else tyresPage_->setSecondaryShown(false);
    }
    if (inputPage_) inputPage_->setSecondaryModel(chartModelB);
    if (powerPage_) {
        powerPage_->setSecondaryModel(chartModelB);
        powerPage_->setSecondaryCardsShown(modelB != nullptr);
    }
    if (miscPage_) miscPage_->setSecondaryModel(chartModelB);
    // B's tyre graphs sit beside A's unless B is drawn behind them.
    if (tyresPage_) tyresPage_->setSecondaryModel(modelB, tableTimeB, !background);
    updateFileSplitTool();
    // B's cards and halves may be new: every page takes all of B's rows again.
    secondaryStalePages_ = ~0u;
    catchUpSecondaryPage();
}

// Side-by-side Charts applies with file B open, unless B is compared only
// (its charts never show), on the chart pages and Trends.
void MainWindow::updateFileSplitTool() {
    if (!toolbar_) return;
    bool available = false;
    if (playback_) {
        const auto& timeline = playback_->mergedTimeline();
        available = timeline && timeline->compare_only != "b";
    }
    switch (currentPage_) {
    case Overview: case Input: case Misc: case Power: case Tyres: case Trends: break;
    default: available = false;
    }
    toolbar_->setFileSplit(available, fileSplitEnabled_);
}

// File B's Trends page (beside A's or drawn behind it) reads B's latest rows:
// those `changed` names (SecondaryPlayback::takeChanged).
void MainWindow::feedTrendsPageB(uint32_t changed) {
    if (!trendsPageB_ || !secondaryPlayback_) return;
    auto ptr = [](const auto& row) { return row ? &*row : nullptr; };
    const auto has = [changed](uint32_t bits) { return (changed & bits) != 0; };
    // B's lap row (the followed car's) always streams; its timing only on pages that show it.
    const int driver = trendsPageB_->driver();
    if (const auto& lap = secondaryPlayback_->lap(); lap && lap->player_idx >= 0) trendsPageB_->setDriver(lap->player_idx);
    else if (const auto& timing = secondaryPlayback_->timing()) trendsPageB_->setDriver(timing->player_idx);
    // Another driver forgets the laps it held.
    if (has(SecondaryPlayback::kLapTrendsChanged) || trendsPageB_->driver() != driver) {
        if (const auto& history = secondaryPlayback_->lapHistory()) trendsPageB_->setLapHistory(*history);
        if (const auto& measures = secondaryPlayback_->lapMeasures()) trendsPageB_->setLapMeasures(*measures);
    }
    if (has((1u << 2) | (1u << 4) | (1u << 10)))
        trendsPageB_->update(ptr(secondaryPlayback_->status()), ptr(secondaryPlayback_->tyreSets()),
                             ptr(secondaryPlayback_->lap()));
    trendsPageB_->setCurrentTime(secondaryPlayback_->time());
}

// File B's rows into the page on screen, and B's playhead. The cards take
// B's newest rows every time (a layout change rebuilds them empty); the
// costlier feeds only what `changed` names (SecondaryPlayback::takeChanged).
void MainWindow::feedSecondaryPage(uint32_t changed) {
    if (!secondaryPlayback_) return;
    const SecondaryPlayback& b = *secondaryPlayback_;
    auto ptr = [](const auto& row) { return row ? &*row : nullptr; };
    const auto has = [changed](uint32_t bits) { return (changed & bits) != 0; };
    constexpr uint32_t damage = 1u << 3, participants = 1u << 8, positions = 1u << 13;
    const float t = b.time();
    switch (currentPage_) {
    case Overview:
        if (!overviewPage_) break;
        overviewPage_->setSecondaryTime(t);
        overviewPage_->setSecondaryRows(ptr(b.telemetry()), ptr(b.status()), ptr(b.lap()), ptr(b.damage()));
        break;
    case Session:
        // B's map rebuilds its drivers and cars from each one it is given.
        if (sessionPage_)
            sessionPage_->updateSecondary(ptr(b.session()), ptr(b.timing()),
                                          has(participants) ? ptr(b.participants()) : nullptr,
                                          has(positions) ? ptr(b.positions()) : nullptr);
        break;
    case Damage:
        if (damagePage_ && has(damage)) damagePage_->updateSecondary(ptr(b.damage()));
        break;
    case Trends:
        feedTrendsPageB(changed);
        break;
    case Tyres:
        if (!tyresPage_) break;
        tyresPage_->updateSecondary(ptr(b.tyreSets()), ptr(b.telemetry()), ptr(b.damage()));
        tyresPage_->setSecondaryTime(t);
        break;
    case Input:
        if (inputPage_) inputPage_->setSecondaryTime(t);
        break;
    case Power:
        if (!powerPage_) break;
        powerPage_->setSecondaryTime(t);
        powerPage_->updateSecondary(ptr(b.status()));
        break;
    case Misc:
        if (miscPage_) miscPage_->setSecondaryTime(t);
        break;
    default:
        break;
    }
}

// The page now on screen takes everything of B's it missed while hidden.
void MainWindow::catchUpSecondaryPage() {
    if (!secondaryPlayback_ || !secondaryPlayback_->isOpen() || !renderingActive_) return;
    const uint32_t page = 1u << currentPage_;
    if (!(secondaryStalePages_ & page)) return;
    secondaryStalePages_ &= ~page;
    feedSecondaryPage(SecondaryPlayback::kAllChanged);
}
