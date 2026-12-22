#pragma once

#include <QToolBar>
#include <QStringList>
#include <QVector>
#include "ChartSettings.h"

class QAction;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QMenu;
class QPropertyAnimation;
class QToolButton;
struct LapBlock;
class SessionModel;

struct PlaybackDriverOption {
    int index = -1;
    QString label;
};

// The main window's top toolbar: page dropdown, session timer, chart window-size
// dropdown, the Open/Edit Layout/Settings actions, and the custom "⋯"
// overflow that collapses low-priority items when the window is too narrow.
// Self-contained: owns its widgets, overflow relayout, themed-icon refresh and
// the session-timer label. The owner reacts to the signals below.
class AppToolbar : public QToolBar {
    Q_OBJECT

public:
    // pageNames must match the owner's page-stack order (its Page enum).
    AppToolbar(const QStringList& pageNames, bool showLabels, QWidget* parent = nullptr);

    void setEditLayoutEnabled(bool on);
    // Selects a page as if picked from the page dropdown (screenshot tour).
    void selectPage(int index);
    void setAnalyzeControlsVisible(bool on);
    void setAnalyzeControlsEnabled(bool on);
    void setAnalyzeContextWidget(QWidget* widget);
    // Analyze-only controls owned by the page: `leading` right after the page
    // dropdown (the view switch), `trailing` just left of the session timer
    // (Panels, Help). Shown only while Analyze is the current page.
    void setAnalyzePageWidgets(QWidget* leading, QWidget* trailing);
    void setShowLabels(bool on);        // icon-only ↔ text-beside-icon
    // Applies the hairline bottom border, Breeze's Button-shade background, and
    // per-style control sizing. Call on every theme/style change.
    void updateColorScheme();

    // Session timer label (header session_time, formatted M:SS). Lives inside
    // the expanding spacer so it never joins the overflow arithmetic.
    void updateSessionTimer(float sessionTime);
    // Lap-comparison delta in seconds. A non-finite value hides the readout.
    void updateSessionDelta(double deltaSeconds);
    void resetSessionTimer();
    // The laps the Selected-lap picker offers, as the chart headers' menus list
    // them (lap · time · compound · check); fastestLapNum marks the fastest.
    // `secondary`: file B's laps follow A's while they are Selected laps.
    void setChartLapAvailability(const QVector<const LapBlock*>& laps, int fastestLapNum,
                                 bool playback, bool lapCoordinatesAvailable,
                                 const SessionModel* secondary = nullptr);
    void setChartOptions(ChartWindow window, int referenceLap,
                         bool sectorBoundaries, bool cursorSync);
    // Sector Boundaries / Synchronize Tooltip only apply to chart pages; like
    // Electron they stay visible but disabled elsewhere. Trends plots per-lap
    // graphs: no sectors, but its graphs share a tooltip.
    void setChartToolsEnabled(bool sectorBoundaries, bool cursorSync);
    // Side-by-side Charts (Electron's title-bar toggle): needs a second file
    // that plays (not compare-only) and a page whose charts split, Trends
    // included; elsewhere it stays visible but disabled and unchecked.
    void setFileSplit(bool available, bool enabled);
    // Skip the delta readout's slide in/out (Settings ▸ Reduce Animations).
    void setReduceAnimations(bool on) { reduceAnimations_ = on; }
    void setPlaybackDrivers(const QVector<PlaybackDriverOption>& drivers,
                            int selectedDriverIndex);
    void clearPlaybackDrivers();
    // Red "UDP ERROR" beside the page dropdown with the full error as its tooltip;
    // clicking it requests Settings on its Connection page. An empty string hides it.
    void setUdpError(const QString& error);
    // Both files' dates (File button 4): with a second file open, each date is
    // its own drop-down button before Open File, A's in blue and B's in orange.
    // `dateB` empty: no file buttons. `toolTip`: A's file name, a newline, B's.
    void setFileDates(const QString& dateA, const QString& dateB, const QString& toolTip);
    // Open File (Electron's upload button): what a click opens. `busy`: the
    // second file is loading, so the button waits.
    enum class OpenTarget { Recording, SecondFile, None };
    void setOpenTarget(OpenTarget target, bool busy = false);

signals:
    void pageSelected(int index);
    void chartWindowChanged(ChartWindow window);
    void chartReferenceLapChanged(int lapNum);
    void sectorBoundariesChanged(bool enabled);
    void cursorSyncChanged(bool enabled);
    void fileSplitChanged(bool enabled);
    void openRecordingRequested();
    void compareRequested();   // Open File with one recording open
    // A file date button's menu is about to open; the owner fills it.
    // `file`: 0 for file A's date button, 1 for file B's.
    void fileMenuAboutToShow(QMenu* menu, int file);
    void editLayoutRequested();
    void settingsRequested();
    void connectionSettingsRequested();   // the UDP ERROR button
    void playbackDriverChanged(int driverIndex);
    void analyzeZoomInRequested();
    void analyzeZoomOutRequested();
    void analyzePanLeftRequested();
    void analyzePanRightRequested();
    void analyzeResetZoomRequested();

protected:
    void resizeEvent(QResizeEvent* e) override;   // collapse/expand for the new width
    // Rebuilds the tinted theme icons when the application palette changes
    // (e.g. Light↔Dark), so they re-tint to the new foreground colour.
    void changeEvent(QEvent* e) override;
    // Keeps Qt's native toolbar extension button (extButton_) hidden — we do
    // our own overflow via the ⋯ menu.
    bool eventFilter(QObject* obj, QEvent* e) override;

private:
    void relayout();                   // collapse/expand into the ⋯ menu
    void applyChartWindow(int idx);    // sync inline/menu state + emit chartWindowChanged
    void applyPlaybackDriver(int idx); // sync inline/menu state + emit playbackDriverChanged
    void rebuildChartWindowOptions();  // omit modes unavailable in the current session
    void refreshThemedIcons();
    void setDeltaShown(bool shown);    // animated reveal/collapse, as Electron's delta slot
    void refreshFileButton();          // Open File's icon and the two file date buttons

