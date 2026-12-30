# Build your own Overview

Proposed product and implementation plan for Electron and Qt Widgets. All milestones below are future work.

## What users should be able to do

Open Overview during a race, put the circuit and nearby drivers on the left, weather and timing on the right, and leave just speed, gear, fuel and ERS across the top. Save it as **Race engineer**. Switch to **Qualifying** with inputs and tyre temperatures in one action. Reopen the app or load a recording and keep the selected dashboard.

Keep the Overview tab, navigation, recording controls, driver selector and playback timeline in place. Only the page content is editable. Keep **Classic** available with today's layout and settings. Offer **Customize** on Classic to create an editable copy. Existing users land exactly where they left off. New users can start from Classic, a template or a blank grid.

### Example template at full width

Each column number is a grid unit. Coordinates start at zero. The example doubles as a fixture for both clients.

| Rows | Columns 0–2 | 3–5 | 6–8 | 9–11 |
| --- | --- | --- | --- | --- |
| 0–1 | Speed | Gear | Fuel remaining | ERS |
| 2–4 | Track map spanning 0–5 | ← | Current weather and forecast spanning 6–11 | ← |
| 5–9 | Same map | ← | Timing tower spanning 6–11 | ← |
| 10–13 | Throttle and brake spanning 0–5 | ← | Tyre temperatures spanning 6–11 | ← |

Ship this template when all its widgets are supported. Include **Qualifying** (lap delta, sector times, pedals, speed/RPM, four tyre corners) and **Car health** (damage, wear, brakes, power unit, fuel and ERS). Templates are immutable starting points. A saved copy belongs to the user.

## Editor and dashboard management

1. **Choose** a named dashboard from the Overview header. Provide New, Duplicate, Rename, Export and Delete. Remember the active choice locally. Confirm deletion and fall back to Classic when deleting the active dashboard.
2. **Edit** opens an in-place draft with grid lines, an Add widget drawer, and Save, Cancel, Undo and Redo. Preserve session time and live ingestion. Disable dragging in normal use. In edit mode, use a dedicated handle so chart zoom, table scrolling and map interactions stay predictable.
3. **Add** by search or category. Each result shows a preview, minimum size and source availability. Clicking inserts at the first free location. Dragging previews a specific footprint. Allow configuration without a session using clearly labeled sample previews in the drawer. Never mix samples into the active display.
4. **Arrange** with move, edge/corner resize, duplicate and remove. Show snapped bounds and invalid placements before drop. A single drag produces one undo step. Support focus traversal, arrow keys to move, Shift+arrows to resize, Escape to cancel a gesture, and numeric position/size fields. Announce invalid placements and restore focus after removal.
5. **Configure** the selected instance in an inspector. Offer only relevant controls, such as title, density, displayed metrics, tyre corner, graph/table, time window, map labels, sector colours and forecast length. Inherit app defaults until overridden. Reset individual fields or the whole widget. Two copies can have different settings without changing another page.
6. **Save** validates and commits the complete draft. Cancel restores the original layout and subscriptions. On switching dashboards, leaving Overview or closing with unsaved edits, offer Save, Discard or Keep editing. Keep the draft open after write errors. A blank dashboard always shows Add widget and Choose template.

### Placement rules

- Start with a 12-column grid, 40 logical pixel rows and 8 pixel gaps. Use available content width after navigation and padding. Round cumulative column edges to avoid drift. Height scrolls vertically. Tune these proposed dimensions against actual chart labels and high DPI before locking the format.
- Each widget declares minimum and preferred spans. Preserve holes. Reject overlapping or out-of-bounds drops and restore the previous rectangle. Auto-place additions in row-major order, appending rows as needed. No automatic movement of neighbouring widgets during a drag.
- Below 960 logical pixels, project to six columns. Below 600, stack full width. Sort by saved row, column and ID. Halve widths rounded up in six-column mode, clamp to minimum and available columns, and pack into the first free space. Use compact controls or internal table scrolling where needed. Never overwrite the saved 12-column coordinates on resize.
- Edit on a scrollable 12-column canvas with a narrow-screen preview. Keep the same placement rules in both clients. Test boundaries with the drawer open, high scaling, long translations and a second file.

## Widget catalogue and delivery order

Aim to expose every useful readout and visualization independently. A user should be able to add one tyre corner, one field or one graph without accepting a complete page. Track coverage in a catalogue with one entry per supported metric or composite. Inventory the actual field IDs and modes on both clients before promising a template.

