// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import java.time.OffsetDateTime
import java.time.format.DateTimeFormatter
import java.time.temporal.ChronoUnit

/** What the pages of a board PDF show. */
enum class PdfKind {
    /** One page per layer. */
    LAYERS,

    /** Pads, silkscreen and outline, front and back. */
    ASSEMBLY,

    /** Copper films in true size: toner transfer, UV film, dry film. */
    HOME,
}

enum class PdfHoles(val raw: Int) {
    NONE(0),
    MARKS(1),
    REAL(2),
}

/** Paper of the pages without a border ([core] is the core's name). */
enum class PdfPaper(val core: String, val title: String) {
    A4("A4", "A4"),
    A3("A3", "A3"),
    A5("A5", "A5"),
    LETTER("USLetter", "US Letter"),
}

data class PdfSettings(
    val kind: PdfKind = PdfKind.LAYERS,
    /** Board layer indices. */
    val layers: Set<Int> = emptySet(),
    val color: Boolean = true,
    val frame: Boolean = true,
    val trueSize: Boolean = true,
    val holes: PdfHoles = PdfHoles.REAL,
    val paper: PdfPaper = PdfPaper.A4,
    /** Layer pages: the back layers as seen from below. */
    val mirrorBack: Boolean = false,
    /** Films: the printed side lies on the copper, so the front is the mirrored one. */
    val printOnCopper: Boolean = true,
    val negative: Boolean = false,
    /** Schematics: only the sheet that is shown. */
    val currentSheetOnly: Boolean = false,
)

class PdfOutput(val data: ByteArray, val notes: List<String>)

/** Layers that can get a page of their own, in the order of the layer list. */
val LoadedBoard.pdfLayerSlots: List<LayerSlot>
    get() = boardLayerSlots.filter { it.hasContent || it.kind == LayerKind.COPPER || it.kind == LayerKind.EDGE }

/** The settings a kind of PDF starts with. */
fun LoadedBoard.pdfDefaults(settings: PdfSettings, kind: PdfKind): PdfSettings {
    // a single sided board needs one film
    val copper = copperSlots
    val used = copper.filter { it.hasContent }.ifEmpty { copper }.map { it.boardLayer }
    val silk = pdfLayerSlots.filter { it.kind == LayerKind.SILK && it.hasContent }.map { it.boardLayer }

    return settings.copy(
        kind = kind,
        layers = (if (kind == PdfKind.LAYERS) used + silk else used).toSet(),
        holes = if (kind == PdfKind.HOME) PdfHoles.MARKS else PdfHoles.REAL,
        trueSize = kind != PdfKind.ASSEMBLY,
    )
}

/** "B.Cu,Edge.Cuts;~F.Cu,Edge.Cuts": a page per ';', '~' mirrors it (kp_board_pdf). */
fun LoadedBoard.pdfPages(settings: PdfSettings): String {
    val all = boardLayerSlots
    val edge = all.filter { it.kind == LayerKind.EDGE }.map { it.name }
    val chosen = pdfLayerSlots.filter { it.boardLayer in settings.layers }

    return when (settings.kind) {
        PdfKind.LAYERS -> chosen.joinToString(";") { slot ->
            val names = if (slot.kind == LayerKind.EDGE) listOf(slot.name) else listOf(slot.name) + edge
            (if (settings.mirrorBack && slot.side < 0) "~" else "") + names.joinToString(",")
        }
        PdfKind.ASSEMBLY -> listOf(1, -1).mapNotNull { side ->
            val names = listOf(LayerKind.MASK, LayerKind.SILK).flatMap { kind ->
                all.filter { it.kind == kind && it.side == side }.map { it.name }
            }
            if (names.isEmpty()) null else (if (side < 0) "~" else "") + (names + edge).joinToString(",")
        }.joinToString(";")
        PdfKind.HOME -> chosen.joinToString(";") { slot ->
            (if ((slot.side >= 0) == settings.printOnCopper) "~" else "") + (listOf(slot.name) + edge).joinToString(",")
        }
    }
}

/** Writes the PDF (any thread); throws [NetloomException] with the core's message. */
fun LoadedBoard.makePdf(baseName: String, settings: PdfSettings): PdfOutput? = withHandleOrNull { h ->
    val home = !isSchematic && settings.kind == PdfKind.HOME
    val flags = intArrayOf(
        if (settings.color && !home) 1 else 0,
        if (settings.frame && !home) 1 else 0,
        settings.holes.raw,
        if (home && settings.negative) 1 else 0,
    )
    val date = OffsetDateTime.now().truncatedTo(ChronoUnit.SECONDS).format(DateTimeFormatter.ISO_OFFSET_DATE_TIME)
    val pdf = NativeCore.pdfMake(
        board = h,
        baseName = baseName,
        sheet = if (settings.currentSheetOnly) sheetIndex else -1,
        pages = if (isSchematic) null else pdfPages(settings),
        flags = flags,
        scale = if (home || settings.trueSize) 1.0 else 0.0,
        paper = settings.paper.core,
        date = date,
    )
    if (pdf == 0L) return@withHandleOrNull null

    try {
        PdfOutput(NativeCore.pdfData(pdf), NativeCore.pdfNotes(pdf).toList())
    } finally {
        NativeCore.pdfFree(pdf)
    }
}