    QComboBox*    pageBtn_      = nullptr;   // compact page-navigation dropdown
    QToolButton*  udpErrorBtn_  = nullptr;   // "UDP ERROR", hidden while the listener is fine
    QAction*      pageAct_      = nullptr;   // kept inline during overflow
    QComboBox*    windowBtn_    = nullptr;   // window-size dropdown
    QAction*      windowAct_    = nullptr;   // its toolbar action (hide to free space)
    QComboBox*    driverBtn_    = nullptr;   // TNRD V6 playback-only driver selector
    QAction*      driverAct_    = nullptr;
    QComboBox*    referenceLap_ = nullptr;
    QToolButton*  fileSplitBtn_ = nullptr;
    QToolButton*  sectorBtn_ = nullptr;
    QToolButton*  syncBtn_ = nullptr;
    QAction*      analyzeAct_   = nullptr;   // Analyze-only zoom/pan controls
    QAction*      analyzeContextAct_ = nullptr;
    QAction*      analyzeLeadingAct_ = nullptr;   // after the page dropdown
    QWidget*      analyzeTrailing_ = nullptr;     // in the spacer, left of the timer
    QAction*      spacerAct_    = nullptr;
    QHBoxLayout*  spacerLayout_ = nullptr;
    QWidget*      analyzeControls_ = nullptr;
    QToolButton*  analyzeZoomIn_ = nullptr;
    QToolButton*  analyzeZoomOut_ = nullptr;
    QToolButton*  analyzePanLeft_ = nullptr;
    QToolButton*  analyzePanRight_ = nullptr;
    QToolButton*  analyzeReset_ = nullptr;
    QToolButton*  overflowBtn_  = nullptr;   // "⋯" menu button (hidden until needed)
    QAction*      overflowAct_  = nullptr;   // its toolbar action (toggle visibility)
    QMenu*        overflowMenu_ = nullptr;
    QWidget*      extButton_    = nullptr;   // Qt's native QToolBar extension — kept hidden
    ChartWindow   window_       = ChartWindow::Seconds30; // persisted choice; UI may fall back
    bool          playback_ = false;
    bool          playbackDriversVisible_ = false;
    bool          lapCoordinatesAvailable_ = true;
    bool          analyzeVisible_ = false;

    QAction*  openAct_       = nullptr;   // the Open File button's toolbar slot
    QToolButton* openBtn_    = nullptr;
    QAction*  openRecordingAct_ = nullptr;
    OpenTarget openTarget_   = OpenTarget::Recording;
    bool      openBusy_      = false;
    QString   fileDateA_, fileDateB_;
    QWidget*     filesBox_  = nullptr;   // divider + one date button per file
    QAction*     filesAct_  = nullptr;   // its toolbar slot, shown with two files
    QToolButton* fileABtn_  = nullptr;
    QToolButton* fileBBtn_  = nullptr;
    bool         filesShown_ = false;
    bool      showLabels_    = false;
    QAction*  editLayoutAct_ = nullptr;
    QAction*  settingsAct_   = nullptr;

    QLabel*   timerLabel_ = nullptr;
    QLabel*   deltaLabel_ = nullptr;
    int       timerSec_   = -1;        // last shown whole second (skip redundant sets)
    int       timerW_     = 0;         // last reserved label width (re-layout on change)
    int       deltaW_     = 0;
    bool      deltaShown_ = false;
    bool      reduceAnimations_ = false;
    QPropertyAnimation* deltaAnim_ = nullptr;
};
