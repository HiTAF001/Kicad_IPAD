// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import io.github.hitaf001.netloom.tr
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import kotlin.math.max

/*
 * Antennas made of the board's own copper (kp_antenna_* in kpcore.h): sizes, a field calculation of the
 * whole board, tuning, and the footprint. ui/AntennaViews.kt draws it. Matches App/AntennaViews.swift.
 */

/** KP_ANTENNA_* in kpcore.h. */
enum class AntennaKind(val raw: Int) {
    PATCH(0),
    INVERTED_F(1),
    MONOPOLE(2),
    ;

    fun title(context: Context): String = when (this) {
        PATCH -> context.tr("Patch")
        INVERTED_F -> context.tr("Inverted F")
        MONOPOLE -> context.tr("Monopole")
    }
}

/** What the antenna sits on (mm). */
data class AntennaBase(
    val er: Double = 4.4,
    val lossTangent: Double = 0.02,
    val height: Double = 1.6,
    val copper: Double = 0.035,
)

/** kp_antenna_shape_json: rectangles as x0, y0, x1, y1 in mm, y up. */
class AntennaShape(
    val board: DoubleArray,
    val front: List<DoubleArray>,
    val back: List<DoubleArray>,
    val vias: List<DoubleArray>,
    val feed: DoubleArray,
)

/** kp_antenna_result_json; the cuts are dB under the strongest direction, every 5 degrees from straight up. */
class AntennaResult(
    val frequency: Double,
    val best: Double,
    val bestDb: Double,
    val lower: Double,
    val upper: Double,
    val atDb: Double,
    val atR: Double,
    val atX: Double,
    val efficiency: Double,
    val gain: Double,
    val mhz: DoubleArray,
    val s11: DoubleArray,
    val cutX: DoubleArray,
    val cutY: DoubleArray,
    /** false: the limit of steps came before the fields had died away. */
    val settled: Boolean,
)

/** Owns a kp_antenna: it is freed only after a calculation on it has returned. */
private class AntennaHandle(private val pointer: Long) {
    private var busy = false
    private var closed = false

    /** Short calls on the main thread; null once closed. */
    @Synchronized
    fun <T> read(action: (Long) -> T): T? = if (closed) null else action(pointer)

    fun run(tune: Boolean, threads: Int): Boolean {
        synchronized(this) {
            if (closed) return false
            busy = true
        }
        try {
            return NativeCore.antennaRun(pointer, tune, threads)
        } finally {
            synchronized(this) {
                busy = false
                if (closed) NativeCore.antennaFree(pointer)
            }
        }
    }

    @Synchronized
    fun cancel() {
        if (busy && !closed) NativeCore.antennaCancel(pointer)
    }

    @Synchronized
    fun close() {
        if (closed) return
        if (busy) NativeCore.antennaCancel(pointer) else NativeCore.antennaFree(pointer)
        closed = true
    }
}

/** Used on the main thread only; the calculation itself runs in the background. */
class AntennaModel(private val scope: CoroutineScope) : AutoCloseable {
    var kind by mutableStateOf(AntennaKind.INVERTED_F)
        private set
    var fields by mutableStateOf<List<PartField>>(emptyList())
        private set
    var shape by mutableStateOf<AntennaShape?>(null)
        private set
    var result by mutableStateOf<AntennaResult?>(null)
        private set

    /** 0 to 1 while it calculates. */
    var progress by mutableStateOf<Double?>(null)
        private set

    /** Counts the calculations that came to their end. */
    var finished by mutableIntStateOf(0)
        private set
    var error by mutableStateOf<String?>(null)
        private set

    /** Grows with every change: text fields start again from the stored values. */
    var revision by mutableIntStateOf(0)
        private set

    private var handle: AntennaHandle? = null
    private var base = AntennaBase()
    private var boardName: String? = null
    private var mhz = 2450.0

    /** Starts from the dielectric of the open board; an antenna of the same board stays as it was. */
    fun start(board: LoadedBoard?) {
        val pcb = board?.takeIf { it.kind == BoardKind.PCB }
        if (handle != null && (pcb == null || pcb.name == boardName)) return
        boardName = pcb?.name
        base = pcb?.antennaBase() ?: AntennaBase()
        create()
    }

    private fun create() {
        handle?.close()
        handle = null
        progress = null
        error = null
        try {
            handle = AntennaHandle(
                NativeCore.antennaCreate(kind.raw, mhz, base.er, base.lossTangent, base.height, base.copper),
            )
        } catch (e: NetloomException) {
            error = e.message
        }
        refresh()
    }

    override fun close() {
        handle?.close()
        handle = null
        progress = null
    }