| Wave | Widgets | Configuration and data needs |
| --- | --- | --- |
| 1 | Single stat, stat strip, damage item/group | Reuse Overview resolvers for speed, RPM, gear, throttle, brake, DRS/SLM, engine temperature, ERS, fuel, position and compound. Keep units, colours, conditional labels and missing-value rules. Latest values only. |
| 1 | Circuit map | Existing circuit geometry, positions, participants, selected driver, sector colours, labels and dimming. Fit to tile and preserve aspect ratio. Show the circuit alone when positions are absent. |
| 1 | Current conditions, forecast strip, combined weather | Session weather, track/air temperatures, rain probability and forecast offsets when supplied. Filter to the current session. Distinguish no forecast from zero rain. Use game or recorded weather only. |
| 1 | Speed/RPM/ERS chart, tyre corner/group, tyre graphs | Existing Overview series, graph/table where supported, window selection, wear/life, surface, inner and brake temperatures. Request history for charts and historical tables only. |
| 2 | Timing tower, gaps, lap/sector times, flags, session clock, proximity, event feed | Choose columns, row count, player-centred view and event filters. Reuse session and timing models. Keep session-wide values independent of driver choice. |
| 2 | Pedals, steering, G-force, ride height, power, energy, tyre pressure, wear and component health | Extract individual views from Inputs, Misc, Power, Tyres and Damage. Support compact gauges and compatible series overlays. |
| 3 | Trends, stint comparison, strategy summaries, lap analysis and map overlays | Declare lap, distance, completed-stint and comparison prerequisites. Scope expensive calculations to active consumers. Explain unavailable modes in the picker. |
| 3 | Custom metric and chart builder | Search registered signals, select value, bar, gauge, chart or table, choose compatible axes, labels and thresholds. Validate units and time/distance alignment. No executable code in layouts. |

For each wave, classify views as available on both, available on one with a fallback, or blocked by missing data. Keep full workflows such as editing circuit geometry and running analysis on their existing pages. Provide links to those pages where useful.

## Shared contract

Use one versioned JSON format and shared test fixtures, with native rendering on each client. Proposed repository location is `dashboard/` for the schema, catalogue, templates and fixtures. Validate the packaged assets in both builds. Keep rendering functions and native data bindings in the respective frontends.

Example portable dashboard file with two independent widgets

```json
{
  "schemaVersion": 1,
  "id": "race",
  "name": "Race",
  "columns": 12,
  "widgets": [
    {
      "id": "circuit",
      "type": "session.trackMap",
      "rect": { "x": 0, "y": 0, "w": 7, "h": 7 },
      "options": { "sectorColors": true }
    },
    {
      "id": "outlook",
      "type": "session.weather",
      "rect": { "x": 7, "y": 0, "w": 5, "h": 4 },
      "options": { "mode": "combined", "forecastCount": 5 }
    }
  ]
}
```

- Catalogue entries define stable type, category, translated label key, defaults, size constraints, option types/ranges, supported modes and data dependencies. Instance IDs identify editor operations and local chart state. Never use a display label or array index as identity.
- Save a local collection with active ID, ordered dashboards and a last-known-good backup. Electron should use its main-process configuration path with acknowledged writes. Qt should use a separate settings key or atomic JSON file via QSaveFile. Avoid writing on pointer movement. Keep the original settings for Classic and rollback.
- Classic conversion reads Electron's `coreLayout`, tyre view, density and graph preferences or Qt's `overviewLayout` groups. Map visible groups in current order, preserve selected cards and hidden items in group options, and translate tyre and wing keys explicitly. Copy effective settings where needed. Report unsupported modes before saving. Never silently drop an existing preference.
- Export one dashboard without telemetry, recording paths or window state. Import as a new copy with a fresh dashboard ID and a preview. Proposed limits are 1 MiB, 64 widgets and 256 rows. Reject duplicate instance IDs, invalid coordinates, overlaps, invalid known options and newer schema versions. Preserve unknown widget types as removable placeholders with their options intact. Run sequential migrations on copies and keep a recovery export for damaged collections.

## Implementation paths

