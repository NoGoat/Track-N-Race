# Minimal recorder: All / Driver / Both recordings

Status: plan only, nothing implemented. Written 2026-12-16.

## Goal

Let the minimal recorder choose which drivers a recording keeps, as Electron and Qt do:

- **All drivers**: one `…-all.tnrd` file (today's only behaviour, and the default).
- **Driver only**: one `…-driver.tnrd` file with just the player's car.
- **Both**: the two files side by side.

The desktop apps' fourth option, **Ask**, is left out: it needs a dialog after every session, which does not suit a recorder left running unattended.

## What blocks it today

The choice itself already exists in libtnrp (`tnrp::RecordingScopes`, `Config::recordingScopes`, `Engine::setRecordingScopes`). It only takes effect for a *retained* session, where one V6 writer holds the session in memory and up to two files attach to it (`TnrdV6Writer::attachFile`, `playerOnly`). `Engine` turns retention on only when `Config::binaryPlayback` is set. The minimal recorder sets that to false, so its writer opens a single all-drivers file directly and ignores the scopes.

## Approach

Let the minimal recorder retain the session without the rest of `binaryPlayback`.

1. **libtnrp**
   - Add `Config::retainSessionForRecording` (off by default). `Engine` calls `setRetainSession(true)` when it is set, or when the current `binaryPlayback && retainLiveSession` condition holds.
   - Keep creating `LiveV6Store` only for the current condition. The minimal recorder never reads live history.
   - No file format or writer change.
2. **MinimalController**
   - Add the scope to `AppSettings`, pass it in `Config` at start, and add a setter that calls `Engine::setRecordingScopes`.
   - A change applies from the next recording file, as on the desktop.
3. **Windows, macOS and Linux settings**
   - Add one "Drivers to save" list (All drivers / Driver only / Both) under the recording folder, saved next to the other settings.

The delete rule needs no extra work. It already judges each file separately, so with **Both** a driver-only file with no lap of the player's can go while the all-drivers file stays.

## Effects to check

- **Memory.** While a file is attached, its committed laps are read back from the file rather than held in memory, so the increase should be small during a session. After the session ends and the file closes, those laps move back into memory until the next session starts. Measure both against `docs/ram-reports/Minimal-recorder-RAM.pdf` before shipping. If the second one matters, drop the session once its file has closed.
- **Flashbacks.** Today a rewind into a lap already written to disk ends the minimal recorder's file with an error. A retained session rewrites the file instead, so this would improve.
- **Restarting the recorder.** Changing the forwarding list recreates the engine, which drops the retained session. The new file starts from that point, as it does now.

## Decision needed

One setting for every session, or one each for practice, qualifying, race and time trial as on the desktop? This plan assumes **one setting**, to keep the window small. The library takes per-category scopes either way, so more lists can be added later.
