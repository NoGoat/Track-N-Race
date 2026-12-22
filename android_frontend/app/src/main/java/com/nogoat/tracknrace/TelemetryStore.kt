package com.nogoat.tracknrace

import android.os.Handler
import android.os.Looper
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import org.json.JSONObject
import java.nio.ByteBuffer
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.atomic.AtomicReference
import kotlin.math.roundToInt

private const val MAX_PLAYBACK_DELTA_CURVES = 8

/** Analysis numbers its desktop requests from here, apart from the dashboard's. */
internal const val ANALYSIS_REQUEST_BASE = 1L shl 40

// Car indices are 0..21 on the wire (24-slot arrays); anything above is the
// game's 255 "no such car" marker, e.g. a spectator's player index.
private const val MAX_CARS = 24

// The row families whose samples the graph tabs take from binary batches.
private val HOT_ROWS = listOf(RowFamily.TELEMETRY, RowFamily.MOTION, RowFamily.MOTION_EX)

private data class LiveLapSample(
    val sessionTime: Double,
    val lapNumber: Int,
    val lastLapMs: Int,
    val currentLapMs: Int,
    val lapDistanceM: Double,
    val sector1Ms: Int,
    val sector2Ms: Int,
    val sector: Int,
    val invalid: Boolean,
)

private data class PlaybackLapMeta(
    val lapNumber: Int,
    val lapTimeMs: Int,
    val startSessionTime: Double,
    val endSessionTime: Double,
    val tyreCompound: Int,
    val visualCompound: Int,
    /** Where sectors 1 and 2 end on this lap, in metres; NaN when unknown. */
    val sector1EndM: Double,
    val sector2EndM: Double,
)

private data class DeltaSample(
    val distanceM: Double,
    val deltaSeconds: Double,
)

private data class LapDeltaCurve(
    val currentLap: Int,
    val comparisonLap: Int,
    val sectors: List<List<DeltaSample>>,
    val progress: List<PlaybackProgressSample>,
)

private data class PlaybackProgressSample(
    val sessionTime: Double,
    val elapsedMs: Int,
    val distanceM: Double,
)

private data class LapDeltaSummary(
    val lapSeconds: Double?,
    val sector1Seconds: Double?,
    val sector2Seconds: Double?,
    val sector3Seconds: Double?,
)

/**
 * Thread boundary between libtnrp/OkHttp and Compose.
 *
 * Hot rows never touch Compose state. Worker threads decode a whole native
 * batch to its latest telemetry sample and publish one immutable atomic value.
 * The dashboard samples hot telemetry and lap comparison values on the display
 * frame clock. Other cold rows are parsed off the UI thread and applied to
 * snapshot state on the main thread.
 */
internal class TelemetryStore {
    private val main = Handler(Looper.getMainLooper())
    private val hot = AtomicReference(HotTelemetry())
    private val mapPositions = AtomicReference(MapPositions())
    private val hotRows = AtomicLong()
    private val malformedReported = AtomicBoolean()
    private val messageIds = AtomicLong()

    // Written by whichever source thread is delivering rows (libtnrp or OkHttp).
    @Volatile private var playerIndex = -1
    // The per-car tables records build (timing, all_status, positions), kept
    // across batches; only touched under its own lock.
    private val records = RecordRowState()
    private var trackLengthM = 0.0
    // Where sectors 2 and 3 start on this circuit: live as the engine's lap
    // tracker states them, in playback from the lap's catalogue entry; NaN
    // until known. Main thread only.
    private val sectorStartM = doubleArrayOf(0.0, Double.NaN, Double.NaN)
    // The fastest valid lap's time, live, as the engine's lap tracker states it.
    private var liveFastestLapMs = 0
    // The next Participants row starts a new roster instead of merging into
    // the current one (a new game session or recording); main thread only.
    private var newParticipantsRoster = true
    private var playbackActive = false
    private var playbackFastestLap = 0
    private var playbackDeltaAvailable = false
    private var playbackLaps: List<PlaybackLapMeta> = emptyList()
    private var playbackCursorSessionTime = Double.NaN
    private var playbackCursorSample: LiveLapSample? = null
    private var playbackRequestId = 0L
    private var activePlaybackRequest: PlaybackLapDeltaRequest? = null
    private val playbackDeltaCache = mutableMapOf<Pair<Int, Int>, LapDeltaCurve>()
    private val playbackDeltaUnavailable = mutableSetOf<Pair<Int, Int>>()
    private var lapDeltaRequester: ((PlaybackLapDeltaRequest) -> Boolean)? = null
    // Analysis issues its own lap-delta requests, numbered from
    // ANALYSIS_REQUEST_BASE; their replies go to it rather than the dashboard.
    @Volatile private var analysisDeltaSink: ((Long, JSONObject?) -> Unit)? = null
    @Volatile private var analysisDriverLapsSink: ((JSONObject) -> Unit)? = null
    @Volatile private var analysisBrakingSink: ((JSONObject) -> Unit)? = null
    @Volatile private var analysisMapSink: ((JSONObject) -> Unit)? = null

    /** The laps of the recording the desktop is playing, for Analysis. */
    var playbackCatalog by mutableStateOf(PlaybackCatalog())
        private set

    /** The streamed driver's ERS and fuel use on each completed lap, by lap, as the engine measured it. */
    var lapMeasures by mutableStateOf<Map<Int, LapMeasure>>(emptyMap())
        private set

    /** Live: the fastest valid lap, as the engine's lap tracker states it; 0 before one. */
    var liveFastestLap by mutableIntStateOf(0)
        private set

    /** The lap under the desktop's playback cursor, 0 between laps. */
    var playbackSelectedLap by mutableIntStateOf(0)
        private set

    // Written on the main thread, read by Analysis in its draw phase.
    @Volatile private var playbackCursorPublished = Double.NaN

    var cold by mutableStateOf(DashboardColdState())
        private set

    /** Each graph tab's samples, collected while it is subscribed; main thread only. */
    val graphHistories: Map<GraphFamily, SampleHistory> = GraphFamily.entries.associateWith { SampleHistory(it) }

    /** The Power graphs' status samples. */
    val statusHistory: SampleHistory get() = graphHistories.getValue(GraphFamily.STATUS)

    /** The histories timed by [row] rows; read on the socket thread for [SampleHistory.enabled] only. */
    private val historiesByRow: Map<RowFamily, List<SampleHistory>> =
        RowFamily.entries.associateWith { row -> graphHistories.values.filter { it.family.row == row } }

    // Fields a history holds from another row family, by that family.
    private val heldByRow: Map<RowFamily, List<GraphField>> =
        RowFamily.entries.associateWith { row -> GraphField.entries.filter { it.source == row && it.family.row != row } }

    /** Where the current tyre stint began, for Stint Laps outside the status charts; main thread only. */
    val stint = StintTracker()

    private fun resetGraphHistories() {
        graphHistories.values.forEach { it.reset() }
        stint.reset()
    }
    /** The recording playing on the phone itself, or null; main thread only. */
    var localRecording by mutableStateOf<String?>(null)
        private set

    // The player's position, as the engine states it about once a frame while
    // playing. Read by the player bar on the frame clock, so it never
    // recomposes anything.
    private val transport = AtomicReference(PlaybackTransport())

    /** Whether playback runs, and its speed and length; changes only on change. */
    var transportPlaying by mutableStateOf(false)
        private set
    var transportSpeed by mutableStateOf(1f)
        private set
    var transportTotal by mutableStateOf(0.0)
        private set

    fun latestTransport(): PlaybackTransport = transport.get()

    /** The selected car's Strategy snapshot, null until one arrives; main thread only. */
    var strategy by mutableStateOf<StrategySnapshot?>(null)
        private set

    /**
     * True from a seek until the next snapshot: [strategy] still describes the
     * old cursor while the engine rebuilds it, which can take most of a minute.
     */
    var strategyStale by mutableStateOf(false)
        private set

