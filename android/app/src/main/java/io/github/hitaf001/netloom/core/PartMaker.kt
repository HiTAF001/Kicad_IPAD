// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import io.github.hitaf001.netloom.parseMillimetres
import io.github.hitaf001.netloom.tr
import org.json.JSONArray
import org.json.JSONObject
import java.util.UUID

/** A footprint, symbol library or library table the core made, with its notes for the user. */
class GeneratedLibraryText(
    val name: String,
    val text: ByteArray,
    val warnings: List<String>,
)

/** A library name that can be a file name: letters, digits, `_`, `-` and `.`. */
fun safeLibraryName(name: String): String {
    val cleaned = buildString {
        for (c in name.trim()) {
            append(if (c.isLetterOrDigit() || c == '_' || c == '-' || c == '.') c else '_')
        }
    }
    return cleaned.ifEmpty { "Netloom" }
}

/** The `kp_libgen_*` calls of `kpcore.h`, matching `LibGen` in `App/PartMaker.swift`. */
object LibGen {
    /** Footprint (`.kicad_mod`) from a package description (JSON). Throws [NetloomException]. */
    fun footprint(json: ByteArray): GeneratedLibraryText = take(NativeCore.libgenFootprint(json))

    /** Symbol library (`.kicad_sym`) holding one symbol made from a pin list (JSON). Throws [NetloomException]. */
    fun symbol(json: ByteArray): GeneratedLibraryText = take(NativeCore.libgenSymbol(json))

    /** A symbol library (`null` = new) with the symbols of [symbols] added or replaced. */
    fun putSymbols(library: ByteArray?, symbols: ByteArray): ByteArray =
        take(NativeCore.libgenPutSymbols(library, symbols)).text

    /** An `fp-lib-table` or `sym-lib-table` (`null` = new) with a row `name -> uri`; an existing row is replaced. */
    fun putTableRow(
        table: ByteArray?,
        symbols: Boolean,
        name: String,
        uri: String,
        descr: String,
    ): ByteArray = take(NativeCore.libgenPutTableRow(table, symbols, name, uri, descr)).text

    private fun take(raw: Array<String>): GeneratedLibraryText {
        val name = raw.getOrElse(0) { "" }
        val text = raw.getOrElse(1) { "" }.toByteArray(Charsets.UTF_8)
        val warnings = if (raw.size > 2) raw.slice(2 until raw.size) else emptyList()
        return GeneratedLibraryText(name = name, text = text, warnings = warnings)
    }
}

/** KiCad's electrical pin types, matching `PinElectricalType` in `App/PartMaker.swift`. */
enum class PinElectricalType(val rawValue: String) {
    INPUT("input"),
    OUTPUT("output"),
    BIDIRECTIONAL("bidirectional"),
    TRI_STATE("tri_state"),
    PASSIVE("passive"),
    POWER_IN("power_in"),
    POWER_OUT("power_out"),
    OPEN_COLLECTOR("open_collector"),
    OPEN_EMITTER("open_emitter"),
    NO_CONNECT("no_connect"),
    UNSPECIFIED("unspecified"),
    FREE("free"),
}

/** Where a pin goes on the symbol; [AUTOMATIC] places it from its electrical type. */
enum class PinSide(val rawValue: String) {
    AUTOMATIC(""),
    LEFT("left"),
    RIGHT("right"),
    TOP("top"),
    BOTTOM("bottom"),
}

/** One row of the pin table. */
data class PinRow(
    val id: String = UUID.randomUUID().toString(),
    val number: String = "",
    val name: String = "",
    val type: PinElectricalType = PinElectricalType.UNSPECIFIED,
    val side: PinSide = PinSide.AUTOMATIC,
)

/** How the leads of a package family sit (decides which dimensions the form asks for). */
enum class PackageKind {
    GULLWING_DUAL,
    GULLWING_QUAD,
    NO_LEAD_DUAL,
    NO_LEAD_QUAD,
    DIP,
    /** Two-terminal chips (R, C, L). */
    CHIP,
    /** SOT-223: gull-wing leads on one side, the tab opposite. */
    GULLWING_TAB,
    /** TO-252 style: the datasheet's land pattern for the leads and the tab. */
    TAB_SMD,
}

