// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

/** One part of a line: where its symbol is. */
data class BomPart(val reference: String, val sheet: Int, val symbol: Int)

data class BomLine(
    val id: Int,
    /** As shown: "R1-R7,R9". */
    val references: String,
    val value: String,
    val footprint: String,
    val notFitted: Boolean,
    /** The user's own fields that are filled in, "MPN: RC0603". */
    val details: List<String>,
    val parts: List<BomPart>,
)

class Bom(val lines: List<BomLine>, val partCount: Int, val unnumbered: Int, val csv: ByteArray)

/** The bill of materials of a schematic over all its sheets (any thread); null for a board. */
fun LoadedBoard.makeBom(grouped: Boolean, fittedOnly: Boolean): Bom? = withHandleOrNull { h ->
    val bom = NativeCore.bomMake(h, grouped, fittedOnly)
    if (bom == 0L) return@withHandleOrNull null

    try {
        val (partCount, unnumbered, lineCount) = NativeCore.bomCounts(bom).toList()
        val names = NativeCore.bomFieldNames(bom)
        val lines = (0 until lineCount).map { i ->
            // references, value, footprint, then one text per field
            val texts = NativeCore.bomLineTexts(bom, i)
            val places = NativeCore.bomLinePlaces(bom, i)
            val references = NativeCore.bomLineReferences(bom, i)
            BomLine(
                id = i,
                references = texts[0],
                value = texts[1],
                footprint = texts[2],
                notFitted = NativeCore.bomLineNotFitted(bom, i),
                details = names.indices.filter { texts[3 + it].isNotEmpty() }.map { "${names[it]}: ${texts[3 + it]}" },
                parts = references.indices.map { BomPart(references[it], places[it * 2], places[it * 2 + 1]) },
            )
        }
        Bom(lines, partCount, unnumbered, NativeCore.bomCsv(bom))
    } finally {
        NativeCore.bomFree(bom)
    }
}
