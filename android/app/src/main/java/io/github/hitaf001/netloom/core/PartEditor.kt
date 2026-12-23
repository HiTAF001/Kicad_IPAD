// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.net.Uri
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import io.github.hitaf001.netloom.tr
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import org.json.JSONArray
import org.json.JSONObject
import kotlin.math.floor
import kotlin.math.hypot
import kotlin.math.max

/*
 * Footprint and symbol editor (kp_part_* in kpcore.h): the part being edited, its selection and tools.
 * ui/PartEditorViews.kt draws it. Matches App/PartEditor.swift on the iPad.
 */

/** KP_PART_* in kpcore.h. */
enum class PartKind(val raw: Int, val fileExtension: String) {
    FOOTPRINT(0, "kicad_mod"),
    SYMBOL(1, "kicad_sym"),
    ;

    companion object {
        /** The kind of a library file, null for other files. */
        fun of(fileName: String): PartKind? {
            val ext = ProjectFiles.pathExtension(fileName)
            return entries.firstOrNull { it.fileExtension == ext }
        }
    }
}

/**
 * What the editor opens. [text] null: a new part. [name]: the symbol to open (null = the first one), or
 * the name of a new part. [uri]: the file "Save" writes to; null: a new part, or a copy from a library.
 */
class PartEditRequest(
    val kind: PartKind,
    val text: ByteArray?,
    val name: String?,
    val uri: Uri? = null,
    val fileName: String = "",
    /** Unsaved work of an earlier session: the id of its copy (Recovery.kt). */
    val recovered: String? = null,
)

/** One item of a part: a pad, a pin, a text, a shape (kp_part_entries_json). */
data class PartEntry(val type: Int, val index: Int, val title: String, val detail: String) {
    val item: PickedItem get() = PickedItem(type = type, index = index)
}

data class PartFieldChoice(val value: String, val label: String)

/** A field of the selection or of the part itself (kp_part_fields_json); also of an antenna. */
data class PartField(
    val key: String,
    val label: String,
    val group: String,
    /** text, long_text, number, choice, flag or action */
    val type: String,
    val value: String,
    val unit: String,
    /** The selected items have different values. */
    val mixed: Boolean,
    val choices: List<PartFieldChoice>,
) {
    companion object {
        fun list(json: ByteArray): List<PartField> = jsonObjects(json).map { o ->
            PartField(
                key = o.getString("key"),
                label = o.getString("label"),
                group = o.optString("group"),
                type = o.getString("type"),
                value = o.optString("value"),
                unit = o.optString("unit"),
                mixed = o.optBoolean("mixed"),
                choices = o.optJSONArray("choices")?.objects().orEmpty().map {
                    PartFieldChoice(it.getString("value"), it.getString("label"))
                },
            )
        }
    }
}

/** Something KiCad or a manufacturer would stumble over (kp_part_check_json). */
data class PartProblem(val text: String, val items: List<PickedItem>)

private fun JSONArray.objects(): List<JSONObject> = List(length()) { getJSONObject(it) }

private fun jsonObjects(json: ByteArray): List<JSONObject> =
    runCatching { JSONArray(String(json, Charsets.UTF_8)).objects() }.getOrDefault(emptyList())

/** Drawing tools; [what] is kp_part_add's. [points] that finish it, null = as many as the user likes. */
enum class PartTool(val what: String, val points: Int?) {
    PAD("pad", 1),
    PIN("pin", 1),
    LINE("line", 2),
    RECT("rect", 2),
    CIRCLE("circle", 2),
    ARC("arc", 3),
    POLY("poly", null),
    TEXT("text", 1),
    ;

    /** Takes the layer chosen in the tool bar (footprints). */
    val isShape: Boolean get() = this != PAD && this != PIN && this != TEXT

    fun title(context: Context): String = when (this) {
        PAD -> context.tr("Pad")
        PIN -> context.tr("Pin")
        LINE -> context.tr("Line")
        RECT -> context.tr("Rectangle")
        CIRCLE -> context.tr("Circle")
        ARC -> context.tr("Arc")
        POLY -> context.tr("Polygon")
        TEXT -> context.tr("Text")
    }

