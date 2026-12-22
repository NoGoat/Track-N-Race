import { app, BrowserWindow, shell, ipcMain, Menu, Tray, nativeTheme, nativeImage, dialog, screen, clipboard } from 'electron'
import * as path from 'path'
import * as fs from 'fs'
import { join } from 'path'
import { execFile } from 'child_process'
import { configStore as store } from './configStore'
import {
  closePairingWindow,
  getPairAvailability,
  getPairServiceState,
  onPairServiceState,
  openPairingWindow,
  removePairDevice,
  respondToPairing,
  setKeychainOptIn,
  startPairService,
  stopPairService,
} from './pairHostAdapter'
import { setFatalFlushHandler } from './diagnostics'
import { hasFirstTimeSetupSwitch, registerFirstTimeSetupIpc, requestFirstTimeSetup } from './firstTimeSetup'
import { checkForUpdateOnStartup, downloadPendingUpdate, restartToUpdate, RELEASE_PAGE_URL, remindUpdateLater, skipUpdateVersion, type AvailableUpdate } from './updateChecker'
import {
  setOverride,
  getTeamColorConfig,
  setTeamColorOverrides,
  setStrategyMinimumStops,
  restartUdp,
  startBridge,
  stopBridge,
  flushRecording,
  getProtocolConfig,
  requestStatus,
  setRendererVisible,
  exportSessionParquet,
  playerLoad,
  playerPlay,
  playerPause,
  playerSeek,
  playerSeekInstalled,
  playerSetSpeed,
  playerSetDriver,
  playerSetFocusDriver,
  playerGetLapData,
  liveGetFastestLap,
  liveGetLapData,
  setLapHistoryCar,
  playerGetAllLapsData,
  playerGetWindowData,
  playerSetDataRequirements,
  playerClose,
  analysisLoadFile,
  analysisGetLapData,
  analysisLapHistory,
  analysisSetStreaming,
  analysisSetLapHistoryCar,
  analysisSetFocusDriver,
  analysisSetRowMask,
  playerSetMergedTimeline,
  analysisGetLapDataJson,
  mergedLapTimelineJson,
  analysisCompareLaps,
  analysisMap,
  analysisCloseFile,
  setOnPlaybackState,
  getActiveFilePath,
  sweepTempFiles,
  recordSchemaJson,
  getPendingRecordingChoices,
  resolveRecordingChoice,
  getTrackMapSettings,
  setTrackMapSettings,
  trackMapsCatalog,
  trackMapsGet,
  trackMapsState,
  trackMapsPin,
  trackMapsRename,
  trackMapsDelete,
  trackMapsEdit,
  type TrackMapEdit,
  trackMapsImport,
  trackMapsExport,
  trackMapsGenerate,
  trackMapsResolveRecording,
  trackMapsDirectory,
  type TrackMapSettings,
  type PlayerLoadResult,
  type RecordingChoice
} from './bridgeManager'

type ProtocolOverride = 'auto' | 'f1_24' | 'f1_25' | 'f1_26'

import iconTransparent from '../../build/icon_transparent.ico?asset'
import iconTransparentLight from '../../build/icon_transparent_light.ico?asset'
import iconTransparentPng from '../../build/icon_transparent.png?asset'
import iconTransparentLightPng from '../../build/icon_transparent_light.png?asset'

declare const __APP_VERSION__: string

console.log('[main] application module loading, pid=', process.pid)
setFatalFlushHandler(flushRecording)

// Helper to extract .tnrd or .trnd file paths from command-line arguments
function getFilePathFromArgs(argv: string[]): string | null {
  for (const arg of argv) {
    const lower = arg.toLowerCase()
    if (lower.endsWith('.tnrd') || lower.endsWith('.trnd')) {
      try {
        if (fs.existsSync(arg)) {
          return path.resolve(arg)
        }
      } catch { /* unreadable path: not a launch file */ }
    }
  }
  return null
}

// Global tracking of file path to open on startup
let startupFilePath = getFilePathFromArgs(process.argv)
let macStartupFilePath: string | null = null

// Mirrors createWindow()'s local `win` so the tray's click/menu handlers can
// reach the window outside that function's closure.
let mainWindow: BrowserWindow | null = null
let tray: Tray | null = null
const LAST_DIALOG_DIRECTORY_KEY = 'dialogs.lastDirectory'
let startupUpdateCheck: Promise<AvailableUpdate | null> | null = null
let udpListenerError: string | null = null

function publishUdpListenerStatus(error: string | null): void {
  udpListenerError = error
  for (const win of BrowserWindow.getAllWindows()) {
    if (!win.isDestroyed()) win.webContents.send('udp-status', { ok: error === null, error: error ?? undefined })
  }
}

function lastDialogDirectory(): string | undefined {
  const value = store.get(LAST_DIALOG_DIRECTORY_KEY)
  return typeof value === 'string' && value.length > 0 && fs.existsSync(value)
    ? value
    : undefined
}

