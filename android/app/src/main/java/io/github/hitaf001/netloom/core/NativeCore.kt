// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.res.AssetManager

/**
 * Direct JNI bindings to the C++ core (`kpcore.h`) and the OpenGL ES renderer (`BoardRenderer`).
 *
 * Board handles refer to a heap-allocated `std::shared_ptr<kp_board>` so the renderer can safely
 * finish a frame after the app closes a board. All other handles (`doc`, `schDoc`, `route`, `drc`,
 * `fab`, `update`, `zrules`, `renderer`) are plain native pointers owned by their Kotlin wrappers.
 *
 * A `kp_item` crosses as 5 consecutive `Int` values: `[type, index, footprint, net, layer]`.
 * Passing `null` for a nullable `ByteArray?` or `String?` forwards `NULL` to the C core.
 */
object NativeCore {
    init {
        System.loadLibrary("netloom")
    }

    // ---- Core & board loading (jni_board.cpp) -----------------------------------------------

    @JvmStatic
    external fun coreVersion(): String

    /** Installs English-to-current-language translations for core messages and descriptions. */
    @JvmStatic
    external fun setTranslations(keys: Array<String>, values: Array<String>)

    @JvmStatic
    external fun dataIsSchematic(data: ByteArray): Boolean

    @JvmStatic
    external fun dataIsFab(data: ByteArray): Boolean

    /** Returns `KP_EAGLE_*`: 0 none, 1 board, 2 schematic, 3 library. */
    @JvmStatic
    external fun dataEagleKind(data: ByteArray): Int

    /** Parses a `.kicad_pcb` (or Eagle `.brd`) and builds its mesh. Throws [NetloomException]. */
    @JvmStatic
    external fun loadBoard(bytes: ByteArray): Long

    /**
     * Loads a schematic sheet from parallel [names] and [datas].
     * A negative [root] guesses the root sheet (`kp_sch_guess_root`, falling back to 0).
     * Throws [NetloomException].
     */
    @JvmStatic
    external fun loadSchematic(names: Array<String>, datas: Array<ByteArray>, root: Int, sheet: Int): Long

    /** Loads Gerber / Excellon / zip fabrication files as a view-only board. Throws [NetloomException]. */
    @JvmStatic
    external fun loadFab(names: Array<String>, datas: Array<ByteArray>): Long

    /** Builds a preview board holding one `.kicad_mod` footprint at (0, 0). Throws [NetloomException]. */
    @JvmStatic
    external fun footprintPreview(bytes: ByteArray): Long

    /** Builds a schematic preview of the first symbol in a `.kicad_sym` library. Throws [NetloomException]. */
    @JvmStatic
    external fun symbolPreview(bytes: ByteArray): Long

    /** Opens another sheet of the same parsed schematic. Throws [NetloomException]. */
    @JvmStatic
    external fun openSheet(board: Long, sheet: Int): Long

    @JvmStatic
    external fun freeBoard(board: Long)

    // ---- Board queries & picking (jni_board.cpp) --------------------------------------------

    /** Nothing is on the board, or on any sheet of the schematic, yet. */
    @JvmStatic
    external fun boardIsBlank(board: Long): Boolean

    /** Returns `KP_KIND_*`: 0 PCB, 1 Gerber, 2 schematic. */
    @JvmStatic
    external fun boardKind(board: Long): Int

    /**
     * Returns all 23 fields of `kp_stats` in declaration order:
     * 0 footprints, 1 pads, 2 tracks, 3 arcs, 4 vias, 5 zones, 6 keepouts, 7 nets,
     * 8 copper_layers, 9 graphics, 10 texts, 11 holes, 12 width_mm, 13 height_mm,
     * 14 thickness_mm, 15 file_version, 16 warning_count, 17 vertex_count,
     * 18 triangle_count, 19 parse_ms, 20 mesh_ms, 21 unconnected, 22 conn_ms.
     */
    @JvmStatic
    external fun boardStats(board: Long): DoubleArray

    /**
     * Returns the 6 `KP_STR_*` metadata strings in order:
     * 0 generator, 1 generatorVersion, 2 title, 3 revision, 4 company, 5 date.
     */
    @JvmStatic
    external fun boardStrings(board: Long): Array<String>

    @JvmStatic
    external fun boardWarnings(board: Long): Array<String>

    /**
     * Returns 10 `Int` values per layer slot:
     * 0 kind (`KP_LAYER_*`), 1 side (-1 back, 0 none/inner, +1 front), 2 sort_front,
     * 3 sort_back, 4 default_visible (0/1), 5 hasContent (0/1), 6 parent_slot (-1 = none),
     * 7 view_side (+1 top, -1 bottom, 0 always), 8 board layer (-1 = virtual),
     * 9 colour packed as ARGB (`0xAARRGGBB`).
     */
    @JvmStatic
    external fun slotInfo(board: Long): IntArray

    /** Returns 2 strings per layer slot: `[name, display]`. */
    @JvmStatic
    external fun slotNames(board: Long): Array<String>

    /** Returns the canvas background colour as 4 floats: `[r, g, b, a]`. */
    @JvmStatic
    external fun background(board: Long): FloatArray

    /** Returns board bounds as 4 doubles: `[minX, minY, maxX, maxY]`. */
    @JvmStatic
    external fun boardBounds(board: Long): DoubleArray

    /** Returns the drawn extent of default-visible layers as 4 doubles `[minX, minY, maxX, maxY]`, or `null`. */
    @JvmStatic
    external fun meshBounds(board: Long): DoubleArray?

    /** Returns vertex and index buffer sizes in bytes: `[vertexBytes, indexBytes]`. */
    @JvmStatic
    external fun boardMeshBytes(board: Long): LongArray

    /** Returns 2 strings per footprint (or sheet symbol): `[reference, value]`. */
    @JvmStatic
    external fun footprintTexts(board: Long): Array<String>

    /** Returns 2 ints per footprint (or sheet symbol): `[back (0/1), padCount]`. */
    @JvmStatic
    external fun footprintNumbers(board: Long): IntArray

    /** Returns `[x, y, angle]` (mm, degrees) of a footprint, or `null` if invalid. */
    @JvmStatic
    external fun footprintPose(board: Long, index: Int): DoubleArray?

    /** Returns net names indexed by net id (index 0 is the empty unconnected net). */
    @JvmStatic
    external fun netNames(board: Long): Array<String>

    @JvmStatic
    external fun netPadCount(board: Long, net: Int): Int

    /**
     * Returns 3 ints per schematic sheet (`[parent, sheetItem, depth]`), followed by
     * the currently open sheet index as the final element (`length = 3 * count + 1`).
     */
    @JvmStatic
    external fun sheetInfo(board: Long): IntArray

    /** Returns 3 strings per schematic sheet: `[name, page, file]`. */
    @JvmStatic
    external fun sheetTexts(board: Long): Array<String>

    @JvmStatic
    external fun missingSheetFiles(board: Long): Array<String>

    /** Returns the child sheet index for a sheet box item, or -1. */
    @JvmStatic
    external fun sheetForItem(board: Long, sheetItem: Int): Int

    /** Returns the sheet indices on which a schematic net appears. */
    @JvmStatic
    external fun netSheets(board: Long, net: Int): IntArray

    /** Returns 2 ints per symbol across the schematic hierarchy: `[sheet, index]`. */
    @JvmStatic
    external fun symbolNumbers(board: Long): IntArray

    /** Returns 2 strings per symbol across the schematic hierarchy: `[reference, value]`. */
    @JvmStatic
    external fun symbolTexts(board: Long): Array<String>

    /**
     * Picks up to 16 items under `(x, y)` (mm), best first.
     * Returns 5 ints per item: `[type, index, footprint, net, layer]`.
     */
    @JvmStatic
    external fun pick(
        board: Long,
        x: Double,
        y: Double,
        tolerance: Double,
        visible: ByteArray,
        hiddenKinds: Int,
        flipped: Boolean,
    ): IntArray

    /** Returns `[x, y]` of the nearest visible pad/via within [tolerance] (mm), or `null`. */
    @JvmStatic
    external fun snap(board: Long, x: Double, y: Double, tolerance: Double, visible: ByteArray): DoubleArray?

    /** Returns `"Title\nKey\tValue\n..."` for an item (`IntArray(5)`). */
    @JvmStatic
    external fun itemInfo(board: Long, item: IntArray): String

    /** Schematic: a field of a symbol on the board's sheet as KiCad shows it ("" if it has none). */
    @JvmStatic
    external fun symbolField(board: Long, symbol: Int, name: String): String

    /** Returns `"Title\nKey\tValue\n..."` for a net. */
    @JvmStatic
    external fun netInfo(board: Long, net: Int): String

