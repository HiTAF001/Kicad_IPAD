// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

/** Item kinds of draw groups, matching `KP_KIND_*` in `kpcore.h`. */
enum class ItemKind(val raw: Int) {
    PAD(0),
    VIA(1),
    TRACK(2),
    GRAPHIC(3),
    TEXT(4),
    ZONE(5),
    WALL_PTH(6),
    WALL_NPTH(7),
    WALL_VIA(8),
    HOLE(9),
    LABEL0(10),
    LABEL1(11),
    LABEL2(12),
    LABEL3(13),
    LABEL4(14),
}

/** Selectable item types, matching `KP_ITEM_*` in `kpcore.h`. */
enum class ItemType(val raw: Int) {
    NOTHING(0),
    PAD(1),
    VIA(2),
    TRACK(3),
    ARC(4),
    FOOTPRINT(5),
    ZONE(6),
    SHAPE(7),
    TEXT(8),
    SCH_SYMBOL(9),
    SCH_PIN(10),
    SCH_WIRE(11),
    SCH_JUNCTION(12),
    SCH_LABEL(13),
    SCH_SHEET(14),
    SCH_NOTE(15),
    SCH_SHEET_PIN(16);

    companion object {
        fun fromRaw(raw: Int): ItemType = entries.firstOrNull { it.raw == raw } ?: NOTHING
    }
}

/** What a [LoadedBoard] shows, matching `KP_KIND_PCB/GERBER/SCHEMATIC` in `kpcore.h`. */
enum class BoardKind(val raw: Int) {
    PCB(0),
    GERBER(1),
    SCHEMATIC(2);

    companion object {
        fun fromRaw(raw: Int): BoardKind = entries.firstOrNull { it.raw == raw } ?: PCB
    }
}

/** Autodesk Eagle file kinds, matching `KP_EAGLE_*` in `kpcore.h`. */
object EagleKind {
    const val NONE: Int = 0
    const val BOARD: Int = 1
    const val SCHEMATIC: Int = 2
    const val LIBRARY: Int = 3
}

/** Layer slot kinds, matching `KP_LAYER_*` in `kpcore.h`. */
enum class LayerKind(val raw: Int) {
    COPPER(0),
    SILK(1),
    MASK(2),
    PASTE(3),
    ADHESIVE(4),
    FAB(5),
    COURTYARD(6),
    EDGE(7),
    MARGIN(8),
    USER(9),
    VIRTUAL_SLOT(10);

    companion object {
        fun fromRaw(raw: Int): LayerKind = entries.firstOrNull { it.raw == raw } ?: USER
    }
}

private const val RATSNEST_ITEM_KIND: Int = 100

/** Object categories the user can toggle in the Layers panel. */
enum class ObjectCategory(val kinds: IntArray) {
    TRACKS(intArrayOf(ItemKind.TRACK.raw)),
    VIAS(intArrayOf(ItemKind.VIA.raw)),
    PADS(intArrayOf(ItemKind.PAD.raw)),
    ZONES(intArrayOf(ItemKind.ZONE.raw)),
    GRAPHICS(intArrayOf(ItemKind.GRAPHIC.raw)),
    TEXTS(intArrayOf(ItemKind.TEXT.raw)),
    HOLES(
        intArrayOf(
            ItemKind.WALL_PTH.raw,
            ItemKind.WALL_NPTH.raw,
            ItemKind.WALL_VIA.raw,
            ItemKind.HOLE.raw,
        ),
    ),
    LABELS(
        intArrayOf(
            ItemKind.LABEL0.raw,
            ItemKind.LABEL1.raw,
            ItemKind.LABEL2.raw,
            ItemKind.LABEL3.raw,
            ItemKind.LABEL4.raw,
        ),
    ),
    RATSNEST(intArrayOf(RATSNEST_ITEM_KIND));

    companion object {
        /** Pseudo item kind for airwires (not a mesh kind, ignored by picking). */
        const val RATSNEST_KIND: Int = RATSNEST_ITEM_KIND
    }
}

/** 2D point in board millimetres. */
data class PointD(val x: Double, val y: Double)

