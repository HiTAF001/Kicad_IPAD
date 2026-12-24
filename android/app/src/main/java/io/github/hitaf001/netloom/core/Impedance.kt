// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import kotlin.math.abs

/**
 * Line structures for the impedance calculator, matching the iPad UI names.
 * These keys exist in tools/i18n/ui.tsv.
 */
enum class ImpedanceStructure(val key: String, val isPair: Boolean, val isStripline: Boolean, val usesFieldSolver: Boolean) {
    MICROSTRIP("Microstrip", false, false, false),
    COATED_MICROSTRIP("Coated microstrip", false, false, true),
    GROUNDED_COPLANAR("Grounded coplanar waveguide", false, false, true),
    COPLANAR("Coplanar waveguide", false, false, true),
    STRIPLINE("Stripline", false, true, false),
    DIFF_MICROSTRIP("Differential microstrip", true, false, false),
    DIFF_STRIPLINE("Differential stripline", true, true, false);

    companion object {
        fun fromKey(key: String): ImpedanceStructure? = entries.firstOrNull { it.key == key }
    }
}

/**
 * Calculation goal: impedance from width, or width from target impedance.
 */
enum class ImpedanceGoal(val key: String) {
    IMPEDANCE("Impedance"),
    WIDTH("Width");
}

/**
 * Inputs for a closed-form or field-solver impedance calculation.
 */
data class ImpedanceInput(
    val structure: ImpedanceStructure,
    val goal: ImpedanceGoal,
    val layerName: String = "",          // "" = own values, else copper layer name
    val er: Double = 4.5,                // relative permittivity
    val height: Double = 0.2,            // dielectric height / plane spacing (mm)
    val thickness: Double = 0.035,       // copper thickness (mm)
    val gapAbove: Double? = null,        // stripline: gap above trace (mm); null = centred
    val width: Double = 0.35,            // trace width (mm) when goal = IMPEDANCE
    val gap: Double = 0.15,              // pair gap or coplanar gap (mm)
    val target: Double = 50.0,           // target Z0 or Zdiff (ohm) when goal = WIDTH
    val frequency: Double = 1.0,         // frequency (GHz) for closed-form
    val coverThickness: Double = 0.01,   // coated microstrip: cover thickness over trace (mm)
    val coverEr: Double = 3.3,           // coated microstrip: cover εr
) {
    /** Returns the centred gapAbove for stripline, or null if not stripline. */
    val centredGapAbove: Double?
        get() = if (structure.isStripline) (height - thickness) / 2 else null

    /** Returns true if the stripline is centred. */
    val isCentred: Boolean
        get() = structure.isStripline && (gapAbove == null || abs(gapAbove - (height - thickness) / 2) < 1e-6)
}

/**
 * Result of a closed-form impedance calculation.
 */
data class ClosedFormResult(
    val width: Double,              // trace width (mm)
    val z0: Double = 0.0,           // single-ended impedance (ohm)
    val zDiff: Double = 0.0,        // differential impedance (ohm)
    val zOdd: Double = 0.0,         // odd-mode impedance (ohm)
    val zEven: Double = 0.0,        // even-mode impedance (ohm)
    val epsEven: Double = 0.0,      // effective εr (even mode)
    val epsOdd: Double = 0.0,       // effective εr (odd mode)
    val delayEven: Double = 0.0,    // delay (ps/cm) even mode
    val delayOdd: Double = 0.0,     // delay (ps/cm) odd mode
) {
    val isValid: Boolean get() = width > 0 && (z0 > 0 || zDiff > 0) && z0.isFinite() && zDiff.isFinite()
}

/**
 * Result of a field solver calculation (coated microstrip, CPW, CPWG).
 */
data class FieldSolverResult(
    val width: Double,              // trace width (mm); 0 = no width in range reaches target
    val z0: Double = 0.0,           // impedance (ohm)
    val epsEff: Double = 0.0,       // effective εr
    val delayPsPerCm: Double = 0.0, // delay (ps/cm)
) {
    val isValid: Boolean get() = width > 0 && z0 > 0 && z0.isFinite()
}

