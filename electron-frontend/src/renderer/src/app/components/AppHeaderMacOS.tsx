import { memo, useMemo, useRef, type Dispatch, type SetStateAction } from 'react'
import Select from '../../lib/AnimatedSelect'
import { Columns2, Columns3, Pencil, PictureInPicture2, Settings2 } from 'lucide-react'
import { useTelemetryStore } from '../../stores/telemetryStore'
import { buildSelectStyles } from '../../lib/selectStyles'
import { selectComponents } from '../../lib/selectComponents'
import { sessionAccent } from '../../components/SessionPanel'
import { getChartWindowOptionGroups, TAB_OPTIONS, type ChartWindow, type Tab, type Theme, type TitlebarUpdateInterval } from '../appConfig'
import type { BannerItem } from '../bannerHelpers'
import SessionTimer from './SessionTimer'
import AnimatedAutoWidth from './AnimatedAutoWidth'
import DriverSelect from '../../components/DriverSelect'
import type { DriverOption } from '../../lib/driverOptions'
import { formatTabOptionLabel } from './TabOptionLabel'
import { titlebarWindowFormatter } from './TitlebarWindowLabel'
import SyncedTooltipIcon from './SyncedTooltipIcon'
import TitlebarToolLabel, { toolLabelProps } from './TitlebarToolLabel'
import TitlebarFiles from './TitlebarFiles'
import TitlebarDrivers from './TitlebarDrivers'
import { TITLEBAR_SPACER_STYLE, useTitlebarFit } from '../hooks/useTitlebarFit'
import { fileDateLabels } from '../../lib/secondaryFile'
import { groupReferenceLapOptions, type ReferenceLapOption } from '../../lib/secondaryComparison'
import { formatLapPickerGroup, isGroupedLapMenu, lapPickerClassNames, lapPickerStyles, titlebarLapPickerFormatter } from '../../lib/lapPickerMenu'
import type { SecondaryFileData } from '../../components/AnalyzeScreen'

const lapMenuStyles = lapPickerStyles()
const tabSelectStyles = buildSelectStyles(true, { menuWidth: '120px' })
const windowSelectStyles = buildSelectStyles(true, { labelStyleGroupHeadings: true, menuWidth: '7rem', scrollableMenu: false })

interface AppHeaderProps {
  actualNativeTitlebar: boolean
  activeBanner: BannerItem | null
  editOpen: boolean
  filename?: string
  headerVisible: boolean
  isFullscreen: boolean
  isMaximized: boolean
  inputCursorSyncEnabled: boolean
  sectorBoundariesEnabled: boolean
  /** Side-by-side A | B charts; off by default, B's laps then sit in the lap selectors. */
  fileSplitEnabled: boolean
  /** A race against a non-race session: the other file's laps are comparison laps only, never side by side. */
  fileSplitLocked?: boolean
  setFileSplitEnabled: (enabled: boolean) => void
  onClosePlayback: () => void
  onSelectPlaybackFile: () => void
  secondaryFile: SecondaryFileData | null
  secondaryLoading: boolean
  secondaryError: string | null
  onSelectSecondaryFile: () => void
  onCloseSecondaryFile: () => void
  chartWindow: ChartWindow
  driverOptions: DriverOption[]
  driverSelectorVisible: boolean
  driverSelectorDisabled: boolean
  selectedDriverIdx: number | null
  clAvailable: boolean
  referenceLapNum: number | null
  referenceLapOptions: ReferenceLapOption[]
  setEditOpen: Dispatch<SetStateAction<boolean>>
  setHeaderVisible: (visible: boolean) => void
  setInputCursorSyncEnabled: (enabled: boolean) => void
  setSectorBoundariesEnabled: (enabled: boolean) => void
  setChartWindow: (window: ChartWindow) => void
  setSelectedDriverIdx: (driverIndex: number) => void
  /** The car followed in the second file; -1 is its recorded player. */
  secondaryDriverIdx: number
  setSecondaryDriverIdx: (driverIndex: number) => void
  setReferenceLapNum: (lapNum: number | null) => void
  setSettingsOpen: (open: boolean) => void
  onOpenUdpSettings: () => void
  setTab: (tab: Tab) => void
  settingsOpen: boolean
  tab: Tab
  theme: Theme
  titlebarUpdateInterval: TitlebarUpdateInterval
  udpListenerError: string | null
}

