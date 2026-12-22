package com.nogoat.tracknrace

import java.nio.ByteBuffer

internal class NativeTelemetry(
    private val listener: Listener,
) {
    interface Listener {
        fun onTelemetryRow(json: String)

        fun onTelemetryBinary(bytes: ByteArray)

        /**
         * A graph page's history read back from the session the engine keeps,
         * as a V6H1 payload ([V6HistoryDecoder]). [payload] is the engine's
         * memory, valid only until this returns.
         */
        fun onTelemetryHistory(payload: ByteBuffer)

        /**
         * One tick of file B's rows (the second-file comparison), on the
         * stream's thread: newline-joined JSON rows and packed hot rows. A
         * [flush] restates B at a jump: [lapNum] started at [lapStart].
         */
        fun onSecondaryBatch(json: String, binary: ByteArray?, flush: Boolean, lapNum: Int, lapStart: Float, time: Float) {}
    }

    companion object {
        init {
            System.loadLibrary("tracknrace_android")
        }

        /** The record field tables (tnrp/BinaryRows.h recordSchemaJson), for [RecordSchema]. */
        @JvmStatic
        external fun nativeRecordSchemaJson(): String

        /** Analysis map layer colours (tnrp/AnalysisMapPaint.h): {"dark":…,"light":…}, for the map legends. */
        @JvmStatic
        external fun nativeAnalysisMapPaletteJson(): String

        /**
         * Two files' table rows (tnrp/RowPairing.h): for each target, the index
         * of the nearest ascending key, -1 outside the keys (past the last by
         * more than [lag]).
         */
        @JvmStatic
        external fun nativeNearestRowIndices(keys: DoubleArray, targets: DoubleArray, lag: Double): IntArray

        /** Both files' rows in key order (tnrp/RowPairing.h): i for A's row i, -(j + 1) for B's row j. */
        @JvmStatic
        external fun nativeInterleaveRows(aKeys: DoubleArray, bKeys: DoubleArray): IntArray

        /** Self-update service base URL (tnrp/Updates.h); TNR_UPDATE_ENDPOINT overrides it. */
        @JvmStatic
        external fun nativeUpdateServiceUrl(): String

        /** True when a day has passed since [sinceMs] (0 = never): Remind me later and the GitHub fallback wait this long. */
        @JvmStatic
        external fun nativeUpdateQuietPeriodOver(nowMs: Long, sinceMs: Long): Boolean

        /** "/v1/check?…" for one install, appended to [nativeUpdateServiceUrl]. */
        @JvmStatic
        external fun nativeUpdateCheckPath(product: String, os: String, arch: String, format: String,
                                           currentVersion: String): String

        /** "/v1/install?…&to=…": POSTed to [nativeUpdateServiceUrl] on Restart to update, so the update is counted. */
        @JvmStatic
        external fun nativeUpdateInstallPath(product: String, os: String, arch: String, format: String,
                                             currentVersion: String, version: String): String

        /** Verifies the service's signed manifest and picks this install's file: {"status","version","url",…}. */
        @JvmStatic
        external fun nativeUpdateEvaluateJson(response: String, product: String, os: String, arch: String,
                                              format: String, currentVersion: String): String

        /** 1 / 0 / -1 by semantic versioning; 2 when either is not a version. */
        @JvmStatic
        external fun nativeUpdateCompareVersions(left: String, right: String): Int

        /** {"dateA","dateB","sessionA","sessionB"} read from two recordings' file names; fileB may be "". */
        @JvmStatic
        external fun nativeRecordingFileLabelsJson(fileA: String, fileB: String): String

        /** "" when the file matches the signed size and SHA-512. Reads the whole file: call off the main thread. */
        @JvmStatic
        external fun nativeUpdateVerifyFile(path: String, sha512: String, size: Long): String

        /**
         * A recording's details read from its index without loading it, as
         * JSON: protocol, trackName, sessionName, sessionType, startTime (ms),
         * duration (s) and drivers. Null for V1–V3 files or an unreadable one.
         */
        @JvmStatic
        external fun nativeSummarize(path: String): String?

        /**
         * Exports the recording at [path] as Parquet tables into a new
         * "<recording>_parquet" folder inside [destDir]. Blocking; call it off
         * the main thread. JSON: {"ok":true,"folder":...} or {"ok":false,"error":...}.
         */
        @JvmStatic
        external fun nativeExportParquet(path: String, destDir: String): String
    }

    /**
     * Listens for the game on [port], copying every datagram unchanged to
     * [forwardTargets]; an error message, or null when the listener is bound.
     */
    fun start(port: Int, forwardTargets: List<UdpForwardTarget> = emptyList()): String? = nativeStart(
        port,
        Array(forwardTargets.size) { forwardTargets[it].address },
        IntArray(forwardTargets.size) { forwardTargets[it].port },
    )

    /**
     * Rebinds the running listener to [port] and [forwardTargets] without
     * ending its session; an error message, or null when it is bound.
     */
    fun restartUdp(port: Int, forwardTargets: List<UdpForwardTarget>): String? = nativeRestartUdp(
        port,
        Array(forwardTargets.size) { forwardTargets[it].address },
        IntArray(forwardTargets.size) { forwardTargets[it].port },
    )

    fun stop() = nativeStop()

    fun setRecording(enabled: Boolean, outputDirectory: String) {
        nativeSetRecording(enabled, outputDirectory)
    }

    /** Which finished recordings are deleted ([DiscardRule.key]); applies to the one in progress too. */
    fun setRecordingDiscard(rule: String, minimumSeconds: Int) = nativeSetRecordingDiscard(rule, minimumSeconds)

    /** Keeps [path], about to be opened, whatever that rule says; called before [stop]. */
    fun keepRecording(path: String) = nativeKeepRecording(path)

    // ── A recording played on the phone ─────────────────────────────────────
    // The same engine as the desktop, with no UDP listener; stop() closes it.

    /** Loads [path] paused at its start; an error message, or null when it opened. */
    fun openRecording(path: String): String? = nativeOpenRecording(path)

    fun play() = nativePlay()

    fun pause() = nativePause()

    /** Marks [requestId] as the newest seek, so an older one still running gives way. */
    fun requestSeek(requestId: Long) = nativeRequestSeek(requestId)

    /** Moves to [fraction] of the recording; slow, so called off the UI thread. */
    fun seek(fraction: Float, requestId: Long) = nativeSeek(fraction, requestId)

    fun setSpeed(speed: Float) = nativeSetSpeed(speed)

    fun setDriver(index: Int) = nativeSetDriver(index)

    /** The open page's row families and V6 fields; their current values are restated. */
    fun setRequirements(streamMask: Int, v6Types: IntArray) = nativeSetRequirements(streamMask, v6Types)

    /** While listening for the game: whether the Strategy snapshot is streamed. */
    fun setLiveStrategy(enabled: Boolean) = nativeSetLiveStrategy(enabled)

    /**
     * While listening for the game: the open graph page's row families
     * ([rowMask] of [DataRow]s, 0 for none) are streamed, and their history is
     * read back from the session the engine keeps, [windowSeconds] behind now
     * or all of it when negative. It arrives at [Listener.onTelemetryHistory].
     */
    fun setLiveHistory(rowMask: Int, windowSeconds: Float) = nativeSetLiveHistory(rowMask, windowSeconds)

    /**
     * A paired phone's lap_delta data for the open recording, or null. Each
     * lap's driver is a car index, -1 the selected driver.
     */
    fun lapDelta(currentLap: Int, comparisonLap: Int, sectorDelta: Boolean, currentDriver: Int, comparisonDriver: Int): String? =
        nativeLapDelta(currentLap, comparisonLap, sectorDelta, currentDriver, comparisonDriver)

    /**
     * A paired phone's lap_data data for the open recording, or null. For
     * Charts, which draw no map, the lap is read from the recording's columns
     * and carries no positions. [driver] is a car index, -1 the selected driver.
     */
    fun lapData(lapNumber: Int, channels: Array<String>, forCharts: Boolean, driver: Int): String? =
        nativeLapData(lapNumber, channels, forCharts, driver)

    /** A paired phone's driver_laps data for one driver of the open recording, or null. */
    fun driverLaps(driver: Int): String? = nativeDriverLaps(driver)

    /** One car's driver_lap_history row (laps, sectors, best and stint), live or at the cursor, or null. */
    fun driverLapHistory(car: Int): String? = nativeDriverLapHistory(car)

    /**
     * A paired phone's braking_zones data for the open recording, or null:
     * [currentLap]'s braking zones, matched with [comparisonLap]'s (0 = none).
     */
    fun brakingZones(currentLap: Int, comparisonLap: Int, currentDriver: Int, comparisonDriver: Int): String? =
        nativeBrakingZones(currentLap, comparisonLap, currentDriver, comparisonDriver)

    /** A paired phone's analysis_map data for the open recording, or null. */
    fun analysisMap(request: AnalysisMapRequest): String? =
        nativeAnalysisMap(
            request.layer,
            request.currentLap,
            request.comparisonLap,
            request.currentDriver,
            request.comparisonDriver,
            request.dark,
            request.currentColor,
            request.comparisonColor,
        )

    // ── The second-file comparison ──────────────────────────────────────────
    // File B plays beside the open recording on one lap-synced timeline; the
    // engine owns the merged clock and places B's stream. stop() or a new
    // recording closes it.

    /** Opens [path] as file B; blocking. {"timeline","catalog","trackId"} or {"error"}. */
    fun openSecondary(path: String): String = nativeOpenSecondary(path)

    fun closeSecondary() = nativeCloseSecondary()

    /** Whether B streams, the car followed in B (-1: its recorded player), and its longer windows' history. */
    fun configureSecondary(enabled: Boolean, driver: Int, longMask: Int, longSeconds: Float) =
        nativeConfigureSecondary(enabled, driver, longMask, longSeconds)

    /** The open page's row families ([DataRow]s) shown from file B; B's stream sends only those. */
    fun secondaryRowMask(rowMask: Int) = nativeSecondaryRowMask(rowMask)

    /** Moves to [mergedTime] seconds on the lap-synced timeline; slow, so off the UI thread. */
    fun seekMerged(mergedTime: Double, requestId: Long) = nativeSeekMerged(mergedTime, requestId)

    /** File B's [lapData]. */
    fun secondaryLapData(lapNumber: Int, channels: Array<String>, forCharts: Boolean, driver: Int): String? =
        nativeSecondaryLapData(lapNumber, channels, forCharts, driver)

    /** The car whose lap-times sheet is open on file B (-1: none). */
    fun secondaryLapHistoryCar(car: Int) = nativeSecondaryLapHistoryCar(car)

    /** File B's [driverLaps]. */
    fun secondaryDriverLaps(driver: Int): String? = nativeSecondaryDriverLaps(driver)

    /** A lap delta whose laps may each come from file A or file B. */
    fun lapDeltaAcross(
        currentLap: Int, currentB: Boolean, currentDriver: Int,
        comparisonLap: Int, comparisonB: Boolean, comparisonDriver: Int, sectorDelta: Boolean,
    ): String? = nativeLapDeltaAcross(currentLap, currentB, currentDriver, comparisonLap, comparisonB, comparisonDriver, sectorDelta)

    @Suppress("unused") // Invoked by JNI on file B's stream thread.
    private fun onSecondaryBatch(json: String, binary: ByteArray?, flush: Boolean, lapNum: Int, lapStart: Float, time: Float) {
        listener.onSecondaryBatch(json, binary, flush, lapNum, lapStart, time)
    }

    private external fun nativeOpenSecondary(path: String): String
    private external fun nativeCloseSecondary()
    private external fun nativeConfigureSecondary(enabled: Boolean, driver: Int, longMask: Int, longSeconds: Float)
    private external fun nativeSecondaryRowMask(rowMask: Int)
    private external fun nativeSeekMerged(mergedTime: Double, requestId: Long)
    private external fun nativeSecondaryLapData(lapNumber: Int, channels: Array<String>, forCharts: Boolean, driver: Int): String?
    private external fun nativeSecondaryDriverLaps(driver: Int): String?
    private external fun nativeSecondaryLapHistoryCar(car: Int)
    private external fun nativeLapDeltaAcross(
        currentLap: Int, currentB: Boolean, currentDriver: Int,
        comparisonLap: Int, comparisonB: Boolean, comparisonDriver: Int, sectorDelta: Boolean,
    ): String?

    @Suppress("unused") // Invoked by JNI on libtnrp worker threads.
    private fun onNativeRow(json: String) {
        listener.onTelemetryRow(json)
    }

    @Suppress("unused") // Invoked by JNI on libtnrp worker threads.
    private fun onNativeBinary(bytes: ByteArray) {
        listener.onTelemetryBinary(bytes)
    }

    @Suppress("unused") // Invoked by JNI on libtnrp's live read thread.
    private fun onNativeHistory(payload: ByteBuffer) {
        listener.onTelemetryHistory(payload)
    }

    private external fun nativeStart(port: Int, forwardAddresses: Array<String>, forwardPorts: IntArray): String?

    private external fun nativeRestartUdp(port: Int, forwardAddresses: Array<String>, forwardPorts: IntArray): String?

    private external fun nativeStop()

    private external fun nativeSetRecording(enabled: Boolean, outputDirectory: String)

    private external fun nativeSetRecordingDiscard(rule: String, minimumSeconds: Int)

    private external fun nativeKeepRecording(path: String)

    private external fun nativeOpenRecording(path: String): String?

    private external fun nativePlay()

    private external fun nativePause()

    private external fun nativeRequestSeek(requestId: Long)

    private external fun nativeSeek(fraction: Float, requestId: Long)

    private external fun nativeSetSpeed(speed: Float)

    private external fun nativeSetDriver(index: Int)

    private external fun nativeSetRequirements(streamMask: Int, v6Types: IntArray)

    private external fun nativeSetLiveStrategy(enabled: Boolean)

    private external fun nativeSetLiveHistory(rowMask: Int, windowSeconds: Float)

    private external fun nativeLapDelta(
        currentLap: Int,
        comparisonLap: Int,
        sectorDelta: Boolean,
        currentDriver: Int,
        comparisonDriver: Int,
    ): String?

    private external fun nativeLapData(lapNumber: Int, channels: Array<String>, forCharts: Boolean, driver: Int): String?

    private external fun nativeDriverLaps(driver: Int): String?

    private external fun nativeDriverLapHistory(car: Int): String?

    private external fun nativeBrakingZones(currentLap: Int, comparisonLap: Int, currentDriver: Int, comparisonDriver: Int): String?

    private external fun nativeAnalysisMap(
        layer: String,
        currentLap: Int,
        comparisonLap: Int,
        currentDriver: Int,
        comparisonDriver: Int,
        dark: Boolean,
        currentColor: String,
        comparisonColor: String,
    ): String?


    // Track maps (tnrp/TrackMaps.h), the current session's library. Not wired
    // to any UI yet. Changes return {"ok","id","error"} JSON.
    external fun nativeTrackMapsAddBuiltins(maps: Array<String>): Int

    external fun nativeTrackMapsSetDirectory(directory: String)

    external fun nativeTrackMapsSetOptions(moddedMaps: Boolean, generateMaps: Boolean)

    external fun nativeTrackMapsCatalog(): String

    external fun nativeTrackMapsGet(id: String): String?

    external fun nativeTrackMapsState(): String?

    external fun nativeTrackMapsPin(trackKey: String, mapId: String)

    external fun nativeTrackMapsRename(id: String, name: String): String

    external fun nativeTrackMapsDelete(id: String): String

    external fun nativeTrackMapsEdit(id: String, editJson: String): String

    external fun nativeTrackMapsImport(path: String): String

    external fun nativeTrackMapsExport(id: String, path: String): String

    external fun nativeTrackMapsGenerate(path: String): String

    external fun nativeTrackMapsResolveRecording(path: String): String?
}