/**
 * Computes a closed-form impedance result on the current thread.
 * Returns null if inputs are invalid or result is not finite.
 */
fun computeClosedForm(input: ImpedanceInput): ClosedFormResult? {
    val freq = input.frequency * 1e9  // GHz to Hz

    return when (input.structure) {
        ImpedanceStructure.MICROSTRIP -> computeMicrostrip(input, freq)
        ImpedanceStructure.STRIPLINE -> computeStripline(input, freq)
        ImpedanceStructure.DIFF_MICROSTRIP -> computeDiffMicrostrip(input, freq)
        ImpedanceStructure.DIFF_STRIPLINE -> computeDiffStripline(input, freq)
        else -> null  // coated microstrip, coplanar, grounded coplanar use field solver
    }
}

private fun computeMicrostrip(input: ImpedanceInput, freq: Double): ClosedFormResult? {
    val er = input.er
    val h = input.height
    val t = input.thickness
    if (!(er >= 1.0 && h > 0 && t >= 0)) return null

    val width = if (input.goal == ImpedanceGoal.IMPEDANCE) {
        input.width
    } else {
        NativeCore.calcMicrostripWidth(er, h, t, input.target, freq)
    }
    if (!(width > 0)) return ClosedFormResult(width = 0.0)

    val raw = NativeCore.calcMicrostrip(er, h, t, width, freq)
    val z0 = raw.getOrElse(0) { 0.0 }
    val epsEven = raw.getOrElse(1) { 0.0 }
    val delayEven = raw.getOrElse(2) { 0.0 }

    return if (z0.isFinite()) ClosedFormResult(
        width = width,
        z0 = z0,
        epsEven = epsEven,
        delayEven = delayEven,
    ) else null
}

private fun computeStripline(input: ImpedanceInput, freq: Double): ClosedFormResult? {
    val er = input.er
    val h = input.height
    val t = input.thickness
    val a = input.gapAbove ?: input.centredGapAbove ?: return null
    if (!(er >= 1.0 && h > 0 && t >= 0 && a >= 0 && a + t < h)) return null

    val width = if (input.goal == ImpedanceGoal.IMPEDANCE) {
        input.width
    } else {
        NativeCore.calcStriplineWidth(er, h, t, input.target, a, freq)
    }
    if (!(width > 0)) return ClosedFormResult(width = 0.0)

    val raw = NativeCore.calcStripline(er, h, t, width, a, freq)
    val z0 = raw.getOrElse(0) { 0.0 }
    val epsEven = raw.getOrElse(1) { 0.0 }
    val delayEven = raw.getOrElse(2) { 0.0 }

    return if (z0.isFinite()) ClosedFormResult(
        width = width,
        z0 = z0,
        epsEven = epsEven,
        delayEven = delayEven,
    ) else null
}

private fun computeDiffMicrostrip(input: ImpedanceInput, freq: Double): ClosedFormResult? {
    val er = input.er
    val h = input.height
    val t = input.thickness
    val s = input.gap
    if (!(er >= 1.0 && h > 0 && t >= 0 && s >= 0)) return null

    val width = if (input.goal == ImpedanceGoal.IMPEDANCE) {
        input.width
    } else {
        NativeCore.calcCoupledMicrostripWidth(er, h, t, input.target, s, freq)
    }
    if (!(width > 0)) return ClosedFormResult(width = 0.0)

    val raw = NativeCore.calcCoupledMicrostrip(er, h, t, width, s, freq)
    val z0Even = raw.getOrElse(0) { 0.0 }
    val z0Odd = raw.getOrElse(1) { 0.0 }
    val zDiff = raw.getOrElse(2) { 0.0 }
    val epsEven = raw.getOrElse(3) { 0.0 }
    val epsOdd = raw.getOrElse(4) { 0.0 }
    val delayEven = raw.getOrElse(5) { 0.0 }
    val delayOdd = raw.getOrElse(6) { 0.0 }

    return if (zDiff.isFinite() && z0Odd.isFinite() && z0Even.isFinite()) ClosedFormResult(
        width = width,
        zDiff = zDiff,
        zOdd = z0Odd,
        zEven = z0Even,
        epsEven = epsEven,
        epsOdd = epsOdd,
        delayEven = delayEven,
        delayOdd = delayOdd,
    ) else null
}

