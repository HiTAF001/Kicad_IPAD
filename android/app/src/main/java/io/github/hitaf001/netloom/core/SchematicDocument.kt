// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import java.util.concurrent.atomic.AtomicInteger

/**
 * Editable lossless KiCad schematic document (`kp_sch_doc` in the core), counterpart of `App/SchematicDocument.swift`.
 *
 * Keeps the original file texts of the root sheet and its sub-sheets and writes unedited items back byte for byte,
 * with one undo history across all sheets. Not thread-safe on its own: `BoardViewModel` ensures edits, undo/redo
 * and text serialization run on the main thread while no rebuild is active, and background rebuilds only start once
 * the main thread is finished mutating it.
 */
class SchematicDocument private constructor(handle: Long) : AutoCloseable {

    private val handleLock = Any()
    private var nativeHandle: Long = handle
    private var activeUsers: Int = 0
    private var releasePending: Boolean = false

    /** Shared by every [LoadedBoard] built from this document so rebuilds preserve the camera. */
    val lineage: Int = nextLineage.getAndIncrement()

    /** Borrows the native `kp_sch_doc` handle safely while [block] runs; returns `null` if closed. */
    @PublishedApi
    internal inline fun <T> withHandleOrNull(block: (Long) -> T): T? {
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
            NativeCore.schDocFree(toFree)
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
            NativeCore.schDocFree(toFree)
        }
    }

    private fun flags(): Int = withHandleOrNull { NativeCore.schDocFlags(it) } ?: 0

    val isModified: Boolean get() = (flags() and FLAG_MODIFIED) != 0
    val canUndo: Boolean get() = (flags() and FLAG_CAN_UNDO) != 0
    val canRedo: Boolean get() = (flags() and FLAG_CAN_REDO) != 0

    val undoLabel: String
        get() = withHandleOrNull { h ->
            if ((NativeCore.schDocFlags(h) and FLAG_CAN_UNDO) == 0) "" else NativeCore.schDocLabels(h).getOrElse(0) { "" }
        }.orEmpty()

    val redoLabel: String
        get() = withHandleOrNull { h ->
            if ((NativeCore.schDocFlags(h) and FLAG_CAN_REDO) == 0) "" else NativeCore.schDocLabels(h).getOrElse(1) { "" }
        }.orEmpty()

    /** Snapshot of the document flags and undo/redo labels for the UI. */
    fun state(): DocumentState = withHandleOrNull { h ->
        val f = NativeCore.schDocFlags(h)
        val canU = (f and FLAG_CAN_UNDO) != 0
        val canR = (f and FLAG_CAN_REDO) != 0
        val labels = if (canU || canR) NativeCore.schDocLabels(h) else null
        DocumentState(
            modified = (f and FLAG_MODIFIED) != 0,
            canUndo = canU,
            canRedo = canR,
            undoLabel = if (canU) labels?.getOrElse(0) { "" }.orEmpty() else "",
            redoLabel = if (canR) labels?.getOrElse(1) { "" }.orEmpty() else "",
        )
    } ?: DocumentState()

    fun undo(): Boolean = withHandleOrNull { NativeCore.schDocUndo(it) } ?: false

    fun redo(): Boolean = withHandleOrNull { NativeCore.schDocRedo(it) } ?: false

    /** Marks [file] saved, or all files when [file] is -1. */
    fun markSaved(file: Int = -1) {
        withHandleOrNull { NativeCore.schDocMarkSaved(it, file) }
    }

    /** Edits of an earlier session (Recovery.kt). */
    fun markUnsaved(file: Int) {
        withHandleOrNull { NativeCore.schDocMarkUnsaved(it, file) }
    }

    /** Number of schematic files in this document (root + sub-sheets). */
    val fileCount: Int
        get() = withHandleOrNull { NativeCore.schDocFileNames(it).size } ?: 0

    /** Name of [file] as given when the document was made (relative to the project folder). */
    fun fileName(file: Int): String = withHandleOrNull { NativeCore.schDocFileNames(it).getOrElse(file) { "" } } ?: ""

    /** Whether [file] has been modified since the last save. */
    fun isFileModified(file: Int): Boolean = withHandleOrNull { NativeCore.schDocFileModified(it, file) } ?: false

    /** One file as it would be saved now. */
    fun fileText(file: Int): ByteArray = withHandleOrNull { NativeCore.schDocFileText(it, file) } ?: ByteArray(0)

    /** All files (name, text) as they would be saved now. */
    fun allFiles(): List<SchematicFile> = withHandleOrNull { h ->
        NativeCore.schDocFileNames(h).mapIndexed { i, name -> SchematicFile(name, NativeCore.schDocFileText(h, i)) }
    } ?: emptyList()

    /** Builds a board view for one schematic sheet. Throws [NetloomException]. */
    fun board(sheet: Int): Long = withHandleOrNull { NativeCore.schDocBoard(it, sheet) }
        ?: throw NetloomException("Schematic document is closed")

    /** Checks whether [board] reflects the current state of this document. */
    fun isCurrent(board: Long): Boolean = withHandleOrNull { NativeCore.schDocIsCurrent(it, board) } ?: false

    companion object {
        private const val FLAG_MODIFIED = 1
        private const val FLAG_CAN_UNDO = 2
        private const val FLAG_CAN_REDO = 4

        private val nextLineage = AtomicInteger(1_000_000)

        /**
         * Opens schematic files as an editable document. Negative [root] guesses the root sheet.
         * Throws [NetloomException].
         */
        fun create(names: Array<String>, datas: Array<ByteArray>, root: Int): SchematicDocument {
            val handle = NativeCore.schDocCreate(names, datas, root)
            return SchematicDocument(handle)
        }
    }
}