    /** Returns `[minX, minY, maxX, maxY]` of an item (or whole net), or `null` if empty. */
    @JvmStatic
    external fun itemBounds(board: Long, item: IntArray, wholeNet: Boolean): DoubleArray?

    @JvmStatic
    external fun trackWidth(board: Long, item: IntArray): Double

    /** Returns `[size, drill]` (mm) of a via, or `null` for a bad index. */
    @JvmStatic
    external fun viaGeometry(board: Long, index: Int): DoubleArray?

    @JvmStatic
    external fun airwireCount(board: Long): Int

    /** Returns the net index for [name], or -1. */
    @JvmStatic
    external fun netFind(board: Long, name: String): Int

    /** Returns the layer slot for a board layer id, or -1. */
    @JvmStatic
    external fun slotForLayer(board: Long, layer: Int): Int

    // ---- OpenGL ES renderer (jni_board.cpp) -------------------------------------------------

    @JvmStatic
    external fun rendererCreate(): Long

    @JvmStatic
    external fun rendererFree(renderer: Long)

    /** Sets the board to draw, or passes 0 to clear. */
    @JvmStatic
    external fun rendererSetBoard(renderer: Long, board: Long)

    @JvmStatic
    external fun rendererSetView(
        renderer: Long,
        visible: ByteArray,
        hiddenKinds: Int,
        ratsnest: Boolean,
        flipped: Boolean,
    )

    /** Highlights [item] (`IntArray(5)`) or its whole net; pass `null` to clear. */
    @JvmStatic
    external fun rendererSetHighlight(renderer: Long, item: IntArray?, wholeNet: Boolean)

    /** Shifts the highlighted selection by `(x, y)` mm while dragging. */
    @JvmStatic
    external fun rendererSetOffset(renderer: Long, x: Double, y: Double)

    /**
     * Sets overlay shapes (`null` or empty clears). 12 doubles per shape:
     * 0 type (0 segment, 1 disc, 2 ring, 3 diamond), 1 inDp (0 = mm, non-zero = dp),
     * 2 r, 3 g, 4 b, 5 a, 6 ax, 7 ay, 8 bx, 9 by, 10 width (or radius), 11 extra (ring line width).
     */
    @JvmStatic
    external fun rendererSetOverlay(renderer: Long, shapes: DoubleArray?)

    @JvmStatic
    external fun rendererSurfaceCreated(renderer: Long)

    /** Draws one frame; returns 0 on success, 1 if mesh is too large, 2 if GPU buffer allocation failed. */
    @JvmStatic
    external fun rendererDraw(
        renderer: Long,
        width: Int,
        height: Int,
        centerX: Double,
        centerY: Double,
        zoom: Double,
        density: Double,
    ): Int

    /** Returns `[vertexMB, indexMB]` of the last failed GPU mesh upload. */
    @JvmStatic
    external fun rendererErrorSizesMB(renderer: Long): IntArray

    // ---- Board document & edits (jni_edit.cpp) ----------------------------------------------

    /** Opens a `.kicad_pcb` as an editable lossless document. Throws [NetloomException]. */
    @JvmStatic
    external fun docCreate(bytes: ByteArray): Long

    /** Creates a new empty KiCad 10 board with [layers] copper layers. Throws [NetloomException]. */
    @JvmStatic
    external fun docCreateNew(layers: Int): Long

    @JvmStatic
    external fun docFree(doc: Long)

    /** Builds a board view from the document's current state. Throws [NetloomException]. */
    @JvmStatic
    external fun docBoard(doc: Long): Long

    @JvmStatic
    external fun docText(doc: Long): ByteArray

    /** Bitmask: bit 0 (`1`) = modified, bit 1 (`2`) = canUndo, bit 2 (`4`) = canRedo. */
    @JvmStatic
    external fun docFlags(doc: Long): Int

    /** Returns 2 strings: `[undoLabel, redoLabel]`. */
    @JvmStatic
    external fun docLabels(doc: Long): Array<String>

    @JvmStatic
    external fun docMarkSaved(doc: Long)

    /** Work recovered from an earlier session: modified until it is saved, also with nothing to undo. */
    @JvmStatic
    external fun docMarkUnsaved(doc: Long)

    @JvmStatic
    external fun docUndo(doc: Long): Boolean

    @JvmStatic
    external fun docRedo(doc: Long): Boolean

    @JvmStatic
    external fun docIsCurrent(doc: Long, board: Long): Boolean

    @JvmStatic
    external fun editMoveFootprint(doc: Long, board: Long, footprint: Int, dx: Double, dy: Double)

    @JvmStatic
    external fun editRotateFootprint(doc: Long, board: Long, footprint: Int, degrees: Double)

    @JvmStatic
    external fun editDelete(doc: Long, board: Long, item: IntArray)

    @JvmStatic
    external fun editSetField(doc: Long, board: Long, footprint: Int, field: String, value: String)

    /** Updates reference and/or value (`null` leaves unchanged) in one undo step. */
    @JvmStatic
    external fun editSetRefValue(doc: Long, board: Long, footprint: Int, reference: String?, value: String?)

    @JvmStatic
    external fun editSetTrackWidth(doc: Long, board: Long, item: IntArray, width: Double)

    @JvmStatic
    external fun editSetVia(doc: Long, board: Long, via: Int, size: Double, drill: Double)

    @JvmStatic
    external fun editAddTrack(
        doc: Long,
        board: Long,
        x1: Double,
        y1: Double,
        x2: Double,
        y2: Double,
        width: Double,
        slot: Int,
        net: Int,
    )

    @JvmStatic
    external fun editAddVia(
        doc: Long,
        board: Long,
        x: Double,
        y: Double,
        size: Double,
        drill: Double,
        net: Int,
    )

    @JvmStatic
    external fun editAddRoute(doc: Long, board: Long, route: Long)

    /** Copper layers and an outline (mm) for a board that is still blank. */
    @JvmStatic
    external fun editStartBoard(doc: Long, board: Long, copperLayers: Int, width: Double, height: Double)

    /** Adds an Edge.Cuts outline: [xy] holds interleaved `x, y` pairs (2 points = rectangle, >=3 = polygon). */
    @JvmStatic
    external fun editAddOutline(doc: Long, board: Long, xy: DoubleArray)

    /** Places a `.kicad_mod` footprint on the front side. Nullable strings keep library defaults. */
    @JvmStatic
    external fun editAddFootprint(
        doc: Long,
        board: Long,
        libBytes: ByteArray,
        fpid: String?,
        x: Double,
        y: Double,
        angle: Double,
        reference: String?,
        value: String?,
    )

    @JvmStatic
    external fun editApplyUpdate(doc: Long, board: Long, update: Long)

    // ---- Pencil routing (jni_edit.cpp) ------------------------------------------------------

    /** Builds a route preview from interleaved `x, y` stroke points in mm. Returns 0 on failure. */
    /** [width] and [viaSize] 0 = those of the net class, [clearance] below 0 = what the rules ask for ([boardSetRules]). */
    @JvmStatic
    external fun routeBuild(
        board: Long,
        xy: FloatArray,
        slot: Int,
        width: Double,
        tolerance: Double,
        snapRadius: Double,
        viaSize: Double,
        viaDrill: Double,
        clearance: Double,
        shove: Boolean,
    ): Long

    /** Both tracks of a differential pair; [width] and [gap] 0 = those of its net class ([boardSetRules]). */
    @JvmStatic
    external fun routeBuildPair(
        board: Long,
        xy: FloatArray,
        slot: Int,
        width: Double,
        gap: Double,
        tolerance: Double,
        snapRadius: Double,
        viaSize: Double,
        viaDrill: Double,
        shove: Boolean,
    ): Long

    /** The `.kicad_pro` and `.kicad_dru` that [routeBuild] and [routeBuildPair] take sizes and clearances from. */
    @JvmStatic
    external fun boardSetRules(board: Long, project: ByteArray?, custom: ByteArray?)

    @JvmStatic
    external fun routeFree(route: Long)

    /**
     * Returns all 19 fields of `kp_route_info` in declaration order:
     * 0 ok, 1 blocked, 2 net, 3 start_kind, 4 end_kind, 5 start_via, 6 end_via,
     * 7 shorts, 8 too_close, 9 track_count, 10 via_count, 11 conflict_count,
     * 12 length (mm), 13 shoved_lines, 14 shoved_tracks, 15 partner, 16 partner_length (mm),
     * 17 width, 18 gap.
     */
    @JvmStatic
    external fun routeInfo(route: Long): DoubleArray

    @JvmStatic
    external fun routeMessage(route: Long): String