/** A chip size in the picker: imperial code (`"0603"`) and metric name (`"1608"`). */
data class ChipSizeOption(
    val code: String,
    val metric: String,
)

/** Package families offered by the new-part form, matching `PartFamily` in `App/PartMaker.swift`. */
enum class PartFamily(val rawValue: String, val kind: PackageKind) {
    SOIC("SOIC", PackageKind.GULLWING_DUAL),
    SSOP("SSOP", PackageKind.GULLWING_DUAL),
    TSSOP("TSSOP", PackageKind.GULLWING_DUAL),
    MSOP("MSOP", PackageKind.GULLWING_DUAL),
    SOT23("SOT-23", PackageKind.GULLWING_DUAL),
    QFP("QFP", PackageKind.GULLWING_QUAD),
    LQFP("LQFP", PackageKind.GULLWING_QUAD),
    TQFP("TQFP", PackageKind.GULLWING_QUAD),
    QFN("QFN", PackageKind.NO_LEAD_QUAD),
    DFN("DFN", PackageKind.NO_LEAD_DUAL),
    SON("SON", PackageKind.NO_LEAD_DUAL),
    DIP("DIP", PackageKind.DIP),
    SOT223("SOT-223", PackageKind.GULLWING_TAB),
    TO252("TO-252", PackageKind.TAB_SMD),
    TO263("TO-263", PackageKind.TAB_SMD),
    TO268("TO-268", PackageKind.TAB_SMD),
    RESISTOR("R", PackageKind.CHIP),
    CAPACITOR("C", PackageKind.CHIP),
    INDUCTOR("L", PackageKind.CHIP);

    /** The chip sizes the core knows for this family (imperial, metric), as KiCad's library has them. */
    val chipSizes: List<ChipSizeOption>
        get() = when (this) {
            RESISTOR -> RESISTOR_SIZES
            CAPACITOR -> CAPACITOR_SIZES
            INDUCTOR -> INDUCTOR_SIZES
            else -> emptyList()
        }

    companion object {
        private val RESISTOR_SIZES = listOf(
            ChipSizeOption("01005", "0402"),
            ChipSizeOption("0201", "0603"),
            ChipSizeOption("0402", "1005"),
            ChipSizeOption("0603", "1608"),
            ChipSizeOption("0805", "2012"),
            ChipSizeOption("1206", "3216"),
            ChipSizeOption("1210", "3225"),
            ChipSizeOption("1812", "4532"),
            ChipSizeOption("2010", "5025"),
            ChipSizeOption("2512", "6332"),
            ChipSizeOption("2816", "7142"),
            ChipSizeOption("4020", "10251"),
        )

        private val CAPACITOR_SIZES = listOf(
            ChipSizeOption("01005", "0402"),
            ChipSizeOption("0201", "0603"),
            ChipSizeOption("0402", "1005"),
            ChipSizeOption("0504", "1310"),
            ChipSizeOption("0603", "1608"),
            ChipSizeOption("0805", "2012"),
            ChipSizeOption("1206", "3216"),
            ChipSizeOption("1210", "3225"),
            ChipSizeOption("1808", "4520"),
            ChipSizeOption("1812", "4532"),
            ChipSizeOption("1825", "4564"),
            ChipSizeOption("2220", "5750"),
            ChipSizeOption("2225", "5664"),
            ChipSizeOption("3640", "9110"),
        )

        private val INDUCTOR_SIZES = listOf(
            ChipSizeOption("01005", "0402"),
            ChipSizeOption("0201", "0603"),
            ChipSizeOption("0402", "1005"),
            ChipSizeOption("0603", "1608"),
            ChipSizeOption("0805", "2012"),
            ChipSizeOption("1008", "2520"),
            ChipSizeOption("1206", "3216"),
            ChipSizeOption("1210", "3225"),
            ChipSizeOption("1806", "4516"),
            ChipSizeOption("1812", "4532"),
            ChipSizeOption("2010", "5025"),
            ChipSizeOption("2512", "6332"),
        )
    }
}