/** One schematic file for export / "Save as". */
data class SchematicFile(
    val name: String,
    val data: ByteArray,
)

/**
 * Planned "Update PCB from Schematic" (`kp_pcb_update` in the core), applied to the board it was made for.
 * Counterpart of `App/LoadedBoard.swift`'s `PcbUpdatePlan` and `PcbUpdateReport`.
 */
class PcbUpdatePlan private constructor(
    private var handle: Long,
    val board: LoadedBoard,
    val schematic: LoadedBoard,
) : AutoCloseable {

    /** Detailed counts of what the update would do. */
    var counts: UpdateCounts = UpdateCounts(NativeCore.updateCounts(handle))
        private set

    /** Library footprints the plan still needs ("Lib:Name"). */
    var neededFootprints: List<String> = NativeCore.updateLibraryIds(handle).toList()
        private set

    /** Lines of the update report. */
    var lines: List<UpdateLine> = readLines()
        private set

    /** Frees the native plan; counts, needed footprints and lines stay readable. */
    @Synchronized
    override fun close() {
        val h = handle
        handle = 0L
        if (h != 0L) {
            NativeCore.updateFree(h)
        }
    }

    private fun readLines(): List<UpdateLine> {
        val raw = NativeCore.updateLines(handle)
        return NativeCore.updateTexts(handle).mapIndexed { i, text ->
            UpdateLine(
                id = i,
                kind = raw.getOrElse(i * 3) { 0 },
                severity = raw.getOrElse(i * 3 + 1) { 0 },
                footprint = raw.getOrElse(i * 3 + 2) { -1 },
                text = text,
            )
        }
    }

    /**
     * Resolves a missing footprint by providing its library file.
     * Turns the corresponding lines into "Add footprint" actions.
     */
    @Synchronized
    fun resolveFootprint(fpid: String, libBytes: ByteArray) {
        if (handle == 0L) return
        board.withHandleOrNull { bh -> NativeCore.updateSetFootprint(handle, bh, fpid, libBytes) }
            ?: throw NetloomException("The board is closed.")
        counts = UpdateCounts(NativeCore.updateCounts(handle))
        neededFootprints = NativeCore.updateLibraryIds(handle).toList()
        lines = readLines()
    }

    /** Applies the plan to [doc] in one undo step. Throws [NetloomException] on failure. */
    @Synchronized
    fun apply(doc: BoardDocument) {
        if (handle == 0L) throw NetloomException("The update plan is closed.")
        val ran = doc.withHandleOrNull { dh ->
            board.withHandleOrNull { bh ->
                NativeCore.editApplyUpdate(dh, bh, handle)
                true
            } ?: false
        } ?: false
        if (!ran) {
            throw NetloomException("Board document is closed")
        }
    }

    companion object {
        /** Creates a plan comparing [schematic] and [board]. Returns null if either has the wrong kind. */
        fun create(schematic: LoadedBoard, board: LoadedBoard): PcbUpdatePlan? {
            val handle = schematic.withHandleOrNull { sh ->
                board.withHandleOrNull { bh ->
                    NativeCore.updatePlan(sh, bh)
                } ?: 0L
            } ?: 0L
            return if (handle != 0L) PcbUpdatePlan(handle, board, schematic) else null
        }
    }
}