/** Axis-aligned rectangle in board millimetres. */
data class BoardBounds(
    val minX: Double,
    val minY: Double,
    val maxX: Double,
    val maxY: Double,
) {
    val width: Double get() = maxX - minX
    val height: Double get() = maxY - minY
    val midX: Double get() = (minX + maxX) / 2.0
    val midY: Double get() = (minY + maxY) / 2.0
}

/** All 23 fields of `kp_stats`. */
data class BoardStats(
    val footprints: Int,
    val pads: Int,
    val tracks: Int,
    val arcs: Int,
    val vias: Int,
    val zones: Int,
    val keepouts: Int,
    val nets: Int,
    val copperLayers: Int,
    val graphics: Int,
    val texts: Int,
    val holes: Int,
    val widthMm: Double,
    val heightMm: Double,
    val thicknessMm: Double,
    val fileVersion: Int,
    val warningCount: Int,
    val vertexCount: Long,
    val triangleCount: Long,
    val parseMs: Double,
    val meshMs: Double,
    val unconnected: Int,
    val connMs: Double,
) {
    companion object {
        fun fromArray(a: DoubleArray): BoardStats = BoardStats(
            footprints = a.getOrElse(0) { 0.0 }.toInt(),
            pads = a.getOrElse(1) { 0.0 }.toInt(),
            tracks = a.getOrElse(2) { 0.0 }.toInt(),
            arcs = a.getOrElse(3) { 0.0 }.toInt(),
            vias = a.getOrElse(4) { 0.0 }.toInt(),
            zones = a.getOrElse(5) { 0.0 }.toInt(),
            keepouts = a.getOrElse(6) { 0.0 }.toInt(),
            nets = a.getOrElse(7) { 0.0 }.toInt(),
            copperLayers = a.getOrElse(8) { 0.0 }.toInt(),
            graphics = a.getOrElse(9) { 0.0 }.toInt(),
            texts = a.getOrElse(10) { 0.0 }.toInt(),
            holes = a.getOrElse(11) { 0.0 }.toInt(),
            widthMm = a.getOrElse(12) { 0.0 },
            heightMm = a.getOrElse(13) { 0.0 },
            thicknessMm = a.getOrElse(14) { 0.0 },
            fileVersion = a.getOrElse(15) { 0.0 }.toInt(),
            warningCount = a.getOrElse(16) { 0.0 }.toInt(),
            vertexCount = a.getOrElse(17) { 0.0 }.toLong(),
            triangleCount = a.getOrElse(18) { 0.0 }.toLong(),
            parseMs = a.getOrElse(19) { 0.0 },
            meshMs = a.getOrElse(20) { 0.0 },
            unconnected = a.getOrElse(21) { 0.0 }.toInt(),
            connMs = a.getOrElse(22) { 0.0 },
        )
    }
}

/** One layer slot of a board or schematic. */
data class LayerSlot(
    val id: Int,
    val name: String,
    val display: String,
    val kind: LayerKind,
    val side: Int,
    val sortFront: Int,
    val sortBack: Int,
    val defaultVisible: Boolean,
    val hasContent: Boolean,
    val parentSlot: Int,
    val viewSide: Int,
    val boardLayer: Int,
    val colorArgb: Int,
) {
    /** Name shown in the layer list: user name, plus canonical name as subtitle when different. */
    val title: String get() = display.ifEmpty { name }
    val subtitle: String?
        get() = if (display.isEmpty() || display == name || name.startsWith("Sch.")) null else name
}

/** One sheet of a schematic hierarchy. */
data class SheetEntry(
    val id: Int,
    val parent: Int,
    val sheetItem: Int,
    val depth: Int,
    val name: String,
    val page: String,
    val file: String,
) {
    fun displayTitle(rootLabel: String): String = name.ifEmpty { rootLabel }
}

/** A symbol somewhere in a schematic hierarchy (for search). */
data class SchematicSymbolEntry(
    val id: Int,
    val sheet: Int,
    val index: Int,
    val reference: String,
    val value: String,
)

/** A footprint (or sheet symbol) entry for search and demos. */
data class FootprintEntry(
    val id: Int,
    val reference: String,
    val value: String,
    val back: Boolean,
    val padCount: Int,
)

/** A named net entry. */
data class NetEntry(
    val id: Int,
    val name: String,
)

