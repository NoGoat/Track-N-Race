import { Fragment, useEffect, useLayoutEffect, useRef, useState, memo } from 'react'
import { flushSync } from 'react-dom'
import { Bug, Clock, Network, Sun, Map, AlertTriangle, Radio, X, Info, HardDrive, ScrollText, ChevronDown, ExternalLink, Globe, Folder, LineChart, Shrink, MoveVertical, LayoutGrid, Smartphone, Palette, RotateCcw } from 'lucide-react'
import QRCode from 'qrcode'
import type { PairAvailability, PairServiceState } from '../types'
import {
  GRAPH_GROUPS, ALL_GRAPH_SECTIONS, COMPACT_GROUPS, compactPreset, DENSITY_OPTIONS, TYRE_LEVEL_OPTIONS, WEATHER_LEVEL_OPTIONS, HEADER_LEVEL_OPTIONS,
  TYRE_Y_AXIS_SECTIONS, POWER_Y_AXIS_SECTIONS, ANALYSIS_Y_AXIS_SECTIONS,
  type GraphViewState, type GraphView, type CompactState, type DensityMode, type ChartYAxisState, type YAxisBehavior,
} from '../lib/graphSections'
import iconTransparent from '../assets/icon_transparent.png'
import iconTransparentLight from '../assets/icon_transparent_light.png'
import { ATTRIBUTIONS, ATTRIBUTION_SECTIONS } from '../data/attributions'
import type { ChartFrameRate } from '../lib/timechart/frameRate'
import { BUTTON_CLASS } from '../lib/buttonStyles'
import type { PageLayouts, Theme, TitlebarUpdateInterval } from '../app/appConfig'
import { useModalPresence } from '../lib/useModalPresence'
import Select from '../lib/AnimatedSelect'
import { buildSelectStyles } from '../lib/selectStyles'
import { selectComponents } from '../lib/selectComponents'
import ColorPicker from './ColorPicker'
import EditMapModal from './EditMapModal'
import { PcAddressList, preferredAddress, useNetworkInterfaces } from './PcAddressList'
import { ConnectionCheck } from './ConnectionCheck'
import { useTrackMapStore, useTrackMapStoreInit } from '../stores/trackMapStore'
import type { TrackMapCatalogEntry, TrackMapResult } from '../types'

declare const __APP_VERSION__: string | undefined

const TRENDS_LAYOUT_OPTIONS = [
  { value: 'separate' as const, label: 'Separate' },
  { value: 'combined' as const, label: 'Combined' },
  { value: 'combinedNoRecharge' as const, label: 'Combined (without Recharge)' },
  { value: 'bars' as const, label: 'Bars' },
]

export type SettingsCategory = 'appearance' | 'teamColors' | 'layout' | 'graphs' | 'yAxis' | 'compact' | 'notifications' | 'map' | 'network' | 'pairing' | 'protocol' | 'storage' | 'debug'

interface Props {
  isOpen: boolean
  // Category to show when the modal opens; null keeps the last one viewed.
  openCategory?: SettingsCategory | null
  onClose: () => void
  tyreView: 'cards' | 'graphs'
  onTyreViewChange: (v: 'cards' | 'graphs') => void
  tyreWearMode: 'wear' | 'life'
  onTyreWearModeChange: (v: 'wear' | 'life') => void
  bannerDuration: number
  onBannerDurationChange: (v: number) => void
  theme: Theme
  onThemeChange: (v: Theme) => void
  sectorColors: boolean
  onSectorColorsChange: (v: boolean) => void
  driversMode: 'dots' | 'both' | 'labels'
  onDriversModeChange: (v: 'dots' | 'both' | 'labels') => void
  mapTimeout: number
  onMapTimeoutChange: (v: number) => void
  detectedGameLabel: string
  detectedWarningFormat: number | null
  forcedWarningFormat: number | null
  nativeTitlebar: boolean
  onNativeTitlebarChange: (v: boolean) => void
  titlebarUpdateInterval: TitlebarUpdateInterval
  onTitlebarUpdateIntervalChange: (v: TitlebarUpdateInterval) => void
  reduceAnimations: boolean
  onReduceAnimationsChange: (v: boolean) => void
  fpsInFocus: ChartFrameRate
  onFpsInFocusChange: (v: ChartFrameRate) => void
  fpsOutOfFocus: ChartFrameRate
  onFpsOutOfFocusChange: (v: ChartFrameRate) => void
  mapDimmed: boolean
  onMapDimmedChange: (v: boolean) => void
  pageLayouts: PageLayouts
  onPageLayoutsChange: (v: PageLayouts) => void
  secondaryHorizontalCrosshairEnabled: boolean
  onSecondaryHorizontalCrosshairEnabledChange: (v: boolean) => void
  secondaryVerticalCrosshairEnabled: boolean
  onSecondaryVerticalCrosshairEnabledChange: (v: boolean) => void
  graphView: GraphViewState
  onGraphViewChange: (v: GraphViewState) => void
  compact: CompactState
  onCompactChange: (v: CompactState) => void
  chartYAxis: ChartYAxisState
  onChartYAxisChange: (v: ChartYAxisState) => void
}

type Option<T> = { value: T; label: string }

export const SegmentedControl = memo(function SegmentedControl<T extends string | number | boolean>({
  options, value, onChange,
}: {
  options: Option<T>[]
  value: T
  onChange: (v: T) => void
}) {
  const containerRef = useRef<HTMLDivElement>(null)
  const itemRefs = useRef(new globalThis.Map<string, HTMLButtonElement>())
  const [indicator, setIndicator] = useState<{ left: number; width: number } | null>(null)

  useLayoutEffect(() => {
    const el = itemRefs.current.get(String(value))
    if (!el) return

    const updateIndicator = () => {
      setIndicator(current => {
        const next = { left: el.offsetLeft, width: el.offsetWidth }
        return current !== null && current.left === next.left && current.width === next.width ? current : next
      })
    }

    updateIndicator()
    const container = containerRef.current
    const resizeObserver = new ResizeObserver(updateIndicator)
    if (container) resizeObserver.observe(container)
    resizeObserver.observe(el)
    return () => resizeObserver.disconnect()
  }, [value, options])

  return (
    <div ref={containerRef} className="relative flex gap-1 isolate">
      {indicator && (
        <div
          aria-hidden="true"
          className="pointer-events-none absolute bottom-0 left-0 h-[2px] rounded-full bg-[var(--border-focus)] transition-[transform,width] duration-[220ms] ease-[cubic-bezier(0.22,1,0.36,1)]"
          style={{
            width: indicator.width,
            transform: `translateX(${indicator.left}px)`,
          }}
        />
      )}
      {options.map((opt) => {
        const active = opt.value === value
        return (
          <button
            key={String(opt.value)}
            ref={(node) => {
              if (node) itemRefs.current.set(String(opt.value), node)
              else itemRefs.current.delete(String(opt.value))
            }}
            onClick={() => onChange(opt.value)}
            className={`relative z-10 px-3 py-1 text-xs font-medium ty-nav whitespace-nowrap transition-colors border-b-2 border-transparent ${
              active
                ? 'ty-nav-on text-[var(--text-primary)]'
                : 'text-[var(--text-secondary)] hover:text-[var(--text-primary)]'
            }`}
          >
            {opt.label}
          </button>
        )
      })}
    </div>
  )
}) as <T extends string | number | boolean>(props: { options: Option<T>[]; value: T; onChange: (v: T) => void }) => React.ReactElement

export const Toggle = memo(function Toggle({ value, onChange }: { value: boolean; onChange: (v: boolean) => void }) {
  return (
    <button
      role="switch"
      aria-checked={value}
      onClick={() => onChange(!value)}
      className={`relative inline-flex w-10 h-[22px] rounded-full transition-colors duration-200 focus:outline-none active:scale-95 ${
        value ? 'bg-[var(--border-focus)]' : 'bg-[var(--border-muted)]'
      }`}
    >
      <span className={`absolute top-[3px] w-4 h-4 rounded-full bg-white shadow-sm transition-transform duration-200 ${
        value ? 'translate-x-[22px]' : 'translate-x-[3px]'
      }`} />
    </button>
  )
})

export const Row = memo(function Row({ label, description, warning, children }: {
  label: string
  description: React.ReactNode
  warning?: string
  children: React.ReactNode
}) {
  return (
    <div className="flex items-center justify-between gap-8 px-4 py-3.5 rounded-xl">
      <div className="flex-1 min-w-0">
        <p className="ty-name text-sm font-semibold text-[var(--text-primary)] leading-none">{label}</p>
        <p className="text-xs text-[var(--text-muted)] mt-1.5 leading-relaxed">{description}</p>
        {warning && (
          <div className="flex items-center gap-1.5 mt-2">
            <AlertTriangle size={10} color="#f59e0b" className="shrink-0" />
            <span className="text-[10px] text-amber-500/80">{warning}</span>
          </div>
        )}
      </div>
      <div className="shrink-0">{children}</div>
    </div>
  )
})

const MAP_SOURCE_LABELS: Record<string, string> = { generated: 'Generated', imported: 'Imported', edited: 'Edited' }

function savedMapDetails(entry: TrackMapCatalogEntry): string {
  const parts = [MAP_SOURCE_LABELS[entry.source] ?? entry.source]
  if (entry.track_length_m > 0) parts.push(`${(entry.track_length_m / 1000).toFixed(3)} km`)
  if (entry.laps_used > 0) parts.push(`${entry.laps_used} ${entry.laps_used === 1 ? 'lap' : 'laps'}`)
  if (entry.created_at > 0) parts.push(new Date(entry.created_at).toLocaleDateString())
  return parts.join(' · ')
}