/** Detailed counts from `kp_pcb_update_counts`. */
data class UpdateCounts(
    val symbols: Int,
    val footprints: Int,
    val matchedByPath: Int,
    val matchedByReference: Int,
    val referenceChanges: Int,
    val valueChanges: Int,
    val associationChanges: Int,
    val footprintDiffers: Int,
    val padsConnected: Int,
    val padsReconnected: Int,
    val padsDisconnected: Int,
    val netsAdded: Int,
    val netsRenamed: Int,
    val netsRemoved: Int,
    val missingFootprints: Int,
    val extraFootprints: Int,
    val netsWithItemsLeft: Int,
    val warnings: Int,
    val changes: Int,
    val incomplete: Boolean,
    val itemsReconnected: Int,
    val zonesReconnected: Int,
    val fieldUpdates: Int,
    val attributeChanges: Int,
    val pinUpdates: Int,
    val footprintsAdded: Int,
) {
    constructor(arr: IntArray) : this(
        symbols = arr.getOrElse(0) { 0 },
        footprints = arr.getOrElse(1) { 0 },
        matchedByPath = arr.getOrElse(2) { 0 },
        matchedByReference = arr.getOrElse(3) { 0 },
        referenceChanges = arr.getOrElse(4) { 0 },
        valueChanges = arr.getOrElse(5) { 0 },
        associationChanges = arr.getOrElse(6) { 0 },
        footprintDiffers = arr.getOrElse(7) { 0 },
        padsConnected = arr.getOrElse(8) { 0 },
        padsReconnected = arr.getOrElse(9) { 0 },
        padsDisconnected = arr.getOrElse(10) { 0 },
        netsAdded = arr.getOrElse(11) { 0 },
        netsRenamed = arr.getOrElse(12) { 0 },
        netsRemoved = arr.getOrElse(13) { 0 },
        missingFootprints = arr.getOrElse(14) { 0 },
        extraFootprints = arr.getOrElse(15) { 0 },
        netsWithItemsLeft = arr.getOrElse(16) { 0 },
        warnings = arr.getOrElse(17) { 0 },
        changes = arr.getOrElse(18) { 0 },
        incomplete = arr.getOrElse(19) { 0 } != 0,
        itemsReconnected = arr.getOrElse(20) { 0 },
        zonesReconnected = arr.getOrElse(21) { 0 },
        fieldUpdates = arr.getOrElse(22) { 0 },
        attributeChanges = arr.getOrElse(23) { 0 },
        pinUpdates = arr.getOrElse(24) { 0 },
        footprintsAdded = arr.getOrElse(25) { 0 },
    )
}

/** One line of the update report (`kp_pcb_update_line`). */
data class UpdateLine(
    val id: Int,
    val kind: Int,
    val severity: Int,
    val footprint: Int,
    val text: String,
) {
    val isAction: Boolean get() = severity == SEVERITY_ACTION
    val isInfo: Boolean get() = severity == SEVERITY_INFO
    val isWarning: Boolean get() = severity == SEVERITY_WARNING

    companion object {
        const val SEVERITY_ACTION = 0
        const val SEVERITY_INFO = 1
        const val SEVERITY_WARNING = 2
    }
}

/** What the update sheet shows (read on the main thread). */
data class PcbUpdateReport(
    val symbols: Int,
    val footprints: Int,
    val changes: Int,
    val missingFootprints: Int,
    val footprintsAdded: Int,
    val incomplete: Boolean,
    val lines: List<UpdateLine>,
) {
    companion object {
        fun fromPlan(plan: PcbUpdatePlan): PcbUpdateReport {
            val c = plan.counts
            return PcbUpdateReport(
                symbols = c.symbols,
                footprints = c.footprints,
                changes = c.changes,
                missingFootprints = c.missingFootprints,
                footprintsAdded = c.footprintsAdded,
                incomplete = c.incomplete,
                lines = plan.lines,
            )
        }
    }
}