private fun computeDiffStripline(input: ImpedanceInput, freq: Double): ClosedFormResult? {
    val er = input.er
    val h = input.height
    val t = input.thickness
    val s = input.gap
    if (!(er >= 1.0 && h > 0 && t >= 0 && s >= 0)) return null
    val own = input.gapAbove
    if (own != null && !(own >= 0 && own + t < h)) return null
    val a = own ?: -1.0 // a < 0 asks the core for a centred pair

    val width = if (input.goal == ImpedanceGoal.IMPEDANCE) {
        input.width
    } else {
        NativeCore.calcCoupledStriplineWidth(er, h, t, input.target, s, a, freq)
    }
    if (!(width > 0)) return ClosedFormResult(width = 0.0)

    val raw = NativeCore.calcCoupledStripline(er, h, t, width, s, a, freq)
    val z0Even = raw.getOrElse(0) { 0.0 }
    val z0Odd = raw.getOrElse(1) { 0.0 }
    val zDiff = raw.getOrElse(2) { 0.0 }
    val epsEven = raw.getOrElse(3) { 0.0 }
    val epsOdd = raw.getOrElse(4) { 0.0 }
    val delayEven = raw.getOrElse(5) { 0.0 }
    val delayOdd = raw.getOrElse(6) { 0.0 }

    return if (zDiff.isFinite() && z0Odd.isFinite() && z0Even.isFinite()) ClosedFormResult(
        width = width,
        zDiff = zDiff,
        zOdd = z0Odd,
        zEven = z0Even,
        epsEven = epsEven,
        epsOdd = epsOdd,
        delayEven = delayEven,
        delayOdd = delayOdd,
    ) else null
}

/**
 * Input for the field solver (coated microstrip, CPW, CPWG).
 */
data class FieldSolverInput(
    val kind: FieldKind,
    val er: Double,
    val height: Double,
    val thickness: Double,
    val width: Double? = null,       // null: solve for target
    val target: Double = 0.0,        // target impedance when width is null
    val gap: Double = 0.0,           // coplanar: gap to ground copper
    val cover: Double = 0.0,         // coated: cover thickness
    val coverEr: Double = 1.0,       // coated: cover εr
) {
    enum class FieldKind { COATED, COPLANAR, GROUNDED_COPLANAR }

    companion object {
        fun fromStructure(structure: ImpedanceStructure, input: ImpedanceInput): FieldSolverInput? {
            if (!structure.usesFieldSolver) return null

            val er = input.er
            val h = input.height
            val t = input.thickness
            if (er < 1.0 || h <= 0 || t < 0) return null

            return when (structure) {
                ImpedanceStructure.COATED_MICROSTRIP -> {
                    val d = input.coverThickness
                    val e = input.coverEr
                    if (d < 0 || e < 1.0) return@fromStructure null
                    FieldSolverInput(
                        kind = FieldKind.COATED,
                        er = er, height = h, thickness = t,
                        width = if (input.goal == ImpedanceGoal.IMPEDANCE) input.width else null,
                        target = if (input.goal == ImpedanceGoal.WIDTH) input.target else 0.0,
                        cover = d, coverEr = e,
                    )
                }
                ImpedanceStructure.GROUNDED_COPLANAR -> {
                    val s = input.gap
                    if (s < 0) return@fromStructure null
                    FieldSolverInput(
                        kind = FieldKind.GROUNDED_COPLANAR,
                        er = er, height = h, thickness = t,
                        width = if (input.goal == ImpedanceGoal.IMPEDANCE) input.width else null,
                        target = if (input.goal == ImpedanceGoal.WIDTH) input.target else 0.0,
                        gap = s,
                    )
                }
                ImpedanceStructure.COPLANAR -> {
                    val s = input.gap
                    if (s < 0) return@fromStructure null
                    FieldSolverInput(
                        kind = FieldKind.COPLANAR,
                        er = er, height = h, thickness = t,
                        width = if (input.goal == ImpedanceGoal.IMPEDANCE) input.width else null,
                        target = if (input.goal == ImpedanceGoal.WIDTH) input.target else 0.0,
                        gap = s,
                    )
                }
                else -> null
            }
        }
    }
}

