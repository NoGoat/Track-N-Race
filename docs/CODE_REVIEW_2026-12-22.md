# Code review, 22 December 2026

Review of Track N Race as a whole, not only the uncommitted changes. The code was read as it stood on top of commit `c9f7d9c`, with the staged and unstaged edits included.

All of the project's own code has been read, apart from some parts of the chart engine that the app does not use. The next section lists everything that was left out.

195 findings: 6 High · 48 Medium · 123 Low · 18 Info

Three of them have been fixed since: [ELE-40](#ele-40), [MIN-07](#min-07) and [LIB-06](#lib-06).

All six High findings are also in the released version 1.7.0, so people have them today. [MIN-02](#min-02) was found in the released program itself, the other five in the code of that version.

## What was and was not reviewed

| Part | Read | Not read |
|---|---|---|
| Shared library | All source files and headers, and the 20 test files. The readers and exporters for V1 to V4 were read by comparing them with each other. | |
| Electron | Everything except the files on the right. | Licence texts, and the parts of the chart engine the app does not use. |
| Qt | Everything, including shaders, build scripts and the installer. | Licence texts. |
| Android | Everything, including the tests, resources and build scripts. | Licence texts and the drawings of the icons. |
| Minimal recorder | Everything: the Windows, macOS and Linux programs, the code they share, and the build scripts. | |
| Update worker | Everything. | |
| Releases | The release scripts for all three systems, `publish-release.mjs`, the GitHub workflows, and the contents of some released 1.7.0 files. | |
| Documents | README, contributing and security files, parity ledger, and all design documents. | The measurement reports (PDF and CSV files in `docs/ram-reports` and `docs/compression-reports`). |
| Track maps | All 28, with a script: numbers, sectors, gaps, zones and lengths. All are sound, and the three apps carry identical copies. | Whether each map matches the game, which would need a recording from every track. |
| Libraries the app is built from | Electron, the encryption library, and the npm packages that GitHub's Dependabot warns about ([REL-12](#rel-12)). | The other C++ libraries, and the ones for Android. |
| Checks on GitHub | All open CodeQL, ESLint and Dependabot alerts, the closed CodeQL ones, and the failed CodeQL runs ([REL-13](#rel-13), [MIN-07](#min-07)). | |
| Passwords and keys | Every commit was searched for known kinds of keys, tokens and passwords. None were found, and GitHub's own scan has no alerts either. | |
| Helper scripts in `tools` (not in git) | Everything. | |

An unread part has no findings because nobody looked at it, not because it is fine.

## How to read this

**Severity**

| Level | Meaning |
|---|---|
| High | Data is lost, or a main feature stops working, in a setup people will really have. |
| Medium | Wrong output or broken behaviour in a specific but realistic situation. |
| Low | Edge case, small visual or robustness problem, or wasted work. |
| Info | Upkeep: stale comments, duplication, docs, housekeeping. |

**Basis**

| Label | Meaning |
|---|---|
| Proven | Confirmed against real data or by a read-only check. The entry says which. |
| Code | Followed through the code from start to finish. Not run. |
| Unconfirmed | Depends on something that could not be checked here. The entry says what. |

Nothing was built, launched or tested for this review, and no source file was changed while it was written. Apart from the entries marked Proven, treat each fix as a proposal to confirm when you get to it.

Known gaps are left out: rows marked "Not done" in [frontends_parity.md](frontends_parity.md), pairing on Public networks or after an address change, and the Qt look outside Breeze.

## Totals by area

| Area | High | Medium | Low | Info |
|---|---:|---:|---:|---:|
| Library: UDP, parser and engine | 2 | 12 | 18 | 2 |
| Library: recording and playback | 1 | 4 | 6 | 2 |
| Library: phone pairing | 0 | 1 | 4 | 1 |
| Library: network setup, track maps, analysis and export | 0 | 0 | 2 | 0 |
| Electron app | 1 | 9 | 28 | 2 |
| Qt app | 0 | 9 | 21 | 2 |
| Android app | 1 | 8 | 32 | 2 |
| Minimal recorder | 1 | 3 | 2 | 1 |
| Builds and releases | 0 | 2 | 8 | 3 |
| Documentation and repository | 0 | 0 | 2 | 3 |
| **Total** | **6** | **48** | **123** | **18** |

## Index

### High

| ID | Finding | Basis |
|---|---|---|
| [LIB-01](#lib-01) | Forwarding to a port nobody listens on stops telemetry (Windows, raw sockets) | Code |
| [LIB-22](#lib-22) | Qt on Linux loses decimals in countries that use a decimal comma | Code |
| [REC-01](#rec-01) | One lost UDP event files the whole race under the formation lap, and the recording opens empty | Code |
| [ELE-01](#ele-01) | Opening a recording while another is open loses track of the new one | Code |
| [AND-01](#and-01) | Choosing a recordings folder during a session deletes the recording in progress | Code |
| [MIN-02](#min-02) | On a Mac, changing "Protocol override" closes the recorder | Proven |

### Medium

| ID | Finding | Basis |
|---|---|---|
| [LIB-02](#lib-02) | Peak RPM is ignored for the last two cars of a 24-car grid | Code |
| [LIB-03](#lib-03) | Packets with session UID 0 wipe per-session state | Proven |
| [LIB-04](#lib-04) | A live packet can be processed after a recording has opened | Code |
| [LIB-05](#lib-05) | Changing the protocol setting relabels an open recording | Code |
| [LIB-06](#lib-06) | Old laps survive into the next session after a recording was open (fixed) | Code |
| [LIB-07](#lib-07) | Opening a damaged recording over an open one leaves playback stuck (Qt) | Code |
| [LIB-08](#lib-08) | Timing tower may be empty while spectating | Unconfirmed |
| [LIB-23](#lib-23) | A new session is not announced to the apps when "Session End" was missed | Code |
| [LIB-24](#lib-24) | Opening the Session page on a phone repeats the last race event on the desktop | Code |
| [LIB-25](#lib-25) | Forwarding to this PC's own address makes packets go round without end | Code |
| [LIB-27](#lib-27) | Nothing keeps the computer awake during a session | Code |
| [LIB-34](#lib-34) | Opening a second recording freezes the Qt window until the file is read | Code |
| [REC-02](#rec-02) | A lost flashback event leaves both timelines in the recording | Code |
| [REC-03](#rec-03) | Seeking into a later garage stop or out-lap uses the start of the first one (V6) | Code |
| [REC-04](#rec-04) | An unwritable recording folder raises a new error dialog every second | Code |
| [REC-09](#rec-09) | The minimal recorder may put a restarted session into the same file | Unconfirmed |
| [PAIR-01](#pair-01) | Phones are given data from a recording that was already closed | Code |
| [ELE-02](#ele-02) | The 5-second skip buttons jump to the wrong place in some recordings | Code |
| [ELE-03](#ele-03) | A failed or stalled update download leaves a window that cannot be closed | Code |
| [ELE-04](#ele-04) | Windows tools are started by bare name, so a file next to a recording could run instead | Code |
| [ELE-24](#ele-24) | Tyre allocation shows the wrong session in the "Rec." column (Electron and Android) | Proven |
| [ELE-28](#ele-28) | After first-time setup, Settings shows the old values | Code |
| [ELE-30](#ele-30) | Moving the window to a screen with different scaling breaks the track map and blurs the charts | Code |
| [ELE-31](#ele-31) | Charts stay blank after the graphics driver resets | Code |
| [ELE-37](#ele-37) | A car without a lap time is marked as holding the fastest lap (Electron and Qt) | Proven |
| [ELE-40](#ele-40) | Chart legends stop working after side by side is switched on or off (fixed) | Code |
| [QT-01](#qt-01) | Lap charts stay squeezed after moving to a shorter track | Code |
| [QT-02](#qt-02) | The charts keep the old session when a new one starts | Code |
| [QT-03](#qt-03) | "Stint Laps" shows the wrong laps after a jump in playback | Code |
| [QT-09](#qt-09) | On Windows, the app can be started twice | Code |
| [QT-18](#qt-18) | Hiding "Proximity" on the Session page only hides its title | Code |
| [QT-19](#qt-19) | The Session page's sidebar width is not applied at start or when the window changes size | Code |
| [QT-20](#qt-20) | With two files, the second map ignores the map settings and has a button that does nothing | Code |
| [QT-23](#qt-23) | Pressing Enter in a Settings field closes the window and drops the network changes | Code |
| [QT-27](#qt-27) | Pausing a lap replay on the Analysis map jumps back to where you pressed Play | Code |
| [AND-02](#and-02) | The phone does not notice that the desktop has gone | Code |
| [AND-03](#and-03) | A failed pairing attempt leaves the phone listening to nothing | Code |
| [AND-04](#and-04) | Leaving the app can keep the phone awake with nothing to listen to | Code |
| [AND-05](#and-05) | "Nearby desktops" stays empty after the phone was locked | Code |
| [AND-24](#and-24) | Analysis charts cut off ride height and MGU-K harvest | Proven |
| [AND-25](#and-25) | Trends: after changing a chart's range, touching it reads the wrong lap | Code |
| [AND-26](#and-26) | "Places gained" is wrong after changing driver, and disappears after opening another page | Code |
| [AND-27](#and-27) | The hard tyre cannot be read on the Tyres page in the light theme | Code |
| [MIN-01](#min-01) | The minimal recorder keeps saying "Recording" after recording has failed | Code |
| [MIN-03](#min-03) | On a Mac, quitting during a session cuts off the recording | Code |
| [MIN-07](#min-07) | The Mac recorder no longer compiles (fixed) | Proven |
| [REL-01](#rel-01) | The Qt app cannot start on processors without AVX2 | Proven |
| [REL-06](#rel-06) | Mac users are never told about a new version | Proven |

## Library: UDP, parser and engine

Every packet layout in `f1_24.cpp`, `f1_25.cpp` and `f1_26.cpp` was compared with the supplied specs. All offsets and packet sizes match, so there are no findings on field positions.

<a id="lib-01"></a>

### LIB-01 · High · Forwarding to a port nobody listens on stops telemetry (Windows, raw sockets)

**Basis:** Code · **Where:** [UdpListener.cpp:277-313](../protocol_parser_library/src/UdpListener.cpp#L277-L313)

The receive socket is also used to forward packets. On Windows, sending UDP to a closed port on this PC or another machine makes a *later* `recvfrom` on the same socket fail with `WSAECONNRESET`. The loop treats only timeout, would-block and interrupted as temporary, so it sets `running_ = false` and the receive thread ends. The engine never restarts it.

So with forwarding on and the target app closed, telemetry and recording stop within a packet or two and stay stopped until the UDP settings are applied again. This affects every Windows build that uses raw sockets: Electron and the minimal recorder.

**Fix:** forward from a second socket, and set `SIO_UDP_CONNRESET` to `FALSE` on both. Also treat `WSAECONNRESET` and `WSAENETRESET` as temporary in the loop. Neither name appears anywhere in the repo today.

<a id="lib-22"></a>

### LIB-22 · High · Qt on Linux loses decimals in countries that use a decimal comma

**Basis:** Code · **Where:** [Engine.cpp:156](../protocol_parser_library/src/Engine.cpp#L156), [Engine.cpp:165](../protocol_parser_library/src/Engine.cpp#L165), [Engine.cpp:503](../protocol_parser_library/src/Engine.cpp#L503), [RecordStream.cpp:112](../protocol_parser_library/src/RecordStream.cpp#L112), [RecordStream.cpp:130](../protocol_parser_library/src/RecordStream.cpp#L130), [LapTracker.cpp:27](../protocol_parser_library/src/LapTracker.cpp#L27), [TNRD_V6.cpp:174](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L174), [TNRD_V6.cpp:215](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L215), [TNRD_V6.cpp:3406](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L3406), [TNRD_V6_Reader.cpp:72](../protocol_parser_library/src/tnrd/TNRD_V6_Reader.cpp#L72), [TNRD_V6_Reader.cpp:1271](../protocol_parser_library/src/tnrd/TNRD_V6_Reader.cpp#L1271), [TNRD_V6_Reader.cpp:1897](../protocol_parser_library/src/tnrd/TNRD_V6_Reader.cpp#L1897), [MainWindow.cpp:3116](../qt_frontend/src/MainWindow.cpp#L3116)

On Linux, creating a `QApplication` switches the C library to the user's language settings. From then on `strtof`, `strtod`, `snprintf("%.9g")` and `std::to_string(float)` use a decimal comma in German, French, Spanish, Italian, Brazilian and many other locales. The library reads and writes its JSON with exactly those functions, and nothing in the project sets the number format back. Qt's own docs tell applications to do so ([Locale Settings](https://doc.qt.io/qt-6/qcoreapplication.html)).

With such a locale:

- `12.5` is read as `12`, so row times are cut to whole seconds, in V1 to V5 recordings and in live rows alike.
- `12.5` is written as `12,5`, which is not valid JSON. V6 playback rows for laps, timing, status and positions then fail to parse, and so does the live `truncate_after` row after a flashback.

New recordings are still correct, because the recorder uses other functions. Windows and macOS are not affected. I did not check Electron on Linux, which starts through Chromium.

**Fix:** call `setlocale(LC_NUMERIC, "C")` right after the `QApplication` is created, in the main app and in the minimal Linux app. A sturdier fix is to use `std::from_chars` and `std::to_chars` in the library, which ignore the locale.

<a id="lib-02"></a>

### LIB-02 · Medium · Peak RPM is ignored for the last two cars of a 24-car grid

**Basis:** Code · **Where:** [Parser.cpp:220](../protocol_parser_library/src/Parser.cpp#L220)

`data[27] < 22` guards the player's index, but the 2026 format has 24 cars. A player at index 22 or 23 never updates `peakRpm_`, so the RPM axis stays at its default even when the car revs higher.

**Fix:** compare with the car count of the format in use.

<a id="lib-03"></a>

### LIB-03 · Medium · Packets with session UID 0 wipe per-session state

**Basis:** Proven · **Where:** [Engine.cpp:1211-1215](../protocol_parser_library/src/Engine.cpp#L1211-L1215), [Parser.cpp:206-219](../protocol_parser_library/src/Parser.cpp#L206-L219), [Engine.cpp:1134](../protocol_parser_library/src/Engine.cpp#L1134)

The game sends packets with a zero session UID around the start and end of a session. The engine's main reset is guarded for this, but three other places are not:

- `liveLapHistoryRows_` is cleared every time the UID changes between 0 and the real one.
- The parser clears its roster, telemetry access, tyre-set baselines and RPM axis on every change.
- `pairServer_.noteSession` is called with 0. It treats that as a new session: it clears the cached roster and race events and sends `participants_reset`, on which the phone also drops its strategy, graphs, lap comparison and weather ([TelemetryStore.kt:1001-1016](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryStore.kt#L1001-L1016)).

Checked against `udp_capture_sao_paulo.bin` (2,498,862 packets). After the race ends, zero-UID runs of 22, 17, 8 and 250 packets are mixed with real ones, and the session finishes on the 250-packet run. No lap-history packets follow, so the live lap-times view of the selected driver ends up empty after the race. A paired phone loses every driver name and the event list at the same moment, and gets neither back.

**Fix:** treat UID 0 as "same session as before" once, at the top of `ParsePacket`, and drop the separate guards.

<a id="lib-04"></a>

### LIB-04 · Medium · A live packet can be processed after a recording has opened

**Basis:** Code · **Where:** [Engine.cpp:1066-1070](../protocol_parser_library/src/Engine.cpp#L1066-L1070)

`onDatagram` checks `inPlayback_` and then waits for `mutex_`. `playerLoad` holds that mutex for the whole load, so a packet that arrives during a load waits, then runs as live data inside playback. It overwrites `emittedFormat_` (wrong team colours for the clip), sends live rows to the interface, and can start a new live recording.

**Fix:** check `inPlayback_` again after taking the lock.

<a id="lib-05"></a>

### LIB-05 · Medium · Changing the protocol setting relabels an open recording

**Basis:** Code · **Where:** [Engine.cpp:1336-1345](../protocol_parser_library/src/Engine.cpp#L1336-L1345)

`setOverride` always sends the *live* `protocol_status`. With a recording open, that replaces the clip's own labels, capabilities, aero mode and RPM axis until it is reopened.

**Fix:** skip the row while `inPlayback_` is set. `playerClose` already sends the live status again.

<a id="lib-06"></a>

### LIB-06 · Medium · Old laps survive into the next session after a recording was open (fixed)

**Basis:** Code · **Where:** [Engine.cpp:1159-1173](../protocol_parser_library/src/Engine.cpp#L1159-L1173), [Engine.cpp:1879-1890](../protocol_parser_library/src/Engine.cpp#L1879-L1890), [LapTracker.cpp:125](../protocol_parser_library/src/LapTracker.cpp#L125)

Opening a recording clears the live state and sets `liveSessionUidKnown_ = false`, but leaves `liveLaps_` (the lap tracker) as it was. The next packet can then not be recognised as a new session, so the tracker is never reset. Opening and closing a recording between two sessions is enough. Version 1.7.0 does not have this: the tracker is new since commit 438aa6b.

`LapTracker::onLap` then ignores every lap numbered below the old current lap as "an older snapshot arriving late". Leaving at lap 20 and starting a new race means laps 1 to 19 of the new race are not tracked: the lap list, fastest lap, live delta and fuel axis all still show the old race.

**Fixed** in the uncommitted changes: the first live packet after a recording now resets the tracker when the session UID differs, and rewinds it when the same session has gone back in time. When the session simply goes on, its laps are kept. It has not been built or run yet.

<a id="lib-07"></a>

### LIB-07 · Medium · Opening a damaged recording over an open one leaves playback stuck (Qt)

**Basis:** Code · **Where:** [Engine.cpp:1815-1916](../protocol_parser_library/src/Engine.cpp#L1815-L1916), [TnrdPlayer.cpp:648-670](../qt_frontend/src/TnrdPlayer.cpp#L648-L670), [PlaybackController.cpp:316-319](../qt_frontend/src/PlaybackController.cpp#L316-L319)

When a recording is already open and the next `playerLoad` fails, `inPlayback_` stays true while the playback thread is stopped and `playbackPath_` is cleared.

In Qt this is easy to reach: with a recording open, open a damaged one. "Load Failed" appears and the playback bar of the first file stays. Play switches to the pause symbol but the time stands still, seeking does nothing, export says "No session file is loaded", and live telemetry stays off. "Close File" is the way out.

Electron is not affected, because it closes the first file itself.

**Fix:** on failure, run the same clean-up as `playerClose`.

<a id="lib-08"></a>

### LIB-08 · Medium · Timing tower may be empty while spectating

**Basis:** Unconfirmed · **Where:** [Capabilities.h](../protocol_parser_library/include/tnrp/Capabilities.h), [f1_26.cpp:186](../protocol_parser_library/src/protocols/f1_26.cpp#L186)

A comment in `Capabilities.h` says the player index is 255 while spectating. `ParsePacket` returns early for Motion, Lap Data, Telemetry, Status and Damage when that index is out of range, and it does so before building the rows that hold every car. Everything that covers the whole field would then be missing. The spec's `m_isSpectating` and `m_spectatorCarIndex` are never read.

No spectator capture was available to confirm what the game sends.

**Fix:** build the all-car rows regardless of the player index, and use `m_spectatorCarIndex` as the followed car.

<a id="lib-23"></a>

### LIB-23 · Medium · A new session is not announced to the apps when "Session End" was missed

**Basis:** Code · **Where:** [Engine.cpp:1159-1164](../protocol_parser_library/src/Engine.cpp#L1159-L1164), [Engine.cpp:514-528](../protocol_parser_library/src/Engine.cpp#L514-L528), [telemetryStore.ts:1252](../electron-frontend/src/renderer/src/stores/telemetryStore.ts#L1252), [telemetryStore.ts:1631](../electron-frontend/src/renderer/src/stores/telemetryStore.ts#L1631), [MainWindow.cpp:2872-2878](../qt_frontend/src/MainWindow.cpp#L2872-L2878)

When a packet with a new session UID arrives, the engine clears its own history and sets its clock back to 0. It sends nothing to the apps. Because the clock was already reset, the code that would send `truncate_after` does not run either.

The apps clear their live data on the "Session End" event (SEND) only. If that event never arrives (a lost UDP packet, a game crash, a console switched off), they carry the old session into the new one. Electron ignores lap rows whose number is lower than the last one it saw, so the lap charts, the Analysis page, Previous and the lap boundaries stay on the old session until the new one passes the old lap number. Old race events and old drivers stay in the lists.

Qt resets its Standings and Strategy pages on "Session Started", but its charts are not cleared even when "Session End" does arrive ([QT-02](#qt-02)). The phone clears its race events only when the track or the type of session changes, so after restarting the same race it keeps the old ones ([TelemetryStore.kt:765-784](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryStore.kt#L765-L784)).

**Fix:** send the `timeline_reset` row when the UID changes, and handle it in every app. The phone and the engine already know that row, but nothing sends it. The same change also solves [PAIR-01](#pair-01).

<a id="lib-24"></a>

### LIB-24 · Medium · Opening the Session page on a phone repeats the last race event on the desktop

**Basis:** Code · **Where:** [Engine.cpp:1667-1686](../protocol_parser_library/src/Engine.cpp#L1667-L1686), [Engine.cpp:1718](../protocol_parser_library/src/Engine.cpp#L1718), [Engine.cpp:1808-1810](../protocol_parser_library/src/Engine.cpp#L1808-L1810), [PairedTelemetryClient.kt:81-89](../android_frontend/app/src/main/java/com/nogoat/tracknrace/PairedTelemetryClient.kt#L81-L89), [telemetryStore.ts:1611-1634](../electron-frontend/src/renderer/src/stores/telemetryStore.ts#L1611-L1634), [MainWindow.cpp:2845-2870](../qt_frontend/src/MainWindow.cpp#L2845-L2870)

When a phone subscribes to a page, the engine sends the latest row of each kind that page needs, so the phone has something to show. `emitRows` sends those rows to the desktop as well. The phone's Dashboard Session page asks for race events, so the desktop receives the last race event a second time.

Both desktop apps only filter out repeated retirements. Any other event (a penalty, a fastest lap, a safety car) shows its banner again and gets a second line in the Events list. This happens every time the page is opened, live and in playback. The phone itself drops repeats.

**Fix:** send rows that a phone asked for to the phones only.

<a id="lib-25"></a>

### LIB-25 · Medium · Forwarding to this PC's own address makes packets go round without end

**Basis:** Code · **Where:** [UdpListener.cpp:51-60](../protocol_parser_library/src/UdpListener.cpp#L51-L60), [UdpListener.cpp:171-178](../protocol_parser_library/src/UdpListener.cpp#L171-L178), [Settings.tsx:534-537](../electron-frontend/src/renderer/src/components/Settings.tsx#L534-L537), [SettingsDialog.cpp:1738-1748](../qt_frontend/src/components/SettingsDialog.cpp#L1738-L1748), [MinimalController.cpp:201-222](../minimal_frontend/src/MinimalController.cpp#L201-L222)

Every app refuses a forwarding target that would come back to its own listener, but only recognises `127.x.x.x` and the exact bind address. With the default bind address `0.0.0.0`, the PC's own network address on the same port is accepted. That mistake is easy to make: a new channel starts with port 20777, the listener's own default, and the Network page shows the PC's address right above it.

Each packet is then received, sent to itself and received again. One processor core stays busy, old packets are read as new ones, and the recording fills with repeats. A repeated flashback event also cuts the recording back each time it comes round.

**Fix:** in the library, reject a target with the listener's port when its address belongs to this PC. `NetworkSetup` can already list those addresses.

<a id="lib-27"></a>

### LIB-27 · Medium · Nothing keeps the computer awake during a session

**Basis:** Code · **Where:** [Engine.cpp:447-457](../protocol_parser_library/src/Engine.cpp#L447-L457), [MainActivity.kt:30](../android_frontend/app/src/main/java/com/nogoat/tracknrace/MainActivity.kt#L30)

Windows and macOS let a computer go to sleep when nobody uses its keyboard or mouse. According to Microsoft's documentation a busy program does not count as use: the program has to ask the system to stay awake. None of the desktop apps does. There is no such call in Electron, Qt, the minimal recorder or the library. The phone app does keep itself awake.

This matters when the game runs on a console or on another PC, and this computer only listens. If its sleep timer is shorter than the race, it goes to sleep and the recording ends there. The screen also turns off while someone is watching live data. How soon depends on the power settings, and I did not try it.

**Fix:** ask the system to stay awake while telemetry comes in, and stop asking when it ends. Electron has `powerSaveBlocker`. For the others it is `SetThreadExecutionState` on Windows, an activity on macOS and an inhibit request on Linux.

<a id="lib-34"></a>

### LIB-34 · Medium · Opening a second recording freezes the Qt window until the file is read

**Basis:** Code · **Where:** [SecondaryStream.cpp:28-29](../protocol_parser_library/src/SecondaryStream.cpp#L28-L29), [SecondaryStream.cpp:85-86](../protocol_parser_library/src/SecondaryStream.cpp#L85-L86), [MainWindow.cpp:526-527](../qt_frontend/src/MainWindow.cpp#L526-L527), [SecondaryPlayback.cpp:142](../qt_frontend/src/SecondaryPlayback.cpp#L142), [SecondaryPlayback.cpp:161](../qt_frontend/src/SecondaryPlayback.cpp#L161), [addon.cpp:2410-2441](../electron-frontend/node_addon/addon.cpp#L2410-L2441)

The second recording is played by a thread of its own. That thread's lock is held while the file is opened, and again whenever history is read for a jump. Every setting for that recording (page, driver, lap-times view) waits for the same lock.

- **Qt** opens the file on another thread, but the window asks for the lock straight afterwards. It then stands still until the file is open. A comment in the library says that takes seconds for a long race ([TNRD_V6.h:240-243](../protocol_parser_library/src/tnrd/TNRD_V6.h#L240-L243)).
- **Electron** waits for the file before it sends any settings, but it sends them from the main process. If you change page or driver while history is being read, every window stops responding until that is done. The addon gives this very reason for keeping the first recording's calls off that thread ([addon.cpp:224-227](../electron-frontend/node_addon/addon.cpp#L224-L227)).

Both also open the file twice, once for Analysis and once for playback. Android opens it once and sends its settings from a background thread, so it has neither problem.

I read this in the code and did not time it.

**Fix:** keep the settings under a small lock of their own and let the playing thread pick them up. After that, let Analysis use `readRecording`, as Android does, so that the file is opened once.

<a id="lib-09"></a>

### LIB-09 · Low · A crafted 2026 packet can read past a fixed array

**Basis:** Code · **Where:** [f1_26.cpp:318](../protocol_parser_library/src/protocols/f1_26.cpp#L318)

`s_activeAero[hdr.playerCarIndex]` uses an index straight from the network. It is only bounded by the packet length, so an oversized datagram with an index above 23 reads past the 24-byte array. SECURITY.md lists crafted UDP packets as in scope.

**Fix:** reject `playerCarIndex >= kCars` before using it.

<a id="lib-10"></a>

### LIB-10 · Low · Active-aero state is shared and never reset

**Basis:** Code · **Where:** [f1_26.cpp:39](../protocol_parser_library/src/protocols/f1_26.cpp#L39)

`s_activeAero` is a file-level static. It keeps its values across sessions and format changes, and every `Parser` in the process shares it. The first packets of a new session can show active aero as open from the last one.

**Fix:** make it a parser member and clear it with the rest of the per-session state.

<a id="lib-11"></a>

### LIB-11 · Low · Two apps can listen on the same UDP port and one silently gets nothing

**Basis:** Code · **Where:** [UdpListener.cpp:207-213](../protocol_parser_library/src/UdpListener.cpp#L207-L213), [UdpListener.cpp:42](../protocol_parser_library/src/UdpListener.cpp#L42), [UdpListener.cpp:75](../protocol_parser_library/src/UdpListener.cpp#L75)

The Windows raw-socket path asks for exclusive use of the port, so a second app gets a clear error. Linux, macOS and Android set `SO_REUSEADDR`, and the Qt path sets `ShareAddress | ReuseAddressHint` on every OS. There, a second app binds without an error and only one of them receives packets.

**Fix:** drop the reuse options for this socket. A UDP port has no `TIME_WAIT`, so they are not needed to restart.

<a id="lib-12"></a>

### LIB-12 · Low · Qt listener can fail without reporting it

**Basis:** Code · **Where:** [UdpListener.cpp:73-79](../protocol_parser_library/src/UdpListener.cpp#L73-L79)

`start()` checks the port with a temporary socket, closes it and returns true. The worker thread then binds again. If that second bind fails, the thread exits without calling `setLastError`, so the app believes it is listening.

**Fix:** move the bound socket to the worker, or report the second failure.

<a id="lib-13"></a>

### LIB-13 · Low · Seeking while playing can bring back older values

**Basis:** Code · **Where:** [Engine.cpp:2157-2189](../protocol_parser_library/src/Engine.cpp#L2157-L2189)

The playback loop resumes as soon as the seek releases the mutex, before the seek's own flush is sent. The flush then calls `clearRecords()` and sends panel rows stamped at the seek target. Changes that happened in between are overwritten. Values that rarely change, such as gear, DRS and ERS mode, stay wrong until their next change.

**Fix:** keep the loop paused until the flush has been sent.

<a id="lib-14"></a>

### LIB-14 · Low · 4x playback runs slower than 4x on Windows

**Basis:** Code · **Where:** [Engine.cpp:2933-2934](../protocol_parser_library/src/Engine.cpp#L2933-L2934)

Each tick sleeps 16 ms, and the step is capped at 0.10 s *after* it is multiplied by the speed. At 4x, any tick over 25 ms loses time.

A 16 ms sleep at Windows' default timer resolution was measured here at 30.6 ms on average, and nothing in the project raises the resolution. At that rate 4x plays at about 3.3x. The real figure depends on whether Chromium or Qt raises the timer resolution in the process, which was not measured.

**Fix:** cap `dt` before multiplying by the speed.

<a id="lib-15"></a>

### LIB-15 · Low · A closed recording's strategy can reappear

**Basis:** Code · **Where:** [Engine.cpp:2559-2571](../protocol_parser_library/src/Engine.cpp#L2559-L2571)

`playerClose` resets the strategy but keeps the last snapshot in `liveLatestRows_`. Leaving and reopening the Strategy page, or hiding and showing the window, sends that snapshot again as if it were live.

**Fix:** clear `liveLatestRows_[kStrategyRowType]` in `playerClose`.

<a id="lib-16"></a>

### LIB-16 · Low · The session row is sent again on almost every playback tick

**Basis:** Code · **Where:** [Engine.cpp:2974-2984](../protocol_parser_library/src/Engine.cpp#L2974-L2984)

On every tick that delivers anything, the engine copies the whole session row, inserts the current `session_time` and sends it. `SessionRow` has no such field. That is a full JSON row with the weather forecast, parsed by each app about 60 times a second, for a value that `playback_state` already carries.

**Fix:** stop repeating the row, after checking that no app reads `session_time` from it.

<a id="lib-17"></a>

### LIB-17 · Low · Strategy's rewind history is not restarted for a new session

**Basis:** Code · **Where:** [Engine.cpp:514-528](../protocol_parser_library/src/Engine.cpp#L514-L528), [StrategyRollback.h:62-75](../protocol_parser_library/src/StrategyRollback.h#L62-L75)

`StrategyProcessor` resets itself on a new session UID, but the rollback journal around it does not. Its clock only moves forward, so it stays at the old session's end time. Until the new session runs longer than the old one, no checkpoint is saved, every flashback falls back to replaying the whole session from memory, and the journal grows to its 32 MB limit.

**Fix:** queue a `Reset` in `resetLiveSessionHistoryLocked`.

<a id="lib-18"></a>

### LIB-18 · Low · F1 24 tracks without a name

**Basis:** Code · **Where:** [protocol.cpp:46-75](../protocol_parser_library/src/protocols/protocol.cpp#L46-L75), [DisplayNames.cpp:10-40](../protocol_parser_library/src/DisplayNames.cpp#L10-L40)

`TRACK_NAMES` has no entry for track ids 1, 8, 18, 21 to 25 and 28, which the F1 24 spec lists. Those recordings are named "Unknown", with `track_<id>` in the file name. The circuit names in `DisplayNames.cpp` miss the same ids.

**Fix:** add the missing names.

<a id="lib-19"></a>

### LIB-19 · Low · Accented letters break up recording file names

**Basis:** Proven · **Where:** [TimeUtils.cpp:36-41](../protocol_parser_library/src/TimeUtils.cpp#L36-L41), [TrackMaps.cpp:100-110](../protocol_parser_library/src/TrackMaps.cpp#L100-L110)

`sanitizeName` works byte by byte, so each byte of a UTF-8 letter becomes its own underscore. "São Paulo Grand Prix" is saved as `s__o_paulo_grand_prix`; an existing recording has this name. `slug` does the same to the names of saved track maps.

**Fix:** map common accented letters to plain ones first.

<a id="lib-20"></a>

### LIB-20 · Low · Reverse Austria uses Silverstone's pit loss

**Basis:** Code · **Where:** [Strategy.cpp:29](../protocol_parser_library/src/Strategy.cpp#L29)

Austria (17) has a measured pit loss of 17.8 s. Its reverse layout (40) still has 23.5 s, the same numbers as Silverstone (39). Both layouts share a pit lane, so Strategy overprices every stop there by about 6 s.

**Fix:** copy track 17's values to track 40.

<a id="lib-21"></a>

### LIB-21 · Low · A required stop left too late is never called, then disappears

**Basis:** Code · **Where:** [Strategy.cpp:152-198](../protocol_parser_library/src/Strategy.cpp#L152-L198), [Strategy.cpp:247-256](../protocol_parser_library/src/Strategy.cpp#L247-L256)

When a required stop is still owed and more than half the stint has gone, `forceExtra` places it at the current lap plus two. That moves on with every lap, so the plan always shows the stop two laps away.

With fewer than four laps left, the function returns the plan unchanged. The stop vanishes, and if the compound rule is already met the plan is still marked legal although the required stops were not made.

**Fix:** once past the halfway point, place the stop on the next lap. Mark the plan illegal when a required stop no longer fits.

<a id="lib-26"></a>

### LIB-26 · Low · Most background threads have no guard against an unexpected error

**Basis:** Code · **Where:** [Engine.cpp:691-707](../protocol_parser_library/src/Engine.cpp#L691-L707), [Engine.cpp:2894-2912](../protocol_parser_library/src/Engine.cpp#L2894-L2912), [SecondaryStream.cpp:180](../protocol_parser_library/src/SecondaryStream.cpp#L180)

An exception that leaves a C++ thread ends the whole program. The strategy rebuild during playback catches them, and its comment explains why. The playback loop, the second recording's loop and the live strategy calculation do not.

Nothing in those loops throws on purpose, so it would take something like running out of memory, or damaged data that passes the checks.

**Fix:** put the same guard around each loop's work, and report the error.

<a id="lib-28"></a>

### LIB-28 · Low · Shutting down Windows with a recording open loses its last lap

**Basis:** Code · **Where:** [application.ts:929-941](../electron-frontend/src/main/application.ts#L929-L941), [win32_main.cpp:1111-1121](../minimal_frontend/src/windows/win32_main.cpp#L1111-L1121), [MainWindow.cpp:1034-1048](../qt_frontend/src/MainWindow.cpp#L1034-L1048)

Each app closes the recording when it is quit in the normal way. A shutdown, restart or sign-out of Windows is different. Electron's documentation says `will-quit` is not sent then. The minimal recorder does not handle Windows' message for it, and Qt closes the recording in a place that is only reached after a normal exit.

A recording is still open then if its session never ended, for example after leaving a practice session early. The reader can rebuild such a file, but the lap in progress is missing, and so is a lap that ended in the last 30 seconds.

**Fix:** close the recording on `session-end` in Electron, on `WM_ENDSESSION` in the minimal recorder and on `aboutToQuit` in Qt.

<a id="lib-29"></a>

### LIB-29 · Low · One of the library's tests fails, because the test is wrong

**Basis:** Proven · **Where:** [RowPairing.cpp:26-28](../protocol_parser_library/tests/RowPairing.cpp#L26-L28), [RowPairing.h:19-36](../protocol_parser_library/include/tnrp/RowPairing.h#L19-L36), [RowPairing.cpp:12-17](../protocol_parser_library/tests/RowPairing.cpp#L12-L17)

The newest test run saved on this PC (21 December, 22:26, newer than every source file) passed 19 of the 20 tests. `row_pairing` stopped at line 28. It asks for the row nearest to 31.0 when the last row is at 30.0 and the allowed lag is 0.5, and expects the last row. The function answers "none", which is what its own description says for anything past the end by more than the lag. So the app is right and the test is not, but while one test always fails, a new failure is easy to overlook.

The comment above it says ties go to the earlier row. The function, and the check a few lines below, give the later one.

**Fix:** expect -1 for 31.0 and correct the comment.

<a id="lib-30"></a>

### LIB-30 · Low · Fifteen of the 20 library tests check nothing in a Release build

**Basis:** Proven · **Where:** [CMakeLists.txt:206-275](../protocol_parser_library/CMakeLists.txt#L206-L275), [UdpRestart.cpp:4-5](../protocol_parser_library/tests/UdpRestart.cpp#L4-L5), [RowPairing.cpp:26-28](../protocol_parser_library/tests/RowPairing.cpp#L26-L28)

These fifteen check their results only with `assert`, which a Release build leaves out, so there they pass whatever the library does. The Release copy of `row_pairing` on this PC does not contain its checks at all, while the Debug copy fails ([LIB-29](#lib-29)). Many of them also call the function they test inside the `assert`, so a Release build never runs it, and the lines after it work on empty data. Only `UdpRestart`, `Updates`, `V4LapBoundary` and the two V6 file tests really check something in Release. `UdpRestart` shows the cure: its first line of code switches the checks back on.

Two of the tests crash instead. The V4 and V5 round-trip tests open a file inside an `assert` and then read the first entry of its list ([TnrdV4RoundTrip.cpp:73](../protocol_parser_library/tests/TnrdV4RoundTrip.cpp#L73), [TnrdV5RoundTrip.cpp:81](../protocol_parser_library/tests/TnrdV5RoundTrip.cpp#L81)), which is empty when the file was never opened. That is most likely the crash on Linux that `READ_PATH_OPTIMIZATION_DESIGN.md` lists as "not investigated" ([READ_PATH_OPTIMIZATION_DESIGN.md:261](READ_PATH_OPTIMIZATION_DESIGN.md#L261)). The same table counts 10 of 12 tests as passed, and most of those would have checked nothing.

**Fix:** put `#undef NDEBUG` before `<cassert>` in the other fifteen.

<a id="lib-32"></a>

### LIB-32 · Low · Four race control messages of the 2026 season are thrown away

**Basis:** Code · **Where:** [f1_26.cpp:566-590](../protocol_parser_library/src/protocols/f1_26.cpp#L566-L590)

The 2026 Season Pack sends a message when race control switches Overtake mode or Partial mode on or off (`OVEN`, `OVDI`, `PMEN` and `PMDI`). The parser only passes on the codes it knows, and these four are not among them. So no app announces them, and they are not in the recording either. The same messages for DRS are recorded and announced.

Something that is missing from a recording cannot be added later, so this is worth doing before the next race weekend is recorded.

**Fix:** pass the four codes on in the same way as `DRSE`, and give them a text in the label list.

<a id="lib-31"></a>

### LIB-31 · Info · Parts of the library that no test covers

**Basis:** Code · **Where:** [TnrdReaderVersions.cpp:81-87](../protocol_parser_library/tests/TnrdReaderVersions.cpp#L81-L87), [ParserRewind.cpp:39-119](../protocol_parser_library/tests/ParserRewind.cpp#L39-L119), [CMakeLists.txt:206-275](../protocol_parser_library/CMakeLists.txt#L206-L275)

The tests cover the strategy, lap tracking, the old file formats, writing and recovering V6 files, the update check and the phone's record format well. This is a list of what they leave out, not a request to write more:

- **Playing back a V6 recording.** The test that opens every version stops at V5, and the V6 tests read the parts of the file directly. V6 is the only format written today, and its player (`TNRD_V6_Reader.cpp`) is over 3,000 lines long.
- **The recorder** (`TnrdWriter.cpp`): when a file starts, splits, moves and closes.
- **Phone pairing** (`PairServer.cpp`, `PairCrypto.cpp`, `PairDiscovery.cpp`, 3,600 lines).
- **Reading the game's packets.** Only four kinds are fed to the parser (session, lap data, events and participants), and only one or two fields of each are checked.
- **The analysis map's calculations, the live delta outside the lap tracker, and the second file.**
- **Exports**, beyond checking that a V4 and a V5 export create the telemetry table.

Four tests also label session type 10 "Race". In all three games it is Sprint Shootout 1. And one path in the firewall test is written `"C:\dir\\"` ([NetworkSetup.cpp:19](../protocol_parser_library/tests/NetworkSetup.cpp#L19)). The first backslash is lost, so the test does not check the path it means to.

<a id="lib-33"></a>

### LIB-33 · Info · Small points in the library

**Basis:** Code · **Where:** [Strategy.cpp:21-37](../protocol_parser_library/src/Strategy.cpp#L21-L37), [Engine.cpp:2727](../protocol_parser_library/src/Engine.cpp#L2727), [Parser.h:14-17](../protocol_parser_library/include/tnrp/Parser.h#L14-L17), [f1_24.cpp:346-348](../protocol_parser_library/src/protocols/f1_24.cpp#L346-L348), [rows.h:346-349](../protocol_parser_library/include/tnrp/rows.h#L346-L349), [TrackMaps.h:56-58](../protocol_parser_library/include/tnrp/TrackMaps.h#L56-L58), [DisplayNames.cpp:10-39](../protocol_parser_library/src/DisplayNames.cpp#L10-L39)

- The Madrid circuit has a map and a name, but no pit stop time. Strategy uses a general estimate there until it has seen two clean stops.
- The bundled maps still contain the pit times that Strategy's table was copied from. Nothing reads them, and eight of them no longer match the table. The Albert Park map also has a DRS detection point that nothing draws.
- Five circuits have two names. The library's own list is used by the minimal recorder and for maps you generate, and the bundled maps have theirs: "Lusail" and "Losail" International Circuit, "Baku City Circuit" and "Baku City Street Circuit", "Madring" and "Circuito de Madring", and São Paulo and Mexico City with and without accents.
- `Engine.cpp` can leave its "a restore is on the way" flag set when there is no live session store. Only a host that keeps no live session could get there, and none of those asks for a restore today.
- Some comments are out of date. The status rows are said to be limited to twice a second in the parsers of all three seasons, in `rows.h` and in `protocol.h`, but nothing limits them. `Parser.h` still says the parser limits the packet rate and only knows F1 24 and F1 25.

## Library: recording and playback

The V6 writer, reader and archive were read line by line, together with the flashback, checkpoint and recovery code. The file format itself held up well: index checks, checksums and the append-only layout showed no way to corrupt a good file. The findings are about what happens when an event is missing or something outside goes wrong.

<a id="rec-01"></a>

### REC-01 · High · One lost UDP event files the whole race under the formation lap, and the recording opens empty

**Basis:** Code · **Where:** [TNRD_V6.cpp:2371-2386](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L2371-L2386), [TNRD_V6.cpp:2390-2397](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L2390-L2397), [TNRD_V6.cpp:2897](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L2897), [TNRD_V6.cpp:3023](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L3023)

The writer enters its formation phase when a Session packet reports safety-car status 3. It leaves it only on one race event: `SCAR`, type 3, event 3. The game sends that event once, over UDP, which does not resend lost packets.

If it is lost, every lap of the race is stored as part of the formation lap. The reader only shows the race phase, so the file opens with no laps and a length of zero. The data is still in the file. Nothing looks wrong during the race, because the live view shows whichever phase is current.

In `udp_capture_sao_paulo.bin` that event appears exactly once, at the moment the clock goes from 128.3 s back to 0. The next Session packet reports status 0, which the writer ignores.

A dropped packet is realistic with a console on Wi-Fi.

**Fix:** also leave the formation phase when a Session row's status is no longer 3. For files that already exist, show the formation laps when a file has no race laps.

<a id="rec-02"></a>

### REC-02 · Medium · A lost flashback event leaves both timelines in the recording

**Basis:** Code · **Where:** [Engine.cpp:1171](../protocol_parser_library/src/Engine.cpp#L1171), [Engine.cpp:1198](../protocol_parser_library/src/Engine.cpp#L1198), [TnrdWriter.cpp:619](../protocol_parser_library/src/TnrdWriter.cpp#L619)

The live view has a fallback for a lost `FLBK` event: it notices that the clock went back. The recorder does not get told. `writer_.rewind` runs only when the event itself arrived, and the writer's own fallback covers the old formats, not V6.

The recording then holds the abandoned run and the replayed one at the same session times, mixed together sample by sample. All 50 flashbacks in the capture had their event, so this needs a lost packet.

**Fix:** pass the detected jump to the writer as well, except when it is the clock reset at the end of the formation lap.

<a id="rec-03"></a>

### REC-03 · Medium · Seeking into a later garage stop or out-lap uses the start of the first one (V6)

**Basis:** Code · **Where:** [TNRD_V6_Reader.cpp:1982-1988](../protocol_parser_library/src/tnrd/TNRD_V6_Reader.cpp#L1982-L1988)

`currentLapAt` finds the lap *number* at the cursor, then returns the first lap with that number. In practice and qualifying, V6 stores every garage visit and out-lap as lap 0, so there are several laps with the same number. For any of them, the start returned is that of the first.

After a seek, "current lap" charts then begin at the first garage stay of the session, and all the data in between is read and drawn. V1 to V5 are not affected: V4 and V5 never repeat a lap number, and the older readers look for the block that contains the cursor.

**Fix:** return the start of the lap whose time range contains the cursor.

<a id="rec-04"></a>

### REC-04 · Medium · An unwritable recording folder raises a new error dialog every second

**Basis:** Code · **Where:** [TnrdWriter.cpp:641-643](../protocol_parser_library/src/TnrdWriter.cpp#L641-L643), [TnrdWriter.cpp:258-264](../protocol_parser_library/src/TnrdWriter.cpp#L258-L264), [TnrdWriter.cpp:825](../protocol_parser_library/src/TnrdWriter.cpp#L825), [MainWindow.cpp:2450-2476](../qt_frontend/src/MainWindow.cpp#L2450-L2476), [bridgeManager.ts:697-709](../electron-frontend/src/main/bridgeManager.ts#L697-L709), [TelemetryStore.kt:1047-1052](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryStore.kt#L1047-L1052)

When the file cannot be created (drive unplugged, folder deleted, no permission), the writer tries again on every Session packet. Repeated errors are meant to be reported once, but the comparison includes the file path, and the path ends in the current time to the second. So each try counts as a new error.

All three apps show each one. In Electron and Qt that is a modal dialog which returns about a second after it is closed, for as long as the session runs. Qt also raises the main window and asks for focus each time.

**Fix:** compare on operation, message and folder. Retry only when the settings or the session change, or after a pause.

<a id="rec-09"></a>

### REC-09 · Medium · The minimal recorder may put a restarted session into the same file

**Basis:** Unconfirmed · **Where:** [TnrdWriter.cpp:590-591](../protocol_parser_library/src/TnrdWriter.cpp#L590-L591), [TnrdWriter.cpp:641-643](../protocol_parser_library/src/TnrdWriter.cpp#L641-L643)

Only a retained session reacts to `ResetSession`, and the minimal recorder does not retain one. It starts a new file when the track or session type changes, or when no file is open. If you restart a session and the game sends no `SEND` event first, both runs go into one V6 file, with overlapping times.

I could not confirm what the game sends on a restart; the capture has none.

**Fix:** finish the current file when the session UID changes, retained or not.

<a id="rec-05"></a>

### REC-05 · Low · V1 to V3 recordings do not open when the Windows user name has special letters

**Basis:** Code · **Where:** [TNRD_V1.cpp:93](../protocol_parser_library/src/tnrd/TNRD_V1.cpp#L93), [TNRD_V2.cpp:111](../protocol_parser_library/src/tnrd/TNRD_V2.cpp#L111), [TNRD_V3.cpp:111](../protocol_parser_library/src/tnrd/TNRD_V3.cpp#L111), [TnrdCodec.cpp:26-40](../protocol_parser_library/src/TnrdCodec.cpp#L26-L40)

These formats are unpacked to a temporary file. The path is taken with `path::string()`, which on Windows uses the system code page, and is then decoded as strict UTF-8. With a user folder such as `C:\Users\José`, the conversion fails and the file is reported as unreadable.

**Fix:** build the string with `u8string()`.

<a id="rec-06"></a>

### REC-06 · Low · A damaged or crafted file can ask for huge amounts of memory

**Basis:** Code · **Where:** [TNRD_V6.cpp:875-887](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L875-L887)

`decodeColumnar` sizes its time column from a 32-bit row count in the file before checking that the data is that long, and `open` puts no limit on the count. Each sparse column can then allocate per row again. A few bytes in a crafted `.tnrd` can request many gigabytes. `SECURITY.md` lists crafted recordings as in scope.

In Qt an error thrown while loading is caught nowhere (the worker threads in `TnrdPlayer.cpp` and `AnalysisFileReader.cpp` have no handler), so running out of memory there ends the app, and with it a recording in progress.

**Fix:** cap the sample count per chunk (a chunk covers one lap of one driver) and reject larger values when the index is read.

<a id="rec-07"></a>

### REC-07 · Low · One damaged chunk can stop a whole recording from opening

**Basis:** Code · **Where:** [TNRD_V6.cpp:3593-3594](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L3593-L3594), [TNRD_V6.cpp:3952-3953](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L3952-L3953), [TNRD_V6_Reader.cpp:1095](../protocol_parser_library/src/tnrd/TNRD_V6_Reader.cpp#L1095)

Two repair steps and the sector lookup run while a file opens, and each treats an unreadable chunk as a failure of the whole file. A history read also fails completely if one of its chunks is bad. The recovery scan stops at the first bad record, although it already knows that record's size and could step over it.

**Fix:** skip the bad chunk and carry on. Every chunk is independent, so the rest of the session is still good.

<a id="rec-08"></a>

### REC-08 · Low · Picking a driver who had not joined yet stops all playback rows

**Basis:** Code · **Where:** [TNRD_V6_Reader.cpp:2281](../protocol_parser_library/src/tnrd/TNRD_V6_Reader.cpp#L2281), [Engine.cpp:2215](../protocol_parser_library/src/Engine.cpp#L2215)

In an online lobby a driver can join late. If you select them while the cursor is before their first lap, `playbackLap_` is negative and no data at all is prepared, not even the positions and timing of the other cars. The track map and the tower freeze until the next seek or page change.

**Fix:** still prepare the all-car data when the selected driver has no lap at the cursor.

<a id="rec-10"></a>

### REC-10 · Low · A red-flag restart may be filed as a formation lap

**Basis:** Unconfirmed · **Where:** [TNRD_V6.cpp:2371-2386](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L2371-L2386)

If a race had no formation lap, the first Session row with status 3 moves everything not yet written into the formation phase, however late in the race it comes. If the game reports status 3 for the lap behind the safety car after a red flag, the race would be split and the later part hidden. The capture has no red flag to check with.

**Fix:** only enter the formation phase before the race has started, for example while the leader is on lap 0 or 1 and the clock is low.

<a id="rec-13"></a>

### REC-13 · Low · A repaired recording opens without a word about its missing end

**Basis:** Code · **Where:** [TnrdReader.h:95](../protocol_parser_library/include/tnrp/TnrdReader.h#L95), [TnrdReader.cpp:26](../protocol_parser_library/src/TnrdReader.cpp#L26), [TNRD_V6_WRITER_EFFICIENCY_DESIGN.md:280-284](TNRD_V6_WRITER_EFFICIENCY_DESIGN.md#L280-L284)

When a recording was cut off by a crash or a power cut, the reader rebuilds its index and opens it. The lap in progress, and any lap that ended in the last 30 seconds, are not in it. The library knows this (`wasRecoveredV6`), but nothing asks for it, so none of the apps can say so. It looks as if the race simply ended there. The design document asks for the opposite: "Recovery that succeeds silently is worse than recovery that succeeds loudly: the user needs to know the last lap may be absent."

**Fix:** pass the flag along with the loaded recording, and show one line such as "This recording was cut off. Its last lap may be missing."

<a id="rec-11"></a>

### REC-11 · Info · Unknown fields make a recording look damaged

**Basis:** Code · **Where:** [TNRD_V6.cpp:3492](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L3492), [TNRD_V6.cpp:3770](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L3770)

The file's metadata is read with settings that reject unknown keys. As soon as a future version adds one, older versions treat the index as damaged, fall back to the recovery scan, and that scan rejects the session record for the same reason. The recording opens without its track and session name. No released version is affected yet: the fields have not changed since V6 first shipped.

**Fix:** read both with `error_on_unknown_keys = false`, before the first field is added.

<a id="rec-12"></a>

### REC-12 · Info · Small clean-ups in the recording code

**Basis:** Code · **Where:** [TnrdReader.cpp:164-171](../protocol_parser_library/src/TnrdReader.cpp#L164-L171), [TNRD_V6_Reader.cpp:796-805](../protocol_parser_library/src/tnrd/TNRD_V6_Reader.cpp#L796-L805), [TNRD_V6_Reader.cpp:2915](../protocol_parser_library/src/tnrd/TNRD_V6_Reader.cpp#L2915), [TNRD_V6_Reader.cpp:3015](../protocol_parser_library/src/tnrd/TNRD_V6_Reader.cpp#L3015), [TNRD_V6.cpp:1765](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L1765), [TNRD_V6.cpp:4285](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L4285), [TNRD_V4.cpp:276-277](../protocol_parser_library/src/tnrd/TNRD_V4.cpp#L276-L277), [TNRD_V5.cpp:478-479](../protocol_parser_library/src/tnrd/TNRD_V5.cpp#L478-L479)

- `[close-trace]` debug lines are printed in release builds every time a recording closes.
- The background workers for energy peaks and track corners each open and check the whole file again. The archive already has a cheaper way to open a second handle.
- A recording keeps the first name seen for a driver, while the live view takes the latest.
- `telemetrySettingAt` compares restriction changes made on the formation lap with race time, although the two clocks are separate.
- A flashback in the old V1 to V3 formats loads every kept line into memory at once.
- The writer's queue has no size limit. If the disk stalls, memory grows until it recovers.
- The V4 and V5 readers note a chunk as "being loaded" before they allocate memory for it. If that allocation fails, every later read of the chunk fails too, until the file is reopened.

## Library: phone pairing

The handshake and channel (X25519, Ed25519, CPace, ChaCha20-Poly1305 with per-direction counters) were read closely. No way was found to connect without approval, replay a frame or read traffic.

<a id="pair-01"></a>

### PAIR-01 · Medium · Phones are given data from a recording that was already closed

**Basis:** Code · **Where:** [PairServer.cpp:2286-2293](../protocol_parser_library/src/PairServer.cpp#L2286-L2293), [PairServer.cpp:2298-2304](../protocol_parser_library/src/PairServer.cpp#L2298-L2304)

The server keeps the newest row of every type for phones that connect or switch page. Those caches are cleared only by a `timeline_reset` row, and nothing in the project sends one. It appears only in code that receives it and in the design doc, which says it should go out on load, seek, close, flashback and new session.

After the desktop closes a recording, a phone that connects or changes page is sent that recording's last telemetry, damage, session and lap state as if it were live. With no game running, it stays on screen. In the same way, cars 23 and 24 of a 2026 session can remain in the tower when a 22-car recording is opened next.

**Fix:** clear `latestRows`, `latestPatches`, `latestBinary` and `latestLapState` on `playback_loaded`, `playback_close` and a new session, or send `timeline_reset` as designed.

<a id="pair-02"></a>

### PAIR-02 · Low · Any device on the network can use up the app's threads

**Basis:** Code · **Where:** [PairServer.cpp:1967-2010](../protocol_parser_library/src/PairServer.cpp#L1967-L2010), [PairServer.cpp:1831-1860](../protocol_parser_library/src/PairServer.cpp#L1831-L1860)

Each TCP connection gets two threads before it has proved anything. There is no limit on connections and no time limit for finishing the handshake, so idle connections are kept forever. If creating a thread eventually fails, the exception leaves the accept thread and ends the app. SECURITY.md lists pairing problems on the network as in scope.

**Fix:** cap unauthenticated connections (a handful is plenty), drop those that have not authenticated within about 10 s, and catch a failed thread start.

<a id="pair-03"></a>

### PAIR-03 · Low · Two desktop apps can both open the pairing port on Windows

**Basis:** Code · **Where:** [PairServer.cpp:2042-2045](../protocol_parser_library/src/PairServer.cpp#L2042-L2045)

`SO_REUSEADDR` on a Windows TCP listener lets a second program bind a port that is already in use, and which one gets a connection is undefined. With the Electron and Qt apps both running, a phone can reach the wrong one and be refused for having the wrong identity.

**Fix:** use `SO_EXCLUSIVEADDRUSE` on Windows, as the UDP listener already does.

<a id="pair-04"></a>

### PAIR-04 · Low · A phone that vanishes while nothing is playing stays "connected"

**Basis:** Code · **Where:** [PairServer.cpp:1841-1857](../protocol_parser_library/src/PairServer.cpp#L1841-L1857)

A lost phone is noticed only when a send stalls or TCP keep-alive gives up, which takes two hours by default. With no data flowing, the device list keeps showing it as connected and its page's data stays subscribed.

**Fix:** the desktop answers a ping, but the phone never sends one ([AND-02](#and-02)). Once it does, drop a phone that has been silent for several intervals.

<a id="pair-06"></a>

### PAIR-06 · Low · Nobody notices when the desktop could not be announced on the network

**Basis:** Unconfirmed · **Where:** [PairDiscovery.cpp:289-303](../protocol_parser_library/src/PairDiscovery.cpp#L289-L303), [PairDiscovery.cpp:386-389](../protocol_parser_library/src/PairDiscovery.cpp#L386-L389)

So that phones can list it, the desktop asks the system to announce it on the network. The system answers later.

- On Windows the answer includes a status, which the code ignores. On a Mac the code does not ask for an answer. If the announcement fails, the log still reports no error. The next try only comes when pairing is opened or closes or, on Windows, when the address changes. Until then phones do not list the desktop, and only the QR code works.
- On Windows, announcing and withdrawing share one "done" signal, and the code waits at most two seconds for it. If pairing is opened and closed again quickly, the answer to the first request can be taken for the answer to the second. The code then frees memory that Windows may still be using. Microsoft's documentation does not say how long that memory must stay valid, so I could not confirm that this causes harm.

**Fix:** log the status and try again after a failure. Give each request memory of its own, and free it when that request has been answered.

<a id="pair-05"></a>

### PAIR-05 · Info · Small clean-ups in the pairing server

**Basis:** Code · **Where:** [PairServer.cpp:433-447](../protocol_parser_library/src/PairServer.cpp#L433-L447), [PairServer.cpp:2008-2010](../protocol_parser_library/src/PairServer.cpp#L2008-L2010)

- `constantTimeEqual` exists twice, here and in `PairCrypto.cpp`.
- The accept loop wakes 50 times a second for as long as pairing is on. Waiting with `select` or `poll` would avoid that.
- While a pairing window is open, the PC's address is looked up again for every state message, with the server locked ([PairServer.cpp:956](../protocol_parser_library/src/PairServer.cpp#L956)).
- Time limits use the system clock, so a clock change can end a pairing window early or late. A steady clock would not.

## Library: network setup, track maps, analysis and export

The analysis maths, map painting, Parquet export and track map store were read in full. Only small problems turned up.

<a id="ana-01"></a>

### ANA-01 · Low · The firewall check says "allowed" when only one of two networks is covered

**Basis:** Code · **Where:** [NetworkSetup.cpp:373-374](../protocol_parser_library/src/NetworkSetup.cpp#L373-L374)

A rule counts as soon as it covers any active network profile. A PC that is on a private and a public network at the same time (Wi-Fi plus a virtual adapter or VPN, for example) is reported as fine when the rule covers only one of them, and the packets may arrive on the other.

**Fix:** require the allow rules together to cover every active profile, or name the profile that is not covered.

<a id="ana-02"></a>

### ANA-02 · Low · Saving a track map can throw instead of reporting an error

**Basis:** Code · **Where:** [TrackMaps.cpp:75](../protocol_parser_library/src/TrackMaps.cpp#L75), [TrackMaps.cpp:80](../protocol_parser_library/src/TrackMaps.cpp#L80), [TrackMaps.cpp:88](../protocol_parser_library/src/TrackMaps.cpp#L88)

The error texts use `path.string()`. On Windows that throws when the folder name has letters outside the system's code page, so a failed save becomes an exception and not the message.

**Fix:** use `pathToUtf8(path)`, as the rest of the library does.

## Electron app

Covers the native addon, the main process, the preload script and the React app.

<a id="ele-01"></a>

### ELE-01 · High · Opening a recording while another is open loses track of the new one

**Basis:** Code · **Where:** [PlaybackDialogs.tsx:70](../electron-frontend/src/renderer/src/app/components/PlaybackDialogs.tsx#L70), [bridgeManager.ts:1142-1143](../electron-frontend/src/main/bridgeManager.ts#L1142-L1143), [bridgeManager.ts:684-687](../electron-frontend/src/main/bridgeManager.ts#L684-L687), [AppShell.tsx:642](../electron-frontend/src/renderer/src/app/AppShell.tsx#L642)

With a recording open, double-click another one in Explorer and answer Yes. `playerLoad` closes the first file, then sets `activeFilePath` to the new one. The native "closed" row for the first file is delivered later, during the wait for the load, and `handlePlaybackRow` sets `activeFilePath` back to null.

The new recording plays its data into the pages, but the app thinks no file is open. There is no playback bar, close button or driver picker, Parquet export says "No session loaded", and live telemetry stays off because the engine is still in playback. The way out is to open a file again or restart.

A comment in `AppShell.tsx` describes this exact problem and works around it, but only for promoting the second file. The code has been like this since 19 July 2026 (c733192). Qt is not affected.

**Fix:** set `activeFilePath` again after the load succeeds, or ignore the close row that `playerLoad` itself caused.

<a id="ele-02"></a>

### ELE-02 · Medium · The 5-second skip buttons jump to the wrong place in some recordings

**Basis:** Code · **Where:** [usePlayback.ts:127-141](../electron-frontend/src/renderer/src/app/hooks/usePlayback.ts#L127-L141), [bridgeManager.ts:679-681](../electron-frontend/src/main/bridgeManager.ts#L679-L681)

`currentTime` is the session clock, while `totalTime` is the length of the recording. The buttons divide one by the other, which is only right when the recording starts at session time 0. A recording that starts 300 s in and lasts 3,000 s jumps forward about 5 minutes when you press "back 5 seconds".

**Fix:** use `progressPct * totalTime ± 5`, divided by `totalTime`.

<a id="ele-03"></a>

### ELE-03 · Medium · A failed or stalled update download leaves a window that cannot be closed

**Basis:** Code · **Where:** [updateChecker.ts:223-256](../electron-frontend/src/main/updateChecker.ts#L223-L256), [UpdateAvailableDialog.tsx:142-164](../electron-frontend/src/renderer/src/app/components/UpdateAvailableDialog.tsx#L142-L164)

Every button in the update dialog is disabled while the download runs, and the dialog covers the whole app. Two cases never end:

- The disk fills up. The file stream reports an error, but the loop is waiting for `drain`, which never comes.
- The connection stalls without closing. Nothing sets a time limit.

The app has to be closed from the taskbar, which also ends a recording in progress.

**Fix:** race the `drain` wait against the stream's error, give up after some seconds without data, and add a Cancel button.

<a id="ele-04"></a>

### ELE-04 · Medium · Windows tools are started by bare name, so a file next to a recording could run instead

**Basis:** Code · **Where:** [application.ts:634-635](../electron-frontend/src/main/application.ts#L634-L635), [updateChecker.ts:277](../electron-frontend/src/main/updateChecker.ts#L277), [NetworkSetup.cpp:451](../protocol_parser_library/src/NetworkSetup.cpp#L451)

The app starts `reg.exe` every 1.5 seconds, and `powershell.exe` for two rarer jobs, without a path. Windows and Node look in the current folder first. When you double-click a recording, the current folder is the recording's folder, so a `reg.exe` shipped next to a shared `.tnrd` file would be run. The firewall helper asks for administrator rights, which makes that one worse.

I followed the lookup order from the documentation and did not try it.

**Fix:** use full paths under `%SystemRoot%\System32`. For `reg.exe`, see [ELE-05](#ele-05).

<a id="ele-24"></a>

### ELE-24 · Medium · Tyre allocation shows the wrong session in the "Rec." column (Electron and Android)

**Basis:** Proven · **Where:** [TyresPanel.tsx:77-79](../electron-frontend/src/renderer/src/components/TyresPanel.tsx#L77-L79), [TyresPanel.tsx:95-125](../electron-frontend/src/renderer/src/components/TyresPanel.tsx#L95-L125), [TyresPage.kt:602-622](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/TyresPage.kt#L602-L622), [TyreHelpers.h:78-83](../qt_frontend/src/components/TyreHelpers.h#L78-L83)

The game reports the recommended session with its normal session numbers: 5 is Q1, 6 is Q2, 7 is Q3 and 15 is the race (F1 25 spec, "Session types"). The São Paulo capture in `tools` contains exactly 0, 1, 2, 3, 5, 6, 7 and 15.

Electron and Android expect 4 for Q1 up to 7 for the race. So a Q1 set is labelled "Q2", a Q2 set "Q3", a Q3 set "Race", and a race set "—". The Reserved and Returned labels compare the same two scales, so a used-up set for the current session shows as Reserved.

Qt has the right names in this column. Its status is wrong in another way: every unavailable set with a recommendation is Reserved, also practice sets that were handed back long ago.

**Fix:** put one conversion from session number to weekend order in the library and use it in all three apps, for both the label and the status.

<a id="ele-28"></a>

### ELE-28 · Medium · After first-time setup, Settings shows the old values

**Basis:** Code · **Where:** [Settings.tsx:448-489](../electron-frontend/src/renderer/src/components/Settings.tsx#L448-L489), [AppShell.tsx:891](../electron-frontend/src/renderer/src/app/AppShell.tsx#L891), [FirstTimeSetup.tsx:139-165](../electron-frontend/src/renderer/src/components/FirstTimeSetup.tsx#L139-L165)

Settings reads the saved values once, when the app window loads, and is then kept in memory. First-time setup runs after that and saves its own choices without telling Settings.

On a fresh install, setup turns recording on by default. Until the next start, Settings still shows recording as off with an empty folder. The first click on the switch does nothing useful, because it "turns on" something that is on. If the port or bind address was changed in setup, the Network page shows the old one with "Unsaved changes", and "Apply & Restart" puts the old port back.

**Fix:** read the values again each time Settings opens.

<a id="ele-30"></a>

### ELE-30 · Medium · Moving the window to a screen with different scaling breaks the track map and blurs the charts

**Basis:** Code · **Where:** [TrackMap.tsx:1560-1577](../electron-frontend/src/renderer/src/components/TrackMap.tsx#L1560-L1577), [TrackMap.tsx:1590-1596](../electron-frontend/src/renderer/src/components/TrackMap.tsx#L1590-L1596), [useSize.ts:18-36](../electron-frontend/src/renderer/src/hooks/useSize.ts#L18-L36), [index.ts:14](../electron-frontend/src/renderer/src/lib/timechart/engine/core/index.ts#L14)

Drag the window from a 150% screen to a 100% one. Its size in CSS pixels stays the same, so nothing is resized. But the map's draw loop reads the new scale on every frame, while its canvases and the painted track still have the old one. The cars are then drawn at the wrong scale, away from the track, until the window is resized.

The charts read the scale once, when the app starts. They stay in the right place, but look blurry on a sharper screen for the rest of the session.

**Fix:** watch for a change of `devicePixelRatio` (a `matchMedia` listener) and resize the canvases when it changes. Read the ratio when a chart is created or resized, not when the module loads.

<a id="ele-31"></a>

### ELE-31 · Medium · Charts stay blank after the graphics driver resets

**Basis:** Code · **Where:** [canvasLayer.ts:16-50](../electron-frontend/src/renderer/src/lib/timechart/engine/core/canvasLayer.ts#L16-L50), [lineChart.ts:556-574](../electron-frontend/src/renderer/src/lib/timechart/engine/plugins/lineChart.ts#L556-L574)

All charts draw with WebGL. When the graphics driver restarts (a driver update, a crash caused by the game on the same card, a laptop switching graphics cards), Chromium throws those drawing contexts away and tells the page with a `webglcontextlost` event. Nothing in the app listens for it, so the lines disappear while the axes stay. They come back only when you leave the page and return.

**Fix:** listen for `webglcontextlost` and `webglcontextrestored`, and create the chart's programs and textures again when the context returns.

<a id="ele-37"></a>

### ELE-37 · Medium · A car without a lap time is marked as holding the fastest lap (Electron and Qt)

**Basis:** Proven · **Where:** [fastestLapHolder.ts:25-34](../electron-frontend/src/renderer/src/lib/fastestLapHolder.ts#L25-L34), [StandingsPage.cpp:637-648](../qt_frontend/src/components/StandingsPage.cpp#L637-L648), [f1_26.cpp:613-614](../protocol_parser_library/src/protocols/f1_26.cpp#L613-L614), [f1_25.cpp:585-586](../protocol_parser_library/src/protocols/f1_25.cpp#L585-L586), [f1_24.cpp:571-572](../protocol_parser_library/src/protocols/f1_24.cpp#L571-L572)

Until the game sends its first "fastest lap" event, both apps pick the car with the lowest best lap. A car that has not set a lap is sent with a best lap of 0, and 0 is the lowest.

I replayed the recorded São Paulo capture through this logic. Car 0 has the purple mark from 1.2 s until the first event at 78.0 s, which is the whole first lap. If the app is started in the middle of a session, the mark stays on a car without a time until someone beats the fastest lap.

Up to version 1.5.0 the parser left such cars out. Commit 0bf6f8d (19 September 2026) started sending them, because the lap and stint lists need them.

**Fix:** ignore a best lap of 0 in both apps.

<a id="ele-40"></a>

### ELE-40 · Medium · Chart legends stop working after side by side is switched on or off (fixed)

**Basis:** Code · **Where:** [chartSplit.tsx:230-243](../electron-frontend/src/renderer/src/lib/chartSplit.tsx#L230-L243), [GForceChart.tsx:62-64](../electron-frontend/src/renderer/src/components/GForceChart.tsx#L62-L64), [GearChart.tsx:37-39](../electron-frontend/src/renderer/src/components/GearChart.tsx#L37-L39), [InputsChart.tsx:93-95](../electron-frontend/src/renderer/src/components/InputsChart.tsx#L93-L95), [PowerBreakdownChart.tsx:83-85](../electron-frontend/src/renderer/src/components/PowerBreakdownChart.tsx#L83-L85), [RideHeightChart.tsx:77-79](../electron-frontend/src/renderer/src/components/RideHeightChart.tsx#L77-L79), [SpeedRpmChart.tsx:61-63](../electron-frontend/src/renderer/src/components/SpeedRpmChart.tsx#L61-L63), [SteeringChart.tsx:37-39](../electron-frontend/src/renderer/src/components/SteeringChart.tsx#L37-L39)

Clicking a name in a chart's legend hides that line. A chart on its own keeps this choice itself. Side by side, both halves share one. The click handler is made once, when the chart first appears, and keeps changing whichever of the two was in use at that moment.

So with a second file open, press the side by side button on the Overview, Inputs, Power or Misc page. The legends on that page now do nothing. The clicks are not lost either: the lines disappear when side by side is switched off again. It also goes wrong the other way round, when a page was opened side by side and the second file is then closed.

Going to another page and back repairs it, until the next change. The released 1.7.0 has no side by side view, so it is not affected.

ESLint had found this. Eight of the open alerts on GitHub say "missing dependency" for these handlers ([REL-13](#rel-13)). The eighth is in `TyreTrendCharts.tsx`, which no longer shares its legend in the uncommitted changes.

**Fixed** in the uncommitted changes: `setHiddenSeries` (in the speed chart `setVisibleSeries`) is now in the dependency list of all eight handlers. Neither changes while a chart stays in one mode, so this causes no extra redraws. It has not been tried in the running app yet.

<a id="ele-05"></a>

### ELE-05 · Low · `reg.exe` is started every 1.5 seconds for as long as the app runs

**Basis:** Code · **Where:** [application.ts:634-658](../electron-frontend/src/main/application.ts#L634-L658), [application.ts:925-927](../electron-frontend/src/main/application.ts#L925-L927)

It is only there to notice a taskbar theme change. That is about 2,400 new processes an hour, also during races.

**Fix:** Electron 44 has `nativeTheme.shouldUseDarkColorsForSystemIntegratedUI`, which reads the same setting, and the `updated` event the app already listens to.

<a id="ele-06"></a>

### ELE-06 · Low · The installed app carries 266 MB of C++ build files

**Basis:** Proven · **Where:** [package.json:31-34](../electron-frontend/package.json#L31-L34)

`files` takes the whole folder except `dist`. In the packaged 1.7.0 build, `app.asar` is 335 MB, and 266 MB of that is `node_addon/build` (compiler output, of which only one `.node` file is needed). The TypeScript sources and build-only packages are in there too.

**Fix:** list what is needed: `out/**`, the one `.node` file and the icons. Production `node_modules` are added automatically.

<a id="ele-07"></a>

### ELE-07 · Low · The window's minimum size is larger than some laptop screens

**Basis:** Code · **Where:** [application.ts:681-691](../electron-frontend/src/main/application.ts#L681-L691)

The minimum is 1200 × 700. A 1080p laptop at 150% scaling has about 1280 × 672 usable, and a 1366 × 768 one at 125% about 1092 × 582. The bottom of the window, with the playback bar, is then off screen.

**Fix:** cap the minimum to the display's work area.

<a id="ele-08"></a>

### ELE-08 · Low · A damaged settings file stops the app from starting

**Basis:** Code · **Where:** [configStore.ts:7](../electron-frontend/src/main/configStore.ts#L7)

`new Store()` throws if `config.json` is not valid JSON, for example after a power cut. It runs while `index.ts` is still importing, before any error handling, so the app never opens and says nothing useful.

**Fix:** pass `clearInvalidConfig: true`, or catch the error, move the bad file aside and start with defaults.

<a id="ele-09"></a>

### ELE-09 · Low · After a page crash the window stays blank

**Basis:** Code · **Where:** [application.ts:758-760](../electron-frontend/src/main/application.ts#L758-L760), [application.ts:971-974](../electron-frontend/src/main/application.ts#L971-L974)

When the page process dies, the main process logs it and saves the recording, but leaves an empty window. Recording goes on, so the user may not know whether to close it.

**Fix:** reload the page, once or twice at most, or show a small "Reload" window.

<a id="ele-10"></a>

### ELE-10 · Low · An unexpected export error leaves "Exporting" on screen for good

**Basis:** Code · **Where:** [usePlayback.ts:155-168](../electron-frontend/src/renderer/src/app/hooks/usePlayback.ts#L155-L168), [addon.cpp:121](../electron-frontend/node_addon/addon.cpp#L121)

Expected failures come back as a result. An exception in the export (out of memory, or a file system error) rejects the promise, which `exportParquet` does not catch. The full-screen overlay then never closes.

**Fix:** wrap the call in try/catch and show the error.

<a id="ele-11"></a>

### ELE-11 · Low · A seek that never answers freezes the pages

**Basis:** Unconfirmed · **Where:** [bridgeManager.ts:1186-1187](../electron-frontend/src/main/bridgeManager.ts#L1186-L1187), [addon.cpp:172-182](../electron-frontend/node_addon/addon.cpp#L172-L182), [Engine.cpp:2059-2060](../protocol_parser_library/src/Engine.cpp#L2059-L2060)

From the moment a seek is sent, all rows are held back until its answer arrives. There is no answer if the engine has just left playback, or if the read throws: `PlayerSeekWorker` has no error handler, so the exception disappears. The page then stays on "Loading" and also ignores live data until another seek or a close. I found no everyday way to trigger it.

**Fix:** always answer a seek, with a failure if need be, and handle `OnError` in the worker.

<a id="ele-12"></a>

### ELE-12 · Low · If the "safety car over" event is lost, the banner stays up

**Basis:** Code · **Where:** [useRaceBanners.ts:55-73](../electron-frontend/src/renderer/src/app/hooks/useRaceBanners.ts#L55-L73)

The banner prefers the last safety car event over the status in the session packet, even when that status says "none". UDP can lose packets, and this event is sent once. The banner then stays until the next safety car.

**Fix:** trust a status of 0 when it has lasted a few seconds longer than the event.

<a id="ele-13"></a>

### ELE-13 · Low · Event banners can be far behind the race (Electron and Qt)

**Basis:** Code · **Where:** [useRaceBanners.ts:30-44](../electron-frontend/src/renderer/src/app/hooks/useRaceBanners.ts#L30-L44), [Toast.cpp:1259-1264](../qt_frontend/src/components/Toast.cpp#L1259-L1264), [ToastHost.cpp:16](../qt_frontend/src/components/ToastHost.cpp#L16)

Banners wait for each other, each for the full display time. After a burst of penalties, or in 4× playback, they show events from long ago. The queue also carries on after the recording is closed or the position is changed. Qt shows four at once, but the ones after that wait in the same way, and nothing empties the queue there either.

**Fix:** clear the queue on close, seek and new session, and show a shorter time when several are waiting.

<a id="ele-14"></a>

### ELE-14 · Low · Closing a recording can freeze every window for a moment

**Basis:** Code · **Where:** [addon.cpp:2542](../electron-frontend/node_addon/addon.cpp#L2542), [addon.cpp:224-228](../electron-frontend/node_addon/addon.cpp#L224-L228)

`playerClose` runs on the main thread and waits for a seek that is still reading. The other player calls were moved off that thread for this very reason, as the comment above them says.

**Fix:** send the close through the same ordered worker.

<a id="ele-15"></a>

### ELE-15 · Low · A track map row that arrives during a seek is lost

**Basis:** Code · **Where:** [bridgeManager.ts:918-936](../electron-frontend/src/main/bridgeManager.ts#L918-L936), [trackMapStore.ts:67-86](../electron-frontend/src/renderer/src/stores/trackMapStore.ts#L67-L86)

While the main process waits for a seek's data it drops everything except lap data. A `track_map` row (which map to draw for this recording) is sent once. If it falls into that gap, Modded Maps shows the bundled map until the next load. The renderer asks for the current state only at start-up and when the setting changes.

**Fix:** let `track_map` through, as the hidden-window rule already does.

<a id="ele-16"></a>

### ELE-16 · Low · Two quick UDP restarts share one answer

**Basis:** Code · **Where:** [index.ts:184-188](../electron-frontend/src/preload/index.ts#L184-L188)

Each restart listens once for the next `udp-restart-result`. If a second one starts before the first has answered, both take the first result, and an error from the second is never shown.

**Fix:** use `ipcRenderer.invoke`.

<a id="ele-17"></a>

### ELE-17 · Low · A relative path given to a second launch opens the wrong file

**Basis:** Code · **Where:** [application.ts:181-191](../electron-frontend/src/main/application.ts#L181-L191)

`second-instance` passes the new process's folder, but the handler ignores it. `track-n-race my.tnrd` from a terminal is looked up in the first window's folder. Double-clicking in Explorer is not affected.

**Fix:** resolve the argument against the `workingDirectory` parameter.

<a id="ele-18"></a>

### ELE-18 · Low · A copy of the native module is left in the temp folder

**Basis:** Proven · **Where:** [package.json:31-34](../electron-frontend/package.json#L31-L34)

The `.node` file is loaded from inside `app.asar`, so Electron first copies it to `%TEMP%`. One such copy (5.9 MB) was found there. Some security software also blocks programs that load code from the temp folder.

**Fix:** add the file to `asarUnpack`.

<a id="ele-19"></a>

### ELE-19 · Low · One failing callback repeats a batch and drops the rest

**Basis:** Code · **Where:** [addon.cpp:1398-1412](../electron-frontend/node_addon/addon.cpp#L1398-L1412), [addon.cpp:1098-1112](../electron-frontend/node_addon/addon.cpp#L1098-L1112), [bridgeManager.ts:964](../electron-frontend/src/main/bridgeManager.ts#L964)

If the JavaScript side throws while handling a batch, the native code skips the line that empties it. The same rows are then delivered again with a later batch. The only unguarded `JSON.parse` in that callback is the one for `protocol_status`.

**Fix:** clear the batch before calling JavaScript, and guard that parse like the others.

<a id="ele-21"></a>

### ELE-21 · Low · Pairings that cannot be read once are lost at every start

**Basis:** Code · **Where:** [pairHostAdapter.ts:199-206](../electron-frontend/src/main/pairHostAdapter.ts#L199-L206), [pairHostAdapter.ts:230-231](../electron-frontend/src/main/pairHostAdapter.ts#L230-L231)

If the saved pairings cannot be decrypted (settings copied to a new PC, a reset Windows password), the app keeps the unreadable data and stops saving for that session. The same happens at the next start, and the next. Phones paired in the meantime work until the app closes and are then forgotten. The only sign is a line in the console.

**Fix:** tell the user, and offer to clear the old pairings.

<a id="ele-22"></a>

### ELE-22 · Low · After a jump forward, the old lap's sector times stay for 7 seconds

**Basis:** Code · **Where:** [TimingTower.tsx:309-315](../electron-frontend/src/renderer/src/components/TimingTower.tsx#L309-L315), [RacePanel.tsx:589-593](../electron-frontend/src/renderer/src/components/RacePanel.tsx#L589-L593)

The timing tower and the Race panel freeze a car's sector times for 7 seconds when its lap number goes up. A seek forward raises it too, so for 7 seconds they show sectors from the lap the playhead came from. If the snapshot belongs to the lap before the old position, sector 3 is computed from the last lap time of a different lap. Qt does the same ([StandingsPage.cpp:658-673](../qt_frontend/src/components/StandingsPage.cpp#L658-L673)).

**Fix:** freeze only when the lap number rises by exactly one and the session time is continuous.

<a id="ele-23"></a>

### ELE-23 · Low · File dates in the title bar and charts are in UTC

**Basis:** Code · **Where:** [secondaryFile.ts:92-104](../electron-frontend/src/renderer/src/lib/secondaryFile.ts#L92-L104), [RecordingNames.cpp:54-70](../protocol_parser_library/src/RecordingNames.cpp#L54-L70), [TimeUtils.cpp:15-22](../protocol_parser_library/src/TimeUtils.cpp#L15-L22)

Recordings are named with the UTC time. The labels read the date and time from the name and show them unchanged. In India a race recorded at 03:00 on 22 December is labelled "21 Dec", and with two files from one day the added clock time is 5:30 hours off. The phone's recordings list groups the same files by local date, so the two disagree. Qt and Android use the library's copy of the same function.

**Fix:** convert the stamp to local time before showing it.

<a id="ele-25"></a>

### ELE-25 · Low · "Required pit stops" jumps back to 1 when you leave the Strategy page

**Basis:** Code · **Where:** [StrategyPanel.tsx:284-289](../electron-frontend/src/renderer/src/components/StrategyPanel.tsx#L284-L289), [TabContent.tsx:365-373](../electron-frontend/src/renderer/src/app/components/TabContent.tsx#L365-L373)

The number lives inside the page, and the page is removed when another tab opens. After coming back the box shows 1, while the engine still plans with the number set before. Qt keeps it.

**Fix:** keep the value outside the page, or send it with the strategy row and show that.

<a id="ele-26"></a>

### ELE-26 · Low · Spacious wing card shows normal states in red and hides a fault

**Basis:** Code · **Where:** [LiveStats.tsx:220-228](../electron-frontend/src/renderer/src/components/LiveStats.tsx#L220-L228), [cards.tsx:98-102](../electron-frontend/src/renderer/src/lib/cards.tsx#L98-L102)

The wing card's second line is always coloured fault red, because it normally holds only the word FAULT. In the Spacious size the line is replaced by "Available", "Closed" or "Active (Open)", so those appear in red, and a real DRS fault is not shown at all. In 2026 sessions the wing card never shows a fault in any size.

**Fix:** set the red colour only with a fault, and let FAULT win over the other texts, as the ERS card does.

<a id="ele-27"></a>

### ELE-27 · Low · With two files, "Laps left" is empty for the second file although it is known

**Basis:** Code · **Where:** [TyresPanel.tsx:592-613](../electron-frontend/src/renderer/src/components/TyresPanel.tsx#L592-L613), [TyresPanel.tsx:339](../electron-frontend/src/renderer/src/components/TyresPanel.tsx#L339), [TyresPanel.tsx:439](../electron-frontend/src/renderer/src/components/TyresPanel.tsx#L439)

The header over the tyre graphs shows "—" with the hint "Not recorded for the second file". The second file's tyre sets have since been added to the stream, and the list on the same page already shows them.

**Fix:** pass the second file's sets to `tyreHeaderCards`, and use them for wear too so both columns mean the same.

<a id="ele-29"></a>

### ELE-29 · Low · Dragging a colour picker or a layout divider saves the settings file on every movement

**Basis:** Code · **Where:** [useAppConfig.ts:21-24](../electron-frontend/src/renderer/src/hooks/useAppConfig.ts#L21-L24), [application.ts:220-223](../electron-frontend/src/main/application.ts#L220-L223), [Settings.tsx:577-585](../electron-frontend/src/renderer/src/components/Settings.tsx#L577-L585), [bridgeManager.ts:1640-1644](../electron-frontend/src/main/bridgeManager.ts#L1640-L1644), [AnalyzeScreen.tsx:1294-1297](../electron-frontend/src/renderer/src/components/AnalyzeScreen.tsx#L1294-L1297), [LayoutEditor.tsx:42-98](../electron-frontend/src/renderer/src/app/components/LayoutEditor.tsx#L42-L98)

Every change to a saved setting rewrites the whole settings file on the main process. The colour pickers (team colours, Analysis colours) and the dividers in the layout editor report every pointer movement, so one drag writes the file dozens of times a second, on the thread that also handles windows and playback.

The team colour picker costs more: each movement also sends the driver list again and recalculates the strategy, for the paired phones too.

**Fix:** update the screen while dragging and save when the pointer is released, as the Analysis split handle already does.

<a id="ele-32"></a>

### ELE-32 · Low · On the Analysis map, the cars stop following playback after you pick a braking zone

**Basis:** Code · **Where:** [AnalyzeScreen.tsx:1108-1112](../electron-frontend/src/renderer/src/components/AnalyzeScreen.tsx#L1108-L1112), [AnalyzeScreen.tsx:1461-1466](../electron-frontend/src/renderer/src/components/AnalyzeScreen.tsx#L1461-L1466), [AnalyzeScreen.tsx:1781](../electron-frontend/src/renderer/src/components/AnalyzeScreen.tsx#L1781), [AnalyzeMapComparison.tsx:786-797](../electron-frontend/src/renderer/src/components/AnalyzeMapComparison.tsx#L786-L797)

Choosing a braking zone, or double-clicking a graph, moves the map's cars to that place. The place is kept until you press one of the three view buttons. If the recording is playing, or you press play afterwards, the cars stay parked there for the rest of this lap and all the next ones, while the graphs beside them move on. Nothing on screen says why.

Qt also holds the chosen place ([AnalysisMapView.cpp:1035-1046](../qt_frontend/src/components/analysis/AnalysisMapView.cpp#L1035-L1046)).

**Fix:** drop the chosen place as soon as playback moves on.

<a id="ele-33"></a>

### ELE-33 · Low · Opening a second recording changes the drivers you picked in Comparison

**Basis:** Code · **Where:** [AnalyzeScreen.tsx:1551-1560](../electron-frontend/src/renderer/src/components/AnalyzeScreen.tsx#L1551-L1560), [AnalyzeScreen.tsx:1213-1226](../electron-frontend/src/renderer/src/components/AnalyzeScreen.tsx#L1213-L1226)

When a second file opens, the Comparison drivers for lap A and lap B are cleared, but the lap numbers stay. The next step fills the empty drivers with the car being played. So "VER lap 12 against NOR lap 12" quietly becomes the played driver's lap 12 against itself.

Closing the second file is handled better: only the choices that belonged to it are cleared.

**Fix:** leave the drivers alone when a second file opens. They all belong to the first one.

<a id="ele-34"></a>

### ELE-34 · Low · Adding a metric in Comparison stops the lap replay and sends it back to the start

**Basis:** Code · **Where:** [AnalyzeMapComparison.tsx:752-761](../electron-frontend/src/renderer/src/components/AnalyzeMapComparison.tsx#L752-L761), [analyzeLapData.ts:42-61](../electron-frontend/src/renderer/src/lib/analyzeLapData.ts#L42-L61)

The replay clock on the comparison map is reset whenever the lap object changes. Adding a metric that needs more data (tyre wear, G-force) loads it and creates a new object for the same lap. The replay then jumps to 0 and pauses.

**Fix:** reset the clock when the lap itself changes (file, driver, lap number), not when more data for it arrives.

<a id="ele-35"></a>

### ELE-35 · Low · With two files side by side, the second Speed + RPM + ERS chart shows values from the wrong place

**Basis:** Code · **Where:** [SpeedRpmTimeChart.tsx:579-580](../electron-frontend/src/renderer/src/components/charts/SpeedRpmTimeChart.tsx#L579-L580), [SpeedRpmTimeChart.tsx:48-52](../electron-frontend/src/renderer/src/components/charts/SpeedRpmTimeChart.tsx#L48-L52), [SpeedRpmTimeChart.tsx:230-233](../electron-frontend/src/renderer/src/components/charts/SpeedRpmTimeChart.tsx#L230-L233)

The tooltip adds a fixed 44 px for the space left of the graph. In the second file's half that space is 8 px, because it has no speed labels. So its tooltip reads the values 36 px to the right of the crosshair. On a narrow chart in Current Lap mode, that can be a different corner.

It happens only with "Synchronize Tooltip" off. The synchronised path uses the pointer position directly and is right.

**Fix:** use `pointer.x` as it is, as `TimeChartView` does.

<a id="ele-36"></a>

### ELE-36 · Low · The Delta line is missing from chart tooltips when a comparison starts later

**Basis:** Code · **Where:** [TimeChartView.tsx:757-761](../electron-frontend/src/renderer/src/components/charts/TimeChartView.tsx#L757-L761), [TimeChartView.tsx:808-809](../electron-frontend/src/renderer/src/components/charts/TimeChartView.tsx#L808-L809), [chartCoordinates.tsx:370](../electron-frontend/src/renderer/src/lib/chartCoordinates.tsx#L370), [chartCoordinates.tsx:412](../electron-frontend/src/renderer/src/lib/chartCoordinates.tsx#L412), [chartCoordinates.tsx:502](../electron-frontend/src/renderer/src/lib/chartCoordinates.tsx#L502)

Each chart keeps the delta function it was given when it was created. Two cases create the chart first and the comparison later:

- Side by side, the second file's charts in Previous, Fastest or Selected Lap. Their comparison lap is still loading when the chart is created, so the tooltip never shows a delta.
- Current Lap with the second file behind the first, when that file was opened after the chart was drawn.

The Speed + RPM + ERS chart reads the function through a ref and is right.

**Fix:** read it through a ref here too.

<a id="ele-38"></a>

### ELE-38 · Low · Drivers who hide their telemetry are shown with 0% ERS and 0.0 kg of fuel

**Basis:** Code · **Where:** [RacePanel.tsx:625](../electron-frontend/src/renderer/src/components/RacePanel.tsx#L625), [RacePanel.tsx:1110-1135](../electron-frontend/src/renderer/src/components/RacePanel.tsx#L1110-L1135), [TelemetryStore.kt:670-702](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryStore.kt#L670-L702)

For a driver whose telemetry is restricted, the engine leaves out energy and fuel. The Race panel turns a missing value into 0, so selecting that driver shows a red "0.0%", "0.0" kg of fuel, "+0.0 laps" and a fuel mix. Qt shows dashes.

The phone's Dashboard does the same: "0%" and "+0.0 laps · On target". It treats the driver's tyre data, which is not hidden, as a sign that everything is there.

**Fix:** pass the missing value on and show "—", as the panel already does when it has no status at all.

<a id="ele-20"></a>

### ELE-20 · Info · Small clean-ups in the main process, addon and app shell

**Basis:** Code · **Where:** [addon.cpp:2525](../electron-frontend/node_addon/addon.cpp#L2525), [bridgeManager.ts:1312-1317](../electron-frontend/src/main/bridgeManager.ts#L1312-L1317), [application.ts:803-814](../electron-frontend/src/main/application.ts#L803-L814), [application.ts:753-756](../electron-frontend/src/main/application.ts#L753-L756), [constants.ts:1](../electron-frontend/src/main/constants.ts#L1), [PlaybackDialogs.tsx:44](../electron-frontend/src/renderer/src/app/components/PlaybackDialogs.tsx#L44), [PlaybackBar.tsx:197](../electron-frontend/src/renderer/src/app/components/PlaybackBar.tsx#L197), [AppHeader.tsx:275](../electron-frontend/src/renderer/src/app/components/AppHeader.tsx#L275), [bannerHelpers.ts:45-49](../electron-frontend/src/renderer/src/app/bannerHelpers.ts#L45-L49), [TimingTower.tsx:25-29](../electron-frontend/src/renderer/src/components/TimingTower.tsx#L25-L29), [TimingTower.tsx:274](../electron-frontend/src/renderer/src/components/TimingTower.tsx#L274), [telemetryStore.ts:2515-2529](../electron-frontend/src/renderer/src/stores/telemetryStore.ts#L2515-L2529), [trackMapStore.ts:83-87](../electron-frontend/src/renderer/src/stores/trackMapStore.ts#L83-L87), [addon.cpp:1468-1472](../electron-frontend/node_addon/addon.cpp#L1468-L1472), [addon.cpp:1537-1539](../electron-frontend/node_addon/addon.cpp#L1537-L1539)

- `[close-trace]` lines are printed in release builds on every close, and the addon prints `[native]` lines at start-up.
- Ctrl+Shift+I opens the developer tools in release builds. The `if` that limited it to development is commented out.
- `setWindowOpenHandler` passes any address to the system, not only `https:`.
- `SESSION_NAMES` in `constants.ts` is not used.
- The open dialog says "if you have an session right now with the game".
- The lap-synced timeline is announced as a slider and takes keyboard focus, but arrow keys do nothing.
- The "Background Mode" title bar button is always hidden.
- `fmtLap` can print "0:60.000", because it rounds after splitting off the minutes.
- `setLoggingGzip` exists in the addon and is never called.
- The downloaded installer is checked right after the download, but not again before "Restart to update" runs it.
- The timing tower has labels for DNF, DSQ and retired, but none for result 6, "not classified". `lastS3Ref` in the same file is written and never read.
- The `history-requirements-changing` debug line prints the new mask as `previousMask`, because it is logged after the change.
- `loadSaved` for track maps has no error path. If the request fails, that map is never asked for again until the app restarts.
- `startUdp`, `udpLastError`, `setOverride` and the logging functions in the addon do not check whether the engine is already gone, as their neighbours do.
- The Analysis help says "Map on left, Graph on right" for Split mode ([AnalyzeScreen.tsx:2216](../electron-frontend/src/renderer/src/components/AnalyzeScreen.tsx#L2216)). It is the other way round.
- Escape closes the pickers, the driver lap dialog and the map editor, but not Settings, the layout editor or the Analysis help.
- The Attribution page lists old versions: Electron 43.1.1 (44.9.1 is installed), React 19.2.7 (19.3.0), electron-store 11.0.2 (12.0.0), lucide-react 1.25.0 (1.56.0) and others. `qrcode` is shipped and not listed ([attributions.ts:43-230](../electron-frontend/src/renderer/src/data/attributions.ts#L43-L230)).
- The `onMapPinned` property of `TrackMap` is never passed by any caller.
- The legend entries on most charts are plain text with a click handler, so the keyboard cannot reach them. The Speed + RPM + ERS chart uses real buttons.
- In first-time setup, an invalid port is not saved, but the step still counts as done and the summary shows 20777.

<a id="ele-39"></a>

### ELE-39 · Info · More small clean-ups in Electron

**Basis:** Code · **Where:** [application.ts:711](../electron-frontend/src/main/application.ts#L711), [Settings.tsx:553-554](../electron-frontend/src/renderer/src/components/Settings.tsx#L553-L554)

- The window runs with `sandbox: false` and the page has no Content-Security-Policy. I found no unsafe text reaching the page, so both would be a second line of defence.
- The new port and bind address are saved before the listener has restarted with them. If that fails, the app still uses them at its next start.
- Nothing uses [ControllerVisualizer.tsx](../electron-frontend/src/renderer/src/components/ControllerVisualizer.tsx).
- The chart engine's own `package.json` lists `gl-matrix` and `tslib`, which nothing imports ([package.json:16-17](../electron-frontend/src/renderer/src/lib/timechart/engine/package.json#L16-L17)).
- The library explains why a strategy has no legal set of tyres (`legality_reason`), but no app shows the reason.
- Opening a second recording from another circuit switches Analysis to the graph view for good. The Split or Map choice does not come back after closing it ([AnalyzeScreen.tsx:1019-1021](../electron-frontend/src/renderer/src/components/AnalyzeScreen.tsx#L1019-L1021)). Qt does the same ([AnalysisPage.cpp:1297-1299](../qt_frontend/src/components/analysis/AnalysisPage.cpp#L1297-L1299)).

## Qt app

Covers `qt_frontend`: the main window, playback, the pages, the charts, settings and pairing. Electron is the reference, so a difference from Electron counts as a finding.

<a id="qt-01"></a>

### QT-01 · Medium · Lap charts stay squeezed after moving to a shorter track

**Basis:** Code · **Where:** [SessionModel.cpp:316](../qt_frontend/src/SessionModel.cpp#L316), [SessionModel.cpp:863](../qt_frontend/src/SessionModel.cpp#L863), [ChartCoordinates.cpp:62](../qt_frontend/src/ChartCoordinates.cpp#L62), [AnalyzeChart.cpp:141](../qt_frontend/src/components/AnalyzeChart.cpp#L141)

The live charts use the longest lap distance seen so far as the length of the axis. That number only ever grows, and it is reset only when a recording is opened or closed. After a session at Spa (7.0 km), every lap chart at Monaco (3.3 km) uses less than half of its width until the app restarts.

Electron takes the track length from the session row.

**Fix:** use `track_length_m` from the session row, and reset it for every new session.

<a id="qt-02"></a>

### QT-02 · Medium · The charts keep the old session when a new one starts

**Basis:** Code · **Where:** [SessionModel.cpp:1064-1069](../qt_frontend/src/SessionModel.cpp#L1064-L1069), [MainWindow.cpp:2872-2878](../qt_frontend/src/MainWindow.cpp#L2872-L2878), [SessionModel.cpp:489](../qt_frontend/src/SessionModel.cpp#L489)

On "Session End" the window clears the Overview cards, the title and the event list. The chart model is not cleared: `SessionModel::onSessionReset` exists for this, but nothing calls it.

In the next session, "Previous lap" and "Fastest lap" can show laps of the old session, because laps are looked up by number and the old one is found first. The tyre sets of the old session stay too. Packets with session UID 0 ([LIB-03](#lib-03)) often clear the model by accident, so this does not show every time. The missing announcement of a new session is [LIB-23](#lib-23).

**Fix:** clear the chart model when a session ends or a new one starts, as Electron's `resetSession()` does.

<a id="qt-03"></a>

### QT-03 · Medium · "Stint Laps" shows the wrong laps after a jump in playback

**Basis:** Code · **Where:** [SessionModel.cpp:241-243](../qt_frontend/src/SessionModel.cpp#L241-L243), [SessionModel.cpp:1242](../qt_frontend/src/SessionModel.cpp#L1242), [ChartCoordinates.cpp:29](../qt_frontend/src/ChartCoordinates.cpp#L29)

The start of the stint changes only when a tyre change passes by while playing. A jump does not recalculate it.

- Open a recording and jump past the pit stop: "Stint Laps" shows the whole race.
- Play past a stop and jump back before it: the charts are empty.

Electron works the stint out again at every jump.

**Fix:** find the stint start from the installed history at the end of `installPlaybackHistory`.

<a id="qt-09"></a>

### QT-09 · Medium · On Windows, the app can be started twice

**Basis:** Code · **Where:** [main.cpp:162-178](../qt_frontend/src/main.cpp#L162-L178)

The app decides it is the first copy when `QLocalServer::listen()` succeeds. On Windows that always succeeds. Qt's own documentation says: "On Windows, two local servers can listen to the same pipe at the same time."

Double-clicking a recording while the app is open should hand the file to the open window. Instead, a second full copy starts with its own UDP listener and its own recording. The two then compete for the same UDP port ([LIB-11](#lib-11), [LIB-12](#lib-12)), so one of them silently records nothing. Nothing else in the Qt sources guards against a second copy.

**Fix:** try to connect to a running copy first, and only then listen. A named mutex or a `QLockFile` closes the gap when two copies start at the same moment.

<a id="qt-18"></a>

### QT-18 · Medium · Hiding "Proximity" on the Session page only hides its title

**Basis:** Code · **Where:** [SessionPage.cpp:1336-1343](../qt_frontend/src/components/SessionPage.cpp#L1336-L1343), [SessionPage.cpp:1480-1483](../qt_frontend/src/components/SessionPage.cpp#L1480-L1483), [MainWindow.cpp:3051-3052](../qt_frontend/src/MainWindow.cpp#L3051-L3052)

Switching Proximity off in the layout editor hides the title and the three rows. The next timing update then finds the rows invisible and shows them again, without asking the layout. The result is three driver rows without a heading, above the event list, for as long as data arrives.

**Fix:** remember the layout choice and leave `updateProximity` early when the section is off.

<a id="qt-19"></a>

### QT-19 · Medium · The Session page's sidebar width is not applied at start or when the window changes size

**Basis:** Code · **Where:** [SessionPage.cpp:473](../qt_frontend/src/components/SessionPage.cpp#L473), [SessionPage.cpp:1489-1500](../qt_frontend/src/components/SessionPage.cpp#L1489-L1500), [MainWindow.cpp:462](../qt_frontend/src/MainWindow.cpp#L462)

The width is worked out as a share of the page's width, once, at the end of the page's constructor. At that moment the page has Qt's default width of 640 pixels, so the default 28% always gives the minimum of 180 pixels, and a chosen 60% gives 384, however wide the window is. There is no resize handler, so it stays like that until something else applies the layout again: opening the layout editor, changing a density setting, or enlarging and restoring the map. Then the sidebar suddenly jumps to its real size. Electron uses a percentage, and Qt's Standings page already recomputes on resize.

**Fix:** set the width from a `resizeEvent`, as `StandingsPage` does.

<a id="qt-20"></a>

### QT-20 · Medium · With two files, the second map ignores the map settings and has a button that does nothing

**Basis:** Code · **Where:** [SessionPage.cpp:1515-1534](../qt_frontend/src/components/SessionPage.cpp#L1515-L1534), [SessionPage.cpp:1566-1575](../qt_frontend/src/components/SessionPage.cpp#L1566-L1575), [TrackMapWidget.h:247](../qt_frontend/src/components/TrackMapWidget.h#L247), [TrackMapWidget.cpp:268-274](../qt_frontend/src/components/TrackMapWidget.cpp#L268-L274), [MainWindow.cpp:1912-1944](../qt_frontend/src/MainWindow.cpp#L1912-L1944)

Only the light/dark choice is passed to the second file's map, and only when it is created. Everything else keeps the widget's defaults:
- It is drawn in sector colours, while the setting (and so the first map) is plain by default.
- It always shows DRS zones, also for a 2026 recording, where the first map shows Straight Line Mode zones.
- Dots/labels, opacity, "hide idle cars" and "reduce animations" have no effect on it, and switching between light and dark leaves it in the old colours.
- Its "Enlarge Map" button is shown but connected to nothing.
- Neither map says which file it belongs to, and there is only one weather row, for the first file. Electron labels both maps and shows a weather row for each file ([SessionPanel.tsx:597-620](../electron-frontend/src/renderer/src/components/SessionPanel.tsx#L597-L620)).

Electron passes every setting to both maps and leaves the button out in the two-file view.

**Fix:** apply the same settings to both maps in one function that is called on creation and on every change, and hide the button on the second one.

<a id="qt-23"></a>

### QT-23 · Medium · Pressing Enter in a Settings field closes the window and drops the network changes

**Basis:** Code · **Where:** [SettingsDialog.cpp:310-317](../qt_frontend/src/components/SettingsDialog.cpp#L310-L317), [SettingsDialog.cpp:1552-1565](../qt_frontend/src/components/SettingsDialog.cpp#L1552-L1565), [SettingsDialog.cpp:1809-1837](../qt_frontend/src/components/SettingsDialog.cpp#L1809-L1837)

"Close" is the window's default button, and Qt sends Enter from a text or number field to the default button. So typing a new UDP port (or listening address, or forwarding address) and pressing Enter closes Settings.

The network page only keeps a draft until "Apply & Restart" is pressed, so the new port is lost without a word. The app goes on listening on the old port and shows no data. Enter in the search box closes the window too. Electron has no such button.

**Fix:** do not make "Close" the default button, or let Enter in the network fields press "Apply & Restart".

<a id="qt-27"></a>

### QT-27 · Medium · Pausing a lap replay on the Analysis map jumps back to where you pressed Play

**Basis:** Code · **Where:** [AnalysisMapView.cpp:746-752](../qt_frontend/src/components/analysis/AnalysisMapView.cpp#L746-L752), [AnalysisMapView.cpp:1060-1067](../qt_frontend/src/components/analysis/AnalysisMapView.cpp#L1060-L1067), [AnalysisMapView.cpp:1081-1091](../qt_frontend/src/components/analysis/AnalysisMapView.cpp#L1081-L1091)

With Fixed Laps the map has its own Play/Pause bar. The current place is the stored position plus the time since Play was pressed. Pause only clears the "playing" flag; it never stores the place that was reached. So the slider and the time go back to where Play was last pressed, and pressing Play again repeats the same stretch. Switching to another page or to Graph view while it plays has the same effect.

The ±5 s buttons and the speed box are right, because they store the position first. Electron stores it on pause as well ([AnalyzeMapComparison.tsx:833-841](../electron-frontend/src/renderer/src/components/AnalyzeMapComparison.tsx#L833-L841)).

**Fix:** set `cursor_ = localTime()` before `setPlaying(false)` in the Pause branch and in `hideEvent`. Do not put it inside `setPlaying` itself: a change of laps and `focusElapsed` set the position just before they call it.

<a id="qt-04"></a>

### QT-04 · Low · Closing the app during a Parquet export crashes it

**Basis:** Code · **Where:** [MainWindow.cpp:1081](../qt_frontend/src/MainWindow.cpp#L1081), [MainWindow.cpp:1176](../qt_frontend/src/MainWindow.cpp#L1176), [MainWindow.cpp:1034-1048](../qt_frontend/src/MainWindow.cpp#L1034-L1048)

The export runs on a thread owned by the window. Closing the window does not stop it or wait for it, and Qt ends the program when a running thread is deleted. The recording itself is safe, but a half-written export folder stays behind. `ParquetExportWorker::cancel()` exists and nothing calls it.

**Fix:** cancel the export and wait for the thread before the window is destroyed.

<a id="qt-05"></a>

### QT-05 · Low · After closing a recording, most pages keep showing it

**Basis:** Code · **Where:** [MainWindow.cpp:869-911](../qt_frontend/src/MainWindow.cpp#L869-L911)

Closing a recording clears the Overview cards, the session and the events. The last timing, damage, tyre, status, strategy and driver rows are kept, so Standings, Tyres, Damage and Strategy show the closed race until live data arrives. The same rows also survive opening another recording.

Electron clears everything.

**Fix:** reset all the `last…Data` rows in one function, and call it on open, on close and on "Session End".

<a id="qt-06"></a>

### QT-06 · Low · The window can open outside the visible screens

**Basis:** Code · **Where:** [MainWindow.cpp:219-230](../qt_frontend/src/MainWindow.cpp#L219-L230)

The saved position is used as it is. If the app was last closed on a second monitor that is no longer connected, the window opens where nobody can see it.

**Fix:** if the saved rectangle is on no current screen, centre the window on the main one.

<a id="qt-07"></a>

### QT-07 · Low · While dragging the playback slider, the handle jumps back

**Basis:** Code · **Where:** [PlaybackController.cpp:413-417](../qt_frontend/src/PlaybackController.cpp#L413-L417), [PlaybackController.cpp:482-501](../qt_frontend/src/PlaybackController.cpp#L482-L501)

During a drag, every state update from the engine still moves the slider to the playhead. The handle therefore jumps between the mouse and the old position. On release the app seeks to the slider's current value, which may just have been overwritten, so the drop point can be lost.

**Fix:** leave the slider alone while `isSliderDown()` is true.

<a id="qt-08"></a>

### QT-08 · Low · The same lap can be read several times in a row

**Basis:** Code · **Where:** [MainWindow.cpp:3396-3410](../qt_frontend/src/MainWindow.cpp#L3396-L3410), [TnrdPlayer.cpp:832-838](../qt_frontend/src/TnrdPlayer.cpp#L832-L838)

The charts ask for missing laps each time the needed data is worked out. Requests that are already waiting are not remembered, so until the first answer arrives the same lap is queued again and again. Each read builds a whole lap as text while holding the engine's lock.

**Fix:** keep a set of laps that were asked for and not answered yet. Electron does this.

<a id="qt-10"></a>

### QT-10 · Low · Leftover debugging code writes a log file at every start

**Basis:** Proven · **Where:** [AppToolbar.cpp:349-358](../qt_frontend/src/AppToolbar.cpp#L349-L358), [IconUtils.h:61-83](../qt_frontend/src/IconUtils.h#L61-L83)

Two blocks marked "TEMP DIAGNOSTIC (icon blur investigation)" append to `tnr_icon_debug.log` next to the program each time it runs. The file is never trimmed; the one in `build\Release` has 666 lines. The uninstaller does not know files that were created later, so on a user's PC the file and the folder stay behind.

**Fix:** remove both blocks, as their comments say.

<a id="qt-11"></a>

### QT-11 · Low · Team colours in Standings can stay grey

**Basis:** Code · **Where:** [StandingsPage.cpp:941-985](../qt_frontend/src/components/StandingsPage.cpp#L941-L985)

The colours are worked out only when the order, the number of cars or the contrast setting changes. The driver list arrives every 5 seconds. If the first timing rows come before it, the names stay grey until two cars swap places, which in the garage or during a formation lap can take minutes. A switch between light and dark, or a new session with the same order, keeps the old colours too.

**Fix:** also recompute when the driver list or the palette changes.

<a id="qt-12"></a>

### QT-12 · Low · With two files, the second tower marks the first file's fastest driver

**Basis:** Code · **Where:** [MainWindow.cpp:2935-2943](../qt_frontend/src/MainWindow.cpp#L2935-L2943), [MainWindow.cpp:3038-3044](../qt_frontend/src/MainWindow.cpp#L3038-L3044), [StandingsPage.cpp:1080](../qt_frontend/src/components/StandingsPage.cpp#L1080)

The Standings page keeps one "fastest lap" car, and only the first file feeds it. On the second file's tab the purple mark is put on whoever has that car number there. The sector times of the two files share one table in the same way, which also triggers the 7-second hold of [ELE-22](#ele-22) when you switch tabs.

**Fix:** keep both values per file.

<a id="qt-13"></a>

### QT-13 · Low · A second recording that cannot be opened closes the one already open (Qt and Electron)

**Basis:** Code · **Where:** [SecondaryFile.cpp:22-34](../qt_frontend/src/SecondaryFile.cpp#L22-L34), [useSecondaryFile.ts:30-34](../electron-frontend/src/renderer/src/app/hooks/useSecondaryFile.ts#L30-L34), [useSecondaryFile.ts:58-62](../electron-frontend/src/renderer/src/app/hooks/useSecondaryFile.ts#L58-L62)

With two recordings open, picking a third one that is damaged removes the second one as well. In Electron, answering "Cancel" to the "different circuit" question does the same. Qt keeps the old file in that case.

**Fix:** open the new file next to the old one, and replace it only once it has loaded and been accepted.

<a id="qt-14"></a>

### QT-14 · Low · The log of a crash is deleted at the next start (Qt and Electron)

**Basis:** Code · **Where:** [Diagnostics.cpp:357-360](../qt_frontend/src/Diagnostics.cpp#L357-L360), [diagnostics.ts:416](../electron-frontend/src/main/diagnostics.ts#L416)

The whole `launch-diagnostics` folder is removed when the app starts. After a crash, people start the app again first and look for a log later, so the useful one is gone.

**Fix:** keep the last two or three launches in their own folders.

<a id="qt-16"></a>

### QT-16 · Low · From 34 minutes into a session, every chart refresh adds the last point again

**Basis:** Proven · **Where:** [TelemetryChart.cpp:196-202](../qt_frontend/src/TelemetryChart.cpp#L196-L202), [InputChartsWidget.cpp:287](../qt_frontend/src/components/InputChartsWidget.cpp#L287), [MiscChartsWidget.cpp:194](../qt_frontend/src/components/MiscChartsWidget.cpp#L194), [PowerChartsWidget.cpp:302](../qt_frontend/src/components/PowerChartsWidget.cpp#L302), [TyreChartsWidget.cpp:296-306](../qt_frontend/src/components/TyreChartsWidget.cpp#L296-L306), [TrendTyreChart.cpp:155](../qt_frontend/src/components/TrendTyreChart.cpp#L155)

To continue after the last drawn sample, the charts look for the first sample at or after "last time + 0.0001". Session times are 32-bit floats, and from 2,048 s on a float cannot hold that small a step: the sum is the same number again (I checked this with the actual values). The search then finds the last sample itself and adds it once more.

Nothing looks wrong, because the copies lie on top of each other. But the "All Laps" and "Stint Laps" charts hold and draw about twice the points for speed and inputs, and up to six times for tyre wear, which changes less often than the charts refresh.

**Fix:** search with `upper_bound` on the last time instead of adding a step.

<a id="qt-17"></a>

### QT-17 · Low · Some charts are rebuilt from the start at every refresh

**Basis:** Code · **Where:** [TrendsPage.cpp:893-900](../qt_frontend/src/components/TrendsPage.cpp#L893-L900), [TrendsPage.cpp:197-227](../qt_frontend/src/components/TrendsPage.cpp#L197-L227), [PowerChartsWidget.cpp:327-333](../qt_frontend/src/components/PowerChartsWidget.cpp#L327-L333), [TyreChartsWidget.cpp:320-326](../qt_frontend/src/components/TyreChartsWidget.cpp#L320-L326)

- In the combined Trends layout, every tyre sample of the stint (or the race) is turned into a point again up to 60 times a second, with two memory allocations per point. A 25-lap stint has about 20,000 samples. Electron only adds the new ones.
- On the Power and Tyres pages, all charts are rebuilt each time as soon as two of them use different windows, for example "All Laps" next to "Current Lap". The Input and Misc pages already keep a position per chart.

The work grows with every lap and runs on the thread that draws the window. I did not measure it.

**Fix:** keep the built points and add only new samples, as the Input and Misc pages do.

<a id="qt-21"></a>

### QT-21 · Low · While playback is paused, following a driver on the map does nothing

**Basis:** Code · **Where:** [TrackMapWidget.cpp:254-266](../qt_frontend/src/components/TrackMapWidget.cpp#L254-L266), [TrackMapWidget.cpp:1198-1209](../qt_frontend/src/components/TrackMapWidget.cpp#L1198-L1209), [TrackMapWidget.cpp:1351-1373](../qt_frontend/src/components/TrackMapWidget.cpp#L1351-L1373)

Choosing a driver to follow, another zoom, or clearing the choice only stores the value. The map is redrawn when new positions arrive, and the camera moves 12% of the way at each redraw. When playback is paused no positions come, so nothing happens until you press play. Electron redraws all the time and moves at once.

**Fix:** ask for a frame when the choice changes, and keep asking until the camera has arrived.

<a id="qt-22"></a>

### QT-22 · Low · With two files, the second file's brake temperatures use the tyre colours

**Basis:** Code · **Where:** [TyreCardsWidget.cpp:658-690](../qt_frontend/src/components/TyreCardsWidget.cpp#L658-L690), [TyreCardsWidget.cpp:616-625](../qt_frontend/src/components/TyreCardsWidget.cpp#L616-L625)

The small second value in the tyre cards colours surface, core and brakes with the tyre scale. Brakes run at several hundred degrees, so the second file's brakes always look badly overheated next to the first file's, which use the brake scale. The second file's wear has no colour at all, where Electron colours it.

**Fix:** use `brakeTempColor` for the brakes and `wearPctColor` for the wear.

<a id="qt-24"></a>

### QT-24 · Low · A safety car notice that had to wait in the queue can stay on screen for good

**Basis:** Code · **Where:** [ToastHost.cpp:20-36](../qt_frontend/src/components/ToastHost.cpp#L20-L36), [Toast.cpp:1259-1306](../qt_frontend/src/components/Toast.cpp#L1259-L1306), [Toast.cpp:1342-1351](../qt_frontend/src/components/Toast.cpp#L1342-L1351)

At most four notices are on screen; the rest wait in a queue. If the safety car notice is still waiting when the safety car phase ends or changes, `hide()` marks it as "fading out" but does not take it out of the queue.

It appears later, when the safety car is long gone. It has no time limit, the app no longer knows about it, and its × does nothing because the "fading out" mark is still set. It stays until the app is closed and uses one of the four places. This needs a burst of notices, so it is most likely in fast playback.

**Fix:** when a notice that is not on screen is hidden, remove it from the queue and delete it.

<a id="qt-25"></a>

### QT-25 · Low · After a race that ends behind the safety car, the notice stays up

**Basis:** Code · **Where:** [MainWindow.cpp:2552-2574](../qt_frontend/src/MainWindow.cpp#L2552-L2574), [MainWindow.cpp:2872-2882](../qt_frontend/src/MainWindow.cpp#L2872-L2882)

At the end of a live session the events list is emptied and the safety car notice is worked out again. With no event left it falls back to the status in the last session packet. That packet is not cleared at this point, so if the race finished behind the safety car the notice stays, or comes back, until the next session sends its first packet.

**Fix:** clear the last session data, or skip the status, when the session has ended.

<a id="qt-26"></a>

### QT-26 · Low · The listening address is not checked, and the reason for a failure disappears after 2.5 seconds

**Basis:** Code · **Where:** [SettingsDialog.cpp:1730-1743](../qt_frontend/src/components/SettingsDialog.cpp#L1730-L1743), [SettingsDialog.cpp:1824-1836](../qt_frontend/src/components/SettingsDialog.cpp#L1824-L1836), [SettingsDialog.cpp:1643-1651](../qt_frontend/src/components/SettingsDialog.cpp#L1643-L1651)

"Apply & Restart" stays enabled whatever is typed in "Listen on". A space before or after the address is passed on as it is, although the forwarding addresses are trimmed and first-time setup checks and trims this same field. If the listener then fails, the message is shown for 2.5 seconds and the page goes back to its normal text, while the app receives nothing.

**Fix:** trim and check the address like the forwarding ones, and keep an error on screen until the next change.

<a id="qt-28"></a>

### QT-28 · Low · The Analysis chart works out all its metrics at every refresh, not just the chosen ones

**Basis:** Code · **Where:** [AnalyzeChart.cpp:137-148](../qt_frontend/src/components/AnalyzeChart.cpp#L137-L148), [AnalyzeChart.cpp:192-222](../qt_frontend/src/components/AnalyzeChart.cpp#L192-L222)

At each refresh, `refresh()` collects both laps' samples for all 38 metrics, looks up the track distance of each sample, and copies each result into two or three chart lines. Only the metrics in the list are ever shown, usually a handful. `fitYAxes()` then goes over every axis again. In Follow Playback this happens at every chart frame, while only the last few samples are new.

**Fix:** skip a metric that is neither in the list nor part of a visible combined tyre row, and clear its lines once when it is removed.

<a id="qt-29"></a>

### QT-29 · Low · Braking Zones: clicking the first zone does nothing, because it is already selected

**Basis:** Code · **Where:** [AnalysisBrakingZones.cpp:110-113](../qt_frontend/src/components/analysis/AnalysisBrakingZones.cpp#L110-L113), [AnalysisBrakingZones.cpp:166-216](../qt_frontend/src/components/analysis/AnalysisBrakingZones.cpp#L166-L216)

The panel selects the first zone by itself when it is filled, without moving the cursors. The map and the graph cursors move only when the selection changes. So a click on the first zone, or a second click on any zone after the cursors have moved elsewhere, has no effect. In Electron every click moves the cursors.

**Fix:** react to `itemClicked` as well as to a changed selection.

<a id="qt-31"></a>

### QT-31 · Low · Some differences from Electron are still there, although the gap list says parity is done

**Basis:** Code · **Where:** [QT_FRONTEND_REMAINING_GAPS.md:3](QT_FRONTEND_REMAINING_GAPS.md#L3), [TyresPage.cpp:199-203](../qt_frontend/src/components/TyresPage.cpp#L199-L203), [ChartView.cpp:2725](../qt_frontend/src/components/ChartView.cpp#L2725), [ChartView.cpp:2768](../qt_frontend/src/components/ChartView.cpp#L2768), [AnalysisPage.cpp:1247-1259](../qt_frontend/src/components/analysis/AnalysisPage.cpp#L1247-L1259), [InputChartsWidget.cpp:61-65](../qt_frontend/src/components/InputChartsWidget.cpp#L61-L65), [ToastHost.cpp:16](../qt_frontend/src/components/ToastHost.cpp#L16)

The list's first line says Qt now matches Electron one to one. I compared some of its points with today's code. These are still open:

- **Tyre allocation:** the lap time difference is also shown for the fitted set and for sets you can no longer use. Electron and Android show it only for sets you can still fit ([TyresPanel.tsx:157](../electron-frontend/src/renderer/src/components/TyresPanel.tsx#L157)).
- **Analysis graphs:** the double-clicks are the other way round. In Electron, the left button shows that point on the map and the right button resets the zoom ([AnalyzeTimeChart.tsx:738-740](../electron-frontend/src/renderer/src/components/charts/AnalyzeTimeChart.tsx#L738-L740)). In Qt, the left button resets and the right one shows the point.
- **Analysis during a live session:** the running time of the current lap is always "—". The page is only told the time during playback.
- **Input charts:** pedals and steering are shown as 0.45, where Electron says 45%.
- **Empty charts** show empty axes. Electron says "No data".
- **Race notices:** up to four are on screen at once. Electron shows them one after the other.
- **Title bar:** there is no label with the session type.

The tyre set status and the width of the Session page's sidebar are also on the list. They have their own entries here ([ELE-24](#ele-24), [QT-19](#qt-19)). I did not check the list's smaller visual points.

**Fix:** the first three are worth changing. For the others, note in the list which ones are meant to stay.

<a id="qt-32"></a>

### QT-32 · Low · Removing the Qt app leaves recordings without a program to open them

**Basis:** Code · **Where:** [installer.nsi:175-178](../qt_frontend/installer.nsi#L175-L178), [installer.nsi:183-193](../qt_frontend/installer.nsi#L183-L193), [portable.nsi:22](../qt_frontend/portable.nsi#L22)

Both desktop apps register themselves for `.tnrd` files. The Qt installer takes the file type over without remembering who had it, and does so again at every self-update. When Qt is removed, the uninstaller deletes the registration instead of giving it back. Windows then no longer knows what to do with a recording, even if Electron is still installed.

The portable version has a related gap: it starts the app without passing on the file it was given. "Open with" and dropping a recording on it both open an empty window.

**Fix:** remember the earlier value and put it back when Qt is removed, leave the file type alone during `/UPDATE`, and pass the arguments on in the portable version.

<a id="qt-15"></a>

### QT-15 · Info · Small clean-ups in the Qt app

**Basis:** Code · **Where:** [MainWindow.cpp:331-338](../qt_frontend/src/MainWindow.cpp#L331-L338), [MainWindow.cpp:594-597](../qt_frontend/src/MainWindow.cpp#L594-L597), [MainWindow.cpp:991](../qt_frontend/src/MainWindow.cpp#L991), [MainWindow.cpp:2985](../qt_frontend/src/MainWindow.cpp#L2985), [PlaybackController.cpp:113](../qt_frontend/src/PlaybackController.cpp#L113), [Diagnostics.cpp:331-338](../qt_frontend/src/Diagnostics.cpp#L331-L338), [OverviewPage.cpp:354-425](../qt_frontend/src/components/OverviewPage.cpp#L354-L425), [TelemetryChart.cpp](../qt_frontend/src/TelemetryChart.cpp), [SessionPage.cpp:74-107](../qt_frontend/src/components/SessionPage.cpp#L74-L107), [SessionPage.cpp:455-457](../qt_frontend/src/components/SessionPage.cpp#L455-L457), [SessionPage.cpp:1151-1155](../qt_frontend/src/components/SessionPage.cpp#L1151-L1155)

- F7 and Shift+F7 (website screenshots) are active in release builds.
- The open dialog says "if you have an session right now with the game", as in Electron.
- A car without a name is "Car 5" in the driver picker and "Car 6" in the lap times window, because only one of them counts from 1.
- `fmtTime` can print "0:60.000".
- Handing a file to a maximised window that is minimised brings it back un-maximised (`showNormal()`).
- `appendLine` in `Diagnostics.cpp` checks its "already handling a message" flag after taking a lock that the same thread may hold, so the flag cannot prevent the hang it is there for.
- The crash handler saves the recording, which needs the engine's lock. If the crash happened while the engine held it, the app hangs instead of closing (not tested).
- `TelemetryChart.cpp` still has the code for the old chart modes, and the Overview page builds the old mode bar, hides it, and refills its lap list at every new lap.
- The Analyze entries in the "⋯" menu are not disabled when they do nothing.
- On the Session page, marshal zones without a flag and the lines between events are drawn in faint white, so they cannot be seen in the light theme.
- The name in an event line is fixed when the line is added. An event that comes before the driver list stays "Car 3".
- The Strategy page and the Analysis tooltip can show "1:60.0", because the tenths are rounded after the minutes are split off ([StrategyPage.cpp:36-41](../qt_frontend/src/components/StrategyPage.cpp#L36-L41)). Electron has the same in `StrategyPanel.tsx` and in the lap-synced time.
- On the Power page, values without a colour of their own keep the old theme's text colour after a theme change until the next row arrives, so they are hard to read while playback is paused ([PowerPage.cpp:323-334](../qt_frontend/src/components/PowerPage.cpp#L323-L334)).
- In Edit Map, a negative angle cannot be typed: the box is rewritten to 0–360 after the first digit ([EditMapDialog.cpp:98-99](../qt_frontend/src/components/EditMapDialog.cpp#L98-L99)).
- "Detected format" in Settings is read once, when the window opens ([SettingsDialog.cpp:1507-1511](../qt_frontend/src/components/SettingsDialog.cpp#L1507-L1511)).
- Every theme change runs `setTheme` twice, once for the button that is switched off ([SettingsDialog.cpp:515-523](../qt_frontend/src/components/SettingsDialog.cpp#L515-L523)).
- The Strategy page shows its "working" bar without end when no session is open ([StrategyPage.cpp:234-246](../qt_frontend/src/components/StrategyPage.cpp#L234-L246)).
- The `ToggleButton` class is copied into seven layout dialogs.
- `Toast.cpp` looks for its icons next to its own source file, so the developer's folder path is stored in the program ([Toast.cpp:1855-1858](../qt_frontend/src/components/Toast.cpp#L1855-L1858)).
- Background tasks test a `QPointer` on a worker thread and then use it. If the page is closed at that moment, the program can crash ([AnalysisPage.cpp:1466-1484](../qt_frontend/src/components/analysis/AnalysisPage.cpp#L1466-L1484); the same pattern is in `SetupUi.h` and `PcAddressList`).

<a id="qt-30"></a>

### QT-30 · Info · More small clean-ups in Qt

**Basis:** Code · **Where:** [ConnectionCheck.cpp:285](../qt_frontend/src/components/ConnectionCheck.cpp#L285), [TyresPage.cpp:581](../qt_frontend/src/components/TyresPage.cpp#L581)

- The connection check says "Nothing received yet." also when packets did arrive and then stopped.
- The tyre tables of the first recording are rebuilt for every tyre row. Those of the second are rebuilt only when something changed.
- The Breeze build says, in a comment and in the message it prints, that the finished style is in `lib/qt6/plugins/styles`. It is in `lib/plugins/styles`, where the app takes it from ([CMakeLists.txt:205](../qt_frontend/breeze_stack/CMakeLists.txt#L205), [CMakeLists.txt:416](../qt_frontend/CMakeLists.txt#L416)).

## Android app

Covers all of the Android code: the native bridge, the sources, pairing, recordings, every page, the background service, updates, tests, resources and build scripts.

<a id="and-01"></a>

### AND-01 · High · Choosing a recordings folder during a session deletes the recording in progress

**Basis:** Code · **Where:** [TelemetryController.kt:907-919](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L907-L919), [RecordingStorage.kt:94-115](../android_frontend/app/src/main/java/com/nogoat/tracknrace/RecordingStorage.kt#L94-L115), [RecordingStorage.kt:149](../android_frontend/app/src/main/java/com/nogoat/tracknrace/RecordingStorage.kt#L149), [TnrdWriter.cpp:822-823](../protocol_parser_library/src/TnrdWriter.cpp#L822-L823)

Picking a folder in Settings or in first-time setup moves every `.tnrd` file out of the app's own folder: copy, then delete. The recording being written is in that folder under its final name, so it is moved too. Android lets an open file be deleted, and the writer carries on writing to a file that no longer has a name.

The copy holds the session up to that moment. Everything after it is lost, and the app says "Moved 1 recording".

It is easy to hit: switch recording on during a session, then pick the folder on the same page. The session goes on while the picker is open, because the background service takes over.

**Fix:** leave out the file being recorded, and move it once it is finished.

<a id="and-02"></a>

### AND-02 · Medium · The phone does not notice that the desktop has gone

**Basis:** Code · **Where:** [PairedTelemetryClient.kt:337](../android_frontend/app/src/main/java/com/nogoat/tracknrace/PairedTelemetryClient.kt#L337), [PairedTelemetryClient.kt:636-648](../android_frontend/app/src/main/java/com/nogoat/tracknrace/PairedTelemetryClient.kt#L636-L648)

The connection to the desktop has no ping and no read time limit. If the PC sleeps, crashes or drops off the network, nothing tells the phone. It stays "Connected" with the last values frozen on the screen. It does not reconnect, and it does not look for the desktop's new address, because both start only after the connection has ended.

This is probably one cause of the known trouble after an address change.

**Fix:** set `pingInterval` on the HTTP client. The desktop already answers those pings ([PairServer.cpp:1707-1710](../protocol_parser_library/src/PairServer.cpp#L1707-L1710)).

<a id="and-03"></a>

### AND-03 · Medium · A failed pairing attempt leaves the phone listening to nothing

**Basis:** Code · **Where:** [TelemetryController.kt:1259-1273](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L1259-L1273), [TelemetryController.kt:1120-1127](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L1120-L1127)

Starting to pair stops the UDP listener, ends a recording in progress, and closes an open recording or the saved desktop's connection. If pairing then fails (wrong code, refused, timed out), the app shows the message and stops there. The previous source is not started again.

With Direct UDP there is no "Reconnect" card either. The phone receives nothing until you leave the app and come back, or choose a source again.

**Fix:** restart the configured source when pairing fails.

<a id="and-04"></a>

### AND-04 · Medium · Leaving the app can keep the phone awake with nothing to listen to

**Basis:** Code · **Where:** [TelemetryController.kt:182-213](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L182-L213), [TelemetryController.kt:254-262](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L254-L262), [TelemetryController.kt:290-311](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L290-L311)

When you leave the app, a background service keeps listening and holds a wake lock and a Wi-Fi lock. Coming back does not release them, and neither does opening a recording.

So: leave once, come back, open a recording, leave again. Nothing is being received, but the processor and Wi-Fi stay on until you tap Stop in the notification. If notifications were refused, that button is not there.

**Fix:** release both locks while the app is on the screen or a recording is open. Take them again when there is something to receive.

<a id="and-05"></a>

### AND-05 · Medium · "Nearby desktops" stays empty after the phone was locked

**Basis:** Code · **Where:** [TelemetryController.kt:182-202](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L182-L202), [PairingPage.kt:58](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/PairingPage.kt#L58)

Locking the phone or leaving the app stops the search for desktops. On return the search is started by the last line of `onHostStart`, which returns earlier when a recording is open or when the phone is listening to the game. The second is the default.

Locking the phone while walking to the PC is enough. The page then shows "Searching on this network…" for good, and a code cannot be used because there is no desktop to pick. Scanning the QR code still works. First-time setup has the same problem.

**Fix:** restart the search before the early returns.

<a id="and-24"></a>

### AND-24 · Medium · Analysis charts cut off ride height and MGU-K harvest

**Basis:** Proven · **Where:** [AnalysisMetrics.kt:102-111](../android_frontend/app/src/main/java/com/nogoat/tracknrace/AnalysisMetrics.kt#L102-L111), [AnalysisChart.kt:1147](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AnalysisChart.kt#L1147), [graphSections.ts:130-135](../electron-frontend/src/renderer/src/lib/graphSections.ts#L130-L135)

The phone's Analysis page has other axis limits than the desktop: ride height -2 to 20 mm (desktop 0 to 50), harvest 0 to 2,000 kJ (4,000 or 8,000) and engine power 0 to 1,000 kW (500). On the desktop these axes also grow when a value is higher. On the phone they never do, and everything above the top is drawn as a flat line along the edge.

I compared this with the São Paulo capture in `tools`. The player's MGU-K harvest reaches 6,000 kJ per lap and is above 2,000 kJ in 70% of the samples. The front ride height is above 20 mm in 52% of them, the rear in 62%. Tyre temperatures above 125 °C and brake temperatures above 1,250 °C are cut off too. The number beside the chart's name is right.

**Fix:** use the desktop's limits and let those axes grow, as the phone's own Charts page does ([GraphsPage.kt:1431](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/GraphsPage.kt#L1431)).

<a id="and-25"></a>

### AND-25 · Medium · Trends: after changing a chart's range, touching it reads the wrong lap

**Basis:** Code · **Where:** [GraphsPage.kt:1220](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/GraphsPage.kt#L1220), [GraphsPage.kt:1267-1292](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/GraphsPage.kt#L1267-L1292)

A lap chart on Trends starts with the current stint. After you choose All Laps, your finger is still matched against the stint's laps: earlier laps cannot be read, and the marker is not under your finger. It stays that way until you open another page.

The touch code is tied to the chart's name only, so it keeps using the list of laps it started with.

**Fix:** `pointerInput(spec.id, window)`.

<a id="and-26"></a>

### AND-26 · Medium · "Places gained" is wrong after changing driver, and disappears after opening another page

**Basis:** Code · **Where:** [DashboardPage.kt:1976-1978](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DashboardPage.kt#L1976-L1978), [TelemetryStore.kt:1056-1072](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryStore.kt#L1056-L1072)

The start position is the position seen on lap 1 while the Dashboard is open. It is not forgotten when the driver changes, so a new driver's position is compared with the previous driver's start for the rest of the race. It is lost when you open another page, and it is never found if the Dashboard was not open on lap 1.

The game sends every car's grid position with each lap packet, but the library does not pass it on.

**Fix:** send the grid position from the library and use that.

<a id="and-27"></a>

### AND-27 · Medium · The hard tyre cannot be read on the Tyres page in the light theme

**Basis:** Code · **Where:** [TyresPage.kt:538-539](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/TyresPage.kt#L538-L539), [TyresPage.kt:597-600](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/TyresPage.kt#L597-L600), [TimingPage.kt:613-621](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/TimingPage.kt#L613-L621)

The name of a hard tyre is written in near-white (`#ECEFF1`) on the light background. The Timing page had the same problem and solved it: its `tyreTextColor` uses black there.

**Fix:** use `tyreTextColor` on the Tyres page too.

<a id="and-06"></a>

### AND-06 · Low · The driver list is offered for recordings with one driver

**Basis:** Code · **Where:** [TrackNRaceApp.kt:721](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TrackNRaceApp.kt#L721), [AppShell.tsx:343-347](../electron-frontend/src/renderer/src/app/AppShell.tsx#L343-L347)

The menu lets you pick a driver for every recording on the phone. Recordings before V6 hold one driver, and their readers ignore the choice, so nothing happens. A V6 recording saved for one driver does not hold the others' data either.

Electron hides the selector for the first kind and disables it for the second.

**Fix:** use the same two rules.

<a id="and-07"></a>

### AND-07 · Low · The pairing QR is refused when the phone's clock is ahead

**Basis:** Code · **Where:** [TelemetryController.kt:1011](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L1011)

The QR says when it expires, and the phone compares that with its own clock. A code lasts two minutes, so a phone whose clock is more than two minutes ahead of the PC's refuses every code as expired. The desktop checks the time itself.

**Fix:** drop the phone's check.

<a id="and-08"></a>

### AND-08 · Low · A restored backup gives two phones the same identity

**Basis:** Code · **Where:** [AndroidManifest.xml:22](../android_frontend/app/src/main/AndroidManifest.xml#L22), [PairedTelemetryClient.kt:586-597](../android_frontend/app/src/main/java/com/nogoat/tracknrace/PairedTelemetryClient.kt#L586-L597)

Android's backup is on, without rules about what to leave out, so the phone's pairing id is copied to a new phone. The desktop keeps one entry per id. Pairing the new phone therefore replaces the old one, which is then refused and forgets the desktop.

The backup also covers the recordings in the app's folder. Android stops backing up an app above 25 MB, so a few recordings also end the backup of the settings.

**Fix:** leave the id and the recordings out with backup rules.

<a id="and-09"></a>

### AND-09 · Low · One failed key read forgets the paired desktop

**Basis:** Code · **Where:** [PairingStore.kt:166-179](../android_frontend/app/src/main/java/com/nogoat/tracknrace/PairingStore.kt#L166-L179), [PairingStore.kt:74-82](../android_frontend/app/src/main/java/com/nogoat/tracknrace/PairingStore.kt#L74-L82)

The saved pairing is encrypted with a key that Android keeps. If reading it fails for any reason, even a passing one, the app deletes the pairing and switches to Direct UDP. The comment shows that only a restored backup was meant.

**Fix:** delete it only when the key is missing or the data does not verify.

<a id="and-10"></a>

### AND-10 · Low · Removing a folder can cut off the recordings folder

**Basis:** Code · **Where:** [RecordingLibrary.kt:69-79](../android_frontend/app/src/main/java/com/nogoat/tracknrace/RecordingLibrary.kt#L69-L79), [RecordingStorage.kt:60-72](../android_frontend/app/src/main/java/com/nogoat/tracknrace/RecordingStorage.kt#L60-L72)

The folders to search and the folder recordings are moved to can be the same one, and they then share one Android permission. Removing the folder from the search gives up that permission for both, and so does going back to the app's own folder. The recordings then disappear from the list without a message.

**Fix:** give up the permission only when neither uses the folder.

<a id="and-11"></a>

### AND-11 · Low · Moving recordings stops at the first problem and tells nobody

**Basis:** Code · **Where:** [RecordingStorage.kt:117-172](../android_frontend/app/src/main/java/com/nogoat/tracknrace/RecordingStorage.kt#L117-L172), [TelemetryController.kt:1275-1282](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L1275-L1282)

When the app stops listening in the background, finished recordings are moved to the chosen folder, oldest first. The first failure ends the loop, so one file that cannot be moved holds back every newer one, each time. No message is shown.

The move also starts after the background service has ended. Android may then stop the app halfway through a copy, which leaves a partial file in the folder.

**Fix:** go on with the next file, report the failure when the app is next open, and finish the move before the service ends.

<a id="and-12"></a>

### AND-12 · Low · A recording error is shown as a lost source

**Basis:** Code · **Where:** [TelemetryStore.kt:1047-1052](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryStore.kt#L1047-L1052), [TelemetryController.kt:799-812](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L799-L812)

A failed write sets the source to "error" although the phone still receives the game. While it says so, charts are not filled in from the session's history. The next return to the app also restarts the listener, which drops the session kept in memory.

**Fix:** keep recording errors separate from the state of the source.

<a id="and-13"></a>

### AND-13 · Low · A short connection drop clears the laps chosen on the phone

**Basis:** Code · **Where:** [PairedTelemetryClient.kt:886](../android_frontend/app/src/main/java/com/nogoat/tracknrace/PairedTelemetryClient.kt#L886), [AnalysisController.kt:511-540](../android_frontend/app/src/main/java/com/nogoat/tracknrace/AnalysisController.kt#L511-L540), [GraphsController.kt:543-552](../android_frontend/app/src/main/java/com/nogoat/tracknrace/GraphsController.kt#L543-L552)

Every reconnect resets the driver list. With a recording open on the desktop, Analysis and Graphs take that for a new recording and clear the chosen laps and the laps already fetched.

**Fix:** clear them only when the desktop reports another recording.

<a id="and-14"></a>

### AND-14 · Low · A lap stays marked invalid on Trends after a flashback undid it

**Basis:** Code · **Where:** [GraphHistory.kt:557](../android_frontend/app/src/main/java/com/nogoat/tracknrace/GraphHistory.kt#L557), [GraphHistory.kt:375-391](../android_frontend/app/src/main/java/com/nogoat/tracknrace/GraphHistory.kt#L375-L391)

The mark is set when a lap becomes invalid and is never removed. A flashback to before that moment removes the later samples but not the mark.

**Fix:** remember when the lap became invalid, and clear the mark when the flashback goes back past it.

<a id="and-15"></a>

### AND-15 · Low · Chart memory is kept after you leave the page

**Basis:** Code · **Where:** [GraphHistory.kt:350-369](../android_frontend/app/src/main/java/com/nogoat/tracknrace/GraphHistory.kt#L350-L369)

Switching off a chart's history sets its length to zero but keeps its arrays for as long as the app runs. My estimate for tyre temperatures after a long race on All Laps is about 29 MB.

**Fix:** drop the arrays when the history is switched off.

<a id="and-16"></a>

### AND-16 · Low · The driver list is out of order on most pages

**Basis:** Code · **Where:** [TrackNRaceApp.kt:823-829](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TrackNRaceApp.kt#L823-L829)

The list is sorted by race position. Positions arrive only while the Dashboard or Timing is open, and every jump in the recording clears them. On the other pages the drivers appear in the game's internal order, without positions.

**Fix:** ask for the timing rows while the list is open.

<a id="and-17"></a>

### AND-17 · Low · The holder of the fastest lap is missing or old on Timing when paired

**Basis:** Code · **Where:** [TrackNRaceApp.kt:455](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TrackNRaceApp.kt#L455), [PairedTelemetryClient.kt:91-98](../android_frontend/app/src/main/java/com/nogoat/tracknrace/PairedTelemetryClient.kt#L91-L98), [DriverLapsSheet.kt:110](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DriverLapsSheet.kt#L110)

A driver's list of laps shows the best lap in purple when that driver holds the fastest lap. The app finds the holder in the race events, and on a paired phone only the Session tab asks for those. In a live session, Timing therefore has no holder, or the one from your last visit to the Session tab.

**Fix:** let Timing ask for race events too.

<a id="and-18"></a>

### AND-18 · Low · Right after pairing, the menu shows the connection as lost

**Basis:** Code · **Where:** [TelemetryController.kt:1134](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L1134), [AppMenuSheet.kt:176-188](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AppMenuSheet.kt#L176-L188), [FirstTimeSetup.kt:1239](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/FirstTimeSetup.kt#L1239), [TrackNRaceApp.kt:200](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TrackNRaceApp.kt#L200)

A normal connection reports "connected", but a new pairing reports "paired", and not every page knows both words. Until the next reconnect, the menu shows the desktop's name in red with a Reconnect button, and first-time setup says "Connecting to" instead of "Connected to".

The moving picture for "data is on its way" has the opposite problem: it checks for "paired" only, so on a normal connection it never shows.

**Fix:** report "connected" after a new pairing too, and check for that word everywhere.

<a id="and-19"></a>

### AND-19 · Low · First-time setup accepts ports that Android does not allow

**Basis:** Code · **Where:** [FirstTimeSetup.kt:969](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/FirstTimeSetup.kt#L969), [UdpPage.kt:46-47](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/UdpPage.kt#L46-L47)

Setup accepts any UDP port from 1. The UDP page starts at 1024, because Android keeps the lower ones from apps. A lower port entered in setup is saved and then fails to open.

**Fix:** use the same limit in both.

<a id="and-20"></a>

### AND-20 · Low · Pairing with two recordings open leaves the second one on the pages

**Basis:** Code · **Where:** [TelemetryController.kt:1259-1273](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L1259-L1273)

Starting to pair closes the first recording but not the second. Its file stays open, and pages that check only for a second recording keep showing it. Every other change of source closes both.

**Fix:** close the second recording first, as `restartConfiguredSource` does.

<a id="and-21"></a>

### AND-21 · Low · An old message can appear again

**Basis:** Code · **Where:** [TrackNRaceApp.kt:242-244](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TrackNRaceApp.kt#L242-L244), [TelemetryStore.kt:1156-1158](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryStore.kt#L1156-L1158)

The last message is never cleared, and it outlives the window. When Android closes the window to free memory while the background service keeps the app alive, opening the app shows the message again.

**Fix:** clear the message once it has been shown.

<a id="and-22"></a>

### AND-22 · Low · The second recording can start out empty

**Basis:** Unconfirmed · **Where:** [native_bridge.cpp:704](../android_frontend/app/src/main/cpp/native_bridge.cpp#L704), [TelemetryController.kt:492-530](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L492-L530)

The native side starts sending the second recording's data as soon as it has opened. The app drops what arrives before it has noted the file, and then clears that recording's store. If the first batch, which carries the driver names and the chart history, arrives in that time, the second recording stays blank or without names until the next jump.

This depends on timing. To confirm it, open a second recording on a phone with the first one paused, several times.

**Fix:** open the second recording switched off, and switch it on when the store is ready.

<a id="and-28"></a>

### AND-28 · Low · A long lap name closes the app on the Analysis map

**Basis:** Code · **Where:** [AnalysisMap.kt:661-664](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AnalysisMap.kt#L661-L664), [AnalysisMap.kt:2115-2118](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AnalysisMap.kt#L2115-L2118), [AnalysisLapSheet.kt:467](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AnalysisLapSheet.kt#L467)

The map writes each lap's full name on a label and keeps the label inside the map with `coerceIn`. If the label is wider than the map, the lower limit is above the upper one. `coerceIn` then throws, and the app ends while drawing.

A name can have 40 letters. By my estimate that is about 250 dp at the normal text size. In landscape the map can be as narrow as 270 dp, so capitals or a slightly larger text size are enough. The name and the view are saved, so the app closes again when you go back.

A map less than about 20 dp high would do the same. I could not check whether a small split-screen window gets there.

**Fix:** limit the label to the map's width and shorten the name with an ellipsis.

<a id="and-29"></a>

### AND-29 · Low · After a jump, the playback slider goes back until the jump is done

**Basis:** Code · **Where:** [PlayerBar.kt:83-92](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/PlayerBar.kt#L83-L92), [PlayerBar.kt:219-224](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/PlayerBar.kt#L219-L224), [PlayerBar.kt:311](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/PlayerBar.kt#L311), [TelemetryController.kt:664-669](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L664-L669)

The slider follows the engine's position on every frame. Letting go sends the jump, but the engine reports the new position only when the jump is finished, so the handle first returns to the old place. The ±5 s buttons count from that same old position, so two quick taps can work as one.

**Fix:** keep the chosen place, and count from it, until the engine has reached it.

<a id="and-30"></a>

### AND-30 · Low · The gap trend compares two different cars after an overtake

**Basis:** Code · **Where:** [DashboardPage.kt:1986-1998](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DashboardPage.kt#L1986-L1998)

The Dashboard shows how much the gaps ahead and behind changed over the last lap. It keeps the gap at the start of the lap, but not whose gap it was. After an overtake it subtracts the gap to one car from the gap to another.

The first trend and the first "Save … kg/lap" after you open the page also cover only part of a lap.

**Fix:** keep the car's number with the gap, and skip the first, partial lap.

<a id="and-31"></a>

### AND-31 · Low · Changing driver shows alerts for things that happened long ago

**Basis:** Code · **Where:** [DashboardPage.kt:2075-2092](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DashboardPage.kt#L2075-L2092), [DashboardPage.kt:2111-2117](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DashboardPage.kt#L2111-L2117)

The alerts "Lap invalid", "Best lap" and "Lap" compare the new values with the previous ones without checking that both belong to the same driver. If you pick a driver who is a lap ahead, or whose best lap is quicker, that old lap is announced as if it had just been set. A jump forward in a recording does the same for "Lap". Brake bias and fuel are already protected against this.

**Fix:** show no alert right after a driver change or a jump.

<a id="and-32"></a>

### AND-32 · Low · With two recordings open, landscape shows only the first on some pages

**Basis:** Code · **Where:** [DashboardPage.kt:301-302](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DashboardPage.kt#L301-L302), [DashboardSession.kt:103](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DashboardSession.kt#L103), [GraphsPage.kt:1155-1157](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/GraphsPage.kt#L1155-L1157)

In portrait, Drive, Session and Trends show both recordings. In landscape they show the first one only, without saying so. The parity ledger lists these as done ([frontends_parity.md:35](frontends_parity.md#L35), [frontends_parity.md:40](frontends_parity.md#L40)).

**Fix:** show the second one too, or note in the ledger that landscape leaves it out on purpose.

<a id="and-33"></a>

### AND-33 · Low · F2 tyres have no colours on the phone, and no name in some places

**Basis:** Code · **Where:** [TimingPage.kt:623-626](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/TimingPage.kt#L623-L626), [TyresPage.kt:597-600](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/TyresPage.kt#L597-L600), [DashboardPage.kt:2233](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DashboardPage.kt#L2233), [AnalysisLapSheet.kt:532-540](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AnalysisLapSheet.kt#L532-L540)

F2 cars have their own tyre codes. Timing and Tyres show those tyres without a colour, the Dashboard shows a dash, and the lap list in Analysis shows the bare number, such as "11". Electron, Qt and the phone's own Strategy tab know them ([DashboardStrategy.kt:664-679](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DashboardStrategy.kt#L664-L679)).

**Fix:** use one shared function for tyre names and colours in the whole phone app.

<a id="and-34"></a>

### AND-34 · Low · Live lap charts copy the whole lap several times for each new sample

**Basis:** Code · **Where:** [GraphHistory.kt:600-613](../android_frontend/app/src/main/java/com/nogoat/tracknrace/GraphHistory.kt#L600-L613), [GraphsPage.kt:2387-2420](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/GraphsPage.kt#L2387-L2420), [GraphsPage.kt:2511](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/GraphsPage.kt#L2511), [GraphsPage.kt:2659](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/GraphsPage.kt#L2659)

In a live session, `liveLapTrace` makes a new copy of a lap each time it is called. Each chart calls it for the current lap and for the comparison lap, once for the drawing and once for the numbers above it. That is four copies per chart for every new sample, and 12 on Inputs. Near the end of a 90-second lap at 60 Hz I calculate about 90 MB of copies per second there. I did not measure it.

**Fix:** keep the copy until a new sample arrives. A finished lap never changes, so its copy can stay.

<a id="and-35"></a>

### AND-35 · Low · The second recording's lap can be missing for up to 15 seconds

**Basis:** Code · **Where:** [GraphsController.kt:245-256](../android_frontend/app/src/main/java/com/nogoat/tracknrace/GraphsController.kt#L245-L256), [GraphsController.kt:652-660](../android_frontend/app/src/main/java/com/nogoat/tracknrace/GraphsController.kt#L652-L660)

The phone keeps the last four laps it received from the second recording. When one is dropped, the note that it was already asked for stays. If you go back to that lap within 15 seconds of the request, it is not asked for again and its faded line is missing until the time is over. For the first recording that note is removed.

**Fix:** remove the note when the lap arrives.

<a id="and-36"></a>

### AND-36 · Low · With two recordings open, the player is rebuilt on every frame

**Basis:** Code · **Where:** [MergedPlayer.kt:84](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/MergedPlayer.kt#L84), [MergedPlayer.kt:173](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/MergedPlayer.kt#L173), [MergedPlayer.kt:326](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/MergedPlayer.kt#L326)

The position changes on every frame and is meant to be read only while drawing. Both forms of this player also read it to find the lap number, which rebuilds the whole player on each frame while playing.

**Fix:** wrap the lap in `derivedStateOf`, so that only a new lap rebuilds it.

<a id="and-37"></a>

### AND-37 · Low · Temperature colours on the Dashboard differ from the desktop's

**Basis:** Code · **Where:** [DashboardPage.kt:2202-2215](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DashboardPage.kt#L2202-L2215), [CardColors.cpp:44-47](../protocol_parser_library/src/CardColors.cpp#L44-L47)

Tyres are blue below 80 °C, green up to 105, yellow up to 120 and red above. The library's limits, which the desktop uses, are 60, 80, 110 and 130. For brakes the step at 400 °C is missing, although the comment says it is the library's scale.

**Fix:** use the library's scale.

<a id="and-38"></a>

### AND-38 · Low · Several recordings are marked as open in the list

**Basis:** Code · **Where:** [RecordingsSheet.kt:208](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/RecordingsSheet.kt#L208), [RecordingLibrary.kt:221](../android_frontend/app/src/main/java/com/nogoat/tracknrace/RecordingLibrary.kt#L221)

The list finds the open recording by its title. A title is the track and the session, such as "Monza · Race", so every race at that circuit gets the play symbol.

**Fix:** compare the file's key.

<a id="and-39"></a>

### AND-39 · Low · Unpacked copies of old recordings can stay on the phone

**Basis:** Code · **Where:** [TelemetryController.kt:142-148](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L142-L148), [TnrdReader.cpp:34-60](../protocol_parser_library/src/TnrdReader.cpp#L34-L60), [TelemetryController.kt:210-213](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L210-L213)

V1 to V3 recordings are unpacked to a temporary file, which is deleted when the recording is closed. If Android ends the app before that, which it often does with an app in the background, the file stays in the app's cache. Electron and Qt delete such leftovers at startup. The phone never does, so they add up until Android or the user clears the cache.

**Fix:** call `sweepStaleTempFiles()` when the app starts, as the desktops do. The comment at line 142 should say V1 to V3; V4 and V5 need no temporary file.

<a id="and-40"></a>

### AND-40 · Low · An APK checksum made on Windows fails the check on Linux

**Basis:** Proven · **Where:** [build-signed-apk.ps1:213-214](../android_frontend/build-signed-apk.ps1#L213-L214)

The script writes the `.sha256` file with a Windows line ending, although its comment says `sha256sum -c` can read it. I wrote a file with the same command and `sha256sum` 8.32 refused it, because it looks for a file whose name ends with the extra character. The checksum published with 1.7.0 does not have this problem.

**Fix:** end the line with a plain line feed: add it to the text and use `-NoNewline`.

<a id="and-41"></a>

### AND-41 · Low · A normal Windows path in `keystore.properties` breaks the signed build

**Basis:** Code · **Where:** [build.gradle:20-25](../android_frontend/app/build.gradle#L20-L25), [build-signed-apk.ps1:128-151](../android_frontend/build-signed-apk.ps1#L128-L151), [keystore.properties.example:9](../android_frontend/keystore.properties.example#L9)

Gradle reads this file as a Java properties file, where a backslash starts a special character. `C:\keys\tnr.jks` therefore loses its backslashes. The build script reads the same line as plain text, finds the key and asks for the passwords. Only then does the build fail, with a path that nobody typed.

**Fix:** say in the example file to write `C:/keys/tnr.jks`, or let Gradle use the path the script has already checked.

<a id="and-42"></a>

### AND-42 · Low · `build-and-run-release` needs the release key on Linux, but not on Windows

**Basis:** Code · **Where:** [build-and-run-release.sh:8](../android_frontend/build-and-run-release.sh#L8), [build-and-run.ps1:184-190](../android_frontend/build-and-run.ps1#L184-L190), [README.md:75-78](../android_frontend/README.md#L75-L78), [README.md:124-125](../android_frontend/README.md#L124-L125)

On Windows this script signs with Android's debug key, and the README says it always does. The Linux version asks for the release key and stops when there is none, so the command from the README does not work for a contributor. It also puts a build with the real signature on a phone.

Only the Linux version looks at the version number already on the phone. On Windows, a phone with a higher number refuses the new build.

**Fix:** use the debug key by default on both, with an option for the release key, and describe that in the README.

<a id="and-23"></a>

### AND-23 · Info · Small clean-ups in the Android app

**Basis:** Code · **Where:** [MainActivity.kt:30](../android_frontend/app/src/main/java/com/nogoat/tracknrace/MainActivity.kt#L30), [DashboardPage.kt:261](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DashboardPage.kt#L261)

- `MainActivity` keeps the screen on for the whole app, so the Dashboard's own rule (only while data comes in) does nothing. If you ever remove the first, add "connected" to the second, or a paired phone will go dark during a race.
- The notification says "Recording" whenever the switch is on, also while paired or after an error ([ListenerService.kt:110-138](../android_frontend/app/src/main/java/com/nogoat/tracknrace/ListenerService.kt#L110-L138)).
- A desktop that has gone never leaves the "Nearby desktops" list. On Android 14 and later, one that takes over 5 seconds to answer is dropped until the search starts again ([PairDiscovery.kt:94](../android_frontend/app/src/main/java/com/nogoat/tracknrace/PairDiscovery.kt#L94), [PairDiscovery.kt:167](../android_frontend/app/src/main/java/com/nogoat/tracknrace/PairDiscovery.kt#L167)).
- One unreadable message from the desktop shows an error although the connection is fine ([PairedTelemetryClient.kt:829](../android_frontend/app/src/main/java/com/nogoat/tracknrace/PairedTelemetryClient.kt#L829)).
- "Forget paired desktop" also closes an open recording ([TelemetryController.kt:1079-1084](../android_frontend/app/src/main/java/com/nogoat/tracknrace/TelemetryController.kt#L1079-L1084)).
- A recording whose details cannot be read is opened again at every search ([RecordingLibrary.kt:190](../android_frontend/app/src/main/java/com/nogoat/tracknrace/RecordingLibrary.kt#L190)).
- `RecordSchema` notes that its tables are loaded before they are, so a second thread can drop a batch at the start ([RecordRows.kt:26](../android_frontend/app/src/main/java/com/nogoat/tracknrace/RecordRows.kt#L26)).
- The update dialog cannot be closed while it waits for Android's install question. If that question is left unanswered, it stays on "Restarting…" ([UpdateDialog.kt:35-37](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/UpdateDialog.kt#L35-L37)).
- `formatLapSeconds` can show "1:60.000" for a time just under two minutes ([SessionModels.kt:306-311](../android_frontend/app/src/main/java/com/nogoat/tracknrace/SessionModels.kt#L306-L311)).
- `TrackNames` is a Kotlin copy of the library's table and has the same gaps as [LIB-18](#lib-18).
- Out-of-date comments: `native_bridge.cpp` says Android has no second-file mode ([native_bridge.cpp:1033](../android_frontend/app/src/main/cpp/native_bridge.cpp#L1033)), and `NativeTelemetry.kt` says track maps are not used yet ([NativeTelemetry.kt:341](../android_frontend/app/src/main/java/com/nogoat/tracknrace/NativeTelemetry.kt#L341)). `native_bridge.cpp` also includes `PairServer.h` twice (lines 19 and 26).

<a id="and-43"></a>

### AND-43 · Info · More small clean-ups in the Android app

**Basis:** Code · **Where:** [AnalysisChart.kt:507-545](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AnalysisChart.kt#L507-L545), [AnalysisChart.kt:631](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AnalysisChart.kt#L631)

Wrong or missing in small places:

- Settings says "Saving complete sessions" while paired, although the phone records nothing then ([SettingsPage.kt:162-172](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/SettingsPage.kt#L162-L172)).
- With a VPN on, the addresses offered for the game include the VPN's ([AppMenuSheet.kt:392-400](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AppMenuSheet.kt#L392-L400)).
- The average in a driver's lap list leaves out the laps around the latest stop only. Earlier stops make it too slow ([DriverLapsSheet.kt:156-160](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DriverLapsSheet.kt#L156-L160)).
- Strategy has no "Required pit stops" setting, so a phone that is not paired always plans for at least one stop. Electron and Qt offer 0 to 8, and the parity ledger does not list the difference ([Config.h:55](../protocol_parser_library/include/tnrp/Config.h#L55), [StrategyPage.cpp:547-560](../qt_frontend/src/components/StrategyPage.cpp#L547-L560)).
- In the Both and Combined map views, the note about Restricted telemetry checks only the first lap ([AnalysisPage.kt:582-591](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AnalysisPage.kt#L582-L591)).
- Some numbers follow the phone's language and others do not, so "1,5" and "1.5" can appear side by side ([DashboardPage.kt:725](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/DashboardPage.kt#L725), [TyresPage.kt:625-630](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/TyresPage.kt#L625-L630)).
- Zoomed in all the way at two minutes, the chart's time axis reads "1:60.0" ([AnalysisChart.kt:1234-1242](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AnalysisChart.kt#L1234-L1242)).
- The lap bar for two recordings cannot be moved with a screen reader. The normal one can ([MergedPlayer.kt:469](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/MergedPlayer.kt#L469)).
- In the lap picker, a driver of the second recording never gets the "Public" mark, even when their telemetry is restricted ([AnalysisPage.kt:273](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/AnalysisPage.kt#L273)).
- On Timing, purple marks the quickest of the cars' last laps. In Electron it marks the car with the fastest lap of the session ([TimingPage.kt:181-187](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/TimingPage.kt#L181-L187)).
- A car that is not classified has no label on Timing, unlike DNF, DSQ and RET. Electron does the same ([TimingPage.kt:576-581](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/TimingPage.kt#L576-L581)).
- Two different penalties for one car at the same moment would show as one. It does not happen in the São Paulo capture ([SessionModels.kt:65-67](../android_frontend/app/src/main/java/com/nogoat/tracknrace/SessionModels.kt#L65-L67)).

Upkeep:

- The code for sector times under the Analysis chart never runs, because its list is always empty.
- The phone has a text and an icon for overtakes, but the library does not decode those events. The capture has 529 of them.
- Tyre names and colours are written out in five page files, with different greens and blues for intermediate and wet.
- Comments on the Tyres page call F2's tyres "classic". The real classic wet, code 10, is missing from the list of wet tyres ([TyresPage.kt:579-585](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/TyresPage.kt#L579-L585)).
- The phone keeps 500 race events, Electron 1,000. The comment says "as on the desktop" ([SessionModels.kt:70-71](../android_frontend/app/src/main/java/com/nogoat/tracknrace/SessionModels.kt#L70-L71)).
- The player keeps checking the position on every frame while paused ([PlayerBar.kt:85-90](../android_frontend/app/src/main/java/com/nogoat/tracknrace/pages/PlayerBar.kt#L85-L90)).
- Left over from the old interface: 82 of 105 texts, 27 of 29 colours, all 17 sizes and 10 of 84 icons are not used. One of the texts still says "TNRD V5". Setting `shrinkResources` would also keep them out of the release.
- The release scripts print the certificate they signed with, but do not compare it with the one the updater expects ([build.gradle:36](../android_frontend/app/build.gradle#L36)). A comparison would catch a wrong key before release.
- The app has two small test files. Nothing tests the V6 history decoder, the merging of partial rows or the timeline of two recordings.
- The Android README describes the Dashboard as "one Material 3 card layout" and does not mention playing recordings on the phone, Timing, Tyres, Charts or updates. It also does not say that a phone with 32-bit Android cannot install the app.

## Minimal recorder

Covers the shared controller, the Windows, macOS and Linux programs, and their build and installer scripts.

<a id="min-02"></a>

### MIN-02 · High · On a Mac, changing "Protocol override" closes the recorder

**Basis:** Proven · **Where:** [TNRRecorderBridge.mm:199-205](../minimal_frontend/src/macos/TNRRecorderBridge.mm#L199-L205), [RecorderViewModel.swift:104-107](../minimal_frontend/src/macos/RecorderViewModel.swift#L104-L107)

`setProtocolIndex:` stores the choice with `self.protocolIndex = safeIndex`. In Objective-C that line calls `setProtocolIndex:` again, so the method calls itself until the program runs out of memory for it and crashes. This happens with every choice in the list. It also cuts off a recording in progress ([MIN-03](#min-03)), and the choice is not saved, because the crash comes first.

The released 1.7.0 app has it as well: I looked at the program inside its disk image, and the method calls itself there without any condition.

**Fix:** write `_protocolIndex = safeIndex`.

<a id="min-01"></a>

### MIN-01 · Medium · The minimal recorder keeps saying "Recording" after recording has failed

**Basis:** Code · **Where:** [MinimalController.cpp:272-290](../minimal_frontend/src/MinimalController.cpp#L272-L290), [MinimalController.cpp:313-349](../minimal_frontend/src/MinimalController.cpp#L313-L349), [control_rows.h:283-292](../protocol_parser_library/include/tnrp/control_rows.h#L283-L292)

When a recording cannot be written, for example because the disk is full or the drive was unplugged, the library sends a `recording_error` row. Its comment says every app must show it. The minimal recorder reads only session rows and drops this one; the name appears nowhere in its code.

Its own check looks for a new file until it finds one, and never again. So the window keeps saying "Recording" while nothing is saved. Recording is this app's only job, and nobody watches it during a race.

**Fix:** handle the row in `onRow`, and show "Not recording" with the message.

<a id="min-03"></a>

### MIN-03 · Medium · On a Mac, quitting during a session cuts off the recording

**Basis:** Code · **Where:** [TNRRecorderBridge.mm:158-164](../minimal_frontend/src/macos/TNRRecorderBridge.mm#L158-L164), [MacRecorderApp.swift:4-8](../minimal_frontend/src/macos/MacRecorderApp.swift#L4-L8)

The recording is closed in `dealloc`. When a Mac app quits, the system ends the process without releasing its objects, so `dealloc` never runs.

The file is left without its index. The reader can rebuild that, but for every car the lap in progress is missing, and so is a lap that ended in the last 30 seconds. "Delete recordings" is not applied either, although the README says it is checked when the app exits. The Windows and Linux programs close the recording when their window closes.

**Fix:** close the engine in `applicationWillTerminate`.

<a id="min-07"></a>

### MIN-07 · Medium · The Mac recorder no longer compiles (fixed)

**Basis:** Proven · **Where:** [RecorderViewModel.swift:116](../minimal_frontend/src/macos/RecorderViewModel.swift#L116), [TNRRecorderBridge.h:42](../minimal_frontend/src/macos/TNRRecorderBridge.h#L42)

The code added for "Delete recordings" in commit `c9f7d9c` stops the Mac program from being built. The CodeQL check on GitHub compiles its Swift files, and [the run of 20 December](https://github.com/NoGoat/Track-N-Race/actions/runs/50595327592) ended with:

> error: 'setDiscardRuleIndex(_:seconds:)' has been renamed to 'setDiscardRule(_:seconds:)'

Swift shortens the names of some Objective-C methods, and here it leaves out "Index". The app is built from the same four Swift files and the same header, so it stops at the same place.

The released 1.7.0 does not have this code.

**Fixed** in the uncommitted changes: `RecorderViewModel.swift` now calls `bridge.setDiscardRule(…)`. That was the only error in the log. It has not been compiled since, so the next CodeQL run will show whether it works.

<a id="min-04"></a>

### MIN-04 · Low · A flashback of more than 30 seconds would split the minimal recorder's file

**Basis:** Code · **Where:** [TNRD_V6.cpp:2424-2425](../protocol_parser_library/src/tnrd/TNRD_V6.cpp#L2424-L2425), [TnrdWriter.cpp:1021-1027](../protocol_parser_library/src/TnrdWriter.cpp#L1021-L1027), [MINIMAL_RECORDING_SCOPES_PLAN.md:43](MINIMAL_RECORDING_SCOPES_PLAN.md#L43)

Rows go to the file 30 seconds after they arrive, and the minimal recorder cannot take back what is in the file. If the game ever goes back further than that, the recorder drops the file as it is and starts a new one. The first file ends without an index, and everything still in memory is lost: the lap in progress, and any lap that ended in the last 30 seconds. The second file starts in the middle of a lap. No message is shown ([MIN-01](#min-01)).

This is not known to happen today. All 50 flashbacks in the São Paulo capture go back 15 seconds or less. It would take a game with longer flashbacks, or a restart that keeps the same session number ([REC-09](#rec-09)).

The other apps keep the session in memory and write the file again. `MINIMAL_RECORDING_SCOPES_PLAN.md` already describes this limit and the same way out.

**Fix:** keep the session in memory here too, as the plan says.

<a id="min-05"></a>

### MIN-05 · Low · Changing UDP forwarding cuts the recording in two for no reason

**Basis:** Code · **Where:** [MinimalController.cpp:141-160](../minimal_frontend/src/MinimalController.cpp#L141-L160), [Engine.cpp:447-457](../protocol_parser_library/src/Engine.cpp#L447-L457)

Applying a new forwarding list deletes the whole engine and makes a new one, which closes the recording. The rest of the session goes into a second file. The comment says the library offers no other way, but `restartUdp` now takes the forwarding list. The code uses it a few lines further down, and there the recording carries on.

**Fix:** use `restartUdp` for this change too, and remove the matching sentence from the README.

<a id="min-06"></a>

### MIN-06 · Info · Small clean-ups in the minimal recorder

**Basis:** Code · **Where:** [MinimalController.cpp:313-317](../minimal_frontend/src/MinimalController.cpp#L313-L317), [win32_main.cpp:1001](../minimal_frontend/src/windows/win32_main.cpp#L1001)

In the window:

- "Recording" stays on after a session has ended, because the check stops at the first file it finds.
- On the first start a new user gets an error box before anything else, because no folder has been chosen yet. On Windows it even comes before the window. The Mac version only shows the text in its Error row.
- On Windows the Error row is red in dark mode but plain black in light mode ([win32_main.cpp:1027-1040](../minimal_frontend/src/windows/win32_main.cpp#L1027-L1040)).
- On Windows and Linux that row is one line high, so longer messages are cut off.
- After a refused "Apply network", the address and port go back to the old values, but the forwarding field keeps the refused text.
- In the Attributions window on Windows, Tab and Escape do nothing. Only the main window gets its keys handled ([win32_main.cpp:1169](../minimal_frontend/src/windows/win32_main.cpp#L1169)).

Behind it:

- The folder's name is read on the network thread while the window may be replacing it. If both happen at the same instant, the app can crash ([MinimalController.cpp:103](../minimal_frontend/src/MinimalController.cpp#L103), [MinimalController.cpp:328](../minimal_frontend/src/MinimalController.cpp#L328)).
- Windows lists the app without version, publisher or icon, and the program file has no version number. The Qt installer does set these ([installer.nsi:90-94](../minimal_frontend/installer.nsi#L90-L94)).
- The build number in the Mac app is always 1 ([Info.plist.in:24](../minimal_frontend/src/macos/Info.plist.in#L24)).
- The released Mac app only runs on Apple silicon. Neither its file name nor the README says so.
- `data/in.nogoat.tracknrace.gschema.xml` is not used by anything.

The README says the app records TNRD V2 (it is V6), that the program is called `Track N Race Minimal Recorder.exe` (it is `Track-N-Race - Minimal.exe`), and that macOS 13 is enough (13.3 is required). The Linux README leaves out libsodium and CPace.

## Builds and releases

Covers the build, installer and publishing scripts for all systems, the update service, the GitHub workflows, and what is inside the released 1.7.0 files. The update service itself is in good shape: it only passes on signed lists, and the apps check the signature themselves.

<a id="rel-01"></a>

### REL-01 · Medium · The Qt app cannot start on processors without AVX2

**Basis:** Proven · **Where:** [build.sh:46](../qt_frontend/build.sh#L46), [build-appimage.sh:50](../qt_frontend/build-appimage.sh#L50), [build.ps1:50](../qt_frontend/build.ps1#L50), [CMakeLists.txt:26-30](../qt_frontend/CMakeLists.txt#L26-L30)

The Linux release goes through `build.sh`, which always passes `-march=native`: use every instruction the building computer has. `CMakeLists.txt` has a switch for this, off by default, with the note that such a build must not be distributed. The Windows script passes `/arch:AVX2`.

I looked inside the released 1.7.0 AppImage. The program uses AVX2, FMA and BMI2 instructions everywhere. On a processor without them it ends with "Illegal instruction" before a window appears. That covers most Intel processors from before 2013 and many later Pentium and Celeron models, which is the kind of laptop people use as a second screen. The next release also depends on who builds it: a computer with AVX-512 would produce a program that most PCs cannot run.

The README mentions no processor requirement. The Electron app and the minimal recorder are built without these flags.

**Fix:** remove both flags from release builds, or pick one fixed level and check it at start with a clear message.

<a id="rel-06"></a>

### REL-06 · Medium · Mac users are never told about a new version

**Basis:** Proven · **Where:** [publish-release.mjs:91-101](../publish-release.mjs#L91-L101), [updateChecker.ts:55-60](../electron-frontend/src/main/updateChecker.ts#L55-L60), [index.js:119-123](../update_worker/src/index.js#L119-L123), [Updates.cpp:313](../protocol_parser_library/src/Updates.cpp#L313)

The publishing script reads each file's processor type from its name, and writes `x64` when the name has none. The Mac file has none, so the signed 1.7.0 list offers `Track-N-Race-Electron-MacOS.dmg` for `x64`. The app inside that file is built for Apple silicon only, so it asks for `arm64`. The update service finds no file for that and answers "nothing new", and the app shows nothing. With the current file names, every Mac user stays on 1.7.0 without knowing that there is something newer.

Checked on the released files: the program in the DMG is `arm64` only, and `release/1.7.0/manifest.json` says `x64`. The minimal recorder's DMG has the same wrong label, but that app does not check for updates.

**Fix:** put the processor type in the Mac file names, or let the script read it from the program, and stop assuming `x64` for a Mac. The installed 1.7.0 apps will then see the next version by themselves.

<a id="rel-02"></a>

### REL-02 · Low · The Qt installer ships old files from the build folder

**Basis:** Proven · **Where:** [build-installer.ps1:64-67](../qt_frontend/build-installer.ps1#L64-L67), [installer.nsi:151](../qt_frontend/installer.nsi#L151), [CMakeLists.txt:391-399](../qt_frontend/CMakeLists.txt#L391-L399)

The installer packs everything in `build\Release`, and nothing empties that folder before a build. The released 1.7.0 installer contains:

- `tnr_icon_debug.log` from the developer's own runs ([QT-10](#qt-10));
- `Track-N-Race - Qt.lib` and `.exp`, which only a compiler needs;
- seven KDE libraries that the build stopped using on 10 November.

One of the seven is `KF6I18nLocaleData.dll`. `CMakeLists.txt` says it is left out on purpose, because its time zone data has its own licence (ODbL). It was shipped anyway, without that licence text.

**Fix:** copy the needed files to an empty folder and pack that one.

<a id="rel-03"></a>

### REL-03 · Low · Running a Windows installer while the app is open can leave a broken install

**Basis:** Code · **Where:** [installer.nsi:147-152](../qt_frontend/installer.nsi#L147-L152), [installer.nsi:81-83](../minimal_frontend/installer.nsi#L81-L83)

The Qt installer first deletes the previous version's files and then copies the new ones. It waits for the app to close only when the app's own updater starts it. Run by hand with the app open, it deletes every file that is not in use, and copying then stops at the locked program. Choosing Abort leaves an install without most of its files. The minimal recorder's installer works in the same order.

**Fix:** check for the running program before deleting anything, and ask the user to close it.

<a id="rel-04"></a>

### REL-04 · Low · The Linux build runs downloaded tools without checking them

**Basis:** Code · **Where:** [build-appimage.sh:112-117](../qt_frontend/build-appimage.sh#L112-L117), [build-appimage.sh:24-27](../minimal_frontend/build-appimage.sh#L24-L27)

The script downloads linuxdeploy, its Qt plugin and appimagetool from their "continuous" releases, which can change any day, and runs them without checking a version or checksum. Two builds of the same code can differ, and a tampered download would end up in the released app. The minimal recorder's script pins the version of linuxdeploy, but takes the other two from "continuous" as well, and checks none of the three.

**Fix:** pin a version of each, and check its SHA-256.

<a id="rel-07"></a>

### REL-07 · Low · The publishing script cannot upload from Windows

**Basis:** Proven · **Where:** [publish-release.mjs:160-165](../publish-release.mjs#L160-L165), [publish-release.mjs:223-226](../publish-release.mjs#L223-L226), [README.md:105](../update_worker/README.md#L105)

The script starts wrangler with `execFileSync('npx', …)`. On Windows `npx` is a `.cmd` file, which Node does not start this way: the call fails with `ENOENT` (tried on this PC). The first step hides that error ([REL-08](#rel-08)), so the messages mislead. `publish` signs a new list, overwrites the local `manifest.json`, and only then stops at the first upload. `promote` says the version "is not in the bucket. Publish it first." when it is. The service's README tells you to publish from each machine.

**Fix:** run wrangler's own file (`update_worker/node_modules/wrangler/bin/wrangler.js`) with `process.execPath`, which works on all three systems.

<a id="rel-08"></a>

### REL-08 · Low · A failed download can leave only one system in a version's update list

**Basis:** Code · **Where:** [publish-release.mjs:175-187](../publish-release.mjs#L175-L187), [publish-release.mjs:208-211](../publish-release.mjs#L208-L211), [publish-release.mjs:131-134](../publish-release.mjs#L131-L134)

Each machine adds its own files to the version's signed list. To keep the other machines' files, the script first downloads the list that is already there. That step turns every error into "there is no list yet", so a dropped connection looks the same as a missing file. The script then signs a list with only this machine's files and replaces the full one, and users of the other systems are not offered the version. The only signs are "0 kept from the uploaded manifest" here, and the file names that `promote` prints. Two machines publishing at the same moment overwrite each other's files in the same way.

**Fix:** only treat a real "object not found" as missing, and stop on anything else. Before promoting, print which systems the list covers and ask when one is missing.

<a id="rel-09"></a>

### REL-09 · Low · After re-publishing a version, apps can get a list that fails its signature check

**Basis:** Code · **Where:** [index.js:115-116](../update_worker/src/index.js#L115-L116), [index.js:183-196](../update_worker/src/index.js#L183-L196), [publish-release.mjs:213-217](../publish-release.mjs#L213-L217), [updateChecker.ts:96](../electron-frontend/src/main/updateChecker.ts#L96)

The list and its signature are two files. The script uploads them one after the other, and the service keeps each in its own ten-minute cache. When a version that is already offered is published again, for example to add a forgotten system, the service can hand out the old list with the new signature, or the reverse, for up to ten minutes. The apps rightly refuse that. Electron then falls back to GitHub, which can only open the download page instead of installing the update.

**Fix:** keep the list and its signature in one file, and cache that.

<a id="rel-11"></a>

### REL-11 · Low · The version scripts commit and push everything that is staged

**Basis:** Code · **Where:** [build.ps1:58-62](../electron-frontend/build.ps1#L58-L62), [build-macos.sh:99-104](../electron-frontend/build-macos.sh#L99-L104)

After building, both scripts offer to "commit the version upgrade and push it". They add `package.json` and then run a plain `git commit`, which also takes in everything else that is staged. The message afterwards says that `package.json` was pushed.

The two commits made this way so far, for 1.1.0 and 1.2.0, contained only that file. During this review 108 files were staged. Answering "y" then would have pushed all of them as "chore: bump version".

The Windows script also checks only the push. If the commit fails, it still reports success.

Nothing calls these two scripts any more. Releases are built with the scripts in the root folder.

**Fix:** delete them if you no longer use them. Otherwise commit with `git commit -m "…" -- package.json`, which leaves other staged files alone.

<a id="rel-12"></a>

### REL-12 · Low · Four build tools have known security flaws, and two updates are waiting to be merged

**Basis:** Proven · **Where:** [package.json:143](../electron-frontend/package.json#L143), [package-lock.json:11883](../electron-frontend/package-lock.json#L11883), [package-lock.json:6458](../electron-frontend/package-lock.json#L6458), [package-lock.json:1327](../.github/eslint/package-lock.json#L1327)

On 22 December, GitHub's Dependabot had 31 open alerts. They are about four npm packages.

| Package | Alerts | The flaw | In this project | What clears it |
|---|---:|---|---|---|
| `vite` 7.3.7 | 1 | [Critical](https://github.com/vitejs/vite/security/advisories/GHSA-p4f5-76q4-ffq7). Others on the network can run programs on your PC through the development server, if it was started with `--host` or `server.host`. | Neither is used. | [Pull request 22](https://github.com/NoGoat/Track-N-Race/pull/22) |
| `cross-spawn` 7.0.6 | 6 | The worst one is [critical](https://github.com/advisories/GHSA-ghv9-86vm-4v8m). On Windows, crafted arguments can run other programs. | Only the packaging tools and ESLint use it, and only with the project's own arguments. | [Pull request 21](https://github.com/NoGoat/Track-N-Race/pull/21) for the Electron project. The copy in `.github/eslint` has to be updated by hand, because Dependabot's attempts fail there. |
| `tar` 7.5.22 | 19 | A crafted archive can write files outside its folder, or hang the tool. | The packaging tools only unpack what they download from Electron, Node.js and electron-builder. | Nothing yet. The fix is in `tar` 8, and electron-builder 26 needs 7. |
| `minimatch`, several versions | 5 | A crafted pattern can hang the tool. | Only the project's own patterns are used. | Nothing yet. Other tools need the older versions. |

So none of them can be used against this project today. All four only run while you develop or build, and the packaged Windows app from 19 November contains none of them.

With both pull requests merged, 27 alerts stay open. electron-builder 27 uses `tar` 8, but it is still an alpha, and one of its parts (`@electron/rebuild`) needs `tar` 7 as well.

What people do install was checked as well, and nothing is urgent:

- **Electron 44.9.1** falls under two newer notices ([one](https://github.com/electron/electron/security/advisories/GHSA-5q23-9fhh-mfv4), [two](https://github.com/electron/electron/security/advisories/GHSA-296p-m29w-w257)). Both are about features the app does not use.
- **libsodium 1.0.20**, the encryption library, has a [known flaw](https://nvd.nist.gov/vuln/detail/CVE-2025-69277) in a function that neither the app nor CPace calls.

Dependabot only knows the npm packages. The other C++ libraries and the Android ones were not checked.

**Fix:** merge the two pull requests, run `npm update cross-spawn` in `.github/eslint`, and move to the newest Electron 44 before the next release. That was 44.13.3 on 18 December.

<a id="rel-05"></a>

### REL-05 · Info · Small release clean-ups

**Basis:** Proven · **Where:** [CMakeLists.txt:5-9](../qt_frontend/CMakeLists.txt#L5-L9), [package.json:3](../electron-frontend/package.json#L3)

- Both apps still have 1.6.1 as their built-in version, although 1.7.0 is out. Release builds pass the right one, so only a build made by hand shows the old number.
- In the 1.7.0 release folder every download has a `.sha256` file except `Track-N-Race-Android.zip`.

<a id="rel-10"></a>

### REL-10 · Info · Small points about publishing and the workflows

**Basis:** Code · **Where:** [codeql.yml:26-35](../.github/workflows/codeql.yml#L26-L35), [eslint.yml:1-4](../.github/workflows/eslint.yml#L1-L4), [publish-release.mjs:129-131](../publish-release.mjs#L129-L131), [publish-release.mjs:153](../publish-release.mjs#L153), [build-macos.sh:78-102](../electron-frontend/build-macos.sh#L78-L102), [build-macos-release-candidate.sh:49-65](../electron-frontend/build-macos-release-candidate.sh#L49-L65), [package.json:19](../electron-frontend/package.json#L19)

- No workflow builds any of the apps or runs the library's tests, so a change that breaks one system's build only shows up at release time. The only exception is the Swift code of the Mac recorder, which the CodeQL check compiles ([MIN-07](#min-07)).
- That check also turns red when GitHub has no Mac free, as on 7 and 17 December, so a real failure is easy to overlook.
- Nothing runs `npm run typecheck`, neither a workflow nor a release script. The Electron build drops the types without checking them, so a type error can end up in a release.
- The security scan covers C++, TypeScript and Swift, but not the Android app's Kotlin (73 files, about 35,000 lines).
- The build scripts write a `.sha256` file next to every release file, but the publishing script skips those, so nobody who downloads the app gets them.
- The ESLint workflow starts with the template's note about third-party actions and terms of service. Check whether it still applies.
- The two version scripts for Electron ([REL-11](#rel-11)) raise the version number before they build. If the build fails, the next try raises it again. They do not update the lock file, which has a copy of the number.
- The Mac one builds in a temporary folder, because building on this drive can damage the app. The release candidate script builds straight into `dist` on this drive. Its check that a DMG was made also accepts one left over from an earlier build.
- There is a stray tag, `untagged-7024b151f085d50353d4`, in this copy and on GitHub.

<a id="rel-13"></a>

### REL-13 · Info · The open code scanning alerts on GitHub, checked one by one

**Basis:** Code · **Where:** [AnalysisMap.cpp:2017](../protocol_parser_library/src/AnalysisMap.cpp#L2017), [index.js:50-52](../update_worker/src/index.js#L50-L52), [eslint.yml:53](../.github/workflows/eslint.yml#L53), [eslint.config.mjs:18-23](../.github/eslint/eslint.config.mjs#L18-L23)

GitHub lists 42 open alerts for commit `c9f7d9c`: 2 from CodeQL and 40 from ESLint. None is a security problem, but eight of them point at a real bug.

| Alerts | Verdict |
|---|---|
| CodeQL [431](https://github.com/NoGoat/Track-N-Race/security/code-scanning/431): "Multiplication result may overflow", in `AnalysisMap.cpp` | False alarm. It multiplies a share between 0 and 1 by the time between two samples. |
| CodeQL [447](https://github.com/NoGoat/Track-N-Race/security/code-scanning/447): "Information exposure through a stack trace", in the update service | Harmless. When a check fails, the service answers with the error's message, not with a stack trace. The message holds file names and version numbers that are public anyway. |
| ESLint: 8 × missing `setHiddenSeries` or `setVisibleSeries` | Real, see [ELE-40](#ele-40). Fixed in the uncommitted changes. |
| ESLint: 8 × `refs`, 8 × `immutability`, 1 × `purity`, 1 × `preserve-manual-memoization` | No bug. These rules come from the React Compiler, which the app does not use. The playback bar and the maps keep some values outside React on purpose, to redraw less. |
| ESLint: 10 × `set-state-in-effect` | No bug. Each one costs a single extra redraw, for example when a file is opened or closed. |
| ESLint: 2 × `use-memo`, 2 × other missing dependencies | No bug. The one in `AppShell.tsx` is already gone in the uncommitted changes. |

The 16 CodeQL alerts that GitHub shows as closed were checked too, and are fine.

The eight real ones were easy to miss among 32 harmless ones. The ESLint check is also always green, because its workflow ignores errors.

**Fix:** for 431, write `static_cast<double>(level) * dt`, as line 1954 already does. For 447, answer with a fixed text and log the error in the service, because its reason is not written down anywhere today. For the other ESLint alerts, keep only `rules-of-hooks` and `exhaustive-deps` of the React rules in `eslint.config.mjs`. The second one found the legend bug, and without the others a new alert stands out.

## Documentation and repository

The README, the contributing and security files, the parity ledger and all design documents were compared with the code. The measurement reports were not.

<a id="doc-01"></a>

### DOC-01 · Low · Leftover build folders break git's submodule commands

**Basis:** Proven · **Where:** [.gitignore:46](../.gitignore#L46)

Eight folders that Android Studio downloaded during a build were committed as if they were separate repositories: glaze, libxlsxwriter, zlib and zstd, under both `android_frontend/app/.cxx/Debug/05t382v5` and `android_frontend/app/.cxx/Debug/2u5o4r6t`. There is no `.gitmodules` file for them, so `git submodule status` stops with "no submodule mapping found". Tools that fetch submodules after cloning can fail in the same way, and the CodeQL runs on GitHub already print this error.

`.cxx/` is in `.gitignore` now, but that does not affect what is already committed.

**Fix:** remove the eight entries with `git rm --cached`.

<a id="doc-03"></a>

### DOC-03 · Low · The README leaves out what a new user needs to know

**Basis:** Code · **Where:** [README.md:1-23](../README.md#L1-L23), [index.js:133-158](../update_worker/src/index.js#L133-L158), [Settings.tsx:1085](../electron-frontend/src/renderer/src/components/Settings.tsx#L1085)

The README shows the pages well. It does not say:

- which systems the app runs on, or where to download it
- that there is a Qt version and an Android app, and how to choose between them
- how to switch on telemetry in the game, and which port to use
- how to open the Mac version of the minimal recorder, which macOS blocks at first because it is not notarised
- that the apps contact the update service when they start, and that it counts the app, system, processor type, version, result and country of each check

The last point is not in the apps either. The setting only says "Check for a newer release when the app starts." What is counted is modest and contains no names or addresses, so a short, open sentence about it costs nothing and prevents questions.

The README also still calls Strategy "very barebones". It has since been tuned on 22 recorded races.

**Fix:** add a short "Download and first start" section and one sentence about the update check.

<a id="doc-02"></a>

### DOC-02 · Info · Documents that no longer match the code

**Basis:** Code · **Where:** [ANDROID_PAIRED_MODE_DESIGN.md:588](ANDROID_PAIRED_MODE_DESIGN.md#L588), [DESIGN.md:872](DESIGN.md#L872), [README.md:118-120](../README.md#L118-L120), [frontends_parity.md:13](frontends_parity.md#L13)

- The paired mode design says the desktop sends `timeline_reset` on a load, seek, close, flashback and new session (also lines 353, 886, 965 and 1025). Nothing sends it. See [PAIR-01](#pair-01) for what that causes.
- The same document says three kinds of rows are sent to a phone at most every 250 ms (line 891). Nothing in the code limits them. It also describes features that do not exist: renaming a phone, forgetting all phones, and greying out old values and clearing them after five seconds (lines 163, 164 and 195-196). Sections 3 and 7.4 still describe the old Capacitor app.
- The V6 format design says a rewind into saved data stops the recording with a message (line 411-412). Nothing does that. The desktop apps and Android write the file again, and the minimal recorder starts a new one ([MIN-04](#min-04)).
- The links to the game's specifications in the Trends and Damage designs point into `.agents`, which is in `.gitignore`. They work on this PC only.
- The parity ledger says zooming the Analysis map is "Not done" on Android. It is done: pinch, drag, double tap and a reset button.
- `DESIGN.md` calls `-march=native` optional. `build.sh` always uses it ([REL-01](#rel-01)).
- The README's list of libraries leaves out libsodium and CPace, which pairing depends on. The licence pages in all three apps do list them.
- The help text of the capture converter in `tools` says that compression level 3 is the default. It is 9.

<a id="doc-04"></a>

### DOC-04 · Info · The main design document describes an older version of the apps

**Basis:** Code · **Where:** [DESIGN.md:12-13](DESIGN.md#L12-L13), [DESIGN.md:340](DESIGN.md#L340), [DESIGN.md:366](DESIGN.md#L366), [DESIGN.md:568](DESIGN.md#L568), [DESIGN.md:631-655](DESIGN.md#L631-L655), [DESIGN.md:871](DESIGN.md#L871), [DESIGN.md:882-885](DESIGN.md#L882-L885), [DESIGN.md:908](DESIGN.md#L908)

`DESIGN.md` is the first file someone new would read. Its Android part is up to date. These parts are not:

| It says | Today |
|---|---|
| Qt draws its charts with QCustomPlot, and works with Qt 5 as well | QCustomPlot is gone. The charts are the app's own, and Qt 6.7 is required. |
| Qt thins out chart points when the window is wide | It draws every point. |
| Qt reads recordings itself, with its own timer | It uses the library's player, as Electron does. |
| Electron 42 and React 18 | Electron 44 and React 19 |
| `App.tsx` has 2,098 lines and should be split | It has 10. |
| There are four recording formats, and it explains how V5 is written | There are six, and V6 is the one written. |
| Only Electron opens `.tnrd` files | Qt does too ([QT-32](#qt-32)). |
| "There are currently no tests" | There are 20 for the library. |
| The list of pages | Analysis, Trends and Damage are missing. |
| `build.ps1` in the root folder raises the version and builds a release | It is gone. There is one `build-release-*` script per system, and you give it the version. |

**Fix:** correct the Qt chapter first, since it is wrong as a whole. The rest are single lines.

<a id="doc-05"></a>

### DOC-05 · Info · Twelve design documents say their feature is not finished, although it is

**Basis:** Code · **Where:** [TNRD_V6_DESIGN.md:3](TNRD_V6_DESIGN.md#L3), [TNRD_V6_DESIGN.md:358-359](TNRD_V6_DESIGN.md#L358-L359), [STRATEGY_DESIGN.md:3](STRATEGY_DESIGN.md#L3), [ANDROID_PAIRED_MODE_DESIGN.md:3](ANDROID_PAIRED_MODE_DESIGN.md#L3), [android_auto_update_plan.md:3](android_auto_update_plan.md#L3), [READ_PATH_OPTIMIZATION_DESIGN.md:3-5](READ_PATH_OPTIMIZATION_DESIGN.md#L3-L5)

All of these are in version 1.7.0:

| Document | What its status says |
|---|---|
| `TNRD_V6_DESIGN.md` | "proposed for review; not implemented", while line 522 says V6 is released |
| `TNRD_V6_COLUMNAR_BUILDER_DESIGN.md` | "not yet built or measured" |
| `TNRD_V6_WRITER_EFFICIENCY_DESIGN.md` | The compression level is "unchanged". It is 9 now. |
| `LIVE_TELEMETRY_MEMORY_DESIGN.md` | "not built or run", and that Android does not keep the live session. It does. |
| `READ_PATH_OPTIMIZATION_DESIGN.md` | "not committed", "No app has been built or run" |
| `RENDERER_MEMORY_DESIGN.md` | "not committed", and part of phase D "not started" |
| `RENDERER_RESTORE_DESIGN.md` | "not yet built or tested" |
| `TREND_PAGE_DESIGN.md`, `DAMAGE_PAGE_DESIGN.md` | "preview pending", "not yet built or run" |
| `STRATEGY_DESIGN.md` | "Proposed", although sections 17.6 to 17.8 describe what was built and measured |
| `ANDROID_PAIRED_MODE_DESIGN.md` | "Proposed" |
| `android_auto_update_plan.md` | "planned, not started" |

`QT_PLAYBACK_OPTIMIZATION_DESIGN.md` is a thirteenth case of another kind. It plans changes to QCustomPlot and to a smoother that no longer exist, so it can go or be marked as history.

The read path document also has a checklist of 32 things to try in the apps, with none ticked. If they were tried before 1.7.0, tick them. If not, that list is the most useful test plan in the folder.

Two documents are right as they are: voice commands and the minimal recorder's recording scopes are plans, and nothing of either exists yet.

**Fix:** set the status lines to "released in 1.7.0", or move finished designs to a subfolder.