/** A selectable item on the board or schematic, mirroring `kp_item`. */
data class PickedItem(
    val type: Int,
    val index: Int,
    val footprint: Int = -1,
    val net: Int = 0,
    val layer: Int = -1,
) {
    val itemType: ItemType get() = ItemType.fromRaw(type)

    fun toIntArray(): IntArray = intArrayOf(type, index, footprint, net, layer)

    companion object {
        fun net(net: Int): PickedItem = PickedItem(type = ItemType.NOTHING.raw, index = -1, net = net)

        fun footprint(index: Int): PickedItem =
            PickedItem(type = ItemType.FOOTPRINT.raw, index = index, footprint = index)

        fun symbol(index: Int): PickedItem =
            PickedItem(type = ItemType.SCH_SYMBOL.raw, index = index)

        fun fromArray(arr: IntArray, offset: Int): PickedItem = PickedItem(
            type = arr[offset],
            index = arr[offset + 1],
            footprint = arr[offset + 2],
            net = arr[offset + 3],
            layer = arr[offset + 4],
        )
    }
}

/** One key/value row of an item or net description. */
data class InfoRow(
    val id: Int,
    val key: String,
    val value: String,
)

/** Description produced by the core: a title and key/value rows. */
data class ItemDescription(
    val title: String,
    val rows: List<InfoRow>,
) {
    fun valueFor(key: String): String? = rows.firstOrNull { it.key == key }?.value

    companion object {
        val EMPTY = ItemDescription("", emptyList())

        /** Parses `"Title\nKey\tValue\n..."`. */
        fun parse(text: String): ItemDescription {
            if (text.isEmpty()) return EMPTY
            val lines = text.split('\n')
            val title = lines.firstOrNull().orEmpty()
            val rows = ArrayList<InfoRow>()
            for (i in 1 until lines.size) {
                val line = lines[i]
                val tab = line.indexOf('\t')
                if (tab >= 0) {
                    rows.add(
                        InfoRow(
                            id = i - 1,
                            key = line.substring(0, tab),
                            value = line.substring(tab + 1),
                        ),
                    )
                }
            }
            return ItemDescription(title = title, rows = rows)
        }
    }
}

/** What is selected and what the user can cycle through at the same spot. */
data class Selection(
    val item: PickedItem,
    val info: ItemDescription,
    val netInfo: ItemDescription?,
    val candidates: List<PickedItem>,
    val candidateIndex: Int,
    val tapPoint: PointD?,
)

/** What the renderer should highlight: [item], plus [others] of a multi-selection. */
data class HighlightSpec(
    val item: PickedItem,
    val wholeNet: Boolean,
    val others: List<PickedItem> = emptyList(),
) {
    /** Every highlighted item, 5 ints each. */
    fun toIntArray(): IntArray =
        if (others.isEmpty()) item.toIntArray() else (listOf(item) + others).toIntArray()
}

/** Packs items as `kp_item`s, 5 ints each. */
fun List<PickedItem>.toIntArray(): IntArray {
    val out = IntArray(size * 5)
    forEachIndexed { i, it -> it.toIntArray().copyInto(out, i * 5) }
    return out
}

/** Unpacks `kp_item`s, 5 ints each. */
fun IntArray.toPickedItems(): List<PickedItem> = List(size / 5) { PickedItem.fromArray(this, it * 5) }

/** What clipboard text holds (`KP_CLIP_*`). */
object ClipboardKind {
    const val NONE = 0
    const val BOARD = 1
    const val FOOTPRINT = 2
    const val SCHEMATIC = 3
}

/** A selection rectangle in board millimetres: drawn left to right it takes only what lies inside. */
data class SelectRect(val start: PointD, val end: PointD) {
    val inside: Boolean get() = end.x >= start.x
}

/** Asks the canvas to frame a region. */
data class FocusRequest(
    val bounds: BoardBounds,
    val id: Int,
    val reserveRight: Boolean,
    /** A bar over the board, in surface pixels: the region only comes out from under it, or into view. */
    val besideBar: BoardBounds? = null,
)

/** A built-in sample board or schematic shipped in APK assets under `samples/`. */
data class SampleBoard(
    val id: String,
    val resource: String = id,
    val schematics: List<String> = emptyList(),
    val startWithSchematic: Boolean = false,
    /** It has a .kicad_pro and a .kicad_dru. */
    val hasRules: Boolean = false,
)

