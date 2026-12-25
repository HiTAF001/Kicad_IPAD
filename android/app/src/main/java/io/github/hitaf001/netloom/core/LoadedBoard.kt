// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import java.time.OffsetDateTime
import java.time.format.DateTimeFormatter
import java.time.temporal.ChronoUnit

/**
 * Kotlin wrapper around a native `kp_board` handle (`std::shared_ptr<kp_board>` on the C++ side).
 *
 * Metadata is read once during construction (typically on `Dispatchers.Default`). Queries such as
 * picking, snapping, descriptions and bounds borrow the native handle safely via [withHandleOrNull]
 * so closing a replaced board never frees the native handle while another thread is using it.
 */
class LoadedBoard private constructor(
    val name: String,
    val fileSize: Int,
    handle: Long,
    val lineage: Int,
) : AutoCloseable {

    private val handleLock = Any()
    private var nativeHandle: Long = handle
    private var activeUsers: Int = 0
    private var releasePending: Boolean = false

    val kind: BoardKind
    val isFabrication: Boolean
    val stats: BoardStats
    val generator: String
    val generatorVersion: String
    val title: String
    val revision: String
    val company: String
    val date: String
    val slots: List<LayerSlot>
    val bounds: BoardBounds
    val hasContent: Boolean
    /** Nothing is on the board, or on any sheet of the schematic, yet. */
    val isBlank: Boolean
    val vertexBytes: Long
    val indexBytes: Long
    val warnings: List<String>
    val footprints: List<FootprintEntry>
    val nets: List<NetEntry>
    val background: FloatArray
    val sheetIndex: Int
    val sheets: List<SheetEntry>
    val missingSheetFiles: List<String>
    val schematicSymbols: List<SchematicSymbolEntry>

    val isSchematic: Boolean get() = kind == BoardKind.SCHEMATIC
    val isImported: Boolean get() = generator == "eagle"
    val currentSheet: SheetEntry? get() = sheets.getOrNull(sheetIndex)
    val copperSlots: List<LayerSlot>
        get() = slots.filter { it.kind == LayerKind.COPPER && it.parentSlot < 0 && it.boardLayer >= 0 }

    /** All real board layers (copper, silk, mask, fab, edge, margin, user, etc.). */
    val boardLayerSlots: List<LayerSlot>
        get() = slots.filter { it.parentSlot < 0 && it.boardLayer >= 0 }.distinctBy { it.boardLayer }

    /** Board layers that can hold text (everything except Edge.Cuts and Margin). */
    val textLayerSlots: List<LayerSlot>
        get() = boardLayerSlots.filter { it.kind != LayerKind.EDGE && it.kind != LayerKind.MARGIN }

    init {
        try {
            kind = BoardKind.fromRaw(NativeCore.boardKind(handle))
            isFabrication = kind == BoardKind.GERBER
            isBlank = !isFabrication && NativeCore.boardIsBlank(handle)
            background = NativeCore.background(handle)
            stats = BoardStats.fromArray(NativeCore.boardStats(handle))

            val strings = NativeCore.boardStrings(handle)
            generator = strings.getOrElse(0) { "" }
            generatorVersion = strings.getOrElse(1) { "" }
            title = strings.getOrElse(2) { "" }
            revision = strings.getOrElse(3) { "" }
            company = strings.getOrElse(4) { "" }
            date = strings.getOrElse(5) { "" }

            val rawSlots = NativeCore.slotInfo(handle)
            val rawSlotNames = NativeCore.slotNames(handle)
            val slotCount = rawSlots.size / 10
            val slotList = ArrayList<LayerSlot>(slotCount)
            for (i in 0 until slotCount) {
                val base = i * 10
                val nameBase = i * 2
                slotList.add(
                    LayerSlot(
                        id = i,
                        name = rawSlotNames.getOrElse(nameBase) { "" },
                        display = rawSlotNames.getOrElse(nameBase + 1) { "" },
                        kind = LayerKind.fromRaw(rawSlots[base]),
                        side = rawSlots[base + 1],
                        sortFront = rawSlots[base + 2],
                        sortBack = rawSlots[base + 3],
                        defaultVisible = rawSlots[base + 4] != 0,
                        hasContent = rawSlots[base + 5] != 0,
                        parentSlot = rawSlots[base + 6],
                        viewSide = rawSlots[base + 7],
                        boardLayer = rawSlots[base + 8],
                        colorArgb = rawSlots[base + 9],
                    ),
                )
            }
            slots = slotList

            val rawBounds = NativeCore.boardBounds(handle)
            val x0 = rawBounds.getOrElse(0) { 0.0 }
            val y0 = rawBounds.getOrElse(1) { 0.0 }
            val x1 = rawBounds.getOrElse(2) { 100.0 }
            val y1 = rawBounds.getOrElse(3) { 100.0 }
            hasContent = x0 <= x1 && y0 <= y1
            bounds = if (hasContent) {
                BoardBounds(x0, y0, x1, y1)
            } else {
                BoardBounds(0.0, 0.0, 297.0, 210.0)
            }

            val meshBytes = NativeCore.boardMeshBytes(handle)
            vertexBytes = meshBytes.getOrElse(0) { 0L }
            indexBytes = meshBytes.getOrElse(1) { 0L }

            warnings = NativeCore.boardWarnings(handle).toList()

            val fpTexts = NativeCore.footprintTexts(handle)
            val fpNums = NativeCore.footprintNumbers(handle)
            val fpCount = minOf(fpTexts.size / 2, fpNums.size / 2)
            val fpList = ArrayList<FootprintEntry>(fpCount)
            for (i in 0 until fpCount) {
                fpList.add(
                    FootprintEntry(
                        id = i,
                        reference = fpTexts[i * 2],
                        value = fpTexts[i * 2 + 1],
                        back = fpNums[i * 2] != 0,
                        padCount = fpNums[i * 2 + 1],
                    ),
                )
            }
            footprints = fpList

            val rawNetNames = NativeCore.netNames(handle)
            val netList = ArrayList<NetEntry>(maxOf(0, rawNetNames.size - 1))
            for (i in 1 until rawNetNames.size) {
                val netName = rawNetNames[i]
                if (netName.isNotEmpty()) {
                    netList.add(NetEntry(id = i, name = netName))
                }
            }
            nets = netList

            if (kind == BoardKind.SCHEMATIC) {
                val sInfo = NativeCore.sheetInfo(handle)
                val sTexts = NativeCore.sheetTexts(handle)
                val sheetCount = if (sInfo.isNotEmpty()) (sInfo.size - 1) / 3 else 0
                val sheetList = ArrayList<SheetEntry>(sheetCount)
                for (i in 0 until sheetCount) {
                    val ib = i * 3
                    val tb = i * 3
                    sheetList.add(
                        SheetEntry(
                            id = i,
                            parent = sInfo[ib],
                            sheetItem = sInfo[ib + 1],
                            depth = sInfo[ib + 2],
                            name = sTexts.getOrElse(tb) { "" },
                            page = sTexts.getOrElse(tb + 1) { "" },
                            file = sTexts.getOrElse(tb + 2) { "" },
                        ),
                    )
                }
                sheets = sheetList
                sheetIndex = if (sInfo.isNotEmpty()) sInfo.last() else 0
                missingSheetFiles = NativeCore.missingSheetFiles(handle).toList()

                val symNums = NativeCore.symbolNumbers(handle)
                val symTexts = NativeCore.symbolTexts(handle)
                val symCount = minOf(symNums.size / 2, symTexts.size / 2)
                val symList = ArrayList<SchematicSymbolEntry>(symCount)
                for (i in 0 until symCount) {
                    val ref = symTexts[i * 2]
                    if (ref.startsWith('#')) continue
                    symList.add(
                        SchematicSymbolEntry(
                            id = i,
                            sheet = symNums[i * 2],
                            index = symNums[i * 2 + 1],
                            reference = ref,
                            value = symTexts[i * 2 + 1],
                        ),
                    )
                }
                schematicSymbols = symList
            } else {
                sheets = emptyList()
                sheetIndex = 0
                missingSheetFiles = emptyList()
                schematicSymbols = emptyList()
            }
        } catch (t: Throwable) {
            nativeHandle = 0L
            NativeCore.freeBoard(handle)
            throw t
        }
    }

    /** Borrows the native board handle safely while [block] runs; returns `null` if already closed. */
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
            NativeCore.freeBoard(toFree)
        }
    }

    /**
     * Marks this board closed and frees its native handle immediately if unused, or as soon as
     * the last active caller finishes.
     */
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
            NativeCore.freeBoard(toFree)
        }
    }

    /** Opens another sheet of the same schematic without re-parsing (call off the main thread). */
    fun openSheet(index: Int): LoadedBoard {
        val newHandle = withHandleOrNull { h -> NativeCore.openSheet(h, index) }
            ?: throw NetloomException("The sheet could not be opened.")
        return LoadedBoard(name = name, fileSize = fileSize, handle = newHandle, lineage = lineage)
    }

    // ---- Queries (main thread) --------------------------------------------------------------

    fun childSheet(sheetItem: Int): Int? {
        val child = withHandleOrNull { NativeCore.sheetForItem(it, sheetItem) } ?: -1
        return if (child >= 0) child else null
    }

    fun netSheets(net: Int): List<Int> {
        val arr = withHandleOrNull { NativeCore.netSheets(it, net) } ?: return emptyList()
        return arr.toList()
    }

    fun netPadCount(net: Int): Int =
        withHandleOrNull { NativeCore.netPadCount(it, net) } ?: 0

    /** Returns the pad count of a footprint/symbol. */
    fun footprintPadCount(index: Int): Int {
        val fp = footprints.getOrNull(index)
        return fp?.padCount ?: 0
    }

    fun pick(
        point: PointD,
        tolerance: Double,
        visible: ByteArray,
        hiddenKinds: Int,
        flipped: Boolean,
    ): List<PickedItem> {
        val raw = withHandleOrNull { h ->
            NativeCore.pick(h, point.x, point.y, tolerance, visible, hiddenKinds, flipped)
        } ?: return emptyList()
        val count = raw.size / 5
        val out = ArrayList<PickedItem>(count)
        for (i in 0 until count) {
            out.add(PickedItem.fromArray(raw, i * 5))
        }
        return out
    }

    /** Items in a rectangle; [inside] = only those entirely inside (KiCad's left-to-right drag). */
    fun pickRect(
        a: PointD,
        b: PointD,
        inside: Boolean,
        visible: ByteArray,
        hiddenKinds: Int,
        flipped: Boolean,
    ): List<PickedItem> {
        val raw = withHandleOrNull { h ->
            NativeCore.boardPickRect(h, a.x, a.y, b.x, b.y, inside, visible, hiddenKinds, flipped)
        } ?: return emptyList()
        return raw.toPickedItems()
    }

    /** Where KiCad rotates and flips these board items. */
    fun selectionCentre(items: List<PickedItem>): PointD? {
        val raw = withHandleOrNull { h -> NativeCore.boardSelectionCentre(h, items.toIntArray()) } ?: return null
        return if (raw.size >= 2) PointD(raw[0], raw[1]) else null
    }

    /** Board items made from document items at or after [first] (pasted ones). */
    fun itemsSince(first: Int): List<PickedItem> =
        withHandleOrNull { h -> NativeCore.boardItemsSince(h, first) }?.toPickedItems().orEmpty()

    /** The footprint of a symbol of [schematic] (any sheet of it), or null. */
    fun crossFootprint(schematic: LoadedBoard, sheet: Int, symbol: Int): Int? {
        val fp = withHandleOrNull { pcb ->
            schematic.withHandleOrNull { sch -> NativeCore.crossFootprint(pcb, sch, sheet, symbol) }
        } ?: return null
        return fp.takeIf { it >= 0 }
    }

    /** The symbols (sheet, index) of a footprint in [schematic]. */
    fun crossSymbols(schematic: LoadedBoard, footprint: Int): List<Pair<Int, Int>> {
        val raw = withHandleOrNull { pcb ->
            schematic.withHandleOrNull { sch -> NativeCore.crossSymbols(pcb, sch, footprint) }
        } ?: return emptyList()
        return List(raw.size / 2) { raw[it * 2] to raw[it * 2 + 1] }
    }

    fun snap(point: PointD, tolerance: Double, visible: ByteArray): PointD? {
        val raw = withHandleOrNull { h ->
            NativeCore.snap(h, point.x, point.y, tolerance, visible)
        } ?: return null
        if (raw.size < 2) return null
        return PointD(raw[0], raw[1])
    }

    fun describe(item: PickedItem): ItemDescription {
        if (item.itemType == ItemType.NOTHING) {
            return describeNet(item.net)
        }
        val text = withHandleOrNull { h -> NativeCore.itemInfo(h, item.toIntArray()) }.orEmpty()
        return ItemDescription.parse(text)
    }

    /** Schematic: a field of a symbol on this sheet as KiCad shows it ("" if it has none). */
    fun symbolField(symbol: Int, name: String): String =
        withHandleOrNull { h -> NativeCore.symbolField(h, symbol, name) }.orEmpty()

    fun describeNet(net: Int): ItemDescription {
        if (net <= 0) return ItemDescription.EMPTY
        val text = withHandleOrNull { h -> NativeCore.netInfo(h, net) }.orEmpty()
        return ItemDescription.parse(text)
    }

    fun boundsOf(item: PickedItem, wholeNet: Boolean): BoardBounds? {
        val raw = withHandleOrNull { h ->
            NativeCore.itemBounds(h, item.toIntArray(), wholeNet)
        } ?: return null
        if (raw.size < 4) return null
        return BoardBounds(raw[0], raw[1], raw[2], raw[3])
    }

    /** Axis-aligned extent of all drawn vertices on default-visible layers, including footprint texts. */
    fun meshBounds(): BoardBounds? {
        val raw = withHandleOrNull { h -> NativeCore.meshBounds(h) } ?: return null
        if (raw.size < 4) return null
        return BoardBounds(raw[0], raw[1], raw[2], raw[3])
    }

    /**
     * Fit rectangle for a single-part preview (footprint or symbol): includes the full drawn mesh
     * extent on PCB previews so Reference and Value texts are never clipped.
     */
    fun previewFitBounds(item: PickedItem): BoardBounds {
        val f = boundsOf(item, wholeNet = false)
        if (isSchematic) {
            val base = f ?: return bounds
            val margin = 2.54
            return BoardBounds(
                minX = base.minX - margin,
                minY = base.minY - margin,
                maxX = base.maxX + margin,
                maxY = base.maxY + margin,
            )
        }
        val drawn = meshBounds()
        val seed = (if (hasContent) bounds else null) ?: drawn ?: f ?: return bounds
        var minX = seed.minX
        var minY = seed.minY
        var maxX = seed.maxX
        var maxY = seed.maxY
        if (f != null) {
            minX = minOf(minX, f.minX)
            minY = minOf(minY, f.minY)
            maxX = maxOf(maxX, f.maxX)
            maxY = maxOf(maxY, f.maxY)
        }
        if (drawn != null) {
            minX = minOf(minX, drawn.minX)
            minY = minOf(minY, drawn.minY)
            maxX = maxOf(maxX, drawn.maxX)
            maxY = maxOf(maxY, drawn.maxY)
        }
        return BoardBounds(minX, minY, maxX, maxY)
    }

    /** Anchor position (mm) and orientation (degrees) of a footprint. */
    fun footprintPose(index: Int): FootprintPose? {
        val raw = withHandleOrNull { h -> NativeCore.footprintPose(h, index) } ?: return null
        if (raw.size < 3) return null
        return FootprintPose(PointD(raw[0], raw[1]), raw[2])
    }

    fun trackWidth(item: PickedItem): Double =
        withHandleOrNull { h -> NativeCore.trackWidth(h, item.toIntArray()) } ?: 0.0

    fun viaGeometry(index: Int): ViaGeometry? {
        val raw = withHandleOrNull { h -> NativeCore.viaGeometry(h, index) } ?: return null
        if (raw.size < 2) return null
        return ViaGeometry(size = raw[0], drill = raw[1])
    }

    // ---- Edits (main thread; the document must not be in use elsewhere) ---------------------

    fun isCurrent(document: BoardDocument): Boolean =
        document.withHandleOrNull { dh ->
            withHandleOrNull { bh -> NativeCore.docIsCurrent(dh, bh) } ?: false
        } ?: false

    private inline fun runEdit(document: BoardDocument, op: (doc: Long, board: Long) -> Unit) {
        val ran = document.withHandleOrNull { dh ->
            withHandleOrNull { bh ->
                op(dh, bh)
                true
            } ?: false
        } ?: false
        if (!ran) {
            throw NetloomException("The edit could not be made.")
        }
    }

    fun setPage(page: PageSettings, document: BoardDocument) {
        runEdit(document) { doc, board -> NativeCore.editSetPage(doc, board, page.texts, page.width, page.height) }
    }

    fun moveFootprint(index: Int, dx: Double, dy: Double, document: BoardDocument) {
        runEdit(document) { doc, board ->
            NativeCore.editMoveFootprint(doc, board, index, dx, dy)
        }
    }

    fun rotateFootprint(index: Int, degrees: Double, document: BoardDocument) {
        runEdit(document) { doc, board ->
            NativeCore.editRotateFootprint(doc, board, index, degrees)
        }
    }

    /** Places a library footprint on the front side with its reference and value. */
    fun addFootprint(
        footprint: LibraryFootprint,
        position: PointD,
        angle: Double,
        reference: String,
        value: String,
        document: BoardDocument,
    ) {
        runEdit(document) { doc, board ->
            NativeCore.editAddFootprint(
                doc, board, footprint.text, footprint.id, position.x, position.y, angle, reference, value,
            )
        }
    }

    /** Places a library footprint on the front or, with [back], the back side. */
    fun placeFootprint(
        footprint: LibraryFootprint,
        position: PointD,
        angle: Double,
        back: Boolean,
        reference: String,
        value: String,
        document: BoardDocument,
    ) {
        runEdit(document) { doc, board ->
            NativeCore.editPlaceFootprint(
                doc, board, footprint.text, footprint.id, position.x, position.y, angle, back, reference, value,
            )
        }
    }

    fun moveItems(items: List<PickedItem>, dx: Double, dy: Double, document: BoardDocument) {
        runEdit(document) { doc, board -> NativeCore.editMoveItems(doc, board, items.toIntArray(), dx, dy) }
    }

    fun rotateItems(items: List<PickedItem>, centre: PointD, degrees: Double, document: BoardDocument) {
        runEdit(document) { doc, board ->
            NativeCore.editRotateItems(doc, board, items.toIntArray(), centre.x, centre.y, degrees)
        }
    }

    /** Flips to the other side about [centre], left / right as KiCad 10 does by default. */
    fun flipItems(items: List<PickedItem>, centre: PointD, document: BoardDocument) {
        runEdit(document) { doc, board ->
            NativeCore.editFlipItems(doc, board, items.toIntArray(), centre.x, centre.y, 0)
        }
    }

    fun deleteItems(items: List<PickedItem>, document: BoardDocument) {
        runEdit(document) { doc, board -> NativeCore.editDeleteItems(doc, board, items.toIntArray()) }
    }

    /** KiCad clipboard text of [items] relative to [reference], or null. */
    fun copy(items: List<PickedItem>, reference: PointD, document: BoardDocument): String? =
        document.withHandleOrNull { dh ->
            withHandleOrNull { bh -> NativeCore.docCopy(dh, bh, items.toIntArray(), reference.x, reference.y) }
        }

    /** Pastes clipboard text at [at]; returns the document position of the first pasted item. */
    fun paste(text: String, at: PointD, document: BoardDocument): Int {
        var first = -1
        runEdit(document) { doc, board ->
            first = NativeCore.editPaste(doc, board, text, at.x, at.y)?.getOrNull(1) ?: -1
        }
        return first
    }

    /** Copper layers and a rectangular outline (mm) for a board that is still blank; one undo step. */
    fun start(copperLayers: Int, width: Double, height: Double, document: BoardDocument) {
        runEdit(document) { doc, board ->
            NativeCore.editStartBoard(doc, board, copperLayers, width, height)
        }
    }

    /** Adds an Edge.Cuts outline: two points are the corners of a rectangle, more are a polygon. */
    fun addOutline(points: List<PointD>, document: BoardDocument) {
        val xy = DoubleArray(points.size * 2) { if (it % 2 == 0) points[it / 2].x else points[it / 2].y }
        runEdit(document) { doc, board ->
            NativeCore.editAddOutline(doc, board, xy)
        }
    }

    fun delete(item: PickedItem, document: BoardDocument) {
        runEdit(document) { doc, board ->
            NativeCore.editDelete(doc, board, item.toIntArray())
        }
    }

    /** Number of [ItemType.TEXT] or [ItemType.SHAPE] items on this board. */
    fun drawingCount(type: ItemType): Int {
        if (isSchematic) return 0
        return withHandleOrNull { h -> NativeCore.boardDrawingCount(h, type.raw) } ?: 0
    }

    /** Editable properties of a text item, or null for text boxes, tables and dimension texts. */
    fun textProps(item: PickedItem, document: BoardDocument): TextProps? {
        if (isSchematic || item.itemType != ItemType.TEXT) return null
        val packed = item.toIntArray()
        return document.withHandleOrNull { dh ->
            withHandleOrNull { bh ->
                val nums = NativeCore.docTextPropsNumbers(dh, bh, packed) ?: return@withHandleOrNull null
                if (nums.size < 13) return@withHandleOrNull null
                val text = NativeCore.docTextPropsText(dh, bh, packed) ?: return@withHandleOrNull null
                TextProps(
                    role = TextRole.fromRaw(nums[0].toInt()),
                    text = text,
                    layer = nums[1].toInt(),
                    width = nums[2],
                    height = nums[3],
                    thickness = nums[4],
                    angle = nums[5],
                    hAlign = nums[6].toInt().coerceIn(-1, 1),
                    vAlign = nums[7].toInt().coerceIn(-1, 1),
                    bold = nums[8] != 0.0,
                    italic = nums[9] != 0.0,
                    mirrored = nums[10].toInt() > 0,
                    knockout = nums[11] != 0.0,
                    visible = nums[12] != 0.0,
                )
            }
        }
    }

    /** Adds a board text at [at] (mm) in one undo step. */
    fun addText(at: PointD, props: TextProps, document: BoardDocument) {
        runEdit(document) { doc, board ->
            NativeCore.editAddText(doc, board, at.x, at.y, props.text, props.packedInts(), props.packedDoubles())
        }
    }

    /** Updates an existing text item's properties in one undo step. */
    fun setText(item: PickedItem, props: TextProps, document: BoardDocument) {
        runEdit(document) { doc, board ->
            NativeCore.editSetText(doc, board, item.toIntArray(), props.text, props.packedInts(), props.packedDoubles())
        }
    }

    /** Editable properties of a graphic shape, or null for dimension and text-box lines. */
    fun shapeProps(item: PickedItem, document: BoardDocument): ShapeProps? {
        if (isSchematic || item.itemType != ItemType.SHAPE) return null
        val packed = item.toIntArray()
        return document.withHandleOrNull { dh ->
            withHandleOrNull { bh ->
                val nums = NativeCore.docShapeProps(dh, bh, packed) ?: return@withHandleOrNull null
                if (nums.size < 4) return@withHandleOrNull null
                ShapeProps(
                    kind = ShapeKind.fromRaw(nums[0].toInt()),
                    layer = nums[1].toInt(),
                    width = nums[2],
                    filled = nums[3] != 0.0,
                )
            }
        }
    }

    /** Adds a graphic shape in one undo step. */
    fun addShape(points: List<PointD>, props: ShapeProps, document: BoardDocument) {
        val xy = DoubleArray(points.size * 2) { if (it % 2 == 0) points[it / 2].x else points[it / 2].y }
        runEdit(document) { doc, board ->
            NativeCore.editAddShape(doc, board, xy, props.kind.raw, props.layer, props.width, props.filled)
        }
    }

    /** Updates an existing graphic shape's layer, line width or fill in one undo step. */
    fun setShape(item: PickedItem, props: ShapeProps, document: BoardDocument) {
        runEdit(document) { doc, board ->
            NativeCore.editSetShape(doc, board, item.toIntArray(), props.layer, props.width, props.filled)
        }
    }

    fun setReferenceAndValue(index: Int, reference: String?, value: String?, document: BoardDocument) {
        if (reference == null && value == null) return
        runEdit(document) { doc, board ->
            NativeCore.editSetRefValue(doc, board, index, reference, value)
        }
    }

    fun setTrackWidth(item: PickedItem, width: Double, document: BoardDocument) {
        runEdit(document) { doc, board ->
            NativeCore.editSetTrackWidth(doc, board, item.toIntArray(), width)
        }
    }

    fun applyTune(tuner: TuneHandle, document: BoardDocument) {
        runEdit(document) { doc, board ->
            tuner.withHandleOrNull { t -> NativeCore.editApplyTune(doc, board, t) }
                ?: throw NetloomException("The edit could not be made.")
        }
    }

    fun setVia(index: Int, size: Double, drill: Double, document: BoardDocument) {
        runEdit(document) { doc, board ->
            NativeCore.editSetVia(doc, board, index, size, drill)
        }
    }

    // ---- Pencil / finger routing (main thread) ----------------------------------------------

    /** The project the core has for the sizes of a drawn pair. */
    private var routeRules: ByteArray? = null
    private var routeCustom: ByteArray? = null
    private var routeRulesSet = false

    /**
     * The clean track for a stroke, or both tracks of a pair. Clearances, and the sizes [settings] leaves open,
     * are those of the custom rules in [designRules] and the net classes in [project].
     */
    fun buildRoute(
        points: List<PointD>,
        settings: RouteSettings,
        tolerance: Double,
        snapRadius: Double,
        project: ByteArray?,
        designRules: ByteArray?,
    ): RoutePreview? {
        if (points.size < 2) return null
        val xy = FloatArray(points.size * 2)
        for (i in points.indices) {
            xy[i * 2] = points[i].x.toFloat()
            xy[i * 2 + 1] = points[i].y.toFloat()
        }

        val ptr = withHandleOrNull { h ->
            if (!routeRulesSet || routeRules !== project || routeCustom !== designRules) {
                NativeCore.boardSetRules(h, project, designRules)
                routeRules = project
                routeCustom = designRules
                routeRulesSet = true
            }
            if (settings.pair) {
                return@withHandleOrNull NativeCore.routeBuildPair(
                    board = h,
                    xy = xy,
                    slot = settings.slot,
                    width = settings.pairSize.width,
                    gap = settings.pairSize.gap,
                    tolerance = tolerance,
                    snapRadius = snapRadius,
                    viaSize = settings.viaSize,
                    viaDrill = settings.viaDrill,
                    shove = settings.shove,
                )
            }
            NativeCore.routeBuild(
                board = h,
                xy = xy,
                slot = settings.slot,
                width = settings.width,
                tolerance = tolerance,
                snapRadius = snapRadius,
                viaSize = settings.viaSize,
                viaDrill = settings.viaDrill,
                clearance = -1.0,
                shove = settings.shove,
            )
        } ?: 0L
        if (ptr == 0L) return null

        val owner = RouteHandle(ptr)
        return try {
            val info = NativeCore.routeInfo(ptr)
            val message = NativeCore.routeMessage(ptr)
            val rawTracks = NativeCore.routeShapes(ptr, 0)
            val rawVias = NativeCore.routeShapes(ptr, 1)
            val rawConflicts = NativeCore.routeShapes(ptr, 2)
            val rawAnchors = NativeCore.routeShapes(ptr, 3)
            val rawShoved = NativeCore.routeShapes(ptr, 4)

            val tracks = ArrayList<RouteTrackSegment>(rawTracks.size / 4)
            var i = 0
            while (i + 3 < rawTracks.size) {
                tracks.add(RouteTrackSegment(rawTracks[i], rawTracks[i + 1], rawTracks[i + 2], rawTracks[i + 3]))
                i += 4
            }

            val vias = ArrayList<RouteVia>(rawVias.size / 3)
            i = 0
            while (i + 2 < rawVias.size) {
                vias.add(RouteVia(rawVias[i], rawVias[i + 1], rawVias[i + 2]))
                i += 3
            }

            val conflicts = ArrayList<RouteConflict>(rawConflicts.size / 3)
            i = 0
            while (i + 2 < rawConflicts.size) {
                conflicts.add(RouteConflict(rawConflicts[i], rawConflicts[i + 1], rawConflicts[i + 2] > 0.5f))
                i += 3
            }

            val anchors = ArrayList<PointD>(rawAnchors.size / 2)
            i = 0
            while (i + 1 < rawAnchors.size) {
                anchors.add(PointD(rawAnchors[i].toDouble(), rawAnchors[i + 1].toDouble()))
                i += 2
            }

            val shoved = ArrayList<RouteShovedSegment>(rawShoved.size / 5)
            i = 0
            while (i + 4 < rawShoved.size) {
                shoved.add(
                    RouteShovedSegment(
                        x1 = rawShoved[i],
                        y1 = rawShoved[i + 1],
                        x2 = rawShoved[i + 2],
                        y2 = rawShoved[i + 3],
                        width = rawShoved[i + 4],
                    ),
                )
                i += 5
            }

            RoutePreview(
                handle = owner,
                ok = info.getOrElse(0) { 0.0 } != 0.0,
                blocked = info.getOrElse(1) { 0.0 } != 0.0,
                net = info.getOrElse(2) { 0.0 }.toInt(),
                startAnchored = info.getOrElse(3) { 0.0 } != 0.0,
                endAnchored = info.getOrElse(4) { 0.0 } != 0.0,
                shorts = info.getOrElse(7) { 0.0 } != 0.0,
                tooClose = info.getOrElse(8) { 0.0 } != 0.0,
                length = info.getOrElse(12) { 0.0 },
                partner = info.getOrElse(15) { 0.0 }.toInt(),
                partnerLength = info.getOrElse(16) { 0.0 },
                shovedLines = info.getOrElse(13) { 0.0 }.toInt(),
                message = message,
                tracks = tracks,
                vias = vias,
                conflicts = conflicts,
                anchors = anchors,
                width = info.getOrElse(17) { 0.0 },
                shoved = shoved,
            )
        } catch (t: Throwable) {
            owner.close()
            throw t
        }
    }

    fun commitRoute(route: RoutePreview, document: BoardDocument) {
        val ran = route.handle.withHandleOrNull { rh ->
            runEdit(document) { doc, board ->
                NativeCore.editAddRoute(doc, board, rh)
            }
            true
        } ?: false
        if (!ran) {
            throw NetloomException("The edit could not be made.")
        }
    }

    // ---- Design rule check & fabrication (off main thread) ----------------------------------

    /**
     * Runs the design rule check on this board (any thread; [withHandleOrNull] keeps the native
     * board alive while checking). Optional `.kicad_pro` ([project]) and `.kicad_dru` ([designRules])
     * bytes override the default rules.
     */
    fun runDRC(project: ByteArray?, designRules: ByteArray? = null): DRCReport {
        val empty = DRCReport(
            entries = emptyList(),
            errors = 0,
            warnings = 0,
            rulesSource = 0,
            note = "",
            milliseconds = 0.0,
        )
        return withHandleOrNull { h ->
            val drc = NativeCore.drcRun(
                board = h,
                projectJson = project?.takeIf { it.isNotEmpty() },
                rules = designRules?.takeIf { it.isNotEmpty() },
            )
            if (drc == 0L) return@withHandleOrNull empty
            try {
                val rawItems = NativeCore.drcItems(drc)
                val rawTexts = NativeCore.drcTexts(drc)
                val summary = NativeCore.drcSummary(drc)
                val titles = NativeCore.drcTitles()
                val count = rawItems.size / 17
                val entries = ArrayList<DRCEntry>(count)
                for (i in 0 until count) {
                    val base = i * 17
                    val code = rawItems[base].toInt()
                    val isError = rawItems[base + 1].toInt() == 0
                    val x = rawItems[base + 2]
                    val y = rawItems[base + 3]
                    val aType = rawItems[base + 5].toInt()
                    val itemA = if (aType != 0) {
                        PickedItem(
                            type = aType,
                            index = rawItems[base + 6].toInt(),
                            footprint = rawItems[base + 7].toInt(),
                            net = rawItems[base + 8].toInt(),
                            layer = rawItems[base + 9].toInt(),
                        )
                    } else {
                        null
                    }
                    val bType = rawItems[base + 10].toInt()
                    val itemB = if (bType != 0) {
                        PickedItem(
                            type = bType,
                            index = rawItems[base + 11].toInt(),
                            footprint = rawItems[base + 12].toInt(),
                            net = rawItems[base + 13].toInt(),
                            layer = rawItems[base + 14].toInt(),
                        )
                    } else {
                        null
                    }
                    entries.add(
                        DRCEntry(
                            id = i,
                            code = code,
                            key = titles.getOrElse(code * 2) { "" },
                            title = titles.getOrElse(code * 2 + 1) { "" },
                            isError = isError,
                            position = PointD(x, y),
                            message = rawTexts.getOrElse(i) { "" },
                            itemA = itemA,
                            itemB = itemB,
                        ),
                    )
                }
                val note = if (rawTexts.size > count) rawTexts[count] else ""
                DRCReport(
                    entries = entries,
                    errors = summary.getOrElse(0) { 0.0 }.toInt(),
                    warnings = summary.getOrElse(1) { 0.0 }.toInt(),
                    rulesSource = summary.getOrElse(2) { 0.0 }.toInt(),
                    note = note,
                    milliseconds = summary.getOrElse(3) { 0.0 },
                )
            } finally {
                NativeCore.drcFree(drc)
            }
        } ?: empty
    }

    /**
     * Runs the schematic electrical rules check across all sheets (any thread; [withHandleOrNull]
     * keeps the native board alive while checking). Optional `.kicad_pro` ([project]) bytes
     * override the default KiCad 10 ERC rules.
     */
    fun runErc(project: ByteArray?): ERCReport {
        val empty = ERCReport(
            entries = emptyList(),
            errors = 0,
            warnings = 0,
            excluded = 0,
            milliseconds = 0.0,
        )
        return withHandleOrNull { h ->
            val erc = NativeCore.ercRun(
                board = h,
                projectJson = project?.takeIf { it.isNotEmpty() },
            )
            if (erc == 0L) return@withHandleOrNull empty
            try {
                val rawViolations = NativeCore.ercViolations(erc)
                val rawItemCoords = NativeCore.ercItemCoords(erc)
                val rawItemTexts = NativeCore.ercItemTexts(erc)
                val rawMessages = NativeCore.ercMessages(erc)
                val summary = NativeCore.ercSummary(erc)
                val titles = NativeCore.ercTitles()
                val count = rawViolations.size / 6
                val entries = ArrayList<ERCEntry>(count)
                var itemOffset = 0
                for (i in 0 until count) {
                    val base = i * 6
                    val code = rawViolations[base].toInt()
                    val severity = ERCSeverity.fromRaw(rawViolations[base + 1].toInt())
                    val sheet = rawViolations[base + 2].toInt()
                    val itemCount = rawViolations[base + 3].toInt().coerceAtLeast(0)
                    val x = rawViolations[base + 4]
                    val y = rawViolations[base + 5]
                    val items = ArrayList<ERCItem>(itemCount)
                    for (j in 0 until itemCount) {
                        val coordBase = itemOffset * 2
                        val ix = rawItemCoords.getOrElse(coordBase) { 0.0 }
                        val iy = rawItemCoords.getOrElse(coordBase + 1) { 0.0 }
                        val desc = rawItemTexts.getOrElse(coordBase) { "" }
                        val uuid = rawItemTexts.getOrElse(coordBase + 1) { "" }
                        items.add(
                            ERCItem(
                                id = j,
                                position = PointD(ix, iy),
                                description = desc,
                                uuid = uuid,
                            ),
                        )
                        itemOffset += 1
                    }
                    val key = titles.getOrElse(code * 2) { "" }
                    val rawTitle = titles.getOrElse(code * 2 + 1) { "" }
                    entries.add(
                        ERCEntry(
                            id = i,
                            code = code,
                            key = key,
                            title = rawTitle.ifEmpty { key },
                            severity = severity,
                            sheet = sheet,
                            position = PointD(x, y),
                            message = rawMessages.getOrElse(i) { "" },
                            items = items,
                        ),
                    )
                }
                ERCReport(
                    entries = entries,
                    errors = summary.getOrElse(0) { 0.0 }.toInt(),
                    warnings = summary.getOrElse(1) { 0.0 }.toInt(),
                    excluded = summary.getOrElse(2) { 0.0 }.toInt(),
                    milliseconds = summary.getOrElse(3) { 0.0 },
                )
            } finally {
                NativeCore.ercFree(erc)
            }
        } ?: empty
    }

    /**
     * Generates Gerbers, drill files, BOM and placement files plus their ZIP archive(s) (any thread).
     */
    fun makeFabrication(
        baseName: String,
        useAuxOrigin: Boolean,
        preset: FabPreset = FabPreset.GENERIC,
    ): FabPackage {
        val empty = FabPackage(
            files = emptyList(),
            zip = ByteArray(0),
            boardZip = ByteArray(0),
            warnings = emptyList(),
            ok = false,
        )
        return withHandleOrNull { h ->
            val date = OffsetDateTime.now()
                .truncatedTo(ChronoUnit.SECONDS)
                .format(DateTimeFormatter.ISO_OFFSET_DATE_TIME)
            val fab = NativeCore.fabMake(h, baseName, date, useAuxOrigin, preset.raw)
            if (fab == 0L) return@withHandleOrNull empty
            try {
                val rawFiles = NativeCore.fabFiles(fab)
                val fileCount = rawFiles.size / 2
                val files = ArrayList<FabFileEntry>(fileCount)
                for (i in 0 until fileCount) {
                    val fileName = rawFiles[i * 2]
                    val kind = rawFiles[i * 2 + 1]
                    val bytes = NativeCore.fabFileData(fab, i)
                    val keep = (kind == "bom" || kind == "positions") && bytes.isNotEmpty()
                    files.add(
                        FabFileEntry(
                            id = i,
                            name = fileName,
                            kind = kind,
                            size = bytes.size,
                            data = if (keep) bytes else null,
                        ),
                    )
                }
                val warnings = NativeCore.fabWarnings(fab).toList()
                val zip = NativeCore.fabZip(fab, boardOnly = false)
                val boardZip = if (preset != FabPreset.GENERIC) {
                    NativeCore.fabZip(fab, boardOnly = true)
                } else {
                    ByteArray(0)
                }
                FabPackage(
                    files = files,
                    zip = zip,
                    boardZip = boardZip,
                    warnings = warnings,
                    ok = NativeCore.fabOk(fab),
                )
            } finally {
                NativeCore.fabFree(fab)
            }
        } ?: empty
    }

    companion object {
        fun looksLikeSchematic(data: ByteArray): Boolean =
            data.isNotEmpty() && NativeCore.dataIsSchematic(data)

        fun looksLikeFabrication(data: ByteArray): Boolean =
            data.isNotEmpty() && NativeCore.dataIsFab(data)

        fun eagleKind(data: ByteArray): Int =
            if (data.isEmpty()) EagleKind.NONE else NativeCore.dataEagleKind(data)

        /** Parses a `.kicad_pcb` or Autodesk Eagle `.brd` file (call off the main thread). */
        fun loadBoard(data: ByteArray, name: String): LoadedBoard {
            val handle = NativeCore.loadBoard(data)
            return LoadedBoard(name = name, fileSize = data.size, handle = handle, lineage = 0)
        }

        /** Builds a board from the current state of an editable [BoardDocument] (off main thread). */
        fun load(document: BoardDocument, name: String, fileSize: Int): LoadedBoard {
            val handle = document.withHandleOrNull { dh -> NativeCore.docBoard(dh) }
                ?: throw NetloomException("The board could not be built.")
            return LoadedBoard(name = name, fileSize = fileSize, handle = handle, lineage = document.lineage)
        }

        /**
         * Parses a schematic from its files (names relative to the project folder).
         * A negative [root] guesses the root sheet. Call off the main thread.
         */
        fun loadSchematic(files: List<NamedFile>, root: Int = -1, name: String): LoadedBoard {
            val names = Array(files.size) { files[it].name }
            val datas = Array(files.size) { files[it].data }
            val total = files.sumOf { it.data.size }
            val handle = NativeCore.loadSchematic(names, datas, root, 0)
            return LoadedBoard(name = name, fileSize = total, handle = handle, lineage = 0)
        }

        /** One library footprint alone on a board, for the library browser (off main thread). */
        fun loadFootprintPreview(text: ByteArray, name: String): LoadedBoard =
            LoadedBoard(name = name, fileSize = text.size, handle = NativeCore.footprintPreview(text), lineage = 0)

        /** One library symbol alone on a schematic sheet, for the new part preview (off main thread). */
        fun loadSymbolPreview(text: ByteArray, name: String): LoadedBoard =
            LoadedBoard(name = name, fileSize = text.size, handle = NativeCore.symbolPreview(text), lineage = 0)

        /** The part of the editor as it is now (`kp_part_board`); one lineage: the camera stays when the part changes. */
        fun fromPart(part: Long, grid: Double, name: String): LoadedBoard =
            LoadedBoard(name = name, fileSize = 0, handle = NativeCore.partBoard(part, grid), lineage = 1)

        /** Builds one sheet from the current state of an editable [SchematicDocument] (off main thread). */
        fun load(schematic: SchematicDocument, sheet: Int, name: String, fileSize: Int): LoadedBoard =
            LoadedBoard(name = name, fileSize = fileSize, handle = schematic.board(sheet), lineage = schematic.lineage)

        /** Parses Gerber, Excellon drill and ZIP archives as a view-only board (off main thread). */
        fun loadFabrication(files: List<NamedFile>, name: String): LoadedBoard {
            val names = Array(files.size) { files[it].name }
            val datas = Array(files.size) { files[it].data }
            val total = files.sumOf { it.data.size }
            val handle = NativeCore.loadFab(names, datas)
            return LoadedBoard(name = name, fileSize = total, handle = handle, lineage = 0)
        }
    }
}

