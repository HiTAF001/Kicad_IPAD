// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

/**
 * Length tuning: meanders on the line of a track until its net has the wanted length. The core plans
 * them (`kp_tuner`, KiCad's tuning pattern); ui/TuneViews.kt shows the plan while its numbers change.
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

/** The planned line over the board, and the plain line it replaces. */
data class TuneOverlay(val line: List<PointD>, val path: List<PointD>, val width: Double)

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
)

data class TuneSession(
    val boardGeneration: Int,
    val item: PickedItem,
    val netName: String,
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
                TuneOverlay(points(NativeCore.tunerPoints(t, true)), points(NativeCore.tunerPoints(t, false)), v[8])
            } else {
                null
            },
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
fun LoadedBoard.makeTuner(item: PickedItem, project: ByteArray?, designRules: ByteArray?): TuneHandle? =
    withHandleOrNull { h ->
        TuneHandle(this, NativeCore.tunerCreate(h, item.type, item.index, project, designRules))
    }

/** Length of a net's tracks and arcs, mm. */
fun LoadedBoard.trackLengthOfNet(net: Int): Double = withHandleOrNull { NativeCore.netTrackLength(it, net) } ?: 0.0