/** One in-memory file with its name (relative path inside a folder, or file name). */
class NamedFile(
    val name: String,
    val data: ByteArray,
)

/** Anchor position (mm) and orientation (degrees) of a footprint. */
data class FootprintPose(
    val position: PointD,
    val angle: Double,
)

/** Diameter and hole size (mm) of a via. */
data class ViaGeometry(
    val size: Double,
    val drill: Double,
)

/** Track width and gap of a differential pair (mm). */
data class PairSize(val width: Double, val gap: Double) {
    companion object {
        /** Those of the pair's net class. */
        val OF_NET_CLASS = PairSize(0.0, 0.0)

        /** Offered when the project lists none. */
        val COMMON = listOf(
            PairSize(0.1, 0.1), PairSize(0.1, 0.15), PairSize(0.15, 0.15), PairSize(0.15, 0.2),
            PairSize(0.2, 0.15), PairSize(0.2, 0.2), PairSize(0.25, 0.25), PairSize(0.3, 0.3),
        )
    }
}

/** Where and how tracks are drawn with the route tool, matching `RouteSettings` in `App/LoadedBoard.swift`. */
data class RouteSettings(
    val slot: Int = -1,
    /** Millimetres; 0 = that of the track's net class, the via's too. */
    val width: Double = 0.0,
    val viaSize: Double = 0.0,
    val viaDrill: Double = 0.0,
    val shove: Boolean = true,
    /** Draw both tracks of a differential pair together, this wide and this far apart. */
    val pair: Boolean = false,
    val pairSize: PairSize = PairSize.OF_NET_CLASS,
)

/** Route tool configuration passed from Compose to the GL surface view. */
data class RouteToolConfig(
    val settings: RouteSettings,
    val colorArgb: Int,
    val allowFinger: Boolean,
    val isSchematicWire: Boolean = false,
)

/** One straight track segment in a route preview (mm). */
data class RouteTrackSegment(
    val x1: Float,
    val y1: Float,
    val x2: Float,
    val y2: Float,
)

/** One via in a route preview (mm). */
data class RouteVia(
    val x: Float,
    val y: Float,
    val diameter: Float,
)

/** One conflict marker in a route preview (mm). */
data class RouteConflict(
    val x: Float,
    val y: Float,
    val isShort: Boolean,
)

/** One pushed-aside track segment of another net (mm). */
data class RouteShovedSegment(
    val x1: Float,
    val y1: Float,
    val x2: Float,
    val y2: Float,
    val width: Float,
)

/** Owns a native `kp_route` pointer and frees it on [close]. */
class RouteHandle(handle: Long) : AutoCloseable {
    private val lock = Any()
    private var nativeHandle: Long = handle

    fun <T> withHandleOrNull(block: (Long) -> T): T? = synchronized(lock) {
        val h = nativeHandle
        if (h == 0L) null else block(h)
    }

    override fun close() {
        val toFree = synchronized(lock) {
            val h = nativeHandle
            nativeHandle = 0L
            h
        }
        if (toFree != 0L) {
            NativeCore.routeFree(toFree)
        }
    }
}

/** A clean track built from a stroke, ready to display as a preview and commit to a document. */
class RoutePreview(
    val handle: RouteHandle,
    val ok: Boolean,
    val blocked: Boolean,
    val shorts: Boolean,
    val tooClose: Boolean,
    val startAnchored: Boolean,
    val endAnchored: Boolean,
    val net: Int,
    val length: Double,
    /** The other net of a pair drawn together (0 = one track), and the length of its new tracks. */
    val partner: Int,
    val partnerLength: Double,
    val message: String,
    val tracks: List<RouteTrackSegment>,
    val vias: List<RouteVia>,
    val conflicts: List<RouteConflict>,
    val anchors: List<PointD>,
    val width: Double,
    val shoved: List<RouteShovedSegment>,
    val shovedLines: Int,
) : AutoCloseable {
    val canCommit: Boolean get() = ok && !blocked && tracks.isNotEmpty()

    fun toOverlayData(colorArgb: Int): RouteOverlayData = RouteOverlayData(
        colorArgb = colorArgb,
        blocked = blocked,
        width = width,
        startAnchored = startAnchored,
        endAnchored = endAnchored,
        tracks = tracks,
        vias = vias,
        conflicts = conflicts,
        anchors = anchors,
        shoved = shoved,
    )

    override fun close() {
        handle.close()
    }
}