    /** What the next tap does, after [done] points. */
    fun hint(context: Context, done: Int): String = when (this) {
        PAD -> context.tr("Tap where the pad goes; numbers count on")
        PIN -> context.tr("Tap where a wire meets the pin; numbers count on")
        TEXT -> context.tr("Tap where the text goes")
        LINE -> if (done == 0) {
            context.tr("Tap the start of the line")
        } else {
            context.tr("Tap the next point; tap the last one again to finish")
        }
        RECT -> if (done == 0) context.tr("Tap a corner of the rectangle") else context.tr("Tap the opposite corner")
        CIRCLE -> if (done == 0) context.tr("Tap the centre of the circle") else context.tr("Tap a point on the circle")
        ARC -> when (done) {
            0 -> context.tr("Tap the start of the arc")
            1 -> context.tr("Tap a point in the middle of the arc")
            else -> context.tr("Tap the end of the arc")
        }
        POLY -> if (done < 3) {
            context.tr("Tap the corners of the polygon")
        } else {
            context.tr("Tap the next corner, or the first one to finish")
        }
    }

    companion object {
        fun of(kind: PartKind): List<PartTool> = entries.filter { it != if (kind == PartKind.FOOTPRINT) PIN else PAD }
    }
}

/** A note at the bottom of the canvas. */
data class PartMessage(val id: Int, val text: String, val isError: Boolean)

/** Used on the main thread only; [close] it when the editor is left. */
class PartEditorModel(private val context: Context, request: PartEditRequest) : AutoCloseable {
    val kind: PartKind = request.kind
    val fileUri: Uri? = request.uri
    private val savedName: String = request.fileName

    var board by mutableStateOf<LoadedBoard?>(null)
        private set
    var name by mutableStateOf("")
        private set
    var entries by mutableStateOf<List<PartEntry>>(emptyList())
        private set
    var fields by mutableStateOf<List<PartField>>(emptyList())
        private set
    var problems by mutableStateOf<List<PartProblem>>(emptyList())
        private set
    var selection by mutableStateOf<List<PickedItem>>(emptyList())
        private set
    var openError by mutableStateOf<String?>(null)
        private set
    var modified by mutableStateOf(false)
        private set
    var undoLabel by mutableStateOf<String?>(null)
        private set
    var redoLabel by mutableStateOf<String?>(null)
        private set
    var unit by mutableIntStateOf(1)
        private set
    var unitCount by mutableIntStateOf(1)
        private set
    var bodyStyle by mutableIntStateOf(1)
        private set
    var bodyStyleCount by mutableIntStateOf(1)
        private set

    /** The symbols of the file; empty for footprints. */
    var symbolNames by mutableStateOf<List<String>>(emptyList())
        private set

    /** Grows with every change: text fields start again from the stored values. */
    var revision by mutableIntStateOf(0)
        private set
    var fitToken by mutableIntStateOf(0)
        private set
    var focus by mutableStateOf<FocusRequest?>(null)
        private set
    var selectRect by mutableStateOf<SelectRect?>(null)
        private set
    var toolPoints by mutableStateOf<List<PointD>>(emptyList())
        private set
    var message by mutableStateOf<PartMessage?>(null)
        private set
    var tool by mutableStateOf<PartTool?>(null)
        private set

    /** Taps add items to the selection, and a drag draws a rectangle. */
    var selectSeveral by mutableStateOf(false)
        private set

    /** The layer new shapes of a footprint go to. */
    var layer by mutableStateOf("F.SilkS")
    var grid by mutableStateOf(if (kind == PartKind.FOOTPRINT) 0.5 else 1.27)
        private set
    private val layerChoice = mutableStateMapOf<String, Boolean>()

    private var part = 0L