| Concern | Electron under `electron-frontend/src/renderer/src` | Qt under `qt_frontend/src` |
| --- | --- | --- |
| Entry and editing | Branch the `core` route in `app/components/TabContent.tsx`. Keep `LayoutEditor.tsx` for Classic and other tabs. Add DashboardHost, editor reducer and CSS grid. | Host Classic and a DashboardPage in a stacked Overview container. Retain `OverviewPage` and `EditOverviewLayoutDialog`. Use QScrollArea, a grid canvas, child QWidgets and an edit overlay. |
| Reuse | Extract widget views from `LiveStats`, `ThermalPanel`, `DamagePanel` and `SessionPanel`. Reuse `lib/cards.tsx`, `TrackMap`, `trackMapStore` and `currentSessionForecast`. | Extract card factories and weather rendering from `components/OverviewPage.cpp` and `SessionPage.cpp`. Share `TrackMapService` and create a separate `TrackMapWidget` per instance. Preserve first-time setup previews. |
| Data routing | Replace fixed tab checks for custom Overview in `TabContent.tsx` and extend `lib/historyDependencies.ts` including graph sections. Use narrow store selectors and stable widget keys. | Extend the Overview consumer calculation in `MainWindow.cpp`. Route cached snapshots and dirty map/session updates to active widgets even when Session is hidden. Audit map settings currently sent to `sessionPage_`. |
| Settings | Integrate collection loading with `app/hooks/useAppConfiguration.ts`. Verify main/preload persistence and error reporting before using the current void setter. | Use `OverviewPage::loadLayout` for conversion. Keep `OverviewLayout` as the legacy model. Bind settings and signals by instance ID and disconnect on destruction. |

### Data and performance rules

1. Resolve the active dashboard into latest rows, history rows, V6 data types, graph sections, maximum windows and session feeds per source. Union with other required app consumers. Recompute on activation, committed option changes, source changes and mode changes. Moving a tile must cause zero subscription changes.
2. Share buffers, decoded data and map geometry. Two speed charts with 10 and 60 second windows share the 60 second request and slice independently. A weather-only dashboard needs no telemetry history. Removing the last chart releases its history demand. Preserve recording and background consumers.
3. In edit mode use the draft for previews. Coalesce dependency changes and ignore obsolete async responses after seek, switching recordings or cancelling. Suspend offscreen painting while maintaining required history. Close inactive dashboard subscriptions. Avoid constructing entire hidden pages.
4. Follow the global driver and playback cursor by default. Reuse existing A/B pairing and split views where supported. Label primary-only widgets explicitly in comparison mode. Never show file A values under file B. Clear stale values on session reset. Distinguish waiting, disconnected, missing recording data and unsupported modes.
5. Measure both clients against Classic on the same machine and recording. Record p95 frame time, memory, seek latency, requested types and history sizes for equivalent layouts, two maps, duplicated charts and the widget limit. Proposed gate for equivalent layouts is within 10% of Classic frame time and memory, with no sustained growth over 100 switches. Establish baselines before setting heavy-layout limits.

## Delivery and acceptance

| Milestone | Work and exit check |
| --- | --- |
| 0 — Inventory | Map existing cards, chart modes, feed dependencies and parity gaps. Capture Classic screenshots, settings fixtures and performance baselines. Agree on IDs, size rules and schema examples. |
| 1 — Prove both runtimes | Behind a feature flag, render the same fixture with speed, circuit and weather on both clients. Verify live updates and seek without visiting Session. Verify a weather-only variant has no chart history. |
| 2 — Editor | Implement placement, keyboard controls, inspector, undo/redo, draft lifecycle and named dashboards. Replay identical edit operations in both clients and compare normalized JSON. |
| 3 — First release | Complete wave 1, Classic copying, recovery and cross-client import/export. Ship a starter template using wave 1 only. Verify existing Overview controls, other tabs and recordings remain intact with the feature disabled. |
| 4 — Race workflows | Complete wave 2 and all three templates. Validate the Race engineer fixture above, including timing and pedals. Update `docs/frontends_parity.md` with actual differences. |
| 5 — Advanced composition | Deliver wave 3 incrementally. Require availability handling, dependency tests and performance measurements for every new widget family. |

### Release test matrix

- **Shared fixtures** cover empty and full grids, collisions, minimum sizes, breakpoint projection, duplicate IDs, migration, unknown widgets, malformed imports and Electron → Qt → Electron round trips. Compare meaningful JSON fields independent of property order.
- **Integration** covers live, disconnected startup, pause, seek forward/back, changed driver, changed track, partial recordings and two files. Test map and weather together, each alone and two copies with different options. Compare displayed values with Session at the same cursor.
- **Editor** covers cancel after deletion, undo after resize, restart after save, disk write failure, interrupted migration, deleting the active layout, keyboard-only operation and preserving a deliberately blank layout.
- **Visual** covers light/dark themes, compact and normal density, 100–200% scaling, narrow windows and ultrawide displays. Check chart labels, map clipping, scroll focus and hit targets.
- **Rollback** disables the custom host and restores Classic without deleting custom layouts. Keep Android, recording formats, parser changes, cloud sync and third-party plugins outside the initial desktop release.