    /** The selected car's damage; main thread only. */
    var damage by mutableStateOf(CarDamageState())
        private set

    /** The Session packet, for the Dashboard's Session tab; main thread only. */
    var sessionConditions by mutableStateOf(SessionConditions())
        private set

    /** What the Session tab lists, oldest first: the events received, or a recording's up to the cursor. */
    var raceEvents by mutableStateOf<List<RaceEventEntry>>(emptyList())
        private set

    // Events as they arrive, live or from a desktop playing a recording; main thread only.
    private var receivedRaceEvents: List<RaceEventEntry> = emptyList()
    // A recording's every event, from its lap catalogue; main thread only.
    private var recordingRaceEvents: List<RaceEventEntry> = emptyList()
    // The lap the last lap row named, for the events that follow it; socket thread.
    @Volatile private var latestLapNumber = 0

    /** The car whose laps the Timing page's laps sheet last asked for, as the engine reported them; main thread only. */
    var driverLapHistory by mutableStateOf<DriverLapHistory?>(null)
        private set

    /** The streamed car's lap, changing once a lap, for the Session tab's laps remaining; main thread only. */
    var sessionLapNumber by mutableIntStateOf(0)
        private set
    private val lapComparison = AtomicReference(DashboardLapComparisonState())
    var timing by mutableStateOf(TimingTowerState())
        private set
    var settings by mutableStateOf(AndroidSettings())
        private set
    var sourceStatus by mutableStateOf(SourceStatus())
        private set
    private var sourceStatusListener: ((SourceStatus) -> Unit)? = null
    var pairingBusy by mutableStateOf(false)
        private set
    var pairingSuccessId by mutableStateOf(0L)
        private set
    var message by mutableStateOf<UiMessage?>(null)
        private set
    val discoveredDesktops = mutableStateListOf<DiscoveredDesktop>()

    /**
     * Car index whose data the stream currently describes: the player live, or
     * the driver chosen on the desktop while a V6 recording is playing back.
     * libtnrp stamps that choice into `player_idx` on every projected row.
     */
    var selectedDriverIndex by mutableIntStateOf(-1)
        private set

    /** Roster name for [selectedDriverIndex]; null until Participants arrives. */
    val selectedDriverName: String?
        get() = timing.drivers[selectedDriverIndex]?.name

    // What the desktop last stated, and the driver it stated it for. During V6
    // playback the roster cannot answer this: a rival's restriction is an
    // absence of chunks, and the participants row replays the recorded setting
    // rather than the one in force at the cursor.
    private var statedRestriction by mutableStateOf<Boolean?>(null)
    private var statedRestrictionDriver by mutableIntStateOf(-1)
    // Set once a V6 recording is playing on the desktop, which is the only
    // situation where a stated restriction is required.
    private var v6PlaybackActive by mutableStateOf(false)

    /**
     * Whether the displayed driver's private telemetry is withheld, or null
     * while that is genuinely unknown. Null must be shown as "unknown", never
     * collapsed into "public".
     */
    val selectedDriverRestricted: Boolean?
        get() {
            if (statedRestrictionDriver >= 0 && statedRestrictionDriver == selectedDriverIndex) {
                return statedRestriction
            }
            // Playback owes a stated value; until it arrives this is unknown.
            if (v6PlaybackActive) return null
            // Live (direct or paired): the roster's setting is the current one,
            // exactly as on the desktop. timing.playerIndex is only populated on
            // pages that subscribe to the timing row, but live every row
            // describes the receiving player, so the selected driver is them.
            val player = if (timing.playerIndex >= 0) timing.playerIndex else selectedDriverIndex
            return timing.restrictionOf(selectedDriverIndex, player)
        }

    /**
     * True when the desktop owes a `driver_restriction` the app has not
     * received, so the caller should ask again.
     */
    fun needsDriverRestrictionRefresh(): Boolean =
        v6PlaybackActive && selectedDriverIndex >= 0 &&
            statedRestrictionDriver != selectedDriverIndex

    fun latestHot(): HotTelemetry = hot.get()

    /** The circuit's length in metres from the session or recording, 0 while unknown; main thread. */
    fun knownTrackLengthM(): Double = trackLengthM
    fun latestMapPositions(): MapPositions = mapPositions.get()
    fun latestLapComparison(): DashboardLapComparisonState = lapComparison.get()

    /** The desktop's playback cursor as a session time, NaN when unknown. */
    fun latestPlaybackCursorTime(): Double = playbackCursorPublished
    fun totalHotRows(): Long = hotRows.get()

    fun acceptBinary(bytes: ByteArray) {
        // Graph tabs keep every hot sample, not only the newest.
        val listening = HOT_ROWS.flatMap { row -> historiesByRow.getValue(row).filter { it.enabled } }
        val samples = if (listening.isEmpty()) null else BinarySamples(
            telemetry = listening.any { it.family.row == RowFamily.TELEMETRY },
            motion = listening.any { it.family.row == RowFamily.MOTION },
            motionEx = listening.any { it.family.row == RowFamily.MOTION_EX },
        )
        val result = synchronized(records) { BinaryTelemetryDecoder.decodeLatest(bytes, samples, records) }
        // First, as a row naming a new driver starts the samples over.
        for (row in result.rows) acceptRow(row)
        if (samples != null) post {
            for (history in listening) {
                val rows = samples.of(history.family.row) ?: continue
                if (rows.count > 0) history.acceptBatch(rows.times, rows.columnsFor(history.family), rows.count)
            }
        }
        result.latest?.let(hot::lazySet)
        result.latestPositions?.let(mapPositions::lazySet)
        if (result.telemetryRows > 0) hotRows.addAndGet(result.telemetryRows.toLong())
        if (result.malformed && malformedReported.compareAndSet(false, true)) {
            showMessage("A malformed native telemetry batch was discarded")
        }
    }

    /** Forgets the per-car tables records built: what follows restates them. */
    private fun clearRecords() {
        synchronized(records) { records.clear() }
    }

    /**
     * Listening for the game: the open graph page's history as the engine
     * read it back from the session it keeps. Decoded here, on the engine's
     * thread, as [payload] is only lent; each history then takes what is
     * older than the samples it holds.
     */
    fun acceptLiveHistory(payload: ByteBuffer) {
        val listening = graphHistories.values.filter { it.enabled }
        if (listening.isEmpty()) return
        val decoded = V6HistoryDecoder.decode(payload, listening.map { it.family }) ?: return
        post {
            if (playbackActive) return@post
            for (history in listening) {
                decoded.samples[history.family]?.let { history.backfill(it.times, it.columns, Double.POSITIVE_INFINITY) }
                decoded.laps?.let(history::backfillLaps)
            }
        }
    }

    fun acceptColdRow(json: String) {
        val row = try {
            JSONObject(json)
        } catch (_: Exception) {
            return
        }
        acceptRow(row)
    }