/** Role of a board or footprint text (`KP_TEXT_*`). */
enum class TextRole(val raw: Int) {
    BOARD(0),
    REFERENCE(1),
    VALUE(2),
    FIELD(3),
    FOOTPRINT(4),
    ;

    val isFootprintText: Boolean get() = this != BOARD

    companion object {
        fun fromRaw(raw: Int): TextRole = entries.firstOrNull { it.raw == raw } ?: BOARD
    }
}

/** Properties of a board or footprint text (`kp_text_props`). */
data class TextProps(
    val role: TextRole = TextRole.BOARD,
    val text: String = "",
    val layer: Int = 0,
    val width: Double = 1.0,
    val height: Double = 1.0,
    val thickness: Double = 0.0,
    val angle: Double = 0.0,
    val hAlign: Int = 0,
    val vAlign: Int = 0,
    val bold: Boolean = false,
    val italic: Boolean = false,
    val mirrored: Boolean = false,
    val knockout: Boolean = false,
    val visible: Boolean = true,
) {
    fun packedInts(): IntArray = intArrayOf(
        layer,
        hAlign,
        vAlign,
        if (bold) 1 else 0,
        if (italic) 1 else 0,
        if (mirrored) 1 else 0,
        if (knockout) 1 else 0,
        if (visible) 1 else 0,
    )

    fun packedDoubles(): DoubleArray = doubleArrayOf(width, height, thickness, angle)
}

/** Kind of a board or footprint graphic shape (`KP_SHAPE_*`). */
enum class ShapeKind(val raw: Int) {
    LINE(0),
    RECT(1),
    CIRCLE(2),
    ARC(3),
    POLYGON(4),
    CURVE(5),
    ;

    val isFillable: Boolean get() = this == RECT || this == CIRCLE || this == POLYGON

    /** Number of tapped points that auto-finish this shape, or null for Polygon (uses Done). */
    val autoPointCount: Int?
        get() = when (this) {
            LINE, RECT, CIRCLE -> 2
            ARC -> 3
            POLYGON, CURVE -> null
        }

    companion object {
        fun fromRaw(raw: Int): ShapeKind = entries.firstOrNull { it.raw == raw } ?: LINE
    }
}

/** Properties of a graphic shape (`kp_shape_props`). */
data class ShapeProps(
    val kind: ShapeKind = ShapeKind.LINE,
    val layer: Int = 0,
    val width: Double = 0.15,
    val filled: Boolean = false,
)
