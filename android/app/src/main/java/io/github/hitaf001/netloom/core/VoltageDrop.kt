// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.lang.ref.WeakReference
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject

/*
 * Voltage drop: direct current in the copper of one net. The pads where it comes from and where it goes to are
 * chosen in a dialog, the core works out the rest (core/src/copper_flow.cpp), and the board shows the copper by
 * colour. Matches App/VoltageDropViews.swift.
 */

/** A pin that takes current; the amps as they were typed. */
data class FlowLoad(val name: String, val text: String) {
    val amps: Double? get() = text.replace(',', '.').trim().toDoubleOrNull()?.takeIf { it > 0.0 && it <= 1000.0 }
}

data class FlowResult(
    val pins: List<Pin>,
    val watts: Double,
    val maxDrop: Double,
    /** A/mm2 that all but 0.5 % of the copper stays below. */
    val usualDensity: Double,
    val holes: Int,
    val holeAmps: Double,
    val layers: List<Layer>,
) {
    /** drop: V below the source, on the pad of the pin that loses most. */
    data class Pin(val name: String, val amps: Double, val drop: Double, val connected: Boolean)

    /** area: mm2 of copper. */
    data class Layer(val name: String, val area: Double)

    companion object {
        fun of(json: String): FlowResult {
            val o = JSONObject(json)
            val pins = LinkedHashMap<String, Pin>()
            for (l in o.getJSONArray("loads").objects()) {
                val pin = Pin(l.getString("name"), l.getDouble("amps"), l.getDouble("drop"), l.getBoolean("connected"))
                val known = pins[pin.name]
                pins[pin.name] = if (known == null) {
                    pin
                } else {
                    Pin(pin.name, known.amps + pin.amps, maxOf(known.drop, pin.drop), known.connected && pin.connected)
                }
            }
            return FlowResult(
                pins = pins.values.toList(),
                watts = o.getDouble("watts"),
                maxDrop = o.getDouble("maxDrop"),
                usualDensity = o.getDouble("usualDensity"),
                holes = o.getInt("holes"),
                holeAmps = o.getDouble("holeAmps"),
                layers = o.getJSONArray("layers").objects().map { Layer(it.getString("name"), it.getDouble("area")) },
            )
        }
    }
}

/** Triangles over the board, x, y in mm; how many points each colour has. */
class FlowOverlay(val points: FloatArray, val counts: IntArray)

enum class FlowShown { DROP, DENSITY }

/** Owns a kp_flow; one call at a time, except to stop a calculation. */
private class FlowHandle : AutoCloseable {
    @Volatile
    private var pointer = NativeCore.flowCreate()

    fun stop() {
        val p = pointer
        if (p != 0L) NativeCore.flowStop(p)
    }

    @Synchronized
    fun solve(board: LoadedBoard, net: Int, sources: IntArray, loads: IntArray, amps: DoubleArray, celsius: Double): FlowResult? =
        board.withHandleOrNull { b ->
            if (pointer == 0L) null else FlowResult.of(NativeCore.flowSolve(pointer, b, net, sources, loads, amps, celsius))
        }

    @Synchronized
    fun overlay(layer: Int, shown: FlowShown): FlowOverlay? {
        if (pointer == 0L) return null
        val counts = IntArray(FLOW_STEPS)
        return FlowOverlay(NativeCore.flowMap(pointer, layer, shown.ordinal, counts), counts)
    }

    @Synchronized
    override fun close() {
        val p = pointer
        pointer = 0L
        if (p != 0L) NativeCore.flowFree(p)
    }
}

/** KP_FLOW_STEPS */
const val FLOW_STEPS = 24

/** What was chosen, and the last result. Kept while the app runs. */
class FlowModel(private val scope: CoroutineScope) : AutoCloseable {
    var nets by mutableStateOf<List<NetEntry>>(emptyList())
        private set

    /** The pins of the net in order, each once: "J1.2"; a pin made of several pads has them all. */
    var pins by mutableStateOf<Map<String, List<Int>>>(emptyMap())
        private set
    var net by mutableIntStateOf(0)
        private set
    var sources by mutableStateOf<List<String>>(emptyList())
    var loads by mutableStateOf<List<FlowLoad>>(emptyList())
    var celsius by mutableStateOf("20")
    var running by mutableStateOf(false)
        private set
    var error by mutableStateOf("")
        private set
    var result by mutableStateOf<FlowResult?>(null)
        private set
    var overlay by mutableStateOf<FlowOverlay?>(null)
        private set
    var shown by mutableStateOf(FlowShown.DROP)
        private set

    /** Index in the layers of the result. */
    var layer by mutableIntStateOf(0)
        private set

    private var board = WeakReference<LoadedBoard>(null)
    private val handle = lazy { FlowHandle() }
    private var job: Job? = null