    fun chooseKind(next: AntennaKind) {
        if (next == kind) return
        // the board and the frequency go along to the other antenna
        mhz = value("frequency") ?: mhz
        base = AntennaBase(
            er = value("er") ?: base.er,
            lossTangent = value("tan_d") ?: base.lossTangent,
            height = value("thickness") ?: base.height,
            copper = value("copper")?.let { it / 1000 } ?: base.copper,
        )
        kind = next
        create()
    }

    private fun value(key: String): Double? = fields.firstOrNull { it.key == key }?.value?.toDoubleOrNull()

    private fun refresh() {
        handle?.read { p ->
            fields = PartField.list(NativeCore.antennaFieldsJson(p))
            shape = runCatching { shapeOf(NativeCore.antennaShapeJson(p)) }.getOrNull()
            result = runCatching { resultOf(NativeCore.antennaResultJson(p)) }.getOrNull()
        }
        revision += 1
    }

    fun set(key: String, value: String) {
        if (progress != null) return
        error = try {
            handle?.read { NativeCore.antennaSet(it, key, value) }
            null
        } catch (e: NetloomException) {
            e.message
        }
        refresh()
    }

    /** The sizes from the formulas again. */
    fun design() {
        if (progress != null) return
        handle?.read { NativeCore.antennaDesign(it) }
        error = null
        refresh()
    }

    fun run(tune: Boolean) {
        val running = handle ?: return
        if (progress != null) return
        error = null
        progress = 0.0
        val threads = max(1, Runtime.getRuntime().availableProcessors() - 1)

        val poll = scope.launch {
            while (true) {
                delay(200L)
                progress = running.read { NativeCore.antennaProgress(it) } ?: break
            }
        }
        scope.launch {
            val done = withContext(Dispatchers.Default) { runCatching { running.run(tune, threads) } }
            poll.cancel()
            // another antenna may have been started meanwhile
            if (running !== handle) return@launch
            progress = null
            error = done.exceptionOrNull()?.message
            refresh()
            if (done.getOrDefault(false)) finished++
        }
    }

    /** The calculation ends within a moment, and [run] then clears [progress]. */
    fun cancel() {
        handle?.cancel()
    }

    fun footprint(): ByteArray? = handle?.read { NativeCore.antennaFootprint(it) }

    private fun shapeOf(json: ByteArray): AntennaShape {
        val o = JSONObject(String(json, Charsets.UTF_8))
        return AntennaShape(
            board = o.getJSONArray("board").numbers(),
            front = o.getJSONArray("front").rects(),
            back = o.getJSONArray("back").rects(),
            vias = o.getJSONArray("vias").rects(),
            feed = o.getJSONArray("feed").numbers(),
        )
    }

    private fun resultOf(json: ByteArray): AntennaResult? {
        val o = JSONObject(String(json, Charsets.UTF_8))
        if (!o.optBoolean("valid")) return null
        fun numbers(key: String) = o.optJSONArray(key)?.numbers() ?: DoubleArray(0)
        return AntennaResult(
            frequency = o.optDouble("frequency", 0.0),
            best = o.optDouble("best", 0.0),
            bestDb = o.optDouble("bestDb", 0.0),
            lower = o.optDouble("lower", 0.0),
            upper = o.optDouble("upper", 0.0),
            atDb = o.optDouble("atDb", 0.0),
            atR = o.optDouble("atR", 0.0),
            atX = o.optDouble("atX", 0.0),
            efficiency = o.optDouble("efficiency", 0.0),
            gain = o.optDouble("gain", 0.0),
            mhz = numbers("mhz"),
            s11 = numbers("s11"),
            cutX = numbers("cutX"),
            cutY = numbers("cutY"),
            settled = o.optBoolean("settled", true),
        )
    }
}

private fun JSONArray.numbers(): DoubleArray = DoubleArray(length()) { getDouble(it) }

private fun JSONArray.rects(): List<DoubleArray> = List(length()) { getJSONArray(it).numbers() }

/** The dielectric from the front copper to the back copper, as one layer. */
private fun LoadedBoard.antennaBase(): AntennaBase? {
    val layers = stackup().layers
    val first = layers.indexOfFirst { it.isCopper }
    val last = layers.indexOfLast { it.isCopper }
    if (first < 0 || first >= last) return null
    val between = layers.subList(first, last + 1).filter { it.isDielectric && it.thickness > 0 && it.epsilonR >= 1 }
    val height = between.sumOf { it.thickness }
    if (height <= 0) return null
    return AntennaBase(
        er = height / between.sumOf { it.thickness / it.epsilonR },
        lossTangent = between.sumOf { it.thickness * it.lossTangent } / height,
        height = height,
        copper = layers[first].thickness,
    )
}
