package com.nogoat.tracknrace.pages

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.gestures.drag
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.FilledIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.MutableDoubleState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableDoubleStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.unit.dp
import com.nogoat.tracknrace.FileAColor
import com.nogoat.tracknrace.FileBColor
import com.nogoat.tracknrace.FileLabels
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.material3.CircularProgressIndicator
import com.nogoat.tracknrace.MergedTimeline
import com.nogoat.tracknrace.R
import com.nogoat.tracknrace.SecondaryState
import com.nogoat.tracknrace.TelemetryStore
import kotlin.math.floor

// Player 1 and 1b: with a second file open, one transport plays both on the
// lap-synced timeline libtnrp builds (each merged lap as long as the slower
// file's). The bar shows laps, not session time; ‹ › step a lap; the clock is
// the time into the lap; and a row under the strip names both files.

/** The row naming both files, under the strip (Player 1b) and in the open player. */
internal val FilesRowHeight = 28.dp

/** Seconds on the merged timeline, sampled on the frame clock; read only while drawing. */
@Composable
private fun rememberMergedPosition(store: TelemetryStore, held: () -> Boolean = { false }): MutableDoubleState {
    val position = remember { mutableDoubleStateOf(0.0) }
    LaunchedEffect(store) {
        while (true) {
            withFrameNanos { }
            val now = store.latestTransport().mergedTime.takeIf { it.isFinite() } ?: continue
            if (!held() && now != position.doubleValue) position.doubleValue = now
        }
    }
    return position
}

/** "0:09.0": time into a lap. */
private fun lapClock(seconds: Double): String {
    val tenths = floor(seconds.coerceAtLeast(0.0) * 10).toLong()
    return "%d:%02d.%d".format(tenths / 600, tenths / 10 % 60, tenths % 10)
}

private fun lapTimeText(milliseconds: Int?): String =
    if (milliseconds == null || milliseconds <= 0) "—"
    else "%d:%02d.%03d".format(milliseconds / 60_000, milliseconds / 1_000 % 60, milliseconds % 1_000)

/**
 * Each merged lap a segment with a 1 dp gap, as wide as it lasts: laps played
 * in the primary colour, laps still to come in the track colour, and laps only
 * one file has darker (hatched when [hatch]).
 */
private fun androidx.compose.ui.graphics.drawscope.DrawScope.drawLaps(
    timeline: MergedTimeline,
    at: Double,
    top: Float,
    height: Float,
    played: androidx.compose.ui.graphics.Color,
    upcoming: androidx.compose.ui.graphics.Color,
    single: androidx.compose.ui.graphics.Color,
    hatch: Boolean,
    edge: Float = 0f,
) {
    val span = size.width - 2 * edge
    if (timeline.total <= 0 || span <= 0) return
    val gap = 1.dp.toPx()
    for (segment in timeline.segments) {
        val left = edge + (segment.start / timeline.total * span).toFloat()
        val right = edge + (segment.end / timeline.total * span).toFloat() - gap
        if (right <= left) continue
        // A compare-only file never plays, so its absence is not a gap.
        val both = timeline.compareOnly != null || (segment.hasA && segment.hasB)
        val done = segment.end <= at
        val color = when {
            done -> played
            both -> upcoming
            else -> single
        }
        drawRect(color, Offset(left, top), Size(right - left, height))
        if (!both && !done && hatch) {
            clipRect(left, top, right, top + height) {
                val step = 4.dp.toPx()
                var x = left - height
                while (x < right) {
                    drawLine(upcoming, Offset(x, top + height), Offset(x + height, top), 1.dp.toPx())
                    x += step
                }
            }
        }
        // The lap being played, up to the playhead.
        if (!done && segment.start < at) {
            val to = edge + (at / timeline.total * span).toFloat()
            drawRect(played, Offset(left, top), Size((to - left).coerceIn(0f, right - left), height))
        }
    }
}