    private fun acceptRow(row: JSONObject) {
        // Most V6 rows name the player's car index; the player-scoped rows the
        // dashboard shows (tyre sets) are matched against it below.
        row.optionalInt("player_idx")?.takeIf { it in 0 until MAX_CARS }?.let { setSelectedDriver(it) }

        when (row.optString("type")) {
            // Each row is the whole sample. Records arrive on the binary path;
            // a seek flush before V6 restates the history as JSON.
            "telemetry" -> {
                hot.set(hotTelemetryOf(row))
                acceptGraphRow(row, RowFamily.TELEMETRY)
            }

            "lap" -> {
                val sample = LiveLapSample(
                    sessionTime = row.optionalDouble("session_time") ?: Double.NaN,
                    lapNumber = row.optionalInt("lap_num") ?: 0,
                    lastLapMs = row.optionalInt("last_lap_ms") ?: 0,
                    currentLapMs = row.optionalInt("current_lap_ms") ?: 0,
                    lapDistanceM = row.optionalDouble("lap_distance_m") ?: Double.NaN,
                    sector1Ms = row.optionalInt("s1_ms") ?: 0,
                    sector2Ms = row.optionalInt("s2_ms") ?: 0,
                    sector = row.optionalInt("sector") ?: 0,
                    invalid = row.optionalBoolean("lap_invalid") ?: false,
                )
                val position = row.optionalInt("position") ?: 0
                if (sample.lapNumber > 0 && sample.lapNumber != latestLapNumber) {
                    latestLapNumber = sample.lapNumber
                    post { sessionLapNumber = sample.lapNumber }
                }
                post {
                    for (history in graphHistories.values) {
                        history.acceptLap(
                            sample.sessionTime,
                            sample.lapNumber,
                            sample.currentLapMs,
                            sample.lapDistanceM,
                            sample.invalid,
                            sample.lastLapMs,
                        )
                    }
                    if (playbackActive) {
                        playbackLaps.firstOrNull { it.lapNumber == sample.lapNumber }?.let {
                            sectorStartM[1] = it.sector1EndM
                            sectorStartM[2] = it.sector2EndM
                        }
                        updatePlaybackReference(sample)
                    }
                    cold = cold.copy(
                        position = position,
                        lapNumber = sample.lapNumber,
                        currentLapMs = sample.currentLapMs,
                        lastLapMs = sample.lastLapMs,
                        lapInvalid = sample.invalid,
                        sector = sample.sector,
                        sectorFraction = sectorFraction(sample),
                    )
                }
            }

            // Live: the engine's lap tracker's laps, fastest valid lap, sector
            // ends, stint and fuel limit, restated whenever one changes.
            "lap_state" -> {
                val fastestLap = row.optionalInt("fastest_lap") ?: 0
                val fastestMs = row.optionalInt("fastest_ms") ?: 0
                val ends = row.optJSONArray("sector_ends")
                val sector2 = ends?.takeIf { !it.isNull(0) }?.optDouble(0, Double.NaN) ?: Double.NaN
                val sector3 = ends?.takeIf { !it.isNull(1) }?.optDouble(1, Double.NaN) ?: Double.NaN
                val stintStart = row.optionalDouble("stint_start") ?: Double.NaN
                post {
                    if (playbackActive) return@post
                    if (liveFastestLap != fastestLap) liveFastestLap = fastestLap
                    liveFastestLapMs = fastestMs
                    sectorStartM[1] = sector2
                    sectorStartM[2] = sector3
                    stint.setStart(stintStart)
                    val comparison = lapComparison.get()
                    if (comparison.fastestLapMs != fastestMs) publishLapComparison(comparison.copy(fastestLapMs = fastestMs))
                }
            }

            // Live: the current lap against the fastest valid one, as the engine measures it.
            "live_delta" -> {
                val available = row.optBoolean("available")
                val lapSeconds = row.optionalDouble("delta_s")
                val sectors = row.optJSONArray("sectors_s")
                fun sector(index: Int): Double? =
                    sectors?.takeIf { index < it.length() && !it.isNull(index) }?.optDouble(index)?.takeUnless { it.isNaN() }
                val sector1 = sector(0)
                val sector2 = sector(1)
                val sector3 = sector(2)
                post {
                    if (playbackActive) return@post
                    publishLapComparison(
                        if (!available) DashboardLapComparisonState(fastestLapMs = liveFastestLapMs)
                        else DashboardLapComparisonState(
                            fastestLapMs = liveFastestLapMs,
                            lapDeltaSeconds = lapSeconds,
                            sector1DeltaSeconds = sector1,
                            sector2DeltaSeconds = sector2,
                            sector3DeltaSeconds = sector3,
                        ),
                    )
                }
            }

            // A flashback: the samples after this session time never happened.
            "truncate_after" -> {
                val sessionTime = row.optionalDouble("session_time") ?: return
                post { if (!playbackActive) graphHistories.values.forEach { it.truncateAfter(sessionTime) } }
            }

            "playback_loaded" -> {
                clearRecords()
                post {
                    lapMeasures = emptyMap()
                    strategy = null
                    clearRaceEvents()
                    sessionConditions = SessionConditions()
                    resetAllLapComparison()
                    resetGraphHistories()
                    playbackActive = row.optBoolean("ok")
                    newParticipantsRoster = true   // the recording brings its own grid
                }
            }

            "playback_lap_blocks" -> {
                // Sent again whenever the desktop switches driver, and before
                // that driver's first projected row, so tyre sets and the top
                // bar follow the switch immediately.
                // A driver index here means a V6 recording, the only case where
                // the desktop owes an explicit restriction.
                val playbackDriver = row.optionalInt("playbackDriverIndex")
                    ?.takeIf { it in 0 until MAX_CARS }
                playbackDriver?.let { setSelectedDriver(it) }
                post { v6PlaybackActive = playbackDriver != null }
                val lapTimes = buildMap {
                    val laps = row.optJSONArray("laps")
                    if (laps != null) repeat(laps.length()) { index ->
                        val lap = laps.optJSONObject(index) ?: return@repeat
                        val lapNumber = lap.optInt("lapNum")
                        val lapTimeMs = lap.optInt("lapTimeMs")
                        if (lapNumber > 0 && lapTimeMs > 0) put(lapNumber, lapTimeMs)
                    }
                }
                val laps = buildList {
                    val blocks = row.optJSONArray("blocks")
                    if (blocks != null) repeat(blocks.length()) { index ->
                        val block = blocks.optJSONObject(index) ?: return@repeat
                        val lapNumber = block.optInt("lapNum")
                        if (lapNumber <= 0) return@repeat
                        add(
                            PlaybackLapMeta(
                                lapNumber = lapNumber,
                                lapTimeMs = lapTimes[lapNumber] ?: 0,
                                startSessionTime = block.optDouble(
                                    "startSessionTime",
                                    Double.NaN,
                                ),
                                endSessionTime = block.optDouble(
                                    "endSessionTime",
                                    Double.NaN,
                                ),
                                tyreCompound = block.optInt("tyreCompound"),
                                visualCompound = block.optInt("visualCompound"),
                                sector1EndM = block.optDouble("sector1EndDistanceM", 0.0).takeIf { it > 0.0 } ?: Double.NaN,
                                sector2EndM = block.optDouble("sector2EndDistanceM", 0.0).takeIf { it > 0.0 } ?: Double.NaN,
                            ),
                        )
                    }
                }
                val fastestLap = row.optInt("fastestLapNum")
                val deltaAvailable = row.optBoolean("deltaAvailable")
                val playbackTrackLengthM = row.optDouble("trackLengthM")
                // Every event of the recording, kept in the phone's trimmed
                // copy of the row (tnrp::pairPhoneLapBlocks) both for the
                // phone's own playback and from a desktop playing one.
                val recordingEvents = row.optJSONArray("events")?.let { array ->
                    var events = emptyList<RaceEventEntry>()
                    repeat(array.length()) { index ->
                        val source = array.optJSONObject(index) ?: return@repeat
                        val time = source.optDouble("session_time", 0.0)
                        val lap = laps.lastOrNull { it.startSessionTime.isFinite() && it.startSessionTime <= time }?.lapNumber ?: 0
                        parseRaceEvent(source, lap)?.let { event ->
                            if (event.code != "FLBK") events = appendRaceEvent(events, event)
                        }
                    }
                    events
                }
                post {
                    installPlaybackMetadata(
                        laps,
                        fastestLap,
                        deltaAvailable,
                        playbackTrackLengthM,
                        playbackDriver ?: -1,
                    )
                    if (recordingEvents != null) {
                        recordingRaceEvents = recordingEvents
                        publishRaceEvents()
                    }
                }
            }

            "driver_laps" -> analysisDriverLapsSink?.invoke(row)

            "braking_zones" -> analysisBrakingSink?.invoke(row)

            "analysis_map" -> analysisMapSink?.invoke(row)

            "lap_delta" -> {
                val requestId = row.optLong("requestId")
                val data = row.optJSONObject("data")
                if (requestId >= ANALYSIS_REQUEST_BASE) {
                    analysisDeltaSink?.invoke(requestId, data)
                    return
                }
                val currentLap = data?.optInt("currentLapNum") ?: 0
                val comparisonLap = data?.optInt("comparisonLapNum") ?: 0
                val curve = data?.let(::readLapDeltaCurve)
                post {
                    acceptPlaybackDelta(
                        requestId,
                        currentLap,
                        comparisonLap,
                        curve,
                    )
                }
            }

            "playback_state" -> {
                val startTime = row.optDouble("start_time", Double.NaN)
                val currentTime = row.optDouble("current_time", Double.NaN)
                if (startTime.isFinite() && currentTime.isFinite()) {
                    post { updatePlaybackCursor(startTime + currentTime) }
                }
                val next = PlaybackTransport(
                    playing = row.optBoolean("playing"),
                    currentTime = currentTime.takeIf { it.isFinite() } ?: 0.0,
                    totalTime = row.optDouble("total_time", 0.0),
                    speed = row.optDouble("speed", 1.0).toFloat(),
                    startTime = startTime.takeIf { it.isFinite() } ?: 0.0,
                    mergedTime = if (row.has("merged_time")) row.optDouble("merged_time", Double.NaN) else Double.NaN,
                )
                val previous = transport.getAndSet(next)
                if (previous.playing != next.playing || previous.speed != next.speed || previous.totalTime != next.totalTime) {
                    post {
                        transportPlaying = next.playing
                        transportSpeed = next.speed
                        transportTotal = next.totalTime
                    }
                }
            }

            // The desktop states this per selected driver, because restricted
            // data arrives as missing rows rather than as a value. driverIndex
            // -1 is the reply to a request made while nothing is playing.
            "driver_restriction" -> {
                val driver = row.optionalInt("driverIndex") ?: -1
                val restricted = row.optionalBoolean("restricted")
                val known = row.optionalBoolean("known") ?: false
                post {
                    if (driver < 0) {
                        statedRestriction = null
                        statedRestrictionDriver = -1
                        v6PlaybackActive = false
                    } else {
                        statedRestriction = if (known) restricted else null
                        statedRestrictionDriver = driver
                    }
                }
            }

            // Restated whenever a lap completes, the cursor moves or the driver changes.
            "lap_measures" -> {
                val laps = row.optJSONArray("laps")
                val measures = HashMap<Int, LapMeasure>()
                if (laps != null) for (index in 0 until laps.length()) {
                    val lap = laps.optJSONObject(index) ?: continue
                    val number = lap.optionalInt("lap_num") ?: continue
                    measures[number] = LapMeasure(
                        deployedMj = lap.optionalDouble("ers_deployed_mj"),
                        harvestedMj = lap.optionalDouble("ers_harvested_mj"),
                        fuelUsedKg = lap.optionalDouble("fuel_used_kg"),
                    )
                }
                post { lapMeasures = measures }
            }

            "playback_close" -> {
                clearRecords()
                post {
                    lapMeasures = emptyMap()
                    strategy = null
                    clearRaceEvents()
                    sessionConditions = SessionConditions()
                    resetAllLapComparison()
                    resetGraphHistories()
                    newParticipantsRoster = true   // live rows bring their own grid
                    statedRestriction = null
                    statedRestrictionDriver = -1
                    v6PlaybackActive = false
                }
            }

            // Each status and damage row is the driver's whole state: a field it
            // lacks is withdrawn (restricted telemetry), and one without any
            // field means none is readable.
            "status" -> {
                val ersPercent = row.optionalDouble("ers_pct")?.roundToInt()
                val ersMode = row.optionalInt("ers_mode")
                val fuelKg = row.optionalDouble("fuel_kg")
                val fuelLaps = row.optionalDouble("fuel_laps")
                val brakeBias = row.optionalInt("front_brake_bias")
                val tyreCompound = row.optionalInt("visual_compound")
                val tyreActualCompound = row.optionalInt("tyre_compound")
                val tyreAgeLaps = row.optionalInt("tyre_age_laps")
                val carriesFields = ersPercent != null || ersMode != null || fuelKg != null ||
                    fuelLaps != null || brakeBias != null || tyreCompound != null ||
                    tyreActualCompound != null || tyreAgeLaps != null
                val sessionTime = row.optionalDouble("session_time") ?: Double.NaN
                if (carriesFields) {
                    acceptGraphRow(row, RowFamily.STATUS)
                } else {
                    post { historiesByRow.getValue(RowFamily.STATUS).forEach { it.markUnavailable() } }
                }
                post {
                    // Live, the engine's lap tracker states the stint (lap_state).
                    if (carriesFields && playbackActive) stint.accept(sessionTime, tyreActualCompound, tyreCompound, tyreAgeLaps)
                    cold = cold.copy(
                        statusAvailable = carriesFields,
                        ersPercent = ersPercent ?: 0,
                        ersMode = ersMode ?: 0,
                        fuelKg = fuelKg ?: 0.0,
                        fuelLaps = fuelLaps ?: 0.0,
                        brakeBias = brakeBias ?: 0,
                        tyreCompound = tyreCompound ?: 0,
                        tyreActualCompound = tyreActualCompound ?: 0,
                        tyreAgeLaps = tyreAgeLaps ?: 0,
                    )
                }
            }

            "damage" -> {
                val wearFl = row.optionalDouble("tyre_wear_fl")?.toFloat()
                val wearFr = row.optionalDouble("tyre_wear_fr")?.toFloat()
                val wearRl = row.optionalDouble("tyre_wear_rl")?.toFloat()
                val wearRr = row.optionalDouble("tyre_wear_rr")?.toFloat()
                val carriesWear = wearFl != null || wearFr != null || wearRl != null ||
                    wearRr != null
                val carriesDamage = CarDamageState.carriesDamage(row)
                if (carriesWear || carriesDamage) {
                    acceptGraphRow(row, RowFamily.DAMAGE)
                } else {
                    post { historiesByRow.getValue(RowFamily.DAMAGE).forEach { it.markUnavailable() } }
                }
                post {
                    damage = if (carriesDamage) CarDamageState.of(row) else CarDamageState()
                    cold = cold.copy(
                        tyreWearFl = wearFl ?: 0f,
                        tyreWearFr = wearFr ?: 0f,
                        tyreWearRl = wearRl ?: 0f,
                        tyreWearRr = wearRr ?: 0f,
                        tyreWearAvailable = carriesWear,
                    )
                }
            }

            // Records carry the motion families on the binary path; a seek
            // flush before V6 restates them as JSON.
            "motion" -> acceptGraphRow(row, RowFamily.MOTION)
            "motion_ex" -> acceptGraphRow(row, RowFamily.MOTION_EX)

            // Every car's position, whole; records build theirs in acceptBinary.
            "positions" -> {
                val cars = row.optJSONArray("cars") ?: return
                val xByCar = DoubleArray(MAX_CARS) { Double.NaN }
                val zByCar = DoubleArray(MAX_CARS) { Double.NaN }
                repeat(cars.length()) { arrayIndex ->
                    val car = cars.optJSONObject(arrayIndex) ?: return@repeat
                    val carIndex = car.optInt("idx", arrayIndex)
                    if (carIndex in 0 until MAX_CARS) {
                        xByCar[carIndex] = car.optDouble("x", Double.NaN)
                        zByCar[carIndex] = car.optDouble("z", Double.NaN)
                    }
                }
                mapPositions.lazySet(
                    MapPositions(
                        playerIndex = row.optInt("player_idx", mapPositions.get().playerIndex),
                        xByCar = xByCar,
                        zByCar = zByCar,
                    ),
                )
            }

            "session" -> {
                val sessionType = row.optionalInt("session_type")
                val totalLaps = row.optInt("total_laps")
                val trackId = row.optInt("track_id", -1)
                val sessionTrackLengthM = row.optDouble("track_length_m")
                val slmTrackStatus = row.optionalInt("active_aero_track_status") ?: -1
                post {
                    val changedSession =
                        (cold.trackId >= 0 && trackId >= 0 && cold.trackId != trackId) ||
                            (cold.sessionType != null && sessionType != null &&
                                cold.sessionType != sessionType)
                    if (changedSession && !playbackActive) resetLiveLapComparison()
                    // Direct mode gets no participants_reset; a new track or
                    // session type is a new grid.
                    if (changedSession) newParticipantsRoster = true
                    if (trackId >= 0 && cold.trackId != trackId) forgetSectorStarts()
                    if (sessionTrackLengthM > 0.0) trackLengthM = sessionTrackLengthM
                    cold = cold.copy(
                        totalLaps = totalLaps,
                        sessionType = sessionType,
                        trackId = trackId,
                        slmTrackStatus = slmTrackStatus,
                    )
                    if (changedSession && !playbackActive) clearRaceEvents()
                    sessionConditions = parseSessionConditions(
                        row,
                        if (changedSession) SessionConditions() else sessionConditions,
                    )
                }
            }

            "race_event" -> {
                val event = parseRaceEvent(row, latestLapNumber) ?: return
                post { acceptRaceEvent(event) }
            }

            "driver_lap_history" -> {
                val history = parseDriverLapHistory(row) ?: return
                post { if (history != driverLapHistory) driverLapHistory = history }
            }

            // A whole snapshot each time, so it simply replaces the last.
            "strategy" -> {
                val snapshot = parseStrategySnapshot(row)
                post {
                    strategy = snapshot
                    strategyStale = false
                }
            }

            "tyre_sets" -> {
                val carIdx = row.optionalInt("car_idx")
                // Rows projected from a V6 recording are scoped to the driver the
                // desktop selected, and say so before any row names the player.
                val v6Projected = row.has("_v6_type")
                if (!ownsTyreSets(carIdx, playerIndex, v6Projected)) return
                if (v6Projected && carIdx != null && carIdx in 0 until MAX_CARS) {
                    setSelectedDriver(carIdx)
                }
                // The desktop rebroadcasts this type when the driver's access
                // changes. A withdrawal carries no "sets", and the sets it last
                // sent are no longer readable, so drop them.
                if (row.optionalBoolean("available") == false) {
                    post { cold = cold.copy(tyreSets = emptyList()) }
                    return
                }
                if (row.optJSONArray("sets") == null) return
                val sets = row.optJSONArray("sets")?.let { array ->
                    List(array.length()) { index ->
                        val set = array.optJSONObject(index) ?: JSONObject()
                        TyreSetEntry(
                            index = set.optInt("idx", index),
                            actualCompound = set.optInt("actual_compound"),
                            visualCompound = set.optInt("visual_compound"),
                            wear = set.optDouble("wear").toFloat(),
                            available = set.optBoolean("available"),
                            recommendedSession = set.optInt("recommended_session"),
                            lifeSpan = set.optInt("life_span"),
                            usableLife = set.optInt("usable_life"),
                            lapDeltaMs = set.optInt("lap_delta_ms"),
                            fitted = set.optBoolean("fitted"),
                            avgWearPerLap = if (set.isNull("avg_wear_per_lap")) null
                                else set.optDouble("avg_wear_per_lap").toFloat(),
                        )
                    }
                }.orEmpty()
                post { cold = cold.copy(tyreSets = sets) }
            }

            // The whole grid: a car missing from it has left the tower.
            "timing" -> {
                val cars = row.optJSONArray("cars")?.let { array ->
                    List(array.length()) { arrayIndex ->
                        val car = array.optJSONObject(arrayIndex) ?: JSONObject()
                        TimingCarEntry(
                            index = car.optInt("idx", arrayIndex),
                            position = car.optionalInt("position") ?: 0,
                            lapNumber = car.optionalInt("lap_num") ?: 0,
                            currentLapMs = car.optionalInt("current_lap_ms") ?: 0,
                            lastLapMs = car.optionalInt("last_lap_ms") ?: 0,
                            gapMs = car.optionalInt("gap_ms") ?: 0,
                            pitStatus = car.optionalInt("pit_status") ?: 0,
                            lapInvalid = car.optionalBoolean("lap_invalid") ?: false,
                            penaltiesSeconds = car.optionalInt("penalties_s") ?: 0,
                            driveThroughPenalties = car.optionalInt("num_dt_pens") ?: 0,
                            stopGoPenalties = car.optionalInt("num_sg_pens") ?: 0,
                            resultStatus = car.optionalInt("result_status") ?: 0,
                        )
                    }
                }.orEmpty()
                val rowPlayer = row.optionalInt("player_idx")?.takeIf { it >= 0 }
                post {
                    timing = timing.copy(
                        playerIndex = rowPlayer ?: timing.playerIndex,
                        cars = cars,
                    )
                }
            }

            "participants" -> {
                val drivers = row.optJSONArray("drivers")?.let { array ->
                    buildMap {
                        repeat(array.length()) { arrayIndex ->
                            val driver = when (val value = array.opt(arrayIndex)) {
                                is JSONObject -> value
                                is String -> runCatching { JSONObject(value) }.getOrNull()
                                else -> null
                            } ?: return@repeat
                            val index = driver.optInt("idx", arrayIndex)
                            val name = driver.optString("name").trim()
                            if (name.isEmpty()) return@repeat
                            put(
                                index,
                                TimingDriver(
                                    index = index,
                                    name = name,
                                    raceNumber = driver.optInt("race_number"),
                                    teamColor = driver.optString("livery_color", "#8e8e8e"),
                                    yourTelemetry = driver.optionalInt("your_telemetry"),
                                ),
                            )
                        }
                    }
                }.orEmpty()
                post {
                    // A malformed/empty roster is not a successful Participants
                    // update. Keep a valid roster if one is already displayed and
                    // leave the missing flag set so paired mode retries after 3 s.
                    if (drivers.isNotEmpty()) {
                        // Participants can list fewer active slots than timing
                        // still shows (a recording replays every roster it
                        // stored). Keep known drivers by car index and apply the
                        // incoming ones instead of replacing the whole roster.
                        val roster = if (newParticipantsRoster) drivers else timing.drivers + drivers
                        newParticipantsRoster = false
                        timing = timing.copy(drivers = roster, hasParticipants = true)
                    } else if (timing.drivers.isEmpty()) {
                        timing = timing.copy(hasParticipants = false)
                    }
                }
            }

            // Every car's whole status. A car whose tyre fields are withdrawn
            // (its access changed) shows no compound rather than the last one.
            "all_status" -> {
                val statuses = buildMap {
                    val array = row.optJSONArray("cars")
                    if (array != null) repeat(array.length()) { arrayIndex ->
                        val car = array.optJSONObject(arrayIndex) ?: return@repeat
                        val actual = car.optionalInt("tyre_compound")
                        val visual = car.optionalInt("visual_compound")
                        val age = car.optionalInt("tyre_age_laps")
                        if (actual == null && visual == null && age == null) return@repeat
                        put(car.optInt("idx", arrayIndex), TimingTyreStatus(actual ?: 0, visual ?: 0, age ?: 0))
                    }
                }
                post { timing = timing.copy(tyreStatuses = statuses) }
            }

            "protocol_context" -> {
                clearRecords()
                setSelectedDriver(-1)
                post {
                    statedRestriction = null
                    statedRestrictionDriver = -1
                    v6PlaybackActive = false
                }
                mapPositions.lazySet(MapPositions())
                val year = row.optionalInt("protocol_year")
                val formula = row.optionalInt("formula")
                val regulations2026 = row.optionalBoolean("regulations_2026")
                post {
                    resetAllLapComparison()
                    resetGraphHistories()
                    damage = CarDamageState()
                    strategy = null
                    cold = cold.copy(
                        protocolYear = year,
                        formula = formula,
                        aeroMode = resolveAeroMode(year, regulations2026, formula, null),
                        labels = emptyMap(),
                        trackId = -1,
                        sessionType = null,
                        tyreSets = emptyList(),
                        statusAvailable = false,
                        tyreWearFl = 0f,
                        tyreWearFr = 0f,
                        tyreWearRl = 0f,
                        tyreWearRr = 0f,
                        tyreWearAvailable = false,
                    )
                    timing = TimingTowerState(
                        drivers = timing.drivers,
                        hasParticipants = timing.hasParticipants,
                    )
                }
            }

            // A seek in a recording played on the phone: what follows is the
            // state at the new cursor, as after a paired desktop's reset.
            "timeline_reset", "playback_seek_flush" -> {
                clearRecords()
                mapPositions.lazySet(MapPositions())
                post {
                    if (strategy != null) strategyStale = true
                    // Streamed playback events from before a seek may now be
                    // ahead of the cursor; the recording's catalogue is kept.
                    if (playbackActive) {
                        receivedRaceEvents = emptyList()
                        publishRaceEvents()
                    }
                    resetPlaybackCursorComparison()
                    graphHistories.values.forEach { it.clear() }
                    stint.reset()
                    // A seek/reset may be delivered after its reconstructed
                    // Participants row. Keep that roster; a real game-session
                    // change has its own participants_reset signal.
                    timing = TimingTowerState(
                        drivers = timing.drivers,
                        hasParticipants = timing.hasParticipants,
                    )
                }
            }

            "participants_reset" -> {
                clearRecords()
                setSelectedDriver(-1)
                post {
                    strategy = null
                    resetAllLapComparison()
                    resetGraphHistories()
                    newParticipantsRoster = true
                    timing = timing.copy(drivers = emptyMap(), hasParticipants = false)
                    if (!playbackActive) {
                        clearRaceEvents()
                        sessionConditions = SessionConditions()
                    }
                }
            }

            "protocol_status" -> {
                val year = row.optionalInt("active_format") ?: row.optionalInt("detected_format")
                val formula = row.optionalInt("formula")
                val regulations2026 = row.optionalBoolean("regulations_2026")
                val fallbackAero = row.optString("aero_mode").takeIf { it.isNotEmpty() }
                val presentationYear = row.optionalInt("presentation_format") ?: year
                val hasMguh = row.optJSONObject("capabilities")?.optionalBoolean("hasMguh") ?: false
                val rpmAxisMax = row.optionalInt("rpm_axis_max")?.takeIf { it > 0 } ?: 16000
                val labelsObject = row.optJSONObject("labels")
                val labels = buildMap {
                    if (labelsObject != null) {
                        for (key in labelsObject.keys()) {
                            val value = labelsObject.opt(key)
                            if (value is String) put(key, value)
                        }
                    }
                }
                post {
                    cold = cold.copy(
                        protocolYear = year,
                        presentationYear = presentationYear,
                        hasMguh = hasMguh,
                        rpmAxisMax = rpmAxisMax,
                        formula = formula,
                        aeroMode = resolveAeroMode(year, regulations2026, formula, fallbackAero),
                        labels = labels,
                    )
                }
            }

            "recording_error" -> {
                val operation = row.optString("operation", "save")
                val detail = row.optString("message", "Unknown error")
                updateSource("error", "Recording $operation failed: $detail")
                showMessage("Recording $operation failed: $detail")
            }
        }
    }

