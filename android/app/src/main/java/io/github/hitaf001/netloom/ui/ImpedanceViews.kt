// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.core.ClosedFormResult
import io.github.hitaf001.netloom.core.FieldSolverInput
import io.github.hitaf001.netloom.core.ImpedanceGoal
import io.github.hitaf001.netloom.core.ImpedanceInput
import io.github.hitaf001.netloom.core.ImpedanceStructure
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.Stackup
import io.github.hitaf001.netloom.core.StackupLayer
import io.github.hitaf001.netloom.core.TraceGeometry
import io.github.hitaf001.netloom.core.TraceKind
import io.github.hitaf001.netloom.core.computeClosedForm
import io.github.hitaf001.netloom.core.runFieldSolver
import io.github.hitaf001.netloom.core.stackup
import io.github.hitaf001.netloom.core.traceGeometry
import io.github.hitaf001.netloom.formatMillimetres
import io.github.hitaf001.netloom.parseMillimetres
import io.github.hitaf001.netloom.tr
import kotlinx.coroutines.delay
import java.math.BigDecimal
import java.math.MathContext
import java.util.Locale
import kotlin.math.abs
import kotlin.math.round

/** Waits for the typing to settle before the field solver starts. */
private const val SOLVE_DELAY_MS = 300L

private val ImpedanceStructure.isCoplanar: Boolean
    get() = this == ImpedanceStructure.COPLANAR || this == ImpedanceStructure.GROUNDED_COPLANAR

@Composable
private fun ImpedanceStructure.title(): String = when (this) {
    ImpedanceStructure.MICROSTRIP -> tr("Microstrip")
    ImpedanceStructure.COATED_MICROSTRIP -> tr("Coated microstrip")
    ImpedanceStructure.GROUNDED_COPLANAR -> tr("Grounded coplanar waveguide")
    ImpedanceStructure.COPLANAR -> tr("Coplanar waveguide")
    ImpedanceStructure.STRIPLINE -> tr("Stripline")
    ImpedanceStructure.DIFF_MICROSTRIP -> tr("Differential microstrip")
    ImpedanceStructure.DIFF_STRIPLINE -> tr("Differential stripline")
}