export default memo(function AppHeader({
  actualNativeTitlebar, activeBanner, editOpen, filename, isFullscreen, inputCursorSyncEnabled, sectorBoundariesEnabled, fileSplitEnabled, setFileSplitEnabled,
  onClosePlayback, onSelectPlaybackFile, secondaryFile, fileSplitLocked = false, secondaryLoading, secondaryError, onSelectSecondaryFile, onCloseSecondaryFile, chartWindow, clAvailable, driverOptions, driverSelectorVisible, driverSelectorDisabled, selectedDriverIdx, secondaryDriverIdx, setSecondaryDriverIdx, setEditOpen,
  referenceLapNum, referenceLapOptions, setInputCursorSyncEnabled, setSectorBoundariesEnabled, setChartWindow, setSelectedDriverIdx, setReferenceLapNum, setSettingsOpen, setTab, settingsOpen, tab, theme,
  titlebarUpdateInterval, udpListenerError, onOpenUdpSettings,
}: AppHeaderProps) {
  const sessionType = useTelemetryStore(state => state.session?.session_type)
  const editable = tab === 'core' || tab === 'input' || tab === 'misc' || tab === 'power' || tab === 'tyres' || tab === 'session' || tab === 'timing_tower' || tab === 'stint' || tab === 'damage'
  const sectorBoundariesAvailable = tab === 'core' || tab === 'input' || tab === 'misc' || tab === 'power' || tab === 'tyres'
  // Needs a second file and a page whose charts split (Trends included).
  const fileSplitAvailable = !!secondaryFile && !fileSplitLocked && (sectorBoundariesAvailable || tab === 'stint')
  // Trends plots per-lap graphs: no sectors, but its graphs share a tooltip.
  const cursorSyncAvailable = sectorBoundariesAvailable || tab === 'stint'
  const accent = sessionType !== undefined ? sessionAccent(sessionType, theme !== 'light') : null
  const instantLabels = theme === 'refresh'
  const isSafetyCarEnding = activeBanner?.sub === 'Ending'
    && (activeBanner.label === 'Safety Car' || activeBanner.label === 'Virtual Safety Car')
  const recordingOpen = Boolean(filename)
  const windowOptionGroups = useMemo(
    () => getChartWindowOptionGroups(clAvailable, recordingOpen),
    [clAvailable, recordingOpen],
  )
  const windowOptions = useMemo(() => windowOptionGroups.flatMap(group => group.options), [windowOptionGroups])
  const referenceLapMenu = useMemo(() => groupReferenceLapOptions(referenceLapOptions), [referenceLapOptions])
  const displayedWindow = typeof chartWindow !== 'number' && chartWindow !== 'AL' && chartWindow !== 'SL' && (!clAvailable || (chartWindow === 'RL' && !filename)) ? 30 : chartWindow
  const selectedLapVisible = recordingOpen && chartWindow === 'RL'
  // Two files open: one picker for both files' drivers (Drivers 2). When the
  // title bar runs out of room it hides the app title, then shortens the
  // drivers to three-letter codes.
  const twoDrivers = driverSelectorVisible && secondaryFile !== null
  const [dateA, dateB] = twoDrivers ? fileDateLabels(filename, secondaryFile.filename) : [null, null]
  const headerRef = useRef<HTMLElement>(null)
  // Narrower windows give the race-event banner room at fixed breakpoints: the
  // title goes first, then the drivers become codes, then the lap and window
  // pickers' labels shorten, then the dropdowns lose their padding. The page
  // picker keeps its full size.
  const fit = useTitlebarFit(headerRef, secondaryFile !== null)
  const compactLabels = fit >= 3
  const formatLapValue = useMemo(() => titlebarLapPickerFormatter(compactLabels), [compactLabels])
  const formatWindowValue = useMemo(() => titlebarWindowFormatter(compactLabels), [compactLabels])

  return (
    <div
      className={isFullscreen ? 'h-10 shrink-0' : ''}
    >
      <header
        ref={headerRef}
        className={`relative flex items-center gap-3 ${fit >= 4 ? 'titlebar--tight' : ''} ${actualNativeTitlebar ? 'pl-2 pr-4' : isFullscreen ? 'px-4' : 'pl-20 pr-4'} h-10 select-none ${
          isFullscreen
            ? 'opacity-100 translate-y-0'
            : 'sticky top-0 z-10'
        }`}
        style={activeBanner
          ? { background: `${activeBanner.color}18`, borderColor: `${activeBanner.color}50`, WebkitAppRegion: actualNativeTitlebar ? 'no-drag' : 'drag' }
          : { background: 'var(--bg-panel)', borderColor: 'var(--border)', WebkitAppRegion: actualNativeTitlebar ? 'no-drag' : 'drag' }}
      >
        <div style={{ WebkitAppRegion: 'no-drag' }}>
          <AnimatedAutoWidth measureKey={tab}>
            <Select options={TAB_OPTIONS} value={TAB_OPTIONS.find(option => option.value === tab) ?? null} onChange={option => option && setTab(option.value as Tab)} formatOptionLabel={formatTabOptionLabel} styles={tabSelectStyles} components={selectComponents} isSearchable={false} menuPortalTarget={document.body} />
          </AnimatedAutoWidth>
        </div>

        <TitlebarFiles
          filename={filename}
          sessionType={sessionType}
          accent={accent}
          closeHoverClass="hover:text-[#e10600]"
          onClosePlayback={onClosePlayback}
          onSelectPlaybackFile={onSelectPlaybackFile}
          secondaryFile={secondaryFile}
          secondaryLoading={secondaryLoading}
          secondaryError={secondaryError}
          onSelectSecondaryFile={onSelectSecondaryFile}
          onCloseSecondaryFile={onCloseSecondaryFile}
        />

        {udpListenerError && (
          <button
            type="button"
            title={udpListenerError}
            onClick={onOpenUdpSettings}
            style={{ WebkitAppRegion: 'no-drag' }}
            className="shrink-0 rounded border border-red-500/60 bg-red-500/15 px-2 py-0.5 text-[10px] font-bold uppercase tracking-wide text-red-400 hover:bg-red-500/25"
          >
            UDP error
          </button>
        )}

        <div data-titlebar-spacer className="min-w-0 overflow-hidden px-2 pointer-events-none" style={TITLEBAR_SPACER_STYLE}>
          {activeBanner && (
            <div className="mx-auto flex max-w-full min-w-0 items-center justify-center gap-2 overflow-hidden">
              <span className="max-w-full shrink-0 truncate ty-banner text-xs font-black uppercase tracking-[0.2em]" style={{ color: `color-mix(in srgb, ${activeBanner.color} 72%, var(--text-primary))` }}>
                {activeBanner.label}{isSafetyCarEnding && ` ${activeBanner.sub}`}
              </span>
              {activeBanner.sub && !isSafetyCarEnding && <><span className="shrink-0 text-xs text-[var(--text-secondary)]">·</span><span className="min-w-0 truncate text-xs text-[var(--text-secondary)]">{activeBanner.sub}</span></>}
            </div>
          )}
        </div>
        <SessionTimer comparisonMode={clAvailable && (chartWindow === 'PL' || chartWindow === 'FL' || (chartWindow === 'RL' && !!filename)) ? chartWindow : null} referenceLapNum={referenceLapNum} updateInterval={titlebarUpdateInterval} />

        <div className={`titlebar-lap-slot ${selectedLapVisible ? 'titlebar-lap-slot--visible' : ''}`}>
          <div className="titlebar-lap-slot__inner" style={{ WebkitAppRegion: 'no-drag' }}>
            <Select options={referenceLapMenu} formatOptionLabel={formatLapValue} formatGroupLabel={formatLapPickerGroup} value={referenceLapOptions.find(option => option.value === referenceLapNum) ?? null} onChange={option => setReferenceLapNum(option?.value ?? null)} placeholder="1" styles={isGroupedLapMenu(referenceLapMenu) ? lapMenuStyles.grouped : lapMenuStyles.flat} classNames={lapPickerClassNames} classNamePrefix="titlebar-select" components={selectComponents} isSearchable={false} menuPortalTarget={document.body} />
          </div>
        </div>

        {twoDrivers && (
          <TitlebarDrivers
            aOptions={driverOptions}
            aSelected={selectedDriverIdx}
            aDisabled={driverSelectorDisabled}
            onChangeA={setSelectedDriverIdx}
            secondaryFile={secondaryFile}
            bSelected={secondaryDriverIdx}
            onChangeB={setSecondaryDriverIdx}
            dateA={dateA ?? 'File A'}
            dateB={dateB ?? 'File B'}
            compact={fit >= 2}
          />
        )}

        {driverSelectorVisible && !twoDrivers && (
          <div title={driverSelectorDisabled
            ? 'This recording saved only your driver.'
            : 'Drivers marked Public have private status and damage values hidden by the game.'} style={{ WebkitAppRegion: 'no-drag' }}>
            <AnimatedAutoWidth measureKey={`${selectedDriverIdx}:${fit}`}>
              <DriverSelect options={driverOptions} selectedDriverIdx={selectedDriverIdx} disabled={driverSelectorDisabled} onChange={idx => { if (idx !== null) setSelectedDriverIdx(idx) }} portal titlebarCompact={fit >= 2} classNamePrefix="titlebar-select" />
            </AnimatedAutoWidth>
          </div>
        )}

        <div style={{ WebkitAppRegion: 'no-drag' }}>
          <AnimatedAutoWidth measureKey={`${displayedWindow}:${fit}`}>
            <Select options={windowOptionGroups} value={windowOptions.find(option => option.value === displayedWindow) ?? null} onChange={option => option && setChartWindow(option.value)} formatOptionLabel={formatWindowValue} styles={windowSelectStyles} classNamePrefix="titlebar-select" components={selectComponents} isSearchable={false} menuPortalTarget={document.body} />
          </AnimatedAutoWidth>
        </div>

        <button onClick={() => setSettingsOpen(true)} aria-label="Settings" {...toolLabelProps('Settings', instantLabels)} style={{ WebkitAppRegion: 'no-drag' }} className={`titlebar-tool p-1.5 rounded transition-colors ${settingsOpen ? 'titlebar-tool--active bg-[var(--border-focus)] text-white' : 'text-[var(--text-secondary)] hover:text-[var(--text-primary)] hover:bg-[var(--border)]'}`}><Settings2 size={13} /></button>
        <button
          onClick={() => fileSplitAvailable && setFileSplitEnabled(!fileSplitEnabled)}
          disabled={!fileSplitAvailable}
          aria-label="Side-by-side Charts"
          aria-pressed={fileSplitAvailable && fileSplitEnabled}
          {...toolLabelProps(fileSplitAvailable ? 'Side-by-side Charts' : undefined, instantLabels)}
          style={{ WebkitAppRegion: 'no-drag' }}
          className={`titlebar-tool p-1.5 rounded transition-colors ${!fileSplitAvailable ? 'titlebar-tool--disabled text-[var(--text-inactive)] cursor-not-allowed' : fileSplitEnabled ? 'titlebar-tool--active bg-[var(--border-focus)] text-white' : 'text-[var(--text-secondary)] hover:text-[var(--text-primary)] hover:bg-[var(--border)]'}`}
        ><Columns2 size={13} /></button>
        <button
          onClick={() => sectorBoundariesAvailable && setSectorBoundariesEnabled(!sectorBoundariesEnabled)}
          disabled={!sectorBoundariesAvailable}
          aria-label="Sector Boundaries"
          aria-pressed={sectorBoundariesAvailable && sectorBoundariesEnabled}
          {...toolLabelProps(sectorBoundariesAvailable ? 'Sector Boundaries' : undefined, instantLabels)}
          style={{ WebkitAppRegion: 'no-drag' }}
          className={`titlebar-tool p-1.5 rounded transition-colors ${!sectorBoundariesAvailable ? 'titlebar-tool--disabled text-[var(--text-inactive)] cursor-not-allowed' : sectorBoundariesEnabled ? 'titlebar-tool--active bg-[var(--border-focus)] text-white' : 'text-[var(--text-secondary)] hover:text-[var(--text-primary)] hover:bg-[var(--border)]'}`}
        ><Columns3 size={13} /></button>
        <button
          onClick={() => cursorSyncAvailable && setInputCursorSyncEnabled(!inputCursorSyncEnabled)}
          disabled={!cursorSyncAvailable}
          aria-label="Synchronize Tooltip"
          aria-pressed={cursorSyncAvailable && inputCursorSyncEnabled}
          {...toolLabelProps(cursorSyncAvailable ? 'Synchronize Tooltip' : undefined, instantLabels)}
          style={{ WebkitAppRegion: 'no-drag' }}
          className={`titlebar-tool p-1.5 rounded transition-colors ${!cursorSyncAvailable ? 'titlebar-tool--disabled text-[var(--text-inactive)] cursor-not-allowed' : inputCursorSyncEnabled ? 'titlebar-tool--active bg-[var(--border-focus)] text-white' : 'text-[var(--text-secondary)] hover:text-[var(--text-primary)] hover:bg-[var(--border)]'}`}
        ><SyncedTooltipIcon size={13} /></button>
        <button onClick={() => editable && setEditOpen(value => !value)} aria-label="Edit layout" {...toolLabelProps('Edit layout', instantLabels)} style={{ WebkitAppRegion: 'no-drag' }} className={`titlebar-tool p-1.5 rounded transition-colors ${!editable ? 'titlebar-tool--disabled text-[var(--text-inactive)] cursor-not-allowed' : editOpen ? 'titlebar-tool--active bg-[var(--border-focus)] text-white' : 'text-[var(--text-secondary)] hover:text-[var(--text-primary)] hover:bg-[var(--border)]'}`}><Pencil size={13} /></button>
        <button onClick={() => window.windowControls.minimizeToTray()} aria-label="Background Mode" {...toolLabelProps('Background Mode', instantLabels)} style={{ WebkitAppRegion: 'no-drag' }} className="titlebar-tool hidden p-1.5 rounded transition-colors text-[var(--text-secondary)] hover:text-[var(--text-primary)] hover:bg-[var(--border)] shrink-0"><PictureInPicture2 size={13} /></button>
        <TitlebarToolLabel enabled={instantLabels} />
      </header>
    </div>
  )
})
