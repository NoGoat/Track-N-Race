package com.nogoat.tracknrace.pages

import androidx.annotation.DrawableRes
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp

/** A recording being opened, as the Recordings list names it. */
@Immutable
internal data class OpeningRecording(val title: String, val line: String)

/**
 * The recording being opened, once the open has taken long enough to say so
 * (Open 1); null otherwise. Every page shows the loading page in its place.
 */
internal val LocalOpeningRecording = compositionLocalOf<OpeningRecording?> { null }

/** What a page without data is waiting for, which decides its words (Waiting 2). */
internal enum class WaitingSource { RECORDING, GAME, PC }

@Immutable
internal data class Waiting(val source: WaitingSource, val onItsWay: Boolean)

internal val LocalWaiting = compositionLocalOf { Waiting(WaitingSource.GAME, onItsWay = false) }

/**
 * The page area while a recording opens: the setup's morphing indicator,
 * "Reading the recording", and the recording's title and line.
 */
@Composable
internal fun RecordingLoadingPage(opening: OpeningRecording, modifier: Modifier = Modifier) {
    val colors = MaterialTheme.colorScheme
    Column(
        modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 32.dp, vertical = 24.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.Center,
    ) {
        MorphingIndicator()
        Spacer(Modifier.height(28.dp))
        Text("Reading the recording", style = MaterialTheme.typography.titleSmall, color = colors.primary)
        Text(
            opening.title,
            Modifier.padding(top = 8.dp),
            style = MaterialTheme.typography.titleLarge,
            color = colors.onSurface,
            textAlign = TextAlign.Center,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
        )
        if (opening.line.isNotEmpty()) {
            Text(
                opening.line,
                Modifier.padding(top = 4.dp),
                style = MaterialTheme.typography.bodyMedium,
                color = colors.onSurfaceVariant,
                textAlign = TextAlign.Center,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        }
    }
}

/** [content], or the loading page while a recording opens. */
@Composable
internal fun OpeningGate(content: @Composable () -> Unit) {
    val opening = LocalOpeningRecording.current
    if (opening != null) RecordingLoadingPage(opening) else content()
}

/**
 * A page with no data yet, in Analysis's empty-state layout: the morphing
 * indicator while data is on its way, the page's icon otherwise, then what it
 * waits for and what will appear.
 *
 * @param appears what will show, as the start of a sentence: "The running order appears".
 * @param data what the source sends: "timing data".
 */
@Composable
internal fun WaitingState(
    @DrawableRes icon: Int,
    appears: String,
    data: String,
    modifier: Modifier = Modifier,
) {
    val waiting = LocalWaiting.current
    val colors = MaterialTheme.colorScheme
    val title = when (waiting.source) {
        WaitingSource.RECORDING -> "Reading the recording"
        WaitingSource.GAME -> "Waiting for the game"
        WaitingSource.PC -> "Waiting for your PC"
    }
    val body = when (waiting.source) {
        WaitingSource.RECORDING -> "$appears as the recording is read."
        WaitingSource.GAME -> "$appears once the game sends $data."
        WaitingSource.PC -> "$appears once your PC sends $data."
    }
    Box(modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
        Column(
            Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 32.dp, vertical = 24.dp).widthIn(max = 360.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            if (waiting.onItsWay) {
                MorphingIndicator()
            } else {
                Icon(painterResource(icon), contentDescription = null, modifier = Modifier.size(48.dp), tint = colors.onSurfaceVariant)
            }
            Text(
                title,
                Modifier.padding(top = 24.dp),
                style = MaterialTheme.typography.titleMedium,
                color = colors.onSurface,
                textAlign = TextAlign.Center,
            )
            Text(
                body,
                Modifier.padding(top = 12.dp),
                style = MaterialTheme.typography.bodyMedium,
                color = colors.onSurfaceVariant,
                textAlign = TextAlign.Center,
            )
        }
    }
}

/** A moving bar's phase, 0 to 1, for [drawMovingBar]. */
@Composable
internal fun rememberMovingBarPhase(): () -> Float {
    val transition = rememberInfiniteTransition(label = "Moving bar")
    val phase by transition.animateFloat(
        initialValue = 0f,
        targetValue = 1f,
        animationSpec = infiniteRepeatable(tween(1400, easing = FastOutSlowInEasing)),
        label = "Phase",
    )
    return { phase }
}

/**
 * A bar 40% of the width sliding across [height] px at [top], as an
 * indeterminate progress line: from just off the left edge to past the right.
 */
internal fun DrawScope.drawMovingBar(phase: Float, color: Color, top: Float, height: Float) {
    val barWidth = size.width * 0.4f
    val x = -barWidth + phase * (size.width + barWidth)
    val left = x.coerceAtLeast(0f)
    val right = (x + barWidth).coerceAtMost(size.width)
    if (right > left) drawRect(color, Offset(left, top), Size(right - left, height))
}