    private fun setSelectedDriver(index: Int) {
        if (playerIndex == index) return
        playerIndex = index
        // What is on screen belongs to the previous driver: start the new one
        // from blank. The engine seeds this driver's state right after switching.
        hot.set(HotTelemetry())
        post {
            selectedDriverIndex = index
            resetGraphHistories()
            damage = CarDamageState()
            cold = cold.copy(
                statusAvailable = false,
                tyreWearAvailable = false,
                tyreSets = emptyList(),
            )
        }
    }

    /**
     * A recording is about to play on the phone: forget the previous source's
     * session, roster and laps, as a new protocol context does.
     */
    fun beginLocalPlayback(title: String) {
        transport.set(PlaybackTransport())
        acceptColdRow("{\"type\":\"protocol_context\"}")
        acceptColdRow("{\"type\":\"participants_reset\"}")
        post {
            localRecording = title
            transportPlaying = false
            transportSpeed = 1f
            transportTotal = 0.0
        }
    }

    /** The phone's recording closed; the previous source comes back next. */
    fun endLocalPlayback() {
        transport.set(PlaybackTransport())
        acceptColdRow("{\"type\":\"playback_close\"}")
        acceptColdRow("{\"type\":\"protocol_context\"}")
        acceptColdRow("{\"type\":\"participants_reset\"}")
        post {
            localRecording = null
            transportPlaying = false
        }
    }