/**
 * Runs the 2-D field solver on a background thread. The native calls themselves cannot be interrupted:
 * a cancelled caller gets no result, the solver stops before its next call.
 */
suspend fun runFieldSolver(input: FieldSolverInput): FieldSolverResult = withContext(Dispatchers.Default) {
    val grounded = input.kind == FieldSolverInput.FieldKind.GROUNDED_COPLANAR
    val coated = input.kind == FieldSolverInput.FieldKind.COATED

    val width = input.width ?: if (coated) {
        NativeCore.fieldCoveredMicrostripWidth(
            input.er, input.height, input.thickness, input.target, input.cover, input.coverEr,
        )
    } else {
        NativeCore.fieldCoplanarWidth(input.er, input.height, input.thickness, input.target, input.gap, grounded)
    }
    if (!(width > 0)) return@withContext FieldSolverResult(width = 0.0)
    ensureActive()

    val raw = if (coated) {
        NativeCore.fieldCoveredMicrostrip(
            input.er, input.height, input.thickness, width, input.cover, input.coverEr,
        )
    } else {
        NativeCore.fieldCoplanar(input.er, input.height, input.thickness, width, input.gap, grounded)
    }
    ensureActive()

    val z0 = raw.getOrElse(0) { 0.0 }
    if (!z0.isFinite() || z0 <= 0) return@withContext FieldSolverResult(width = 0.0)
    FieldSolverResult(
        width = width,
        z0 = z0,
        epsEff = raw.getOrElse(1) { 0.0 },
        delayPsPerCm = raw.getOrElse(2) { 0.0 },
    )
}

/**
 * Net class impedance target.
 */
data class NetClassTarget(
    val z0: Double = 0.0,           // single-ended target, ohm; 0 = none
    val zDiff: Double = 0.0,        // differential target, ohm; 0 = none
    val gap: Double = 0.0,          // pair gap, mm
    val tolerance: Double = 5.0,    // percent of impedance; rule's min/max width
) {
    val isSet: Boolean get() = z0 > 0 || (zDiff > 0 && gap > 0)
}

/** Length limits for a net class, in millimetres. */
data class NetClassLimits(
    val shortest: Double = 0.0,
    val longest: Double = 0.0,
    val difference: Double = 0.0,
    val inPairs: Boolean = true,
    val vias: Int = -1,
) {
    val isSet: Boolean get() = shortest > 0.0 || longest > 0.0 || difference > 0.0 || vias >= 0
}

/** Measured length of one net. */
data class NetClassLength(val net: Int, val length: Double)

/**
 * Width rule for a net class on one copper layer.
 */
data class NetClassWidth(
    val layer: Int,
    val layerName: String,
    val kind: TraceKind,
    val width: Double,
    val widthMin: Double,
    val widthMax: Double,
    val pairWidth: Double,
    val pairMin: Double,
    val pairMax: Double,
)

/**
 * Opaque handle to native `kp_zrules`.
 */
class ZRulesHandle(private var handle: Long) : AutoCloseable {
    @Synchronized
    fun <T> borrow(block: (Long) -> T): T {
        if (handle == 0L) throw NetloomException("The design rules are closed.")
        return block(handle)
    }

    @Synchronized
    override fun close() {
        val h = handle
        handle = 0L
        if (h != 0L) NativeCore.zrulesFree(h)
    }
}

/**
 * Opens net class impedance rules from a board, optional .kicad_pro and .kicad_dru bytes.
 */
fun openZRules(board: LoadedBoard, projectJson: ByteArray? = null, dru: ByteArray? = null): ZRulesHandle? {
    return board.withHandleOrNull { h ->
        val ptr = NativeCore.zrulesOpen(h, projectJson, dru)
        if (ptr == 0L) null else ZRulesHandle(ptr)
    }
}