    val netName: String get() = nets.firstOrNull { it.id == net }?.name.orEmpty()

    val temperature: Double? get() = celsius.replace(',', '.').trim().toDoubleOrNull()?.takeIf { it in -60.0..250.0 }

    val canCalculate: Boolean
        get() = !running && sources.isNotEmpty() && loads.isNotEmpty() && loads.all { it.amps != null } && temperature != null

    /** Pins without a part in this calculation yet. */
    val freePins: List<String>
        get() {
            val used = sources.toSet() + loads.map { it.name }
            return pins.keys.filter { it !in used }
        }

    /** The map belongs to one board; an edited one is another. */
    fun isShownOn(other: LoadedBoard?): Boolean = result != null && other != null && board.get() === other

    /** Before the dialog opens. The choices stay as far as this board has them. */
    fun prepare(next: LoadedBoard, selection: PickedItem?) {
        if (board.get() !== next) {
            val before = netName
            clear()
            board = WeakReference(next)
            nets = next.withHandleOrNull { NativeCore.flowNetsJson(it) }?.let { json ->
                JSONArray(json).objects().map { NetEntry(it.getInt("net"), it.getString("name")) }
            }.orEmpty()
            net = nets.firstOrNull { it.name == before }?.id ?: 0
            readPads()
        }

        val chosen = selection?.takeIf { s -> sources.isEmpty() && loads.isEmpty() && nets.any { it.id == s.net } }
        if (chosen != null) {
            choose(chosen.net)
            if (chosen.itemType == ItemType.PAD) {
                pins.entries.firstOrNull { chosen.index in it.value }?.let { sources = listOf(it.key) }
            }
        } else if (net == 0) {
            nets.firstOrNull()?.let { choose(it.id) }
        }
    }

    fun choose(next: Int) {
        if (next == net) return
        net = next
        sources = emptyList()
        loads = emptyList()
        readPads()
    }

    private fun readPads() {
        val json = if (net > 0) board.get()?.withHandleOrNull { NativeCore.flowPadsJson(it, net) } else null
        pins = json?.let { text ->
            JSONArray(text).objects().groupBy({ it.getString("name") }, { it.getInt("pad") })
        }.orEmpty()
        sources = sources.filter { it in pins }
        loads = loads.filter { it.name in pins }
    }

    fun calculate(whenDone: () -> Unit) {
        val on = board.get() ?: return
        val degrees = temperature ?: return
        if (!canCalculate) return

        val from = sources.flatMap { pins[it].orEmpty() }.toIntArray()
        val to = loads.flatMap { load ->
            val pads = pins[load.name].orEmpty()
            pads.map { it to (load.amps ?: 0.0) / pads.size }
        }
        val chosenNet = net
        clear()
        running = true
        job = scope.launch {
            val answer = withContext(Dispatchers.Default) {
                runCatching {
                    handle.value.solve(
                        on, chosenNet, from, to.map { it.first }.toIntArray(), to.map { it.second }.toDoubleArray(), degrees,
                    )
                }
            }
            val next = answer.getOrNull()
            if (next != null) {
                layer = next.layers.indices.maxByOrNull { next.layers[it].area } ?: 0
                draw()
            }
            running = false
            error = answer.exceptionOrNull()?.message.orEmpty()
            result = next
            if (next != null) whenDone()
        }
    }

    fun show(next: FlowShown) {
        shown = next
        redraw()
    }

    fun show(layer: Int) {
        this.layer = layer
        redraw()
    }

    private fun redraw() {
        if (running || result == null) return
        job?.cancel()
        job = scope.launch { draw() }
    }

    private suspend fun draw() {
        val wantedLayer = layer
        val wantedKind = shown
        overlay = withContext(Dispatchers.Default) { handle.value.overlay(wantedLayer, wantedKind) }
    }

    /** Takes the map off the board and ends a calculation; the choices stay. */
    fun clear() {
        if (handle.isInitialized()) handle.value.stop()
        job?.cancel()
        job = null
        running = false
        error = ""
        result = null
        overlay = null
    }

    /** Automatic pictures: a connector supplies three other parts. */
    fun chooseExample() {
        val names = pins.keys.toList()
        val source = names.firstOrNull { it.startsWith("P") || it.startsWith("J") } ?: names.firstOrNull() ?: return
        val others = names.filter { !it.startsWith(source.substringBefore('.') + ".") }
        sources = listOf(source)
        loads = listOf(others.size / 4, others.size / 2, others.size - 1).distinct().mapNotNull(others::getOrNull)
            .map { FlowLoad(it, "0.5") }
    }

    override fun close() {
        clear()
        if (handle.isInitialized()) {
            // a calculation needs a moment to end
            val old = handle.value
            Thread { old.close() }.start()
        }
    }
}

private fun JSONArray.objects(): List<JSONObject> = List(length()) { getJSONObject(it) }