    /**
     * Returns preview geometry selected by [what]:
     * 0 tracks (4 floats each: `x1, y1, x2, y2`),
     * 1 vias (3 floats each: `x, y, diameter`),
     * 2 conflicts (3 floats each: `x, y, shorts (0/1)`),
     * 3 anchors (2 floats each: `x, y`),
     * 4 shoved tracks (5 floats each: `x1, y1, x2, y2, width`).
     */
    @JvmStatic
    external fun routeShapes(route: Long, what: Int): FloatArray

    /** Returns board track indices replaced by the shoved tracks on commit. */
    @JvmStatic
    external fun routeShovedOld(route: Long): IntArray

    // ---- Design rule check (jni_edit.cpp) ---------------------------------------------------

    /** Runs DRC via `kp_board_drc_rules` with optional `.kicad_pro` and `.kicad_dru` bytes. */
    @JvmStatic
    external fun drcRun(board: Long, projectJson: ByteArray?, rules: ByteArray?): Long

    @JvmStatic
    external fun drcFree(drc: Long)

    /**
     * Returns 17 doubles per DRC item in `kp_drc_item` declaration order:
     * 0 code, 1 severity (0 error, 1 warning), 2 x, 3 y, 4 layer_slot,
     * 5..9 item A (`type, index, footprint, net, layer`),
     * 10..14 item B (`type, index, footprint, net, layer`),
     * 15 actual (-1 = n/a), 16 required (-1 = n/a).
     */
    @JvmStatic
    external fun drcItems(drc: Long): DoubleArray

    /** Returns one message per DRC item, followed by the DRC note as the last element. */
    @JvmStatic
    external fun drcTexts(drc: Long): Array<String>

    /** Returns 4 doubles: `[errors, warnings, rulesSource (KP_RULES_*), ms]`. */
    @JvmStatic
    external fun drcSummary(drc: Long): DoubleArray

    /** Returns 2 strings per DRC check code: `[key, title]`. */
    @JvmStatic
    external fun drcTitles(): Array<String>

    // ---- Electrical rules check (jni_edit.cpp) ----------------------------------------------

    /** Runs schematic ERC via `kp_sch_erc` with optional `.kicad_pro` bytes. */
    @JvmStatic
    external fun ercRun(board: Long, projectJson: ByteArray?): Long

    @JvmStatic
    external fun ercFree(erc: Long)

    /**
     * Returns 6 doubles per ERC violation in `kp_erc_violation` declaration order:
     * 0 code, 1 severity (`KP_ERC_SEVERITY_*`), 2 sheet, 3 item_count, 4 x, 5 y.
     */
    @JvmStatic
    external fun ercViolations(erc: Long): DoubleArray

    /** Returns 2 doubles per item across all ERC violations in order: `[x, y]` (mm). */
    @JvmStatic
    external fun ercItemCoords(erc: Long): DoubleArray

    /** Returns 2 strings per item across all ERC violations in order: `[description, uuid]`. */
    @JvmStatic
    external fun ercItemTexts(erc: Long): Array<String>

    /** Returns one translated message per ERC violation. */
    @JvmStatic
    external fun ercMessages(erc: Long): Array<String>

    /** Returns 4 doubles: `[errors, warnings, exclusions, ms]`. */
    @JvmStatic
    external fun ercSummary(erc: Long): DoubleArray

    /** Returns 2 strings per ERC check code: `[key, title]`. */
    @JvmStatic
    external fun ercTitles(): Array<String>

    // ---- Fabrication outputs (jni_edit.cpp) -------------------------------------------------

    /** Builds Gerbers, drill files, BOM and placement (`preset`: 0 generic, 1 JLCPCB, 2 PCBWay). */
    @JvmStatic
    external fun fabMake(
        board: Long,
        baseName: String,
        date: String?,
        useAuxOrigin: Boolean,
        preset: Int,
    ): Long

    @JvmStatic
    external fun fabFree(fab: Long)

    @JvmStatic
    external fun fabOk(fab: Long): Boolean

    /** Returns 2 strings per fabrication file: `[name, kind]` (`gerber`, `drill`, `bom`, `positions`). */
    @JvmStatic
    external fun fabFiles(fab: Long): Array<String>

    @JvmStatic
    external fun fabFileData(fab: Long, index: Int): ByteArray

    /** Returns the zip archive (all files, or Gerber + drill only when [boardOnly] is true). */
    @JvmStatic
    external fun fabZip(fab: Long, boardOnly: Boolean): ByteArray

    @JvmStatic
    external fun fabWarnings(fab: Long): Array<String>

    // ---- PDF output (jni_pdf.cpp) -----------------------------------------------------------

    /**
     * Writes a PDF: boards need [pages] ("B.Cu,Edge.Cuts;~F.Cu"), schematics pass null and a [sheet]
     * (-1 = all). [flags]: color, frame, holes, negative. [scale] 0 = fit the page. Throws on errors.
     */
    @JvmStatic
    external fun pdfMake(
        board: Long,
        baseName: String,
        sheet: Int,
        pages: String?,
        flags: IntArray,
        scale: Double,
        paper: String,
        date: String,
    ): Long

    @JvmStatic
    external fun pdfFree(pdf: Long)

    @JvmStatic
    external fun pdfData(pdf: Long): ByteArray

    @JvmStatic
    external fun pdfNotes(pdf: Long): Array<String>

    // ---- Bill of materials (jni_bom.cpp) ----------------------------------------------------

    /** Returns 0 when [board] is no schematic. */
    @JvmStatic
    external fun bomMake(board: Long, group: Boolean, withoutDnp: Boolean): Long

    @JvmStatic
    external fun bomFree(bom: Long)

    // ---- Length tuning (Tune.kt) ----

    /** [mode]: raw value of `TuneMode`. */
    @JvmStatic
    external fun tunerCreate(
        board: Long,
        type: Int,
        index: Int,
        mode: Int,
        project: ByteArray?,
        designRules: ByteArray?,
    ): Long

    @JvmStatic
    external fun tunerFree(tuner: Long)

    /** Target, lowest and highest bump, spacing, corner percent, side. */
    @JvmStatic
    external fun tunerDefaults(tuner: Long): DoubleArray

    /**
     * Options as in [tunerDefaults], null = the plain line without the pattern. Returns ok, reached, net, has
     * pattern, bumps, length now, length without the pattern, new length, track width, mode, the other net of the
     * pair (0 = none), its length now, its new length.
     */
    @JvmStatic
    external fun tunerPlan(tuner: Long, options: DoubleArray?): DoubleArray

    @JvmStatic
    external fun tunerMessage(tuner: Long): String

    /** x, y per point of the planned line, or of the plain line it replaces; [second]: of a pair's other track. */
    @JvmStatic
    external fun tunerPoints(tuner: Long, plain: Boolean, second: Boolean): FloatArray

    @JvmStatic
    external fun editApplyTune(doc: Long, board: Long, tuner: Long)

    @JvmStatic
    external fun netLength(board: Long, net: Int): Double

    /** Parts, parts without a number, lines. */
    @JvmStatic
    external fun bomCounts(bom: Long): IntArray

    @JvmStatic
    external fun bomFieldNames(bom: Long): Array<String>

    /** References as shown, value, footprint, then a text per field name. */
    @JvmStatic
    external fun bomLineTexts(bom: Long, line: Int): Array<String>

    @JvmStatic
    external fun bomLineReferences(bom: Long, line: Int): Array<String>

    /** Sheet and symbol per reference. */
    @JvmStatic
    external fun bomLinePlaces(bom: Long, line: Int): IntArray

    @JvmStatic
    external fun bomLineNotFitted(bom: Long, line: Int): Boolean

    @JvmStatic
    external fun bomCsv(bom: Long): ByteArray

    // ---- STEP output (jni_step.cpp) ---------------------------------------------------------

    /**
     * The board as a STEP file. [scene] ([sceneBuild]) gives its parts, 0 = none. [flags]: parts, origin,
     * via holes (KP_STEP_*). Slow. Throws on errors.
     */
    @JvmStatic
    external fun stepMake(board: Long, scene: Long, baseName: String, flags: IntArray, date: String): Long

    @JvmStatic
    external fun stepFree(step: Long)

    @JvmStatic
    external fun stepData(step: Long): ByteArray

    @JvmStatic
    external fun stepNotes(step: Long): Array<String>

    // ---- Footprint and symbol editor (jni_part.cpp) -----------------------------------------
    // Items cross as five numbers each: type, index, footprint, net, layer. Edits throw
    // [NetloomException] when they are refused. One part is used by one thread at a time.

    /** Opens a footprint (kind 0) or the symbol [name] of a library file (kind 1, null = the first). */
    @JvmStatic
    external fun partOpen(kind: Int, text: ByteArray, name: String?): Long

    /** A new, empty footprint, or a library with one new symbol. */
    @JvmStatic
    external fun partNew(kind: Int, name: String): Long

    @JvmStatic
    external fun partFree(part: Long)

    @JvmStatic
    external fun partName(part: Long): String

