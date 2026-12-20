package com.nogoat.tracknrace.pages

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.text.withStyle
import com.nogoat.tracknrace.FileAColor
import com.nogoat.tracknrace.FileBColor
import com.nogoat.tracknrace.FileLabels

/**
 * The second-file comparison's file switch (Timing 4, Tyres 4, Drivers 2):
 * Strategy's segmented button, one segment per file, each the file's date in
 * its colour and an optional detail after it. [selected] 0 is file A, 1 file B.
 */
@Composable
internal fun FileSwitch(
    labels: FileLabels,
    selected: Int,
    onSelect: (Int) -> Unit,
    modifier: Modifier = Modifier,
    detailA: String? = null,
    detailB: String? = null,
) {
    val muted = MaterialTheme.colorScheme.onSurfaceVariant
    SingleChoiceSegmentedButtonRow(modifier) {
        // Index 0 is the recording, 1 the compared file; shown in label order, so
        // while a race file B leads the compared file (A) is the first segment.
        val files = listOf(0 to Triple(labels.dateA, FileAColor, detailA), 1 to Triple(labels.dateB, FileBColor, detailB))
        (if (com.nogoat.tracknrace.FilesSwap.swapped) files.reversed() else files).forEachIndexed { position, (index, file) ->
            val (date, color, detail) = file
            SegmentedButton(
                selected = selected == index,
                onClick = { onSelect(index) },
                shape = SegmentedButtonDefaults.itemShape(position, 2),
            ) {
                Text(
                    buildAnnotatedString {
                        withStyle(SpanStyle(color = color, fontWeight = FontWeight.Medium)) { append(date) }
                        if (!detail.isNullOrEmpty()) withStyle(SpanStyle(color = muted, fontWeight = FontWeight.Normal)) { append("  $detail") }
                    },
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
    }
}

/** "NOR P4": the car a file follows, by code and position, for a file switch segment. */
internal fun followedDetail(store: com.nogoat.tracknrace.TelemetryStore): String? {
    val code = store.selectedDriverName?.trim()?.split(Regex("\\s+"))?.lastOrNull()?.take(3)?.uppercase() ?: return null
    val position = store.timing.cars.firstOrNull { it.index == store.selectedDriverIndex }?.position?.takeIf { it > 0 }
    return if (position != null) "$code P$position" else code
}