/**
 * Reads all net class names from the rules handle.
 */
fun ZRulesHandle.classNames(): List<String> {
    return borrow { NativeCore.zrulesClassNames(it).toList() }
}

/**
 * Reads the target for a net class index.
 */
fun ZRulesHandle.target(cls: Int): NetClassTarget {
    return borrow { h ->
        val raw = NativeCore.zrulesTarget(h, cls)
        NetClassTarget(
            z0 = raw.getOrElse(0) { 0.0 },
            zDiff = raw.getOrElse(1) { 0.0 },
            gap = raw.getOrElse(2) { 0.0 },
            tolerance = raw.getOrElse(3) { 5.0 },
        )
    }
}

/**
 * Sets the target for a net class index.
 */
fun ZRulesHandle.setTarget(cls: Int, target: NetClassTarget) {
    borrow { h ->
        NativeCore.zrulesSetTarget(h, cls, target.z0, target.zDiff, target.gap, target.tolerance)
    }
}

/** Reads length limits for a net class. */
fun ZRulesHandle.limits(cls: Int): NetClassLimits = borrow { h ->
    val raw = NativeCore.zrulesLimits(h, cls)
    NetClassLimits(
        shortest = raw.getOrElse(0) { 0.0 },
        longest = raw.getOrElse(1) { 0.0 },
        difference = raw.getOrElse(2) { 0.0 },
        inPairs = raw.getOrElse(3) { 1.0 } != 0.0,
        vias = raw.getOrElse(4) { -1.0 }.toInt(),
    )
}

/** Sets length limits for a net class. */
fun ZRulesHandle.setLimits(cls: Int, limits: NetClassLimits) {
    borrow { h ->
        NativeCore.zrulesSetLimits(
            rules = h,
            cls = cls,
            min = limits.shortest,
            max = limits.longest,
            skew = limits.difference,
            inPairs = limits.inPairs,
            vias = limits.vias,
        )
    }
}

/** Returns the class nets with tracks, shortest first. */
fun ZRulesHandle.lengths(cls: Int, board: LoadedBoard): List<NetClassLength> {
    return borrow { rules ->
        board.withHandleOrNull { b ->
            val raw = NativeCore.zrulesLengths(rules, b, cls)
            List(raw.size / 2) { i -> NetClassLength(raw[i * 2].toInt(), raw[i * 2 + 1]) }
        }.orEmpty()
    }
}

/**
 * Returns copper layer names of the stackup, top to bottom.
 */
fun ZRulesHandle.layerNames(): List<String> {
    return borrow { NativeCore.zrulesLayerNames(it).toList() }
}

/**
 * Returns widths for a net class on all copper layers.
 */
fun ZRulesHandle.widths(cls: Int): List<NetClassWidth> {
    return borrow { h ->
        val names = NativeCore.zrulesLayerNames(h)
        val raw = NativeCore.zrulesWidthNumbers(h, cls)
        val count = names.size
        val result = ArrayList<NetClassWidth>(count)
        for (i in 0 until count) {
            val base = i * 7
            val kind = TraceKind.fromNative(raw.getOrElse(base) { 0.0 }.toInt())
            result.add(NetClassWidth(
                layer = i,
                layerName = names[i],
                kind = kind,
                width = raw.getOrElse(base + 1) { 0.0 },
                widthMin = raw.getOrElse(base + 2) { 0.0 },
                widthMax = raw.getOrElse(base + 3) { 0.0 },
                pairWidth = raw.getOrElse(base + 4) { 0.0 },
                pairMin = raw.getOrElse(base + 5) { 0.0 },
                pairMax = raw.getOrElse(base + 6) { 0.0 },
            ))
        }
        result
    }
}

/**
 * Generates the .kicad_dru text with the Netloom block rewritten.
 * Returns pair of (druText, skippedClasses).
 */
fun ZRulesHandle.generateDru(): Pair<String, String> {
    return borrow { h ->
        val raw = NativeCore.zrulesDru(h)
        val druText = raw.getOrElse(0) { "" }
        val skipped = raw.getOrElse(1) { "" }
        Pair(druText, skipped)
    }
}

