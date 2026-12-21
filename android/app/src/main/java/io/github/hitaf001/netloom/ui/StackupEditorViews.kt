// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.listSaver
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.core.BoardKind
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.Stackup
import io.github.hitaf001.netloom.core.StackupChange
import io.github.hitaf001.netloom.core.StackupMaterial
import io.github.hitaf001.netloom.core.StackupSublayer
import io.github.hitaf001.netloom.core.stackup
import io.github.hitaf001.netloom.formatMillimetres
import io.github.hitaf001.netloom.tr
import java.util.Locale
import kotlin.math.abs

private data class StackupDraft(
    val thickness: String = "",
    val material: String = "",
    val epsilonR: String = "",
    val lossTangent: String = "",
)

private data class StackupEditorRow(
    val id: String,
    val layer: Int,
    val sub: Int,
    val name: String,
    val type: String,
    val subCount: Int,
    val original: StackupSublayer,
) {
    val isCopper: Boolean get() = type == "copper"
    val isDielectric: Boolean get() = type == "core" || type == "prepreg"
    val isMask: Boolean get() = type.contains("Solder Mask")
}

private data class CopperWeightPreset(
    val label: String,
    val mm: Double,
)

/** Copper weights: 1 oz/ft² = 35 µm. */
private val COPPER_WEIGHT_PRESETS = listOf(
    CopperWeightPreset("½ oz", 0.0175),
    CopperWeightPreset("1 oz", 0.035),
    CopperWeightPreset("2 oz", 0.07),
)

/**
 * Stackup editor for copper, dielectric and solder mask layers, materials, permittivity, loss
 * tangent and copper finish, matching `App/StackupEditorViews.swift`.
 *
 * Applied as one undo step; when the board rebuilds, the fields refresh from the new stackup.
 */