    /** The whole file as it is now. */
    @JvmStatic
    external fun partText(part: Long): ByteArray

    @JvmStatic
    external fun partModified(part: Long): Boolean

    @JvmStatic
    external fun partMarkSaved(part: Long)

    /** See [docMarkUnsaved]. */
    @JvmStatic
    external fun partMarkUnsaved(part: Long)

    @JvmStatic
    external fun partUndo(part: Long): Boolean

    @JvmStatic
    external fun partRedo(part: Long): Boolean

    /** What undo would take back, null if there is nothing. */
    @JvmStatic
    external fun partUndoLabel(part: Long): String?

    @JvmStatic
    external fun partRedoLabel(part: Long): String?

    /** Units, body styles, the unit and the body style shown. */
    @JvmStatic
    external fun partView(part: Long): IntArray

    @JvmStatic
    external fun partSetView(part: Long, unit: Int, bodyStyle: Int)

    /** The part as a board handle ([freeBoard]) with grid dots every [grid] mm (0 = none). */
    @JvmStatic
    external fun partBoard(part: Long, grid: Double): Long

    /** False for what a derived symbol takes from its parent. */
    @JvmStatic
    external fun partHas(part: Long, type: Int, index: Int): Boolean

    /** UTF-8 JSON, see `kp_part_entries_json` in kpcore.h. */
    @JvmStatic
    external fun partEntriesJson(part: Long): ByteArray

    @JvmStatic
    external fun partCheckJson(part: Long): ByteArray

    @JvmStatic
    external fun partFieldsJson(part: Long, items: IntArray): ByteArray

    /** 1 = done, 2 = done and the items have new numbers (drop the selection). */
    @JvmStatic
    external fun partSet(part: Long, items: IntArray, key: String, value: String): Int

    @JvmStatic
    external fun partMove(part: Long, items: IntArray, dx: Double, dy: Double)

    /** Counter-clockwise about (x, y), a multiple of 90 degrees. */
    @JvmStatic
    external fun partRotate(part: Long, items: IntArray, x: Double, y: Double, degrees: Int)

    @JvmStatic
    external fun partMirror(part: Long, items: IntArray, x: Double, y: Double, leftRight: Boolean)

    @JvmStatic
    external fun partDelete(part: Long, items: IntArray)

    /** Copies in columns x rows, the items at the first place; returns the new items. */
    @JvmStatic
    external fun partDuplicate(part: Long, items: IntArray, columns: Int, rows: Int, dx: Double, dy: Double): IntArray

    /** Adds one item ([what] and [text] as for `kp_part_add`) through the points [xy]; returns it. */
    @JvmStatic
    external fun partAdd(part: Long, what: String, xy: DoubleArray, text: String?): IntArray

    /** The movement changed so that the first item ends on the grid. */
    @JvmStatic
    external fun partSnap(part: Long, items: IntArray, grid: Double, dx: Double, dy: Double): DoubleArray

    /** The point a selection turns about. */
    @JvmStatic
    external fun partCentre(part: Long, items: IntArray, grid: Double): DoubleArray

    /** The names of the symbols of a .kicad_sym file. */
    @JvmStatic
    external fun symlibNames(text: ByteArray): Array<String>

    /** One symbol of a .kicad_sym file alone, with everything it inherits; null when it is not there. */
    @JvmStatic
    external fun symlibSymbol(text: ByteArray, name: String): ByteArray?

    // ---- A picture as a footprint (jni_picture.cpp) -----------------------------------------

    /** 4 bytes per pixel: red, green, blue multiplied by the alpha that follows. 0 when it cannot be used. */
    @JvmStatic
    external fun pictureCreate(rgba: ByteArray, width: Int, height: Int): Long

    @JvmStatic
    external fun pictureFree(picture: Long)

    /** Parts dark and light best. */
    @JvmStatic
    external fun pictureThreshold(picture: Long): Int

    /** A light drawing on a dark background. */
    @JvmStatic
    external fun pictureLightOnDark(picture: Long): Boolean

    /** Outlines and holes in mm as x, y, x, y ...; [info] receives width, height, points and the share of thin lines. */
    @JvmStatic
    external fun pictureTrace(
        picture: Long,
        threshold: Int,
        inverted: Boolean,
        width: Double,
        speck: Double,
        info: DoubleArray,
    ): Array<FloatArray>

    /** A .kicad_mod file; [layers]: board layers with commas. */
    @JvmStatic
    external fun pictureFootprint(
        picture: Long,
        threshold: Int,
        inverted: Boolean,
        width: Double,
        speck: Double,
        name: String,
        layers: String,
    ): ByteArray

    // ---- Antennas made of the board's own copper (jni_antenna.cpp) --------------------------
    // Refused values and failed calculations throw [NetloomException].

    /** Sizes from the formulas for [mhz] and a dielectric ([er], [tanD], [height] and [copper] in mm). */
    @JvmStatic
    external fun antennaCreate(kind: Int, mhz: Double, er: Double, tanD: Double, height: Double, copper: Double): Long

    /** Not while [antennaRun] works. */
    @JvmStatic
    external fun antennaFree(antenna: Long)

    /** UTF-8 JSON, as [partFieldsJson]. */
    @JvmStatic
    external fun antennaFieldsJson(antenna: Long): ByteArray

    /** UTF-8 JSON, see `kp_antenna_shape_json` in kpcore.h. */
    @JvmStatic
    external fun antennaShapeJson(antenna: Long): ByteArray

    @JvmStatic
    external fun antennaResultJson(antenna: Long): ByteArray

    // ---- Voltage drop (jni_flow.cpp) ---------------------------------------------------------

    @JvmStatic
    external fun flowNetsJson(board: Long): String

    @JvmStatic
    external fun flowPadsJson(board: Long, net: Int): String

    @JvmStatic
    external fun flowCreate(): Long

    @JvmStatic
    external fun flowFree(flow: Long)

    /** Ends a calculation that runs on another thread. */
    @JvmStatic
    external fun flowStop(flow: Long)

    /** The result as JSON (`kp_flow_result_json`). Throws the reason, empty after [flowStop]. */
    @JvmStatic
    external fun flowSolve(
        flow: Long,
        board: Long,
        net: Int,
        sources: IntArray,
        loads: IntArray,
        amps: DoubleArray,
        celsius: Double,
    ): String

    /** Triangles x, y in mm of all steps after each other; [counts] (24 long) gets the points of each. */
    @JvmStatic
    external fun flowMap(flow: Long, layer: Int, what: Int, counts: IntArray): FloatArray

    /** Red, green, blue of every step. */
    @JvmStatic
    external fun flowColors(): FloatArray

    /** What [flowMap] gave, drawn over the dimmed board; null = none. */
    @JvmStatic
    external fun rendererSetMap(renderer: Long, points: FloatArray?, counts: IntArray?)

    // Calculators

    /** The tools with their fields, in the language of the app. */
    @JvmStatic
    external fun calcToolsJson(): String

    /** Texts for the fields of a tool in their order. */
    @JvmStatic
    external fun calcToolRunJson(tool: Int, values: Array<String>): String

    @JvmStatic
    external fun antennaSet(antenna: Long, key: String, value: String)

    /** The sizes from the formulas again. */
    @JvmStatic
    external fun antennaDesign(antenna: Long)

    /** Calculates the fields, seconds to minutes; false when it was cancelled. */
    @JvmStatic
    external fun antennaRun(antenna: Long, tune: Boolean, threads: Int): Boolean

    /** 0 to 1; this and [antennaCancel] are for other threads while [antennaRun] works. */
    @JvmStatic
    external fun antennaProgress(antenna: Long): Double

    @JvmStatic
    external fun antennaCancel(antenna: Long)

    /** The antenna as a .kicad_mod file. */
    @JvmStatic
    external fun antennaFootprint(antenna: Long): ByteArray

    // ---- Schematic document & edits (jni_edit.cpp) ------------------------------------------

    /**
     * Opens schematic files as an editable document. Negative [root] guesses the root sheet.
     * Throws [NetloomException].
     */
    @JvmStatic
    external fun schDocCreate(names: Array<String>, datas: Array<ByteArray>, root: Int): Long

    @JvmStatic
    external fun schDocFree(doc: Long)

    /** Builds a board view for one schematic sheet. Throws [NetloomException]. */
    @JvmStatic
    external fun schDocBoard(doc: Long, sheet: Int): Long

    @JvmStatic
    external fun schDocIsCurrent(doc: Long, board: Long): Boolean

    @JvmStatic
    external fun schDocFileNames(doc: Long): Array<String>

    @JvmStatic
    external fun schDocFileText(doc: Long, file: Int): ByteArray

    @JvmStatic
    external fun schDocFileModified(doc: Long, file: Int): Boolean