/**
 * Impedance of a trace, or the width for a target impedance, matching `App/ImpedanceViews.swift`.
 * The values come from a copper layer of the open board or are typed in; it works without a board.
 *
 * [initialLine] (name of an [ImpedanceStructure]) is for the CI screenshots. The rows for the net
 * classes and the stackup editor show up with their callbacks.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun ImpedancePanel(
    board: LoadedBoard?,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
    initialLine: String? = null,
    onOpenNetClasses: (() -> Unit)? = null,
    onEditStackup: (() -> Unit)? = null,
) {
    val pcb = board?.takeIf { !it.isSchematic && !it.isFabrication }
    val stackup = remember(pcb) { pcb?.stackup() ?: Stackup() }

    var structure by rememberSaveable { mutableStateOf(ImpedanceStructure.MICROSTRIP) }
    var goal by rememberSaveable { mutableStateOf(ImpedanceGoal.IMPEDANCE) }
    var layerName by rememberSaveable { mutableStateOf("") } // "" = own values
    var er by rememberSaveable { mutableStateOf("4.5") }
    var height by rememberSaveable { mutableStateOf("0.2") }
    var thickness by rememberSaveable { mutableStateOf("0.035") }
    var gapAbove by rememberSaveable { mutableStateOf("") } // stripline only; "" = centred
    var width by rememberSaveable { mutableStateOf("0.35") }
    var gap by rememberSaveable { mutableStateOf("0.15") }
    var target by rememberSaveable { mutableStateOf("50") }
    var frequency by rememberSaveable { mutableStateOf("1") }
    var coverThickness by rememberSaveable { mutableStateOf("0.01") } // over the trace top
    var coverEr by rememberSaveable { mutableStateOf("3.3") }
    var loaded by rememberSaveable { mutableStateOf(false) }
    var fieldResult by remember { mutableStateOf<ClosedFormResult?>(null) }
    var solving by remember { mutableStateOf(false) }

    /** Fills the dielectric from a copper layer of the board ("" = keep own values). */
    fun applyLayer(name: String) {
        layerName = name
        if (name.isEmpty() || pcb == null) return
        val g = pcb.traceGeometry(name)
        if (g.kind == TraceKind.NONE) return

        er = formatNumber(g.epsilonR)
        height = formatMillimetres(g.height)
        thickness = formatMillimetres(g.thickness)

        if (g.kind == TraceKind.STRIPLINE) {
            structure = if (structure.isPair) ImpedanceStructure.DIFF_STRIPLINE else ImpedanceStructure.STRIPLINE
            gapAbove = g.gapAboveText()
        } else {
            // outer layer: keep a coated or coplanar line, the mask is its cover
            if (structure != ImpedanceStructure.COATED_MICROSTRIP && !structure.isCoplanar) {
                structure = if (structure.isPair) {
                    ImpedanceStructure.DIFF_MICROSTRIP
                } else {
                    ImpedanceStructure.MICROSTRIP
                }
            }
            gapAbove = ""
            val mask = stackup.solderMaskOver(name)
            if (mask != null) {
                coverThickness = formatMillimetres(mask.thickness)
                coverEr = formatNumber(mask.epsilonR)
            }
        }
    }

    LaunchedEffect(Unit) {
        if (loaded) return@LaunchedEffect
        loaded = true
        if (initialLine != null) {
            val match = ImpedanceStructure.entries.firstOrNull { it.name.equals(initialLine, ignoreCase = true) }
                ?: when (initialLine.lowercase(Locale.ROOT)) {
                    "groundedcoplanar", "cpwg" -> ImpedanceStructure.GROUNDED_COPLANAR
                    "coatedmicrostrip", "coated" -> ImpedanceStructure.COATED_MICROSTRIP
                    "diffmicrostrip" -> ImpedanceStructure.DIFF_MICROSTRIP
                    "diffstripline" -> ImpedanceStructure.DIFF_STRIPLINE
                    else -> null
                }
            match?.let { structure = it }
        }
        // Start from the first copper layer of the open board.
        stackup.copperLayers.firstOrNull()?.let { applyLayer(it.name) }
    }

    /** Every value the chosen line needs, or null while one is missing or out of range. */
    val input: ImpedanceInput? = run {
        val needsWidth = goal == ImpedanceGoal.IMPEDANCE
        val coated = structure == ImpedanceStructure.COATED_MICROSTRIP
        ImpedanceInput(
            structure = structure,
            goal = goal,
            er = parseMillimetres(er)?.takeIf { it >= 1.0 } ?: return@run null,
            height = parseMillimetres(height) ?: return@run null,
            thickness = parseNonNegative(thickness) ?: return@run null,
            gapAbove = if (structure.isStripline) parseNonNegative(gapAbove) else null,
            width = if (needsWidth) parseMillimetres(width) ?: return@run null else 0.0,
            target = if (!needsWidth) parseMillimetres(target) ?: return@run null else 0.0,
            gap = if (structure.isPair || structure.isCoplanar) parseMillimetres(gap) ?: return@run null else 0.0,
            frequency = if (structure.usesFieldSolver) 1.0 else parseMillimetres(frequency) ?: return@run null,
            coverThickness = if (coated) parseNonNegative(coverThickness) ?: return@run null else 0.0,
            coverEr = if (coated) parseMillimetres(coverEr)?.takeIf { it >= 1.0 } ?: return@run null else 1.0,
        )
    }

    val closedForm = remember(input) { input?.let { computeClosedForm(it) } }
    val fieldInput = remember(input) { input?.let { FieldSolverInput.fromStructure(it.structure, it) } }

    LaunchedEffect(fieldInput) {
        if (fieldInput == null) {
            fieldResult = null
            solving = false
            return@LaunchedEffect
        }
        solving = true
        delay(SOLVE_DELAY_MS)
        val r = runFieldSolver(fieldInput)
        fieldResult = if (!r.isValid && fieldInput.width != null) {
            null
        } else {
            ClosedFormResult(width = r.width, z0 = r.z0, epsEven = r.epsEff, delayEven = r.delayPsPerCm)
        }
        solving = false
    }

    Column(modifier = modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 8.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = tr("Impedance"),
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f)
                    .padding(horizontal = 8.dp),
            )
            TextButton(onClick = onClose) {
                Text(tr("Done"))
            }
        }
        HorizontalDivider()

        Column(
            modifier = Modifier
                .weight(1f, fill = false)
                .verticalScroll(rememberScrollState())
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            PickerRow(
                label = tr("Line"),
                current = structure.title(),
                choices = ImpedanceStructure.entries.map { it to it.title() },
                onPick = { structure = it },
            )
            val calculateDesc = tr("Calculate")
            SingleChoiceSegmentedButtonRow(
                modifier = Modifier
                    .fillMaxWidth()
                    .semantics { contentDescription = calculateDesc },
            ) {
                ImpedanceGoal.entries.forEachIndexed { i, g ->
                    SegmentedButton(
                        selected = goal == g,
                        onClick = { goal = g },
                        shape = SegmentedButtonDefaults.itemShape(index = i, count = ImpedanceGoal.entries.size),
                    ) {
                        Text(text = if (g == ImpedanceGoal.IMPEDANCE) tr("Impedance") else tr("Width"), maxLines = 1, overflow = TextOverflow.Ellipsis)
                    }
                }
            }

            if (pcb != null) {
                // The layer whose values are in the fields; none once they were changed by hand.
                val geometry = remember(pcb, layerName) {
                    if (layerName.isEmpty()) null else pcb.traceGeometry(layerName)
                }
                val selected = if (geometry != null && geometry.matches(er, height, thickness, gapAbove)) layerName else ""
                PickerRow(
                    label = tr("Board layer"),
                    current = selected.ifEmpty { tr("Own values") },
                    choices = listOf("" to tr("Own values")) + stackup.copperLayers.map { it.name to it.name },
                    onPick = { applyLayer(it) },
                )
                if (selected.isNotEmpty() && geometry != null) {
                    Note(
                        when (geometry.kind) {
                            TraceKind.MICROSTRIP -> tr("Outer layer over the next copper layer as its plane.")
                            TraceKind.STRIPLINE -> tr(
                                "Inner layer between the copper layers above and below as planes; εr is the average of the dielectrics on both sides.",
                            )
                            TraceKind.NONE -> tr("This layer has no copper layer next to it to use as a plane.")
                        },
                    )
                } else if (!stackup.fromFile) {
                    Note(tr("The board file has no stackup; KiCad's default stack is used."))
                }
            }

            Heading(tr("Dielectric"))
            NumberField(tr("Relative permittivity (εr)"), er, { er = it })
            NumberField(
                label = when {
                    structure.isStripline -> tr("Plane spacing")
                    structure == ImpedanceStructure.COPLANAR -> tr("Substrate thickness")
                    else -> tr("Dielectric height")
                },
                value = height,
                onChange = { height = it },
                unit = "mm",
            )
            NumberField(tr("Copper thickness"), thickness, { thickness = it }, unit = "mm")
            if (structure.isStripline) {
                NumberField(
                    label = tr("Gap above the trace"),
                    value = gapAbove,
                    onChange = { gapAbove = it },
                    unit = "mm",
                    placeholder = tr("centred"),
                )
                Note(
                    tr(
                        "Plane spacing is from plane to plane, the trace's copper included. Leave the gap empty for a trace centred between the planes.",
                    ),
                )
            }
            if (structure == ImpedanceStructure.COATED_MICROSTRIP) {
                NumberField(tr("Cover over the trace"), coverThickness, { coverThickness = it }, unit = "mm")
                NumberField(tr("Cover εr"), coverEr, { coverEr = it })
                Note(
                    tr(
                        "A flat cover over the substrate that also fills the space beside the trace: solder mask, or the next dielectric with its εr for an embedded microstrip.",
                    ),
                )
            }
            if (structure == ImpedanceStructure.COPLANAR) {
                Note(tr("No plane under the substrate: air below it."))
            }

            Heading(tr("Trace"))
            if (goal == ImpedanceGoal.IMPEDANCE) {
                NumberField(tr("Width"), width, { width = it }, unit = "mm")
            } else {
                NumberField(
                    label = if (structure.isPair) tr("Target differential impedance") else tr("Target impedance"),
                    value = target,
                    onChange = { target = it },
                    unit = "Ω",
                )
            }
            if (structure.isPair) {
                NumberField(tr("Gap between the traces"), gap, { gap = it }, unit = "mm")
            } else if (structure.isCoplanar) {
                NumberField(tr("Gap to the ground copper"), gap, { gap = it }, unit = "mm")
                Note(tr("The ground copper on both sides of the trace reaches far out (a pour or wide tracks)."))
            }
            if (!structure.usesFieldSolver) {
                NumberField(tr("Frequency"), frequency, { frequency = it }, unit = "GHz")
            }

            Heading(tr("Result"))
            ResultRows(
                structure = structure,
                goal = goal,
                solving = structure.usesFieldSolver && solving,
                result = if (structure.usesFieldSolver) fieldResult else closedForm,
            )
            if (structure.usesFieldSolver) {
                Note(tr("2-D field solution: static values, without dispersion."))
            }

            if (pcb != null) {
                Heading(tr("Stackup"))
                StackupRows(stackup)
                if (!stackup.fromFile) {
                    Note(tr("KiCad's default stack for this board (no stackup in the file)."))
                }
                if (onEditStackup != null) {
                    LinkRow(tr("Edit stackup"), onEditStackup)
                }
                if (onOpenNetClasses != null) {
                    LinkRow(tr("Net class impedance"), onOpenNetClasses)
                    Note(
                        tr("Target impedance per net class, kept as width rules that KiCad's design rule check uses."),
                    )
                }
            }
        }
    }
}