function rememberDialogDirectory(selectedPath: string, selectedDirectory = false): void {
  store.set(LAST_DIALOG_DIRECTORY_KEY, selectedDirectory ? selectedPath : path.dirname(selectedPath))
}

function showWindow(): void {
  if (!mainWindow) return
  mainWindow.show()
  mainWindow.focus()
}

function expandWindowsShortPath(filePath: string): string {
  if (process.platform !== 'win32') return filePath
  try {
    return fs.realpathSync.native(filePath)
  } catch {
    return filePath
  }
}

async function openTelemetryFile(filePath: string): Promise<PlayerLoadResult> {
  // The bridge switches to playback mode itself (it ignores live UDP while a clip
  // is loaded), so there's no separate live-suspend step here.
  const result = await playerLoad(expandWindowsShortPath(filePath))
  if (!result.ok) {
    for (const win of BrowserWindow.getAllWindows()) {
      if (!win.isDestroyed()) {
        win.webContents.send(
          'player:load-failed',
          result.error || 'The file could not be read.'
        )
      }
    }
  }
  return result
}

// The bootstrap acquired the single-instance lock before loading this module,
// which lets diagnostics start before any native/application imports run.
app.on('second-instance', (_event, commandLine) => {
  console.log('[main] second-instance request:', commandLine)
  const win = BrowserWindow.getAllWindows()[0]
  if (win) {
    if (win.isMinimized()) win.restore()
    if (!win.isVisible()) win.show()
    win.focus()

    const filePath = getFilePathFromArgs(commandLine)
    if (filePath) {
      win.webContents.send('player:request-open-confirm', filePath)
    }
    if (hasFirstTimeSetupSwitch(commandLine)) requestFirstTimeSetup(win)
  }
})

registerFirstTimeSetupIpc()

// Support drag/drop or open-file events on macOS for completeness
app.on('open-file', (event, filePath) => {
  event.preventDefault()
  if (app.isReady()) {
    const win = BrowserWindow.getAllWindows()[0]
    if (win) {
      if (win.isMinimized()) win.restore()
      win.focus()
      win.webContents.send('player:request-open-confirm', filePath)
    } else {
      openTelemetryFile(filePath)
    }
  } else {
    macStartupFilePath = filePath
  }
})

ipcMain.on('store-get', (event, key: string, defaultValue: unknown) => {
  event.returnValue = store.get(key, defaultValue)
})

ipcMain.on('store-set', (_event, key: string, value: unknown) => {
  store.set(key, value)
  if (key === 'theme') updateWindowsTitleBarSymbolColor(value)
})

interface DebugSettings {
  additionalLogging: boolean
  reactScan: boolean
  webglMonitor: boolean
  memoryLog: boolean
  nodeApiExceptions: boolean
}

function debugSettings(): DebugSettings {
  return {
    additionalLogging: store.get('debug.additionalLogging', false) === true,
    reactScan: store.get('debug.reactScan', false) === true,
    webglMonitor: store.get('debug.webglMonitor', false) === true,
    memoryLog: store.get('debug.memoryLog', false) === true,
    nodeApiExceptions: store.get('debug.nodeApiExceptions', false) === true,
  }
}

function publishDebugSettings(): void {
  const settings = debugSettings()
  for (const win of BrowserWindow.getAllWindows()) {
    if (!win.isDestroyed()) win.webContents.send('debug-settings-changed', settings)
  }
}

store.onDidChange('debug.additionalLogging', publishDebugSettings)
store.onDidChange('debug.reactScan', publishDebugSettings)
store.onDidChange('debug.webglMonitor', publishDebugSettings)
store.onDidChange('debug.memoryLog', publishDebugSettings)
store.onDidChange('debug.nodeApiExceptions', publishDebugSettings)

ipcMain.handle('debug-settings-get', debugSettings)
ipcMain.on('debug-settings-set', (_event, key: keyof DebugSettings, value: unknown) => {
  if ((key !== 'additionalLogging' && key !== 'reactScan' && key !== 'webglMonitor' &&
       key !== 'memoryLog' && key !== 'nodeApiExceptions') ||
      typeof value !== 'boolean') return
  store.set(`debug.${key}`, value)
})

ipcMain.handle('updates:check-on-startup', () => {
  startupUpdateCheck ??= checkForUpdateOnStartup(__APP_VERSION__)
  return startupUpdateCheck
})

ipcMain.on('updates:skip-version', (_event, version: string) => {
  skipUpdateVersion(version)
})

ipcMain.on('updates:remind-later', () => remindUpdateLater())

ipcMain.handle('updates:open-download-page', () => shell.openExternal(RELEASE_PAGE_URL))

ipcMain.handle('updates:download', (event) => downloadPendingUpdate(progress => {
  if (!event.sender.isDestroyed()) event.sender.send('updates:progress', progress)
}))

ipcMain.handle('updates:restart', () => restartToUpdate())

ipcMain.handle('pairing:get-state', () => getPairServiceState())
ipcMain.handle('pairing:set-enabled', (_event, enabled: boolean) =>
  enabled ? startPairService() : stopPairService())
