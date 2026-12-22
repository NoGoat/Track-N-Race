package com.nogoat.tracknrace.pages

import android.content.res.Configuration
import android.graphics.Paint
import android.graphics.RectF
import androidx.compose.foundation.gestures.Orientation
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.rememberScrollableState
import androidx.compose.foundation.gestures.scrollable
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.Tab
import androidx.compose.material3.PrimaryTabRow
import androidx.compose.material3.PrimaryScrollableTabRow
import androidx.compose.material3.IconButton
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.HorizontalDivider
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.ui.unit.sp
import androidx.compose.material3.VerticalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.foundation.selection.toggleable
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.Stable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.State
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableDoubleStateOf
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.structuralEqualityPolicy
import androidx.compose.runtime.snapshotFlow
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.isSpecified
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.LayoutCoordinates
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.nogoat.tracknrace.GraphWindow
import com.nogoat.tracknrace.isSecondaryLap
import com.nogoat.tracknrace.secondaryLapNumber
import com.nogoat.tracknrace.GraphsController
import com.nogoat.tracknrace.PlaybackCatalog
import com.nogoat.tracknrace.R
import com.nogoat.tracknrace.LapTrace
import com.nogoat.tracknrace.SampleSeries
import com.nogoat.tracknrace.TrendData
import com.nogoat.tracknrace.TrendLap
import com.nogoat.tracknrace.formatLapTimeMs
import com.nogoat.tracknrace.PairedTelemetryPage
import com.nogoat.tracknrace.GraphFamily
import com.nogoat.tracknrace.GraphField
import com.nogoat.tracknrace.SampleHistory
import com.nogoat.tracknrace.TelemetryStore
import com.nogoat.tracknrace.FileAColor
import com.nogoat.tracknrace.FileBColor
import com.nogoat.tracknrace.NativeTelemetry
import com.nogoat.tracknrace.FileLabels
import com.nogoat.tracknrace.SECONDARY_LAP_BASE
import java.util.Locale
import kotlin.math.abs
import kotlin.math.ceil
import kotlin.math.floor
import kotlin.math.log10
import kotlin.math.pow
import kotlin.math.max
import kotlin.math.min
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.conflate
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.job
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import kotlinx.coroutines.launch

// Live status arrives about twice a second; the window keeps moving between
// rows, but never further than this past the newest one.
private const val LIVE_LEAD_SECONDS = 1.0
// A pause between samples longer than this is a gap, not a line.
private const val GAP_SECONDS = 2.5
private const val BACKFILL_TICK_MS = 250L
// A tab's padding either side of its name, as Material's tabs.
private const val TAB_PADDING_DP = 16
// A chart's header is inset as the tabs; its plot only enough to keep the Y labels off the screen's edge.
private const val HEADER_INSET_DP = 12
private const val PLOT_START_INSET_DP = 2
private const val Y_TICKS = 3
// A chart's Y axis of more than one line beyond this is thinned to this many.
private const val MAX_Y_LINES = 3
// Round ticks asked of a per-lap trend's range: enough that a narrow one still gets several, before thinning.
private const val Y_TICKS_BEFORE_THINNING = 5
// The left gutter before any chart on a tab has Y labels to fit.
private const val Y_GUTTER_DP = 46f
// Between a Y label and the plot.
private const val Y_LABEL_GAP_DP = 2f
// One right-hand axis's labels, as the desktop's 50 px offset.
private const val RIGHT_AXIS_DP = 38f
private const val X_AXIS_DP = 18f
private const val PLOT_PAD_DP = 6f
private const val MIN_X_LABEL_SPACING_DP = 64f
private val X_STEPS = doubleArrayOf(1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0)
// The window's right edge moves in steps of this share of the window: under a
// pixel on any phone, so a long window redraws only when its lines would move.
private const val RIGHT_EDGE_STEPS = 1200.0
// The current lap is drawn up to the cursor in steps of this many seconds.
private const val LAP_CUTOFF_STEP_SECONDS = 0.05
// A span's bitmap covers this much more than the span when drawn, and is
// drawn again once the span outgrows it.
private const val SPAN_HEADROOM = 1.25
private const val SPAN_BASE_SECONDS = 60.0
// New samples are added to a chart's bitmap at most this often.
private const val RASTER_INTERVAL_MS = 50L
// Filtered, so a raster stretched between redraws stays smooth.
private val RASTER_PAINT = Paint(Paint.FILTER_BITMAP_FLAG)
// A round tick nearer a range end than this share of a step is dropped for the end's own.
private const val END_TICK_ROOM = 0.4
// Lap labels on a per-lap axis are at least this far apart.
private const val MIN_LAP_LABEL_SPACING_DP = 36f
// A per-lap line's dot, as the desktop's 8 px.
private const val LAP_DOT_RADIUS_DP = 3f
// Lap numbers sit just right of their lap's start, as on the desktop.
private const val LAP_LABEL_OFFSET_DP = 4f
private const val LAP_LABEL_GAP_DP = 6f
private val DISTANCE_STEPS = doubleArrayOf(100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0)
private const val TABLE_ROW_DP = 30f
// A table's column names over the newest values.
private const val TABLE_HEADER_DP = 46f
private const val TABLE_CELL_GAP_DP = 8f
// A table reads its rows again this often, as the desktop's bounded refresh.
private const val TABLE_REFRESH_MS = 100L

/** The charts' ids: the desktop's graph sections, which key their windows. */
private val POWER_CHART_IDS = listOf("powerSplit", "powerHarvest", "powerStore", "powerFuel")
private val INPUT_CHART_IDS = listOf("inputGear", "inputThrottleBrake", "inputSteering")
private val SPEED_CHART_IDS = listOf("overviewTelemetry")
private val TYRE_CHART_IDS = listOf("tyreSurface", "tyreInner", "tyreBrake", "tyreWear")
private val MISC_CHART_IDS = listOf("miscGForce", "miscRideHeight")
private val TREND_CHART_IDS = listOf("trendsLapTime", "trendsErsUsage", "trendsRecharge", "stintTyreRange", "trendsCombinedRange")

// Trends charts show the current stint or every lap, as on the desktop.
private val TREND_WINDOWS = listOf(GraphWindow.STINT, GraphWindow.ALL)

/** Which tab, the row family its charts draw, and what it asks the desktop for: live, a lap mode also needs the lap rows. */
private enum class GraphsTab(
    val title: String,
    val chartIds: List<String>,
    val page: PairedTelemetryPage,
    val lapPage: PairedTelemetryPage,
    /** What the tab's data table lists, as Settings describes it; null for a tab without one. */
    val tableContents: String? = null,
) {
    SPEED("Speed", SPEED_CHART_IDS, PairedTelemetryPage.GRAPHS_SPEED, PairedTelemetryPage.GRAPHS_SPEED_LAPS, "Speed, RPM, ERS"),
    INPUTS("Inputs", INPUT_CHART_IDS, PairedTelemetryPage.GRAPHS_INPUTS, PairedTelemetryPage.GRAPHS_INPUTS_LAPS, "Gear, Accelerator / Brake, Steering"),
    POWER("Power", POWER_CHART_IDS, PairedTelemetryPage.GRAPHS_POWER, PairedTelemetryPage.GRAPHS_POWER_LAPS, "Power, ERS Harvest, ERS Store, Fuel History"),
    MISC("Misc", MISC_CHART_IDS, PairedTelemetryPage.GRAPHS_MISC, PairedTelemetryPage.GRAPHS_MISC_LAPS, "G-Force, Ride Height"),
    TRENDS("Trends", TREND_CHART_IDS, PairedTelemetryPage.GRAPHS_TRENDS, PairedTelemetryPage.GRAPHS_TRENDS),
    ;

    /** Names the tab's table: in Settings, and as the id its window is kept under. */
    val tableId: String get() = "table$title"
}

/** A Charts tab that can show as a data table, for Settings. */
internal class DataTableTab(val id: String, val title: String, val contents: String)

internal val DATA_TABLE_TABS: List<DataTableTab> =
    GraphsTab.entries.mapNotNull { tab -> tab.tableContents?.let { DataTableTab(tab.tableId, tab.title, it) } }