@Composable
private fun ResultRows(
    structure: ImpedanceStructure,
    goal: ImpedanceGoal,
    solving: Boolean,
    result: ClosedFormResult?,
) {
    when {
        solving -> Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            CircularProgressIndicator(strokeWidth = 2.dp, modifier = Modifier.size(18.dp))
            Text(
                text = tr("Solving the field…"),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }

        result == null -> Note(tr("Enter positive values."))

        result.width <= 0.0 -> Note(tr("No width in range gives this impedance."))

        else -> {
            val askedImpedance = goal == ImpedanceGoal.IMPEDANCE
            if (!askedImpedance) {
                ResultRow(tr("Width"), millimetresText(result.width), emphasised = true)
            }
            if (structure.isPair) {
                ResultRow(tr("Differential impedance"), ohmsText(result.zDiff), emphasised = askedImpedance)
                ResultRow(tr("Odd-mode impedance"), ohmsText(result.zOdd))
                ResultRow(tr("Even-mode impedance"), ohmsText(result.zEven))
                ResultRow(tr("Common-mode impedance"), ohmsText(result.zEven / 2))
                ResultRow(
                    tr("Effective εr (odd / even)"),
                    String.format(Locale.US, "%.3f / %.3f", result.epsOdd, result.epsEven),
                )
                ResultRow(tr("Delay (odd mode)"), delayText(result.delayOdd))
            } else {
                ResultRow(tr("Impedance"), ohmsText(result.z0), emphasised = askedImpedance)
                ResultRow(tr("Effective εr"), String.format(Locale.US, "%.3f", result.epsEven))
                ResultRow(tr("Delay"), delayText(result.delayEven))
            }
        }
    }
}