ipcMain.handle('pairing:open-window', () => openPairingWindow())
ipcMain.handle('pairing:close-window', () => closePairingWindow())
ipcMain.handle('pairing:respond', (_event, approve: boolean) => respondToPairing(approve === true))
ipcMain.handle('pairing:remove-device', (_event, id: string) => removePairDevice(id))
ipcMain.handle('pairing:get-availability', () => getPairAvailability())
ipcMain.handle('pairing:relaunch', () => {
  app.relaunch()
  app.quit()
})
// The engine reads the opt-in only at construction, so a change needs a relaunch.
ipcMain.handle('pairing:set-keychain-opt-in', async (event, optIn: boolean) => {
  const owner = BrowserWindow.fromWebContents(event.sender) ?? mainWindow ?? undefined
  const options: Electron.MessageBoxOptions = {
    type: optIn ? 'warning' : 'info',
    buttons: ['Restart Now', 'Cancel'],
    defaultId: 0,
    cancelId: 1,
    message: optIn ? 'Allow keychain access for paired mode?' : 'Turn off paired mode on macOS?',
    detail: optIn
      ? 'Track N Race will restart. Because the app is not signed, macOS will ask for your login keychain password to unlock "track-n-race Safe Storage", and may ask again after every update.'
      : 'Track N Race will restart with paired mode off. Saved pairings are kept for later.',
  }
  const { response } = owner ? await dialog.showMessageBox(owner, options) : await dialog.showMessageBox(options)
  if (response !== 0) return getPairAvailability()
  const availability = setKeychainOptIn(optIn === true)
  app.relaunch()
  app.quit()
  return availability
})
onPairServiceState(state => {
  for (const win of BrowserWindow.getAllWindows()) {
    if (!win.isDestroyed()) win.webContents.send('pairing:state', state)
  }
})

ipcMain.handle('diagnostics:open-folder', async () => {
  try {
    // initializeDiagnostics sets Electron's logs path to launch-diagnostics.
    const error = await shell.openPath(app.getPath('logs'))
    if (error) throw new Error(error)
  } catch (error) {
    dialog.showErrorBox('Unable to Open Launch Diagnostics', String(error))
  }
})

ipcMain.handle('dialog:showOpenDialog', async (event) => {
  const win = BrowserWindow.fromWebContents(event.sender) ?? mainWindow ?? undefined
  const options = {
    defaultPath: lastDialogDirectory(),
    properties: ['openDirectory'] as ('openDirectory')[]
  }
  const { canceled, filePaths } = win
    ? await dialog.showOpenDialog(win, options)
    : await dialog.showOpenDialog(options)
  if (canceled) {
    return null
  } else {
    rememberDialogDirectory(filePaths[0], true)
    return filePaths[0]
  }
})

ipcMain.handle('dialog:showOpenDialogTNRD', async (event) => {
  const win = BrowserWindow.fromWebContents(event.sender) ?? mainWindow ?? undefined
  const options = {
    defaultPath: lastDialogDirectory(),
    filters: [{ name: 'Track N Race Data', extensions: ['tnrd', 'trnd'] }],
    properties: ['openFile'] as ('openFile')[]
  }
  const { canceled, filePaths } = win
    ? await dialog.showOpenDialog(win, options)
    : await dialog.showOpenDialog(options)
  if (canceled) return null
  rememberDialogDirectory(filePaths[0])
  return filePaths[0]
})

ipcMain.handle('recording:pending-choices', () => getPendingRecordingChoices())
ipcMain.handle('recording:resolve-choice', (_event, id: unknown, choice: unknown) => {
  if (typeof id !== 'number' ||
      (choice !== 'driver_only' && choice !== 'all_drivers' && choice !== 'both')) return false
  return resolveRecordingChoice(id, choice as RecordingChoice)
})

// Player IPC — all forwarded to the bridge over stdin commands.
ipcMain.handle('player:load', async (_event, filePath: string) => {
  return openTelemetryFile(filePath)
})

// Pause forwarding the hot telemetry channels while the renderer is
// hidden/minimized/occluded (playback/recording keep running); resume on
// refocus. Prevents a background-throttled renderer from buffering an IPC
// backlog that janks badly when brought back to focus.
ipcMain.on('telemetry:record-schema', (event) => {
  try {
    event.returnValue = recordSchemaJson()
  } catch (error) {
    console.error('[records] schema unavailable:', error)
    event.returnValue = ''
  }
})
ipcMain.on('page-visibility', (_e, visible: boolean) => setRendererVisible(visible))
ipcMain.on('player:play', () => playerPlay())
ipcMain.on('player:pause', () => playerPause())
ipcMain.on('player:seek', (_event, pct: number, allHistory: boolean, rowTypeMask?: number, windowSeconds?: number, mergedTime?: number) =>
  playerSeek(pct, allHistory === true, rowTypeMask, windowSeconds, mergedTime))
ipcMain.on('player:seek-installed', (_event, requestId: number) =>
  playerSeekInstalled(requestId))