/** Pure-Kotlin route geometry snapshot drawn on the canvas without keeping a native `kp_route` alive. */
data class RouteOverlayData(
    val colorArgb: Int,
    val blocked: Boolean,
    val width: Double,
    val startAnchored: Boolean,
    val endAnchored: Boolean,
    val tracks: List<RouteTrackSegment>,
    val vias: List<RouteVia>,
    val conflicts: List<RouteConflict>,
    val anchors: List<PointD>,
    val shoved: List<RouteShovedSegment>,
)

// ---- Design rule check (Phase 4) ------------------------------------------------------------

/** A design rule check marker drawn on the board canvas, matching `DRCMarker` in `App/BoardRenderer.swift`. */
data class DRCMarker(
    val position: PointD,
    val isError: Boolean,
)

/** One problem reported by `kp_board_drc_rules`, matching `DRCEntry` in `App/LoadedBoard.swift`. */
data class DRCEntry(
    val id: Int,
    val code: Int,
    val key: String,
    val title: String,
    val isError: Boolean,
    val position: PointD,
    val message: String,
    val itemA: PickedItem?,
    val itemB: PickedItem?,
)

/** Complete design rule check result, matching `DRCReport` in `App/LoadedBoard.swift`. */
data class DRCReport(
    val entries: List<DRCEntry>,
    val errors: Int,
    val warnings: Int,
    /** `0` = KiCad defaults, `1` = board file (KiCad 5), `2` = project file (`.kicad_pro`). */
    val rulesSource: Int,
    val note: String,
    val milliseconds: Double,
)

// ---- Electrical rules check -----------------------------------------------------------------

/** Severity of an ERC violation, matching `KP_ERC_SEVERITY_*` in `kpcore.h`. */
enum class ERCSeverity(val raw: Int) {
    ERROR(0),
    WARNING(1),
    EXCLUSION(2);

    companion object {
        fun fromRaw(raw: Int): ERCSeverity = entries.firstOrNull { it.raw == raw } ?: WARNING
    }
}

/** One schematic item involved in an ERC violation (`kp_erc_item_info`). */
data class ERCItem(
    val id: Int,
    val position: PointD,
    val description: String,
    val uuid: String,
)

/** One problem reported by `kp_sch_erc`, matching `ERCEntry` in `App/LoadedBoard.swift`. */
data class ERCEntry(
    val id: Int,
    val code: Int,
    val key: String,
    val title: String,
    val severity: ERCSeverity,
    val sheet: Int,
    val position: PointD,
    val message: String,
    val items: List<ERCItem>,
) {
    val isError: Boolean get() = severity == ERCSeverity.ERROR
    val isWarning: Boolean get() = severity == ERCSeverity.WARNING
    val isExcluded: Boolean get() = severity == ERCSeverity.EXCLUSION
}

/** Complete electrical rules check result, matching `ERCReport` in `App/LoadedBoard.swift`. */
data class ERCReport(
    val entries: List<ERCEntry>,
    val errors: Int,
    val warnings: Int,
    val excluded: Int,
    val milliseconds: Double,
)

// ---- Fabrication outputs (Phase 5) ----------------------------------------------------------

/** Board house whose file names and BOM / CPL columns the outputs follow (`kp_board_fab_preset`). */
enum class FabPreset(val raw: Int) {
    GENERIC(0),
    JLCPCB(1),
    PCBWAY(2);

    companion object {
        fun fromRaw(raw: Int): FabPreset = entries.firstOrNull { it.raw == raw } ?: GENERIC
    }
}

/** One generated fabrication file, matching `FabFileEntry` in `App/LoadedBoard.swift`. */
class FabFileEntry(
    val id: Int,
    val name: String,
    val kind: String,
    val size: Int,
    /** Contents of the BOM and placement files (saved or shared on their own for assembly). */
    val data: ByteArray?,
)

/** Complete fabrication output package, matching `FabPackage` in `App/LoadedBoard.swift`. */
class FabPackage(
    val files: List<FabFileEntry>,
    val zip: ByteArray,
    /** Gerber and drill files only: what a board house's PCB upload takes (empty for generic). */
    val boardZip: ByteArray,
    val warnings: List<String>,
    val ok: Boolean,
)