@Composable
private fun StackupRows(stackup: Stackup) {
    for (layer in stackup.layers) {
        if (layer.thickness <= 0.0) continue
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = layer.name,
                    style = MaterialTheme.typography.bodyMedium,
                    fontWeight = if (layer.isCopper) FontWeight.SemiBold else FontWeight.Normal,
                    color = if (layer.isCopper) NetloomWarningOrange else MaterialTheme.colorScheme.onSurface,
                )
                if (!layer.isCopper) {
                    Note(layer.details())
                }
            }
            Text(
                text = millimetresText(layer.thickness),
                style = MaterialTheme.typography.bodyMedium.copy(fontFeatureSettings = "tnum"),
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
    ResultRow(tr("Total thickness"), millimetresText(stackup.layers.sumOf { it.thickness }))
}

// ---- Rows ------------------------------------------------------------------------------------

@Composable
private fun Heading(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        fontWeight = FontWeight.SemiBold,
        color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(top = 10.dp),
    )
}

@Composable
private fun Note(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
}

@Composable
private fun NumberField(
    label: String,
    value: String,
    onChange: (String) -> Unit,
    unit: String? = null,
    placeholder: String? = null,
) {
    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(text = label, maxLines = 1, overflow = TextOverflow.Ellipsis) },
        placeholder = if (placeholder != null) ({ Text(placeholder) }) else null,
        suffix = if (unit != null) ({ Text(unit) }) else null,
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
        modifier = Modifier.fillMaxWidth(),
    )
}