ipcMain.on('player:setSpeed', (_event, mult: number) => playerSetSpeed(mult))
ipcMain.on('player:setDriver', (_event, driverIndex: number, useRecordedRows?: boolean) =>
  playerSetDriver(driverIndex, useRecordedRows === true))
ipcMain.on('player:setFocusDriver', (_event, driverIndex: number) => playerSetFocusDriver(driverIndex))
ipcMain.on('player:getLapData', (_event, lapNum: number, rowTypeMask?: number) => playerGetLapData(lapNum, rowTypeMask))
ipcMain.on('live:getFastestLap', (_event, requestId: number) => {
  if (Number.isSafeInteger(requestId) && requestId > 0) liveGetFastestLap(requestId)
})
ipcMain.on('live:getLap', (_event, requestId: number, lapNum: number) => {
  if (Number.isSafeInteger(requestId) && requestId > 0 && Number.isSafeInteger(lapNum) && lapNum > 0)
    liveGetLapData(requestId, lapNum)
})
ipcMain.on('engine:lap-history-car', (_event, carIdx: number) => setLapHistoryCar(carIdx))
ipcMain.on('player:getAllLapsData', (_event, rowTypeMask?: number) => playerGetAllLapsData(rowTypeMask))
ipcMain.on('player:getWindowData', (_event, windowSeconds: number, rowTypeMask?: number) => playerGetWindowData(windowSeconds, rowTypeMask))
ipcMain.on('player:setDataRequirements', (_event, streamMask: number, historyMask: number,
                                          windowSeconds: number, v6Types?: number[],
                                          v6HistoryTypes?: number[]) =>
  playerSetDataRequirements(streamMask, historyMask, windowSeconds, v6Types, v6HistoryTypes))
ipcMain.on('player:close', () => {
  console.log(`[close-trace] ${new Date().toISOString()} main received player:close`)
  playerClose()
  console.log(`[close-trace] ${new Date().toISOString()} main playerClose returned`)
})
ipcMain.handle('analysis:load-file', (_event, filePath: string) => analysisLoadFile(filePath))
ipcMain.handle('analysis:get-lap-data', (
  _event, lapNum: number, rowTypeMask: number | undefined,
  source: 'file1' | 'file2', driverIndex: number,
) => analysisGetLapData(lapNum, rowTypeMask, source, driverIndex))
ipcMain.handle('analysis:merged-lap-timeline', (_event, inputJson: string) => mergedLapTimelineJson(inputJson))
ipcMain.handle('analysis:lap-history', (_event, lapNum: number, rowTypeMask: number, driverIndex: number, v6Types: number[]) =>
  analysisLapHistory(lapNum, rowTypeMask, driverIndex, v6Types))
ipcMain.on('analysis:set-streaming', (_event, enabled: boolean, driverIndex: number, longMask: number, longSeconds: number) =>
  analysisSetStreaming(enabled === true, driverIndex, longMask, longSeconds))
ipcMain.on('analysis:lap-history-car', (_event, carIdx: number) => analysisSetLapHistoryCar(carIdx))
ipcMain.on('analysis:set-focus-driver', (_event, driverIndex: number) => analysisSetFocusDriver(driverIndex))
ipcMain.on('analysis:set-row-mask', (_event, rowMask: number) => analysisSetRowMask(rowMask))
ipcMain.on('player:set-merged-timeline', (_event, inputJson: string | null) => playerSetMergedTimeline(inputJson))
ipcMain.handle('analysis:get-lap-data-json', (
  _event, lapNum: number, rowTypeMask: number | undefined,
  source: 'file1' | 'file2', driverIndex: number,
) => analysisGetLapDataJson(lapNum, rowTypeMask, source, driverIndex))
ipcMain.handle('analysis:compare-laps', (
  _event,
  currentLapNum: number,
  currentSource: 'file1' | 'file2',
  currentDriverIndex: number,
  comparisonLapNum: number,
  comparisonSource: 'file1' | 'file2',
  comparisonDriverIndex: number,
  sectorDelta: boolean,
) => analysisCompareLaps(
  currentLapNum, currentSource, currentDriverIndex,
  comparisonLapNum, comparisonSource, comparisonDriverIndex, sectorDelta))
ipcMain.handle('analysis:map', (
  _event,
  mode: 'dominance' | 'ers' | 'harvest' | 'inputs' | 'speed' | 'braking',
  currentLapNum: number,
  currentSource: 'file1' | 'file2',
  currentDriverIndex: number,
  comparisonLapNum: number | null,
  comparisonSource: 'file1' | 'file2',
  comparisonDriverIndex: number,
) => analysisMap(
  mode, currentLapNum, currentSource, currentDriverIndex,
  comparisonLapNum, comparisonSource, comparisonDriverIndex))
ipcMain.on('analysis:close-file', () => analysisCloseFile())