/** A datasheet dimension as typed: minimum and maximum (one of them alone = exact). */
data class RangeText(
    val min: String = "",
    val max: String = "",
) {
    val isEmpty: Boolean get() = min.isBlank() && max.isBlank()

    /** The JSON value the core reads: `[min, max]`, one number, or `null`. */
    fun toJsonValue(): Any? {
        val a = parseMillimetres(min)
        val b = parseMillimetres(max)
        return when {
            a != null && b != null -> JSONArray().put(minOf(a, b)).put(maxOf(a, b))
            a != null -> a
            b != null -> b
            else -> null
        }
    }
}

/** Everything the new-part form holds, matching `PartDraft` in `App/PartMaker.swift`. */
data class PartDraft(
    val name: String = "",
    val datasheet: String = "",
    val family: PartFamily = PartFamily.SOIC,
    val pinCount: String = "8",
    val pitch: String = "1.27",
    val bodyX: RangeText = RangeText(),
    val bodyY: RangeText = RangeText(),
    val span: RangeText = RangeText(),
    val leadLength: RangeText = RangeText(),
    val leadWidth: RangeText = RangeText(),
    val exposedPad: Boolean = false,
    val epX: String = "",
    val epY: String = "",
    val rowSpacing: String = "7.62",
    val drill: String = "0.8",
    /** Longer pads outwards (SMD): KiCad's `_HandSolder` footprints. */
    val handSolder: Boolean = false,
    /** Chips: a size from the table (`"0603"`), empty = body and terminal typed in. */
    val chipSize: String = "0603",
    /** SOT-223: tab width (the tab is as long as a lead's foot). */
    val tabWidth: RangeText = RangeText(),
    /** SOT-223 / TO-252: the tab's pad number, empty = the core's default. */
    val tabPin: String = "",
    /** TO-252: the centre lead is cut off, the tab takes its number. */
    val cutCentre: Boolean = false,
    /** TO-252: recommended land pattern (empty = KiCad library's for this lead count and pitch). */
    val leadPadX: String = "",
    val leadPadY: String = "",
    val tabPadX: String = "",
    val tabPadY: String = "",
    val landLength: String = "",
    val pins: List<PinRow> = emptyList(),
    val libraryName: String = "Netloom",
) {
    val packagePinCount: Int?
        get() = if (family.kind == PackageKind.CHIP) 2 else pinCount.trim().toIntOrNull()

    /**
     * Pad numbers the footprint gets, so the pins the symbol should have (as `fpgen.cpp` counts
     * them: a tab may share a lead's number); the exposed pad is not counted.
     */
    val footprintPinCount: Int?
        get() {
            val n = packagePinCount ?: return null
            val tab = tabPin.trim().toIntOrNull() ?: 0
            return when (family.kind) {
                PackageKind.GULLWING_TAB -> if (tab in 1..n) n else n + 1
                PackageKind.TAB_SMD -> {
                    val centre = 1 + n / 2
                    val cut = cutCentre && n % 2 == 1
                    val tabNumber = if (tab > 0) tab else if (cut) centre else n + 1
                    val shared = tabNumber <= n && !(cut && tabNumber == centre)
                    n - (if (cut) 1 else 0) + (if (shared) 0 else 1)
                }
                else -> n
            }
        }

    /** Families that can have an exposed (thermal) pad under the body. */
    val hasExposedPadOption: Boolean
        get() = family.kind == PackageKind.GULLWING_DUAL ||
            family.kind == PackageKind.GULLWING_QUAD ||
            family.kind == PackageKind.NO_LEAD_DUAL ||
            family.kind == PackageKind.NO_LEAD_QUAD

    val pinMismatch: Boolean
        get() {
            val n = footprintPinCount ?: return false
            if (pins.isEmpty()) return false
            val extra = if (exposedPad && hasExposedPadOption) 1 else 0
            return pins.size != n && pins.size != n + extra
        }

    /** Library names become file names: letters, digits, `_`, `-` and `.`. */
    val safeLibraryName: String get() = safeLibraryName(libraryName)

    /**
     * Returns a draft with [newFamily]; leaving or entering a chip or tab package resets the pin
     * count and pitch to that kind's usual values.
     */
    fun selectFamily(newFamily: PartFamily): PartDraft {
        if (newFamily == family) return this
        val oldKind = family.kind
        val newKind = newFamily.kind
        if (newKind == oldKind) return copy(family = newFamily)

        var nextPinCount = pinCount
        var nextPitch = pitch
        var nextBodyX = bodyX
        var nextBodyY = bodyY
        var nextChipSize = chipSize

        val specialOld = oldKind == PackageKind.CHIP ||
            oldKind == PackageKind.GULLWING_TAB ||
            oldKind == PackageKind.TAB_SMD

        when (newKind) {
            PackageKind.GULLWING_TAB -> {
                nextPinCount = "3"
                nextPitch = "2.3"
            }
            PackageKind.TAB_SMD -> {
                // Empty pitch and body: the series' land pattern and outline for this lead count
                // (a body typed for another kind is measured the other way round).
                nextPinCount = "3"
                nextPitch = ""
                nextBodyX = RangeText()
                nextBodyY = RangeText()
            }
            PackageKind.CHIP -> {
                nextPinCount = "2"
            }
            PackageKind.DIP -> {
                if (specialOld) {
                    nextPinCount = "8"
                    nextPitch = "2.54"
                }
            }
            PackageKind.GULLWING_DUAL, PackageKind.GULLWING_QUAD,
            PackageKind.NO_LEAD_DUAL, PackageKind.NO_LEAD_QUAD -> {
                if (specialOld) {
                    nextPinCount = "8"
                    nextPitch = "1.27"
                }
            }
        }

        if (newKind == PackageKind.CHIP && nextChipSize.isNotEmpty() &&
            newFamily.chipSizes.none { it.code == nextChipSize }
        ) {
            nextChipSize = "0603"
        }

        return copy(
            family = newFamily,
            pinCount = nextPinCount,
            pitch = nextPitch,
            bodyX = nextBodyX,
            bodyY = nextBodyY,
            chipSize = nextChipSize,
        )
    }

    /** Rows 1..[count] (keeping what is typed in the rows that stay). */
    fun numberPins(count: Int): PartDraft {
        val rows = pins.take(count).mapIndexedTo(ArrayList(count)) { i, row ->
            if (row.number.isBlank()) row.copy(number = "${i + 1}") else row
        }
        while (rows.size < count) {
            rows.add(PinRow(number = "${rows.size + 1}"))
        }
        return copy(pins = rows)
    }

    /** The package description JSON for `kp_libgen_footprint`. */
    fun packageJson(): ByteArray {
        val spec = JSONObject()
        spec.put("family", family.rawValue)

        val n = packagePinCount
        if (n != null && family.kind != PackageKind.CHIP) {
            spec.put("pins", n)
        }

        if (handSolder && family.kind != PackageKind.DIP) {
            spec.put("hand_solder", true)
        }

        val tab = tabPin.trim().toIntOrNull()
        if (tab != null && tab > 0 &&
            (family.kind == PackageKind.GULLWING_TAB || family.kind == PackageKind.TAB_SMD)
        ) {
            spec.put("tab_pin", tab)
        }

        when (family.kind) {
            PackageKind.CHIP -> {
                if (chipSize.isEmpty()) {
                    spec.putIfNotNull("body_x", bodyX.toJsonValue())
                    spec.putIfNotNull("body_y", bodyY.toJsonValue())
                    spec.putIfNotNull("lead_length", leadLength.toJsonValue())
                } else {
                    spec.put("size", chipSize)
                }
            }

            PackageKind.GULLWING_TAB -> {
                parseMillimetres(pitch)?.let { spec.put("pitch", it) }
                spec.putIfNotNull("body_x", bodyX.toJsonValue())
                spec.putIfNotNull("body_y", bodyY.toJsonValue())
                spec.putIfNotNull("lead_span_x", span.toJsonValue())
                spec.putIfNotNull("lead_length", leadLength.toJsonValue())
                spec.putIfNotNull("lead_width", leadWidth.toJsonValue())
                spec.putIfNotNull("tab_width", tabWidth.toJsonValue())
            }

            PackageKind.TAB_SMD -> {
                parseMillimetres(pitch)?.let { spec.put("pitch", it) }
                if (cutCentre) {
                    spec.put("cut_centre", true)
                }
                val lpx = parseMillimetres(leadPadX)
                val lpy = parseMillimetres(leadPadY)
                if (lpx != null && lpy != null) {
                    spec.put("lead_pad", JSONArray().put(lpx).put(lpy))
                }
                val tpx = parseMillimetres(tabPadX)
                val tpy = parseMillimetres(tabPadY)
                if (tpx != null && tpy != null) {
                    spec.put("tab_pad", JSONArray().put(tpx).put(tpy))
                }
                parseMillimetres(landLength)?.let { spec.put("land_length", it) }
                spec.putIfNotNull("body_x", bodyX.toJsonValue())
                spec.putIfNotNull("body_y", bodyY.toJsonValue())
            }

            PackageKind.DIP -> {
                parseMillimetres(pitch)?.let { spec.put("pitch", it) }
                parseMillimetres(rowSpacing)?.let { spec.put("row_spacing", it) }
                parseMillimetres(drill)?.let { spec.put("drill", it) }
                spec.putIfNotNull("body_x", bodyX.toJsonValue())
                spec.putIfNotNull("body_y", bodyY.toJsonValue())
            }

            PackageKind.GULLWING_DUAL, PackageKind.GULLWING_QUAD,
            PackageKind.NO_LEAD_DUAL, PackageKind.NO_LEAD_QUAD -> {
                parseMillimetres(pitch)?.let { spec.put("pitch", it) }
                spec.putIfNotNull("body_x", bodyX.toJsonValue())
                spec.putIfNotNull("body_y", bodyY.toJsonValue())
                spec.putIfNotNull("lead_length", leadLength.toJsonValue())
                spec.putIfNotNull("lead_width", leadWidth.toJsonValue())

                if (family.kind == PackageKind.GULLWING_DUAL || family.kind == PackageKind.GULLWING_QUAD) {
                    spec.putIfNotNull("lead_span_x", span.toJsonValue())
                }
                if (family.kind == PackageKind.GULLWING_QUAD) {
                    spec.putIfNotNull("lead_span_y", span.toJsonValue())
                }
                if (exposedPad) {
                    val x = parseMillimetres(epX)
                    if (x != null) {
                        spec.put("ep_x", x)
                        spec.put("ep_y", parseMillimetres(epY) ?: x)
                    }
                }
            }
        }

        return spec.toString().toByteArray(Charsets.UTF_8)
    }

    /** The pin list JSON for `kp_libgen_symbol`; [footprint] points at the generated footprint. */
    fun symbolJson(footprint: String): ByteArray {
        val partName = name.trim()
        val pinArray = JSONArray()
        for (row in pins) {
            val number = row.number.trim()
            if (number.isEmpty()) continue
            val pin = JSONObject()
            pin.put("number", number)
            pin.put("name", row.name.trim())
            pin.put("type", row.type.rawValue)
            if (row.side != PinSide.AUTOMATIC) {
                pin.put("side", row.side.rawValue)
            }
            pinArray.put(pin)
        }

        val spec = JSONObject()
        spec.put("name", partName)
        spec.put("value", partName)
        spec.put("pins", pinArray)

        if (footprint.isNotEmpty()) {
            spec.put("footprint", footprint)
        }
        val link = datasheet.trim()
        if (link.isNotEmpty()) {
            spec.put("datasheet", link)
        }
        return spec.toString().toByteArray(Charsets.UTF_8)
    }

    companion object {
        /** A filled form for the CI screenshot (`--es panel newpart`): 74HC595 in SOIC-16 (JEDEC MS-012AC). */
        fun demo(): PartDraft {
            val demoPins = listOf(
                "QB" to PinElectricalType.TRI_STATE,
                "QC" to PinElectricalType.TRI_STATE,
                "QD" to PinElectricalType.TRI_STATE,
                "QE" to PinElectricalType.TRI_STATE,
                "QF" to PinElectricalType.TRI_STATE,
                "QG" to PinElectricalType.TRI_STATE,
                "QH" to PinElectricalType.TRI_STATE,
                "GND" to PinElectricalType.POWER_IN,
                "QH'" to PinElectricalType.OUTPUT,
                "~SRCLR" to PinElectricalType.INPUT,
                "SRCLK" to PinElectricalType.INPUT,
                "RCLK" to PinElectricalType.INPUT,
                "~OE" to PinElectricalType.INPUT,
                "SER" to PinElectricalType.INPUT,
                "QA" to PinElectricalType.TRI_STATE,
                "VCC" to PinElectricalType.POWER_IN,
            )
            return PartDraft(
                name = "74HC595",
                family = PartFamily.SOIC,
                pinCount = "16",
                pitch = "1.27",
                bodyX = RangeText(min = "3.8", max = "4.0"),
                bodyY = RangeText(min = "9.8", max = "10.0"),
                span = RangeText(min = "5.8", max = "6.2"),
                leadLength = RangeText(min = "0.4", max = "1.27"),
                leadWidth = RangeText(min = "0.31", max = "0.51"),
                pins = demoPins.mapIndexed { index, (pinName, type) ->
                    PinRow(
                        id = "demo-${index + 1}",
                        number = "${index + 1}",
                        name = pinName,
                        type = type,
                    )
                },
            )
        }
    }
}