    fun updateSettings(value: AndroidSettings) = post { settings = value }

    fun updateSource(state: String, detail: String? = null) = post {
        sourceStatus = SourceStatus(state, detail)
        sourceStatusListener?.invoke(sourceStatus)
    }

    fun updatePairingBusy(value: Boolean) = post { pairingBusy = value }

    /**
     * Receives every source state change on the main thread; the listener
     * service keeps its notification showing the latest one. Since the store
     * outlives the UI (the process holds it, the service reads it), a slot
     * rather than a Compose flow.
     */
    fun setSourceStatusListener(listener: ((SourceStatus) -> Unit)?) {
        post { sourceStatusListener = listener }
    }

    fun setLapDeltaRequester(requester: ((PlaybackLapDeltaRequest) -> Boolean)?) {
        lapDeltaRequester = requester
    }

    /** Receives replies to lap-delta requests numbered from [ANALYSIS_REQUEST_BASE]. */
    fun setAnalysisDeltaSink(sink: ((Long, JSONObject?) -> Unit)?) {
        analysisDeltaSink = sink
    }

    /** Receives `driver_laps` replies: another driver's lap catalogue. */
    fun setAnalysisDriverLapsSink(sink: ((JSONObject) -> Unit)?) {
        analysisDriverLapsSink = sink
    }