    /** Bitmask: bit 0 (`1`) = modified, bit 1 (`2`) = canUndo, bit 2 (`4`) = canRedo. */
    @JvmStatic
    external fun schDocFlags(doc: Long): Int

    /** Returns 2 strings: `[undoLabel, redoLabel]`. */
    @JvmStatic
    external fun schDocLabels(doc: Long): Array<String>

    /** Marks one file saved, or all files when [file] is -1. */
    @JvmStatic
    external fun schDocMarkSaved(doc: Long, file: Int)

    /** See [docMarkUnsaved]. */
    @JvmStatic
    external fun schDocMarkUnsaved(doc: Long, file: Int)

    @JvmStatic
    external fun schDocUndo(doc: Long): Boolean

    @JvmStatic
    external fun schDocRedo(doc: Long): Boolean

    /** Moves packed items (`IntArray(5 * n)`) by `(dx, dy)` mm; [drag] keeps attached wires connected. */
    @JvmStatic
    external fun schEditMove(doc: Long, board: Long, items: IntArray, dx: Double, dy: Double, drag: Boolean)

    @JvmStatic
    external fun schEditRotate(doc: Long, board: Long, item: IntArray)

    /** Mirrors a symbol or label: [mirrorX] = true flips vertically (KiCad X), false horizontally (Y). */
    @JvmStatic
    external fun schEditMirror(doc: Long, board: Long, item: IntArray, mirrorX: Boolean)

    /** Deletes packed items (`IntArray(5 * n)`). */
    @JvmStatic
    external fun schEditDelete(doc: Long, board: Long, items: IntArray)

    @JvmStatic
    external fun schEditSetField(doc: Long, board: Long, symbol: Int, name: String, value: String)

    @JvmStatic
    external fun schEditSetLabelText(doc: Long, board: Long, label: Int, text: String)

    /** Adds a wire polyline from interleaved `x, y` pairs (mm). */
    @JvmStatic
    external fun schEditAddWire(doc: Long, board: Long, xy: DoubleArray)

    // ---- Page settings (kp_board_page_*, kp_*_edit_set_page) ------------------------------------

    @JvmStatic
    external fun paperNames(): Array<String>

    /** `[width, height]` in mm on its long side; null for unknown names and a size of one's own. */
    @JvmStatic
    external fun paperSize(name: String): DoubleArray?

    /** Texts of the board or the open sheet in the order of KP_PAGE_*. */
    @JvmStatic
    external fun pageTexts(board: Long): Array<String>

    /** `[width, height]` in mm as the page lies. */
    @JvmStatic
    external fun pageSize(board: Long): DoubleArray

    /** `[file, why it is not used]` of the project's drawing sheet. */
    @JvmStatic
    external fun drawingSheet(board: Long): Array<String>

    /** The .kicad_pro and .kicad_wks files of a board's project; [name]: the board file. */
    @JvmStatic
    external fun setProject(board: Long, names: Array<String>, datas: Array<ByteArray>, name: String)

    @JvmStatic
    external fun editSetPage(doc: Long, board: Long, texts: Array<String>, width: Double, height: Double)

    @JvmStatic
    external fun schEditSetPage(
        doc: Long,
        board: Long,
        texts: Array<String>,
        width: Double,
        height: Double,
        everySheet: Boolean,
    )

    /** Adds a bus polyline from interleaved `x, y` pairs (mm). */
    @JvmStatic
    external fun schEditAddBus(doc: Long, board: Long, xy: DoubleArray)

    /** The nets a bus carries (empty: it has no name on this sheet); null when the line is no bus. */
    @JvmStatic
    external fun schBusNets(board: Long, line: Int): Array<String>?

    /** Takes [nets] (one per line) out of a bus near (x, y); negative sides: to the left / upwards. */
    @JvmStatic
    external fun schEditUnfoldBus(
        doc: Long,
        board: Long,
        line: Int,
        x: Double,
        y: Double,
        nets: String,
        sideX: Int,
        sideY: Int,
    )

    /** Adds a sub-sheet with its corner at (x, y) mm; [file] "" = a new one named after the sheet. */
    @JvmStatic
    external fun schEditAddSheet(
        doc: Long,
        board: Long,
        x: Double,
        y: Double,
        width: Double,
        height: Double,
        name: String,
        file: String,
    )

    @JvmStatic
    external fun schEditSetSheetName(doc: Long, board: Long, sheet: Int, name: String)

    /** Hierarchical labels inside a sub-sheet that have no pin on its box yet. */
    @JvmStatic
    external fun schSheetMissingPins(board: Long, sheet: Int): Int

    /** Gives each of them a pin; returns how many. */
    @JvmStatic
    external fun schEditImportSheetPins(doc: Long, board: Long, sheet: Int): Int

    @JvmStatic
    external fun schLabelText(board: Long, label: Int): String

    /** Direction of a global or hierarchical label: 0 input, 1 output, 2 bidirectional, 3 tri-state, 4 passive; -1 = none. */
    @JvmStatic
    external fun schLabelShape(board: Long, label: Int): Int

    @JvmStatic
    external fun schEditSetLabelShape(doc: Long, board: Long, label: Int, shape: Int)

    /** Adds a label (`kind`: 0 local, 1 global, 2 hierarchical; `angle`: 0, 90, 180, 270). */
    @JvmStatic
    external fun schEditAddLabel(
        doc: Long,
        board: Long,
        x: Double,
        y: Double,
        text: String,
        kind: Int,
        angle: Int,
    )

    /**
     * Places a library symbol ([symbol] from [libpackSymbol]) of [library] ("Device") in the free place nearest to (x, y) mm;
     * [angle] 0, 90, 180 or 270; [reference] "" = the next free number. Returns the reference it got.
     */
    @JvmStatic
    external fun schEditAddSymbol(
        doc: Long,
        board: Long,
        library: String,
        symbol: ByteArray,
        unit: Int,
        x: Double,
        y: Double,
        angle: Int,
        reference: String,
    ): String

    @JvmStatic
    external fun schEditAddNoConnect(doc: Long, board: Long, x: Double, y: Double)

    @JvmStatic
    external fun schEditAddJunction(doc: Long, board: Long, x: Double, y: Double)

    /**
     * Bulk-annotates all sheets of the schematic ([order] 0 = by X, 1 = by Y; [reset] renumbers
     * all symbols). Returns how many references changed; throws on error (including "No change").
     */
    @JvmStatic
    external fun schEditAnnotate(doc: Long, board: Long, order: Int, reset: Boolean): Int

    /**
     * Previews an orthogonal wire from interleaved `x, y` stroke pairs.
     * Returns empty when no wire is produced, else `[startKind, endKind, x0, y0, ...]`
     * where anchor kinds match `KP_SCH_ANCHOR_*`.
     */
    @JvmStatic
    external fun schEditRoute(board: Long, xy: DoubleArray, grid: Double, snapRadius: Double): DoubleArray

    /**
     * Snaps a schematic tap to a nearby connection point or grid.
     * Returns `[kind, x, y]` where `kind` is `KP_SCH_ANCHOR_*`, or `null` if not a schematic.
     */
    @JvmStatic
    external fun schSnap(board: Long, x: Double, y: Double, grid: Double, snapRadius: Double): DoubleArray?

    // ---- Update PCB from schematic (jni_edit.cpp) -------------------------------------------

    /** Compares a schematic with a board. Returns 0 if either has the wrong kind. */
    @JvmStatic
    external fun updatePlan(schematic: Long, board: Long): Long

    @JvmStatic
    external fun updateFree(update: Long)

    /**
     * Returns all 26 fields of `kp_pcb_update_counts` in declaration order:
     * 0 symbols, 1 footprints, 2 matched_by_path, 3 matched_by_reference, 4 reference_changes,
     * 5 value_changes, 6 association_changes, 7 footprint_differs, 8 pads_connected,
     * 9 pads_reconnected, 10 pads_disconnected, 11 nets_added, 12 nets_renamed, 13 nets_removed,
     * 14 missing_footprints, 15 extra_footprints, 16 nets_with_items_left, 17 warnings,
     * 18 changes, 19 incomplete, 20 items_reconnected, 21 zones_reconnected, 22 field_updates,
     * 23 attribute_changes, 24 pin_updates, 25 footprints_added.
     */
    @JvmStatic
    external fun updateCounts(update: Long): IntArray

    /** Returns 3 ints per update line: `[kind (KP_UPDATE_*), severity (0 action, 1 info, 2 warning), footprint]`. */
    @JvmStatic
    external fun updateLines(update: Long): IntArray

    @JvmStatic
    external fun updateTexts(update: Long): Array<String>

    /** Returns `"Lib:Name"` library ids the update plan still needs. */
    @JvmStatic
    external fun updateLibraryIds(update: Long): Array<String>

