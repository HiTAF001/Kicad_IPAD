// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

/** One sublayer of a stack layer (dielectrics can have several). Lengths in mm. */
data class StackupSublayer(
    val thickness: Double,
    val material: String,
    val epsilonR: Double,
    val lossTangent: Double,
)

/** One layer of the board stack, top to bottom (`kp_board_stackup_layer`). Lengths in mm. */
data class StackupLayer(
    val id: Int,
    val name: String,
    val type: String,
    val material: String,
    val thickness: Double,
    val epsilonR: Double,
    val lossTangent: Double,
    val sublayers: List<StackupSublayer>,
) {
    val isCopper: Boolean get() = type == "copper"
    val isDielectric: Boolean get() = type == "core" || type == "prepreg"
    val isSolderMask: Boolean get() = type.contains("Solder Mask")
}

/** The layer stack of a board; [fromFile] is false when it is KiCad's default for this board. */
data class Stackup(
    val layers: List<StackupLayer> = emptyList(),
    val fromFile: Boolean = false,
    val copperFinish: String = "",
) {
    val copperLayers: List<StackupLayer> get() = layers.filter { it.isCopper }

    companion object {
        /** The finishes KiCad's board setup offers. */
        val FINISHES: List<String> = listOf(
            "None",
            "HAL SnPb",
            "HAL lead-free",
            "ENIG",
            "ENEPIG",
            "Hard gold",
            "Immersion tin",
            "Immersion nickel",
            "Immersion gold",
            "Immersion silver",
            "HT_OSP",
            "OSP",
            "User defined",
        )
    }
}

/** A change to one (sub)layer for the stackup editor; `null` leaves a value as it is. */
data class StackupChange(
    val layer: Int,
    val sub: Int,
    val thickness: Double? = null,
    val material: String? = null,
    val epsilonR: Double? = null,
    val lossTangent: Double? = null,
)

/** A dielectric material as its maker publishes it (`kp_material_at`). */
data class StackupMaterial(
    val name: String,
    val isMask: Boolean,
    val epsilonR: Double,
    /** `null`: not published. */
    val lossTangent: Double?,
    /** 0: not stated. */
    val frequencyGHz: Double,
    val source: String,
) {
    companion object {
        val all: List<StackupMaterial> by lazy {
            val numbers = NativeCore.materialNumbers()
            val texts = NativeCore.materialTexts()
            List(numbers.size / 4) { i ->
                StackupMaterial(
                    name = texts.getOrElse(i * 2) { "" },
                    isMask = numbers[i * 4] != 0.0,
                    epsilonR = numbers[i * 4 + 1],
                    lossTangent = numbers[i * 4 + 2].takeIf { it >= 0.0 },
                    frequencyGHz = numbers[i * 4 + 3],
                    source = texts.getOrElse(i * 2 + 1) { "" },
                )
            }
        }
    }
}

/** What carries the return current of a trace (`KP_TRACE_*`). */
enum class TraceKind {
    NONE,
    MICROSTRIP,
    STRIPLINE;

    companion object {
        fun fromNative(value: Int): TraceKind = entries.getOrElse(value) { NONE }
    }
}

/** Where a trace on one copper layer sits (`kp_board_trace_geometry`). Lengths in mm. */
data class TraceGeometry(
    val kind: TraceKind = TraceKind.NONE,
    val thickness: Double = 0.0,
    /** Microstrip: dielectric height; stripline: plane-to-plane spacing. */
    val height: Double = 0.0,
    /** Stripline: gap between the upper plane and the top of the trace. */
    val gapAbove: Double = 0.0,
    val epsilonR: Double = 1.0,
    val lossTangent: Double = 0.0,
)

/** Reads the layer stack; empty for schematics and closed boards. */
fun LoadedBoard.stackup(): Stackup {
    if (isSchematic) return Stackup()
    return withHandleOrNull { h ->
        val numbers = NativeCore.stackupLayerNumbers(h)
        val texts = NativeCore.stackupLayerTexts(h)
        val count = (numbers.size - 1) / 4
        val layers = List(count) { i ->
            val subNumbers = NativeCore.stackupSubNumbers(h, i)
            val subMaterials = NativeCore.stackupSubMaterials(h, i)
            StackupLayer(
                id = i,
                name = texts.getOrElse(i * 3) { "" },
                type = texts.getOrElse(i * 3 + 1) { "" },
                material = texts.getOrElse(i * 3 + 2) { "" },
                thickness = numbers[i * 4],
                epsilonR = numbers[i * 4 + 1],
                lossTangent = numbers[i * 4 + 2],
                sublayers = List(subNumbers.size / 3) { s ->
                    StackupSublayer(
                        thickness = subNumbers[s * 3],
                        material = subMaterials.getOrElse(s) { "" },
                        epsilonR = subNumbers[s * 3 + 1],
                        lossTangent = subNumbers[s * 3 + 2],
                    )
                },
            )
        }
        Stackup(
            layers = layers,
            fromFile = numbers.lastOrNull() == 1.0,
            copperFinish = texts.getOrElse(count * 3) { "" },
        )
    } ?: Stackup()
}

/** Geometry of a trace on [copperLayer] (board layer name) from the stackup. */
fun LoadedBoard.traceGeometry(copperLayer: String): TraceGeometry =
    withHandleOrNull { h ->
        val raw = NativeCore.traceGeometry(h, copperLayer)
        if (raw.size < 6) {
            null
        } else {
            TraceGeometry(TraceKind.fromNative(raw[0].toInt()), raw[1], raw[2], raw[3], raw[4], raw[5])
        }
    } ?: TraceGeometry()

/**
 * Applies all [changes] and the [copperFinish] (`null` = unchanged) in one undo step.
 * Throws [NetloomException] with the core's message.
 */
fun BoardDocument.setStackup(board: LoadedBoard, changes: List<StackupChange>, copperFinish: String?) {
    val indices = IntArray(changes.size * 2)
    val values = DoubleArray(changes.size * 3)
    changes.forEachIndexed { i, c ->
        indices[i * 2] = c.layer
        indices[i * 2 + 1] = c.sub
        values[i * 3] = c.thickness ?: -1.0
        values[i * 3 + 1] = c.epsilonR ?: -1.0
        values[i * 3 + 2] = c.lossTangent ?: -1.0
    }
    val materials = Array(changes.size) { changes[it].material }
    withHandleOrNull { dh ->
        board.withHandleOrNull { bh ->
            NativeCore.editStackup(dh, bh, indices, values, materials, copperFinish)
        }
    } ?: throw NetloomException("The edit could not be made.")
}