@Composable
fun StackupEditorPanel(
    board: LoadedBoard?,
    canEditStackup: Boolean,
    onApply: (List<StackupChange>, String?) -> Unit,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val pcb = board?.takeIf { it.kind == BoardKind.PCB }
    val stack = remember(pcb) { pcb?.stackup() ?: Stackup() }

    val rows = remember(pcb) {
        buildList {
            for (l in stack.layers) {
                if (!l.isCopper && !l.isDielectric && !l.isSolderMask) continue
                val subs = l.sublayers.ifEmpty {
                    listOf(StackupSublayer(l.thickness, l.material, l.epsilonR, l.lossTangent))
                }
                subs.forEachIndexed { subIndex, s ->
                    add(
                        StackupEditorRow(
                            id = "${l.id}/$subIndex",
                            layer = l.id,
                            sub = subIndex,
                            name = l.name,
                            type = l.type,
                            subCount = subs.size,
                            original = s,
                        ),
                    )
                }
            }
        }
    }

    val originalFinish = remember(pcb) { stack.copperFinish.ifEmpty { "None" } }
    val draftSaver = remember {
        listSaver<Map<String, StackupDraft>, String>(
            save = { map ->
                buildList(map.size * 5) {
                    for ((id, d) in map) {
                        add(id)
                        add(d.thickness)
                        add(d.material)
                        add(d.epsilonR)
                        add(d.lossTangent)
                    }
                }
            },
            restore = { list ->
                buildMap {
                    var i = 0
                    while (i + 4 < list.size) {
                        put(
                            list[i],
                            StackupDraft(
                                thickness = list[i + 1],
                                material = list[i + 2],
                                epsilonR = list[i + 3],
                                lossTangent = list[i + 4],
                            ),
                        )
                        i += 5
                    }
                }
            },
        )
    }
    var drafts by rememberSaveable(pcb?.name, stack.layers.hashCode(), stateSaver = draftSaver) {
        mutableStateOf(
            rows.associate { row ->
                row.id to StackupDraft(
                    thickness = formatMillimetres(row.original.thickness),
                    material = row.original.material,
                    epsilonR = if (row.isCopper) "" else formatMillimetres(row.original.epsilonR),
                    lossTangent = if (row.isCopper) "" else formatMillimetres(row.original.lossTangent),
                )
            },
        )
    }
    var finish by rememberSaveable(pcb?.name, originalFinish) { mutableStateOf(originalFinish) }

    val allMaterials = remember { StackupMaterial.all }
    val dielectricMaterials = remember(allMaterials) { allMaterials.filter { !it.isMask } }
    val maskMaterials = remember(allMaterials) { allMaterials.filter { it.isMask } }

    val changes = remember(rows, drafts) {
        rows.mapNotNull { row ->
            val d = drafts[row.id] ?: return@mapNotNull null
            val o = row.original
            val t = parseStackupNonNegative(d.thickness)?.takeIf { abs(it - o.thickness) > 1e-9 }
            val mat = if (!row.isCopper) {
                d.material.trim().takeIf { it != o.material && it.isNotEmpty() }
            } else {
                null
            }
            val er = if (!row.isCopper) {
                parseStackupNonNegative(d.epsilonR)?.takeIf { abs(it - o.epsilonR) > 1e-9 }
            } else {
                null
            }
            val tan = if (!row.isCopper) {
                parseStackupNonNegative(d.lossTangent)?.takeIf { abs(it - o.lossTangent) > 1e-9 }
            } else {
                null
            }
            if (t != null || mat != null || er != null || tan != null) {
                StackupChange(
                    layer = row.layer,
                    sub = row.sub,
                    thickness = t,
                    material = mat,
                    epsilonR = er,
                    lossTangent = tan,
                )
            } else {
                null
            }
        }
    }

    val hasInvalidField = remember(rows, drafts) {
        rows.any { row ->
            val d = drafts[row.id] ?: return@any false
            if (parseStackupNonNegative(d.thickness) == null) return@any true
            !row.isCopper && (
                parseStackupNonNegative(d.epsilonR) == null ||
                    parseStackupNonNegative(d.lossTangent) == null
                )
        }
    }

    val total = remember(rows, drafts) {
        rows.sumOf { row ->
            parseStackupNonNegative(drafts[row.id]?.thickness.orEmpty()) ?: row.original.thickness
        }
    }

    val finishChoices = remember(finish) {
        if (finish.isEmpty() || finish in Stackup.FINISHES) {
            Stackup.FINISHES
        } else {
            listOf(finish) + Stackup.FINISHES
        }
    }

    val canApply = canEditStackup && !hasInvalidField && (changes.isNotEmpty() || finish != originalFinish)

    fun updateDraft(id: String, transform: StackupDraft.() -> StackupDraft) {
        val current = drafts[id] ?: return
        drafts = drafts + (id to current.transform())
    }

    Column(modifier = modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 8.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            TextButton(
                onClick = onBack,
                contentPadding = PaddingValues(horizontal = 8.dp, vertical = 8.dp),
            ) {
                Text(tr("Impedance"), maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Text(
                text = tr("Edit stackup"),
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f)
                    .padding(horizontal = 4.dp),
            )
            TextButton(
                onClick = { onApply(changes, if (finish != originalFinish) finish else null) },
                enabled = canApply,
                contentPadding = PaddingValues(horizontal = 8.dp, vertical = 8.dp),
            ) {
                Text(tr("Apply"), maxLines = 1, overflow = TextOverflow.Ellipsis)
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
            if (rows.isEmpty()) {
                StackupNote(tr("Open a board to edit its stackup."))
            } else {
                for (row in rows) {
                    val draft = drafts[row.id] ?: continue
                    if (row.sub == 0) {
                        StackupHeading("${row.name} · ${row.type}")
                    }
                    if (row.subCount > 1) {
                        StackupNote(tr("Sublayer %lld of %lld", row.sub + 1, row.subCount))
                    }

                    StackupNumberField(
                        label = tr("Thickness"),
                        value = draft.thickness,
                        onChange = { updateDraft(row.id) { copy(thickness = it) } },
                        unit = "mm",
                        isError = parseStackupNonNegative(draft.thickness) == null,
                    )

                    if (row.isCopper) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                        ) {
                            for (preset in COPPER_WEIGHT_PRESETS) {
                                OutlinedButton(
                                    onClick = {
                                        updateDraft(row.id) { copy(thickness = formatMillimetres(preset.mm)) }
                                    },
                                    contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp),
                                ) {
                                    Text(preset.label)
                                }
                            }
                        }
                    }

                    if (row.isDielectric || row.isMask) {
                        StackupMaterialRow(
                            value = draft.material,
                            materials = if (row.isMask) maskMaterials else dielectricMaterials,
                            onChange = { updateDraft(row.id) { copy(material = it) } },
                            onPick = { m ->
                                updateDraft(row.id) {
                                    copy(
                                        material = m.name,
                                        epsilonR = formatMillimetres(m.epsilonR),
                                        lossTangent = m.lossTangent?.let { formatMillimetres(it) } ?: lossTangent,
                                    )
                                }
                            },
                        )

                        StackupNumberField(
                            label = tr("Relative permittivity (εr)"),
                            value = draft.epsilonR,
                            onChange = { updateDraft(row.id) { copy(epsilonR = it) } },
                            isError = parseStackupNonNegative(draft.epsilonR) == null,
                        )

                        StackupNumberField(
                            label = tr("Loss tangent"),
                            value = draft.lossTangent,
                            onChange = { updateDraft(row.id) { copy(lossTangent = it) } },
                            unit = "tan δ",
                            isError = parseStackupNonNegative(draft.lossTangent) == null,
                        )
                    }
                }

                HorizontalDivider(modifier = Modifier.padding(top = 6.dp))

                StackupFinishPicker(
                    current = finish,
                    choices = finishChoices,
                    onPick = { finish = it },
                )

                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    Text(
                        text = tr("Total thickness"),
                        style = MaterialTheme.typography.bodyLarge,
                        modifier = Modifier.weight(1f),
                    )
                    Text(
                        text = String.format(Locale.US, "%.4f mm", total),
                        style = MaterialTheme.typography.bodyMedium.copy(fontFeatureSettings = "tnum"),
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }

                StackupNote(
                    tr(
                        "The board thickness follows the stack total, as in KiCad's stackup dialog. Only the stackup in the file changes; Undo takes the whole change back.",
                    ),
                )
                if (!stack.fromFile) {
                    StackupNote(tr("The file has no stackup yet: KiCad's default stack is written with your changes."))
                }
            }
        }
    }
}