private fun JSONObject.putIfNotNull(key: String, value: Any?) {
    if (value != null) {
        put(key, value)
    }
}

/**
 * Adds a generated part to the libraries of a KiCad project folder through SAF, matching
 * `PartInstaller` in `App/PartMaker.swift`. Call from a background thread (`Dispatchers.IO`).
 */
object PartInstaller {
    /** Unregistered MIME type so Android's ExternalStorageProvider keeps exact filenames without appending `.bin`. */
    const val KICAD_LIB_MIME = "application/x-kicad-library"

    private class TablePlan(
        val existing: SafEntry?,
        val data: ByteArray?,
    )

    /** Writes the footprint, merges the symbol and adds the table rows, for those given; returns the paths written. */
    fun install(
        context: Context,
        footprint: GeneratedLibraryText?,
        symbol: GeneratedLibraryText?,
        library: String,
        treeUri: Uri,
    ): List<String> {
        val failed = context.tr("The file could not be written.")
        val root = SafTree.root(treeUri)
        val rootChildren = try {
            SafTree.children(context, treeUri, root)
        } catch (_: Exception) {
            throw NetloomException(context.tr("The folder could not be read."))
        }
        val byName = rootChildren.associateBy { it.name }

        // Refuse before writing anything when a table already uses the name for another library
        // or when a file/folder name conflicts with what we need to write.
        val fpUri = "\${KIPRJMOD}/$library.pretty"
        val symUri = "\${KIPRJMOD}/$library.kicad_sym"
        val fpTable = footprint?.let { checkTable(context, byName["fp-lib-table"], library, fpUri, failed) }
        val symTable = symbol?.let { checkTable(context, byName["sym-lib-table"], library, symUri, failed) }

        val prettyName = "$library.pretty"
        val existingPretty = byName[prettyName]
        if (footprint != null && existingPretty != null && !existingPretty.isFolder) {
            throw NetloomException(failed)
        }

        val symFileName = "$library.kicad_sym"
        val existingSym = byName[symFileName]
        if (symbol != null && existingSym != null && existingSym.isFolder) {
            throw NetloomException(failed)
        }

        // Prepare merged symbol and table bytes before touching the folder.
        val mergedSymbols = symbol?.let { part ->
            LibGen.putSymbols(existingSym?.let { readBytes(context, it.uri) }, part.text)
        }
        val newFpTable = fpTable?.let {
            LibGen.putTableRow(it.data, symbols = false, name = library, uri = fpUri, descr = "Parts made by Netloom")
        }
        val newSymTable = symTable?.let {
            LibGen.putTableRow(it.data, symbols = true, name = library, uri = symUri, descr = "Parts made by Netloom")
        }

        val written = arrayListOf<String>()

        if (footprint != null) {
            val prettyUri = existingPretty?.uri ?: createDocument(
                context = context,
                parent = root,
                mimeType = Document.MIME_TYPE_DIR,
                displayName = prettyName,
                failed = failed,
            )
            val fpFileName = "${footprint.name}.kicad_mod"
            val prettyChildren = try {
                SafTree.children(context, treeUri, prettyUri)
            } catch (_: Exception) {
                throw NetloomException(context.tr("The folder could not be read."))
            }
            val existingFp = prettyChildren.firstOrNull { it.name == fpFileName }
            if (existingFp != null && existingFp.isFolder) {
                throw NetloomException(failed)
            }
            val fpDocUri = existingFp?.uri ?: createDocument(
                context = context,
                parent = prettyUri,
                mimeType = KICAD_LIB_MIME,
                displayName = fpFileName,
                failed = failed,
            )
            FileWriter.write(context, fpDocUri, footprint.text)
            written.add("$prettyName/$fpFileName")
        }

        if (mergedSymbols != null) {
            val symDocUri = existingSym?.uri ?: createDocument(
                context = context,
                parent = root,
                mimeType = KICAD_LIB_MIME,
                displayName = symFileName,
                failed = failed,
            )
            FileWriter.write(context, symDocUri, mergedSymbols)
            written.add(symFileName)
        }

        if (fpTable != null && newFpTable != null) {
            val tableUri = fpTable.existing?.uri ?: createDocument(
                context = context,
                parent = root,
                mimeType = KICAD_LIB_MIME,
                displayName = "fp-lib-table",
                failed = failed,
            )
            FileWriter.write(context, tableUri, newFpTable)
            written.add("fp-lib-table")
        }

        if (symTable != null && newSymTable != null) {
            val tableUri = symTable.existing?.uri ?: createDocument(
                context = context,
                parent = root,
                mimeType = KICAD_LIB_MIME,
                displayName = "sym-lib-table",
                failed = failed,
            )
            FileWriter.write(context, tableUri, newSymTable)
            written.add("sym-lib-table")
        }

        return written
    }

