// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

/** Net class assignment pattern (`net_settings.netclass_patterns`). */
data class NetClassPattern(
    val index: Int,
    val pattern: String,
    val netClass: String,
)

/** Pre-defined via size (`board.design_settings.via_dimensions`). */
data class PredefinedViaSize(
    val diameter: Double,
    val drill: Double,
)

/** Pre-defined differential pair size (`board.design_settings.diff_pair_dimensions`). */
data class PredefinedDiffPairSize(
    val width: Double,
    val gap: Double,
    val viaGap: Double,
)

/** Opaque handle to native `kp_rules` for editing a `.kicad_pro` file in place. */
class ProjectRulesHandle(private var handle: Long) : AutoCloseable {
    @Synchronized
    fun <T> borrow(block: (Long) -> T): T {
        if (handle == 0L) throw NetloomException("The project rules are closed.")
        return block(handle)
    }

    @Synchronized
    override fun close() {
        val h = handle
        handle = 0L
        if (h != 0L) NativeCore.rulesFree(h)
    }
}

/** Opens a `.kicad_pro` JSON buffer for editing (`null` or empty = empty project). */
fun openProjectRules(json: ByteArray?): ProjectRulesHandle? {
    val ptr = NativeCore.rulesOpen(json)
    return if (ptr == 0L) null else ProjectRulesHandle(ptr)
}

fun ProjectRulesHandle.text(): ByteArray = borrow { NativeCore.rulesText(it) }

fun ProjectRulesHandle.rule(key: String): Double = borrow { NativeCore.rulesGet(it, key) }

fun ProjectRulesHandle.setRule(key: String, value: Double) {
    borrow { NativeCore.rulesSet(it, key, value) }
}

fun ProjectRulesHandle.classNames(): List<String> = borrow { NativeCore.rulesClassNames(it).toList() }

fun ProjectRulesHandle.classValue(cls: Int, key: String): Double = borrow { NativeCore.rulesClassGet(it, cls, key) }

fun ProjectRulesHandle.setClassValue(cls: Int, key: String, value: Double) {
    borrow { NativeCore.rulesClassSet(it, cls, key, value) }
}

/**
 * Updates both a diameter and drill key on a net class while keeping every intermediate state valid:
 * if the new diameter is larger than the old drill, sets the diameter first; else sets the drill first.
 */
fun ProjectRulesHandle.setClassDiameterAndDrill(
    cls: Int,
    diaKey: String,
    drillKey: String,
    diameter: Double,
    drill: Double,
) {
    borrow { h ->
        val oldDia = NativeCore.rulesClassGet(h, cls, diaKey)
        val oldDrill = NativeCore.rulesClassGet(h, cls, drillKey)
        val diaFirst = when {
            diameter.isNaN() -> true
            drill.isNaN() -> false
            oldDrill.isNaN() -> true
            else -> diameter > oldDrill
        }
        if (diaFirst) {
            NativeCore.rulesClassSet(h, cls, diaKey, diameter)
            try {
                NativeCore.rulesClassSet(h, cls, drillKey, drill)
            } catch (e: Throwable) {
                runCatching { NativeCore.rulesClassSet(h, cls, diaKey, oldDia) }
                throw e
            }
        } else {
            NativeCore.rulesClassSet(h, cls, drillKey, drill)
            try {
                NativeCore.rulesClassSet(h, cls, diaKey, diameter)
            } catch (e: Throwable) {
                runCatching { NativeCore.rulesClassSet(h, cls, drillKey, oldDrill) }
                throw e
            }
        }
    }
}

fun ProjectRulesHandle.addClass(name: String) {
    borrow { NativeCore.rulesClassAdd(it, name) }
}

fun ProjectRulesHandle.renameClass(cls: Int, newName: String) {
    borrow { NativeCore.rulesClassRename(it, cls, newName) }
}

fun ProjectRulesHandle.removeClass(cls: Int) {
    borrow { NativeCore.rulesClassRemove(it, cls) }
}

fun ProjectRulesHandle.patterns(): List<NetClassPattern> = borrow { h ->
    val raw = NativeCore.rulesPatterns(h)
    val count = raw.size / 2
    List(count) { i ->
        NetClassPattern(
            index = i,
            pattern = raw[i * 2],
            netClass = raw[i * 2 + 1],
        )
    }
}

fun ProjectRulesHandle.addPattern(pattern: String, netClass: String) {
    borrow { NativeCore.rulesPatternAdd(it, pattern, netClass) }
}

fun ProjectRulesHandle.removePattern(index: Int) {
    borrow { NativeCore.rulesPatternRemove(it, index) }
}

fun ProjectRulesHandle.trackWidths(): List<Double> = borrow { NativeCore.rulesTrackWidths(it).toList() }

fun ProjectRulesHandle.setTrackWidths(widths: List<Double>) {
    borrow { NativeCore.rulesSetTrackWidths(it, widths.toDoubleArray()) }
}

fun ProjectRulesHandle.viaSizes(): List<PredefinedViaSize> = borrow { h ->
    val raw = NativeCore.rulesViaSizes(h)
    val count = raw.size / 2
    List(count) { i ->
        PredefinedViaSize(diameter = raw[i * 2], drill = raw[i * 2 + 1])
    }
}

fun ProjectRulesHandle.setViaSizes(sizes: List<PredefinedViaSize>) {
    borrow { h ->
        val dias = DoubleArray(sizes.size) { sizes[it].diameter }
        val drills = DoubleArray(sizes.size) { sizes[it].drill }
        NativeCore.rulesSetViaSizes(h, dias, drills)
    }
}

fun ProjectRulesHandle.diffPairSizes(): List<PredefinedDiffPairSize> = borrow { h ->
    val raw = NativeCore.rulesDiffPairSizes(h)
    val count = raw.size / 3
    List(count) { i ->
        PredefinedDiffPairSize(width = raw[i * 3], gap = raw[i * 3 + 1], viaGap = raw[i * 3 + 2])
    }
}

fun ProjectRulesHandle.setDiffPairSizes(sizes: List<PredefinedDiffPairSize>) {
    borrow { h ->
        val widths = DoubleArray(sizes.size) { sizes[it].width }
        val gaps = DoubleArray(sizes.size) { sizes[it].gap }
        val viaGaps = DoubleArray(sizes.size) { sizes[it].viaGap }
        NativeCore.rulesSetDiffPairSizes(h, widths, gaps, viaGaps)
    }
}