/**
 * Schematic editing functions that take a [SchematicDocument] and a [LoadedBoard] built from it.
 * All functions throw [NetloomException] on failure.
 */
object SchematicEdit {

    private inline fun runEdit(doc: SchematicDocument, board: LoadedBoard, op: (docHandle: Long, boardHandle: Long) -> Unit) {
        val ran = doc.withHandleOrNull { dh ->
            board.withHandleOrNull { bh ->
                op(dh, bh)
                true
            } ?: false
        } ?: false
        if (!ran) {
            throw NetloomException("The edit could not be made.")
        }
    }

    /** Moves packed items (`IntArray(5 * n)`) by `(dx, dy)` mm; [drag] keeps attached wires connected. */
    fun move(doc: SchematicDocument, board: LoadedBoard, items: IntArray, dx: Double, dy: Double, drag: Boolean) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditMove(dh, bh, items, dx, dy, drag)
        }
    }

    /** Rotates items together by 90° counter-clockwise (one item as [rotate]). */
    fun rotateItems(doc: SchematicDocument, board: LoadedBoard, items: IntArray) {
        runEdit(doc, board) { dh, bh -> NativeCore.schEditRotateItems(dh, bh, items) }
    }

    /** Mirrors items together about the half-grid point nearest their centre. */
    fun mirrorItems(doc: SchematicDocument, board: LoadedBoard, items: IntArray, mirrorX: Boolean) {
        runEdit(doc, board) { dh, bh -> NativeCore.schEditMirrorItems(dh, bh, items, mirrorX) }
    }

    /** KiCad clipboard text of items of the open sheet relative to ([x], [y]), or null. */
    fun copy(doc: SchematicDocument, board: LoadedBoard, items: IntArray, x: Double, y: Double): String? =
        doc.withHandleOrNull { dh -> board.withHandleOrNull { bh -> NativeCore.schDocCopy(dh, bh, items, x, y) } }

    /** Pastes into the open sheet; returns the document position of the first pasted item. */
    fun paste(doc: SchematicDocument, board: LoadedBoard, text: String, x: Double, y: Double): Int {
        var first = -1
        runEdit(doc, board) { dh, bh -> first = NativeCore.schEditPaste(dh, bh, text, x, y)?.getOrNull(1) ?: -1 }
        return first
    }

    /** Rotates a symbol or label by 90° counter-clockwise. */
    fun rotate(doc: SchematicDocument, board: LoadedBoard, item: IntArray) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditRotate(dh, bh, item)
        }
    }

    /** Mirrors a symbol or label: [mirrorX] = true flips vertically (KiCad X), false horizontally (Y). */
    fun mirror(doc: SchematicDocument, board: LoadedBoard, item: IntArray, mirrorX: Boolean) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditMirror(dh, bh, item, mirrorX)
        }
    }

    /** Deletes packed items (`IntArray(5 * n)`). */
    fun delete(doc: SchematicDocument, board: LoadedBoard, items: IntArray) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditDelete(dh, bh, items)
        }
    }

    /** Sets a field (e.g. "Footprint", "Datasheet", user fields) on a symbol. */
    fun setField(doc: SchematicDocument, board: LoadedBoard, symbol: Int, name: String, value: String) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditSetField(dh, bh, symbol, name, value)
        }
    }

    /** Sets the text of a label. */
    fun setLabelText(doc: SchematicDocument, board: LoadedBoard, label: Int, text: String) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditSetLabelText(dh, bh, label, text)
        }
    }

    /** Adds a wire polyline from interleaved `x, y` pairs (mm). */
    fun addWire(doc: SchematicDocument, board: LoadedBoard, xy: DoubleArray) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditAddWire(dh, bh, xy)
        }
    }

    /** [everySheet]: what is changed on the open sheet is changed on the others too. */
    fun setPage(doc: SchematicDocument, board: LoadedBoard, page: PageSettings, everySheet: Boolean) {
        runEdit(doc, board) { dh, bh -> NativeCore.schEditSetPage(dh, bh, page.texts, page.width, page.height, everySheet) }
    }

    /** Adds a bus polyline from interleaved `x, y` pairs (mm). */
    fun addBus(doc: SchematicDocument, board: LoadedBoard, xy: DoubleArray) {
        runEdit(doc, board) { dh, bh -> NativeCore.schEditAddBus(dh, bh, xy) }
    }

    /** Takes nets out of a bus side by side, near [at]; [toLeft] and [up]: the side the entries go to. */
    fun unfoldBus(
        doc: SchematicDocument,
        board: LoadedBoard,
        line: Int,
        at: PointD,
        nets: List<String>,
        toLeft: Boolean,
        up: Boolean,
    ) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditUnfoldBus(
                dh, bh, line, at.x, at.y, nets.joinToString("\n"), if (toLeft) -1 else 1, if (up) -1 else 1,
            )
        }
    }

    /** Adds a sub-sheet of [width] x [height] mm; [file]: one of the project's, null for a new one. */
    fun addSheet(
        doc: SchematicDocument,
        board: LoadedBoard,
        at: PointD,
        width: Double,
        height: Double,
        name: String,
        file: String?,
    ) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditAddSheet(dh, bh, at.x, at.y, width, height, name, file.orEmpty())
        }
    }

    fun setSheetName(doc: SchematicDocument, board: LoadedBoard, sheet: Int, name: String) {
        runEdit(doc, board) { dh, bh -> NativeCore.schEditSetSheetName(dh, bh, sheet, name) }
    }

    /** A pin for every hierarchical label inside the sheet that has none; returns how many. */
    fun importSheetPins(doc: SchematicDocument, board: LoadedBoard, sheet: Int): Int {
        var added = 0
        runEdit(doc, board) { dh, bh -> added = NativeCore.schEditImportSheetPins(dh, bh, sheet) }
        return added
    }

    fun setLabelShape(doc: SchematicDocument, board: LoadedBoard, label: Int, shape: Int) {
        runEdit(doc, board) { dh, bh -> NativeCore.schEditSetLabelShape(dh, bh, label, shape) }
    }

    /** What the selection card can do with [item] beyond moving it; null for other items. */
    fun itemInfo(board: LoadedBoard, item: PickedItem): SchematicItemInfo? = when (item.itemType) {
        ItemType.SCH_SHEET -> board.childSheet(item.index)?.let { child ->
            SchematicItemInfo(
                item = item,
                name = board.sheets.getOrNull(child)?.name.orEmpty(),
                missingPins = board.withHandleOrNull { NativeCore.schSheetMissingPins(it, item.index) } ?: 0,
            )
        }

        ItemType.SCH_LABEL -> board.withHandleOrNull { h ->
            SchematicItemInfo(
                item = item,
                name = NativeCore.schLabelText(h, item.index),
                labelShape = NativeCore.schLabelShape(h, item.index).takeIf { it >= 0 },
            )
        }

        ItemType.SCH_WIRE -> board.withHandleOrNull { NativeCore.schBusNets(it, item.index) }?.let { nets ->
            val box = board.boundsOf(item, wholeNet = false)
            SchematicItemInfo(
                item = item,
                busNets = nets.toList(),
                busIsFlat = box == null || box.maxX - box.minX >= box.maxY - box.minY,
            )
        }

        else -> null
    }

    /**
     * Adds a label.
     * [kind]: 0 local, 1 global, 2 hierarchical.
     * [angle]: 0, 90, 180, 270 degrees.
     */
    fun addLabel(doc: SchematicDocument, board: LoadedBoard, x: Double, y: Double, text: String, kind: Int, angle: Int) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditAddLabel(dh, bh, x, y, text, kind, angle)
        }
    }

    /** Places a library symbol and returns the reference it got (see [NativeCore.schEditAddSymbol]). */
    fun addSymbol(
        doc: SchematicDocument,
        board: LoadedBoard,
        library: String,
        symbol: ByteArray,
        unit: Int,
        x: Double,
        y: Double,
        angle: Int,
    ): String {
        var placed = ""
        runEdit(doc, board) { dh, bh ->
            placed = NativeCore.schEditAddSymbol(dh, bh, library, symbol, unit, x, y, angle, "")
        }
        return placed
    }

    /** Adds a no-connect flag at (x, y). */
    fun addNoConnect(doc: SchematicDocument, board: LoadedBoard, x: Double, y: Double) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditAddNoConnect(dh, bh, x, y)
        }
    }

    /** Adds a junction at (x, y). */
    fun addJunction(doc: SchematicDocument, board: LoadedBoard, x: Double, y: Double) {
        runEdit(doc, board) { dh, bh ->
            NativeCore.schEditAddJunction(dh, bh, x, y)
        }
    }

    /**
     * Bulk-annotates all sheets of the schematic ([order]: 0 = by X, 1 = by Y; [reset]: renumber
     * all symbols). Returns how many references changed.
     */
    fun annotate(doc: SchematicDocument, board: LoadedBoard, order: Int, reset: Boolean): Int {
        var changed = 0
        runEdit(doc, board) { dh, bh ->
            changed = NativeCore.schEditAnnotate(dh, bh, order, reset)
        }
        return changed
    }

    /**
     * Previews an orthogonal wire from interleaved `x, y` stroke pairs.
     * Returns empty array when no wire is produced, else `[startKind, endKind, x0, y0, ...]`
     * where anchor kinds match `KP_SCH_ANCHOR_*`.
     */
    fun routePreview(board: LoadedBoard, xy: DoubleArray, grid: Double, snapRadius: Double): DoubleArray {
        return board.withHandleOrNull { bh ->
            NativeCore.schEditRoute(bh, xy, grid, snapRadius)
        } ?: DoubleArray(0)
    }

    /**
     * Snaps a schematic tap to the nearest connection point within [snapRadius], else a nearby wire
     * grid point or [grid] (mm, 0 = 1.27). Returns `null` if [board] is not a schematic sheet.
     */
    fun snap(board: LoadedBoard, x: Double, y: Double, grid: Double, snapRadius: Double): SchematicSnap? {
        val raw = board.withHandleOrNull { bh ->
            NativeCore.schSnap(bh, x, y, grid, snapRadius)
        } ?: return null
        if (raw.size < 3) return null
        return SchematicSnap(
            point = PointD(raw[1], raw[2]),
            anchorKind = raw[0].toInt(),
        )
    }
}