/** The closed player with two files: the strip split into laps, then the row naming both files. */
@Composable
internal fun MergedPlayerStrip(
    store: TelemetryStore,
    secondary: SecondaryState,
    onPlay: () -> Unit,
    onPause: () -> Unit,
    onOpen: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val timeline = secondary.timeline ?: return
    val colors = MaterialTheme.colorScheme
    val position = rememberMergedPosition(store)
    val playing = store.transportPlaying
    val label = MaterialTheme.typography.labelMedium
    val lap = timeline.lapAt(position.doubleValue)
    Column(modifier.fillMaxWidth()) {
        Row(
            Modifier
                .fillMaxWidth()
                .height(PlayerStripHeight)
                .background(colors.surfaceContainer)
                .clickable(onClickLabel = "Show player", onClick = onOpen)
                .drawBehind {
                    drawLaps(
                        timeline, position.doubleValue, 0f, 2.dp.toPx(),
                        played = colors.primary, upcoming = colors.surfaceContainerHighest,
                        single = colors.surfaceContainerHigh, hatch = false,
                    )
                }
                .padding(start = 4.dp, end = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(
                Modifier
                    .size(PlayerStripHeight)
                    .clip(CircleShape)
                    .clickable(onClickLabel = if (playing) "Pause" else "Play", onClick = if (playing) onPause else onPlay),
                contentAlignment = Alignment.Center,
            ) {
                Icon(
                    painterResource(if (playing) R.drawable.ic_pause else R.drawable.ic_play),
                    contentDescription = if (playing) "Pause" else "Play",
                    tint = colors.primary,
                    modifier = Modifier.size(18.dp),
                )
            }
            Spacer(Modifier.width(4.dp))
            Text(if (lap > 0) "Lap $lap" else "Start", style = label, color = colors.onSurface, maxLines = 1)
            Text(" of ${timeline.lastLap}", style = label, color = colors.outline, maxLines = 1)
            Spacer(Modifier.weight(1f))
            Readout(
                runs = {
                    val segment = timeline.segmentAt(position.doubleValue)
                    val into = segment?.let { position.doubleValue - it.start } ?: 0.0
                    listOf(
                        ReadoutRun(lapClock(into), colors.onSurfaceVariant, bold = false),
                        ReadoutRun(" / ${lapClock(segment?.duration ?: 0.0)}", colors.outline, bold = false),
                    )
                },
                style = label.copy(fontFeatureSettings = "tnum"),
                modifier = Modifier.width(120.dp),
                alignEnd = true,
            )
            Icon(
                painterResource(R.drawable.ic_expand_more),
                contentDescription = null,
                tint = colors.onSurfaceVariant,
                modifier = Modifier.padding(start = 8.dp).size(20.dp).graphicsLayer { rotationZ = 180f },
            )
        }
        FilesRow(store, secondary, lap, Modifier.fillMaxWidth().height(FilesRowHeight).background(colors.surfaceContainer))
    }
}

/** Each file's date in its colour, its followed driver and its time for the lap being played. */
@Composable
internal fun FilesRow(store: TelemetryStore, secondary: SecondaryState, lap: Int, modifier: Modifier) {
    // Compare 2: while B opens, its chip shows here at once, loading.
    val loadingLabels = secondary.pendingLabels?.takeIf { secondary.loading }
    if (loadingLabels != null) {
        LoadingFilesRow(store, loadingLabels, lap, modifier)
        return
    }
    val labels = secondary.labels ?: return
    val colors = MaterialTheme.colorScheme
    val style = MaterialTheme.typography.labelMedium.copy(fontFeatureSettings = "tnum")
    fun side(date: String, color: androidx.compose.ui.graphics.Color, driver: String?, lapMs: Int?) = buildAnnotatedString {
        withStyle(SpanStyle(color = color, fontWeight = FontWeight.Medium)) { append(date) }
        withStyle(SpanStyle(color = colors.onSurfaceVariant)) {
            if (driver != null) append(" $driver")
            append(" · ${lapTimeText(lapMs)}")
        }
    }
    val lapA = store.playbackCatalog.laps.firstOrNull { it.lapNumber == lap }?.lapTimeMs
    val lapB = secondary.store.playbackCatalog.laps.firstOrNull { it.lapNumber == lap }?.lapTimeMs
    Row(modifier.padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically) {
        val sideA = side(labels.dateA, FileAColor, driverCode(store.selectedDriverName), lapA)
        val sideB = side(labels.dateB, FileBColor, driverCode(secondary.store.selectedDriverName), lapB)
        // In label order: while a race file B leads, the compared file (A) is on the left.
        val (left, right) = if (com.nogoat.tracknrace.FilesSwap.swapped) sideB to sideA else sideA to sideB
        Text(left, Modifier.weight(1f), style = style, maxLines = 1, overflow = TextOverflow.Ellipsis)
        Text(right, style = style, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

/** A's side as usual; B's date with a spinner and "Lining up laps", and an orange bar moving along the bottom. */
@Composable
private fun LoadingFilesRow(store: TelemetryStore, labels: FileLabels, lap: Int, modifier: Modifier) {
    val colors = MaterialTheme.colorScheme
    val style = MaterialTheme.typography.labelMedium.copy(fontFeatureSettings = "tnum")
    val lapA = store.playbackCatalog.laps.firstOrNull { it.lapNumber == lap }?.lapTimeMs
    val sideA = buildAnnotatedString {
        withStyle(SpanStyle(color = FileAColor, fontWeight = FontWeight.Medium)) { append(labels.dateA) }
        withStyle(SpanStyle(color = colors.onSurfaceVariant)) {
            driverCode(store.selectedDriverName)?.let { append(" $it") }
            append(" · ${lapTimeText(lapA)}")
        }
    }
    val phase = rememberMovingBarPhase()
    Row(
        modifier
            .drawWithContent {
                drawContent()
                val line = 2.dp.toPx()
                drawMovingBar(phase(), FileBColor, size.height - line, line)
            }
            .padding(horizontal = 16.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(sideA, Modifier.weight(1f), style = style, maxLines = 1, overflow = TextOverflow.Ellipsis)
        CircularProgressIndicator(Modifier.size(12.dp), color = FileBColor, strokeWidth = 2.dp)
        Spacer(Modifier.width(6.dp))
        Text(labels.dateB, style = style.copy(fontWeight = FontWeight.Medium), color = FileBColor, maxLines = 1)
        Spacer(Modifier.width(6.dp))
        Text("Lining up laps", style = style.copy(fontWeight = FontWeight.Medium), color = colors.onSurfaceVariant, maxLines = 1)
    }
}

/** "NOR" from "Lando NORRIS". */
private fun driverCode(name: String?): String? =
    name?.trim()?.split(Regex("\\s+"))?.lastOrNull()?.take(3)?.uppercase()?.takeIf { it.isNotEmpty() }

/**
 * The open player with two files (Player 1): the lap and the time into it,
 * the lap bar, then speed, ‹ previous lap, play, next lap › and close, and the
 * row naming both files.
 */
@Composable
internal fun MergedPlayerSheet(
    store: TelemetryStore,
    secondary: SecondaryState,
    onPlay: () -> Unit,
    onPause: () -> Unit,
    onSeek: (Double) -> Unit,
    onSpeed: (Float) -> Unit,
    onClose: () -> Unit,
    onHide: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val timeline = secondary.timeline ?: return
    val colors = MaterialTheme.colorScheme
    val playing = store.transportPlaying
    val speed = store.transportSpeed
    var dragging by remember { mutableStateOf(false) }
    val position = rememberMergedPosition(store) { dragging }
    var lapsOpen by remember { mutableStateOf(false) }
    var speedOpen by remember { mutableStateOf(false) }
    val lap = timeline.lapAt(position.doubleValue)
    val timeStyle = MaterialTheme.typography.labelMedium.copy(fontFeatureSettings = "tnum")

    fun seekTo(seconds: Double) {
        val clamped = seconds.coerceIn(0.0, timeline.total)
        position.doubleValue = clamped
        onSeek(clamped)
    }
    fun step(by: Int) {
        if (timeline.lead != "both") {
            // One file leads: its laps, which need not start at 1 (practice).
            val laps = timeline.laps
            val index = laps.indexOfFirst { it.lap == lap }
            val target = if (index < 0) laps.firstOrNull()?.takeIf { by > 0 } else laps.getOrNull((index + by).coerceIn(0, laps.size - 1))
            target?.let { seekTo(it.start) }
            return
        }
        val target = (if (lap <= 0 && by > 0) 1 else lap + by).coerceIn(1, timeline.lastLap)
        timeline.lapSegment(target)?.let { seekTo(it.start) }
    }

    Surface(
        modifier.pointerInput(Unit) {
            var travel = 0f
            detectVerticalDragGestures(
                onDragStart = { travel = 0f },
                onDragEnd = { if (travel > 32.dp.toPx()) onHide() },
            ) { change, amount ->
                travel += amount
                change.consume()
            }
        },
        shape = RoundedCornerShape(topStart = 16.dp, topEnd = 16.dp),
        color = colors.surfaceContainer,
        shadowElevation = 6.dp,
    ) {
        Column(Modifier.padding(start = 20.dp, end = 20.dp, top = 12.dp, bottom = 6.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Row(
                    Modifier
                        .weight(1f)
                        .clip(MaterialTheme.shapes.small)
                        .clickable(onClickLabel = "Go to lap") { lapsOpen = true },
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(if (lap > 0) "Lap $lap" else "Start", style = MaterialTheme.typography.labelLarge, color = colors.onSurface, maxLines = 1)
                    Text(" of ${timeline.lastLap}", style = MaterialTheme.typography.labelLarge, color = colors.outline, maxLines = 1)
                    Icon(painterResource(R.drawable.ic_expand_more), contentDescription = null, tint = colors.outline, modifier = Modifier.size(18.dp))
                }
                Readout(
                    runs = {
                        val segment = timeline.segmentAt(position.doubleValue)
                        val into = segment?.let { position.doubleValue - it.start } ?: 0.0
                        listOf(
                            ReadoutRun(lapClock(into), colors.onSurface, bold = false),
                            ReadoutRun(" / ${lapClock(segment?.duration ?: 0.0)}", colors.outline, bold = false),
                        )
                    },
                    style = timeStyle,
                    modifier = Modifier.width(120.dp),
                    alignEnd = true,
                )
            }
            LapBar(timeline, position, onDrag = { dragging = it }, onSeek = ::seekTo, modifier = Modifier.fillMaxWidth())
            Box(Modifier.fillMaxWidth().padding(top = 2.dp)) {
                Box(
                    Modifier
                        .align(Alignment.CenterStart)
                        .size(width = 56.dp, height = 48.dp)
                        .clickable(onClickLabel = "Playback speed") { speedOpen = true },
                    contentAlignment = Alignment.CenterStart,
                ) {
                    Text(
                        speedText(speed),
                        Modifier
                            .border(1.dp, colors.outlineVariant, RoundedCornerShape(8.dp))
                            .padding(horizontal = 12.dp, vertical = 6.dp),
                        style = MaterialTheme.typography.labelLarge.copy(fontFeatureSettings = "tnum"),
                        color = colors.onSurfaceVariant,
                        maxLines = 1,
                    )
                }
                Row(
                    Modifier.align(Alignment.Center),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(16.dp),
                ) {
                    IconButton(onClick = { step(-1) }, enabled = lap > 1) {
                        Icon(painterResource(R.drawable.ic_chevron_left), contentDescription = "Previous lap", tint = colors.onSurfaceVariant)
                    }
                    FilledIconButton(onClick = if (playing) onPause else onPlay, modifier = Modifier.size(52.dp)) {
                        Icon(painterResource(if (playing) R.drawable.ic_pause else R.drawable.ic_play), contentDescription = if (playing) "Pause" else "Play")
                    }
                    IconButton(onClick = { step(1) }, enabled = lap < timeline.lastLap) {
                        Icon(painterResource(R.drawable.ic_chevron_right), contentDescription = "Next lap", tint = colors.onSurfaceVariant)
                    }
                }
                IconButton(onClick = onClose, modifier = Modifier.align(Alignment.CenterEnd)) {
                    Icon(painterResource(R.drawable.ic_close), contentDescription = "Close recording", tint = colors.onSurfaceVariant)
                }
            }
            FilesRow(store, secondary, lap, Modifier.fillMaxWidth().height(FilesRowHeight))
        }
    }

    if (speedOpen) {
        SpeedDialog(
            speed = speed,
            onPick = {
                speedOpen = false
                onSpeed(it)
            },
            onDismiss = { speedOpen = false },
            speeds = listOf(0.25f, 0.5f, 1f, 2f, 4f),
        )
    }
    if (lapsOpen) {
        MergedLapDialog(timeline, store, secondary, lap, onPick = { segment ->
            lapsOpen = false
            seekTo(segment)
        }, onDismiss = { lapsOpen = false })
    }
}

private fun speedText(speed: Float): String =
    if (speed == floor(speed)) "${speed.toInt()}×" else "${speed}×"

/** The lap bar: dragging moves the thumb; letting go seeks the merged timeline. */
@Composable
private fun LapBar(
    timeline: MergedTimeline,
    position: MutableDoubleState,
    onDrag: (Boolean) -> Unit,
    onSeek: (Double) -> Unit,
    modifier: Modifier,
) {
    val colors = MaterialTheme.colorScheme
    var dragging by remember { mutableStateOf(false) }
    val inset = 6.dp
    Spacer(
        modifier
            .height(28.dp)
            .graphicsLayer()
            .semantics { contentDescription = "Playback position by lap" }
            .pointerInput(timeline) {
                val edge = inset.toPx()
                fun secondsAt(x: Float): Double {
                    val span = (size.width - 2 * edge).coerceAtLeast(1f)
                    return ((x - edge) / span).coerceIn(0f, 1f).toDouble() * timeline.total
                }
                awaitEachGesture {
                    val down = awaitFirstDown()
                    dragging = true
                    onDrag(true)
                    position.doubleValue = secondsAt(down.position.x)
                    down.consume()
                    drag(down.id) { change ->
                        position.doubleValue = secondsAt(change.position.x)
                        change.consume()
                    }
                    dragging = false
                    onDrag(false)
                    onSeek(position.doubleValue)
                }
            }
            .drawBehind {
                val edge = inset.toPx()
                val bar = 6.dp.toPx()
                val top = (size.height - bar) / 2
                drawLaps(
                    timeline, position.doubleValue, top, bar,
                    played = colors.primary, upcoming = colors.surfaceContainerHighest,
                    single = colors.surfaceContainerHigh, hatch = true, edge = edge,
                )
                val span = size.width - 2 * edge
                val x = edge + (position.doubleValue / timeline.total.coerceAtLeast(1e-6) * span).toFloat()
                drawCircle(colors.primary, (if (dragging) 8.dp else 6.dp).toPx(), Offset(x, size.height / 2))
            },
    )
}

/** Go to lap, with both files: each merged lap and each file's time for it. */
@Composable
private fun MergedLapDialog(
    timeline: MergedTimeline,
    store: TelemetryStore,
    secondary: SecondaryState,
    current: Int,
    onPick: (Double) -> Unit,
    onDismiss: () -> Unit,
) {
    val laps = timeline.laps
    val listState = rememberLazyListState(initialFirstVisibleItemIndex = laps.indexOfFirst { it.lap == current }.coerceAtLeast(0))
    val labels = secondary.labels
    val timesA = store.playbackCatalog.laps.associate { it.lapNumber to it.lapTimeMs }
    val timesB = secondary.store.playbackCatalog.laps.associate { it.lapNumber to it.lapTimeMs }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Go to lap") },
        text = {
            LazyColumn(Modifier.selectableGroup(), state = listState) {
                items(laps, key = { it.lap }) { segment ->
                    Row(
                        Modifier
                            .fillMaxWidth()
                            .height(52.dp)
                            .clip(MaterialTheme.shapes.small)
                            .selectable(selected = segment.lap == current, role = Role.RadioButton) { onPick(segment.start) },
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        RadioButton(selected = segment.lap == current, onClick = null)
                        Spacer(Modifier.width(12.dp))
                        Text("Lap ${segment.lap}", style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
                        Column(horizontalAlignment = Alignment.End) {
                            val mono = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace)
                            Text(lapTimeText(timesA[segment.lap].takeIf { segment.hasA }), style = mono, color = FileAColor.takeIf { labels != null } ?: MaterialTheme.colorScheme.onSurfaceVariant)
                            Text(lapTimeText(timesB[segment.lap].takeIf { segment.hasB }), style = mono, color = FileBColor)
                        }
                    }
                }
            }
        },
        confirmButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}
