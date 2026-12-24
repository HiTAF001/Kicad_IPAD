// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import kotlin.math.hypot

/** What gets the meanders; [raw] is KP_TUNE_*. */
enum class TuneMode(val raw: Int) {
    SINGLE(0),

    /** The shorter track of a differential pair, to the length of the other one. */
    SKEW(1),

    /** Both tracks of a pair. */
    PAIR(2),
}

/**
 * Length tuning: meanders on the line of a track until its net has the wanted length, on the shorter track of a
 * differential pair until both are equally long, or on both tracks together. The core plans them (`kp_tuner`,
 * KiCad's tuning patterns); ui/TuneViews.kt shows the plan while its numbers change.
 */
data class TuneOptions(
    val target: Double,
    val minAmplitude: Double,
    val maxAmplitude: Double,
    val spacing: Double,
    val cornerPercent: Int,
    /** 0 = both sides in turn, 1 = right of the line, -1 = left of it. */
    val side: Int,
) {
    fun toArray(): DoubleArray =
        doubleArrayOf(target, minAmplitude, maxAmplitude, spacing, cornerPercent.toDouble(), side.toDouble())
}

/** The planned lines over the board (two of a pair), and the plain ones they replace. */
data class TuneOverlay(val lines: List<List<PointD>>, val paths: List<List<PointD>>, val width: Double) {
    /** Around what leaves the plain lines; null without meanders. */
    fun meanderBounds(): BoardBounds? {
        val away = paths.zip(lines).flatMap { (path, line) ->
            path.filter { p -> line.zipWithNext().none { (a, b) -> distance(p, a, b) < width / 4.0 } }
        }
        if (away.isEmpty()) return null
        return BoardBounds(
            minX = away.minOf { it.x } - width,
            minY = away.minOf { it.y } - width,
            maxX = away.maxOf { it.x } + width,
            maxY = away.maxOf { it.y } + width,
        )
    }

    private fun distance(p: PointD, a: PointD, b: PointD): Double {
        val dx = b.x - a.x
        val dy = b.y - a.y
        val squared = dx * dx + dy * dy
        val t = if (squared > 0.0) (((p.x - a.x) * dx + (p.y - a.y) * dy) / squared).coerceIn(0.0, 1.0) else 0.0
        return hypot(p.x - a.x - t * dx, p.y - a.y - t * dy)
    }
}

data class TunePlan(
    /** There is something to write to the board. */
    val ok: Boolean,
    val reached: Boolean,
    val net: Int,
    val hasPattern: Boolean,
    val lengthNow: Double,
    val lengthNew: Double,
    val message: String,
    val overlay: TuneOverlay?,
    val mode: TuneMode = TuneMode.SINGLE,
    /** The other net of the differential pair (0 = the net is in none), and its length. */
    val partner: Int = 0,
    val partnerNow: Double = 0.0,
    val partnerNew: Double = 0.0,
) {
    /** Of the net, for a pair of the longer one. */
    val shownNow: Double get() = if (mode == TuneMode.PAIR) maxOf(lengthNow, partnerNow) else lengthNow
    val shownNew: Double get() = if (mode == TuneMode.PAIR) maxOf(lengthNew, partnerNew) else lengthNew
}

data class TuneSession(
    val boardGeneration: Int,
    val item: PickedItem,
    val netName: String,
    /** Name of the other net of the pair, "" = none. */
    val partnerName: String,
    val options: TuneOptions,
    val plan: TunePlan,
    /** Written; the plan stays in view until the board has been built anew. */
    val committed: Boolean = false,
)

/** Owns a native `kp_tuner`. It looks at [board], so it only works while that is open. */
class TuneHandle(private val board: LoadedBoard, handle: Long) : AutoCloseable {
    private val lock = Any()
    private var nativeHandle: Long = handle

    fun <T> withHandleOrNull(block: (Long) -> T): T? = board.withHandleOrNull {
        synchronized(lock) { if (nativeHandle == 0L) null else block(nativeHandle) }
    }

    fun defaults(): TuneOptions? = withHandleOrNull { t ->
        val v = NativeCore.tunerDefaults(t)
        TuneOptions(v[0], v[1], v[2], v[3], v[4].toInt(), v[5].toInt())
    }

    /** Plans meanders, or the plain line without them ([options] null). The plan stays in the tuner. */
    fun plan(options: TuneOptions?): TunePlan? = withHandleOrNull { t ->
        val v = NativeCore.tunerPlan(t, options?.toArray())
        val ok = v[0] != 0.0
        TunePlan(
            ok = ok,
            reached = v[1] != 0.0,
            net = v[2].toInt(),
            hasPattern = v[3] != 0.0,
            lengthNow = v[5],
            lengthNew = v[7],
            message = NativeCore.tunerMessage(t),
            overlay = if (ok) {
                TuneOverlay(
                    lines = listOf(false, true).map { points(NativeCore.tunerPoints(t, plain = true, second = it)) },
                    paths = listOf(false, true).map { points(NativeCore.tunerPoints(t, plain = false, second = it)) },
                    width = v[8],
                )
            } else {
                null
            },
            mode = TuneMode.entries.firstOrNull { it.raw == v[9].toInt() } ?: TuneMode.SINGLE,
            partner = v[10].toInt(),
            partnerNow = v[11],
            partnerNew = v[12],
        )
    }

    override fun close() {
        val toFree = synchronized(lock) { nativeHandle.also { nativeHandle = 0L } }
        if (toFree != 0L) NativeCore.tunerFree(toFree)
    }

    private fun points(xy: FloatArray): List<PointD> =
        List(xy.size / 2) { PointD(xy[it * 2].toDouble(), xy[it * 2 + 1].toDouble()) }
}

/** A tuner for the line of a track; throws the reason when it cannot be tuned. */
fun LoadedBoard.makeTuner(
    item: PickedItem,
    mode: TuneMode,
    project: ByteArray?,
    designRules: ByteArray?,
): TuneHandle? = withHandleOrNull { h ->
    TuneHandle(this, NativeCore.tunerCreate(h, item.type, item.index, mode.raw, project, designRules))
}

/** Length of a net as KiCad's length rules count it (tracks, vias, pad to die), mm. */
fun LoadedBoard.netLength(net: Int): Double = withHandleOrNull { NativeCore.netLength(it, net) } ?: 0.0
