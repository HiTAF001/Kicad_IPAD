// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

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

    init {
        try {
            kind = BoardKind.fromRaw(NativeCore.boardKind(handle))
            isFabrication = kind == BoardKind.GERBER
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