@Composable
private fun <T> PickerRow(label: String, current: String, choices: List<Pair<T, String>>, onPick: (T) -> Unit) {
    var expanded by remember { mutableStateOf(false) }

    Row(verticalAlignment = Alignment.CenterVertically) {
        Text(text = label, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
        Box {
            TextButton(onClick = { expanded = true }) {
                Text(current)
                Icon(NetloomIcons.ChevronDown, contentDescription = null, modifier = Modifier.size(18.dp))
            }
            DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
                for ((value, title) in choices) {
                    DropdownMenuItem(
                        text = { Text(title) },
                        onClick = {
                            expanded = false
                            onPick(value)
                        },
                    )
                }
            }
        }
    }
}

@Composable
private fun ResultRow(title: String, value: String, emphasised: Boolean = false) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text(text = title, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.weight(1f))
        Text(
            text = value,
            style = (if (emphasised) MaterialTheme.typography.titleLarge else MaterialTheme.typography.bodyMedium)
                .copy(fontFeatureSettings = "tnum"),
            fontWeight = if (emphasised) FontWeight.SemiBold else FontWeight.Normal,
        )
    }
}

@Composable
private fun LinkRow(title: String, onClick: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick)
            .heightIn(min = 48.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = title,
            style = MaterialTheme.typography.bodyLarge,
            color = MaterialTheme.colorScheme.primary,
            modifier = Modifier.weight(1f),
        )
    }
}

// ---- Values ----------------------------------------------------------------------------------

private fun TraceGeometry.gapAboveText(): String {
    val centred = abs(gapAbove - (height - thickness) / 2) < 1e-6
    return if (centred) "" else formatMillimetres(gapAbove)
}

private fun TraceGeometry.matches(er: String, height: String, thickness: String, gapAbove: String): Boolean =
    er == formatNumber(epsilonR) && height == formatMillimetres(this.height) &&
        thickness == formatMillimetres(this.thickness) &&
        (kind != TraceKind.STRIPLINE || gapAbove == gapAboveText())

/** The solder mask on an outer copper layer: the layer next to it in the stackup. */
private fun Stackup.solderMaskOver(copper: String): StackupLayer? {
    val i = layers.indexOfFirst { it.name == copper }
    if (i < 0) return null
    return listOfNotNull(layers.getOrNull(i - 1), layers.getOrNull(i + 1))
        .firstOrNull { it.isSolderMask && it.thickness > 0 }
}

private fun StackupLayer.details(): String = buildList {
    if (material.isNotEmpty()) add(material)
    add("εr " + formatNumber(epsilonR))
    if (isDielectric) add("tan δ " + formatNumber(lossTangent))
    if (sublayers.size > 1) add("×${sublayers.size}")
}.joinToString(" · ")

private fun parseNonNegative(text: String): Double? =
    text.trim().replace(',', '.').toDoubleOrNull()?.takeIf { it.isFinite() && it >= 0.0 }

private fun formatNumber(v: Double): String = formatMillimetres(round(v * 10_000.0) / 10_000.0)

private fun millimetresText(v: Double): String =
    BigDecimal(v).round(MathContext(4)).stripTrailingZeros().toPlainString() + " mm"

private fun ohmsText(v: Double): String = String.format(Locale.US, "%.2f Ω", v)

private fun delayText(psPerCm: Double): String =
    String.format(Locale.US, "%.2f ps/cm · %.1f ps/in", psPerCm, psPerCm * 2.54)