// The library creates "<recording>_parquet" (numbered when taken) inside the
// chosen folder; the dialog only picks where.
ipcMain.handle('player:export-parquet', async (event) => {
  const srcPath = getActiveFilePath()
  if (!srcPath) return { ok: false, error: 'No session loaded' }

  const exportDirectory = lastDialogDirectory() ?? path.dirname(srcPath)
  const win = BrowserWindow.fromWebContents(event.sender) ?? mainWindow ?? undefined
  const options: Electron.OpenDialogOptions = {
    title: 'Export Session to Parquet',
    defaultPath: exportDirectory,
    buttonLabel: 'Export Here',
    properties: ['openDirectory', 'createDirectory']
  }
  const { canceled, filePaths } = win
    ? await dialog.showOpenDialog(win, options)
    : await dialog.showOpenDialog(options)
  const destDir = filePaths[0]
  if (canceled || !destDir) return { ok: false, error: 'cancelled' }
  rememberDialogDirectory(destDir, true)

  const sender = event.sender
  return exportSessionParquet(srcPath, destDir, (pct, stage) => {
    if (!sender.isDestroyed()) sender.send('player:export-progress', pct, stage)
  })
})

// ── Track maps ──────────────────────────────────────────────────────────────

function windowFor(event: Electron.IpcMainInvokeEvent): BrowserWindow | undefined {
  return BrowserWindow.fromWebContents(event.sender) ?? mainWindow ?? undefined
}

ipcMain.handle('track-maps:get-settings', () => getTrackMapSettings())
ipcMain.handle('track-maps:set-settings', (_event, value: Partial<TrackMapSettings>) => {
  const settings = setTrackMapSettings(value && typeof value === 'object' ? value : {})
  for (const win of BrowserWindow.getAllWindows()) {
    if (!win.isDestroyed()) win.webContents.send('track-maps:settings', settings)
  }
  return settings
})
ipcMain.handle('track-maps:catalog', () => trackMapsCatalog())
ipcMain.handle('track-maps:get', (_event, id: unknown) => typeof id === 'string' ? trackMapsGet(id) : null)
ipcMain.handle('track-maps:state', () => trackMapsState())
ipcMain.handle('track-maps:pin', (_event, trackKey: unknown, mapId: unknown) => {
  if (typeof trackKey === 'string' && typeof mapId === 'string') trackMapsPin(trackKey, mapId)
})
ipcMain.handle('track-maps:rename', (_event, id: unknown, name: unknown) =>
  typeof id === 'string' && typeof name === 'string' && name.trim()
    ? trackMapsRename(id, name.trim())
    : { ok: false, id: '', error: 'A name is required' })
ipcMain.handle('track-maps:edit', (_event, id: unknown, value: unknown) => {
  if (typeof id !== 'string' || !value || typeof value !== 'object') return { ok: false, id: '', error: 'No such map' }
  const input = value as Record<string, unknown>
  const edit: TrackMapEdit = {}
  for (const key of ['display_name', 'track_name', 'circuit_name'] as const) {
    if (typeof input[key] === 'string') edit[key] = (input[key] as string).trim()
  }
  if (typeof input.rotation_deg === 'number' && Number.isFinite(input.rotation_deg)) edit.rotation_deg = input.rotation_deg
  return trackMapsEdit(id, edit)
})
ipcMain.handle('track-maps:delete', (_event, id: unknown) =>
  typeof id === 'string' ? trackMapsDelete(id) : { ok: false, id: '', error: 'No such map' })
ipcMain.handle('track-maps:resolve-recording', (_event, filePath: unknown) =>
  typeof filePath === 'string' ? trackMapsResolveRecording(filePath) : null)