    @JvmStatic
    external fun updateSetFootprint(update: Long, board: Long, fpid: String, libBytes: ByteArray)

    // ---- Library tables & datasheet part generator (jni_tools.cpp) --------------------------

    /** Parses an `fp-lib-table` or `sym-lib-table`. Returns 3 strings per row: `[name, uri, description]`. */
    @JvmStatic
    external fun libTable(data: ByteArray): Array<String>

    /** Generates a `.kicad_mod` from JSON. Returns `[name, text, warnings...]` or throws [NetloomException]. */
    @JvmStatic
    external fun libgenFootprint(json: ByteArray): Array<String>

    /** Generates a `.kicad_sym` from JSON. Returns `[name, text, warnings...]` or throws [NetloomException]. */
    @JvmStatic
    external fun libgenSymbol(json: ByteArray): Array<String>

    /** Merges [symbolLib] into [library] (`null` = new). Returns `[name, text, warnings...]`. */
    @JvmStatic
    external fun libgenPutSymbols(library: ByteArray?, symbolLib: ByteArray): Array<String>

    /** Inserts/replaces a row in `fp-lib-table` or `sym-lib-table` (`table = null` creates a new one). */
    @JvmStatic
    external fun libgenPutTableRow(
        table: ByteArray?,
        symbols: Boolean,
        name: String,
        uri: String,
        descr: String,
    ): Array<String>

    // ---- Impedance calculators & field solver (jni_tools.cpp) -------------------------------

    /** Returns 3 doubles: `[z0, eps_eff, delay_ps_per_cm]`. */
    @JvmStatic
    external fun calcMicrostrip(er: Double, h: Double, t: Double, w: Double, freq: Double): DoubleArray

    /** Returns 3 doubles: `[z0, eps_eff, delay_ps_per_cm]`. */
    @JvmStatic
    external fun calcStripline(er: Double, h: Double, t: Double, w: Double, a: Double, freq: Double): DoubleArray

    /**
     * Returns 7 doubles:
     * `[z0_even, z0_odd, z_diff, eps_eff_even, eps_eff_odd, delay_even_ps_per_cm, delay_odd_ps_per_cm]`.
     */
    @JvmStatic
    external fun calcCoupledMicrostrip(
        er: Double,
        h: Double,
        t: Double,
        w: Double,
        s: Double,
        freq: Double,
    ): DoubleArray

    /**
     * Returns 7 doubles:
     * `[z0_even, z0_odd, z_diff, eps_eff_even, eps_eff_odd, delay_even_ps_per_cm, delay_odd_ps_per_cm]`.
     */
    @JvmStatic
    external fun calcCoupledStripline(
        er: Double,
        h: Double,
        t: Double,
        w: Double,
        s: Double,
        a: Double,
        freq: Double,
    ): DoubleArray

    @JvmStatic
    external fun calcMicrostripWidth(er: Double, h: Double, t: Double, z0: Double, freq: Double): Double

    @JvmStatic
    external fun calcStriplineWidth(er: Double, h: Double, t: Double, z0: Double, a: Double, freq: Double): Double

    @JvmStatic
    external fun calcCoupledMicrostripWidth(
        er: Double,
        h: Double,
        t: Double,
        zDiff: Double,
        s: Double,
        freq: Double,
    ): Double

    @JvmStatic
    external fun calcCoupledStriplineWidth(
        er: Double,
        h: Double,
        t: Double,
        zDiff: Double,
        s: Double,
        a: Double,
        freq: Double,
    ): Double

    /** Returns 3 doubles: `[z0, eps_eff, delay_ps_per_cm]`. */
    @JvmStatic
    external fun calcCoveredMicrostrip(
        er: Double,
        h: Double,
        t: Double,
        w: Double,
        d: Double,
        erCover: Double,
        freq: Double,
    ): DoubleArray

    @JvmStatic
    external fun calcCoveredMicrostripWidth(
        er: Double,
        h: Double,
        t: Double,
        z0: Double,
        d: Double,
        erCover: Double,
        freq: Double,
    ): Double

    /** Quasi-static 2-D field solver (run off the main thread). Returns `[z0, eps_eff, delay_ps_per_cm]`. */
    @JvmStatic
    external fun fieldCoveredMicrostrip(
        er: Double,
        h: Double,
        t: Double,
        w: Double,
        d: Double,
        erCover: Double,
    ): DoubleArray

    /** Quasi-static 2-D field solver (run off the main thread). Returns `[z0, eps_eff, delay_ps_per_cm]`. */
    @JvmStatic
    external fun fieldCoplanar(
        er: Double,
        h: Double,
        t: Double,
        w: Double,
        s: Double,
        grounded: Boolean,
    ): DoubleArray

    @JvmStatic
    external fun fieldCoveredMicrostripWidth(
        er: Double,
        h: Double,
        t: Double,
        z0: Double,
        d: Double,
        erCover: Double,
    ): Double

    @JvmStatic
    external fun fieldCoplanarWidth(
        er: Double,
        h: Double,
        t: Double,
        z0: Double,
        s: Double,
        grounded: Boolean,
    ): Double

    // ---- Board stackup, materials & trace geometry (jni_tools.cpp) --------------------------

    /**
     * Returns 4 doubles per stackup layer (`[thickness, epsilon_r, loss_tangent, sublayers]`),
     * followed by `from_file` (`0.0` or `1.0`) as the final element (`length = 4 * count + 1`).
     */
    @JvmStatic
    external fun stackupLayerNumbers(board: Long): DoubleArray

    /**
     * Returns 3 strings per stackup layer (`[name, type, material]`),
     * followed by `copper_finish` as the final element (`length = 3 * count + 1`).
     */
    @JvmStatic
    external fun stackupLayerTexts(board: Long): Array<String>

    /** Returns 3 doubles per sublayer of [layer]: `[thickness, epsilon_r, loss_tangent]`. */
    @JvmStatic
    external fun stackupSubNumbers(board: Long, layer: Int): DoubleArray

    /** Returns 1 material name string per sublayer of [layer]. */
    @JvmStatic
    external fun stackupSubMaterials(board: Long, layer: Int): Array<String>

    /**
     * Applies stackup edits in one undo step:
     * - [indices]: 2 ints per change `[layer, sub]`
     * - [values]: 3 doubles per change `[thickness, epsilon_r, loss_tangent]` (negative = unchanged)
     * - [materials]: 1 nullable string per change (`null` = unchanged)
     * - [copperFinish]: nullable finish string (`null` = unchanged)
     * Throws [NetloomException] on failure.
     */
    @JvmStatic
    external fun editStackup(
        doc: Long,
        board: Long,
        indices: IntArray,
        values: DoubleArray,
        materials: Array<String?>,
        copperFinish: String?,
    )

    /** Returns 4 doubles per dielectric material: `[mask (0/1), epsilon_r, loss_tangent (<0 = n/a), frequency_ghz]`. */
    @JvmStatic
    external fun materialNumbers(): DoubleArray

    /** Returns 2 strings per dielectric material: `[name, source]`. */
    @JvmStatic
    external fun materialTexts(): Array<String>

    /** Returns 6 doubles: `[kind (KP_TRACE_*), t, h, a, epsilon_r, loss_tangent]`. */
    @JvmStatic
    external fun traceGeometry(board: Long, copperLayer: String): DoubleArray

    // ---- Net class target impedance (jni_tools.cpp) -----------------------------------------

    /** Opens net class impedance rules from optional `.kicad_pro` and `.kicad_dru` bytes. */
    @JvmStatic
    external fun zrulesOpen(board: Long, projectJson: ByteArray?, dru: ByteArray?): Long

    @JvmStatic
    external fun zrulesFree(rules: Long)

    @JvmStatic
    external fun zrulesClassNames(rules: Long): Array<String>

    /** Returns 4 doubles: `[z0, z_diff, gap, tolerance]`. */
    @JvmStatic
    external fun zrulesTarget(rules: Long, cls: Int): DoubleArray

    @JvmStatic
    external fun zrulesSetTarget(
        rules: Long,
        cls: Int,
        z0: Double,
        zDiff: Double,
        gap: Double,
        tolerance: Double,
    )

    /** Returns 5 doubles: [minimum, maximum, skew, pair-only skew, maximum vias]. */
    @JvmStatic
    external fun zrulesLimits(rules: Long, cls: Int): DoubleArray

    @JvmStatic
    external fun zrulesSetLimits(
        rules: Long,
        cls: Int,
        min: Double,
        max: Double,
        skew: Double,
        inPairs: Boolean,
        vias: Int,
    )

    /** Returns interleaved net ids and lengths, shortest first. */
    @JvmStatic
    external fun zrulesLengths(rules: Long, board: Long, cls: Int): DoubleArray