// Settings ▸ Map: modded maps, generating them, and the saved ones.
const ModdedMapsSettings = memo(function ModdedMapsSettings({ isDark }: { isDark: boolean }) {
  useTrackMapStoreInit()
  const settings = useTrackMapStore(state => state.settings)
  const catalog = useTrackMapStore(state => state.catalog)
  const [busy, setBusy] = useState<string | null>(null)
  const [message, setMessage] = useState<string | null>(null)
  const [editingId, setEditingId] = useState<string | null>(null)
  const saved = catalog.maps.filter(entry => entry.source !== 'builtin')

  const run = async (label: string, action: () => Promise<TrackMapResult>, done?: string) => {
    setBusy(label)
    setMessage(null)
    try {
      const result = await action()
      if (!result.ok && result.error !== 'cancelled') setMessage(result.error || 'Something went wrong')
      else if (result.ok && done) setMessage(done)
    } finally {
      setBusy(null)
    }
  }

  return (
    <>
      <Row label="Modded Maps" description="Pick any map for a track and match maps to the cars.">
        <Toggle value={settings.modded} onChange={value => void window.trackMapsBridge.setSettings({ modded: value })} />
      </Row>
      {settings.modded && (
        <Row label="Generate Maps" description="Build and save a map when none fits the track.">
          <Toggle value={settings.generate} onChange={value => void window.trackMapsBridge.setSettings({ generate: value })} />
        </Row>
      )}
      <div className="mx-4 mt-2">
        <div className="flex items-center justify-between gap-3">
          <p className="text-[9px] uppercase tracking-[0.2em] text-[var(--text-muted)]">Saved maps</p>
          <div className="flex items-center gap-1.5">
            <button className={BUTTON_CLASS} disabled={busy !== null}
              onClick={() => void run('generate', () => window.trackMapsBridge.generateFromRecording(), 'Map saved')}>
              {busy === 'generate' ? 'Generating…' : 'From Recording…'}
            </button>
            <button className={BUTTON_CLASS} disabled={busy !== null}
              onClick={() => void run('import', () => window.trackMapsBridge.importMaps())}>
              Import…
            </button>
            <button className={BUTTON_CLASS} onClick={() => void window.trackMapsBridge.openFolder()}>
              <Folder size={12} />
            </button>
          </div>
        </div>
        {saved.length === 0 ? (
          <p className="py-5 text-xs text-[var(--text-muted)]">No saved maps.</p>
        ) : saved.map(entry => (
          <div key={entry.id} className="mt-2 flex items-center gap-3 rounded-lg border border-[var(--border-muted)] px-3 py-2.5">
            <div className="min-w-0 flex-1">
              <p className="truncate text-xs font-semibold text-[var(--text-primary)]">{entry.name}</p>
              <p className="text-[10px] text-[var(--text-muted)]">{savedMapDetails(entry)}</p>
            </div>
            <button className={BUTTON_CLASS} disabled={busy !== null}
              onClick={() => setEditingId(entry.id)}>Edit</button>
            <button className={BUTTON_CLASS} disabled={busy !== null}
              onClick={() => void run('export', () => window.trackMapsBridge.exportMap(entry.id, entry.name))}>Export</button>
            <button className={BUTTON_CLASS} disabled={busy !== null}
              onClick={() => void run('delete', () => window.trackMapsBridge.remove(entry.id))}>Delete</button>
          </div>
        ))}
        {message && <p className="mt-3 whitespace-pre-line text-xs text-[var(--text-muted)]">{message}</p>}
      </div>
      <EditMapModal mapId={editingId} isDark={isDark} onClose={() => setEditingId(null)} />
    </>
  )
})

type RestartStatus = 'idle' | 'applying' | 'ok' | 'error'
type UdpForwardTarget = { address: string; port: number }
type TeamColorFormat = '2024' | '2025' | '2026'
type TeamColorPreset = { id: number; name: string; color: string; group: string }
// Which drivers a recording keeps, per session category (tnrp::RecordingScope).
type RecordingScope = 'all_drivers' | 'driver_only' | 'both' | 'ask'
type RecordingScopeCategory = 'practice' | 'qualifying' | 'race' | 'timeTrial'
const RECORDING_SCOPE_OPTIONS: { value: RecordingScope; label: string }[] = [
  { value: 'all_drivers', label: 'All Drivers' },
  { value: 'driver_only', label: 'Driver Only' },
  { value: 'both', label: 'Both' },
  { value: 'ask', label: 'Ask' },
]
const RECORDING_SCOPE_CATEGORIES: { key: RecordingScopeCategory; label: string }[] = [
  { key: 'practice', label: 'Practice' },
  { key: 'qualifying', label: 'Qualifying' },
  { key: 'race', label: 'Race' },
  { key: 'timeTrial', label: 'Time Trial' },
]

// Which finished recordings are deleted (tnrp::RecordingDiscard).
type RecordingDiscardRule = 'never' | 'no_complete_lap' | 'shorter_than'
const RECORDING_DISCARD_OPTIONS: { value: RecordingDiscardRule; label: string }[] = [
  { value: 'never', label: 'Never' },
  { value: 'no_complete_lap', label: 'No Full Lap' },
  { value: 'shorter_than', label: 'Too Short' },
]

type TeamColorCatalog = Record<string, TeamColorPreset[]>
type TeamColorOverrides = Record<string, Record<string, string>>
const TEAM_COLOR_SOURCE_OPTIONS: Option<'fixed' | 'livery'>[] = [
  { value: 'fixed', label: 'Fixed' },
  { value: 'livery', label: 'Livery' },
]
const TEAM_COLOR_GROUP_SOURCE_OPTIONS: Option<'fixed' | 'livery'>[] = [
  { value: 'fixed', label: 'Fixed colors' },
  { value: 'livery', label: 'Livery colors' },
]

function loadForwardTargets(): UdpForwardTarget[] {
  const value = window.electronStore.get('udp.forwardTargets', [])
  if (!Array.isArray(value)) return []
  return value.slice(0, 15).flatMap((item): UdpForwardTarget[] => {
    if (!item || typeof item !== 'object') return []
    const candidate = item as Record<string, unknown>
    return typeof candidate.address === 'string' && typeof candidate.port === 'number'
      ? [{ address: candidate.address, port: candidate.port }]
      : []
  })
}

function isIpv4Address(value: string): boolean {
  const parts = value.trim().split('.')
  return parts.length === 4 && parts.every(part => /^\d{1,3}$/.test(part) && Number(part) <= 255)
}