ipcMain.handle('track-maps:open-folder', async () => {
  fs.mkdirSync(trackMapsDirectory(), { recursive: true })
  const error = await shell.openPath(trackMapsDirectory())
  if (error) dialog.showErrorBox('Unable to Open Maps Folder', error)
})
ipcMain.handle('track-maps:import', async (event) => {
  const win = windowFor(event)
  const options = {
    title: 'Import Map',
    defaultPath: lastDialogDirectory(),
    filters: [{ name: 'Track Map', extensions: ['json'] }],
    properties: ['openFile', 'multiSelections'] as ('openFile' | 'multiSelections')[],
  }
  const { canceled, filePaths } = win ? await dialog.showOpenDialog(win, options) : await dialog.showOpenDialog(options)
  if (canceled || filePaths.length === 0) return { ok: false, id: '', error: 'cancelled' }
  rememberDialogDirectory(filePaths[0])
  let last = { ok: false, id: '', error: '' }
  const errors: string[] = []
  for (const filePath of filePaths) {
    last = await trackMapsImport(filePath)
    if (!last.ok) errors.push(`${path.basename(filePath)}: ${last.error}`)
  }
  return errors.length ? { ok: false, id: last.id, error: errors.join('\n') } : last
})
ipcMain.handle('track-maps:export', async (event, id: unknown, suggestedName: unknown) => {
  if (typeof id !== 'string') return { ok: false, id: '', error: 'No such map' }
  const base = (typeof suggestedName === 'string' && suggestedName.trim() ? suggestedName.trim() : 'track-map')
    .replace(/[\\/:*?"<>|]+/g, '-')
  const win = windowFor(event)
  const options = {
    title: 'Export Map',
    defaultPath: path.join(lastDialogDirectory() ?? app.getPath('documents'), `${base}.json`),
    filters: [{ name: 'Track Map', extensions: ['json'] }],
  }
  const { canceled, filePath } = win ? await dialog.showSaveDialog(win, options) : await dialog.showSaveDialog(options)
  if (canceled || !filePath) return { ok: false, id, error: 'cancelled' }
  rememberDialogDirectory(filePath)
  return trackMapsExport(id, filePath)
})
ipcMain.handle('track-maps:generate', async (event) => {
  const win = windowFor(event)
  const options = {
    title: 'Generate Map from Recording',
    defaultPath: lastDialogDirectory(),
    filters: [{ name: 'Track N Race Data', extensions: ['tnrd'] }],
    properties: ['openFile'] as ('openFile')[],
  }
  const { canceled, filePaths } = win ? await dialog.showOpenDialog(win, options) : await dialog.showOpenDialog(options)
  if (canceled || filePaths.length === 0) return { ok: false, id: '', error: 'cancelled' }
  rememberDialogDirectory(filePaths[0])
  return trackMapsGenerate(filePaths[0])
})

ipcMain.on('udp-restart', async (event) => {
  try {
    const error = await restartUdp()
    publishUdpListenerStatus(error)
    event.reply('udp-restart-result', error ? { ok: false, error } : { ok: true })
  } catch (err) {
    const error = String(err)
    console.error('[udp] Listener restart failed:', err)
    publishUdpListenerStatus(error)
    event.reply('udp-restart-result', { ok: false, error })
  }
})

ipcMain.handle('udp-get-status', () => ({
  ok: udpListenerError === null,
  error: udpListenerError ?? undefined,
}))

ipcMain.handle('protocol-get-config', () => {
  return getProtocolConfig()
})

ipcMain.on('protocol-set-override', (_event, value: ProtocolOverride) => {
  setOverride(value)
})

ipcMain.handle('protocol-get-team-colors', () => {
  return getTeamColorConfig()
})

ipcMain.on('protocol-set-team-colors', (_event, value: unknown) => {
  setTeamColorOverrides(value)
})

ipcMain.on('protocol-request-status', () => {
  requestStatus()
})

ipcMain.on('strategy-set-minimum-stops', (_event, value: number) => {
  setStrategyMinimumStops(value)
})



type TaskbarTheme = 'light' | 'dark'

function nativeTaskbarTheme(): TaskbarTheme {
  return nativeTheme.shouldUseDarkColors ? 'dark' : 'light'
}

function getWindowsTaskbarTheme(): Promise<TaskbarTheme> {
  if (process.platform !== 'win32') return Promise.resolve(nativeTaskbarTheme())

  return new Promise((resolve) => {
    execFile(
      'reg.exe',
      [
        'query',
        'HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize',
        '/v',
        'SystemUsesLightTheme'
      ],
      { encoding: 'utf8', windowsHide: true, timeout: 1000 },
      (error, stdout) => {
        if (!error) {
          const match = /SystemUsesLightTheme\s+REG_DWORD\s+(0x\d+)/.exec(stdout)
          if (match) {
            resolve(parseInt(match[1], 16) === 1 ? 'light' : 'dark')
            return
          }
        }

        resolve(nativeTaskbarTheme())
      }
    )
  })
}

function windowsTitleBarSymbolColor(theme: unknown): string {
  return theme === 'light' ? '#000000' : '#ffffff'
}

function updateWindowsTitleBarSymbolColor(theme: unknown): void {
  if (process.platform !== 'win32' || !mainWindow || mainWindow.isDestroyed()) return
  if (store.get('nativeTitlebar', false) as boolean) return

  mainWindow.setTitleBarOverlay({
    color: '#00000000',
    symbolColor: windowsTitleBarSymbolColor(theme),
    height: 40,
  })
}

function createWindow(): void {
  console.log('[main] createWindow() start')
  const taskbarTheme = nativeTaskbarTheme()
  const iconPath = taskbarTheme === 'light' ? iconTransparentLight : iconTransparent
  const useNativeTitlebar = store.get('nativeTitlebar', false) as boolean
  const isMacOS = process.platform === 'darwin'
  const useTitleBarOverlay = (process.platform === 'win32' || process.platform === 'linux') && !useNativeTitlebar

  // Size the window to 60% of the primary display's work area. workAreaSize is
  // in DIPs, so this already accounts for the display's scale factor.
  const { workAreaSize } = screen.getPrimaryDisplay()
  const width = Math.max(1200, Math.round(workAreaSize.width * 0.6))
  const height = Math.max(700, Math.round(workAreaSize.height * 0.6))

  const win = new BrowserWindow({
    width,
    height,
    minWidth: 1200,
    minHeight: 700,
    backgroundColor: '#0f172a',
    frame: useNativeTitlebar || isMacOS || useTitleBarOverlay,
    ...(isMacOS && !useNativeTitlebar ? {
      titleBarStyle: 'hidden' as const,
      trafficLightPosition: { x: 14, y: 14 },
    } : {}),
    ...(useTitleBarOverlay ? {
      titleBarStyle: 'hidden' as const,
      titleBarOverlay: {
        color: '#00000000',
        ...(process.platform === 'win32' ? {
          symbolColor: windowsTitleBarSymbolColor(store.get('theme', 'dark')),
        } : {}),
        height: 40,
      },
    } : {}),
    icon: iconPath,
    webPreferences: {
      preload: join(__dirname, '../preload/index.js'),
      sandbox: false,
    },
  })
  mainWindow = win

  // Electron disables Chromium's visual pinch zoom by default. Enable the
  // non-layout, trackpad-driven magnification in development for close UI
  // inspection, while leaving packaged application behavior unchanged.
  if (process.env['ELECTRON_RENDERER_URL']) {
    void win.webContents.setVisualZoomLevelLimits(1, 5).catch(error => {
      console.error('[main] failed to enable development pinch zoom:', error)
    })
  }

  win.on('ready-to-show', () => win.show())

  ipcMain.on('window-minimize', () => {
    if (win.isFullScreen()) {
      win.once('leave-full-screen', () => win.minimize())
      win.setFullScreen(false)
    } else {
      win.minimize()
    }
  })
  ipcMain.on('window-maximize', () => {
    if (win.isFullScreen()) {
      win.setFullScreen(false)
    } else if (win.isMaximized()) {
      win.unmaximize()
    } else {
      win.maximize()
    }
  })
  ipcMain.on('window-close',       () => win.close())
  ipcMain.on('window-fullscreen',  () => win.setFullScreen(!win.isFullScreen()))
  ipcMain.on('window-minimize-to-tray', () => win.hide())

  win.on('maximize',          () => win.webContents.send('window-maximized', true))
  win.on('unmaximize',        () => win.webContents.send('window-maximized', false))
  win.on('enter-full-screen', () => win.webContents.send('window-fullscreen-changed', true))
  win.on('leave-full-screen', () => win.webContents.send('window-fullscreen-changed', false))

  win.webContents.setWindowOpenHandler(({ url }) => {
    shell.openExternal(url)
    return { action: 'deny' }
  })

  win.webContents.on('render-process-gone', (_event, details) => {
    console.error('[main] render-process-gone:', details)
  })
  win.webContents.on('console-message', (details) => {
    const location = details.sourceId ? ` (${details.sourceId}:${details.lineNumber})` : ''
    const text = `[renderer] ${details.message}${location}`
    if (details.level === 'error') console.error(text)
    else if (details.level === 'warning') console.warn(text)
    else if (details.level === 'debug') console.debug(text)
    else console.info(text)
  })
  win.webContents.on('preload-error', (_event, preloadPath, error) => {
    console.error('[main] preload-error:', preloadPath, error)
  })
  win.webContents.on('did-start-loading', () => {
    console.log('[main] renderer did-start-loading')
  })
  win.webContents.on('did-finish-load', () => {
    console.log('[main] renderer did-finish-load')
  })
  win.webContents.on('did-fail-load', (_event, errorCode, errorDescription, validatedURL) => {
    console.error('[main] did-fail-load:', errorCode, errorDescription, validatedURL)
  })
  win.on('unresponsive', () => {
    console.error('[main] window unresponsive')
  })
  win.on('closed', () => {
    console.log('[main] window closed')
  })

  setOnPlaybackState((state) => {
    if (!win.isDestroyed()) {
      win.webContents.send('playback_state', state)
    }
  })

  win.webContents.on('did-finish-load', () => {
    const fileToOpen = startupFilePath || macStartupFilePath
    if (fileToOpen) {
      openTelemetryFile(fileToOpen)
      startupFilePath = null
      macStartupFilePath = null
    }
  })

  // if (process.env['ELECTRON_RENDERER_URL']) {
    win.webContents.on('before-input-event', (event, input) => {
      if (input.type === 'keyDown' && input.control && input.shift && input.key === 'I') {
        if (win.webContents.isDevToolsOpened()) {
          win.webContents.closeDevTools()
        } else {
          win.webContents.openDevTools()
        }
        event.preventDefault()
      }
    })
  // }

  // In dev, electron-vite sets ELECTRON_RENDERER_URL
  if (process.env['ELECTRON_RENDERER_URL']) {
    console.log('[main] loadURL', process.env['ELECTRON_RENDERER_URL'])
    win.loadURL(process.env['ELECTRON_RENDERER_URL'])
  } else {
    win.loadFile(join(__dirname, '../renderer/index.html'))
  }
  console.log('[main] createWindow() end')
}

console.log('[main] awaiting app.whenReady()')
app.whenReady().then(() => {
  console.log('[main] app.whenReady() resolved')
  if (process.platform === 'win32') {
    app.setAppUserModelId(app.isPackaged ? 'com.tracknrace' : process.execPath)
  }

  Menu.setApplicationMenu(null)

  // Reclaim decompression temp files leaked by prior runs (or the native app) that
  // exited abnormally. Safe here: secondary instances already exited above, so we
  // hold the single-instance lock and no other session's temp is at risk.
  sweepTempFiles()

  console.log('[main] calling startBridge()')
  const { bridgeError: bridgeStartupError, udpError } = startBridge()
  publishUdpListenerStatus(bridgeStartupError ?? udpError)
  console.log('[main] calling createWindow()')
  createWindow()
  if (bridgeStartupError) {
    const bridgeErrorReport = [
      'Track N Race native telemetry bridge startup failure',
      `App version: ${app.isPackaged ? __APP_VERSION__ : 'Next'}`,
      `Electron: ${process.versions.electron}`,
      `Chrome: ${process.versions.chrome}`,
      `Node: ${process.versions.node}`,
      `Platform: ${process.platform} ${process.arch}`,
      `OS version: ${process.getSystemVersion()}`,
      '',
      bridgeStartupError
    ].join('\n')

    setImmediate(async () => {
      // Electron 44+: writeText is async; finish the copy before the modal blocks.
      await clipboard.writeText(bridgeErrorReport).catch(() => {})
      dialog.showErrorBox(
        'Telemetry Bridge Failed to Load',
        'Track N Race will continue without the native telemetry bridge. However, pretty much nothing will work.\n\n' +
        'The full diagnostic report and stack trace have been copied to your clipboard. ' +
        'Paste them into a message to the developer.\n\n' +
        bridgeErrorReport
      )
    })
  }

  // Tray icons are decoded by a different, more restrictive loader than
  // BrowserWindow's `icon` option (no .ico support on Linux), so use a PNG here.
  function trayPngForTheme(theme: TaskbarTheme): Electron.NativeImage {
    const path = theme === 'light' ? iconTransparentLightPng : iconTransparentPng
    const size = process.platform === 'darwin' ? 20 : 32
    return nativeImage.createFromPath(path).resize({ width: size, height: size })
  }

  const initialTheme = nativeTaskbarTheme()
  tray = new Tray(trayPngForTheme(initialTheme))
  tray.setToolTip('Track N Race')
  tray.setContextMenu(Menu.buildFromTemplate([
    { label: 'Show', click: showWindow },
    { label: 'Quit', click: () => app.quit() }
  ]))
  tray.on('click', showWindow)

  // Track the current icon path to prevent redundant win.setIcon calls
  let lastIconPath = initialTheme === 'light' ? iconTransparentLight : iconTransparent
  let taskbarThemeQueryInFlight = false

  async function updateTaskbarIconIfNeeded(): Promise<void> {
    if (taskbarThemeQueryInFlight) return
    taskbarThemeQueryInFlight = true

    try {
      const taskbarTheme = await getWindowsTaskbarTheme()
      const currentIconPath = taskbarTheme === 'light' ? iconTransparentLight : iconTransparent

      if (currentIconPath !== lastIconPath) {
        lastIconPath = currentIconPath
        for (const win of BrowserWindow.getAllWindows()) {
          if (!win.isDestroyed()) {
            win.setIcon(currentIconPath)
          }
        }
        if (tray && !tray.isDestroyed()) {
          tray.setImage(trayPngForTheme(taskbarTheme))
        }
      }
    } finally {
      taskbarThemeQueryInFlight = false
    }
  }

  // Update on nativeTheme change
  nativeTheme.on('updated', () => {
    void updateTaskbarIconIfNeeded()
  })

  // Reconcile the immediate nativeTheme fallback with the Windows taskbar setting.
  void updateTaskbarIconIfNeeded()

  // Poll fallback (1.5s interval) to guarantee detection of custom taskbar theme changes
  const pollInterval = setInterval(() => {
    void updateTaskbarIconIfNeeded()
  }, 1500)

  app.on('will-quit', () => {
    console.log('[main] will-quit')
    clearInterval(pollInterval)
    stopPairService(false)
    const recordingEnabled = store.get('logging.enabled', false) as boolean
    // Without an active recording, bypass native teardown: reader workers may
    // hold the engine mutex or keep libuv alive, and none of their results can
    // be consumed during shutdown. Preserve the existing orderly flush/finalize
    // path whenever recording is enabled.
    stopBridge(!recordingEnabled)
    process.exit(0)
  })


  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) {
      createWindow()
    } else {
      showWindow()
    }
  })
}).catch((err) => {
  console.error('[main] app.whenReady() rejected:', err)
})

app.on('window-all-closed', () => {
  console.log('[main] window-all-closed')
  app.quit()
})

app.on('quit', (_event, exitCode) => {
  console.log('[main] app quit, exitCode =', exitCode)
})

app.on('browser-window-created', (_event, window) => {
  console.log('[main] browser-window-created, id=', window.id)
})

app.on('web-contents-created', (_event, contents) => {
  console.log('[main] web-contents-created, id=', contents.id, 'type=', contents.getType())
})

app.on('render-process-gone', (_event, _webContents, details) => {
  console.error('[main] app-level render-process-gone:', details)
  flushRecording()
})

app.on('child-process-gone', (_event, details) => {
  console.error('[main] child-process-gone:', details)
  flushRecording()
})