    /** Times the recovery copy; the store writes on its own. */
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)

    /** Keeps a copy of unsaved work for the case that the app is ended. */
    val recovery = RecoveryKeeper(RecoveryStore.of(context), scope).also { keeper ->
        keeper.isUnsaved = { modified }
        keeper.snapshot = { recoverySnapshot() }
    }

    /** Another symbol of the file was changed before this one was opened. */
    private var othersModified = false

    /** Text typed into a field but not applied yet. */
    private var draft: Pair<String, String>? = null
    private var dragging = false
    private var rectStart = PointD(0.0, 0.0)
    private var counter = 0

    val grids: List<Double> get() = if (kind == PartKind.FOOTPRINT) FOOTPRINT_GRIDS else SYMBOL_GRIDS
    val canUndo: Boolean get() = undoLabel != null
    val canRedo: Boolean get() = redoLabel != null

    init {
        try {
            part = if (request.text == null) {
                NativeCore.partNew(kind.raw, request.name ?: "New")
            } else {
                NativeCore.partOpen(kind.raw, request.text, request.name)
            }
            if (request.recovered != null) {
                NativeCore.partMarkUnsaved(part)
                recovery.begin(request.recovered)
            }
            readSymbolNames()
            refresh()
            fitToken += 1
        } catch (e: NetloomException) {
            openError = e.message?.takeIf { it.isNotBlank() } ?: context.tr("The file could not be opened.")
        }
    }

    override fun close() {
        scope.cancel()
        val p = part
        part = 0L
        if (p != 0L) NativeCore.partFree(p)
        board?.close()
        board = null
    }

    // ---- Reading the part -------------------------------------------------------------------

    /** The file: a footprint, or the symbol's whole library. */
    fun text(): ByteArray = if (part == 0L) ByteArray(0) else NativeCore.partText(part)

    private fun readSymbolNames() {
        if (kind == PartKind.SYMBOL) {
            symbolNames = runCatching { NativeCore.symlibNames(text()).toList() }.getOrDefault(emptyList())
        }
    }

    private fun refresh() {
        val p = part
        if (p == 0L) return

        try {
            val next = LoadedBoard.fromPart(p, grid, NativeCore.partName(p))
            val old = board
            board = next
            old?.close()
        } catch (e: NetloomException) {
            show(e.message.orEmpty(), isError = true)
        }

        name = NativeCore.partName(p)
        modified = NativeCore.partModified(p) || othersModified
        undoLabel = NativeCore.partUndoLabel(p)
        redoLabel = NativeCore.partRedoLabel(p)
        val view = NativeCore.partView(p)
        unitCount = view[0]
        bodyStyleCount = view[1]
        unit = view[2]
        bodyStyle = view[3]
        entries = jsonObjects(NativeCore.partEntriesJson(p)).map {
            PartEntry(it.getInt("type"), it.getInt("index"), it.optString("title"), it.optString("detail"))
        }
        problems = jsonObjects(NativeCore.partCheckJson(p)).map { o ->
            val items = o.optJSONArray("items")?.objects().orEmpty()
            PartProblem(o.optString("text"), items.map { PickedItem(type = it.getInt("type"), index = it.getInt("index")) })
        }
        selection = selection.filter { NativeCore.partHas(p, it.type, it.index) }
        readFields()
        recovery.changed()
    }

    private fun recoverySnapshot(): RecoverySnapshot? {
        if (part == 0L) return null
        val title = savedName.ifEmpty { "$fileName.${kind.fileExtension}" }
        val info = RecoveryInfo(
            id = recovery.id,
            kind = if (kind == PartKind.FOOTPRINT) RecoveryInfo.Kind.FOOTPRINT else RecoveryInfo.Kind.SYMBOL,
            name = name,
            files = listOf(RecoveryInfo.Entry(title, RecoveryInfo.Role.PART, modified = true)),
            file = fileUri?.toString(),
        )
        return RecoverySnapshot(info, listOf(text()))
    }

    private fun readFields() {
        draft = null
        revision += 1
        fields = if (part == 0L) emptyList() else PartField.list(NativeCore.partFieldsJson(part, selection.toIntArray()))
    }

    fun titleOf(item: PickedItem): String = entries.firstOrNull { it.type == item.type && it.index == item.index }?.title.orEmpty()

    // ---- Layers -----------------------------------------------------------------------------

    fun isVisible(slot: LayerSlot): Boolean = layerChoice[slot.name] ?: slot.defaultVisible

    fun setVisible(slot: LayerSlot, visible: Boolean) {
        layerChoice[slot.name] = visible
    }

    val visibleSlots: Set<Int>
        get() = board?.slots.orEmpty().filter { isVisible(it) }.map { it.id }.toSet()

    /** Slots that can be switched on and off. */
    val layerSlots: List<LayerSlot>
        get() = board?.slots.orEmpty().filter { it.hasContent }

    private fun visibility(of: LoadedBoard): ByteArray = ByteArray(of.slots.size) { if (isVisible(of.slots[it])) 1 else 0 }

    // ---- Editing ----------------------------------------------------------------------------

    fun show(text: String, isError: Boolean = false) {
        counter += 1
        message = PartMessage(counter, text, isError)
    }

    fun clearMessage(id: Int) {
        if (message?.id == id) message = null
    }

    /** Runs one edit on the selection; null when it was refused, with the reason on the screen. */
    private fun <T> edit(action: (part: Long, items: IntArray) -> T): T? {
        val p = part
        if (p == 0L) return null
        return try {
            action(p, selection.toIntArray()).also { message = null }
        } catch (e: NetloomException) {
            show(e.message?.takeIf { it.isNotBlank() } ?: context.tr("The edit could not be made."), isError = true)
            null
        }
    }

    /** Remembers what is being typed, so that it is not lost when something else is tapped. */
    fun typing(key: String, value: String?) {
        if (value != null) {
            draft = key to value
        } else if (draft?.first == key) {
            draft = null
        }
    }

    /** Applies what was typed. */
    fun commitDraft() {
        val (key, value) = draft ?: return
        draft = null
        set(key, value)
    }

    fun set(key: String, value: String) {
        draft = null
        val before = unitCount
        val result = edit { p, items -> NativeCore.partSet(p, items, key, value) }
        if (result == 2) selection = emptyList()
        refresh()
        // a new unit is empty: go there to draw it
        if (unitCount > before) setView(unitCount, bodyStyle)
        if (result != null && key == "name") readSymbolNames()
    }

    fun undo() {
        commitDraft()
        val label = undoLabel ?: return
        if (part == 0L || !NativeCore.partUndo(part)) return
        afterHistory()
        show(context.tr("Undone: %@", label))
    }

    fun redo() {
        commitDraft()
        val label = redoLabel ?: return
        if (part == 0L || !NativeCore.partRedo(part)) return
        afterHistory()
        show(context.tr("Redone: %@", label))
    }

    private fun afterHistory() {
        toolPoints = emptyList()
        selection = emptyList()
        refresh()
        readSymbolNames()
    }

    /** Counter-clockwise by 90 degrees. */
    fun rotate() {
        commitDraft()
        val c = centre()
        edit { p, items -> NativeCore.partRotate(p, items, c.x, c.y, 90) }
        refresh()
    }

    fun mirror(leftRight: Boolean) {
        commitDraft()
        val c = centre()
        edit { p, items -> NativeCore.partMirror(p, items, c.x, c.y, leftRight) }
        refresh()
    }

    fun delete() {
        draft = null
        val count = selection.size
        val done = edit { p, items -> NativeCore.partDelete(p, items) } != null
        if (done) selection = emptyList()
        refresh()
        if (done) show(context.tr("%lld items deleted", count))
    }

    /** Copies in columns and rows; the copies become the selection. */
    fun duplicate(columns: Int, rows: Int, dx: Double, dy: Double) {
        commitDraft()
        val made = edit { p, items -> NativeCore.partDuplicate(p, items, columns, rows, dx, dy) }
        if (made != null && made.isNotEmpty()) selection = List(made.size / 5) { PickedItem.fromArray(made, it * 5) }
        refresh()
    }

    private fun centre(): PointD {
        if (part == 0L) return PointD(0.0, 0.0)
        val c = NativeCore.partCentre(part, selection.toIntArray(), grid)
        return PointD(c[0], c[1])
    }

    // ---- Selecting --------------------------------------------------------------------------

    fun select(items: List<PickedItem>, showing: Boolean = false) {
        commitDraft()
        tool = null
        toolPoints = emptyList()
        selection = items.filter { part != 0L && NativeCore.partHas(part, it.type, it.index) }
        readFields()
        if (showing) bringIntoView(selection)
    }

    /** A tap in the list: adds or removes with "Select several items", otherwise selects. */
    fun tapEntry(item: PickedItem) {
        if (selectSeveral) toggle(item) else select(listOf(item), showing = true)
    }

    fun isSelected(item: PickedItem): Boolean = selection.any { it.type == item.type && it.index == item.index }

    private fun toggle(item: PickedItem) {
        select(if (isSelected(item)) selection.filterNot { it.type == item.type && it.index == item.index } else selection + item)
    }

    fun chooseSelectSeveral(on: Boolean) {
        commitDraft()
        tool = null
        toolPoints = emptyList()
        selectSeveral = on
        if (!on && selection.size > 1) {
            selection = emptyList()
            readFields()
        }
    }

    private fun bringIntoView(items: List<PickedItem>) {
        val boxes = items.mapNotNull { board?.boundsOf(it, wholeNet = false) }
        if (boxes.isEmpty()) return
        counter += 1
        focus = FocusRequest(
            bounds = BoardBounds(boxes.minOf { it.minX }, boxes.minOf { it.minY }, boxes.maxOf { it.maxX }, boxes.maxOf { it.maxY }),
            id = counter,
            reserveRight = false,
        )
    }

    val highlight: HighlightSpec?
        get() = selection.firstOrNull()?.let { HighlightSpec(it, wholeNet = false, others = selection.drop(1)) }

    fun fit() {
        fitToken += 1
    }

    fun chooseGrid(value: Double) {
        commitDraft()
        grid = value
        refresh()
    }

    fun setView(unit: Int, bodyStyle: Int) {
        if (part == 0L) return
        commitDraft()
        NativeCore.partSetView(part, unit, bodyStyle)
        selection = emptyList()
        toolPoints = emptyList()
        refresh()
    }

    /** Opens another symbol of the same file; what was changed so far stays in the file. */
    fun openSymbol(other: String) {
        commitDraft()
        val old = part
        if (kind != PartKind.SYMBOL || other == name || old == 0L) return

        val next = try {
            NativeCore.partOpen(kind.raw, text(), other)
        } catch (e: NetloomException) {
            show(e.message.orEmpty(), isError = true)
            return
        }
        othersModified = othersModified || NativeCore.partModified(old)
        part = next
        NativeCore.partFree(old)
        selection = emptyList()
        toolPoints = emptyList()
        tool = null
        refresh()
        fitToken += 1
    }

    // ---- Drawing ----------------------------------------------------------------------------

    fun chooseTool(next: PartTool?) {
        commitDraft()
        tool = if (next == tool) null else next
        toolPoints = emptyList()
        selectSeveral = false
        if (tool != null && selection.isNotEmpty()) {
            selection = emptyList()
            readFields()
        }
    }

    private fun onGrid(p: PointD): PointD = if (grid > 0) PointD(onGrid(p.x), onGrid(p.y)) else p

    /** Halves go away from zero, as on the iPad. */
    private fun onGrid(v: Double): Double {
        val steps = v / grid
        return (if (steps < 0) -floor(0.5 - steps) else floor(steps + 0.5)) * grid
    }

    val canFinishPolygon: Boolean get() = tool == PartTool.POLY && toolPoints.size >= 3

    fun finishPolygon() {
        if (!canFinishPolygon) return
        val points = toolPoints
        toolPoints = emptyList()
        add(PartTool.POLY, points)
    }

    private fun add(tool: PartTool, points: List<PointD>) {
        val xy = DoubleArray(points.size * 2) { if (it % 2 == 0) points[it / 2].x else points[it / 2].y }
        val text = when {
            tool == PartTool.TEXT -> context.tr("Text")
            tool.isShape && kind == PartKind.FOOTPRINT -> layer
            else -> null
        }
        val made = edit { p, _ -> NativeCore.partAdd(p, tool.what, xy, text) }
        if (made != null && made.size >= 5) selection = listOf(PickedItem.fromArray(made, 0))
        refresh()
    }

    private fun draw(tool: PartTool, raw: PointD, tolerance: Double) {
        val p = onGrid(raw)
        val near = max(tolerance, grid * 0.5)
        val last = toolPoints.lastOrNull()

        if (last != null) {
            // the same point again ends a chain of lines; the first corner closes a polygon
            val first = toolPoints[0]
            if (canFinishPolygon && hypot(raw.x - first.x, raw.y - first.y) <= near) {
                finishPolygon()
                return
            }
            if (hypot(p.x - last.x, p.y - last.y) < 1e-9) {
                if (tool == PartTool.LINE) toolPoints = emptyList()
                return
            }
        }

        toolPoints = toolPoints + p
        val needed = tool.points ?: return
        if (toolPoints.size < needed) return

        val points = toolPoints
        toolPoints = if (tool == PartTool.LINE) listOf(p) else emptyList()
        add(tool, points)
    }

    // ---- Fingers ----------------------------------------------------------------------------

    private fun hits(point: PointD, tolerance: Double): List<PickedItem> {
        val b = board ?: return emptyList()
        return b.pick(point, tolerance, visibility(b), hiddenKinds = 0, flipped = false)
            .filter { part != 0L && NativeCore.partHas(part, it.type, it.index) }
    }

    fun tap(point: PointD, tolerance: Double) {
        commitDraft()
        tool?.let {
            draw(it, point, tolerance)
            return
        }

        val found = hits(point, tolerance)
        if (selectSeveral) {
            found.firstOrNull()?.let { toggle(it) }
            return
        }

        // tapping the same place again goes to the item below
        val at = found.indexOfFirst { isSelected(it) }
        if (selection.size == 1 && at >= 0 && found.size > 1) {
            select(listOf(found[(at + 1) % found.size]))
        } else {
            select(listOfNotNull(found.firstOrNull()))
        }
    }

    fun dragBegin(point: PointD, tolerance: Double): Boolean {
        if (tool != null) return false
        commitDraft()
        if (hits(point, tolerance).any { isSelected(it) }) {
            dragging = true
            return true
        }
        if (!selectSeveral) return false
        dragging = false
        rectStart = point
        selectRect = SelectRect(point, point)
        return true
    }

    private fun snapped(raw: PointD): PointD {
        if (part == 0L) return raw
        val d = NativeCore.partSnap(part, selection.toIntArray(), grid, raw.x, raw.y)
        return PointD(d[0], d[1])
    }

    private fun rectTo(raw: PointD) = SelectRect(rectStart, PointD(rectStart.x + raw.x, rectStart.y + raw.y))

    fun dragSnap(raw: PointD): PointD {
        if (dragging) return snapped(raw)
        selectRect = rectTo(raw)
        return PointD(0.0, 0.0)
    }

    /** True when the part was changed: the canvas keeps the moved picture until the new one is there. */
    fun dragEnd(raw: PointD): Boolean {
        if (dragging) {
            dragging = false
            val d = snapped(raw)
            val moved = hypot(d.x, d.y) > 1e-9 && edit { p, items -> NativeCore.partMove(p, items, d.x, d.y) } != null
            refresh()
            return moved
        }

        val rect = rectTo(raw)
        selectRect = null
        val b = board ?: return false
        val found = b.pickRect(rect.start, rect.end, rect.inside, visibility(b), hiddenKinds = 0, flipped = false)
        select(selection + found.filterNot { isSelected(it) })
        return false
    }

    // ---- Automatic pictures -----------------------------------------------------------------

    fun demoPolygon() {
        chooseTool(PartTool.POLY)
        for (p in listOf(PointD(-1.5, -2.5), PointD(1.5, -2.5), PointD(1.5, 1.0), PointD(0.0, 2.5))) tap(p, 0.2)
    }

    fun demoMistakes() {
        if (entries.size < 2) return
        select(listOf(entries[1].item))
        set("number", "1")
        set("hole.x", "9")
    }

    // ---- Saving -----------------------------------------------------------------------------

    /** A name that can be a file name. */
    val fileName: String get() = name.replace('/', '_').replace(':', '_')

    private fun markSaved() {
        if (part != 0L) NativeCore.partMarkSaved(part)
        othersModified = false
        modified = false
        recovery.changed()
    }

    /** Writes over the file the part came from. */
    fun save(): Boolean = fileUri?.let { saveTo(it, savedName) } ?: false

    fun saveTo(uri: Uri, shownName: String): Boolean {
        commitDraft()
        return try {
            FileWriter.write(context, uri, text())
            markSaved()
            show(context.tr("Saved: %@", shownName))
            true
        } catch (e: Exception) {
            val reason = e.message?.takeIf { it.isNotBlank() } ?: context.tr("The file could not be written.")
            show(context.tr("Could not save: %@. Use \"Save as\" to save it somewhere else.", reason), isError = true)
            false
        }
    }

    /** The symbol alone, with everything it inherits; the footprint as it is. */
    fun ownText(): ByteArray {
        val all = text()
        return if (kind == PartKind.SYMBOL) NativeCore.symlibSymbol(all, name) ?: all else all
    }

    /** The part for [PartInstaller]; [installed] when it was written. */
    fun forLibrary(): GeneratedLibraryText {
        commitDraft()
        return GeneratedLibraryText(name = fileName, text = ownText(), warnings = emptyList())
    }

    /** The copy in the project is the saved one, unless the part has a file of its own. */
    fun installed() {
        if (fileUri == null) markSaved()
    }

    companion object {
        val FOOTPRINT_GRIDS = listOf(2.54, 1.27, 1.0, 0.635, 0.5, 0.25, 0.1, 0.05, 0.01)
        val SYMBOL_GRIDS = listOf(2.54, 1.27, 0.635, 0.254)

        /** Layers new shapes can go to; others can be chosen in the properties afterwards. */
        val SHAPE_LAYERS = listOf(
            "F.SilkS" to "F.Silkscreen", "F.Fab" to "F.Fab", "F.CrtYd" to "F.Courtyard", "F.Cu" to "F.Cu", "F.Mask" to "F.Mask",
            "B.SilkS" to "B.Silkscreen", "B.Fab" to "B.Fab", "B.CrtYd" to "B.Courtyard", "B.Cu" to "B.Cu", "B.Mask" to "B.Mask",
            "Edge.Cuts" to "Edge.Cuts", "Dwgs.User" to "User.Drawings",
        )
    }
}
