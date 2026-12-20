package com.nogoat.tracknrace

import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.Color
import org.json.JSONObject

/**
 * Analysis names file B's cars by car index plus this, so a lap keeps which
 * file it is from through Analysis's (driver, lap) keys; the controller sends
 * those requests to B's reader.
 */
internal const val FILE_B_DRIVER_BASE = 1000

/**
 * A race opened as file B against a non-race file A leads: the files swap
 * places, so the race plays as the recording and the other file is compared
 * with it, but each keeps the label it was opened with. While [swapped], the
 * recording is drawn and named as file B and the compared file as A
 * (TelemetryController sets it). Main thread.
 */
internal object FilesSwap {
    var swapped by mutableStateOf(false)
}

private val FileABlue = Color(0xff5794F2)
private val FileBOrange = Color(0xfff29a2e)

/**
 * The two files' colours, as the desktop's --file-a and --file-b; on their date
 * text only. FileAColor is the recording's, FileBColor the compared file's: they
 * trade while [FilesSwap.swapped], so each file keeps its own.
 */
internal val FileAColor: Color get() = if (FilesSwap.swapped) FileBOrange else FileABlue
internal val FileBColor: Color get() = if (FilesSwap.swapped) FileABlue else FileBOrange

/** The letter of the recording (true) or the compared file (false). */
internal fun fileLetter(recording: Boolean): String = if (recording != FilesSwap.swapped) "A" else "B"

/** One stretch of the lap-synced timeline (tnrp/MergedLapTimeline.h); [hasA]/[hasB]: that file plays in it. */
internal data class MergedSegment(
    val kind: String,
    val lap: Int,
    val start: Double,
    val duration: Double,
    val hasA: Boolean,
    val hasB: Boolean,
) {
    val end: Double get() = start + duration
}

/**
 * Both files on one timeline: each merged lap lasts as long as the slower
 * file's, built by libtnrp; the app only does arithmetic on it.
 */
internal data class MergedTimeline(
    val total: Double,
    val aLastLap: Int,
    val bLastLap: Int,
    val segments: List<MergedSegment>,
    /** Whose laps the timeline is made of: "both", "a" or "b" (session rules in tnrp/MergedLapTimeline.h). */
    val lead: String = "both",
    /**
     * "a" or "b": that file never plays (a race against a non-race session).
     * It sits at its final frame, and its laps are only Selected laps on the
     * graphs. Null when both play.
     */
    val compareOnly: String? = null,
) {
    /** File B never plays: its laps are Selected laps only, never B's matching lap. */
    val bCompareOnly: Boolean get() = compareOnly == "b"

    /** The last lap on the timeline: the longer race's, or the leader's when one file leads. */
    val lastLap: Int get() = if (lead == "both") maxOf(aLastLap, bLastLap) else laps.lastOrNull()?.lap ?: 0
    val laps: List<MergedSegment> get() = segments.filter { it.kind == "lap" }

    fun segmentAt(time: Double): MergedSegment? {
        if (segments.isEmpty()) return null
        val t = time.coerceIn(0.0, total)
        return segments.lastOrNull { it.start <= t } ?: segments.first()
    }

    /** The merged lap at [time], 0 before lap 1. */
    fun lapAt(time: Double): Int = segmentAt(time)?.takeIf { it.kind == "lap" }?.lap ?: 0

    fun lapSegment(lap: Int): MergedSegment? = segments.firstOrNull { it.kind == "lap" && it.lap == lap }

    companion object {
        fun parse(row: JSONObject): MergedTimeline? {
            val list = row.optJSONArray("segments") ?: return null
            val segments = (0 until list.length()).map { index ->
                val s = list.getJSONObject(index)
                MergedSegment(
                    kind = s.optString("kind"),
                    lap = s.optInt("lap_num"),
                    start = s.optDouble("start"),
                    duration = s.optDouble("duration"),
                    hasA = s.has("a") && !s.isNull("a"),
                    hasB = s.has("b") && !s.isNull("b"),
                )
            }
            if (segments.isEmpty()) return null
            val lead = row.optString("lead").takeIf { it == "a" || it == "b" } ?: "both"
            val compareOnly = row.optString("compare_only").takeIf { it == "a" || it == "b" }
            return MergedTimeline(row.optDouble("total"), row.optInt("a_last_lap"), row.optInt("b_last_lap"), segments, lead, compareOnly)
        }
    }
}

/** How the app names the two files: each one's date (and its time when both are from one day) and session. */
internal data class FileLabels(val dateA: String, val dateB: String, val sessionA: String, val sessionB: String) {
    companion object {
        fun of(nameA: String, nameB: String): FileLabels = try {
            val row = JSONObject(NativeTelemetry.nativeRecordingFileLabelsJson(nameA, nameB))
            FileLabels(row.optString("dateA"), row.optString("dateB"), row.optString("sessionA"), row.optString("sessionB"))
        } catch (_: Throwable) {
            FileLabels("File A", "File B", "", "")
        }
    }
}

/**
 * File B of the second-file comparison, as the app shows it: which file, the
 * lap-synced timeline, and B's rows in a store of their own, decoded exactly
 * as file A's. Main thread only.
 */
@Stable
internal class SecondaryState {
    /** B's rows, as A's arrive in the app's store. */
    val store = TelemetryStore()

    var file by mutableStateOf<RecordingFile?>(null)
        internal set
    var timeline by mutableStateOf<MergedTimeline?>(null)
        internal set
    var labels by mutableStateOf<FileLabels?>(null)
        internal set
    /** The car followed in B; -1 for its recorded player. */
    var driver by mutableIntStateOf(-1)
        internal set
    /** B's RPM axis top (16k/20k/24k from its recorded player's peak); 0 while none is open. */
    var rpmAxisMax by mutableIntStateOf(0)
        internal set
    /** B is loading. */
    var loading by mutableStateOf(false)
        internal set
    /** The file being opened as B, while [loading]. */
    var pending by mutableStateOf<RecordingFile?>(null)
        internal set
    /** How the files will be named once [pending] is open. */
    var pendingLabels by mutableStateOf<FileLabels?>(null)
        internal set

    /** The file row shows: B is open, or its chip is loading. */
    val rowShown: Boolean get() = open || (loading && pendingLabels != null)

    val open: Boolean get() = file != null && timeline != null
}