    /** Receives `braking_zones` replies: the braking zones of the laps Analysis shows. */
    fun setAnalysisBrakingSink(sink: ((JSONObject) -> Unit)?) {
        analysisBrakingSink = sink
    }

    /** Receives `analysis_map` replies: the map layer Analysis shows, painted per lap. */
    fun setAnalysisMapSink(sink: ((JSONObject) -> Unit)?) {
        analysisMapSink = sink
    }

    fun resetLapComparison() = post { resetAllLapComparison() }

    fun notifyPairingSucceeded() = post { pairingSuccessId++ }

    fun clearDiscovery() = post { discoveredDesktops.clear() }

    fun discovered(value: DiscoveredDesktop) = post {
        val index = discoveredDesktops.indexOfFirst { it.serverId == value.serverId }
        if (index >= 0) discoveredDesktops[index] = value else discoveredDesktops.add(value)
    }

    fun showMessage(text: String) = post {
        message = UiMessage(messageIds.incrementAndGet(), text)
    }

    /**
     * A [row] row for the graph histories: a sample for each enabled history
     * timed by that family, and the newest value of fields others hold from it.
     */
    private fun acceptGraphRow(row: JSONObject, family: RowFamily) {
        val samples = historiesByRow.getValue(family).filter { it.enabled }
        val held = heldByRow.getValue(family).filter { graphHistories.getValue(it.family).enabled }
        if (samples.isEmpty() && held.isEmpty()) return
        val sessionTime = row.optionalDouble("session_time") ?: Double.NaN
        val patches = samples.map { it to graphPatch(row, it.family) }
        val values = held.map { it to (row.optionalDouble(it.key)?.toFloat() ?: Float.NaN) }
        post {
            for ((field, value) in values) graphHistories.getValue(field.family).hold(field, value)
            for ((history, patch) in patches) history.accept(sessionTime, patch)
        }
    }

