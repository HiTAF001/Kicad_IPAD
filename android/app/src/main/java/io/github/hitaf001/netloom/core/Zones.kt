// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import kotlin.math.abs

/** How a copper zone connects to same-net pads (`kp_zone_settings.pad_connection`). */
enum class ZonePadConnection(val raw: Int) {
    NONE(0),
    THERMAL(1),
    SOLID(2),
    THT_THERMAL(3);

    companion object {
        fun fromRaw(raw: Int): ZonePadConnection = entries.firstOrNull { it.raw == raw } ?: THERMAL
    }
}

/** When isolated copper islands inside a zone are removed (`kp_zone_settings.islands`). */
enum class ZoneIslandRemoval(val raw: Int) {
    ALWAYS(0),
    NEVER(1),
    BELOW_AREA(2);

    companion object {
        fun fromRaw(raw: Int): ZoneIslandRemoval = entries.firstOrNull { it.raw == raw } ?: ALWAYS
    }
}

/** Corner smoothing applied to a zone's outline (`kp_zone_settings.smoothing`). */
enum class ZoneSmoothing(val raw: Int) {
    NONE(0),
    CHAMFER(1),
    FILLET(2);

    companion object {
        fun fromRaw(raw: Int): ZoneSmoothing = entries.firstOrNull { it.raw == raw } ?: NONE
    }
}

/** Editable settings of a copper zone, matching `kp_zone_settings` in `kpcore.h`. */
data class ZoneSettings(
    val net: Int = 0,
    val layers: List<Int> = emptyList(),
    val name: String = "",
    val priority: Int = 0,
    val clearance: Double = 0.5,
    val minThickness: Double = 0.25,
    val padConnection: ZonePadConnection = ZonePadConnection.THERMAL,
    val thermalGap: Double = 0.5,
    val thermalWidth: Double = 0.5,
    val islands: ZoneIslandRemoval = ZoneIslandRemoval.ALWAYS,
    val islandAreaMin: Double = 10.0,
    val hatch: Boolean = false,
    val hatchThickness: Double = 1.0,
    val hatchGap: Double = 1.5,
    val hatchAngle: Double = 45.0,
    val smoothing: ZoneSmoothing = ZoneSmoothing.NONE,
    val smoothingRadius: Double = 1.0,
) {
    internal fun packedInts(): IntArray = intArrayOf(
        net,
        priority,
        padConnection.raw,
        islands.raw,
        if (hatch) 1 else 0,
        smoothing.raw,
    )

    internal fun packedDoubles(): DoubleArray = doubleArrayOf(
        clearance,
        minThickness,
        thermalGap,
        thermalWidth,
        islandAreaMin,
        hatchThickness,
        hatchGap,
        hatchAngle,
        smoothingRadius,
    )

    internal fun packedLayers(): IntArray = layers.toIntArray()

    /**
     * Matches `SetZoneSettings` in the core so unchanged sheets close without triggering
     * `"Nothing to change"` or an unnecessary refill.
     */
    fun sameAs(other: ZoneSettings): Boolean {
        fun sameD(a: Double, b: Double): Boolean = abs(a - b) <= 1e-9

        if (net != other.net) return false
        if (layers != other.layers) return false
        if (name != other.name) return false
        if (priority != other.priority) return false
        if (!sameD(clearance, other.clearance)) return false
        if (!sameD(minThickness, other.minThickness)) return false
        if (padConnection != other.padConnection) return false
        if (!sameD(thermalGap, other.thermalGap)) return false
        if (!sameD(thermalWidth, other.thermalWidth)) return false
        if (islands != other.islands) return false
        if (islands == ZoneIslandRemoval.BELOW_AREA && !sameD(islandAreaMin, other.islandAreaMin)) return false
        if (hatch != other.hatch) return false
        if (hatch && (
                !sameD(hatchThickness, other.hatchThickness) ||
                    !sameD(hatchGap, other.hatchGap) ||
                    !sameD(hatchAngle, other.hatchAngle)
                )
        ) {
            return false
        }
        if (smoothing != other.smoothing) return false
        if (smoothing != ZoneSmoothing.NONE && !sameD(smoothingRadius, other.smoothingRadius)) return false
        return true
    }
}

/**
 * Thread-safe owner of a native `kp_zone_fill` pointer so cancellation and progress polling can
 * run from the UI thread while `kp_zone_fill_run` works on a background thread.
 */
class ZoneFillHandle private constructor(handle: Long) : AutoCloseable {

    private val handleLock = Any()
    private var nativeHandle: Long = handle
    private var activeUsers: Int = 0
    private var releasePending: Boolean = false

    inline fun <T> withHandleOrNull(block: (Long) -> T): T? {
        val h = acquireHandle()
        if (h == 0L) return null
        return try {
            block(h)
        } finally {
            releaseHandle()
        }
    }

    @PublishedApi
    internal fun acquireHandle(): Long = synchronized(handleLock) {
        if (nativeHandle == 0L || releasePending) {
            0L
        } else {
            activeUsers++
            nativeHandle
        }
    }

    @PublishedApi
    internal fun releaseHandle() {
        val toFree = synchronized(handleLock) {
            activeUsers--
            if (activeUsers == 0 && releasePending && nativeHandle != 0L) {
                val h = nativeHandle
                nativeHandle = 0L
                h
            } else {
                0L
            }
        }
        if (toFree != 0L) {
            NativeCore.zoneFillFree(toFree)
        }
    }

    override fun close() {
        val toFree = synchronized(handleLock) {
            if (nativeHandle == 0L) {
                0L
            } else if (activeUsers == 0) {
                val h = nativeHandle
                nativeHandle = 0L
                releasePending = true
                h
            } else {
                releasePending = true
                0L
            }
        }
        if (toFree != 0L) {
            NativeCore.zoneFillFree(toFree)
        }
    }