    /** Returns copper layer names of the stackup, top to bottom. */
    @JvmStatic
    external fun zrulesLayerNames(rules: Long): Array<String>

    /**
     * Returns 7 doubles per copper layer for net class [cls]:
     * `[kind (KP_TRACE_*), width, width_min, width_max, pair_width, pair_min, pair_max]`.
     */
    @JvmStatic
    external fun zrulesWidthNumbers(rules: Long, cls: Int): DoubleArray

    /** Returns 2 strings: `[druText, skippedClasses]`. */
    @JvmStatic
    external fun zrulesDru(rules: Long): Array<String>

    // ---- Library packs shipped as assets (jni_library.cpp) ----------------------------------

    /**
     * Opens the library pack stored as asset [path]; 0 when the app was built without it. It stays open
     * while the app runs, and so must [assets]. Throws [NetloomException] when the pack is damaged.
     */
    @JvmStatic
    external fun libpackOpen(assets: AssetManager, path: String): Long

    /** Returns 3 strings: `[source, version, licence]`. */
    @JvmStatic
    external fun libpackInfo(pack: Long): Array<String>

    @JvmStatic
    external fun libpackItemCount(pack: Long): Int

    @JvmStatic
    external fun libpackLibraries(pack: Long): Array<String>

    /**
     * Returns "Library:Name" of at most [max] items that contain every word of [query], best match first;
     * an empty query gives all items. [library] is an index into [libpackLibraries], -1 = all of them.
     */
    @JvmStatic
    external fun libpackSearch(pack: Long, query: String, library: Int, max: Int): Array<String>

    /** Returns the file text of "Library:Name", null when the pack does not have it. */
    @JvmStatic
    external fun libpackRead(pack: Long, id: String): ByteArray?

    /** A symbol of a symbol pack with what it inherits, as a library of its own; null when missing. */
    @JvmStatic
    external fun libpackSymbol(pack: Long, id: String): ByteArray?

    /** Units of such a symbol ("A", "B" ...); 0 when it cannot be read. */
    @JvmStatic
    external fun symbolUnitCount(symbol: ByteArray): Int

    // ---- The board in 3D (jni_scene.cpp) ----------------------------------------------------
    // A camera is a DoubleArray of 6, changed in place: target x, y, z (mm), yaw, pitch (degrees; 90 =
    // the front side from above), distance (mm). Finger movements are in view heights, Y down.

    /**
     * The scene of [board]; [pack] = library pack of 3D models, 0 = parts are boxes; [own] = models from
     * elsewhere ([partModelsCreate]) or 0. 0 = nothing to show. Slow.
     */
    @JvmStatic
    external fun sceneBuild(board: Long, pack: Long, own: Long): Long

    /** Models that are not in the pack ([PartModels]); kp_part_models in kpcore.h. */
    @JvmStatic
    external fun partModelsCreate(): Long

    @JvmStatic
    external fun partModelsFree(models: Long)

    /** Converts the models inside the board; the number of models that only a file of the project can give. Slow. */
    @JvmStatic
    external fun partModelsUpdate(models: Long, board: Long, pack: Long): Int

    @JvmStatic
    external fun partModelsWants(models: Long, fileName: String): Boolean

    /** Converts a wanted file; false when it has nothing to show. */
    @JvmStatic
    external fun partModelsAdd(models: Long, fileName: String, data: ByteArray): Boolean

    @JvmStatic
    external fun partModelsSearchDone(models: Long)

    @JvmStatic
    external fun sceneFree(scene: Long)

    /** Returns 2 numbers: parts that ask for a 3D model, 1 when the board edge is closed. */
    @JvmStatic
    external fun sceneInfo(scene: Long): IntArray

    /** Returns the references of the parts shown as a box. */
    @JvmStatic
    external fun sceneMissing(scene: Long): Array<String>

    /** The whole board in sight from the camera's direction; [aspect] = width / height. */
    @JvmStatic
    external fun cameraFit(camera: DoubleArray, scene: Long, aspect: Double)

    @JvmStatic
    external fun cameraOrbit(camera: DoubleArray, dx: Double, dy: Double)

    @JvmStatic
    external fun cameraPan(camera: DoubleArray, dx: Double, dy: Double)

    /** [factor] > 1 comes closer; the point [x], [y] (from the centre of the view) stays where it is. */
    @JvmStatic
    external fun cameraZoom(camera: DoubleArray, scene: Long, factor: Double, x: Double, y: Double)

    @JvmStatic
    external fun sceneRendererCreate(): Long

    @JvmStatic
    external fun sceneRendererFree(renderer: Long)

    /** The renderer keeps its own reference to [scene]; 0 = none. */
    @JvmStatic
    external fun sceneRendererSetScene(renderer: Long, scene: Long)

    @JvmStatic
    external fun sceneRendererSurfaceCreated(renderer: Long)

    /** False once when the graphics memory was not enough for the scene. */
    @JvmStatic
    external fun sceneRendererDraw(renderer: Long, width: Int, height: Int, camera: DoubleArray): Boolean

    /** Board footprints whose 3D parts are drawn highlighted. */
    @JvmStatic
    external fun sceneRendererSetSelected(renderer: Long, footprints: IntArray?)

    /** The footprint whose part lies under the view point ([nx], [ny] from -1 to 1, y up), -1 if none. */
    @JvmStatic
    external fun scenePick(scene: Long, camera: DoubleArray, aspect: Double, nx: Double, ny: Double): Int

    // ---- Several items at once, the back side, the clipboard and cross-probing ---------------

    /** Items in a rectangle, 5 ints each; [inside] = only those entirely inside. */
    @JvmStatic
    external fun boardPickRect(
        board: Long, x0: Double, y0: Double, x1: Double, y1: Double, inside: Boolean,
        visible: ByteArray, hiddenKinds: Int, flipped: Boolean,
    ): IntArray

    /** Where KiCad rotates and flips a board selection (x, y), or null. */
    @JvmStatic
    external fun boardSelectionCentre(board: Long, items: IntArray): DoubleArray?

    @JvmStatic
    external fun editMoveItems(doc: Long, board: Long, items: IntArray, dx: Double, dy: Double)

    @JvmStatic
    external fun editRotateItems(doc: Long, board: Long, items: IntArray, cx: Double, cy: Double, degrees: Double)

    /** [direction]: 0 = left / right (KiCad 10's default), 1 = top / bottom. */
    @JvmStatic
    external fun editFlipItems(doc: Long, board: Long, items: IntArray, cx: Double, cy: Double, direction: Int)

    @JvmStatic
    external fun editDeleteItems(doc: Long, board: Long, items: IntArray)

    @JvmStatic
    external fun editPlaceFootprint(
        doc: Long, board: Long, libText: ByteArray, fpid: String?, x: Double, y: Double, angle: Double,
        back: Boolean, reference: String?, value: String?,
    )

    @JvmStatic
    external fun schEditRotateItems(doc: Long, board: Long, items: IntArray)

    @JvmStatic
    external fun schEditMirrorItems(doc: Long, board: Long, items: IntArray, mirrorX: Boolean)

    /** What clipboard text holds: 0 nothing, 1 board items, 2 a footprint, 3 schematic items. */
    @JvmStatic
    external fun clipboardKind(text: String?): Int

    @JvmStatic
    external fun docCopy(doc: Long, board: Long, items: IntArray, x: Double, y: Double): String?

    @JvmStatic
    external fun schDocCopy(doc: Long, board: Long, items: IntArray, x: Double, y: Double): String?

    /** (count, first document position) of the pasted items. */
    @JvmStatic
    external fun editPaste(doc: Long, board: Long, text: String, x: Double, y: Double): IntArray?

    @JvmStatic
    external fun schEditPaste(doc: Long, board: Long, text: String, x: Double, y: Double): IntArray?

    @JvmStatic
    external fun boardItemsSince(board: Long, first: Int): IntArray

    @JvmStatic
    external fun crossFootprint(pcb: Long, sch: Long, sheet: Int, symbol: Int): Int

    /** (sheet, symbol) pairs. */
    @JvmStatic
    external fun crossSymbols(pcb: Long, sch: Long, footprint: Int): IntArray

    // ---- Autodesk Eagle conversion (jni_tools.cpp) ------------------------------------------

    /** Converts an Eagle `.brd` or `.sch` to KiCad 10 files: 2 strings per file `[name, text]`. Throws [NetloomException]. */
    @JvmStatic
    external fun eagleConvert(data: ByteArray, baseName: String): Array<String>

    // ---- One-file projects (jni_tools.cpp) ---------------------------------------------------

    @JvmStatic
    external fun dataIsZip(data: ByteArray): Boolean

    /** Path (`String`) and content (`ByteArray`) of every file in turn. Throws [NetloomException]. */
    @JvmStatic
    external fun projectUnpack(data: ByteArray): Array<Any>