/** A selected sheet, label or bus, for the buttons of the selection card. */
data class SchematicItemInfo(
    val item: PickedItem,
    /** The name of a sheet or the text of a label. */
    val name: String? = null,
    /** Hierarchical labels inside the sheet without a pin on its box. */
    val missingPins: Int = 0,
    /** Direction of a global or hierarchical label (0..4). */
    val labelShape: Int? = null,
    /** The nets of a bus; empty when it has no name, null when it is none. */
    val busNets: List<String>? = null,
    val busIsFlat: Boolean = true,
)

/** Label kinds for [SchematicEdit.addLabel]. */
object LabelKind {
    const val LOCAL = 0
    const val GLOBAL = 1
    const val HIERARCHICAL = 2
}

/** What a schematic wire end or snap point attaches to (`KP_SCH_ANCHOR_*`). */
object SchematicAnchor {
    const val NONE = 0
    const val PIN = 1
    const val WIRE_END = 2
    const val WIRE = 3
    const val LABEL = 4
    const val JUNCTION = 5
    const val SHEET_PIN = 6
    const val BUS_ENTRY = 7
}

/** Snapped point on a schematic sheet with its `KP_SCH_ANCHOR_*` kind. */
data class SchematicSnap(
    val point: PointD,
    val anchorKind: Int,
)

/** Orthogonal schematic wire preview produced by [SchematicEdit.routePreview]. */
data class SchematicWirePreview(
    val points: List<PointD>,
    val startKind: Int,
    val endKind: Int,
) {
    val canCommit: Boolean get() = points.size >= 2

    fun toOverlayData(colorArgb: Int): RouteOverlayData {
        val segments = ArrayList<RouteTrackSegment>((points.size - 1).coerceAtLeast(0))
        for (i in 0 until points.size - 1) {
            val a = points[i]
            val b = points[i + 1]
            segments.add(RouteTrackSegment(a.x.toFloat(), a.y.toFloat(), b.x.toFloat(), b.y.toFloat()))
        }
        val anchors = if (points.size >= 2) listOf(points.first(), points.last()) else emptyList()
        return RouteOverlayData(
            colorArgb = colorArgb,
            blocked = false,
            width = 0.2,
            startAnchored = startKind != SchematicAnchor.NONE,
            endAnchored = endKind != SchematicAnchor.NONE,
            tracks = segments,
            vias = emptyList(),
            conflicts = emptyList(),
            anchors = anchors,
            shoved = emptyList(),
        )
    }
}