    /** A row's values of [family]'s own fields by slot, NaN where the patch left one out. */
    private fun graphPatch(row: JSONObject, family: GraphFamily): FloatArray =
        FloatArray(family.fields.size) { slot ->
            val field = family.fields[slot]
            if (field.source != family.row) Float.NaN else row.optionalDouble(field.key)?.toFloat() ?: Float.NaN
        }

    private fun post(block: () -> Unit) {
        if (Looper.myLooper() == Looper.getMainLooper()) block() else main.post(block)
    }

    private fun forgetSectorStarts() {
        sectorStartM[1] = Double.NaN
        sectorStartM[2] = Double.NaN
    }

    /** How far through its sector the car is, 0 to 1; NaN until that sector's ends are known. */
    private fun sectorFraction(sample: LiveLapSample): Float {
        val sector = sample.sector
        if (sector !in 0..2 || !sample.lapDistanceM.isFinite()) return Float.NaN
        val start = sectorStartM[sector]
        val end = if (sector < 2) sectorStartM[sector + 1] else trackLengthM.takeIf { it > 0.0 } ?: Double.NaN
        if (!start.isFinite() || !end.isFinite() || end <= start) return Float.NaN
        return ((sample.lapDistanceM - start) / (end - start)).toFloat().coerceIn(0f, 1f)
    }

    private fun publishLapComparison(value: DashboardLapComparisonState) {
        if (lapComparison.get() != value) lapComparison.lazySet(value)
    }

    private fun resetLiveLapComparison() {
        liveFastestLap = 0
        liveFastestLapMs = 0
        publishLapComparison(DashboardLapComparisonState())
    }

    private fun resetAllLapComparison() {
        resetLiveLapComparison()
        playbackActive = false
        playbackFastestLap = 0
        playbackDeltaAvailable = false
        playbackLaps = emptyList()
        playbackSelectedLap = 0
        setPlaybackCursor(Double.NaN)
        playbackCursorSample = null
        activePlaybackRequest = null
        playbackDeltaCache.clear()
        playbackDeltaUnavailable.clear()
        trackLengthM = 0.0
        forgetSectorStarts()
        if (playbackCatalog.active) {
            playbackCatalog = PlaybackCatalog(generation = playbackCatalog.generation + 1)
        }
    }

    private fun setPlaybackCursor(sessionTime: Double) {
        playbackCursorSessionTime = sessionTime
        playbackCursorPublished = sessionTime
        if (recordingRaceEvents.isNotEmpty()) publishRaceEvents()
    }

    private fun acceptRaceEvent(event: RaceEventEntry) {
        if (event.code == "FLBK") {
            // A flashback rewinds the session: what followed it never happened.
            val target = event.flashbackSessionTime
            if (target != null && target.isFinite() && target >= 0.0) {
                receivedRaceEvents = receivedRaceEvents.filter { it.sessionTime <= target }
                publishRaceEvents()
            }
            return
        }
        val next = appendRaceEvent(receivedRaceEvents, event)
        if (next === receivedRaceEvents) return
        receivedRaceEvents = next
        publishRaceEvents()
    }

    private fun clearRaceEvents() {
        receivedRaceEvents = emptyList()
        recordingRaceEvents = emptyList()
        publishRaceEvents()
    }

    /**
     * The phone's own playback lists the recording's events up to the cursor,
     * as the desktop does; otherwise the events received so far.
     */
    private fun publishRaceEvents() {
        val next = if (playbackActive && recordingRaceEvents.isNotEmpty()) {
            val cursor = playbackCursorSessionTime
            if (!cursor.isFinite()) {
                raceEvents
            } else {
                val count = recordingRaceEvents.indexOfFirst { it.sessionTime > cursor }
                    .let { if (it == -1) recordingRaceEvents.size else it }
                if (count == raceEvents.size && raceEvents.lastOrNull() === recordingRaceEvents.getOrNull(count - 1)) {
                    raceEvents
                } else {
                    recordingRaceEvents.subList(0, count).toList()
                }
            }
        } else {
            receivedRaceEvents
        }
        if (next !== raceEvents) raceEvents = next
    }

    private fun resetPlaybackCursorComparison() {
        activePlaybackRequest = null
        playbackSelectedLap = 0
        setPlaybackCursor(Double.NaN)
        playbackCursorSample = null
        if (playbackActive) {
            val fastestTime = playbackLaps.firstOrNull {
                it.lapNumber == playbackFastestLap
            }?.lapTimeMs ?: 0
            publishLapComparison(DashboardLapComparisonState(fastestLapMs = fastestTime))
        } else {
            // The engine restates the delta; the fastest lap stands until lap_state changes it.
            publishLapComparison(DashboardLapComparisonState(fastestLapMs = liveFastestLapMs))
        }
    }

    private fun installPlaybackMetadata(
        laps: List<PlaybackLapMeta>,
        fastestLap: Int,
        deltaAvailable: Boolean,
        playbackTrackLengthM: Double,
        playbackDriver: Int,
    ) {
        val previousCatalog = playbackCatalog
        resetAllLapComparison()
        playbackActive = true
        playbackLaps = laps
        playbackFastestLap = fastestLap
        playbackDeltaAvailable = deltaAvailable
        trackLengthM = playbackTrackLengthM.takeIf { it.isFinite() && it > 0.0 } ?: 0.0
        val fastestTime = playbackLaps.firstOrNull {
            it.lapNumber == fastestLap
        }?.lapTimeMs ?: 0
        publishLapComparison(DashboardLapComparisonState(fastestLapMs = fastestTime))

        // Every subscription snapshot repeats this row. Only a different
        // recording or driver is a new catalogue, so Analysis keeps its laps
        // across page changes.
        val catalog = PlaybackCatalog(
            generation = previousCatalog.generation,
            active = true,
            driverIndex = playbackDriver,
            laps = laps.map {
                PlaybackLapInfo(
                    it.lapNumber,
                    it.lapTimeMs,
                    it.startSessionTime,
                    it.endSessionTime,
                    it.tyreCompound,
                    it.visualCompound,
                )
            },
            fastestLap = fastestLap,
            deltaAvailable = deltaAvailable,
            trackLengthM = trackLengthM,
        )
        playbackCatalog = if (catalog == previousCatalog) {
            previousCatalog
        } else {
            catalog.copy(generation = maxOf(previousCatalog.generation, playbackCatalog.generation) + 1)
        }
    }

    private fun updatePlaybackReference(sample: LiveLapSample) {
        if (!playbackActive || sample.lapNumber <= 0 || !sample.lapDistanceM.isFinite()) return
        if (sample.sessionTime.isFinite()) setPlaybackCursor(sample.sessionTime)
        playbackSelectedLap = sample.lapNumber
        playbackCursorSample = sample
        publishPlaybackAtCursor(
            playbackLaps.firstOrNull { it.lapNumber == sample.lapNumber },
        )
    }

    private fun updatePlaybackCursor(sessionTime: Double) {
        if (!playbackActive || !sessionTime.isFinite()) return
        setPlaybackCursor(sessionTime)
        val current = playbackLaps.asSequence()
            .filter {
                it.startSessionTime.isFinite() && it.endSessionTime.isFinite() &&
                    sessionTime >= it.startSessionTime && sessionTime <= it.endSessionTime
            }
            .maxByOrNull { it.startSessionTime }
        if (current == null) {
            playbackSelectedLap = 0
            playbackCursorSample = null
        } else if (playbackSelectedLap != current.lapNumber) {
            playbackSelectedLap = current.lapNumber
            playbackCursorSample = null
        }
        publishPlaybackAtCursor(current)
    }