@Composable
private fun StackupMaterialRow(
    value: String,
    materials: List<StackupMaterial>,
    onChange: (String) -> Unit,
    onPick: (StackupMaterial) -> Unit,
) {
    var expanded by remember { mutableStateOf(false) }

    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        OutlinedTextField(
            value = value,
            onValueChange = onChange,
            label = { Text(text = tr("Material"), maxLines = 1, overflow = TextOverflow.Ellipsis) },
            singleLine = true,
            keyboardOptions = KeyboardOptions(autoCorrectEnabled = false),
            modifier = Modifier.weight(1f),
        )
        Box {
            val libraryLabel = tr("Material library")
            NamedIconButton(name = libraryLabel, onClick = { expanded = true }) {
                Icon(
                    imageVector = NetloomIcons.RuleList,
                    contentDescription = libraryLabel,
                    modifier = Modifier.size(20.dp),
                )
            }
            DropdownMenu(
                expanded = expanded,
                onDismissRequest = { expanded = false },
                modifier = Modifier.heightIn(max = 360.dp),
            ) {
                for (m in materials) {
                    DropdownMenuItem(
                        text = { Text(formatMaterialLabel(m)) },
                        onClick = {
                            expanded = false
                            onPick(m)
                        },
                    )
                }
            }
        }
    }
}

@Composable
private fun StackupFinishPicker(
    current: String,
    choices: List<String>,
    onPick: (String) -> Unit,
) {
    var expanded by remember { mutableStateOf(false) }

    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = tr("Copper finish"),
            style = MaterialTheme.typography.bodyLarge,
            modifier = Modifier.weight(1f),
        )
        Box {
            TextButton(onClick = { expanded = true }) {
                Text(current, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Icon(NetloomIcons.ChevronDown, contentDescription = null, modifier = Modifier.size(18.dp))
            }
            DropdownMenu(
                expanded = expanded,
                onDismissRequest = { expanded = false },
                modifier = Modifier.heightIn(max = 360.dp),
            ) {
                for (choice in choices) {
                    DropdownMenuItem(
                        text = { Text(choice) },
                        onClick = {
                            expanded = false
                            onPick(choice)
                        },
                    )
                }
            }
        }
    }
}

@Composable
private fun StackupHeading(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        fontWeight = FontWeight.SemiBold,
        color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(top = 8.dp),
    )
}

@Composable
private fun StackupNote(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
}

@Composable
private fun StackupNumberField(
    label: String,
    value: String,
    onChange: (String) -> Unit,
    unit: String? = null,
    isError: Boolean = false,
) {
    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(text = label, maxLines = 1, overflow = TextOverflow.Ellipsis) },
        suffix = if (unit != null) ({ Text(unit) }) else null,
        singleLine = true,
        isError = isError,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
        modifier = Modifier.fillMaxWidth(),
    )
}

private fun formatMaterialLabel(m: StackupMaterial): String = buildString {
    append(m.name)
    append(" · εr ")
    append(formatMillimetres(m.epsilonR))
    val tan = m.lossTangent
    if (tan != null) {
        append(" · tan δ ")
        append(formatMillimetres(tan))
    }
    if (m.frequencyGHz > 0.0) {
        append(" @ ")
        append(formatMillimetres(m.frequencyGHz))
        append(" GHz")
    }
}

private fun parseStackupNonNegative(text: String): Double? =
    text.trim().replace(',', '.').toDoubleOrNull()?.takeIf { it.isFinite() && it >= 0.0 }