@Composable
internal fun GraphsScreen(
    store: TelemetryStore,
    graphs: GraphsController,
    active: Boolean = true,
    /** Edit layout is on: each tab shows its charts as blocks to show or hide. */
    editing: Boolean = false,
    /** Called with the stream the visible tab needs. */
    onPage: (PairedTelemetryPage) -> Unit = {},
) {
    var saved by rememberSaveable { mutableIntStateOf(0) }
    val pager = rememberPagerState(initialPage = saved) { GraphsTab.entries.size }
    val scope = rememberCoroutineScope()
    val current = pager.currentPage
    /** The id of [tab]'s table when Settings shows it as one, else null; Edit layout lays out the tab's charts. */
    fun tableOf(tab: GraphsTab): String? = tab.tableId.takeIf { !editing && tab.tableContents != null && graphs.showsTable(it) }
    val lapMode = GraphsTab.entries[current].let { tab ->
        tableOf(tab)?.let { graphs.windowOf(it).isLap } ?: tab.chartIds.any { graphs.windowOf(it).isLap }
    }
    LaunchedEffect(current, active, lapMode) {
        saved = current
        val tab = GraphsTab.entries[current]
        if (active) onPage(if (lapMode) tab.lapPage else tab.page)
    }
    Column(Modifier.fillMaxSize()) {
        // Primary tabs continuing the app bar, as on Dashboard: spread across
        // the width when every name fits its share, scrolling when not.
        val tabs: @Composable () -> Unit = {
            GraphsTab.entries.forEachIndexed { index, tab ->
                Tab(
                    selected = current == index,
                    onClick = { scope.launch { pager.animateScrollToPage(index) } },
                    text = { Text(tab.title, maxLines = 1) },
                    selectedContentColor = MaterialTheme.colorScheme.primary,
                    unselectedContentColor = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
        val measurer = rememberTextMeasurer()
        val tabStyle = MaterialTheme.typography.titleSmall
        BoxWithConstraints(Modifier.fillMaxWidth()) {
            val widest = remember(tabStyle, measurer) {
                GraphsTab.entries.maxOf { measurer.measure(it.title, tabStyle).size.width }
            }
            val share = constraints.maxWidth / GraphsTab.entries.size
            val fits = widest + with(LocalDensity.current) { (TAB_PADDING_DP * 2).dp.roundToPx() } <= share
            if (fits) {
                PrimaryTabRow(
                    selectedTabIndex = current,
                    modifier = Modifier.staticLayer(),
                    containerColor = MaterialTheme.colorScheme.surfaceContainer,
                    divider = {},
                    tabs = tabs,
                )
            } else {
                PrimaryScrollableTabRow(
                    selectedTabIndex = current,
                    modifier = Modifier.staticLayer(),
                    containerColor = MaterialTheme.colorScheme.surfaceContainer,
                    edgePadding = 0.dp,
                    divider = {},
                    tabs = tabs,
                )
            }
        }
        HorizontalPager(pager, Modifier.fillMaxWidth().weight(1f), beyondViewportPageCount = 0) { page ->
          OpeningGate {
            when (GraphsTab.entries[page]) {
                GraphsTab.SPEED -> SpeedTab(store, graphs, active && current == page, tableOf(GraphsTab.SPEED), editing)
                GraphsTab.INPUTS -> InputsTab(store, graphs, active && current == page, tableOf(GraphsTab.INPUTS), editing)
                GraphsTab.POWER -> PowerTab(store, graphs, active && current == page, tableOf(GraphsTab.POWER), editing)
                GraphsTab.MISC -> MiscTab(store, graphs, active && current == page, tableOf(GraphsTab.MISC), editing)
                GraphsTab.TRENDS -> TrendsTab(store, graphs, active && current == page, editing)
            }
          }
        }
    }
}

// ── Power ───────────────────────────────────────────────────────────────────

/** The window's right edge and the inspected time, shared by every chart on a tab. */
@Stable
private class GraphClock {
    /** Session time at the right edge; NaN before any data. */
    var right by mutableDoubleStateOf(Double.NaN)

    /** Session time under the finger on a time chart, or null. */
    var inspect by mutableStateOf<Double?>(null)

    /** Lap distance under the finger on a lap chart, or null. */
    var inspectDistance by mutableStateOf<Double?>(null)

    fun follow(store: TelemetryStore, history: SampleHistory, nowNanos: Long) {
        // Held still while a finger reads the values.
        if (inspect != null || inspectDistance != null) return
        val cursor = store.latestPlaybackCursorTime()
        val last = history.lastTime
        val target = when {
            cursor.isFinite() -> cursor
            last.isFinite() -> last + ((nowNanos - history.lastAppendNanos) / 1e9).coerceIn(0.0, LIVE_LEAD_SECONDS)
            else -> Double.NaN
        }
        if (target != right && !(target.isNaN() && right.isNaN())) right = target
    }
}

/**
 * Every chart's header values on a tab, painted by one layer over the whole
 * tab: a new sample repaints that layer once, not one layer per chart. Each
 * chart's header keeps an empty slot where its values go. Main thread only.
 */
@Stable
private class ReadoutBoard {
    // [owner] is the header holding the slot: when a layout change moves a
    // chart, its new header registers before the old one leaves, and only the
    // owner may take the slot away.
    private class Slot(var owner: Any, var tokens: () -> List<HeaderToken>, var place: LayoutCoordinates? = null) {
        val hits = TokenHits()
    }

    private val slots = LinkedHashMap<String, Slot>()
    private var root: LayoutCoordinates? = null

    /** Bumped when a slot moves or comes and goes, so the board repaints where it now is. */
    var layout by mutableIntStateOf(0)
        private set

    fun register(id: String, owner: Any, tokens: () -> List<HeaderToken>) {
        val slot = slots[id]
        if (slot == null) {
            slots[id] = Slot(owner, tokens)
        } else {
            if (slot.owner !== owner) slot.place = null
            slot.owner = owner
            slot.tokens = tokens
        }
    }

    /** The series label of the token last painted at [x] across slot [id], or null. */
    fun keyAt(id: String, owner: Any, x: Float): String? = slots[id]?.takeIf { it.owner === owner }?.hits?.keyAt(x)

    fun unregister(id: String, owner: Any) {
        if (slots[id]?.owner !== owner) return
        slots.remove(id)
        layout++
    }

    fun place(id: String, owner: Any, coordinates: LayoutCoordinates) {
        val slot = slots[id]?.takeIf { it.owner === owner } ?: return
        slot.place = coordinates
        layout++
    }

    fun placeRoot(coordinates: LayoutCoordinates) {
        root = coordinates
        layout++
    }

    fun DrawScope.paint(paints: HeaderPaints, colors: HeaderColors) {
        layout
        val board = root?.takeIf { it.isAttached } ?: return
        for (slot in slots.values) {
            val place = slot.place?.takeIf { it.isAttached } ?: continue
            paintTokens(slot.tokens(), paints, colors, board.localBoundingBoxOf(place, clipBounds = false), slot.hits)
        }
    }
}

/**
 * The beat every chart on a tab draws its bitmap to, so their new bitmaps
 * go on screen in the same frame rather than four frames apart. A round's
 * results are shown together once its last render is done; a render that
 * runs past the next beat is shown on its own when it finishes. Main thread only.
 */
@Stable
private class RasterBeat {
    private val beats = MutableStateFlow(0L)
    private var round = 0L
    private var outstanding = 0
    private val pending = ArrayList<() -> Unit>()

    /** Waits for the beat after [after], and joins its round. */
    suspend fun next(after: Long): Long {
        val beat = beats.first { it > after }
        outstanding++
        return beat
    }

    /** A render of round [beat] finished: [show] puts its result on screen. */
    fun done(beat: Long, show: () -> Unit) {
        pending += show
        if (beat == round) {
            outstanding--
            if (outstanding > 0) return
        }
        flush()
    }

    suspend fun run() {
        while (true) {
            delay(RASTER_INTERVAL_MS)
            flush()
            outstanding = 0
            round++
            beats.value = round
        }
    }

    private fun flush() {
        if (pending.isEmpty()) return
        // One batch of state writes: the next frame draws them all.
        pending.forEach { it() }
        pending.clear()
    }
}

private class SeriesSpec(
    val label: String,
    val field: GraphField,
    val color: Color,
    val scale: Float = 1f,
    val style: LineStyle = LineStyle(),
)

/** A guide line across the plot at [value], as the desktop's reference lines. */
private class RefLine(val value: Double, val dashed: Boolean)

/** Another set of Y labels on the right of the plot, for a series on its own scale. */
private class RightAxis(val color: Color, val format: (Double) -> String)

private class ChartSpec(
    /** Names the chart on its tab. */
    val id: String,
    val family: GraphFamily,
    val title: String,
    val series: List<SeriesSpec>,
    /** The y range for the samples in view; [visibleMax] is NaN without any. */
    val range: (visibleMax: Double, fuelPeak: Float) -> Pair<Double, Double>,
    val tick: (Double) -> String,
    /** The y labels and grid lines for the range shown; null for five even steps of it. */
    val ticks: ((min: Double, max: Double) -> List<Double>)? = null,
    val refLines: List<RefLine> = emptyList(),
    /** Colour of the left Y labels, when they belong to one series. */
    val axisColor: Color? = null,
    /** Labels of the same ticks on the right, one column per axis. */
    val rightAxes: List<RightAxis> = emptyList(),
    /** The header's tokens for each series' value at the read point, NaN where unknown; a series' token is keyed by its label. */
    val readout: (values: FloatArray, shown: BooleanArray) -> List<HeaderToken>,
    /** The desktop's graph section whose window and reference lap this chart follows; charts split from one share it. */
    val windowId: String = id,
    /** Width of each right-hand label column. */
    val rightAxisDp: Float = RIGHT_AXIS_DP,
    /** The only windows on offer, the first by default, apart from the global window; null for all. */
    val windowChoices: List<GraphWindow>? = null,
    /** Per-lap lines over the samples, each on its own axis: the Trends combined chart. */
    val lapOverlay: LapOverlay? = null,
    /** Names an unnamed value's column in the tab's data table. */
    val column: String = title,
)

/** One per-lap line: a value of each lap, on overlay axis [axis]. */
private class OverlaySeries(val label: String, val color: Color, val axis: Int, val value: (TrendLap) -> Double?)

/** One overlay axis: its range for the laps shown, and how it labels a value. */
private class OverlayAxis(val color: Color?, val format: (Double) -> String, val range: (List<TrendLap>) -> Pair<Double, Double>)

/**
 * Per-lap lines drawn over a span chart's samples at each lap's end, as the
 * desktop's Trends combined chart: every line is drawn on the chart's 0-1
 * scale, and each axis labels the same quarter lines in its own units. Axis 0
 * is the left axis; the chart's own samples use the last.
 */
private class LapOverlay(
    val data: State<TrendData>,
    val series: List<OverlaySeries>,
    val axes: List<OverlayAxis>,
    val readout: (TrendLap) -> List<HeaderToken>,
)

// The desktop's Power colours, with its light-theme variants.
private fun seriesColor(dark: Long, light: Long, isDark: Boolean) = Color(if (isDark) dark else light)

private fun powerCharts(isDark: Boolean, hasMguh: Boolean, harvestLimit: Double): List<ChartSpec> {
    val ice = seriesColor(0xff5794f2, 0xff0b57d0, isDark)
    val mguk = seriesColor(0xfffade2a, 0xff765900, isDark)
    val harvestK = seriesColor(0xff37872d, 0xff0d6b2f, isDark)
    val harvestH = Color(0xffc4162a)
    val fuel = seriesColor(0xfff0a500, 0xffa04300, isDark)
    fun whole(value: Float) = if (value.isFinite()) "%.0f".format(Locale.US, value) else "—"
    return listOf(
        ChartSpec(
            id = POWER_CHART_IDS[0],
            family = GraphFamily.STATUS,
            title = "Power",
            series = listOf(
                SeriesSpec("ICE", GraphField.ICE_KW, ice),
                SeriesSpec("MGU-K", GraphField.MGUK_KW, mguk),
            ),
            range = { visibleMax, _ -> expand(0.0, 500.0, visibleMax) },
            tick = { "${it.roundToLong()}kW" },
            // The total of the lines shown, set a little apart.
            readout = { values, shown ->
                val total = (if (shown[0]) values[0].orZero() else 0f) + (if (shown[1]) values[1].orZero() else 0f)
                listOf(
                    HeaderToken(whole(values[0]), ice, "ICE", key = "ICE"),
                    HeaderToken(whole(values[1]), mguk, "MGU-K", key = "MGU-K"),
                    HeaderToken(whole(total), Color.Unspecified, unit = "kW", separated = true),
                )
            },
        ),
        ChartSpec(
            id = POWER_CHART_IDS[1],
            family = GraphFamily.STATUS,
            title = "ERS Harvest",
            column = "Harvest",
            series = listOfNotNull(
                SeriesSpec("MGU-K", GraphField.HARVEST_MGUK_J, harvestK, scale = 0.001f),
                SeriesSpec("MGU-H", GraphField.HARVEST_MGUH_J, harvestH, scale = 0.001f).takeIf { hasMguh },
            ),
            range = { visibleMax, _ -> expand(0.0, harvestLimit, visibleMax) },
            tick = { "${it.roundToLong()}kJ" },
            // Named only beside the MGU-H.
            readout = { values, _ ->
                if (values.size > 1) {
                    listOf(
                        HeaderToken(whole(values[0]), harvestK, "MGU-K", key = "MGU-K"),
                        HeaderToken(whole(values[1]), harvestH, "MGU-H", unit = "kJ", key = "MGU-H"),
                    )
                } else {
                    listOf(HeaderToken(whole(values[0]), harvestK, unit = "kJ"))
                }
            },
        ),
        ChartSpec(
            id = POWER_CHART_IDS[2],
            family = GraphFamily.STATUS,
            title = "ERS Store",
            column = "Store",
            series = listOf(SeriesSpec("ERS", GraphField.ERS_PCT, ice)),
            range = { _, _ -> 0.0 to 100.0 },
            tick = { "${it.roundToLong()}%" },
            // The store in MJ under the percentage.
            readout = { values, _ ->
                val pct = values[0]
                listOf(
                    HeaderToken(
                        if (pct.isFinite()) "%.1f%%".format(Locale.US, pct) else "—",
                        ice,
                        detail = if (pct.isFinite()) "%.2f / 4.00 MJ".format(Locale.US, pct / 100f * 4f) else null,
                    ),
                )
            },
        ),
        ChartSpec(
            id = POWER_CHART_IDS[3],
            family = GraphFamily.STATUS,
            title = "Fuel History",
            column = "Fuel",
            series = listOf(SeriesSpec("Fuel", GraphField.FUEL_KG, fuel)),
            // The starting load plus a kilogram, as on the desktop.
            range = { visibleMax, fuelPeak ->
                val peak = fuelPeak.toDouble()
                0.0 to max(1.0, (if (peak.isFinite()) peak else visibleMax.takeIf { it.isFinite() } ?: 0.0) + 1.0)
            },
            tick = { "%.1fkg".format(Locale.US, it) },
            readout = { values, _ ->
                val kg = values[0]
                listOf(HeaderToken(if (kg.isFinite()) "%.2f".format(Locale.US, kg) else "—", fuel, unit = "kg"))
            },
        ),
    )
}

// ── Inputs ──────────────────────────────────────────────────────────────────

private val PEDAL_TICKS = listOf(-1.0, -0.5, 0.0, 0.5, 1.0)

/** The desktop's Inputs charts, in its default layout: Gear, Accelerator / Brake together, Steering. */
private fun inputCharts(isDark: Boolean): List<ChartSpec> {
    val gear = seriesColor(0xff5794f2, 0xff0b57d0, isDark)
    val accelerator = seriesColor(0xff37872d, 0xff0d6b2f, isDark)
    val brake = Color(0xffc4162a)
    val steering = seriesColor(0xffbf5fff, 0xff7c3ba6, isDark)
    fun percent(value: Float) = if (value.isFinite()) "${Math.round(abs(value) * 100)}%" else "—"
    return listOf(
        ChartSpec(
            id = INPUT_CHART_IDS[0],
            family = GraphFamily.TELEMETRY,
            title = "Gear",
            // Held until the next sample, filled from below first gear.
            series = listOf(SeriesSpec("Gear", GraphField.GEAR, gear, style = LineStyle(step = 1f, widthDp = 2f, fillBaseline = 0.5))),
            range = { _, _ -> 0.5 to 8.5 },
            tick = { it.roundToLong().toString() },
            ticks = { _, _ -> listOf(2.0, 4.0, 6.0, 8.0) },
            readout = { values, _ ->
                listOf(HeaderToken(if (values[0].isFinite()) Math.round(values[0]).toString() else "—", gear))
            },
        ),
        ChartSpec(
            id = INPUT_CHART_IDS[1],
            family = GraphFamily.TELEMETRY,
            title = "Accelerator / Brake",
            // The accelerator up from the centre line and the brake down from it.
            series = listOf(
                SeriesSpec("Accelerator", GraphField.THROTTLE, accelerator, style = LineStyle(step = 0f, fillBaseline = 0.0)),
                SeriesSpec("Brake", GraphField.BRAKE, brake, scale = -1f, style = LineStyle(step = 0f, fillBaseline = 0.0)),
            ),
            range = { _, _ -> -1.0 to 1.0 },
            tick = { "${Math.round(abs(it) * 100)}%" },
            ticks = { _, _ -> PEDAL_TICKS },
            refLines = listOf(RefLine(0.0, dashed = false)),
            readout = { values, _ ->
                listOf(
                    HeaderToken(percent(values[0]), accelerator, "ACCEL", key = "Accelerator"),
                    HeaderToken(percent(values[1]), brake, "BRAKE", key = "Brake"),
                )
            },
        ),
        ChartSpec(
            id = INPUT_CHART_IDS[2],
            family = GraphFamily.TELEMETRY,
            title = "Steering",
            series = listOf(SeriesSpec("Steering", GraphField.STEERING, steering)),
            range = { _, _ -> -1.0 to 1.0 },
            tick = ::formatSteeringAxis,
            ticks = { _, _ -> PEDAL_TICKS },
            refLines = listOf(RefLine(0.0, dashed = false)),
            readout = { values, _ -> listOf(HeaderToken(formatSteering(values[0]), steering)) },
        ),
    )
}

// ── Speed ───────────────────────────────────────────────────────────────────

// The desktop draws all three on one 0-1 scale, each labelled on its own axis.
private const val SPEED_MAX = 380f
private val QUARTER_TICKS = listOf(0.0, 0.25, 0.5, 0.75, 1.0)

/** The desktop's Speed + RPM + ERS chart: one plot, speed labelled left, RPM and ERS right. */
private fun speedCharts(isDark: Boolean, rpmMax: Float): List<ChartSpec> {
    val speed = seriesColor(0xff37872d, 0xff0d6b2f, isDark)
    val rpm = Color(0xffc4162a)
    val ers = seriesColor(0xfffade2a, 0xff765900, isDark)
    fun whole(value: Float) = if (value.isFinite()) "%,d".format(Locale.US, Math.round(value)) else "—"
    return listOf(
        ChartSpec(
            id = SPEED_CHART_IDS[0],
            family = GraphFamily.DRIVE,
            title = "Speed + RPM + ERS",
            series = listOf(
                SeriesSpec("Speed", GraphField.SPEED, speed, scale = 1f / SPEED_MAX),
                SeriesSpec("RPM", GraphField.RPM, rpm, scale = 1f / rpmMax),
                SeriesSpec("ERS", GraphField.DRIVE_ERS_PCT, ers, scale = 0.01f),
            ),
            range = { _, _ -> 0.0 to 1.0 },
            tick = { Math.round(it * SPEED_MAX).toString() },
            ticks = { _, _ -> QUARTER_TICKS },
            axisColor = speed,
            rightAxes = listOf(
                RightAxis(rpm) { if (it == 0.0) "0" else "${Math.round(it * rpmMax / 1000)}k" },
                RightAxis(ers) { "${Math.round(it * 100)}%" },
            ),
            readout = { values, _ ->
                listOf(
                    HeaderToken(whole(values[0] * SPEED_MAX), speed, "SPEED", unit = "kph", key = "Speed"),
                    HeaderToken(whole(values[1] * rpmMax), rpm, "RPM", key = "RPM"),
                    HeaderToken("${whole(values[2] * 100)}%", ers, "ERS", key = "ERS"),
                )
            },
        ),
    )
}

/**
 * Speed, RPM and ERS as three charts, each on its own axis, for a portrait
 * screen too narrow for three sets of labels. They share the combined
 * chart's window, so turning the phone keeps it.
 */
private fun separateSpeedCharts(isDark: Boolean, rpmMax: Float): List<ChartSpec> {
    val speed = seriesColor(0xff37872d, 0xff0d6b2f, isDark)
    val rpm = Color(0xffc4162a)
    val ers = seriesColor(0xfffade2a, 0xff765900, isDark)
    fun whole(value: Float) = if (value.isFinite()) "%,d".format(Locale.US, Math.round(value)) else "—"
    fun quarters(max: Double): (Double, Double) -> List<Double> = { _, _ -> QUARTER_TICKS.map { it * max } }
    return listOf(
        ChartSpec(
            id = "overviewSpeed",
            windowId = SPEED_CHART_IDS[0],
            family = GraphFamily.DRIVE,
            title = "Speed",
            series = listOf(SeriesSpec("Speed", GraphField.SPEED, speed)),
            range = { _, _ -> 0.0 to SPEED_MAX.toDouble() },
            tick = { Math.round(it).toString() },
            ticks = quarters(SPEED_MAX.toDouble()),
            readout = { values, _ -> listOf(HeaderToken(whole(values[0]), speed, unit = "kph")) },
        ),
        ChartSpec(
            id = "overviewRpm",
            windowId = SPEED_CHART_IDS[0],
            family = GraphFamily.DRIVE,
            title = "RPM",
            series = listOf(SeriesSpec("RPM", GraphField.RPM, rpm)),
            range = { _, _ -> 0.0 to rpmMax.toDouble() },
            tick = { if (it == 0.0) "0" else "${Math.round(it / 1000)}k" },
            ticks = quarters(rpmMax.toDouble()),
            readout = { values, _ -> listOf(HeaderToken(whole(values[0]), rpm, unit = "rpm")) },
        ),
        ChartSpec(
            id = "overviewErs",
            windowId = SPEED_CHART_IDS[0],
            family = GraphFamily.DRIVE,
            title = "ERS",
            series = listOf(SeriesSpec("ERS", GraphField.DRIVE_ERS_PCT, ers)),
            range = { _, _ -> 0.0 to 100.0 },
            tick = { "${Math.round(it)}%" },
            ticks = quarters(100.0),
            readout = { values, _ -> listOf(HeaderToken("${whole(values[0])}%", ers)) },
        ),
    )
}

@Composable
private fun SpeedTab(store: TelemetryStore, graphs: GraphsController, active: Boolean, tableId: String?, editing: Boolean) {
    val isDark = MaterialTheme.colorScheme.surface.luminance() < 0.5f
    // 16k, or 20k/24k once the session's player car went past the one below (desktop's protocol_status);
    // with a second file open, the higher of A's and B's, so B's lap under A's shares the scale.
    val rpmMax by remember(store, graphs) {
        derivedStateOf(structuralEqualityPolicy()) {
            maxOf(store.cold.rpmAxisMax, if (graphs.secondaryOpen) graphs.secondaryRpmAxisMax else 0).toFloat()
        }
    }
    if (tableId != null) {
        // The combined chart names each of its values, which the table's columns need.
        TableTab(store, graphs, active, remember(isDark, rpmMax) { speedCharts(isDark, rpmMax) }, tableId)
        return
    }
    val landscape = LocalConfiguration.current.orientation == Configuration.ORIENTATION_LANDSCAPE
    // Landscape has the width for the desktop's combined chart; portrait gives each its own.
    val charts = remember(isDark, landscape, rpmMax) { if (landscape) speedCharts(isDark, rpmMax) else separateSpeedCharts(isDark, rpmMax) }
    ChartsTab(store, graphs, active, charts, landscapeRows = listOf(listOf(0)), editing = editing)
}

// ── Tyres ───────────────────────────────────────────────────────────────────

/** The desktop's corner colours; light mode darkens three for contrast. */
private class CornerColors(isDark: Boolean) {
    val fl = Color(0xffe10600)
    val fr = seriesColor(0xff4488ff, 0xff0b57d0, isDark)
    val rl = seriesColor(0xff37872d, 0xff137333, isDark)
    val rr = seriesColor(0xffffd700, 0xff765900, isDark)
}

/** The desktop's nice ticks for a tyre axis, always including both ends. */
private fun tyreTicks(min: Double, max: Double): List<Double> {
    val ticks = niceTicks(min, max, 6).toMutableList()
    // A round tick closer to an end than this share of a step makes way for it.
    val step = if (ticks.size >= 2) ticks[1] - ticks[0] else max - min
    if (ticks.size > 1 && ticks.first() != min && ticks.first() - min < step * END_TICK_ROOM) ticks.removeAt(0)
    if (ticks.isEmpty() || ticks.first() != min) ticks.add(0, min)
    if (ticks.size > 1 && ticks.last() != max && max - ticks.last() < step * END_TICK_ROOM) ticks.removeAt(ticks.lastIndex)
    if (ticks.last() != max) ticks.add(max)
    return ticks
}

/** As [tyreTicks], with a tick halfway through each of the first two steps, as the desktop's temperatures. */
private fun temperatureTicks(min: Double, max: Double): List<Double> {
    val ticks = tyreTicks(min, max)
    if (ticks.size < 3) return ticks
    return listOf(ticks[0], (ticks[0] + ticks[1]) / 2, ticks[1], (ticks[1] + ticks[2]) / 2) + ticks.drop(2)
}

/** Round tick values within [min]..[max], as the desktop's nice-number ticks. */
private fun niceTicks(min: Double, max: Double, count: Int): List<Double> {
    if (!min.isFinite() || !max.isFinite()) return emptyList()
    if (min == max) return listOf(min)
    fun niceNumber(range: Double, round: Boolean): Double {
        val exponent = floor(log10(range))
        val fraction = range / 10.0.pow(exponent)
        val nice = if (round) {
            when { fraction < 1.5 -> 1.0; fraction < 3 -> 2.0; fraction < 7 -> 5.0; else -> 10.0 }
        } else {
            when { fraction <= 1 -> 1.0; fraction <= 2 -> 2.0; fraction <= 5 -> 5.0; else -> 10.0 }
        }
        return nice * 10.0.pow(exponent)
    }
    val step = niceNumber(niceNumber(max - min, false) / maxOf(1, count - 1), true)
    val ticks = ArrayList<Double>()
    var value = ceil(min / step) * step
    val last = floor(max / step) * step
    while (value <= last + step * 0.5 && ticks.size < 100) {
        ticks += Math.round(value * 1e6) / 1e6
        value += step
    }
    return ticks
}

/** A tick value as the desktop's tyre axes print it: whole numbers bare, else to a tenth. */
private fun tyreTickText(value: Double, unit: String): String =
    if (value == floor(value)) "${value.toLong()}$unit" else "%.1f%s".format(Locale.US, value, unit)

/** The desktop's Tyres graphs: surface, inner and brake temperatures and wear, one line per corner. */
private fun tyreCharts(isDark: Boolean): List<ChartSpec> {
    val corners = CornerColors(isDark)
    fun cornerSeries(fl: GraphField, fr: GraphField, rl: GraphField, rr: GraphField) = listOf(
        SeriesSpec("FL", fl, corners.fl, style = LineStyle(widthDp = 2f)),
        SeriesSpec("FR", fr, corners.fr, style = LineStyle(widthDp = 2f)),
        SeriesSpec("RL", rl, corners.rl, style = LineStyle(widthDp = 2f)),
        SeriesSpec("RR", rr, corners.rr, style = LineStyle(widthDp = 2f)),
    )
    val colors = listOf(corners.fl, corners.fr, corners.rl, corners.rr)
    val names = listOf("FL", "FR", "RL", "RR")
    // Each corner named under its value, so the numbers read without the colours.
    fun cornerReadout(unit: String): (FloatArray, BooleanArray) -> List<HeaderToken> = { values, _ ->
        List(values.size) { corner ->
            HeaderToken(
                if (values[corner].isFinite()) Math.round(values[corner]).toString() else "—",
                colors[corner],
                names[corner],
                unit = unit.takeIf { corner == values.lastIndex },
                key = names[corner],
            )
        }
    }
    return listOf(
        ChartSpec(
            id = TYRE_CHART_IDS[0],
            family = GraphFamily.TYRE_TEMPS,
            title = "Surface Temp",
            series = cornerSeries(GraphField.SURFACE_FL, GraphField.SURFACE_FR, GraphField.SURFACE_RL, GraphField.SURFACE_RR),
            range = { visibleMax, _ -> expand(0.0, 125.0, visibleMax) },
            tick = { tyreTickText(it, "°C") },
            ticks = ::temperatureTicks,
            readout = cornerReadout("°C"),
        ),
        ChartSpec(
            id = TYRE_CHART_IDS[1],
            family = GraphFamily.TYRE_TEMPS,
            title = "Inner Temp",
            series = cornerSeries(GraphField.INNER_FL, GraphField.INNER_FR, GraphField.INNER_RL, GraphField.INNER_RR),
            range = { visibleMax, _ -> expand(0.0, 125.0, visibleMax) },
            tick = { tyreTickText(it, "°C") },
            ticks = ::temperatureTicks,
            readout = cornerReadout("°C"),
        ),
        ChartSpec(
            id = TYRE_CHART_IDS[2],
            family = GraphFamily.TYRE_TEMPS,
            title = "Brake Temp",
            series = cornerSeries(GraphField.BRAKE_TEMP_FL, GraphField.BRAKE_TEMP_FR, GraphField.BRAKE_TEMP_RL, GraphField.BRAKE_TEMP_RR),
            range = { visibleMax, _ -> expand(0.0, 1250.0, visibleMax) },
            tick = { tyreTickText(it, "°C") },
            ticks = ::temperatureTicks,
            readout = cornerReadout("°C"),
        ),
        ChartSpec(
            id = TYRE_CHART_IDS[3],
            family = GraphFamily.TYRE_WEAR,
            title = "Tyre Wear",
            series = cornerSeries(GraphField.WEAR_FL, GraphField.WEAR_FR, GraphField.WEAR_RL, GraphField.WEAR_RR),
            range = { _, _ -> 0.0 to 100.0 },
            tick = { tyreTickText(it, "%") },
            ticks = ::tyreTicks,
            readout = cornerReadout("%"),
        ),
    )
}

/**
 * The Tyres page's Charts tab: the desktop's Tyres graphs. It asks the
 * desktop for their stream, with the lap rows while any chart shows laps.
 */
@Composable
internal fun TyreChartsTab(
    store: TelemetryStore,
    graphs: GraphsController,
    active: Boolean,
    onPage: (PairedTelemetryPage) -> Unit,
    editing: Boolean = false,
) {
    val lapMode = TYRE_CHART_IDS.any { graphs.windowOf(it).isLap }
    LaunchedEffect(active, lapMode) {
        if (active) onPage(if (lapMode) PairedTelemetryPage.GRAPHS_TYRES_LAPS else PairedTelemetryPage.GRAPHS_TYRES)
    }
    val isDark = MaterialTheme.colorScheme.surface.luminance() < 0.5f
    val charts = remember(isDark) { tyreCharts(isDark) }
    ChartsTab(store, graphs, active, charts, landscapeRows = listOf(listOf(0, 1), listOf(2, 3)), editing = editing)
}

// ── Misc ────────────────────────────────────────────────────────────────────

// Ride height starts at 0-50 mm and grows with this much room above the highest.
private const val RIDE_HEIGHT_INITIAL_MM = 50.0
private const val RIDE_HEIGHT_PAD_MM = 5.0

/** The desktop's Misc charts in their combined layout: G-Force and Ride Height. */
private fun miscCharts(isDark: Boolean): List<ChartSpec> {
    val lateral = seriesColor(0xfff0a500, 0xffa04300, isDark)
    val longitudinal = seriesColor(0xff5794f2, 0xff0b57d0, isDark)
    val front = seriesColor(0xff73bf69, 0xff0d6b2f, isDark)
    val rear = seriesColor(0xffb877db, 0xff7c3ba6, isDark)
    fun fixed(value: Float, digits: Int) = if (value.isFinite()) "%.${digits}f".format(Locale.US, value) else "—"
    return listOf(
        ChartSpec(
            id = MISC_CHART_IDS[0],
            family = GraphFamily.G_FORCE,
            title = "G-Force",
            series = listOf(
                SeriesSpec("Lateral", GraphField.G_LAT, lateral),
                SeriesSpec("Longitudinal", GraphField.G_LONG, longitudinal),
            ),
            range = { _, _ -> -6.0 to 6.0 },
            tick = { "${Math.round(it)}g" },
            ticks = { _, _ -> listOf(-6.0, -4.0, -2.0, 0.0, 2.0, 4.0, 6.0) },
            refLines = listOf(RefLine(0.0, dashed = false), RefLine(4.0, dashed = true), RefLine(-4.0, dashed = true)),
            readout = { values, _ ->
                listOf(
                    HeaderToken(fixed(values[0], 2), lateral, "LAT", key = "Lateral"),
                    HeaderToken(fixed(values[1], 2), longitudinal, "LONG", unit = "g", key = "Longitudinal"),
                )
            },
        ),
        ChartSpec(
            id = MISC_CHART_IDS[1],
            family = GraphFamily.RIDE_HEIGHT,
            title = "Ride Height",
            series = listOf(
                SeriesSpec("Front", GraphField.FRONT_HEIGHT, front),
                SeriesSpec("Rear", GraphField.REAR_HEIGHT, rear),
            ),
            range = { visibleMax, _ ->
                0.0 to if (visibleMax.isFinite()) max(RIDE_HEIGHT_INITIAL_MM, ceil(visibleMax + RIDE_HEIGHT_PAD_MM)) else RIDE_HEIGHT_INITIAL_MM
            },
            tick = { tyreTickText(it, "mm") },
            ticks = ::tyreTicks,
            readout = { values, _ ->
                listOf(
                    HeaderToken(fixed(values[0], 1), front, "FRONT", key = "Front"),
                    HeaderToken(fixed(values[1], 1), rear, "REAR", unit = "mm", key = "Rear"),
                )
            },
        ),
    )
}

@Composable
private fun MiscTab(store: TelemetryStore, graphs: GraphsController, active: Boolean, tableId: String?, editing: Boolean) {
    val isDark = MaterialTheme.colorScheme.surface.luminance() < 0.5f
    val charts = remember(isDark) { miscCharts(isDark) }
    if (tableId != null) TableTab(store, graphs, active, charts, tableId) else ChartsTab(store, graphs, active, charts, landscapeRows = listOf(listOf(0), listOf(1)), editing = editing)
}

// ── Trends ──────────────────────────────────────────────────────────────────

/** The desktop's Trends colours, kept apart from each other and the tyre corners. */
private class TrendColors(isDark: Boolean) {
    val lapTime = Color(if (isDark) 0xffb0e0ff else 0xff004d61)
    val used = Color(if (isDark) 0xffff9830 else 0xff4a148c)
    val recharged = Color(if (isDark) 0xffff6ec7 else 0xff880e4f)
}

/** Lap time on an axis: m:ss.s. */
private fun lapAxisText(seconds: Double): String {
    val tenths = Math.round(seconds * 10)
    return String.format(Locale.US, "%d:%04.1f", tenths / 600, (tenths % 600) / 10.0)
}

private fun lapTimeText(lap: TrendLap): String = formatLapTimeMs(lap.lapTimeMs) ?: "—"

/** How a lap reads under its value in a header: its number, and whether it was the fastest or invalid. */
private fun lapLabel(lap: TrendLap, data: TrendData): String =
    "L${lap.lap}" + when {
        lap.valid == false -> " · INVALID"
        lap.lap == data.fastestLap -> " · FASTEST"
        else -> ""
    }

/** The highest of [value] over [laps], or NaN. */
private fun highest(laps: List<TrendLap>, value: (TrendLap) -> Double?): Double =
    laps.mapNotNull { value(it)?.takeIf(Double::isFinite) }.maxOrNull() ?: Double.NaN

/** One portrait Trends chart: one value of each lap, on a lap-number axis. */
private class LapTrendSpec(
    /** The desktop's setting for this chart's range, which keys it. */
    val id: String,
    val title: String,
    val series: OverlaySeries,
    val range: (List<TrendLap>) -> Pair<Double, Double>,
    val tick: (Double) -> String,
    val valueText: (TrendLap) -> String,
)

private fun lapTrendSpecs(colors: TrendColors): List<LapTrendSpec> {
    fun energy(value: Double?) = value?.let { "%.2f MJ".format(Locale.US, it) } ?: "—"
    // From 0 MJ to half a megajoule above the highest lap, as on the desktop.
    fun energyRange(value: (TrendLap) -> Double?): (List<TrendLap>) -> Pair<Double, Double> = { laps ->
        val high = highest(laps, value)
        0.0 to (if (high.isFinite()) maxOf(high, 0.0) else 0.0) + 0.5
    }
    return listOf(
        LapTrendSpec(
            id = TREND_CHART_IDS[0],
            title = "Lap Times",
            series = OverlaySeries("Lap time", colors.lapTime, 0) { lap -> lap.lapTimeMs.takeIf { it > 0 }?.div(1000.0) },
            // A tenth of the spread either side, as on the desktop.
            range = { laps ->
                val times = laps.mapNotNull { it.lapTimeMs.takeIf { ms -> ms > 0 }?.div(1000.0) }
                if (times.isEmpty()) 0.0 to 1.0 else {
                    val low = times.min()
                    val high = times.max()
                    val pad = if (high > low) (high - low) * 0.1 else 1.0
                    low - pad to high + pad
                }
            },
            tick = ::lapAxisText,
            valueText = ::lapTimeText,
        ),
        LapTrendSpec(
            id = TREND_CHART_IDS[1],
            title = "ERS Usage",
            series = OverlaySeries("Used", colors.used, 0) { it.deployedMj },
            range = energyRange { it.deployedMj },
            tick = { "%.1f MJ".format(Locale.US, it) },
            valueText = { energy(it.deployedMj) },
        ),
        LapTrendSpec(
            id = TREND_CHART_IDS[2],
            title = "Recharge",
            series = OverlaySeries("Recharged", colors.recharged, 0) { it.harvestedMj },
            range = energyRange { it.harvestedMj },
            tick = { "%.1f MJ".format(Locale.US, it) },
            valueText = { energy(it.harvestedMj) },
        ),
    )
}

/** The Tyres page's wear chart over the stint or every lap, as the Trends page shows it. */
private fun trendTyreWearSpec(isDark: Boolean, id: String, overlay: LapOverlay?): ChartSpec {
    val wear = tyreCharts(isDark)[3]
    return if (overlay == null) {
        ChartSpec(
            id = id, family = wear.family, title = wear.title, series = wear.series, range = wear.range,
            tick = wear.tick, ticks = wear.ticks, readout = wear.readout, windowChoices = TREND_WINDOWS,
        )
    } else {
        // Combined: the wear on the chart's 0-1 scale, labelled by the overlay's tyre axis.
        ChartSpec(
            id = id,
            family = wear.family,
            title = "Lap Times · ERS · Tyre Wear",
            series = wear.series.map { SeriesSpec(it.label, it.field, it.color, scale = 0.01f, style = it.style) },
            range = { _, _ -> 0.0 to 1.0 },
            tick = { "" },
            ticks = { _, _ -> QUARTER_TICKS },
            // Room for "10.04 MJ", as the desktop's wider extra axes.
            rightAxisDp = 56f,
            // The wear after the lap's figures, set apart by a hairline.
            readout = { values, shown ->
                wear.readout(FloatArray(values.size) { values[it] * 100f }, shown)
                    .mapIndexed { index, token -> if (index == 0) token.copy(separated = true) else token }
            },
            windowChoices = TREND_WINDOWS,
            lapOverlay = overlay,
        )
    }
}

/** The combined chart's per-lap lines and its three axes: lap time, MJ and tyre %. */
private fun trendOverlay(data: State<TrendData>, colors: TrendColors): LapOverlay {
    val energyAxis = OverlayAxis(null, { "%.2f MJ".format(Locale.US, it).replace(Regex("\\.?0+ MJ$"), " MJ") }) { laps ->
        val high = maxOf(highest(laps) { it.deployedMj }, highest(laps) { it.harvestedMj })
        0.0 to (if (high.isFinite()) high else 0.5) + 0.5
    }
    return LapOverlay(
        data = data,
        series = listOf(
            OverlaySeries("Used", colors.used, 1) { it.deployedMj },
            OverlaySeries("Recharged", colors.recharged, 1) { it.harvestedMj },
            OverlaySeries("Lap time", colors.lapTime, 0) { lap -> lap.lapTimeMs.takeIf { it > 0 }?.div(1000.0) },
        ),
        axes = listOf(
            // Lap time from 0:00.0 to 3 s above the slowest lap, as on the desktop.
            OverlayAxis(colors.lapTime, ::lapAxisText) { laps ->
                val high = highest(laps) { lap -> lap.lapTimeMs.takeIf { it > 0 }?.div(1000.0) }
                0.0 to if (high.isFinite()) high + 3 else 1.0
            },
            energyAxis,
            OverlayAxis(null, { "${Math.round(it)}%" }) { 0.0 to 100.0 },
        ),
        readout = { lap ->
            val used = lap.deployedMj?.let { "%.2f".format(Locale.US, it) } ?: "—"
            val recharged = lap.harvestedMj?.let { "%.2f".format(Locale.US, it) } ?: "—"
            listOf(
                HeaderToken(lapTimeText(lap), colors.lapTime, lapLabel(lap, data.value), key = "Lap time"),
                HeaderToken(used, colors.used, "USED", key = "Used"),
                HeaderToken(recharged, colors.recharged, "RECHARGED", unit = "MJ", key = "Recharged"),
            )
        },
    )
}

@Composable
private fun TrendsTab(store: TelemetryStore, graphs: GraphsController, active: Boolean, editing: Boolean) {
    val isDark = MaterialTheme.colorScheme.surface.luminance() < 0.5f
    val landscape = LocalConfiguration.current.orientation == Configuration.ORIENTATION_LANDSCAPE
    val colors = remember(isDark) { TrendColors(isDark) }
    // Changes only when a lap completes or its figures do.
    val data = remember(graphs) { derivedStateOf(structuralEqualityPolicy()) { graphs.trendData() } }
    // Trends 4: file B's laps, drawn faded beneath A's.
    val dataB = remember(graphs) { derivedStateOf(structuralEqualityPolicy()) { graphs.secondaryTrendData() } }
    // Landscape has the width for the desktop's combined chart; portrait gives each its own.
    val charts = remember(isDark, landscape, colors) {
        if (landscape) listOf(trendTyreWearSpec(isDark, TREND_CHART_IDS[4], trendOverlay(data, colors)))
        else listOf(trendTyreWearSpec(isDark, TREND_CHART_IDS[3], null))
    }
    val lapSpecs = remember(colors) { lapTrendSpecs(colors) }
    var rangePicker by remember { mutableStateOf<LapTrendSpec?>(null) }
    ChartsTab(
        store, graphs, active, charts,
        landscapeRows = listOf(listOf(0)),
        editing = editing,
        portraitSections = lapSpecs.map { LayoutSection(it.id, it.title) },
        portrait = { chart, board ->
            val divider = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.5f)
            @Composable
            fun Trend(spec: LapTrendSpec, modifier: Modifier) =
                LapTrendChart(spec, data, windowFor(graphs, spec.id, TREND_WINDOWS), board, { rangePicker = spec }, modifier, dataB)
            // Four charts stacked, each the full width, less those Edit layout hides.
            val shownSpecs = lapSpecs.filter { graphs.showsChart(it.id) }
            val wearShown = graphs.showsChart(charts[0].id)
            Column(Modifier.fillMaxSize()) {
                shownSpecs.forEachIndexed { index, spec ->
                    Trend(spec, Modifier.fillMaxWidth().weight(1f))
                    if (wearShown || index < shownSpecs.lastIndex) HorizontalDivider(color = divider)
                }
                if (wearShown) chart(0, true, Modifier.fillMaxWidth().weight(1f))
            }
        },
    )
    rangePicker?.let { spec ->
        GraphWindowSheet(
            title = "${spec.title} range",
            selected = windowFor(graphs, spec.id, TREND_WINDOWS),
            options = TREND_WINDOWS,
            onSelect = { window ->
                graphs.pinChartWindow(spec.id, window)
                rangePicker = null
            },
            onDismiss = { rangePicker = null },
        )
    }
}

/**
 * One value of each lap, joined, with a dot on each, against lap numbers:
 * the desktop's per-lap trend charts. A few dozen points, drawn directly.
 * Press and drag to read a lap.
 */
@Composable
private fun LapTrendChart(
    spec: LapTrendSpec,
    data: State<TrendData>,
    window: GraphWindow,
    board: ReadoutBoard,
    onRange: () -> Unit,
    modifier: Modifier,
    dataB: State<TrendData?>? = null,
) {
    val colors = MaterialTheme.colorScheme
    val dim = colors.onSurfaceVariant
    val density = LocalDensity.current
    val labelPx = with(density) { MaterialTheme.typography.labelSmall.fontSize.toPx() }
    val labelPaint = remember(labelPx) { textPaint(labelPx, FontWeight.Normal.weight) }
    val emptyPx = with(density) { MaterialTheme.typography.bodyMedium.fontSize.toPx() }
    val emptyPaint = remember(emptyPx) { textPaint(emptyPx, FontWeight.Normal.weight) }
    val yGutter = LocalYGutter.current
    val style = PlotStyle(colors.outlineVariant.copy(alpha = 0.35f), dim, colors.outline, colors.inverseSurface, colors.inverseOnSurface, labelPaint, emptyPaint, yGutter)
    var inspectLap by remember { mutableStateOf<Int?>(null) }
    val laps = remember(window) { derivedStateOf(structuralEqualityPolicy()) { data.value.lapsFor(window) } }
    // B's laps over the laps A shows, so both share one lap axis.
    val lapsB = remember(window, dataB) {
        derivedStateOf(structuralEqualityPolicy()) {
            val shown = laps.value
            val b = dataB?.value
            if (b == null || shown.isEmpty()) emptyList()
            else b.laps.filter { it.lap in shown.first().lap..shown.last().lap }
        }
    }
    NeedYGutter(spec.id, labelPaint) {
        val shown = laps.value
        if (shown.isEmpty()) emptyList() else spec.range(shown).let { (min, max) -> trendTicks(min, max).map(spec.tick) }
    }

    Column(modifier.padding(top = 4.dp, bottom = 2.dp)) {
        ChartHeader(
            title = spec.title,
            pill = { narrow -> windowPillText(window, narrow) },
            emphasised = false,
            pillDescription = "Laps shown",
            onPill = onRange,
            board = board,
            id = spec.id,
            modifier = Modifier.padding(horizontal = HEADER_INSET_DP.dp),
            tokens = {
                val shown = laps.value
                val lap = inspectLap?.let { number -> shown.firstOrNull { it.lap == number } } ?: shown.lastOrNull()
                val other = lap?.let { a -> lapsB.value.firstOrNull { it.lap == a.lap } }
                if (lap == null) {
                    emptyList()
                } else {
                    listOf(
                        HeaderToken(
                            spec.valueText(lap), spec.series.color, lapLabel(lap, data.value),
                            detail = other?.let { "vs ${spec.valueText(it)}" },
                            detailColor = spec.series.color.copy(alpha = COMPARISON_ALPHA),
                        ),
                    )
                }
            },
        )
        Box(
            Modifier
                .fillMaxWidth()
                .weight(1f)
                .padding(start = PLOT_START_INSET_DP.dp, end = HEADER_INSET_DP.dp)
                .pointerInput(spec.id) {
                    awaitEachGesture {
                        val down = awaitFirstDown(requireUnconsumed = false)
                        fun inspectAt(px: Float) {
                            val gutter = yGutter.px
                            val shown = laps.value
                            if (shown.isEmpty()) return
                            val first = shown.first().lap - 0.5
                            val span = shown.last().lap + 0.5 - first
                            val fraction = ((px - gutter) / (size.width - gutter).coerceAtLeast(1f)).coerceIn(0f, 1f)
                            val target = first + fraction * span
                            inspectLap = shown.minByOrNull { kotlin.math.abs(it.lap - target) }?.lap
                        }
                        inspectAt(down.position.x)
                        try {
                            while (true) {
                                val event = awaitPointerEvent()
                                val change = event.changes.firstOrNull { it.id == down.id } ?: break
                                if (!change.pressed) break
                                inspectAt(change.position.x)
                                change.consume()
                            }
                        } finally {
                            inspectLap = null
                        }
                    }
                },
        ) {
            Spacer(Modifier.fillMaxSize().staticLayer().drawBehind { drawLapTrend(spec, laps.value, null, style, PlotLayer.AXES, lapsB.value) })
            Spacer(Modifier.fillMaxSize().graphicsLayer().drawBehind { drawLapTrend(spec, laps.value, null, style, PlotLayer.LINES, lapsB.value) })
            Spacer(Modifier.fillMaxSize().graphicsLayer().drawBehind {
                val lap = inspectLap ?: return@drawBehind
                drawLapTrend(spec, laps.value, lap, style, PlotLayer.OVERLAY)
            })
        }
    }
}

/** A per-lap trend chart's [layer]: axes and lap labels, the joined values, or the lap being read. */
private fun DrawScope.drawLapTrend(
    spec: LapTrendSpec,
    laps: List<TrendLap>,
    inspectLap: Int?,
    style: PlotStyle,
    layer: PlotLayer,
    lapsB: List<TrendLap> = emptyList(),
) {
    val left = style.gutter.px
    val top = PLOT_PAD_DP * density
    val bottom = size.height - X_AXIS_DP * density
    if (bottom <= top || size.width <= left) return
    if (laps.isEmpty()) {
        if (layer == PlotLayer.AXES) drawEmpty(floatArrayOf(left, top, size.width, bottom), style)
        return
    }
    val (min, max) = spec.range(laps + lapsB)
    val area = PlotArea(left, top, size.width, bottom, min, max)
    val first = laps.first().lap - 0.5
    val span = laps.last().lap + 0.5 - first
    fun xPx(lap: Double) = (area.left + (lap - first) / span * (area.right - area.left)).toFloat()
    when (layer) {
        PlotLayer.AXES -> {
            val paint = style.labelPaint
            paint.color = style.label.toArgb()
            paint.textAlign = Paint.Align.RIGHT
            val metrics = paint.fontMetrics
            val centre = -(metrics.ascent + metrics.descent) / 2f
            val canvas = drawContext.canvas.nativeCanvas
            for (value in trendTicks(min, max)) {
                val y = area.yPx(value)
                drawLine(style.grid, Offset(area.left, y), Offset(area.right, y), 1f * density)
                canvas.drawText(spec.tick(value), area.left - Y_LABEL_GAP_DP * density, y + centre, paint)
            }
            // A label every few laps, so they do not collide.
            paint.textAlign = Paint.Align.CENTER
            val perLap = (area.right - area.left) / span
            val every = maxOf(1, ceil(MIN_LAP_LABEL_SPACING_DP * density / perLap).toInt())
            val baseline = area.bottom + X_AXIS_DP * density - metrics.descent - 2f * density
            for (lap in laps) {
                if (lap.lap % every != 0 && every > 1) continue
                canvas.drawText("L${lap.lap}", xPx(lap.lap.toDouble()), baseline, paint)
            }
        }
        PlotLayer.LINES -> {
            if (lapsB.isNotEmpty()) {
                // File B faded beneath, as a comparison lap is drawn.
                val faded = spec.series.color.copy(alpha = COMPARISON_ALPHA)
                val pathB = Path()
                var joinedB = false
                for (lap in lapsB) {
                    val value = spec.series.value(lap)
                    if (value == null || !value.isFinite()) {
                        joinedB = false
                        continue
                    }
                    val point = Offset(xPx(lap.lap.toDouble()), area.yPx(value))
                    if (joinedB) pathB.lineTo(point.x, point.y) else pathB.moveTo(point.x, point.y)
                    joinedB = true
                }
                drawPath(pathB, faded, style = Stroke(width = 1f * density, join = StrokeJoin.Round))
                for (lap in lapsB) {
                    val value = spec.series.value(lap) ?: continue
                    if (value.isFinite()) drawCircle(faded, (LAP_DOT_RADIUS_DP - 0.5f) * density, Offset(xPx(lap.lap.toDouble()), area.yPx(value)))
                }
            }
            val path = Path()
            var joined = false
            val color = spec.series.color
            for (lap in laps) {
                val value = spec.series.value(lap)
                if (value == null || !value.isFinite()) {
                    joined = false
                    continue
                }
                val point = Offset(xPx(lap.lap.toDouble()), area.yPx(value))
                if (joined) path.lineTo(point.x, point.y) else path.moveTo(point.x, point.y)
                joined = true
            }
            drawPath(path, color, style = Stroke(width = 1.5f * density, join = StrokeJoin.Round))
            for (lap in laps) {
                val value = spec.series.value(lap) ?: continue
                if (value.isFinite()) drawCircle(color, LAP_DOT_RADIUS_DP * density, Offset(xPx(lap.lap.toDouble()), area.yPx(value)))
            }
        }
        PlotLayer.OVERLAY -> {
            val lap = laps.firstOrNull { it.lap == inspectLap } ?: return
            val x = xPx(lap.lap.toDouble())
            drawLine(style.crosshair, Offset(x, area.top), Offset(x, area.bottom), 1f * density)
            val value = spec.series.value(lap)
            if (value != null && value.isFinite()) drawCircle(spec.series.color, 5f * density, Offset(x, area.yPx(value)))
        }
    }
}

/** Steering as the desktop's tooltip writes it: 23% L. */
private fun formatSteering(value: Float): String = when {
    !value.isFinite() -> "—"
    abs(value) < 0.005f -> "0%"
    else -> "${Math.round(abs(value) * 100)}% ${if (value < 0) "L" else "R"}"
}

/** Steering as the desktop's axis writes it: L50, 0, R50. */
private fun formatSteeringAxis(value: Double): String = when {
    abs(value) < 0.005 -> "0"
    else -> "${if (value < 0) "L" else "R"}${Math.round(abs(value) * 100)}"
}

@Composable
private fun InputsTab(store: TelemetryStore, graphs: GraphsController, active: Boolean, tableId: String?, editing: Boolean) {
    val isDark = MaterialTheme.colorScheme.surface.luminance() < 0.5f
    val charts = remember(isDark) { inputCharts(isDark) }
    if (tableId != null) {
        TableTab(store, graphs, active, charts, tableId)
        return
    }
    // Landscape as the desktop's grid: Gear beside the pedals, Steering beneath.
    ChartsTab(store, graphs, active, charts, landscapeRows = listOf(listOf(0, 1), listOf(2)), editing = editing)
}

private fun Float.orZero(): Float = if (isNaN()) 0f else this

private fun Double.roundToLong(): Long = Math.round(this)

/** Grows past [initialUpper] to fit the samples in view, never below it. */
private fun expand(lower: Double, initialUpper: Double, visibleMax: Double): Pair<Double, Double> =
    lower to if (visibleMax.isFinite() && visibleMax > initialUpper) ceil(visibleMax) else initialUpper

@Composable
private fun PowerTab(store: TelemetryStore, graphs: GraphsController, active: Boolean, tableId: String?, editing: Boolean) {
    val isDark = MaterialTheme.colorScheme.surface.luminance() < 0.5f
    val hasMguh by remember(store) { derivedStateOf(structuralEqualityPolicy()) { store.cold.hasMguh } }
    val harvestLimit by remember(store) {
        derivedStateOf(structuralEqualityPolicy()) { if (store.cold.presentationYear == 2026) 8000.0 else 4000.0 }
    }
    val charts = remember(isDark, hasMguh, harvestLimit) { powerCharts(isDark, hasMguh, harvestLimit) }
    if (tableId != null) TableTab(store, graphs, active, charts, tableId) else ChartsTab(store, graphs, active, charts, landscapeRows = listOf(listOf(0, 1), listOf(2, 3)), editing = editing)
}

/** A chart's window: its own pick among [choices], else the first of them; without choices, as any chart's. */
private fun windowFor(graphs: GraphsController, id: String, choices: List<GraphWindow>?): GraphWindow {
    if (choices == null) return graphs.windowOf(id)
    return graphs.windowOverrides[id]?.takeIf { it in choices } ?: choices.first()
}

/** Picks [window] for chart [id]; a chart with its own [choices] keeps the pick whatever the global window. */
private fun selectWindow(graphs: GraphsController, id: String, choices: List<GraphWindow>?, window: GraphWindow) {
    if (choices == null) graphs.selectChartWindow(id, window) else graphs.pinChartWindow(id, window)
}

/** A part of a Charts tab that Edit layout shows or hides: a chart's id and its title. */
internal class LayoutSection(val id: String, val title: String)

/**
 * Edit layout, as the desktop's schematic: each of the tab's sections is a
 * block where it sits on the page, and a tap shows or hides it. Applied and
 * kept at once.
 */
@Composable
private fun LayoutEditor(graphs: GraphsController, rows: List<List<LayoutSection>>) {
    val colors = MaterialTheme.colorScheme
    Column(Modifier.fillMaxSize()) {
        rows.forEachIndexed { rowIndex, row ->
            if (rowIndex > 0) HorizontalDivider(color = colors.outlineVariant)
            Row(Modifier.fillMaxWidth().weight(1f)) {
                row.forEachIndexed { index, section ->
                    if (index > 0) VerticalDivider(color = colors.outlineVariant)
                    val shown = graphs.showsChart(section.id)
                    Box(
                        Modifier
                            .weight(1f)
                            .fillMaxHeight()
                            .background(if (shown) colors.secondaryContainer else colors.surface)
                            .toggleable(value = shown, role = Role.Switch) { graphs.setChartShown(section.id, it) }
                            .padding(horizontal = 12.dp),
                        contentAlignment = Alignment.Center,
                    ) {
                        Text(
                            section.title,
                            style = MaterialTheme.typography.titleMedium,
                            color = if (shown) colors.onSecondaryContainer else colors.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
        }
    }
}

/**
 * A tab of charts: stacked in portrait, in [landscapeRows] of chart indices
 * in landscape. They share one clock, following the first chart's samples,
 * and one read point.
 */
@Composable
private fun ChartsTab(
    store: TelemetryStore,
    graphs: GraphsController,
    active: Boolean,
    charts: List<ChartSpec>,
    landscapeRows: List<List<Int>>,
    /** More fetching on the tab's slow tick, for data no chart's family covers. */
    extraSync: (() -> Unit)? = null,
    /** A portrait layout of its own, given the charts and the tab's readout board; null to stack the charts. */
    portrait: (@Composable (chart: @Composable (Int, Boolean, Modifier) -> Unit, board: ReadoutBoard) -> Unit)? = null,
    /** Edit layout is on: the tab shows its sections as blocks to show or hide. */
    editing: Boolean = false,
    /** What [portrait] draws above the charts, for Edit layout. */
    portraitSections: List<LayoutSection> = emptyList(),
) {
    val landscape = LocalConfiguration.current.orientation == Configuration.ORIENTATION_LANDSCAPE
    val sections = charts.map { LayoutSection(it.id, it.title) }
    // The tab's sections where they sit: one to a row in portrait, the landscape grid in landscape.
    val sectionRows = if (landscape) landscapeRows.map { row -> row.map { sections[it] } } else (portraitSections + sections).map { listOf(it) }
    if (editing) {
        LayoutEditor(graphs, sectionRows)
        return
    }
    if (sectionRows.none { row -> row.any { graphs.showsChart(it.id) } }) {
        Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
            Text(
                "Every chart on this tab is hidden",
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        return
    }
    // Only the charts Edit layout shows fetch their data.
    val shownCharts = charts.filter { graphs.showsChart(it.id) }
    val history = graphs.history(charts.first().family)
    val families = remember(shownCharts) { shownCharts.map { it.family }.distinct() }
    val board = remember { ReadoutBoard() }
    val beat = remember { RasterBeat() }
    LaunchedEffect(active) { if (active) beat.run() }
    val density = LocalDensity.current
    val valuePx = with(density) { MaterialTheme.typography.titleMedium.fontSize.toPx() }
    val headerPaints = remember(valuePx) { HeaderPaints(valuePx, valuePx * TOKEN_LABEL_SCALE) }
    // At the cursor from the first frame: a clock that starts unknown draws a
    // tab's laps whole until its first tick.
    val clock = remember { GraphClock().apply { follow(store, history, System.nanoTime()) } }
    val colors = MaterialTheme.colorScheme
    val headerColors = HeaderColors(colors.onSurface, colors.onSurfaceVariant, colors.outline)
    // Series switched off by tapping their values in a chart's header, by chart and label.
    val hidden = remember { mutableStateMapOf<String, Boolean>() }

    LaunchedEffect(active) {
        if (!active) return@LaunchedEffect
        while (true) withFrameNanos { clock.follow(store, history, it) }
    }
    LaunchedEffect(active, shownCharts) {
        if (!active) return@LaunchedEffect
        while (true) {
            // Per family: enough history for its longest time window, and every
            // lap its lap modes draw: the distance laps first, then the span laps
            // oldest first, so each arriving lap is added to the end of what is drawn.
            for (family in families) {
                val windows = shownCharts.filter { it.family == family }.map { it.windowId to windowFor(graphs, it.windowId, it.windowChoices) }
                val longest = windows.maxOfOrNull { it.second.seconds } ?: 0
                val laps = buildList {
                    for ((id, window) in windows) {
                        if (!window.isDistance) continue
                        add(graphs.currentLap(family))
                        val comparison = if (window.hasComparison) graphs.comparisonLap(family, window, id) else 0
                        // B's lap: picked as the Selected lap, else its same lap drawn beneath (Charts 5).
                        when {
                            isSecondaryLap(comparison) -> graphs.syncSecondary(family, secondaryLapNumber(comparison))
                            window.hasComparison -> add(comparison)
                            graphs.secondarySameLap -> graphs.syncSecondary(family, graphs.currentLap(family))
                        }
                    }
                    for ((_, window) in windows) if (window.isSpan) addAll(graphs.spanLaps(window))
                }.filter { it > 0 }.distinct()
                graphs.sync(family, longest.toDouble(), laps)
            }
            // Listening for the game, the engine holds what the histories lack.
            val shown = shownCharts.map { windowFor(graphs, it.windowId, it.windowChoices) }
            graphs.syncLive(families, (shown.maxOfOrNull { it.seconds } ?: 0).toDouble(), shown.any { it.isLap })
            extraSync?.invoke()
            delay(BACKFILL_TICK_MS)
        }
    }
    LaunchedEffect(active) {
        if (!active) {
            clock.inspect = null
            clock.inspectDistance = null
        }
    }
    var windowPicker by remember { mutableStateOf<ChartSpec?>(null) }

    @Composable
    fun Chart(index: Int, showXAxis: Boolean, modifier: Modifier) {
        val spec = charts[index]
        GraphChart(
            spec, store, graphs, clock, hidden, showXAxis, active, board, beat,
            window = windowFor(graphs, spec.windowId, spec.windowChoices),
            // Its own window, or its own lap for the global Selected.
            overridden = spec.windowChoices == null && (
                spec.windowId in graphs.windowOverrides ||
                    (graphs.windowOf(spec.windowId) == GraphWindow.SELECTED && spec.windowId in graphs.referenceLaps)
                ),
            onWindow = { windowPicker = spec },
            modifier = modifier,
        )
    }

    val yGutter = remember(density) { YGutter(Y_GUTTER_DP * density.density) }
    CompositionLocalProvider(LocalYGutter provides yGutter) {
        Box(Modifier.fillMaxSize()) {
            if (landscape) {
                val rows = landscapeRows.map { row -> row.filter { graphs.showsChart(charts[it].id) } }.filter { it.isNotEmpty() }
                Column(Modifier.fillMaxSize().padding(horizontal = 8.dp)) {
                    rows.forEachIndexed { rowIndex, row ->
                        Row(Modifier.fillMaxWidth().weight(1f)) {
                            row.forEach { index -> Chart(index, rowIndex == rows.lastIndex, Modifier.weight(1f).fillMaxHeight()) }
                        }
                    }
                }
            } else if (portrait != null) {
                portrait({ index, showXAxis, modifier -> Chart(index, showXAxis, modifier) }, board)
            } else {
                val indices = charts.indices.filter { graphs.showsChart(charts[it].id) }
                Column(Modifier.fillMaxSize()) {
                    indices.forEach { index ->
                        if (index != indices.first()) HorizontalDivider(color = colors.outlineVariant.copy(alpha = 0.5f))
                        Chart(index, index == indices.last(), Modifier.fillMaxWidth().weight(1f))
                    }
                }
            }
            // Every chart's header values, in one layer over the tab.
            Spacer(
                Modifier
                    .matchParentSize()
                    .onGloballyPositioned { board.placeRoot(it) }
                    .graphicsLayer()
                    .drawBehind { with(board) { paint(headerPaints, headerColors) } },
            )
        }
    }

    windowPicker?.let { spec ->
        GraphWindowSheet(
            title = "${spec.title} window",
            selected = windowFor(graphs, spec.windowId, spec.windowChoices),
            options = spec.windowChoices ?: GraphWindow.entries.filter(graphs::available),
            onSelect = { window ->
                selectWindow(graphs, spec.windowId, spec.windowChoices, window)
                windowPicker = null
            },
            onDismiss = { windowPicker = null },
            // Only a chart that follows the global windows has a Selected lap of its own.
            laps = store.playbackCatalog.takeIf { spec.windowChoices == null },
            referenceLap = graphs.comparisonLap(spec.family, GraphWindow.SELECTED, spec.windowId),
            onReferenceLap = { lap -> graphs.selectReferenceLap(spec.windowId, lap) },
            lapsB = graphs.secondaryCatalog()?.takeIf { spec.windowChoices == null },
            fileLabels = graphs.secondaryLabels,
        )
    }
}

// ── Data table ──────────────────────────────────────────────────────────────
// A tab as one table, the desktop's Chart → Table view for a phone: a time or
// distance column, then a column for each value its charts' headers show,
// oldest at the top. It stays on the newest row until scrolled away from it;
// then it holds still, and Latest returns to the newest. Drawn on a canvas
// from rows read on a slow tick, so a new sample recomposes nothing.

/** One column of a tab's table: value [token] of chart [chart]'s readout. */
private class TableColumn(val chart: Int, val token: Int, val label: String, val unit: String?, val color: Color)

private fun tableColumns(charts: List<ChartSpec>): List<TableColumn> = buildList {
    charts.forEachIndexed { index, spec ->
        val tokens = spec.readout(FloatArray(spec.series.size) { Float.NaN }, BooleanArray(spec.series.size) { true })
        tokens.forEachIndexed { position, token ->
            add(TableColumn(index, position, (token.name ?: spec.column).uppercase(Locale.US), token.unit, token.color))
        }
    }
}

/**
 * A table's rows as last read: where each is, in session seconds or lap
 * metres, and each chart's values there. With a second file open, a lap
 * window lists file B's same lap interleaved with A's in distance order
 * (Electron's narrow chart table): [fileB] says which rows are B's.
 */
private class TableRows(
    val size: Int,
    private val at: (row: Int) -> Double,
    private val read: (chart: Int, row: Int) -> FloatArray?,
    /** Whether [row] is file B's; null in a one-file table. */
    val fileB: ((row: Int) -> Boolean)? = null,
    /** The newest of file A's rows, which the header shows. */
    val newestA: Int = size - 1,
) {
    fun position(row: Int): Double = at(row)

    /** Chart [chart]'s series values at [row], scaled as its readout takes them; null where it has none. */
    fun values(chart: Int, row: Int): FloatArray? = read(chart, row)

    companion object {
        val EMPTY = TableRows(0, { Double.NaN }, { _, _ -> null })
    }
}

/** Index of the last of [times] at or before [time], or -1. */
private fun indexAtTime(times: FloatArray, time: Float): Int {
    var lo = 0
    var hi = times.size
    while (lo < hi) {
        val mid = (lo + hi) ushr 1
        if (times[mid] <= time) lo = mid + 1 else hi = mid
    }
    return lo - 1
}

/**
 * The rows a table of [charts] shows in [window] up to [edge]: one per sample
 * of the first chart's family. A chart of another family gives its newest
 * values at or before each row.
 */
private fun tableRows(
    store: TelemetryStore,
    graphs: GraphsController,
    charts: List<ChartSpec>,
    window: GraphWindow,
    tableId: String,
    edge: Double,
): TableRows {
    val families = charts.map { it.family }.distinct()
    val lead = families.first()
    if (window.isDistance) {
        val frames = families.associateWith { lapFrame(store, graphs, it, window, tableId, edge) }
        val trace = frames.getValue(lead).current ?: return TableRows.EMPTY
        val count = frames.getValue(lead).lastIndex + 1
        if (count <= 0) return TableRows.EMPTY
        val readA = { chart: Int, row: Int ->
            val spec = charts[chart]
            val frame = frames.getValue(spec.family)
            val other = frame.current
            val index = when {
                other == null -> -1
                other === trace -> row
                else -> min(indexAtTime(other.times, trace.times[row]), frame.lastIndex)
            }
            if (other == null || index < 0) null else FloatArray(spec.series.size) { other.value(spec.series[it].field, index) * spec.series[it].scale }
        }
        val bTraces = families.associateWith { secondaryTableTrace(graphs, it, window, tableId) }
        val bTrace = bTraces.getValue(lead) ?: return TableRows(count, { trace.distance[it].toDouble() }, readA)
        // B's lap up to where A's has been drawn, so both end at the playhead.
        val reached = trace.distance[count - 1]
        var countB = 0
        while (countB < bTrace.size && bTrace.distance[countB] <= reached) countB++
        // i for A's row i, -(j + 1) for B's row j (tnrp/RowPairing.h).
        val order = NativeTelemetry.nativeInterleaveRows(
            DoubleArray(count) { trace.distance[it].toDouble() },
            DoubleArray(countB) { bTrace.distance[it].toDouble() },
        )
        val newestA = order.lastIndexOf(count - 1)
        return TableRows(
            order.size,
            { row -> order[row].let { if (it >= 0) trace.distance[it].toDouble() else bTrace.distance[-it - 1].toDouble() } },
            { chart, row ->
                val k = order[row]
                if (k >= 0) readA(chart, k) else {
                    val j = -k - 1
                    val spec = charts[chart]
                    val other = bTraces.getValue(spec.family)
                    val index = when {
                        other == null -> -1
                        other === bTrace -> j
                        else -> min(indexAtTime(other.times, bTrace.times[j]), other.size - 1)
                    }
                    if (other == null || index < 0) null else FloatArray(spec.series.size) { other.value(spec.series[it].field, index) * spec.series[it].scale }
                }
            },
            fileB = { row -> order[row] < 0 },
            newestA = newestA,
        )
    }
    val series = families.associateWith { if (window.isSpan) graphs.spanSeries(it, window) else graphs.history(it) }
    val rows = series.getValue(lead)
    val from = if (window.isSpan) graphs.spanStart(window, rows) else edge - window.seconds
    if (!edge.isFinite() || !from.isFinite() || rows.size == 0) return TableRows.EMPTY
    var first = rows.indexAtOrBefore(from)
    if (first < 0 || rows.time(first) < from) first++
    val count = rows.indexAtOrBefore(edge) - first + 1
    if (count <= 0) return TableRows.EMPTY
    // The histories keep changing between reads: a row they no longer hold reads as unknown.
    return TableRows(count, { if (first + it < rows.size) rows.time(first + it) else Double.NaN }, read = { chart, row ->
        val spec = charts[chart]
        val other = series.getValue(spec.family)
        val index = when {
            first + row >= rows.size -> -1
            other === rows -> first + row
            else -> other.indexAtOrBefore(rows.time(first + row))
        }
        if (index < 0 || index >= other.size) null else FloatArray(spec.series.size) { other.value(spec.series[it].field, index) * spec.series[it].scale }
    })
}

/** A table's rows and where it is scrolled to. Main thread only. */
@Stable
private class TableState(
    /** A lap's rows are held as read while scrolled away; a time window's are read again up to where it stopped. */
    private val holdsRows: Boolean,
) {
    /** The rows up to the newest sample. */
    var live by mutableStateOf(TableRows.EMPTY)
        private set

    /** The rows held still while scrolled away from the newest. */
    private var held by mutableStateOf<TableRows?>(null)

    /** Following the newest row. */
    var pinned by mutableStateOf(true)
        private set

    /** Px scrolled from the first row, while not [pinned]. */
    var offset by mutableFloatStateOf(0f)
        private set

    /** The furthest [offset]: set as the rows are drawn. */
    var maxOffset = 0f

    private var edge = Double.NaN
    private var heldEdge = Double.NaN

    val shown: TableRows get() = if (pinned) live else held ?: live

    fun refresh(edge: Double, rows: (edge: Double) -> TableRows) {
        this.edge = edge
        live = rows(edge)
        if (!pinned && !holdsRows) held = rows(heldEdge)
    }

    /** A drag or fling of [delta] px; returns what it moved. Only [latest] follows the newest row again, as on the desktop. */
    fun scrollBy(delta: Float): Float {
        val current = if (pinned) maxOffset else offset.coerceIn(0f, maxOffset)
        val next = (current - delta).coerceIn(0f, maxOffset)
        if (pinned) {
            if (next >= maxOffset) return 0f
            heldEdge = edge
            held = live
            pinned = false
        }
        offset = next
        return current - next
    }

    fun latest() {
        pinned = true
        held = null
    }
}

private class TablePaints(cellPx: Float, labelPx: Float, valuePx: Float) {
    val position: Paint = textPaint(cellPx, FontWeight.Normal.weight)
    val cell: Paint = textPaint(cellPx, FontWeight.Medium.weight)
    val label: Paint = textPaint(labelPx, FontWeight.Medium.weight).apply { letterSpacing = 0.06f }
    val value: Paint = textPaint(valuePx, FontWeight.Light.weight)
    val unit: Paint = textPaint(labelPx, FontWeight.Normal.weight)
    val empty: Paint = textPaint(cellPx, FontWeight.Normal.weight).apply { textAlign = Paint.Align.CENTER }
}

private class TableColors(val text: Color, val dim: Color, val line: Color)

/** Session time as the desktop's table writes it: m:ss.mmm. */
private fun formatTableTime(seconds: Double): String {
    val clamped = max(0.0, seconds)
    val minutes = floor(clamped / 60).toInt()
    return String.format(Locale.US, "%d:%06.3f", minutes, floor((clamped - minutes * 60) * 1000) / 1000)
}

private fun tablePosition(window: GraphWindow, value: Double): String = when {
    !value.isFinite() -> "—"
    window.isDistance -> formatDistance(value)
    else -> formatTableTime(value)
}

/**
 * Where a table's columns are: the first as wide as its longest text, the rest
 * sharing what is left. With two files' rows interleaved, a narrow column
 * before them names each row's file (A or B).
 */
private class TableLayout(scope: DrawScope, paints: TablePaints, window: GraphWindow, columns: Int, letters: Boolean = false) {
    val letter = HEADER_INSET_DP * scope.density
    val inset = letter + if (letters) paints.label.measureText("B") + TABLE_CELL_GAP_DP * scope.density else 0f
    val gap = TABLE_CELL_GAP_DP * scope.density
    private val first = paints.position.measureText(if (window.isDistance) "88888 m" else "888:88.888") + gap * 2
    val share = ((scope.size.width - inset - letter - first) / max(columns, 1)).coerceAtLeast(1f)

    fun left(column: Int): Float = inset + first + column * share
}

/** Draws [text] from [x], narrowed to fit [width]. */
private fun DrawScope.drawFitted(text: String, x: Float, baseline: Float, width: Float, paint: Paint) {
    val wide = paint.measureText(text)
    if (wide > width && wide > 0f) paint.textScaleX = width / wide
    drawContext.canvas.nativeCanvas.drawText(text, x, baseline, paint)
    paint.textScaleX = 1f
}

/** The column names over the newest row's values, each in its series' colour. */
private fun DrawScope.drawTableHeader(
    rows: TableRows,
    charts: List<ChartSpec>,
    columns: List<TableColumn>,
    shown: List<BooleanArray>,
    window: GraphWindow,
    paints: TablePaints,
    colors: TableColors,
) {
    val layout = TableLayout(this, paints, window, columns.size, letters = rows.fileB != null)
    val labelBaseline = size.height * 0.36f
    val valueBaseline = size.height * 0.82f
    // The newest of A's rows: with B's interleaved, the last row may be B's.
    val last = rows.newestA
    paints.label.color = colors.dim.toArgb()
    paints.unit.color = colors.dim.toArgb()
    drawFitted(if (window.isDistance) "DISTANCE" else "TIME", layout.inset, labelBaseline, layout.left(0) - layout.inset - layout.gap, paints.label)
    if (last >= 0) {
        paints.value.color = colors.text.toArgb()
        drawFitted(tablePosition(window, rows.position(last)), layout.inset, valueBaseline, layout.left(0) - layout.inset - layout.gap, paints.value)
    }
    val tokens = charts.indices.map { chart ->
        if (last < 0) null else rows.values(chart, last)?.let { charts[chart].readout(it, shown[chart]) }
    }
    columns.forEachIndexed { index, column ->
        val x = layout.left(index)
        val room = layout.share - layout.gap
        drawFitted(column.label, x, labelBaseline, room, paints.label)
        val value = tokens[column.chart]?.getOrNull(column.token)?.value ?: "—"
        paints.value.color = (if (column.color.isSpecified) column.color else colors.text).toArgb()
        drawFitted(value, x, valueBaseline, room, paints.value)
        // The unit only where it fits beside the value.
        val unit = column.unit ?: return@forEachIndexed
        val after = paints.value.measureText(value) + UNIT_SPACE_DP * density
        if (after + paints.unit.measureText(unit) <= room) {
            drawContext.canvas.nativeCanvas.drawText(unit, x + after, valueBaseline, paints.unit)
        }
    }
}

private const val UNIT_SPACE_DP = 2f

/** The rows in view, and how far the table can scroll, kept in [state]. */
private fun DrawScope.drawTableRows(
    state: TableState,
    charts: List<ChartSpec>,
    columns: List<TableColumn>,
    shown: List<BooleanArray>,
    window: GraphWindow,
    paints: TablePaints,
    colors: TableColors,
) {
    val rows = state.shown
    val rowHeight = TABLE_ROW_DP * density
    val furthest = max(0f, rows.size * rowHeight - size.height)
    state.maxOffset = furthest
    val canvas = drawContext.canvas.nativeCanvas
    if (rows.size == 0) {
        paints.empty.color = colors.dim.toArgb()
        canvas.drawText("No data", size.width / 2f, size.height / 2f, paints.empty)
        return
    }
    val scroll = if (state.pinned) furthest else state.offset.coerceIn(0f, furthest)
    val fileB = rows.fileB
    val layout = TableLayout(this, paints, window, columns.size, letters = fileB != null)
    val bounds = android.graphics.Rect()
    paints.cell.getTextBounds("8", 0, 1, bounds)
    val rise = bounds.height() / 2f
    val firstRow = floor(scroll / rowHeight).toInt().coerceAtLeast(0)
    val lastRow = min(rows.size - 1, firstRow + ceil(size.height / rowHeight).toInt())
    val cellSize = paints.cell.textSize
    val positionSize = paints.position.textSize
    for (row in firstRow..lastRow) {
        val top = row * rowHeight - scroll
        val baseline = top + rowHeight / 2f + rise
        // File B's rows a size smaller and slightly faded, as Electron's interleaved table.
        val isB = fileB?.invoke(row) == true
        val alpha = if (isB) SECONDARY_ROW_ALPHA else 1f
        paints.cell.textSize = if (isB) cellSize * SECONDARY_ROW_SCALE else cellSize
        paints.position.textSize = if (isB) positionSize * SECONDARY_ROW_SCALE else positionSize
        if (fileB != null) {
            paints.label.color = (if (isB) FileBColor else FileAColor).toArgb()
            drawFitted(com.nogoat.tracknrace.fileLetter(!isB), layout.letter, baseline, layout.inset - layout.letter, paints.label)
        }
        paints.position.color = colors.dim.copy(alpha = colors.dim.alpha * alpha).toArgb()
        drawFitted(tablePosition(window, rows.position(row)), layout.inset, baseline, layout.left(0) - layout.inset - layout.gap, paints.position)
        var chart = -1
        var tokens: List<HeaderToken>? = null
        columns.forEachIndexed { index, column ->
            if (column.chart != chart) {
                chart = column.chart
                tokens = rows.values(chart, row)?.let { charts[chart].readout(it, shown[chart]) }
            }
            val color = if (column.color.isSpecified) column.color else colors.text
            paints.cell.color = color.copy(alpha = color.alpha * alpha).toArgb()
            drawFitted(tokens?.getOrNull(column.token)?.value ?: "—", layout.left(index), baseline, layout.share - layout.gap, paints.cell)
        }
        drawLine(colors.line, Offset(0f, top + rowHeight), Offset(size.width, top + rowHeight), 1f)
    }
    paints.cell.textSize = cellSize
    paints.position.textSize = positionSize
}

/** File B's interleaved rows: Electron's 11 px under A's 12 px, at 0.8 opacity. */
private const val SECONDARY_ROW_SCALE = 11f / 12f
private const val SECONDARY_ROW_ALPHA = 0.8f

/**
 * A tab of [charts] as one data table, in place of [ChartsTab]. Its window is
 * kept under [tableId]: the global one unless it picks its own, as any chart's.
 */
@Composable
private fun TableTab(
    store: TelemetryStore,
    graphs: GraphsController,
    active: Boolean,
    charts: List<ChartSpec>,
    tableId: String,
) {
    val window = graphs.windowOf(tableId)
    val lead = charts.first().family
    val history = graphs.history(lead)
    val families = remember(charts) { charts.map { it.family }.distinct() }
    val columns = remember(charts) { tableColumns(charts) }
    // Every series counts toward a total: a table hides none.
    val shown = remember(charts) { charts.map { spec -> BooleanArray(spec.series.size) { true } } }
    val clock = remember { GraphClock() }
    val state = remember(window, charts) { TableState(holdsRows = window.isDistance) }
    val scroll = rememberScrollableState { state.scrollBy(it) }

    LaunchedEffect(active, state) {
        if (!active) return@LaunchedEffect
        while (true) {
            clock.follow(store, history, System.nanoTime())
            state.refresh(clock.right) { edge -> tableRows(store, graphs, charts, window, tableId, edge) }
            delay(TABLE_REFRESH_MS)
        }
    }
    LaunchedEffect(active, window, families) {
        if (!active) return@LaunchedEffect
        while (true) {
            // As a charts tab: each family's history for a time window, its laps for a lap one.
            for (family in families) {
                val laps = buildList {
                    if (window.isDistance) add(graphs.currentLap(family))
                    if (window.isSpan) addAll(graphs.spanLaps(window))
                }.filter { it > 0 }.distinct()
                graphs.sync(family, window.seconds.toDouble(), laps)
                // File B's lap the table interleaves with A's: the picked one, else B's same lap.
                if (window.isDistance) {
                    val comparison = if (window.hasComparison) graphs.comparisonLap(family, window, tableId) else 0
                    if (isSecondaryLap(comparison)) graphs.syncSecondary(family, secondaryLapNumber(comparison))
                    else if (graphs.secondarySameLap) graphs.syncSecondary(family, graphs.currentLap(family))
                }
            }
            graphs.syncLive(families, window.seconds.toDouble(), window.isLap)
            delay(BACKFILL_TICK_MS)
        }
    }

    val colors = MaterialTheme.colorScheme
    val typography = MaterialTheme.typography
    val density = LocalDensity.current
    val paints = remember(density, typography) {
        with(density) {
            TablePaints(typography.bodyMedium.fontSize.toPx(), typography.labelSmall.fontSize.toPx(), typography.titleMedium.fontSize.toPx())
        }
    }
    val tableColors = TableColors(colors.onSurface, colors.onSurfaceVariant, colors.outlineVariant.copy(alpha = 0.5f))
    var windowPicker by remember { mutableStateOf(false) }

    Box(Modifier.fillMaxSize()) {
        Column(Modifier.fillMaxSize().padding(top = 4.dp)) {
            // The charts' header row: what the table lists, then its window.
            Row(
                Modifier.fillMaxWidth().height(HEADER_HEIGHT_DP.dp).padding(horizontal = HEADER_INSET_DP.dp),
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    charts.joinToString(" · ") { it.column },
                    Modifier.weight(1f, fill = false),
                    style = typography.labelMedium,
                    color = colors.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                val lap = if (window == GraphWindow.SELECTED) graphs.comparisonLap(lead, window, tableId) else 0
                WindowPill(
                    windowPillText(window, narrow = false, referenceLap = lap, secondaryDate = graphs.secondaryLabels?.dateB),
                    emphasised = tableId in graphs.windowOverrides ||
                        (window == GraphWindow.SELECTED && tableId in graphs.referenceLaps),
                    description = "Table window",
                    onClick = { windowPicker = true },
                )
            }
            HorizontalDivider(color = tableColors.line)
            Spacer(
                Modifier
                    .fillMaxWidth()
                    .height(TABLE_HEADER_DP.dp)
                    .graphicsLayer()
                    .drawBehind { drawTableHeader(state.live, charts, columns, shown, window, paints, tableColors) },
            )
            HorizontalDivider(color = tableColors.line)
            Spacer(
                Modifier
                    .fillMaxWidth()
                    .weight(1f)
                    .clipToBounds()
                    .scrollable(scroll, Orientation.Vertical)
                    .graphicsLayer()
                    .drawBehind { drawTableRows(state, charts, columns, shown, window, paints, tableColors) },
            )
        }
        if (!state.pinned) {
            FilledTonalButton(onClick = state::latest, modifier = Modifier.align(Alignment.BottomEnd).padding(12.dp)) {
                Icon(painterResource(R.drawable.ic_arrow_down), contentDescription = null, Modifier.size(18.dp))
                Spacer(Modifier.width(6.dp))
                Text("Latest")
            }
        }
    }

    if (windowPicker) {
        GraphWindowSheet(
            title = "Table window",
            selected = window,
            options = GraphWindow.entries.filter(graphs::available),
            onSelect = {
                graphs.selectChartWindow(tableId, it)
                windowPicker = false
            },
            onDismiss = { windowPicker = false },
            laps = store.playbackCatalog,
            referenceLap = graphs.comparisonLap(lead, GraphWindow.SELECTED, tableId),
            onReferenceLap = { lap -> graphs.selectReferenceLap(tableId, lap) },
            lapsB = graphs.secondaryCatalog(),
            fileLabels = graphs.secondaryLabels,
        )
    }
}

/**
 * A chart's window, in a fixed bottom sheet: it cannot be dragged, and closes
 * with its close button, a tap outside it, or a pick. One tap on a window
 * applies it. Given [laps], Selected reads "Choose a lap" and opens the
 * recording's laps; picking one applies both.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun GraphWindowSheet(
    title: String,
    selected: GraphWindow,
    options: List<GraphWindow>,
    onSelect: (GraphWindow) -> Unit,
    onDismiss: () -> Unit,
    /** The recording's laps for Selected to compare against; null where Selected has no lap of its own. */
    laps: PlaybackCatalog? = null,
    referenceLap: Int = 0,
    onReferenceLap: (Int) -> Unit = {},
    /** File B's laps while it is open: listed under B's header, picked as SECONDARY_LAP_BASE + lap. */
    lapsB: PlaybackCatalog? = null,
    fileLabels: FileLabels? = null,
) {
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    val scope = rememberCoroutineScope()
    var choosingLap by remember { mutableStateOf(false) }
    val colors = MaterialTheme.colorScheme
    // Slides the sheet away, then acts.
    fun close(then: () -> Unit) {
        scope.launch { sheetState.hide() }.invokeOnCompletion { then() }
    }
    fun pick(window: GraphWindow) {
        if (window == GraphWindow.SELECTED && laps != null) choosingLap = true else close { onSelect(window) }
    }

    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = sheetState,
        sheetGesturesEnabled = false,
        dragHandle = null,
    ) {
        Column(Modifier.fillMaxWidth().padding(bottom = 16.dp)) {
            Row(
                Modifier.fillMaxWidth().padding(start = 24.dp, end = 8.dp, top = 12.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(title, style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f))
                IconButton(onClick = { close(onDismiss) }) {
                    Icon(painterResource(R.drawable.ic_close), contentDescription = "Close")
                }
            }
            val lapOptions = GraphWindow.LAPS.filter { it in options }
            if (lapOptions.isNotEmpty()) {
                Text(
                    "Laps",
                    style = MaterialTheme.typography.labelMedium,
                    color = colors.onSurfaceVariant,
                    modifier = Modifier.padding(start = 24.dp, top = 8.dp, bottom = 4.dp),
                )
                lapOptions.forEach { option ->
                    val chooses = option == GraphWindow.SELECTED && laps != null
                    val isSelected = option == selected
                    Row(
                        Modifier
                            .fillMaxWidth()
                            .heightIn(min = 52.dp)
                            .selectable(selected = isSelected, role = Role.RadioButton) { pick(option) }
                            .padding(horizontal = 24.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Column(Modifier.weight(1f)) {
                            Text(
                                if (chooses) "Choose a lap" else option.label,
                                style = MaterialTheme.typography.bodyLarge,
                                color = if (isSelected) colors.primary else colors.onSurface,
                            )
                            if (chooses && isSelected && referenceLap > 0) {
                                val text = if (isSecondaryLap(referenceLap)) {
                                    "Lap ${secondaryLapNumber(referenceLap)} · ${fileLabels?.dateB ?: "File B"}"
                                } else {
                                    "Lap $referenceLap"
                                }
                                Text(text, style = MaterialTheme.typography.bodySmall, color = if (isSecondaryLap(referenceLap)) FileBColor else colors.outline)
                            }
                        }
                        when {
                            chooses -> Icon(
                                painterResource(R.drawable.ic_chevron_right),
                                contentDescription = null,
                                tint = colors.outline,
                            )
                            isSelected -> Icon(painterResource(R.drawable.ic_check), contentDescription = null, tint = colors.primary)
                        }
                    }
                }
            }
            val timeOptions = GraphWindow.TIMES.filter { it in options }
            if (timeOptions.isNotEmpty()) {
                if (lapOptions.isNotEmpty()) {
                    HorizontalDivider(Modifier.padding(horizontal = 24.dp, vertical = 8.dp), color = colors.outlineVariant)
                }
                Text(
                    "Last",
                    style = MaterialTheme.typography.labelMedium,
                    color = colors.onSurfaceVariant,
                    modifier = Modifier.padding(start = 24.dp, top = 4.dp, bottom = 8.dp),
                )
                // One row of the time windows, joined like a segmented control.
                val shape = RoundedCornerShape(20.dp)
                Row(
                    Modifier
                        .padding(horizontal = 24.dp)
                        .fillMaxWidth()
                        .height(40.dp)
                        .clip(shape)
                        .border(1.dp, colors.outlineVariant, shape)
                        .selectableGroup(),
                ) {
                    timeOptions.forEachIndexed { index, option ->
                        if (index > 0) VerticalDivider(color = colors.outlineVariant)
                        val isSelected = option == selected
                        Box(
                            Modifier
                                .weight(1f)
                                .fillMaxHeight()
                                .background(if (isSelected) colors.secondaryContainer else Color.Transparent)
                                .selectable(selected = isSelected, role = Role.RadioButton) { pick(option) },
                            contentAlignment = Alignment.Center,
                        ) {
                            Text(
                                option.label,
                                style = MaterialTheme.typography.labelLarge,
                                color = if (isSelected) colors.onSecondaryContainer else colors.onSurface,
                            )
                        }
                    }
                }
            }
        }

        if (choosingLap && laps != null) {
            AlertDialog(
                onDismissRequest = { choosingLap = false },
                title = { Text("Choose a lap") },
                text = {
                    fun choose(lap: Int) {
                        choosingLap = false
                        close {
                            // The lap first, so switching to Selected compares against it straight away.
                            onReferenceLap(lap)
                            onSelect(GraphWindow.SELECTED)
                        }
                    }
                    // Two files: each file's laps under its header (dot, date, lap
                    // count), pinned at the top while its laps scroll, as on the desktop.
                    LazyColumn {
                        if (lapsB != null && fileLabels != null) {
                            stickyHeader(key = "fileA") { LapFileHeader(fileLabels.dateA, FileAColor, laps.laps.size) }
                        }
                        items(laps.laps, key = { "a${it.lapNumber}" }) { option ->
                            LapRow(
                                lapLabel(option, colors.onSurface, colors.surfaceContainerHigh),
                                fastest = option.lapNumber == laps.fastestLap,
                                selected = option.lapNumber == referenceLap,
                            ) { choose(option.lapNumber) }
                        }
                        if (lapsB != null && fileLabels != null) {
                            val b = lapsB
                            stickyHeader(key = "fileB") { LapFileHeader(fileLabels.dateB, FileBColor, b.laps.size) }
                            items(b.laps, key = { "b${it.lapNumber}" }) { option ->
                                val encoded = SECONDARY_LAP_BASE + option.lapNumber
                                LapRow(
                                    lapLabel(option, colors.onSurface, colors.surfaceContainerHigh),
                                    fastest = option.lapNumber == b.fastestLap,
                                    selected = encoded == referenceLap,
                                ) { choose(encoded) }
                            }
                        }
                    }
                },
                confirmButton = { TextButton(onClick = { choosingLap = false }) { Text("Cancel") } },
            )
        }
    }
}

/** A file's header in the lap list: its dot, date and lap count, on the dialog's surface so laps scroll under it. */
@Composable
private fun LapFileHeader(date: String, color: Color, lapCount: Int) {
    val colors = MaterialTheme.colorScheme
    Column(Modifier.fillMaxWidth().background(colors.surfaceContainerHigh)) {
        HorizontalDivider(color = colors.outlineVariant)
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(Modifier.size(8.dp).background(color, CircleShape))
            Spacer(Modifier.width(8.dp))
            Text(
                date.uppercase(),
                Modifier.weight(1f),
                style = MaterialTheme.typography.labelSmall,
                letterSpacing = 1.sp,
                color = colors.onSurface,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            Text(if (lapCount == 1) "1 lap" else "$lapCount laps", style = MaterialTheme.typography.labelSmall, color = colors.onSurfaceVariant)
        }
        HorizontalDivider(color = colors.outlineVariant)
    }
}

/** What a lap-mode chart draws this frame: the current lap up to the cursor, and its comparison. */
private class LapFrame(
    val current: LapTrace?,
    /** Seconds into the current lap drawn; infinite live, where the trace ends at the newest sample; minus infinity in playback until the cursor is known. */
    val cutoff: Double,
    val comparison: LapTrace?,
    val trackLength: Double,
) {
    /** The current lap's last drawn sample, or -1. */
    val lastIndex: Int by lazy {
        val trace = current ?: return@lazy -1
        var lo = 0
        var hi = trace.size
        while (lo < hi) {
            val mid = (lo + hi) ushr 1
            if (trace.times[mid] <= cutoff) lo = mid + 1 else hi = mid
        }
        lo - 1
    }
}

private fun lapFrame(
    store: TelemetryStore,
    graphs: GraphsController,
    family: GraphFamily,
    window: GraphWindow,
    chartId: String,
    right: Double,
): LapFrame {
    graphs.history(family).version
    graphs.lapsVersion
    val currentLap = graphs.currentLap(family)
    val current = graphs.lapTrace(family, currentLap)
    val comparisonLap = if (window.hasComparison) graphs.comparisonLap(family, window, chartId) else 0
    // Charts 5: with a second file open, a lap without a comparison of its own
    // draws file B's same lap faded beneath it, as a comparison lap is drawn.
    // A lap of file B picked as the Selected lap is drawn as the comparison.
    val comparison = if (isSecondaryLap(comparisonLap)) graphs.comparisonTrace(family, comparisonLap)
    else if (comparisonLap > 0 && comparisonLap != currentLap) graphs.lapTrace(family, comparisonLap)
    else if (window.isDistance && graphs.secondaryOpen && graphs.secondarySameLap) graphs.secondaryLapTrace(family, currentLap)
    else null
    val playback = store.playbackCatalog.active
    val cutoff = if (playback) right - graphs.lapStartTime(currentLap) else Double.POSITIVE_INFINITY
    var trackLength = store.knownTrackLengthM()
    if (trackLength <= 0) {
        trackLength = max(current?.distance?.maxOrNull()?.toDouble() ?: 0.0, comparison?.distance?.maxOrNull()?.toDouble() ?: 0.0)
    }
    // An unknown cursor in playback draws none of the current lap, never all of it.
    val drawnTo = when {
        !cutoff.isNaN() -> cutoff
        playback -> Double.NEGATIVE_INFINITY
        else -> Double.POSITIVE_INFINITY
    }
    return LapFrame(current, drawnTo, comparison, max(trackLength, 1.0))
}

/**
 * File B's lap a table interleaves with A's, the one [lapFrame] draws: a B lap
 * picked as the Selected lap, or B's same lap beneath a lap window that has no
 * comparison lap of its own (Charts 5); else null.
 */
private fun secondaryTableTrace(graphs: GraphsController, family: GraphFamily, window: GraphWindow, tableId: String): LapTrace? {
    if (!window.isDistance || !graphs.secondaryOpen) return null
    val currentLap = graphs.currentLap(family)
    val comparisonLap = if (window.hasComparison) graphs.comparisonLap(family, window, tableId) else 0
    if (isSecondaryLap(comparisonLap)) return graphs.comparisonTrace(family, comparisonLap)
    if (comparisonLap > 0 && comparisonLap != currentLap) return null
    return if (graphs.secondarySameLap) graphs.secondaryLapTrace(family, currentLap) else null
}

@Composable
private fun GraphChart(
    spec: ChartSpec,
    store: TelemetryStore,
    graphs: GraphsController,
    clock: GraphClock,
    hidden: MutableMap<String, Boolean>,
    showXAxis: Boolean,
    /** On the visible tab: only then does the chart draw new rasters. */
    active: Boolean,
    board: ReadoutBoard,
    beat: RasterBeat,
    window: GraphWindow,
    /** The chart chose its own window rather than following the global one. */
    overridden: Boolean,
    onWindow: () -> Unit,
    modifier: Modifier,
) {
    val history = graphs.history(spec.family)
    val windowSeconds = window.seconds.toDouble()
    // A time window's or span's edge moves under a pixel at a time; a lap's
    // cut at the cursor in fixed steps, so a lap redraws only as far as it has grown.
    val right = remember(window) {
        derivedStateOf(structuralEqualityPolicy()) {
            val edge = clock.right
            val step = when {
                window.isDistance -> LAP_CUTOFF_STEP_SECONDS
                window.isSpan -> {
                    val from = graphs.spanStart(window, graphs.spanSeries(spec.family, window))
                    max(LAP_CUTOFF_STEP_SECONDS, if (from.isFinite() && edge.isFinite()) (edge - from) / RIGHT_EDGE_STEPS else 0.0)
                }
                else -> windowSeconds / RIGHT_EDGE_STEPS
            }
            if (edge.isFinite()) floor(edge / step) * step else edge
        }
    }
    val colors = MaterialTheme.colorScheme
    val dim = colors.onSurfaceVariant
    val gridColor = colors.outlineVariant.copy(alpha = 0.35f)
    val crosshairColor = colors.outline
    val density = LocalDensity.current
    val labelPx = with(density) { MaterialTheme.typography.labelSmall.fontSize.toPx() }
    val emptyPx = with(density) { MaterialTheme.typography.bodyMedium.fontSize.toPx() }
    val labelPaint = remember(labelPx) { textPaint(labelPx, FontWeight.Normal.weight) }
    val emptyPaint = remember(emptyPx) { textPaint(emptyPx, FontWeight.Normal.weight) }
    fun shown(): BooleanArray = BooleanArray(spec.series.size) { hidden["${spec.title}/${spec.series[it].label}"] != true }
    val yGutter = LocalYGutter.current
    val style = PlotStyle(gridColor, dim, crosshairColor, colors.inverseSurface, colors.inverseOnSurface, labelPaint, emptyPaint, yGutter)

    var boxSize by remember { mutableStateOf(IntSize.Zero) }
    // The plot within the box, past the tab's shared gutter and this chart's right axes.
    val plotSize by remember(spec, showXAxis, yGutter, density) {
        derivedStateOf {
            val box = boxSize
            if (box == IntSize.Zero) return@derivedStateOf IntSize.Zero
            val left = yGutter.px.toInt()
            val right = (rightGutterDp(spec) * density.density).toInt()
            val top = (PLOT_PAD_DP * density.density).toInt()
            val bottom = ((if (showXAxis) X_AXIS_DP else PLOT_PAD_DP) * density.density).toInt()
            IntSize(box.width - left - right, box.height - top - bottom)
        }
    }
    val rasterLock = remember { Mutex() }
    val lines = remember(spec) { spec.series.map { RasterLine(it.field, it.scale, it.color, it.style) } }

    // Lap charts draw both laps into a bitmap off the main thread, adding to
    // the current lap as the cursor moves.
    val lapRasterizer = remember(spec, density) { LapRasterizer(density.density) }
    var lapRaster by remember(spec, window) { mutableStateOf<LapRaster?>(null) }
    if (active && window.isDistance) {
        LaunchedEffect(spec, window, lapRasterizer) {
            val job = coroutineContext.job
            var lastBeat = -1L
            snapshotFlow {
                val plot = plotSize
                val frame = lapFrame(store, graphs, spec.family, window, spec.windowId, right.value)
                if (plot.width <= 0 || plot.height <= 0 || (frame.current == null && frame.comparison == null)) {
                    null
                } else {
                    LapRasterRequest(
                        current = frame.current,
                        currentLast = frame.lastIndex,
                        comparison = frame.comparison,
                        trackLength = frame.trackLength,
                        shown = shown().toList(),
                        width = plot.width,
                        height = plot.height,
                        fuelPeak = history.fuelPeak,
                    )
                }
            }.distinctUntilChanged().conflate().collect { request ->
                if (request == null) {
                    lapRaster = null
                    lapRasterizer.displayed = null
                    return@collect
                }
                lastBeat = beat.next(lastBeat)
                val result = rasterLock.withLock {
                    withContext(Dispatchers.Default) { lapRasterizer.render(request, lines, spec.range) { !job.isActive } }
                }
                beat.done(lastBeat) {
                    if (result != null) {
                        lapRasterizer.displayed = result
                        lapRaster = result
                    }
                }
            }
        }
    }

    // Time and span charts draw their lines into a bitmap off the main thread;
    // a frame only places that bitmap on the current axis.
    val rasterizer = remember(spec, density) { TraceRasterizer(density.density) }
    var raster by remember(spec, window) { mutableStateOf<TraceRaster?>(null) }
    if (active && !window.isDistance) {
        LaunchedEffect(spec, window, rasterizer) {
            val job = coroutineContext.job
            var lastBeat = -1L
            snapshotFlow {
                val plot = plotSize
                val edge = right.value
                history.version
                val series: SampleSeries = if (window.isSpan) graphs.spanSeries(spec.family, window) else history
                val start = if (window.isSpan) graphs.spanStart(window, series) else edge - windowSeconds
                if (plot.width <= 0 || plot.height <= 0 || !edge.isFinite() || !start.isFinite() ||
                    edge <= start || series.size == 0
                ) {
                    null
                } else {
                    // The bitmap covers a stretch wider than the plot, fixed until the
                    // cursor leaves it, so new samples are only ever added to it.
                    val from: Double
                    val to: Double
                    val width: Int
                    if (window.isSpan) {
                        from = start
                        to = start + spanBucket(edge - start)
                        width = (plot.width * SPAN_HEADROOM).toInt()
                    } else {
                        val step = windowSeconds / 2
                        from = floor((edge - windowSeconds) / step) * step
                        to = from + windowSeconds * 2
                        width = plot.width * 2
                    }
                    RasterRequest(
                        series = series,
                        version = if (series === history) history.sampleVersion else 0,
                        epoch = if (series === history) history.epoch else 0,
                        from = from,
                        to = to,
                        shown = shown().toList(),
                        width = width,
                        height = plot.height,
                        fuelPeak = history.fuelPeak,
                    )
                }
            }.distinctUntilChanged().conflate().collect { request ->
                if (request == null) {
                    raster = null
                    rasterizer.displayed = null
                    return@collect
                }
                lastBeat = beat.next(lastBeat)
                // The history keeps growing on this thread, so the renderer gets a
                // copy of the stretch it draws; recorded laps never change.
                val fields = lines.map { it.field }
                val slice = if (request.series === history) {
                    history.stableSlice(
                        max(0, history.indexAtOrBefore(request.from)),
                        history.indexAtOrBefore(request.to) + 1,
                        fields,
                    )
                } else {
                    request.series
                }
                val result = rasterLock.withLock {
                    withContext(Dispatchers.Default) {
                        rasterizer.render(request, slice, lines, spec.range, GAP_SECONDS) { !job.isActive }
                    }
                }
                beat.done(lastBeat) {
                    if (result != null) {
                        rasterizer.displayed = result
                        raster = result
                    }
                }
            }
        }
    }

    // What the axes draw, as values that only change when the axes do.
    val timeRange = remember(spec, window) {
        derivedStateOf(structuralEqualityPolicy()) { raster?.let { it.yMin to it.yMax } }
    }
    val lapAxis = remember(spec, window) {
        derivedStateOf(structuralEqualityPolicy()) { lapRaster?.let { LapAxis(it.yMin, it.yMax, it.request.trackLength) } }
    }
    NeedYGutter(spec.id, labelPaint) {
        val overlay = spec.lapOverlay
        when {
            window.isDistance -> lapAxis.value?.let { axis -> yTicks(spec, axis.yMin, axis.yMax).map(spec.tick) }
            window.isSpan && overlay != null -> overlayLeftLabels(overlay, overlay.data.value.lapsFor(window))
            else -> timeRange.value?.let { (min, max) -> yTicks(spec, min, max).map(spec.tick) }
        } ?: emptyList()
    }

    Column(modifier.padding(top = 4.dp, bottom = 2.dp)) {
        // One row: the title, this chart's window, then the values at the read
        // point, or the newest ones, each naming its series; tapping one hides its line.
        ChartHeader(
            title = spec.title,
            pill = { narrow ->
                val lap = if (window == GraphWindow.SELECTED) graphs.comparisonLap(spec.family, window, spec.windowId) else 0
                windowPillText(window, narrow, lap, graphs.secondaryLabels?.dateB)
            },
            emphasised = overridden,
            pillDescription = "Chart window",
            onPill = onWindow,
            board = board,
            id = spec.id,
            modifier = Modifier.padding(horizontal = HEADER_INSET_DP.dp),
            tokens = {
                val tokens = if (window.isDistance) {
                    lapTokens(spec, lapFrame(store, graphs, spec.family, window, spec.windowId, right.value), clock.inspectDistance, shown())
                } else {
                    history.version
                    val series = if (window.isSpan) graphs.spanSeries(spec.family, window) else history
                    val inspectTime = clock.inspect
                    val at = inspectTime ?: right.value.takeIf { it.isFinite() } ?: Double.POSITIVE_INFINITY
                    val overlayTokens = spec.lapOverlay?.let { overlay ->
                        val laps = overlay.data.value.lapsFor(window)
                        // The lap being read: the one under the finger, else the last completed.
                        val lap = laps.lastOrNull { it.startTime <= at && (inspectTime == null || at < it.endTime) } ?: laps.lastOrNull()
                        lap?.let { overlay.readout(it) }
                    } ?: emptyList()
                    val index = series.indexAtOrBefore(at)
                    if (index < 0) {
                        overlayTokens
                    } else {
                        overlayTokens + spec.readout(FloatArray(spec.series.size) { series.value(spec.series[it].field, index) * spec.series[it].scale }, shown())
                    }
                }
                tokens.map { if (it.key != null && hidden["${spec.title}/${it.key}"] == true) it.copy(hidden = true) else it }
            },
            onToggle = { label ->
                val key = "${spec.title}/$label"
                hidden[key] = hidden[key] != true
            },
        )
        Box(
            Modifier
                .fillMaxWidth()
                .weight(1f)
                .padding(start = PLOT_START_INSET_DP.dp, end = HEADER_INSET_DP.dp)
                .pointerInput(history, window) {
                    val rightGutter = rightGutterDp(spec).dp.toPx()
                    // Press and drag to read the values; letting go follows the clock again.
                    awaitEachGesture {
                        val down = awaitFirstDown(requireUnconsumed = false)
                        fun inspectAt(px: Float) {
                            val gutter = yGutter.px
                            val span = (size.width - gutter - rightGutter).coerceAtLeast(1f)
                            val fraction = ((px - gutter) / span).coerceIn(0f, 1f).toDouble()
                            val edge = right.value
                            when {
                                window.isDistance ->
                                    clock.inspectDistance = fraction * lapFrame(store, graphs, spec.family, window, spec.windowId, edge).trackLength
                                !edge.isFinite() -> return
                                window.isSpan -> {
                                    val from = graphs.spanStart(window, graphs.spanSeries(spec.family, window))
                                    if (from.isFinite() && edge > from) clock.inspect = from + fraction * (edge - from)
                                }
                                else -> clock.inspect = edge - windowSeconds + fraction * windowSeconds
                            }
                        }
                        inspectAt(down.position.x)
                        try {
                            while (true) {
                                val event = awaitPointerEvent()
                                val change = event.changes.firstOrNull { it.id == down.id } ?: break
                                if (!change.pressed) break
                                inspectAt(change.position.x)
                                change.consume()
                            }
                        } finally {
                            clock.inspect = null
                            clock.inspectDistance = null
                        }
                    }
                }
                .onSizeChanged { boxSize = it },
        ) {
            // Two layers: the plot, redrawn as the data and window move, and the
            // read point over it, redrawn as the finger moves. Reading values
            // never re-records the axes, labels and lines beneath it. A span's
            // plot changes only every few seconds, so it is also kept as a texture.
            // Each layer reads only what it shows: the axes their range and scale,
            // the lines their raster and the window's edge, the read point
            // nothing until a finger is down. A sample that changes none of
            // these redraws nothing.
            fun DrawScope.plot(layer: PlotLayer) {
                val overlay = layer == PlotLayer.OVERLAY
                val inspect = if (overlay) (if (window.isDistance) clock.inspectDistance else clock.inspect) ?: return else null
                // Only the lines read the raster: a new one must not redraw the cached axes.
                val lines = layer == PlotLayer.LINES
                when {
                    window.isDistance -> {
                        val frame = if (overlay) lapFrame(store, graphs, spec.family, window, spec.windowId, right.value) else null
                        drawLapPlot(spec, frame, if (lines) lapRaster else null, lapAxis.value, inspect, shown(), showXAxis, style, layer)
                    }
                    window.isSpan -> {
                        val series = graphs.spanSeries(spec.family, window)
                        val from = graphs.spanStart(window, series)
                        val laps = if (layer == PlotLayer.AXES) graphs.lapStarts(spec.family) else emptyList()
                        val overlayLaps = if (overlay) null else spec.lapOverlay?.data?.value?.lapsFor(window)
                        drawPlot(
                            spec, if (lines) raster else null, timeRange.value, series, from, right.value, inspect, shown(),
                            showXAxis, style, laps, layer, overlayLaps, { hidden["${spec.title}/$it"] == true },
                        )
                    }
                    // A time window's axes do not move with it: only its labels below do.
                    layer == PlotLayer.AXES -> drawTimeAxes(spec, timeRange.value, showXAxis, style)
                    else -> {
                        val edge = right.value
                        drawPlot(spec, if (lines) raster else null, timeRange.value, history, edge - windowSeconds, edge, inspect, shown(), showXAxis, style, null, layer)
                    }
                }
            }
            Spacer(Modifier.fillMaxSize().staticLayer().drawBehind { plot(PlotLayer.AXES) })
            Spacer(Modifier.fillMaxSize().graphicsLayer().drawBehind { plot(PlotLayer.LINES) })
            Spacer(Modifier.fillMaxSize().graphicsLayer().drawBehind { plot(PlotLayer.OVERLAY) })
        }
    }
}

/**
 * A chart's header: one low row that never wraps, so every plot on a tab
 * lines up. Its title, small, its window, then its values, painted by the
 * tab's [ReadoutBoard]. Below [NARROW_HEADER_DP] the window shows its short id.
 */
@Composable
private fun ChartHeader(
    title: String,
    pill: (narrow: Boolean) -> String,
    emphasised: Boolean,
    pillDescription: String,
    onPill: () -> Unit,
    board: ReadoutBoard,
    id: String,
    tokens: () -> List<HeaderToken>,
    /** Called with a tapped token's series label; null where tapping hides nothing. */
    onToggle: ((String) -> Unit)? = null,
    modifier: Modifier = Modifier,
) {
    BoxWithConstraints(modifier.fillMaxWidth()) {
        val narrow = maxWidth < NARROW_HEADER_DP.dp
        Row(
            // Kept as a texture: the values over it are painted by the tab's board.
            Modifier.fillMaxWidth().height(HEADER_HEIGHT_DP.dp).staticLayer(),
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                title,
                style = MaterialTheme.typography.labelMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            WindowPill(pill(narrow), emphasised, pillDescription, onPill)
            ReadoutSlot(board, id, tokens, onToggle, Modifier.weight(1f).fillMaxHeight())
        }
    }
}

/**
 * Where a chart's header values go: an empty space in the header, painted
 * by the tab's [ReadoutBoard] from [tokens]. A tap on a token passes its
 * series to [onToggle].
 */
@Composable
private fun ReadoutSlot(
    board: ReadoutBoard,
    id: String,
    tokens: () -> List<HeaderToken>,
    onToggle: ((String) -> Unit)?,
    modifier: Modifier,
) {
    val owner = remember { Any() }
    board.register(id, owner, tokens)
    DisposableEffect(board, id) { onDispose { board.unregister(id, owner) } }
    val toggle by rememberUpdatedState(onToggle)
    val taps = if (onToggle == null) Modifier else Modifier.pointerInput(board, id) {
        detectTapGestures { offset -> board.keyAt(id, owner, offset.x)?.let { toggle?.invoke(it) } }
    }
    Spacer(modifier.then(taps).onGloballyPositioned { board.place(id, owner, it) })
}

/**
 * The header tokens of a lap-mode chart: the current lap's values, each with
 * the comparison lap's value at the same point faded on its second line.
 */
private fun lapTokens(spec: ChartSpec, frame: LapFrame, inspect: Double?, shown: BooleanArray): List<HeaderToken> {
    val current = frame.current
    val currentIndex = when {
        current == null -> -1
        inspect != null -> current.indexAtDistance(inspect, frame.cutoff)
        else -> frame.lastIndex
    }
    val at = inspect ?: current?.takeIf { currentIndex >= 0 }?.distance?.get(currentIndex)?.toDouble()
    fun values(trace: LapTrace, index: Int) =
        FloatArray(spec.series.size) { trace.value(spec.series[it].field, index) * spec.series[it].scale }
    fun faded(color: Color) = if (color.isSpecified) color.copy(alpha = COMPARISON_ALPHA) else color
    val tokens = if (current != null && currentIndex >= 0) spec.readout(values(current, currentIndex), shown) else emptyList()
    val comparison = frame.comparison ?: return tokens
    val index = if (at != null) comparison.indexAtDistance(at) else -1
    if (index < 0) return tokens
    val compared = spec.readout(values(comparison, index), shown)
    // Only the comparison so far: its values, faded.
    if (tokens.isEmpty()) return compared.map { it.copy(color = faded(it.color)) }
    return tokens.mapIndexed { position, token ->
        val other = compared.getOrNull(position) ?: return@mapIndexed token
        token.copy(
            detail = if (token.name == null) "vs ${other.value}" else other.value,
            detailColor = faded(other.color),
        )
    }
}

/**
 * A tab's left gutter: as wide as the widest Y label on any of its charts
 * needs, so every plot on the tab lines up. In px; [fallback] until a chart has labels.
 */
@Stable
private class YGutter(private val fallback: Float) {
    private val needs = mutableStateMapOf<String, Float>()
    val px: Float by derivedStateOf { needs.values.maxOrNull() ?: fallback }

    fun need(id: String, px: Float?) {
        if (px == null) needs.remove(id) else if (needs[id] != px) needs[id] = px
    }
}

private val LocalYGutter = compositionLocalOf<YGutter> { error("No Y gutter outside a charts tab") }

/** Claims room in the tab's gutter for the Y labels [labels] gives, while this chart is shown. */
@Composable
private fun NeedYGutter(id: String, paint: Paint, labels: () -> List<String>) {
    val gutter = LocalYGutter.current
    val gap = with(LocalDensity.current) { Y_LABEL_GAP_DP.dp.toPx() }
    val current by rememberUpdatedState(labels)
    LaunchedEffect(gutter, id, paint, gap) {
        snapshotFlow { current() }.distinctUntilChanged().collect { list ->
            gutter.need(id, list.maxOfOrNull { paint.measureText(it) }?.plus(gap))
        }
    }
    DisposableEffect(gutter, id) { onDispose { gutter.need(id, null) } }
}

/** A chart's Y ticks for [min]..[max]: its own, else even steps, thinned. */
private fun yTicks(spec: ChartSpec, min: Double, max: Double): List<Double> =
    sparseTicks(spec.ticks?.invoke(min, max) ?: List(Y_TICKS) { min + (max - min) * it / (Y_TICKS - 1) })

/** The overlay's lines, as shares of its 0-1 scale. */
private val OVERLAY_TICKS = sparseTicks(QUARTER_TICKS)

/** The overlay's left labels: its first axis's, for [laps]. */
private fun overlayLeftLabels(overlay: LapOverlay, laps: List<TrendLap>): List<String> {
    val axis = overlay.axes.first()
    val (min, max) = axis.range(laps)
    return OVERLAY_TICKS.map { axis.format(min + it * (max - min)) }
}

/** A per-lap trend's Y ticks for [min]..[max]. */
private fun trendTicks(min: Double, max: Double): List<Double> = sparseTicks(niceTicks(min, max, Y_TICKS_BEFORE_THINNING))

/** The plot beneath, or the read point drawn over it. */
/**
 * A chart's plot in three layers, each redrawn only when what it shows
 * changes: the axes (kept as a texture), the lines, and the read point.
 */
private enum class PlotLayer { AXES, LINES, OVERLAY }

/** Colours and paints a plot draws with. */
private class PlotStyle(
    val grid: Color,
    val label: Color,
    val crosshair: Color,
    /** The read point's label: M3's plain-tooltip colours. */
    val tipFill: Color,
    val tipInk: Color,
    val labelPaint: Paint,
    val emptyPaint: Paint,
    val gutter: YGutter,
)

/** The plot's frame: where the axes are, and the y scale. */
private class PlotArea(val left: Float, val top: Float, val right: Float, val bottom: Float, val yMin: Double, val yMax: Double) {
    private val ySpan = (yMax - yMin).takeIf { it > 0 } ?: 1.0

    fun yPx(value: Double) = (bottom - (value.coerceIn(yMin, yMax) - yMin) / ySpan * (bottom - top)).toFloat()
}

/** Room right of the plot for [spec]'s right-hand axes. */
private fun rightGutterDp(spec: ChartSpec): Float =
    maxOf(spec.rightAxes.size, (spec.lapOverlay?.axes?.size ?: 1) - 1) * spec.rightAxisDp

/** Plot bounds for this canvas, or null when it is too small to draw in. */
private fun DrawScope.plotBounds(showXAxis: Boolean, spec: ChartSpec, style: PlotStyle): FloatArray? {
    val left = style.gutter.px
    val right = size.width - rightGutterDp(spec) * density
    val top = PLOT_PAD_DP * density
    val bottom = size.height - (if (showXAxis) X_AXIS_DP * density else PLOT_PAD_DP * density)
    if (bottom <= top || right <= left) return null
    return floatArrayOf(left, top, right, bottom)
}

private fun DrawScope.drawEmpty(bounds: FloatArray, style: PlotStyle) {
    style.emptyPaint.color = style.label.toArgb()
    style.emptyPaint.textAlign = Paint.Align.CENTER
    drawContext.canvas.nativeCanvas.drawText("No data", (bounds[0] + bounds[2]) / 2f, (bounds[1] + bounds[3]) / 2f, style.emptyPaint)
}

/**
 * Grid and Y labels: the chart's own ticks, else five even steps as the
 * desktop's fixed ranges; then its guide lines.
 */
private fun DrawScope.drawYAxis(spec: ChartSpec, area: PlotArea, style: PlotStyle, overlayLaps: List<TrendLap>? = null) {
    val overlay = spec.lapOverlay
    if (overlay != null && overlayLaps != null) return drawOverlayAxes(overlay, overlayLaps, area, style, spec.rightAxisDp)
    val paint = style.labelPaint
    paint.color = style.label.toArgb()
    paint.textAlign = Paint.Align.RIGHT
    val metrics = paint.fontMetrics
    val centre = -(metrics.ascent + metrics.descent) / 2f
    val ticks = yTicks(spec, area.yMin, area.yMax)
    val canvas = drawContext.canvas.nativeCanvas
    for (value in ticks) {
        val y = area.yPx(value)
        drawLine(style.grid, Offset(area.left, y), Offset(area.right, y), 1f * density)
        paint.textAlign = Paint.Align.RIGHT
        paint.color = (spec.axisColor ?: style.label).toArgb()
        canvas.drawText(spec.tick(value), area.left - Y_LABEL_GAP_DP * density, y + centre, paint)
        // The same ticks for the series on their own scales, to the right.
        paint.textAlign = Paint.Align.LEFT
        spec.rightAxes.forEachIndexed { index, axis ->
            paint.color = axis.color.toArgb()
            canvas.drawText(axis.format(value), area.right + (4f + index * spec.rightAxisDp) * density, y + centre, paint)
        }
    }
    paint.color = style.label.toArgb()
    for (line in spec.refLines) {
        val y = area.yPx(line.value)
        val effect = if (line.dashed) PathEffect.dashPathEffect(floatArrayOf(4f * density, 4f * density)) else null
        drawLine(style.label.copy(alpha = 0.5f), Offset(area.left, y), Offset(area.right, y), 1f * density, pathEffect = effect)
    }
}

/** [ticks], or for a longer list [MAX_Y_LINES] evenly spaced from its first to its last. */
private fun sparseTicks(ticks: List<Double>): List<Double> {
    if (ticks.size <= MAX_Y_LINES + 1) return ticks
    val first = ticks.first()
    val last = ticks.last()
    return List(MAX_Y_LINES) { first + (last - first) * it / (MAX_Y_LINES - 1) }
}

/**
 * A label beneath the plot at each [step] from [first] up to [last], when
 * [labels], skipping those too close to the edges. The grid is horizontal only.
 */
private fun DrawScope.drawXGrid(area: PlotArea, first: Double, last: Double, step: Double, xPx: (Double) -> Float, format: (Double) -> String, style: PlotStyle, labels: Boolean) {
    val paint = style.labelPaint
    paint.textAlign = Paint.Align.CENTER
    val baseline = area.bottom + X_AXIS_DP * density - paint.fontMetrics.descent - 2f * density
    var tick = ceil(first / step) * step
    while (tick <= last) {
        val x = xPx(tick)
        if (labels && x > area.left + 12f * density && x < area.right - 12f * density) {
            drawContext.canvas.nativeCanvas.drawText(format(tick), x, baseline, paint)
        }
        tick += step
    }
}

/** The read point's label over the x axis, on a backing so it stays legible. */
private fun DrawScope.drawReadLabel(area: PlotArea, x: Float, text: String, style: PlotStyle) {
    val paint = style.labelPaint
    paint.textAlign = Paint.Align.CENTER
    val centre = x.coerceIn(area.left + 24f * density, area.right - 24f * density)
    val half = paint.measureText(text) / 2f + 4f * density
    val baseline = area.bottom + X_AXIS_DP * density - paint.fontMetrics.descent - 2f * density
    drawRoundRect(
        style.tipFill,
        topLeft = Offset(centre - half, area.bottom + 1f * density),
        size = Size(half * 2f, X_AXIS_DP * density - 2f * density),
        cornerRadius = CornerRadius(4f * density),
    )
    val previous = paint.color
    paint.color = style.tipInk.toArgb()
    drawContext.canvas.nativeCanvas.drawText(text, centre, baseline, paint)
    paint.color = previous
}

/**
 * [series] across session time [windowStart]..[right], its lines from
 * [raster] stretched onto this span. With [lapStarts] the axis marks each
 * lap's start with its number, as the desktop's lap spans; otherwise it reads
 * m:ss. Nothing here walks the samples: a frame costs the same for a 15 s
 * window as for a whole race.
 */
private fun DrawScope.drawPlot(
    spec: ChartSpec,
    raster: TraceRaster?,
    /** The raster's y range, which the axes follow; null before the first raster. */
    yRange: Pair<Double, Double>?,
    series: SampleSeries,
    windowStart: Double,
    right: Double,
    inspect: Double?,
    shown: BooleanArray,
    showXAxis: Boolean,
    style: PlotStyle,
    lapStarts: List<Pair<Int, Double>>?,
    layer: PlotLayer,
    /** The laps a per-lap overlay shows, or null without one. */
    overlayLaps: List<TrendLap>? = null,
    hidden: (String) -> Boolean = { false },
) {
    val bounds = plotBounds(showXAxis, spec, style) ?: return
    if (series.size == 0 || !right.isFinite() || !windowStart.isFinite() || right <= windowStart || yRange == null) {
        return if (layer == PlotLayer.AXES) drawEmpty(bounds, style) else Unit
    }
    val windowSeconds = right - windowStart
    // The axis follows the raster's range, so the lines and labels always agree.
    val area = PlotArea(bounds[0], bounds[1], bounds[2], bounds[3], yRange.first, yRange.second)
    val plotWidth = area.right - area.left
    fun xPx(time: Double) = (area.left + (time - windowStart) / windowSeconds * plotWidth).toFloat()

    if (layer == PlotLayer.AXES) {
        drawYAxis(spec, area, style, overlayLaps)
        if (lapStarts != null) drawLapStarts(area, windowStart, right, lapStarts, ::xPx, showXAxis, style)
    }
    // A time window's vertical grid and labels scroll with its lines.
    if (layer == PlotLayer.LINES && lapStarts == null) {
        val step = X_STEPS.firstOrNull { it / windowSeconds * plotWidth >= MIN_X_LABEL_SPACING_DP * density } ?: X_STEPS.last()
        drawXGrid(area, windowStart, right, step, ::xPx, { formatClock(it) }, style, showXAxis)
    }

    clipRect(area.left, 0f, area.right, size.height) {
        if (raster != null && layer == PlotLayer.LINES) {
            // The bitmap runs past the cursor: a recorded lap holds what is still to come.
            clipRect(area.left, 0f, xPx(right), size.height) {
                val destination = RectF(xPx(raster.from), area.top, xPx(raster.to), area.bottom)
                drawContext.canvas.nativeCanvas.drawBitmap(raster.bitmap, null, destination, RASTER_PAINT)
            }
        }
        val overlay = spec.lapOverlay
        if (overlay != null && overlayLaps != null && layer == PlotLayer.LINES) {
            drawOverlayLines(overlay, overlayLaps, area, ::xPx, hidden)
        }
        if (inspect != null) {
            val x = xPx(inspect)
            drawLine(style.crosshair, Offset(x, area.top), Offset(x, area.bottom), 1f * density)
            val index = series.indexAtOrBefore(inspect)
            if (index >= 0) spec.series.forEachIndexed { seriesIndex, line ->
                if (!shown[seriesIndex]) return@forEachIndexed
                val value = (series.value(line.field, index) * line.scale).toDouble()
                if (value.isFinite()) drawCircle(line.color, 3f * density, Offset(x, area.yPx(value)))
            }
        }
    }
    if (inspect != null && showXAxis) drawReadLabel(area, xPx(inspect), formatClock(inspect, tenths = true), style)
}

/** The overlay's quarter lines, labelled on the left by its first axis and on the right by the rest. */
private fun DrawScope.drawOverlayAxes(overlay: LapOverlay, laps: List<TrendLap>, area: PlotArea, style: PlotStyle, columnDp: Float) {
    val paint = style.labelPaint
    val metrics = paint.fontMetrics
    val centre = -(metrics.ascent + metrics.descent) / 2f
    val canvas = drawContext.canvas.nativeCanvas
    val ranges = overlay.axes.map { it.range(laps) }
    for (quarter in OVERLAY_TICKS) {
        val y = area.yPx(quarter)
        drawLine(style.grid, Offset(area.left, y), Offset(area.right, y), 1f * density)
        overlay.axes.forEachIndexed { index, axis ->
            val (min, max) = ranges[index]
            paint.color = (axis.color ?: style.label).toArgb()
            paint.textAlign = if (index == 0) Paint.Align.RIGHT else Paint.Align.LEFT
            val x = if (index == 0) area.left - Y_LABEL_GAP_DP * density else area.right + (4f + (index - 1) * columnDp) * density
            canvas.drawText(axis.format(min + quarter * (max - min)), x, y + centre, paint)
        }
    }
    paint.color = style.label.toArgb()
}

/** The overlay's per-lap lines, each lap's value at its end, with a dot on each. */
private fun DrawScope.drawOverlayLines(overlay: LapOverlay, laps: List<TrendLap>, area: PlotArea, xPx: (Double) -> Float, hidden: (String) -> Boolean) {
    val ranges = overlay.axes.map { it.range(laps) }
    val path = Path()
    for (series in overlay.series) {
        if (hidden(series.label)) continue
        val (min, max) = ranges[series.axis]
        val span = (max - min).takeIf { it > 0 } ?: 1.0
        path.reset()
        var joined = false
        val dots = ArrayList<Offset>()
        for (lap in laps) {
            val value = series.value(lap)
            if (value == null || !value.isFinite()) {
                joined = false
                continue
            }
            val point = Offset(xPx(lap.endTime), area.yPx((value - min) / span))
            if (joined) path.lineTo(point.x, point.y) else path.moveTo(point.x, point.y)
            joined = true
            dots += point
        }
        drawPath(path, series.color, style = Stroke(width = 1.5f * density, join = StrokeJoin.Round))
        for (dot in dots) drawCircle(series.color, LAP_DOT_RADIUS_DP * density, dot)
    }
}

/** A time window's grid and Y labels, which stay put as it scrolls. */
private fun DrawScope.drawTimeAxes(spec: ChartSpec, yRange: Pair<Double, Double>?, showXAxis: Boolean, style: PlotStyle) {
    val bounds = plotBounds(showXAxis, spec, style) ?: return
    if (yRange == null) return drawEmpty(bounds, style)
    drawYAxis(spec, PlotArea(bounds[0], bounds[1], bounds[2], bounds[3], yRange.first, yRange.second), style)
}

/** What a lap chart's axes show: its y range and the track's length. */
private data class LapAxis(val yMin: Double, val yMax: Double, val trackLength: Double)

/**
 * Each lap's start in view as a faint line, numbered beside it on the axis as
 * the desktop's lap spans; a number that would overlap the previous one is left out.
 */
private fun DrawScope.drawLapStarts(
    area: PlotArea,
    from: Double,
    to: Double,
    lapStarts: List<Pair<Int, Double>>,
    xPx: (Double) -> Float,
    showXAxis: Boolean,
    style: PlotStyle,
) {
    val paint = style.labelPaint
    paint.textAlign = Paint.Align.LEFT
    val baseline = area.bottom + X_AXIS_DP * density - paint.fontMetrics.descent - 2f * density
    var labelEnd = Float.NEGATIVE_INFINITY
    for ((lap, start) in lapStarts) {
        if (start < from || start > to) continue
        val x = xPx(start)
        drawLine(style.grid, Offset(x, area.top), Offset(x, area.bottom), 1f * density)
        if (!showXAxis) continue
        val text = lap.toString()
        val textX = x + LAP_LABEL_OFFSET_DP * density
        if (textX < labelEnd) continue
        val width = paint.measureText(text)
        if (textX + width > area.right) continue
        drawContext.canvas.nativeCanvas.drawText(text, textX, baseline, paint)
        labelEnd = textX + width + LAP_LABEL_GAP_DP * density
    }
}

/** One lap by distance across the track: the comparison lap faded beneath the current one. */
private fun DrawScope.drawLapPlot(
    spec: ChartSpec,
    /** The laps under the read point; needed by the read point only. */
    frame: LapFrame?,
    raster: LapRaster?,
    axis: LapAxis?,
    inspect: Double?,
    shown: BooleanArray,
    showXAxis: Boolean,
    style: PlotStyle,
    layer: PlotLayer,
) {
    val bounds = plotBounds(showXAxis, spec, style) ?: return
    if (axis == null) return if (layer == PlotLayer.AXES) drawEmpty(bounds, style) else Unit
    val current = frame?.current
    val comparison = frame?.comparison

    // The axis follows the raster's range, so the lines and labels always agree.
    val area = PlotArea(bounds[0], bounds[1], bounds[2], bounds[3], axis.yMin, axis.yMax)
    val plotWidth = area.right - area.left
    val length = axis.trackLength
    fun xPx(metres: Double) = (area.left + metres / length * plotWidth).toFloat()

    if (layer == PlotLayer.AXES) {
        drawYAxis(spec, area, style)
        val step = DISTANCE_STEPS.firstOrNull { it / length * plotWidth >= MIN_X_LABEL_SPACING_DP * density } ?: DISTANCE_STEPS.last()
        drawXGrid(area, 0.0, length, step, ::xPx, ::formatDistance, style, showXAxis)
    }

    clipRect(area.left, 0f, area.right, size.height) {
        if (layer == PlotLayer.LINES && raster != null) {
            val destination = RectF(area.left, area.top, area.right, area.bottom)
            drawContext.canvas.nativeCanvas.drawBitmap(raster.bitmap, null, destination, RASTER_PAINT)
        }

        if (inspect != null) {
            val x = xPx(inspect)
            drawLine(style.crosshair, Offset(x, area.top), Offset(x, area.bottom), 1f * density)
            listOfNotNull(current?.let { it to it.indexAtDistance(inspect, frame!!.cutoff) }, comparison?.let { it to it.indexAtDistance(inspect) })
                .forEach { (trace, index) ->
                    if (index < 0) return@forEach
                    spec.series.forEachIndexed { seriesIndex, series ->
                        if (!shown[seriesIndex]) return@forEachIndexed
                        val value = (trace.value(series.field, index) * series.scale).toDouble()
                        val faded = trace === comparison
                        val color = if (faded) series.color.copy(alpha = COMPARISON_ALPHA) else series.color
                        if (value.isFinite()) drawCircle(color, 3f * density, Offset(x, area.yPx(value)))
                    }
                }
        }
    }
    if (inspect != null && showXAxis) drawReadLabel(area, xPx(inspect), formatDistance(inspect), style)
}

/** The smallest of 60 s × 1.25ⁿ that holds [seconds]: a span's bitmap grows in these steps. */
private fun spanBucket(seconds: Double): Double {
    var bucket = SPAN_BASE_SECONDS
    while (bucket < seconds) bucket *= SPAN_HEADROOM
    return bucket
}

/** Lap distance as the desktop's axis writes it. */
private fun formatDistance(metres: Double): String = "${Math.round(metres)} m"

/** Session time as m:ss, or m:ss.s for a read point. */
private fun formatClock(seconds: Double, tenths: Boolean = false): String {
    val clamped = max(0.0, seconds)
    val minutes = floor(clamped / 60).toInt()
    val rest = clamped - minutes * 60
    return if (tenths) {
        String.format(Locale.US, "%d:%04.1f", minutes, floor(rest * 10) / 10)
    } else {
        String.format(Locale.US, "%d:%02d", minutes, floor(rest).toInt())
    }
}