    private fun publishPlaybackAtCursor(current: PlaybackLapMeta?) {
        val fastest = playbackLaps.firstOrNull { it.lapNumber == playbackFastestLap }
        if (fastest == null || current == null) {
            publishLapComparison(
                DashboardLapComparisonState(fastestLapMs = fastest?.lapTimeMs ?: 0),
            )
            return
        }

        val key = current.lapNumber to fastest.lapNumber
        val cached = playbackDeltaCache[key]
        if (cached != null) {
            val cursorDistance = interpolateDistanceAtSessionTime(
                cached.progress,
                playbackCursorSessionTime,
            ) ?: playbackCursorSample
                ?.takeIf { it.lapNumber == current.lapNumber }
                ?.lapDistanceM
            if (cursorDistance != null && cursorDistance.isFinite()) {
                applyPlaybackDelta(fastest.lapTimeMs, cached, cursorDistance)
            } else {
                publishLapComparison(DashboardLapComparisonState(fastestLapMs = fastest.lapTimeMs))
            }
            return
        }

        publishLapComparison(DashboardLapComparisonState(fastestLapMs = fastest.lapTimeMs))
        if (!playbackDeltaAvailable || key in playbackDeltaUnavailable) return
        val requester = lapDeltaRequester ?: return
        if (activePlaybackRequest?.let {
                it.currentLap == current.lapNumber && it.comparisonLap == fastest.lapNumber
            } == true) return
        val request = PlaybackLapDeltaRequest(
            requestId = ++playbackRequestId,
            currentLap = current.lapNumber,
            comparisonLap = fastest.lapNumber,
        )
        activePlaybackRequest = request
        if (!requester(request)) activePlaybackRequest = null
    }

    private fun acceptPlaybackDelta(
        requestId: Long,
        currentLap: Int,
        comparisonLap: Int,
        curve: LapDeltaCurve?,
    ) {
        val active = activePlaybackRequest
        if (active == null || active.requestId != requestId) return
        activePlaybackRequest = null
        if (!playbackActive) return
        if (curve == null) {
            playbackDeltaUnavailable += active.currentLap to active.comparisonLap
            return
        }
        if (currentLap <= 0 || comparisonLap <= 0) return
        if (active.currentLap != currentLap || active.comparisonLap != comparisonLap) return
        if (curve.currentLap != currentLap || curve.comparisonLap != comparisonLap) return
        val key = currentLap to comparisonLap
        playbackDeltaCache.remove(key)
        playbackDeltaCache[key] = curve
        while (playbackDeltaCache.size > MAX_PLAYBACK_DELTA_CURVES) {
            playbackDeltaCache.remove(playbackDeltaCache.keys.first())
        }
        if (playbackSelectedLap == currentLap && playbackFastestLap == comparisonLap) {
            publishPlaybackAtCursor(
                playbackLaps.firstOrNull { it.lapNumber == currentLap },
            )
        }
    }

    private fun applyPlaybackDelta(
        fastestLapMs: Int,
        curve: LapDeltaCurve,
        cursorDistanceM: Double,
    ) {
        val summary = summarizeDelta(curve, cursorDistanceM)
        publishLapComparison(DashboardLapComparisonState(
            fastestLapMs = fastestLapMs,
            lapDeltaSeconds = summary.lapSeconds,
            sector1DeltaSeconds = summary.sector1Seconds,
            sector2DeltaSeconds = summary.sector2Seconds,
            sector3DeltaSeconds = summary.sector3Seconds,
        ))
    }

    private fun readLapDeltaCurve(data: JSONObject): LapDeltaCurve? {
        val sectors = mutableListOf(mutableListOf<DeltaSample>())
        val samples = data.optJSONArray("samples")
        if (samples != null) repeat(samples.length()) { index ->
            val sample = samples.optJSONObject(index) ?: return@repeat
            if (!sample.optBoolean("valid", true)) {
                if (sectors.last().isNotEmpty()) sectors.add(mutableListOf())
                return@repeat
            }
            val delta = sample.optDouble("delta_seconds", Double.NaN)
            val distance = sample.optDouble("lap_distance_m", Double.NaN)
            if (delta.isFinite() && distance.isFinite()) {
                sectors.last().add(DeltaSample(distance, delta))
            }
        }
        val values = sectors.filter { it.isNotEmpty() }
        if (values.isEmpty()) return null
        // The current lap's map, built by libtnrp (tnrp/LapProgress.h).
        val map = data.optJSONObject("currentProgressMap")
        val times = map?.optJSONArray("t")
        val elapsed = map?.optJSONArray("elapsedMs")
        val distances = map?.optJSONArray("distance")
        val count = minOf(times?.length() ?: 0, elapsed?.length() ?: 0, distances?.length() ?: 0)
        val progress = if (count >= 2) List(count) { index ->
            PlaybackProgressSample(
                sessionTime = times!!.optDouble(index, Double.NaN),
                elapsedMs = elapsed!!.optInt(index, -1),
                distanceM = distances!!.optDouble(index, Double.NaN),
            )
        } else emptyList()
        return LapDeltaCurve(
            currentLap = data.optInt("currentLapNum"),
            comparisonLap = data.optInt("comparisonLapNum"),
            sectors = values,
            progress = progress,
        )
    }

    private fun interpolateDistanceAtSessionTime(
        points: List<PlaybackProgressSample>,
        sessionTime: Double,
    ): Double? {
        if (points.size < 2 || !sessionTime.isFinite() ||
            sessionTime < points.first().sessionTime ||
            sessionTime > points.last().sessionTime) return null
        var low = 1
        var high = points.size
        while (low < high) {
            val middle = (low + high) ushr 1
            if (points[middle].sessionTime < sessionTime) low = middle + 1 else high = middle
        }
        if (low >= points.size) return points.last().distanceM
        val before = points[low - 1]
        val after = points[low]
        val span = after.sessionTime - before.sessionTime
        val ratio = if (span > 0.0) (sessionTime - before.sessionTime) / span else 1.0
        return before.distanceM + (after.distanceM - before.distanceM) * ratio
    }

    private fun summarizeDelta(curve: LapDeltaCurve, cursorDistanceM: Double): LapDeltaSummary {
        val sectorValues = (0..2).map { index ->
            val samples = curve.sectors.getOrNull(index)
            if (samples.isNullOrEmpty() || cursorDistanceM < samples.first().distanceM) {
                null
            } else {
                interpolateDelta(samples, cursorDistanceM.coerceAtMost(samples.last().distanceM))
            }
        }
        val visible = sectorValues.filterNotNull()
        return LapDeltaSummary(
            lapSeconds = visible.takeIf { it.isNotEmpty() }?.sum(),
            sector1Seconds = sectorValues[0],
            sector2Seconds = sectorValues[1],
            sector3Seconds = sectorValues[2],
        )
    }

    private fun interpolateDelta(samples: List<DeltaSample>, distanceM: Double): Double? {
        if (distanceM < samples.first().distanceM || distanceM > samples.last().distanceM) return null
        var low = 1
        var high = samples.size
        while (low < high) {
            val middle = (low + high) ushr 1
            if (samples[middle].distanceM < distanceM) low = middle + 1 else high = middle
        }
        if (low >= samples.size) return samples.last().deltaSeconds
        val before = samples[low - 1]
        val after = samples[low]
        val span = after.distanceM - before.distanceM
        if (span <= 0.0) return after.deltaSeconds
        val ratio = (distanceM - before.distanceM) / span
        return before.deltaSeconds + (after.deltaSeconds - before.deltaSeconds) * ratio
    }

    // Mirrors tnrp::presentationFormat: on the 2026 protocol the cars' regulations
    // decide (Car Telemetry 2 m_2026Regulations), then Formula (13 = F1 26), then
    // the protocol alone.
    private fun resolveAeroMode(year: Int?, regulations2026: Boolean?, formula: Int?, fallback: String?): String = when {
        year == 2026 && regulations2026 != null -> if (regulations2026) "slm" else "drs"
        year == 2026 && (formula == null || formula == 13) -> "slm"
        year != null -> "drs"
        fallback == "slm" -> "slm"
        else -> "drs"
    }
}