const Settings = memo(function Settings({
  isOpen, openCategory = null, onClose,
  tyreView, onTyreViewChange,
  tyreWearMode, onTyreWearModeChange,
  bannerDuration, onBannerDurationChange,
  theme, onThemeChange,
  sectorColors, onSectorColorsChange,
  driversMode, onDriversModeChange,
  mapTimeout, onMapTimeoutChange,
  detectedGameLabel,
  detectedWarningFormat,
  forcedWarningFormat,
  nativeTitlebar,
  onNativeTitlebarChange,
  titlebarUpdateInterval,
  onTitlebarUpdateIntervalChange,
  reduceAnimations,
  onReduceAnimationsChange,
  fpsInFocus,
  onFpsInFocusChange,
  fpsOutOfFocus,
  onFpsOutOfFocusChange,
  mapDimmed,
  onMapDimmedChange,
  pageLayouts,
  onPageLayoutsChange,
  secondaryHorizontalCrosshairEnabled,
  onSecondaryHorizontalCrosshairEnabledChange,
  secondaryVerticalCrosshairEnabled,
  onSecondaryVerticalCrosshairEnabledChange,
  graphView,
  onGraphViewChange,
  compact,
  onCompactChange,
  chartYAxis,
  onChartYAxisChange,
}: Props) {
  const modalPresence = useModalPresence(isOpen)
  const [activeCategory, setActiveCategory] = useState<SettingsCategory>('appearance')
  const [view, setView] = useState<'category' | 'about' | 'attributions'>('category')
  const [expandedLicense, setExpandedLicense] = useState<string | null>(null)
  const settingsContentRef = useRef<HTMLDivElement>(null)
  const settingsNavigationSequence = useRef(0)
  const settingsSidebarRef = useRef<HTMLDivElement>(null)
  const settingsSidebarItemRefs = useRef(new globalThis.Map<string, HTMLButtonElement>())
  const [sidebarIndicator, setSidebarIndicator] = useState<{ top: number; height: number } | null>(null)
  const selectedSidebarItem = view === 'category' ? activeCategory : view

  useLayoutEffect(() => {
    if (!isOpen || !openCategory) return
    setActiveCategory(openCategory)
    setView('category')
  }, [isOpen, openCategory])

  useLayoutEffect(() => {
    const sidebar = settingsSidebarRef.current
    const item = settingsSidebarItemRefs.current.get(selectedSidebarItem)
    if (!sidebar || !item) return

    const updateIndicator = () => {
      setSidebarIndicator(current => {
        const next = { top: item.offsetTop, height: item.offsetHeight }
        return current !== null && current.top === next.top && current.height === next.height ? current : next
      })
    }

    updateIndicator()
    const resizeObserver = new ResizeObserver(updateIndicator)
    resizeObserver.observe(sidebar)
    resizeObserver.observe(item)
    return () => resizeObserver.disconnect()
  }, [modalPresence.mounted, selectedSidebarItem])

  function navigateToSettingsView(
    nextView: 'category' | 'about' | 'attributions',
    nextCategory = activeCategory,
  ): void {
    if (nextView === view && (nextView !== 'category' || nextCategory === activeCategory)) return

    const updateView = () => {
      setActiveCategory(nextCategory)
      setView(nextView)
    }
    const content = settingsContentRef.current
    if (reduceAnimations || !content) {
      settingsNavigationSequence.current += 1
      content?.getAnimations().forEach(animation => animation.cancel())
      updateView()
      return
    }

    const sequence = ++settingsNavigationSequence.current
    content.getAnimations().forEach(animation => animation.cancel())
    const currentOpacity = getComputedStyle(content).opacity
    const fadeOut = content.animate(
      [{ opacity: currentOpacity }, { opacity: 0 }],
      { duration: 90, easing: 'cubic-bezier(0.4, 0, 1, 1)', fill: 'both' },
    )

    void fadeOut.finished.then(() => {
      if (sequence !== settingsNavigationSequence.current) return
      flushSync(updateView)
      fadeOut.cancel()

      const fadeIn = content.animate(
        [
          { opacity: 0, transform: 'translateY(10px)' },
          { opacity: 1, transform: 'translateY(0)' },
        ],
        { duration: 210, easing: 'cubic-bezier(0.16, 1, 0.3, 1)', fill: 'both' },
      )
      void fadeIn.finished.then(() => fadeIn.cancel(), () => {})
    }, () => {})
  }
  
  const [loggingEnabled, setLoggingEnabled] = useState<boolean>(() => window.electronStore.get('logging.enabled', false) as boolean)
  const [additionalLoggingEnabled, setAdditionalLoggingEnabled] = useState<boolean>(
    () => window.electronStore.get('debug.additionalLogging', false) === true,
  )
  const [reactScanEnabled, setReactScanEnabled] = useState<boolean>(
    () => window.electronStore.get('debug.reactScan', false) === true,
  )
  const [webglMonitorEnabled, setWebglMonitorEnabled] = useState<boolean>(
    () => window.electronStore.get('debug.webglMonitor', false) === true,
  )
  const [memoryLogEnabled, setMemoryLogEnabled] = useState<boolean>(
    () => window.electronStore.get('debug.memoryLog', false) === true,
  )
  const [nodeApiExceptionsEnabled, setNodeApiExceptionsEnabled] = useState<boolean>(
    () => window.electronStore.get('debug.nodeApiExceptions', false) === true,
  )
  const [updateChecksEnabled, setUpdateChecksEnabled] = useState<boolean>(() => window.electronStore.get('updates.enabled', true) as boolean)
  const [loggingDirectory, setLoggingDirectory] = useState<string>(() => window.electronStore.get('logging.directory', '') as string)
  const [recordingScopes, setRecordingScopes] = useState<Record<RecordingScopeCategory, RecordingScope>>(() => {
    const read = (category: RecordingScopeCategory): RecordingScope => {
      const value = window.electronStore.get(`logging.scope.${category}`, 'all_drivers')
      return RECORDING_SCOPE_OPTIONS.some(option => option.value === value) ? value as RecordingScope : 'all_drivers'
    }
    return { practice: read('practice'), qualifying: read('qualifying'), race: read('race'), timeTrial: read('timeTrial') }
  })
  
  const [discardRule, setDiscardRule] = useState<RecordingDiscardRule>(() => {
    const value = window.electronStore.get('logging.discard.rule', 'never')
    return RECORDING_DISCARD_OPTIONS.some(option => option.value === value) ? value as RecordingDiscardRule : 'never'
  })
  const [discardSeconds, setDiscardSeconds] = useState<string>(
    () => String(window.electronStore.get('logging.discard.seconds', 60)),
  )

  const [port, setPort]         = useState<number>(() => window.electronStore.get('udp.port', 20777) as number)
  const [addr, setAddr]         = useState<string>(() => window.electronStore.get('udp.bindAddress', '0.0.0.0') as string)
  const pcInterfaces = useNetworkInterfaces()
  const [pcAddress, setPcAddress] = useState('')
  const [connectionCheckOpen, setConnectionCheckOpen] = useState(false)
  useEffect(() => {
    if (pcInterfaces.length > 0) setPcAddress(address => address || preferredAddress(pcInterfaces))
  }, [pcInterfaces])
  const [forwardingEnabled, setForwardingEnabled] = useState<boolean>(
    () => window.electronStore.get('udp.forwardingEnabled', false) as boolean,
  )
  const [forwardTargets, setForwardTargets] = useState<UdpForwardTarget[]>(loadForwardTargets)
  const [udpStatus, setUdpStatus] = useState<RestartStatus>('idle')
  const [errorMsg, setErrorMsg]   = useState('')
  const [protocolOverride, setProtocolOverride] = useState<'auto' | 'f1_24' | 'f1_25' | 'f1_26'>(
    () => (window.electronStore.get('udp.protocol', 'auto') as 'auto' | 'f1_24' | 'f1_25' | 'f1_26')
  )
  const [pairing, setPairing] = useState<PairServiceState | null>(null)
  const [pairAvailability, setPairAvailability] = useState<PairAvailability | null>(null)
  const [pairQr, setPairQr] = useState<string | null>(null)
  const [teamColorFormat, setTeamColorFormat] = useState<TeamColorFormat>('2026')
  const [teamColorCatalog, setTeamColorCatalog] = useState<TeamColorCatalog>({})
  const [teamColorOverrides, setTeamColorOverrides] = useState<TeamColorOverrides>({})

  useEffect(() => {
    void window.pairingBridge.getState().then(setPairing)
    void window.pairingBridge.getAvailability().then(setPairAvailability)
    return window.pairingBridge.onState(setPairing)
  }, [])

  useEffect(() => {
    let current = true
    void window.protocolBridge.getTeamColors().then(config => {
      if (!current) return
      setTeamColorCatalog(config.catalog)
      setTeamColorOverrides(config.overrides)
    })
    return () => { current = false }
  }, [])

  useEffect(() => {
    let current = true
    if (!pairing?.qrPayload) {
      setPairQr(null)
      return () => { current = false }
    }
    void QRCode.toDataURL(pairing.qrPayload, { width: 240, margin: 2,
      color: { dark: '#111827', light: '#ffffff' } })
      .then(value => { if (current) setPairQr(value) })
    return () => { current = false }
  }, [pairing?.qrPayload])

  if (!modalPresence.mounted) return null

  const portValid = Number.isInteger(port) && port >= 1 && port <= 65535
  const forwardTargetsValid = !forwardingEnabled || forwardTargets.every(target =>
    isIpv4Address(target.address) && Number.isInteger(target.port) && target.port >= 1 && target.port <= 65535 &&
    !(target.port === port && (target.address.trim().startsWith('127.') || target.address.trim() === addr.trim())),
  )
  const dirty     = port !== (window.electronStore.get('udp.port', 20777) as number)
                 || addr !== (window.electronStore.get('udp.bindAddress', '0.0.0.0') as string)
                 || forwardingEnabled !== (window.electronStore.get('udp.forwardingEnabled', false) as boolean)
                 || JSON.stringify(forwardTargets) !== JSON.stringify(loadForwardTargets())

  async function applyUdp() {
    if (!portValid || !forwardTargetsValid || udpStatus === 'applying') return
    setUdpStatus('applying')
    const normalizedForwardTargets = forwardTargets.map(target => ({
      address: target.address.trim(), port: target.port,
    }))
    setForwardTargets(normalizedForwardTargets)
    window.electronStore.set('udp.port', port)
    window.electronStore.set('udp.bindAddress', addr)
    window.electronStore.set('udp.forwardingEnabled', forwardingEnabled)
    window.electronStore.set('udp.forwardTargets', normalizedForwardTargets)
    const result = await window.udpBridge.restart()
    if (result.ok) {
      setUdpStatus('ok')
    } else {
      setErrorMsg(result.error ?? 'Unknown error')
      setUdpStatus('error')
    }
    setTimeout(() => setUdpStatus('idle'), 2500)
  }

  function handleProtocolOverrideChange(v: 'auto' | 'f1_24' | 'f1_25' | 'f1_26') {
    setProtocolOverride(v)
    window.protocolBridge.setOverride(v)
  }

  function commitTeamColorOverrides(next: TeamColorOverrides): void {
    setTeamColorOverrides(next)
    window.protocolBridge.setTeamColors(next)
  }

  function setTeamColor(format: TeamColorFormat, team: TeamColorPreset, color: string): void {
    const normalized = color.toUpperCase()
    const next = { ...teamColorOverrides, [format]: { ...(teamColorOverrides[format] ?? {}) } }
    if (normalized === team.color.toUpperCase()) delete next[format][String(team.id)]
    else next[format][String(team.id)] = normalized
    if (Object.keys(next[format]).length === 0) delete next[format]
    commitTeamColorOverrides(next)
  }

  function resetTeamColorGroup(format: TeamColorFormat, teams: TeamColorPreset[]): void {
    const next = { ...teamColorOverrides }
    const remaining = { ...(next[format] ?? {}) }
    for (const team of teams) delete remaining[String(team.id)]
    if (Object.keys(remaining).length === 0) delete next[format]
    else next[format] = remaining
    commitTeamColorOverrides(next)
  }

  function setTeamColorSource(format: TeamColorFormat, teams: TeamColorPreset[], source: 'fixed' | 'livery'): void {
    if (format === '2024') return
    const next = { ...teamColorOverrides }
    const remaining = { ...(next[format] ?? {}) }
    for (const team of teams) {
      if (source === 'livery') remaining[String(team.id)] = 'livery'
      else if (remaining[String(team.id)] === 'livery') delete remaining[String(team.id)]
    }
    if (Object.keys(remaining).length === 0) delete next[format]
    else next[format] = remaining
    commitTeamColorOverrides(next)
  }

  async function handleSelectDirectory() {
    const dir = await window.fsBridge.selectDirectory()
    if (dir) {
      setLoggingDirectory(dir)
      window.electronStore.set('logging.directory', dir)
    }
  }

  function handleRecordingScopeChange(category: RecordingScopeCategory, scope: RecordingScope) {
    setRecordingScopes(current => ({ ...current, [category]: scope }))
    window.electronStore.set(`logging.scope.${category}`, scope)
  }

  function handleDiscardRuleChange(rule: RecordingDiscardRule) {
    setDiscardRule(rule)
    window.electronStore.set('logging.discard.rule', rule)
  }

  // Saved when editing ends, so a half-typed number never becomes the limit.
  function commitDiscardSeconds() {
    const parsed = Math.round(Number(discardSeconds))
    const seconds = Number.isFinite(parsed) && parsed > 0 ? Math.min(parsed, 3600) : 60
    setDiscardSeconds(String(seconds))
    window.electronStore.set('logging.discard.seconds', seconds)
  }

  function handleLoggingToggle(val: boolean) {
    setLoggingEnabled(val)
    window.electronStore.set('logging.enabled', val)
  }

  function handleUpdateChecksToggle(value: boolean) {
    setUpdateChecksEnabled(value)
    window.electronStore.set('updates.enabled', value)
  }

  function handleAdditionalLoggingToggle(value: boolean) {
    setAdditionalLoggingEnabled(value)
    window.debugBridge.setAdditionalLogging(value)
  }

  function handleReactScanToggle(value: boolean) {
    setReactScanEnabled(value)
    window.debugBridge.setReactScan(value)
  }

  function handleWebglMonitorToggle(value: boolean) {
    setWebglMonitorEnabled(value)
    window.debugBridge.setWebglMonitor(value)
  }

  function handleMemoryLogToggle(value: boolean) {
    setMemoryLogEnabled(value)
    window.debugBridge.setMemoryLog(value)
  }

  function handleNodeApiExceptionsToggle(value: boolean) {
    setNodeApiExceptionsEnabled(value)
    window.debugBridge.setNodeApiExceptions(value)
  }



  const inputCls = 'bg-[var(--bg-input)] border border-[var(--border-muted)] rounded-lg text-xs text-[var(--text-primary)] px-3 h-8 outline-none focus:border-[var(--border-focus)] transition-colors w-full tabular-nums'

  const CATEGORIES = [
    { id: 'appearance' as const, label: 'Appearance', icon: <Sun size={14} />, color: '#f59e0b' },
    { id: 'teamColors' as const, label: 'Team Colors', icon: <Palette size={14} />, color: '#ec4899' },
    { id: 'layout' as const, label: 'Layout', icon: <LayoutGrid size={14} />, color: '#f97316' },
    { id: 'graphs' as const, label: 'Graphs', icon: <LineChart size={14} />, color: '#0ea5e9' },
    { id: 'yAxis' as const, label: 'Y Axis Behavior', icon: <MoveVertical size={14} />, color: '#6366f1' },
    { id: 'compact' as const, label: 'Compact', icon: <Shrink size={14} />, color: '#14b8a6' },
    { id: 'notifications' as const, label: 'Notifications', icon: <Clock size={14} />, color: '#8b5cf6' },
    { id: 'map' as const, label: 'Map', icon: <Map size={14} />, color: '#10b981' },
    { id: 'network' as const, label: 'Network', icon: <Network size={14} />, color: '#0ea5e9' },
    { id: 'pairing' as const, label: 'Paired Devices', icon: <Smartphone size={14} />, color: '#8b5cf6' },
    { id: 'protocol' as const, label: 'Protocol', icon: <Radio size={14} />, color: '#e879f9' },
    { id: 'storage' as const, label: 'Data Storage', icon: <HardDrive size={14} />, color: '#10b981' },
    { id: 'debug' as const, label: 'Debug', icon: <Bug size={14} />, color: '#f43f5e' },
  ]

  const renderAppearance = () => (
    <div className="flex flex-col gap-1">
      <Row label="Theme" description="Interface colours and type">
        <SegmentedControl<Theme>
          options={[
            { value: 'dark', label: 'Dark' },
            { value: 'midnight', label: 'Midnight' },
            { value: 'refresh', label: 'Refresh' },
            { value: 'light', label: 'Light' },
          ]}
          value={theme} onChange={onThemeChange}
        />
      </Row>
      <Row label="Tyre View Mode" description="How tyre data is displayed in the Overview tab">
        <SegmentedControl
          options={[{ value: 'cards' as const, label: 'Cards' }, { value: 'graphs' as const, label: 'Graphs' }]}
          value={tyreView} onChange={onTyreViewChange}
        />
      </Row>
      <Row label="Tyre Wear Graph Mode" description="Whether graphs show remaining tyre life or accumulated wear">
        <SegmentedControl
          options={[{ value: 'life' as const, label: 'Tyre Life' }, { value: 'wear' as const, label: 'Tyre Wear' }]}
          value={tyreWearMode} onChange={onTyreWearModeChange}
        />
      </Row>
      <Row
        label="Native Titlebar"
        description="Enable the operating system's native titlebar and window frame borders instead of the custom frameless titlebar."
        warning="Requires restarting the application to apply."
      >
        <Toggle value={nativeTitlebar} onChange={onNativeTitlebarChange} />
      </Row>
      <Row label="Delta Updates" description="How often the session timer and lap-comparison delta refresh.">
        <SegmentedControl<TitlebarUpdateInterval>
          options={[
            { value: 0, label: 'Realtime' },
            { value: 250, label: '250 ms' },
            { value: 500, label: '500 ms' },
            { value: 1000, label: '1 second' },
          ]}
          value={titlebarUpdateInterval}
          onChange={onTitlebarUpdateIntervalChange}
        />
      </Row>
      <Row
        label="Reduce Animations"
        description="Disable motion effects across the app, including position-swap transitions and flashes in the Standings table."
      >
        <Toggle value={reduceAnimations} onChange={onReduceAnimationsChange} />
      </Row>
      <Row label="FPS in focus" description="Maximum chart frame rate while the application window is focused.">
        <SegmentedControl<ChartFrameRate>
          options={[
            { value: 0, label: 'Pause' },
            { value: 1, label: '1' },
            { value: 10, label: '10' },
            { value: 30, label: '30' },
            { value: 60, label: '60' },
            { value: 120, label: '120' },
            { value: 'display', label: 'Match display' },
          ]}
          value={fpsInFocus}
          onChange={onFpsInFocusChange}
        />
      </Row>
      <Row label="FPS out of focus" description="Maximum chart frame rate while the application window is not focused.">
        <SegmentedControl<ChartFrameRate>
          options={[
            { value: 0, label: 'Pause' },
            { value: 1, label: '1' },
            { value: 10, label: '10' },
            { value: 30, label: '30' },
            { value: 60, label: '60' },
            { value: 120, label: '120' },
            { value: 'display', label: 'Match display' },
          ]}
          value={fpsOutOfFocus}
          onChange={onFpsOutOfFocusChange}
        />
      </Row>
    </div>
  )

  const GroupLabel = ({ children }: { children: React.ReactNode }) => (
    <div className="ty-h2 px-4 pt-4 pb-1 text-[10px] font-semibold uppercase tracking-widest text-[var(--text-muted)]">{children}</div>
  )

  const renderLayout = () => (
    <div className="flex flex-col gap-1">
      <GroupLabel>Inputs</GroupLabel>
      <Row
        label="Chart Layout"
        description="Arrange the Input page as a grid or a vertical stack. Every chart keeps its own selectable horizontal axis."
      >
        <SegmentedControl
          options={[
            { value: 'grid' as const, label: 'Grid' },
            { value: 'vertical' as const, label: 'Vertical' },
          ]}
          value={pageLayouts.input}
          onChange={(input) => onPageLayoutsChange({ ...pageLayouts, input })}
        />
      </Row>
      <Row
        label="Pedal Charts"
        description="Combined uses a signed centre line; Combined 2 overlays both inputs from 0–100%; Split uses two independent charts."
      >
        <SegmentedControl
          options={[
            { value: 'combined' as const, label: 'Combined' },
            { value: 'combined2' as const, label: 'Combined 2' },
            { value: 'split' as const, label: 'Split' },
          ]}
          value={pageLayouts.inputPedals}
          onChange={(inputPedals) => onPageLayoutsChange({ ...pageLayouts, inputPedals })}
        />
      </Row>
      <GroupLabel>Misc</GroupLabel>
      <Row
        label="G-Force Charts"
        description="Show lateral and longitudinal G-force together or as two aligned charts."
      >
        <SegmentedControl
          options={[
            { value: 'combined' as const, label: 'Combined' },
            { value: 'split' as const, label: 'Split' },
          ]}
          value={pageLayouts.miscGForce}
          onChange={(miscGForce) => onPageLayoutsChange({ ...pageLayouts, miscGForce })}
        />
      </Row>
      <Row
        label="Ride Height Charts"
        description="Show front and rear ride height together or as two aligned charts."
      >
        <SegmentedControl
          options={[
            { value: 'combined' as const, label: 'Combined' },
            { value: 'split' as const, label: 'Split' },
          ]}
          value={pageLayouts.miscRideHeight}
          onChange={(miscRideHeight) => onPageLayoutsChange({ ...pageLayouts, miscRideHeight })}
        />
      </Row>
      <GroupLabel>Power</GroupLabel>
      <Row
        label="Chart Layout"
        description="Arrange the Power charts as a 2×2 grid or an aligned vertical stack. Every chart keeps its own selectable horizontal axis."
      >
        <SegmentedControl
          options={[
            { value: 'grid' as const, label: 'Grid' },
            { value: 'vertical' as const, label: 'Vertical' },
          ]}
          value={pageLayouts.power}
          onChange={(power) => onPageLayoutsChange({ ...pageLayouts, power })}
        />
      </Row>
      <GroupLabel>Tyres</GroupLabel>
      <Row
        label="Chart Layout"
        description="Arrange the Tyres charts as a 2×2 grid or an aligned vertical stack. Every chart keeps its own selectable horizontal axis."
      >
        <SegmentedControl
          options={[
            { value: 'grid' as const, label: 'Grid' },
            { value: 'vertical' as const, label: 'Vertical' },
          ]}
          value={pageLayouts.tyres}
          onChange={(tyres) => onPageLayoutsChange({ ...pageLayouts, tyres })}
        />
      </Row>
      <Row
        label="Allocation"
        description="Show the tyre allocation as a list or as the tyre rack."
      >
        <SegmentedControl
          options={[
            { value: 'list' as const, label: 'List' },
            { value: 'rack' as const, label: 'Rack' },
          ]}
          value={pageLayouts.tyresAllocation}
          onChange={(tyresAllocation) => onPageLayoutsChange({ ...pageLayouts, tyresAllocation })}
        />
      </Row>
      <GroupLabel>Trends</GroupLabel>
      <Row
        label="Chart Layout"
        description="Show lap times, ERS usage, recharge and tyre wear as separate charts, or together on one chart with a scale for each unit, with or without recharge, or as three bars per lap: average tyre wear, ERS used and lap time."
      >
        <Select
          aria-label="Trends chart layout"
          className="w-60 shrink-0"
          options={TRENDS_LAYOUT_OPTIONS}
          value={TRENDS_LAYOUT_OPTIONS.find(option => option.value === pageLayouts.trends) ?? null}
          onChange={option => { if (option) onPageLayoutsChange({ ...pageLayouts, trends: option.value }) }}
          styles={buildSelectStyles(theme !== 'light', { solidBg: true })}
          components={selectComponents}
          isSearchable={false}
          menuPortalTarget={document.body}
          menuPosition="fixed"
          menuPlacement="auto"
        />
      </Row>
      <GroupLabel>Shared Tooltip</GroupLabel>
      <Row
        label="Secondary Vertical Crosshair"
        description="Draw the vertical cursor line on synchronized secondary charts. The hovered chart always keeps its normal crosshair."
      >
        <Toggle value={secondaryVerticalCrosshairEnabled} onChange={onSecondaryVerticalCrosshairEnabledChange} />
      </Row>
      <Row
        label="Secondary Horizontal Crosshair"
        description="Draw the horizontal cursor line on synchronized secondary charts. The hovered chart always keeps its normal crosshair."
      >
        <Toggle value={secondaryHorizontalCrosshairEnabled} onChange={onSecondaryHorizontalCrosshairEnabledChange} />
      </Row>
    </div>
  )

  const BulkButton = ({ label, onClick }: { label: string; onClick: () => void }) => (
    <button
      onClick={onClick}
      className={BUTTON_CLASS}
    >
      {label}
    </button>
  )

  const renderGraphs = () => {
    const anyChart = ALL_GRAPH_SECTIONS.some(k => graphView[k] === 'chart')
    const setAll = (v: GraphView) =>
      onGraphViewChange(Object.fromEntries(ALL_GRAPH_SECTIONS.map(k => [k, v])) as GraphViewState)
    return (
      <div className="flex flex-col gap-1">
        <div className="flex items-center justify-end px-4 py-3">
          <BulkButton label={anyChart ? 'Set All Table' : 'Set All Chart'} onClick={() => setAll(anyChart ? 'table' : 'chart')} />
        </div>
        {GRAPH_GROUPS.map(group => (
          <div key={group.group}>
            <GroupLabel>{group.group}</GroupLabel>
            {group.sections.map(s => (
              <Row key={s.key} label={s.label} description="">
                <SegmentedControl
                  options={[{ value: 'chart' as const, label: s.chartLabel ?? 'Chart' }, { value: 'table' as const, label: 'Table' }]}
                  value={graphView[s.key]}
                  onChange={(v) => onGraphViewChange({ ...graphView, [s.key]: v })}
                />
              </Row>
            ))}
          </div>
        ))}
      </div>
    )
  }

  const renderCompact = () => {
    const setAllDensity = (mode: DensityMode) => onCompactChange(compactPreset(compact, mode))
    return (
      <div className="flex flex-col gap-1">
        <div className="flex items-center justify-end px-4 py-3 gap-2">
          <BulkButton label="Set All Compact" onClick={() => setAllDensity('compact')} />
          <BulkButton label="Set All Normal" onClick={() => setAllDensity('normal')} />
          <BulkButton label="Set All Spacious" onClick={() => setAllDensity('spacious')} />
        </div>
        {COMPACT_GROUPS.map(group => (
          <div key={group.group}>
            <GroupLabel>{group.group}</GroupLabel>
            {group.sections.map(s => (
              <Fragment key={s.key}>
                <Row label={s.label} description="">
                  <SegmentedControl
                    options={DENSITY_OPTIONS}
                    value={compact[s.key]}
                    onChange={(v) => onCompactChange({ ...compact, [s.key]: v })}
                  />
                </Row>
                {s.key === 'sessionCards' && (
                  <>
                    <Row label="Header" description="">
                      <SegmentedControl
                        options={HEADER_LEVEL_OPTIONS}
                        value={compact.sessionHeader}
                        onChange={(v) => onCompactChange({ ...compact, sessionHeader: v })}
                      />
                    </Row>
                    <Row label="Weather Strip" description="">
                      <SegmentedControl
                        options={WEATHER_LEVEL_OPTIONS}
                        value={compact.sessionWeather}
                        onChange={(v) => onCompactChange({ ...compact, sessionWeather: v })}
                      />
                    </Row>
                  </>
                )}
              </Fragment>
            ))}
            {group.group === 'Overview' && (
              <Row label="Tyre Cards" description="">
                <SegmentedControl
                  options={TYRE_LEVEL_OPTIONS}
                  value={compact.overviewTyres}
                  onChange={(v) => onCompactChange({ ...compact, overviewTyres: v })}
                />
              </Row>
            )}
          </div>
        ))}
      </div>
    )
  }

  const renderYAxis = () => {
    const tyreGroups = [
      { key: 'overview' as const, label: 'Overview' },
      { key: 'tyres' as const, label: 'Tyres' },
    ]
    const anyDynamic = tyreGroups.some(group =>
      TYRE_Y_AXIS_SECTIONS.some(section => chartYAxis[group.key][section.key] === 'dynamic'),
    ) || POWER_Y_AXIS_SECTIONS.some(section => chartYAxis.power[section.key] === 'dynamic')
      || ANALYSIS_Y_AXIS_SECTIONS.some(section => chartYAxis.analysis[section.key] === 'dynamic')
    const setAll = (value: YAxisBehavior) => {
      const tyres = Object.fromEntries(TYRE_Y_AXIS_SECTIONS.map(s => [s.key, value])) as ChartYAxisState['overview']
      const power = Object.fromEntries(POWER_Y_AXIS_SECTIONS.map(s => [s.key, value])) as ChartYAxisState['power']
      const analysis = Object.fromEntries(ANALYSIS_Y_AXIS_SECTIONS.map(s => [s.key, value])) as ChartYAxisState['analysis']
      onChartYAxisChange({ overview: { ...tyres }, tyres: { ...tyres }, power, analysis })
    }
    return (
      <div className="flex flex-col gap-1">
        <div className="flex items-center justify-end px-4 py-3">
          <BulkButton
            label={anyDynamic ? 'Set All Fixed' : 'Set All Dynamic'}
            onClick={() => setAll(anyDynamic ? 'fixed' : 'dynamic')}
          />
        </div>
        {tyreGroups.map(group => (
          <div key={group.key}>
            <GroupLabel>{group.label}</GroupLabel>
            {TYRE_Y_AXIS_SECTIONS.map(section => (
              <Row key={section.key} label={section.label} description={`Fixed: ${section.fixedRange}`}>
                <SegmentedControl
                  options={[{ value: 'fixed' as const, label: 'Fixed' }, { value: 'dynamic' as const, label: 'Dynamic' }]}
                  value={chartYAxis[group.key][section.key]}
                  onChange={(value) => onChartYAxisChange({
                    ...chartYAxis,
                    [group.key]: { ...chartYAxis[group.key], [section.key]: value },
                  })}
                />
              </Row>
            ))}
          </div>
        ))}
        <div>
          <GroupLabel>Power</GroupLabel>
          {POWER_Y_AXIS_SECTIONS.map(section => (
            <Row key={section.key} label={section.label} description={`Fixed: ${section.fixedRange}`}>
              <SegmentedControl
                options={[{ value: 'fixed' as const, label: 'Fixed' }, { value: 'dynamic' as const, label: 'Dynamic' }]}
                value={chartYAxis.power[section.key]}
                onChange={(value) => onChartYAxisChange({
                  ...chartYAxis,
                  power: { ...chartYAxis.power, [section.key]: value },
                })}
              />
            </Row>
          ))}
        </div>
        <div>
          <GroupLabel>Analysis</GroupLabel>
          {ANALYSIS_Y_AXIS_SECTIONS.map(section => (
            <Row key={section.key} label={section.label} description={`Fixed: ${section.fixedRange}`}>
              <SegmentedControl
                options={[{ value: 'fixed' as const, label: 'Fixed' }, { value: 'dynamic' as const, label: 'Dynamic' }]}
                value={chartYAxis.analysis[section.key]}
                onChange={(value) => onChartYAxisChange({
                  ...chartYAxis,
                  analysis: { ...chartYAxis.analysis, [section.key]: value },
                })}
              />
            </Row>
          ))}
        </div>
      </div>
    )
  }

  const renderNotifications = () => (
    <div className="flex flex-col gap-1">
      <Row label="Event Banner Duration" description="How long each race event notification is shown before the next one">
        <SegmentedControl
          options={[2, 3, 5, 8, 10].map(v => ({ value: v, label: `${v}s` }))}
          value={bannerDuration} onChange={onBannerDurationChange}
        />
      </Row>
      <Row
        label="Check for Updates"
        description="Check for a newer release when the app starts."
      >
        <Toggle value={updateChecksEnabled} onChange={handleUpdateChecksToggle} />
      </Row>
    </div>
  )

  const renderMap = () => (
    <div className="flex flex-col gap-1">
      <Row label="Map Opacity" description="Dims the track outline to 40% opacity so driver dots and labels stand out.">
        <Toggle value={mapDimmed} onChange={onMapDimmedChange} />
      </Row>
      <Row
        label="Sector Colors"
        description="Color each sector of the track individually on the map. Lines are drawn in white (dark mode) or black (light mode) when disabled."
        warning="Sector colors can make the map harder to read at a glance."
      >
        <Toggle value={sectorColors} onChange={onSectorColorsChange} />
      </Row>
      <Row label="Drivers" description="Configure how cars and driver codes are represented on the track map.">
        <SegmentedControl
          options={[
            { value: 'dots' as const, label: 'Dots' },
            { value: 'both' as const, label: 'Dots + Labels' },
            { value: 'labels' as const, label: 'Labels' }
          ]}
          value={driversMode} onChange={onDriversModeChange}
        />
      </Row>
      <Row label="Hide Static Drivers" description="Hide driver dots/labels if their position hasn't changed for more than the selected duration.">
        <SegmentedControl
          options={[
            { value: 0, label: 'Off' },
            { value: 3, label: '3s' },
            { value: 5, label: '5s' },
            { value: 10, label: '10s' },
            { value: 15, label: '15s' },
            { value: 30, label: '30s' }
          ]}
          value={mapTimeout} onChange={onMapTimeoutChange}
        />
      </Row>
      <ModdedMapsSettings isDark={theme !== 'light'} />
    </div>
  )

  const renderTeamColors = () => {
    const teams = teamColorCatalog[teamColorFormat] ?? []
    const overrides = teamColorOverrides[teamColorFormat] ?? {}
    const supportsLivery = teamColorFormat !== '2024'
    const sourceSelectStyles = buildSelectStyles(theme !== 'light', { solidBg: true })
    const groups = teams.reduce<Array<{ heading: string; teams: TeamColorPreset[] }>>((result, team) => {
      const current = result[result.length - 1]
      if (!current || current.heading !== team.group) {
        result.push({ heading: team.group, teams: [team] })
      } else {
        current.teams.push(team)
      }
      return result
    }, [])
    return (
      <div className="flex flex-col gap-1">
        <div className="flex items-center justify-between gap-4 px-4 pb-4">
          <div>
            <p className="text-sm font-semibold text-[var(--text-primary)]">Team Colors</p>
            {supportsLivery && <p className="mt-1 text-xs text-[var(--text-muted)]">
              Choose fixed or game livery colors for a group or an individual team.
            </p>}
          </div>
          <SegmentedControl<TeamColorFormat>
            options={[
              { value: '2024', label: '2024' },
              { value: '2025', label: '2025' },
              { value: '2026', label: '2026' },
            ]}
            value={teamColorFormat}
            onChange={setTeamColorFormat}
          />
        </div>

        {teams.length === 0 ? (
          <p className="px-4 py-8 text-center text-xs text-[var(--text-muted)]">
            Team color catalog unavailable.
          </p>
        ) : groups.map(group => {
          const hasOverrides = group.teams.some(team => overrides[String(team.id)] !== undefined)
          const liveryCount = group.teams.filter(team => overrides[String(team.id)] === 'livery').length
          const groupSource = liveryCount === 0 ? 'fixed' : liveryCount === group.teams.length ? 'livery' : 'mixed'
          return (
            <Fragment key={group.heading}>
              <div className="flex items-center justify-between px-4 pt-4 pb-1">
                <span className="text-[10px] font-semibold uppercase tracking-widest text-[var(--text-muted)]">
                  {group.heading}
                </span>
                <div className="flex items-center gap-2">
                  {supportsLivery && <Select
                    aria-label={`Color source for ${group.heading}`}
                    className="w-32 shrink-0"
                    options={TEAM_COLOR_GROUP_SOURCE_OPTIONS}
                    value={TEAM_COLOR_GROUP_SOURCE_OPTIONS.find(option => option.value === groupSource) ?? null}
                    placeholder="Mixed sources"
                    onChange={option => { if (option) setTeamColorSource(teamColorFormat, group.teams, option.value) }}
                    styles={sourceSelectStyles}
                    components={selectComponents}
                    isSearchable={false}
                    menuPortalTarget={document.body}
                    menuPosition="fixed"
                    menuPlacement="auto"
                  />}
                  <button
                    type="button"
                    aria-label={`Reset ${group.heading} colors`}
                    title={hasOverrides ? 'Reset section to presets' : 'Section is using preset colors'}
                    disabled={!hasOverrides}
                    onClick={() => resetTeamColorGroup(teamColorFormat, group.teams)}
                    className="p-1 text-[var(--text-muted)] hover:text-[var(--text-primary)] disabled:cursor-default disabled:opacity-20 transition-colors"
                  >
                    <RotateCcw size={13} />
                  </button>
                </div>
              </div>
              <div className="mx-4 mb-3 overflow-hidden rounded-xl border border-[var(--border-muted)]">
                {group.teams.map((team, index) => {
                  const override = overrides[String(team.id)]
                  const useLivery = supportsLivery && override === 'livery'
                  const color = useLivery ? team.color : override ?? team.color
                  return (
                    <div key={team.id} className={`flex items-center gap-4 px-3 py-2.5 ${index > 0 ? 'border-t border-[var(--border-muted)]' : ''}`}>
                      <div className="min-w-0 flex-1">
                        <p className="truncate text-xs font-semibold text-[var(--text-primary)]">{team.name}</p>
                        <p className="mt-0.5 text-[10px] font-mono text-[var(--text-muted)]">
                          {useLivery ? 'Uses each car’s game livery color' : `Preset ${team.color}`}
                        </p>
                      </div>
                      {supportsLivery && <Select
                        aria-label={`Color source for ${team.name}`}
                        className="w-24 shrink-0"
                        options={TEAM_COLOR_SOURCE_OPTIONS}
                        value={TEAM_COLOR_SOURCE_OPTIONS[useLivery ? 1 : 0]}
                        onChange={option => { if (option) setTeamColorSource(teamColorFormat, [team], option.value) }}
                        styles={sourceSelectStyles}
                        components={selectComponents}
                        isSearchable={false}
                        menuPortalTarget={document.body}
                        menuPosition="fixed"
                        menuPlacement="auto"
                      />}
                      <div
                        className={`team-color-picker-slot ${useLivery ? '' : 'team-color-picker-slot--visible'}`}
                        style={reduceAnimations ? { transition: 'none' } : undefined}
                        aria-hidden={useLivery}
                        inert={useLivery}
                      >
                        <div className="team-color-picker-slot__inner">
                          <ColorPicker
                            label={team.name}
                            color={color}
                            disabled={useLivery}
                            onChange={value => setTeamColor(teamColorFormat, team, value)}
                            triggerClassName="h-7 w-9 shrink-0 cursor-pointer rounded-md border border-[var(--border-muted)] shadow-inner"
                          />
                          <span className="w-[68px] shrink-0 text-[10px] font-mono tabular-nums text-[var(--text-secondary)]">
                            {color}
                          </span>
                        </div>
                      </div>
                      <button
                        type="button"
                        aria-label={`Reset ${team.name} color`}
                        title="Reset to preset"
                        disabled={!override}
                        onClick={() => setTeamColor(teamColorFormat, team, team.color)}
                        className="p-1.5 rounded-md text-[var(--text-muted)] hover:text-[var(--text-primary)] hover:bg-[var(--bg-hover)] disabled:opacity-20 disabled:pointer-events-none transition-colors"
                      >
                        <RotateCcw size={13} />
                      </button>
                    </div>
                  )
                })}
              </div>
            </Fragment>
          )
        })}
      </div>
    )
  }

  const renderNetwork = () => (
    <div className="flex flex-col gap-1">
      <GroupLabel>This PC’s address</GroupLabel>
      <div className="px-4 pb-2">
        <PcAddressList interfaces={pcInterfaces} selectedAddress={pcAddress} onSelectAddress={setPcAddress} copyable />
      </div>
      <Row label="UDP Port" description="Port the game broadcasts telemetry to (2025 default: 20777)">
        <div className="w-28">
          <input
            type="number" min={1} max={65535} value={port}
            onChange={e => setPort(parseInt(e.target.value, 10))}
            className={`${inputCls} ${!portValid ? 'border-red-600/60' : ''}`}
          />
        </div>
      </Row>
      <Row
        label="Bind Address"
        description={<>Network interface to listen on — <span className="text-[var(--text-secondary)]">0.0.0.0</span> for all interfaces, <span className="text-[var(--text-secondary)]">127.0.0.1</span> for localhost only</>}
      >
        <div className="w-36">
          <input
            type="text" value={addr} placeholder="0.0.0.0"
            onChange={e => setAddr(e.target.value)}
            className={inputCls}
          />
        </div>
      </Row>

      <Row
        label="UDP Forward Mode"
        description="Forward every received packet unchanged to the configured destinations."
      >
        <Toggle value={forwardingEnabled} onChange={setForwardingEnabled} />
      </Row>

      {forwardingEnabled && (
        <div className="mx-4 my-2 rounded-xl border border-[var(--border-muted)] overflow-hidden">
          <div className="flex items-center justify-between px-3 py-2.5 border-b border-[var(--border-muted)] bg-[var(--bg-input)]/40">
            <div>
              <p className="text-xs font-semibold text-[var(--text-primary)]">Forwarding channels</p>
              <p className="text-[10px] text-[var(--text-muted)] mt-0.5">IPv4 destination and port · {forwardTargets.length}/15 configured</p>
            </div>
            <button
              type="button"
              onClick={() => setForwardTargets([...forwardTargets, { address: '', port: 20777 }])}
              disabled={forwardTargets.length >= 15}
              className={BUTTON_CLASS}
            >
              Add channel
            </button>
          </div>
          {forwardTargets.length === 0 ? (
            <p className="px-3 py-4 text-xs text-center text-[var(--text-muted)]">No forwarding channels configured.</p>
          ) : forwardTargets.map((target, index) => {
            const targetValid = isIpv4Address(target.address) && Number.isInteger(target.port) &&
              target.port >= 1 && target.port <= 65535 &&
              !(target.port === port && (target.address.trim().startsWith('127.') || target.address.trim() === addr.trim()))
            return (
              <div key={index} className="flex items-center gap-2 px-3 py-2 border-t first:border-t-0 border-[var(--border-muted)]">
                <span className="w-5 text-[10px] text-[var(--text-muted)] tabular-nums">{index + 1}</span>
                <input
                  type="text"
                  aria-label={`Forwarding channel ${index + 1} address`}
                  value={target.address}
                  placeholder="192.168.1.100"
                  onChange={event => setForwardTargets(forwardTargets.map((item, itemIndex) =>
                    itemIndex === index ? { ...item, address: event.target.value } : item))}
                  className={`${inputCls} flex-1 ${!targetValid ? 'border-red-600/60' : ''}`}
                />
                <input
                  type="number"
                  aria-label={`Forwarding channel ${index + 1} port`}
                  min={1}
                  max={65535}
                  value={target.port}
                  onChange={event => setForwardTargets(forwardTargets.map((item, itemIndex) =>
                    itemIndex === index ? { ...item, port: Number(event.target.value) } : item))}
                  className={`${inputCls} no-number-spinner !w-20 shrink-0 ${!targetValid ? 'border-red-600/60' : ''}`}
                />
                <button
                  type="button"
                  aria-label={`Remove forwarding channel ${index + 1}`}
                  onClick={() => setForwardTargets(forwardTargets.filter((_, itemIndex) => itemIndex !== index))}
                  className="p-1.5 rounded-md text-[var(--text-muted)] hover:text-red-400 hover:bg-red-500/10 transition-colors"
                >
                  <X size={14} />
                </button>
              </div>
            )
          })}
          {!forwardTargetsValid && (
            <p className="px-3 pb-2 text-[10px] text-red-400">Enter valid IPv4 destinations and ports. Forwarding back to this listener would create a packet loop.</p>
          )}
        </div>
      )}
      
      {/* Seamless Action Bar */}
      <div className="flex items-center justify-between px-4 py-3.5 mt-2">
        <p className="text-xs">
          {udpStatus === 'ok'       && <span className="text-green-400 font-medium">Listener restarted successfully</span>}
          {udpStatus === 'error'    && <span className="text-red-400 font-medium">{errorMsg}</span>}
          {udpStatus === 'applying' && <span className="text-[var(--text-muted)] font-medium">Restarting…</span>}
          {udpStatus === 'idle'     && (dirty
            ? <span className="text-amber-400/80 font-medium">Unsaved changes</span>
            : <span className="text-[var(--text-muted)]">Restart the listener to apply changes</span>
          )}
        </p>
        <button
          onClick={applyUdp}
          disabled={!portValid || !forwardTargetsValid || udpStatus === 'applying'}
          className={BUTTON_CLASS}
        >
          {udpStatus === 'applying' ? 'Restarting…' : udpStatus === 'ok' ? 'Applied' : 'Apply & Restart'}
        </button>
      </div>

      {/* First-time setup's connection check, so a skipped setup can still fix the firewall. */}
      <Row label="Check Connection" description="Firewall, port and incoming telemetry.">
        <button type="button" className={BUTTON_CLASS} onClick={() => setConnectionCheckOpen(open => !open)}>
          {connectionCheckOpen ? 'Hide' : 'Check connection'}
        </button>
      </Row>
      {connectionCheckOpen && (
        <div className="px-4 pb-2">
          <ConnectionCheck
            platform={window.platform}
            port={Number(window.electronStore.get('udp.port', 20777)) || 20777}
            selectedAddress={pcAddress}
            interfaces={pcInterfaces}
          />
        </div>
      )}
    </div>
  )

  const renderProtocol = () => (
    <div className="flex flex-col gap-1">
      <Row
        label="Detected Protocol"
        description="The protocol version currently detected from incoming UDP packets"
      >
        <span className="text-xs font-semibold text-[var(--text-secondary)] tabular-nums">
          {detectedGameLabel}
        </span>
      </Row>
      <Row
        label="Protocol Version Override"
        description="Force a specific protocol version. Auto uses the packet format field to detect the correct parser automatically."
      >
        <SegmentedControl
          options={[
            { value: 'auto'  as const, label: 'Auto'  },
            { value: 'f1_24' as const, label: '2024' },
            { value: 'f1_25' as const, label: '2025' },
            { value: 'f1_26' as const, label: '2026' },
          ]}
          value={protocolOverride}
          onChange={handleProtocolOverrideChange}
        />
      </Row>
      
      {/* Seamless Protocol Warning Banner */}
      {detectedWarningFormat && forcedWarningFormat && (
        <div className="flex items-center gap-3 px-4 py-3.5 mt-4 rounded-xl bg-red-950/20 border border-red-500/20">
          <div className="relative shrink-0">
            <span className="absolute inset-0 rounded-full bg-red-500/30 animate-ping" />
            <AlertTriangle size={16} className="relative text-red-500 animate-pulse" />
          </div>
          <div>
            <p className="text-xs font-semibold text-red-400">
              Protocol mismatch detected
            </p>
            <p className="text-[11px] text-[var(--text-muted)] mt-0.5">
              Receiving {detectedWarningFormat} packets — override is set to {forcedWarningFormat}
            </p>
          </div>
        </div>
      )}
    </div>
  )

  // On macOS pairing stays off until the user accepts the keychain password
  // prompts that come with an unsigned app.
  const pairingLocked = pairAvailability?.keychainGated === true && !pairAvailability.available
  const renderPairing = () => (
    <div className="flex flex-col gap-1">
      {pairAvailability?.keychainGated && (
        <>
          <div className="mx-4 mb-2 flex gap-3 rounded-xl border border-amber-500/40 bg-amber-500/10 p-4">
            <AlertTriangle size={16} color="#f59e0b" className="mt-0.5 shrink-0" />
            <div className="min-w-0 text-xs leading-relaxed text-[var(--text-secondary)]">
              <p className="font-semibold text-amber-500">Paired mode is disabled on macOS</p>
              <p className="mt-1.5">
                Paired mode stores its encryption key in your macOS keychain. Track N Race is not signed with an Apple
                Developer certificate, so macOS cannot recognise the app and will ask for your login keychain password
                when paired mode starts, and may ask again after every update.
              </p>
              <p className="mt-1.5">
                A certificate is unlikely to be bought, because its yearly cost isn't justified for this project. If you
                enable paired mode below, expect to enter your password in a prompt like
                “Track N Race wants to use your confidential information stored in ‘track-n-race Safe Storage’ in your keychain.”
              </p>
            </div>
          </div>
          <Row
            label="Allow keychain access"
            description="Enable paired mode on macOS. Track N Race restarts to apply this change."
            warning={!pairAvailability.keychainDenied && pairAvailability.keychainOptIn !== pairAvailability.available
              ? 'Restart Track N Race to apply.' : undefined}
          >
            <Toggle value={pairAvailability.keychainOptIn} onChange={optIn => {
              void window.pairingBridge.setKeychainOptIn(optIn).then(setPairAvailability)
            }} />
          </Row>
          {pairAvailability.keychainDenied && pairAvailability.keychainOptIn && (
            <div className="mx-4 my-2 flex items-center gap-3 rounded-xl border border-red-500/40 bg-red-500/10 p-4">
              <AlertTriangle size={16} className="shrink-0 text-red-400" />
              <div className="min-w-0 flex-1 text-xs leading-relaxed text-[var(--text-secondary)]">
                <p className="font-semibold text-red-400">macOS keychain access denied</p>
                <p className="mt-1">
                  The keychain password prompt was denied, so paired mode is off for this session. Saved pairings are
                  kept. Restart and choose Allow or Always Allow to use paired mode, or turn off keychain access above.
                </p>
              </div>
              <button className={`${BUTTON_CLASS} shrink-0`} onClick={() => void window.pairingBridge.relaunch()}>
                Restart and retry
              </button>
            </div>
          )}
        </>
      )}

      <div className={pairingLocked ? 'pointer-events-none select-none opacity-40' : undefined} aria-disabled={pairingLocked}>
      <Row label="Enable paired mode" description="Let Android displays discover this computer and receive decoded telemetry over the local network.">
        <Toggle value={!pairingLocked && (pairing?.enabled ?? false)} onChange={enabled => {
          if (pairingLocked) return
          void window.pairingBridge.setEnabled(enabled).then(setPairing)
        }} />
      </Row>

      {!pairingLocked && pairing?.enabled && (
        <>
          <div className="mx-4 my-3 rounded-xl border border-[var(--border-muted)] bg-[var(--bg-input)]/30 p-4">
            {pairing.pendingDevice ? (
              <div className="flex items-center justify-between gap-4">
                <div className="min-w-0">
                  <p className="text-xs font-semibold text-[var(--text-primary)]">Allow {pairing.pendingDevice.name}?</p>
                  <p className="mt-1 text-[10px] text-[var(--text-muted)]">This phone entered the pairing code. Only allow a phone you recognise.</p>
                </div>
                <div className="flex shrink-0 gap-2">
                  <button className={BUTTON_CLASS} onClick={() => void window.pairingBridge.respond(false).then(setPairing)}>
                    Deny
                  </button>
                  <button className={BUTTON_CLASS} onClick={() => void window.pairingBridge.respond(true).then(setPairing)}>
                    Allow
                  </button>
                </div>
              </div>
            ) : !pairing.pairingOpen ? (
              <div className="flex items-center justify-between gap-4">
                <div>
                  <p className="text-xs font-semibold text-[var(--text-primary)]">Add an Android display</p>
                  <p className="mt-1 text-[10px] text-[var(--text-muted)]">Opens discovery, QR, and matching-code pairing for two minutes.</p>
                </div>
                <button className={BUTTON_CLASS} onClick={() => void window.pairingBridge.openWindow().then(setPairing)}>
                  Pair a device
                </button>
              </div>
            ) : (
              <div className="flex gap-6 items-center">
                {pairQr && <img src={pairQr} alt="Desktop pairing QR code" className="h-44 w-44 rounded-lg bg-white p-1" />}
                <div className="min-w-0 flex-1">
                  <p className="text-[10px] uppercase tracking-widest text-[var(--text-muted)]">Matching code</p>
                  <p className="mt-2 font-mono text-3xl font-bold tracking-[0.2em] text-[var(--text-primary)]">
                    {pairing.matchingCode ? `${pairing.matchingCode.slice(0, 4)} ${pairing.matchingCode.slice(4)}` : ''}
                  </p>
                  <p className="mt-3 text-[11px] text-[var(--text-secondary)]">Scan the QR in Android Settings, or select this desktop and enter the same code.</p>
                  <button className={`${BUTTON_CLASS} mt-4`} onClick={() => void window.pairingBridge.closeWindow().then(setPairing)}>
                    Cancel pairing
                  </button>
                </div>
              </div>
            )}
          </div>

          <div className="mx-4 mt-2">
            <p className="text-[9px] uppercase tracking-[0.2em] text-[var(--text-muted)]">Saved devices</p>
            {pairing.devices.length === 0 ? (
              <p className="py-5 text-xs text-[var(--text-muted)]">No Android devices paired.</p>
            ) : pairing.devices.map(device => (
              <div key={device.id} className="mt-2 flex items-center gap-3 rounded-lg border border-[var(--border-muted)] px-3 py-2.5">
                <span className={`h-2 w-2 rounded-full ${device.connected ? 'bg-green-400' : 'bg-[var(--text-muted)]'}`} />
                <div className="min-w-0 flex-1">
                  <p className="truncate text-xs font-semibold text-[var(--text-primary)]">{device.name}</p>
                  <p className="text-[10px] text-[var(--text-muted)]">{device.connected ? 'Connected' : 'Offline'}</p>
                </div>
                <button className={BUTTON_CLASS} onClick={() => void window.pairingBridge.removeDevice(device.id).then(setPairing)}>Remove</button>
              </div>
            ))}
          </div>
          {pairing.error && <p className="mx-4 mt-3 text-xs text-red-400">{pairing.error}</p>}
        </>
      )}
      </div>
    </div>
  )

  const renderStorage = () => (
    <div className="flex flex-col gap-1">
      <Row
        label="Record Session Data"
        description="Write live telemetry to disk in .tnrd format for later playback or analysis. This may consume disk space."
      >
        <Toggle value={loggingEnabled} onChange={handleLoggingToggle} />
      </Row>
      <Row
        label="Output Directory"
        description="Folder where .tnrd session files will be saved"
      >
        <div className="flex items-center gap-2">
          <input
            type="text"
            readOnly
            value={loggingDirectory}
            placeholder="Select a folder..."
            className="bg-[var(--bg-input)] border border-[var(--border-muted)] rounded-lg text-xs text-[var(--text-secondary)] px-3 h-8 outline-none w-48 tabular-nums truncate select-none opacity-80"
          />
          <button
            onClick={handleSelectDirectory}
            className={BUTTON_CLASS}
          >
            Browse
          </button>
        </div>
      </Row>
      {RECORDING_SCOPE_CATEGORIES.map(({ key, label }) => (
        <Row
          key={key}
          label={`${label} Sessions`}
          description="Which drivers to save."
        >
          <SegmentedControl<RecordingScope>
            options={RECORDING_SCOPE_OPTIONS}
            value={recordingScopes[key]}
            onChange={scope => handleRecordingScopeChange(key, scope)}
          />
        </Row>
      ))}
      <Row label="Delete Recordings" description="Which finished recordings to delete.">
        <SegmentedControl<RecordingDiscardRule>
          options={RECORDING_DISCARD_OPTIONS}
          value={discardRule}
          onChange={handleDiscardRuleChange}
        />
      </Row>
      {discardRule === 'shorter_than' && (
        <Row label="Shorter Than" description="Seconds of session time.">
          <div className="w-28">
            <input
              type="number" min={1} max={3600} value={discardSeconds}
              aria-label="Delete recordings shorter than, in seconds"
              onChange={event => setDiscardSeconds(event.target.value)}
              onBlur={commitDiscardSeconds}
              onKeyDown={event => { if (event.key === 'Enter') event.currentTarget.blur() }}
              className={inputCls}
            />
          </div>
        </Row>
      )}
    </div>
  )

  const renderDebug = () => (
    <div className="flex flex-col gap-1">
      <Row
        label="Additional logging"
        description="Enable detailed telemetry pipeline, playback, pairing, preload, renderer, and performance diagnostics. Startup and fatal-error logging remain enabled."
      >
        <Toggle value={additionalLoggingEnabled} onChange={handleAdditionalLoggingToggle} />
      </Row>
      <Row
        label="React Scan"
        description="Overlay the React Scan toolbar to highlight component renders and track re-render cost."
        warning="Render instrumentation is applied the next time the app starts."
      >
        <Toggle value={reactScanEnabled} onChange={handleReactScanToggle} />
      </Row>
      <Row
        label="WebGL performance monitor"
        description="Show the stats.gl panel with frame time, frame rate, and GPU timing for the WebGL charts."
        warning="Render instrumentation is applied the next time the app starts."
      >
        <Toggle value={webglMonitorEnabled} onChange={handleWebglMonitorToggle} />
      </Row>
      <Row
        label="Memory log"
        description="Sample Electron process memory and retained telemetry once per second into launch-diagnostics/ram_usage.log."
      >
        <Toggle value={memoryLogEnabled} onChange={handleMemoryLogToggle} />
      </Row>
      <Row
        label="Show Node-API exceptions"
        description="Log native callback failures with their failing stage and payload sizes."
      >
        <Toggle value={nodeApiExceptionsEnabled} onChange={handleNodeApiExceptionsToggle} />
      </Row>
    </div>
  )

  const renderAbout = () => (
    <div className="flex w-full max-w-[640px] flex-col items-center gap-4 text-center select-none mx-auto">
      {/* Logo */}
      <img
        src={theme === 'light' ? iconTransparentLight : iconTransparent}
        alt="Track N Race Logo"
        className="h-24 w-auto select-none pointer-events-none drop-shadow-[0_4px_12px_rgba(0,0,0,0.25)]"
        draggable="false"
      />
      
      <div className="flex flex-col items-center gap-2">
        <h1 className="text-xl font-bold font-mono tracking-wider text-[var(--text-primary)] uppercase">
          Track N Race
        </h1>
        <p className="text-[10px] font-mono text-[var(--text-secondary)] font-bold uppercase tracking-wider bg-[var(--bg-input)] border border-[var(--border-muted)] px-3 py-1 rounded-full">
          {import.meta.env.DEV ? 'Version Next' : (typeof __APP_VERSION__ !== 'undefined' ? __APP_VERSION__ : '1.0.0')}
        </p>
      </div>

      {/* Description Tagline */}
      <p className="text-xs text-[var(--text-secondary)] font-mono leading-relaxed max-w-[340px]">
        A telemetry app for Formula One games.
      </p>

      <nav aria-label="Track N Race links" className="flex flex-wrap items-center justify-center gap-3">
        {[
          { label: 'Official website', href: 'https://track-n-race.com', icon: <Globe size={14} aria-hidden="true" /> },
          {
            label: 'Github repo',
            href: 'https://github.com/NoGoat/Track-N-Race',
            icon: (
              <svg width="14" height="14" viewBox="0 0 16 16" fill="currentColor" aria-hidden="true">
                <path d="M8 0C3.58 0 0 3.58 0 8c0 3.54 2.29 6.53 5.47 7.59.4.07.55-.17.55-.38 0-.19-.01-.82-.01-1.49-2.01.37-2.53-.49-2.69-.94-.09-.23-.48-.94-.82-1.13-.28-.15-.68-.52-.01-.53.63-.01 1.08.58 1.23.82.72 1.21 1.87.87 2.33.66.07-.52.28-.87.51-1.07-1.78-.2-3.64-.89-3.64-3.95 0-.87.31-1.59.82-2.15-.08-.2-.36-1.02.08-2.12 0 0 .67-.21 2.2.82a7.65 7.65 0 0 1 2-.27c.68 0 1.36.09 2 .27 1.53-1.04 2.2-.82 2.2-.82.44 1.1.16 1.92.08 2.12.51.56.82 1.27.82 2.15 0 3.07-1.87 3.75-3.65 3.95.29.25.54.73.54 1.48 0 1.07-.01 1.93-.01 2.2 0 .21.15.46.55.38A8.01 8.01 0 0 0 16 8c0-4.42-3.58-8-8-8Z" />
              </svg>
            ),
          },
        ].map(link => (
          <a
            key={link.href}
            href={link.href}
            target="_blank"
            rel="noopener noreferrer"
            title={link.label}
            aria-label={link.label}
            className="inline-flex h-9 w-9 items-center justify-center rounded-lg border border-[var(--border-muted)] text-[var(--text-secondary)] hover:bg-[var(--bg-hover)] hover:text-[var(--text-primary)] transition-colors focus-visible:outline-2 focus-visible:outline-offset-2 focus-visible:outline-[var(--border-focus)]"
          >
            {link.icon}
          </a>
        ))}
        <button
          type="button"
          title="Launch diagnostics folder"
          aria-label="Open launch diagnostics folder"
          onClick={() => { void window.fsBridge.openLaunchDiagnostics() }}
          className="inline-flex h-9 w-9 cursor-pointer items-center justify-center rounded-lg border border-[var(--border-muted)] text-[var(--text-secondary)] hover:bg-[var(--bg-hover)] hover:text-[var(--text-primary)] transition-colors focus-visible:outline-2 focus-visible:outline-offset-2 focus-visible:outline-[var(--border-focus)]"
        >
          <Folder size={14} aria-hidden="true" />
        </button>
      </nav>

      <div className="flex flex-col items-center gap-1.5">
        <span className="text-[9px] font-mono text-[var(--text-muted)] uppercase tracking-[0.25em]">
          CREATED BY
        </span>
        <span className="text-xs font-semibold font-mono text-[var(--text-primary)] tracking-wide">
          NoGoat
        </span>
      </div>
      <p className="max-w-[480px] px-4 text-[10px] font-mono leading-relaxed text-[var(--text-secondary)]">
        Track N Race is not affiliated with, endorsed by, or associated with EA, Codemasters, Formula One, the FIA, the drivers or the teams participating in Formula One.
      </p>
    </div>
  )

  const renderAttributions = () => (
    <div className="w-full select-none">
      <h2 className="text-xs font-bold font-mono uppercase tracking-widest text-[var(--text-primary)]">
        Attribution
      </h2>
      <p className="text-[10px] font-mono text-[var(--text-secondary)] mt-1 leading-relaxed">
        Track N Race is built with these open-source components. Thank you to their authors.
      </p>

      {ATTRIBUTION_SECTIONS.map(section => {
        const items = ATTRIBUTIONS.filter(a => a.category === section.category)
        if (items.length === 0) return null
        return (
          <div key={section.category} className="mt-6">
            <div className="text-[9px] font-mono text-[var(--text-muted)] uppercase tracking-[0.25em] mb-2">
              {section.label}
            </div>
            <div className="flex flex-col gap-2">
              {items.map((item, itemIndex) => {
                const expanded = expandedLicense === item.name
                const licensePanelId = `attribution-license-${section.category}-${itemIndex}`
                return (
                  <div
                    key={item.name}
                    className="border border-[var(--border)] rounded-lg bg-[var(--bg-card)]/40 overflow-hidden"
                  >
                    <button
                      type="button"
                      onClick={() => setExpandedLicense(expanded ? null : item.name)}
                      aria-expanded={expanded}
                      aria-controls={licensePanelId}
                      className="w-full flex items-center gap-2 px-3 py-2.5 text-left hover:bg-[var(--bg-hover)] transition-colors"
                    >
                      <ChevronDown
                        size={13}
                        className={`shrink-0 text-[var(--text-muted)] transition-transform ${expanded ? 'rotate-180' : ''}`}
                      />
                      <span className="text-xs font-semibold font-mono text-[var(--text-primary)]">
                        {item.name}
                      </span>
                      {item.badge && (
                        <span className="text-[8px] font-mono font-bold uppercase tracking-wider text-[#9f7aea] border border-[#9f7aea]/40 bg-[#9f7aea]/10 px-1.5 py-0.5 rounded-full">
                          {item.badge}
                        </span>
                      )}
                      {item.version && (
                        <span className="text-[9px] font-mono text-[var(--text-primary)] font-bold bg-[var(--border-muted)] px-1.5 py-0.5 rounded-full tabular-nums">
                          {item.version}
                        </span>
                      )}
                      <span className="text-[9px] font-mono text-[var(--text-primary)] font-bold uppercase tracking-wider bg-[var(--border-muted)] px-1.5 py-0.5 rounded">
                        {item.license}
                      </span>
                      <span className="flex-1" />
                      <a
                        href={item.homepage}
                        target="_blank"
                        rel="noopener noreferrer"
                        onClick={e => e.stopPropagation()}
                        className="shrink-0 text-[var(--text-muted)] hover:text-[var(--text-primary)] transition-colors"
                        title={item.homepage}
                      >
                        <ExternalLink size={13} />
                      </a>
                    </button>
                    <div
                      id={licensePanelId}
                      aria-hidden={!expanded}
                      className={`attribution-license-panel grid ${expanded ? 'grid-rows-[1fr] opacity-100' : 'grid-rows-[0fr] opacity-0'}`}
                    >
                      <div className="min-h-0 overflow-hidden">
                        <pre className="max-h-[240px] overflow-y-auto whitespace-pre-wrap break-words bg-[var(--bg-input)] border-t border-[var(--border)] p-3 text-[10px] leading-relaxed font-mono text-[var(--text-secondary)]">
                          {item.licenseText.trim()}
                        </pre>
                      </div>
                    </div>
                  </div>
                )
              })}
            </div>
          </div>
        )
      })}
    </div>
  )

  function renderCategoryContent() {
    switch (activeCategory) {
      case 'appearance':
        return renderAppearance()
      case 'teamColors':
        return renderTeamColors()
      case 'layout':
        return renderLayout()
      case 'graphs':
        return renderGraphs()
      case 'yAxis':
        return renderYAxis()
      case 'compact':
        return renderCompact()
      case 'notifications':
        return renderNotifications()
      case 'map':
        return renderMap()
      case 'network':
        return renderNetwork()
      case 'pairing':
        return renderPairing()
      case 'protocol':
        return renderProtocol()
      case 'storage':
        return renderStorage()
      case 'debug':
        return renderDebug()
    }
  }

  return (
    <div
      ref={modalPresence.transitionTargetRef}
      data-state={modalPresence.visible ? 'open' : 'closed'}
      className="modal-backdrop fixed inset-0 z-50 flex items-center justify-center bg-[var(--bg-modal)] backdrop-blur-[2px]"
    >
      <div
        className="modal-panel bg-[var(--bg-panel)] border border-[var(--border)] rounded-xl shadow-[0_0_60px_rgba(0,0,0,0.85)] w-[1080px] h-[100%] max-h-[85vh] flex flex-col overflow-hidden"
      >
        {/* Header */}
        <div className="flex items-center justify-between px-6 py-4 border-b border-[var(--border)] shrink-0">
          <div>
            <div className="ty-title text-xs font-mono font-bold text-[var(--text-primary)] uppercase tracking-widest">
              Application Settings
            </div>
            <div className="ty-label text-[10px] font-mono text-[var(--text-secondary)] mt-1 uppercase tracking-wider">
              Configure telemetry and visual preferences
            </div>
          </div>
          <button
            onClick={onClose}
            className="w-9 h-9 flex items-center justify-center rounded-lg text-[var(--text-secondary)] hover:text-[#e10600] transition-colors"
          >
            <X size={18} />
          </button>
        </div>

        {/* Body Container (Sidebar + Content) */}
        <div className="flex flex-1 min-h-0">
          {/* Sidebar */}
          <div ref={settingsSidebarRef} className="relative w-[220px] shrink-0 border-r border-[var(--border)] bg-[var(--bg-card)]/30 p-4 flex flex-col gap-1.5 overflow-y-auto select-none h-full">
            {sidebarIndicator && (
              <div
                aria-hidden="true"
                className="pointer-events-none absolute left-4 top-0 z-10 w-0.5 rounded-r-full bg-[var(--border-focus)] transition-[transform,height] duration-[220ms] ease-[cubic-bezier(0.22,1,0.36,1)]"
                style={{ height: sidebarIndicator.height, transform: `translateY(${sidebarIndicator.top}px)` }}
              />
            )}
            {CATEGORIES.map(cat => {
              const active = activeCategory === cat.id
              return (
                <button
                  key={cat.id}
                  ref={node => {
                    if (node) settingsSidebarItemRefs.current.set(cat.id, node)
                    else settingsSidebarItemRefs.current.delete(cat.id)
                  }}
                  onClick={() => navigateToSettingsView('category', cat.id)}
                  className={`w-full flex items-center gap-3 px-3 py-2.5 rounded text-xs font-semibold font-mono ty-nav transition-colors text-left ${
                    active && view === 'category'
                      ? 'ty-nav-on text-[var(--text-primary)]'
                      : 'text-[var(--text-secondary)] hover:text-[var(--text-primary)]'
                  }`}
                >
                  <span style={{ color: cat.color }}>{cat.icon}</span>
                  <span>{cat.label}</span>
                </button>
              )
            })}

            {/* Flex spacer to push About/Attribution buttons to bottom */}
            <div className="flex-1" />

            {/* Attribution Button */}
            <button
              ref={node => {
                if (node) settingsSidebarItemRefs.current.set('attributions', node)
                else settingsSidebarItemRefs.current.delete('attributions')
              }}
              onClick={() => navigateToSettingsView('attributions')}
              className={`w-full flex items-center gap-3 px-3 py-2.5 rounded text-xs font-semibold font-mono ty-nav transition-colors text-left ${
                view === 'attributions'
                  ? 'ty-nav-on text-[var(--text-primary)]'
                  : 'text-[var(--text-secondary)] hover:text-[var(--text-primary)]'
              }`}
            >
              <ScrollText size={14} style={{ color: '#a0a8b8' }} />
              <span>Attribution</span>
            </button>

            {/* About Button */}
            <button
              ref={node => {
                if (node) settingsSidebarItemRefs.current.set('about', node)
                else settingsSidebarItemRefs.current.delete('about')
              }}
              onClick={() => navigateToSettingsView('about')}
              className={`w-full flex items-center gap-3 px-3 py-2.5 rounded text-xs font-semibold font-mono ty-nav transition-colors text-left ${
                view === 'about'
                  ? 'ty-nav-on text-[var(--text-primary)]'
                  : 'text-[var(--text-secondary)] hover:text-[var(--text-primary)]'
              }`}
            >
              <Info size={14} style={{ color: '#a0a8b8' }} />
              <span>About</span>
            </button>
          </div>

          {/* Content Area */}
          <div className={`flex-1 min-w-0 overflow-y-auto bg-[var(--bg-panel)] flex flex-col ${
            view === 'about'
              ? 'items-center p-6'
              : 'items-start justify-start p-8'
          }`}>
            <div ref={settingsContentRef} className={`w-full max-w-[858px] shrink-0 ${view === 'about' ? 'my-auto' : ''}`}>
              {view === 'about'
                ? renderAbout()
                : view === 'attributions'
                  ? renderAttributions()
                  : renderCategoryContent()}
            </div>
          </div>
        </div>
      </div>
    </div>
  )
})

export default Settings