    /** Safe from any thread while [run] is working. */
    fun cancel() {
        withHandleOrNull { NativeCore.zoneFillCancel(it) }
    }

    /** Progress in `0.0..1.0`; safe from any thread while [run] is working. */
    fun progress(): Double = withHandleOrNull { NativeCore.zoneFillProgress(it) } ?: 0.0

    fun zones(): Int = withHandleOrNull { NativeCore.zoneFillZones(it) } ?: 0

    fun removedIslands(): Int = withHandleOrNull { NativeCore.zoneFillRemovedIslands(it) } ?: 0

    fun milliseconds(): Double = withHandleOrNull { NativeCore.zoneFillMs(it) } ?: 0.0

    fun note(): String = withHandleOrNull { NativeCore.zoneFillNote(it) }.orEmpty()

    companion object {
        fun create(): ZoneFillHandle? {
            val h = NativeCore.zoneFillCreate()
            return if (h == 0L) null else ZoneFillHandle(h)
        }
    }
}

/** Reads a copper zone's editable settings, or `null` if the index is invalid or the board is closed. */
fun LoadedBoard.zoneSettings(zone: Int): ZoneSettings? {
    if (isSchematic || zone < 0) return null
    return withHandleOrNull { h ->
        val nums = NativeCore.zoneSettingsNumbers(h, zone) ?: return@withHandleOrNull null
        if (nums.size < 16) return@withHandleOrNull null
        val layerCount = nums[15].toInt().coerceIn(0, nums.size - 16)
        val layers = List(layerCount) { i -> nums[16 + i].toInt() }
        val name = NativeCore.zoneSettingsName(h, zone)
        ZoneSettings(
            net = nums[0].toInt(),
            layers = layers,
            name = name,
            priority = nums[1].toInt(),
            clearance = nums[2],
            minThickness = nums[3],
            padConnection = ZonePadConnection.fromRaw(nums[4].toInt()),
            thermalGap = nums[5],
            thermalWidth = nums[6],
            islands = ZoneIslandRemoval.fromRaw(nums[7].toInt()),
            islandAreaMin = nums[8],
            hatch = nums[9] != 0.0,
            hatchThickness = nums[10],
            hatchGap = nums[11],
            hatchAngle = nums[12],
            smoothing = ZoneSmoothing.fromRaw(nums[13].toInt()),
            smoothingRadius = nums[14],
        )
    }
}

/** Computes all copper zone fills off the main thread; returns true on completion. */
fun LoadedBoard.runZoneFill(
    fill: ZoneFillHandle,
    project: ByteArray?,
    designRules: ByteArray?,
    threads: Int = 0,
): Boolean = withHandleOrNull { bh ->
    fill.withHandleOrNull { fh ->
        NativeCore.zoneFillRun(
            fill = fh,
            board = bh,
            projectJson = project?.takeIf { it.isNotEmpty() },
            rules = designRules?.takeIf { it.isNotEmpty() },
            threads = threads,
        )
    } ?: false
} ?: false

/** Applies computed zone fills to [document] in one undo step ("Fill zones"). */
fun LoadedBoard.applyZoneFills(fill: ZoneFillHandle, document: BoardDocument) {
    val ran = fill.withHandleOrNull { fh ->
        document.withHandleOrNull { dh ->
            withHandleOrNull { bh ->
                NativeCore.editZoneFills(dh, bh, fh)
                true
            } ?: false
        } ?: false
    } ?: false
    if (!ran) {
        throw NetloomException("The edit could not be made.")
    }
}

/** Appends a new copper zone with polygon [points] (mm) and [settings] in one undo step. */
fun LoadedBoard.addZone(points: List<PointD>, settings: ZoneSettings, document: BoardDocument) {
    val xy = DoubleArray(points.size * 2) { if (it % 2 == 0) points[it / 2].x else points[it / 2].y }
    val ran = document.withHandleOrNull { dh ->
        withHandleOrNull { bh ->
            NativeCore.editAddZone(
                doc = dh,
                board = bh,
                xy = xy,
                ints = settings.packedInts(),
                doubles = settings.packedDoubles(),
                layers = settings.packedLayers(),
                name = settings.name,
            )
            true
        } ?: false
    } ?: false
    if (!ran) {
        throw NetloomException("The edit could not be made.")
    }
}

/** Patches an existing copper zone's settings in one undo step. */
fun LoadedBoard.setZoneSettings(zone: Int, settings: ZoneSettings, document: BoardDocument) {
    val ran = document.withHandleOrNull { dh ->
        withHandleOrNull { bh ->
            NativeCore.editSetZone(
                doc = dh,
                board = bh,
                zone = zone,
                ints = settings.packedInts(),
                doubles = settings.packedDoubles(),
                layers = settings.packedLayers(),
                name = settings.name,
            )
            true
        } ?: false
    } ?: false
    if (!ran) {
        throw NetloomException("The edit could not be made.")
    }
}

/** Replaces an existing copper zone's outer outline in one undo step. */
fun LoadedBoard.setZoneOutline(zone: Int, points: List<PointD>, document: BoardDocument) {
    val xy = DoubleArray(points.size * 2) { if (it % 2 == 0) points[it / 2].x else points[it / 2].y }
    val ran = document.withHandleOrNull { dh ->
        withHandleOrNull { bh ->
            NativeCore.editSetZoneOutline(dh, bh, zone, xy)
            true
        } ?: false
    } ?: false
    if (!ran) {
        throw NetloomException("The edit could not be made.")
    }
}