    /** Path and content of the files of a project from scratch, as [projectUnpack] gives them. */
    @JvmStatic
    external fun projectNew(name: String, fallback: String): Array<Any>

    /** Path and content of the empty board that a project with only its schematic still needs. */
    @JvmStatic
    external fun projectNewBoard(names: Array<String>, datas: Array<ByteArray>): Array<Any>

    /** The files as one `.netloom` file; [date] is `YYYY-MM-DDThh:mm:ss`. Throws [NetloomException]. */
    @JvmStatic
    external fun projectPack(names: Array<String>, datas: Array<ByteArray>, date: String): ByteArray

    /** What KiCad would miss in these files, one line each. */
    @JvmStatic
    external fun projectCheck(names: Array<String>, datas: Array<ByteArray>): String

    // ---- Copper zone filling and editing (jni_zones.cpp) ------------------------------------

    @JvmStatic
    external fun zoneFillCreate(): Long

    @JvmStatic
    external fun zoneFillFree(fill: Long)

    /** Computes all copper zone fills off the main thread; returns true on completion. */
    @JvmStatic
    external fun zoneFillRun(
        fill: Long,
        board: Long,
        projectJson: ByteArray?,
        rules: ByteArray?,
        threads: Int,
    ): Boolean

    /** Safe to call from any thread while [zoneFillRun] is active. */
    @JvmStatic
    external fun zoneFillCancel(fill: Long)

    /** Progress in `0.0..1.0`; safe to call from any thread while [zoneFillRun] is active. */
    @JvmStatic
    external fun zoneFillProgress(fill: Long): Double

    @JvmStatic
    external fun zoneFillZones(fill: Long): Int

    @JvmStatic
    external fun zoneFillRemovedIslands(fill: Long): Int

    @JvmStatic
    external fun zoneFillMs(fill: Long): Double

    @JvmStatic
    external fun zoneFillNote(fill: Long): String

    /** Applies computed fills to [doc] in one undo step ("Fill zones"). Throws [NetloomException]. */
    @JvmStatic
    external fun editZoneFills(doc: Long, board: Long, fill: Long)

    /**
     * Numeric fields of `kp_zone_settings`, or `null` if invalid:
     * 0 net, 1 priority, 2 clearance, 3 min_thickness, 4 pad_connection, 5 thermal_gap,
     * 6 thermal_width, 7 islands, 8 island_area_min, 9 hatch (0/1), 10 hatch_thickness,
     * 11 hatch_gap, 12 hatch_angle, 13 smoothing, 14 smoothing_radius, 15 layer_count,
     * 16..16+layer_count-1 layers[].
     */
    @JvmStatic
    external fun zoneSettingsNumbers(board: Long, zone: Int): DoubleArray?

    @JvmStatic
    external fun zoneSettingsName(board: Long, zone: Int): String

    /**
     * Adds a copper zone in one undo step. [xy] = interleaved `x, y` pairs (mm);
     * [ints] = `[net, priority, pad_connection, islands, hatch (0/1), smoothing]`;
     * [doubles] = `[clearance, min_thickness, thermal_gap, thermal_width, island_area_min,
     * hatch_thickness, hatch_gap, hatch_angle, smoothing_radius]`; [layers] = board copper layers.
     */
    @JvmStatic
    external fun editAddZone(
        doc: Long,
        board: Long,
        xy: DoubleArray,
        ints: IntArray,
        doubles: DoubleArray,
        layers: IntArray,
        name: String,
    )

    /** Patches an existing copper zone's settings in one undo step. Throws [NetloomException]. */
    @JvmStatic
    external fun editSetZone(
        doc: Long,
        board: Long,
        zone: Int,
        ints: IntArray,
        doubles: DoubleArray,
        layers: IntArray,
        name: String,
    )

    /** Replaces a copper zone's outer outline in one undo step. Throws [NetloomException]. */
    @JvmStatic
    external fun editSetZoneOutline(doc: Long, board: Long, zone: Int, xy: DoubleArray)

    // ---- Texts and graphic shapes (jni_draw.cpp) --------------------------------------------

    /** How many [ItemType.TEXT] or [ItemType.SHAPE] items the board has. */
    @JvmStatic
    external fun boardDrawingCount(board: Long, type: Int): Int

    /**
     * Numeric fields of `kp_text_props`, or `null` if the item cannot be edited:
     * 0 role, 1 layer, 2 width, 3 height, 4 thickness, 5 angle, 6 h_align, 7 v_align,
     * 8 bold, 9 italic, 10 mirrored, 11 knockout, 12 visible.
     */
    @JvmStatic
    external fun docTextPropsNumbers(doc: Long, board: Long, item: IntArray): DoubleArray?

    @JvmStatic
    external fun docTextPropsText(doc: Long, board: Long, item: IntArray): String?

    /**
     * Adds a board text at ([x], [y]) in one undo step.
     * [ints] = `[layer, h_align, v_align, bold, italic, mirrored, knockout, visible]`;
     * [doubles] = `[width, height, thickness, angle]`.
     */
    @JvmStatic
    external fun editAddText(
        doc: Long,
        board: Long,
        x: Double,
        y: Double,
        text: String,
        ints: IntArray,
        doubles: DoubleArray,
    )

    /** Patches an existing text's properties in one undo step. Throws [NetloomException]. */
    @JvmStatic
    external fun editSetText(
        doc: Long,
        board: Long,
        item: IntArray,
        text: String,
        ints: IntArray,
        doubles: DoubleArray,
    )

    /** Numeric fields of `kp_shape_props`, or `null`: 0 kind, 1 layer, 2 width, 3 filled (0/1). */
    @JvmStatic
    external fun docShapeProps(doc: Long, board: Long, item: IntArray): DoubleArray?

    /** Adds a graphic shape in one undo step. [xy] = interleaved `x, y` pairs (mm). */
    @JvmStatic
    external fun editAddShape(
        doc: Long,
        board: Long,
        xy: DoubleArray,
        kind: Int,
        layer: Int,
        width: Double,
        filled: Boolean,
    )

    /** Patches a graphic shape's layer, line width or fill in one undo step. */
    @JvmStatic
    external fun editSetShape(
        doc: Long,
        board: Long,
        item: IntArray,
        layer: Int,
        width: Double,
        filled: Boolean,
    )

    // ---- Design rules and net classes (jni_rules.cpp) ---------------------------------------

    /** Opens a `.kicad_pro` JSON text for editing (`null` / empty = empty project). Returns 0 on failure. */
    @JvmStatic
    external fun rulesOpen(json: ByteArray?): Long

    @JvmStatic
    external fun rulesFree(rules: Long)

    @JvmStatic
    external fun rulesText(rules: Long): ByteArray

    @JvmStatic
    external fun rulesGet(rules: Long, key: String): Double

    /** What KiCad takes for a rule that is not in the file, or NaN. */
    @JvmStatic
    external fun rulesDefault(key: String): Double

    @JvmStatic
    external fun rulesSet(rules: Long, key: String, value: Double)

    @JvmStatic
    external fun rulesClassNames(rules: Long): Array<String>

    @JvmStatic
    external fun rulesClassGet(rules: Long, cls: Int, key: String): Double

    @JvmStatic
    external fun rulesClassSet(rules: Long, cls: Int, key: String, value: Double)

    @JvmStatic
    external fun rulesClassAdd(rules: Long, name: String)

    @JvmStatic
    external fun rulesClassRename(rules: Long, cls: Int, newName: String)

    @JvmStatic
    external fun rulesClassRemove(rules: Long, cls: Int)

    /** Returns alternating `[pattern0, netClass0, pattern1, netClass1, ...]`. */
    @JvmStatic
    external fun rulesPatterns(rules: Long): Array<String>

    @JvmStatic
    external fun rulesPatternAdd(rules: Long, pattern: String, netClass: String)

    @JvmStatic
    external fun rulesPatternRemove(rules: Long, index: Int)

    @JvmStatic
    external fun rulesTrackWidths(rules: Long): DoubleArray

    @JvmStatic
    external fun rulesSetTrackWidths(rules: Long, widths: DoubleArray)

    /** Returns interleaved `[diameter0, drill0, ...]`. */
    @JvmStatic
    external fun rulesViaSizes(rules: Long): DoubleArray

    @JvmStatic
    external fun rulesSetViaSizes(rules: Long, diameters: DoubleArray, drills: DoubleArray)

    /** Returns interleaved `[width0, gap0, viaGap0, ...]`. */
    @JvmStatic
    external fun rulesDiffPairSizes(rules: Long): DoubleArray

    @JvmStatic
    external fun rulesSetDiffPairSizes(rules: Long, widths: DoubleArray, gaps: DoubleArray, viaGaps: DoubleArray)
}