    /** Returns the table to update (`null` when it already has the row); throws when the name points elsewhere. */
    private fun checkTable(
        context: Context,
        entry: SafEntry?,
        library: String,
        uri: String,
        failed: String,
    ): TablePlan? {
        if (entry != null && entry.isFolder) {
            throw NetloomException(failed)
        }
        val data = entry?.let { readBytes(context, it.uri) }
        if (data != null) {
            val text = data.toString(Charsets.UTF_8)
            val nameToken = "(name \"$library\")"
            val uriToken = "(uri \"$uri\")"
            for (line in text.lineSequence()) {
                if (nameToken in line) {
                    if (uriToken in line) {
                        return null
                    }
                    throw NetloomException(
                        context.tr(
                            "The project already has a library named %@ that points elsewhere. Choose another library name.",
                            library,
                        ),
                    )
                }
            }
        }
        return TablePlan(existing = entry, data = data)
    }

    private fun createDocument(
        context: Context,
        parent: Uri,
        mimeType: String,
        displayName: String,
        failed: String,
    ): Uri = try {
        DocumentsContract.createDocument(
            context.contentResolver,
            parent,
            mimeType,
            displayName,
        )
    } catch (_: Exception) {
        null
    } ?: throw NetloomException(failed)

    /** Reads an existing file; throws rather than returning `null` so existing files are never overwritten unread. */
    private fun readBytes(context: Context, uri: Uri): ByteArray {
        val stream = try {
            context.contentResolver.openInputStream(uri)
        } catch (_: Exception) {
            null
        } ?: throw NetloomException(context.tr("The file could not be read."))
        return try {
            stream.use { it.readBytes() }
        } catch (_: Exception) {
            throw NetloomException(context.tr("The file could not be read."))
        }
    }
}
