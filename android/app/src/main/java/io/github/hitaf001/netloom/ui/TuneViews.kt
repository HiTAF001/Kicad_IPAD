// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.core.NetEntry
import io.github.hitaf001.netloom.core.TuneMode
import io.github.hitaf001.netloom.core.TuneOptions
import io.github.hitaf001.netloom.core.TuneSession
import io.github.hitaf001.netloom.formatMillimetres
import io.github.hitaf001.netloom.parseMillimetres
import io.github.hitaf001.netloom.tr
import java.util.Locale
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

private fun length(v: Double): String = String.format(Locale.ROOT, "%.3f mm", v)

@Composable
private fun difference(a: Double, b: Double): String = " · " + tr("Difference: %@", length(abs(a - b)))

/** The numbers of the length tuner, above the board like the drawing bars. */
@Composable
fun TuneBar(
    session: TuneSession,
    nets: List<NetEntry>,
    onChange: ((TuneOptions) -> TuneOptions) -> Unit,
    onMode: (TuneMode) -> Unit,
    netLength: (Int) -> Double?,
    onApply: () -> Unit,
    onRemove: () -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val options = session.options
    val plan = session.plan
    val focus = LocalFocusManager.current
    // the wanted length, or how much longer than the other track of the pair
    val wanted = if (plan.mode == TuneMode.SKEW) options.target - plan.partnerNow else options.target
    var text by rememberSaveable(session.item.type, session.item.index, session.boardGeneration, plan.mode) {
        mutableStateOf(formatMillimetres((wanted * 1000).roundToInt() / 1000.0))
    }
    var choosingNet by remember { mutableStateOf(false) }

    Surface(
        modifier = modifier
            .padding(horizontal = 8.dp)
            .widthIn(max = 420.dp),
        shape = RoundedCornerShape(20.dp),
        color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.94f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.45f)),
        shadowElevation = 4.dp,
    ) {
        Column(
            modifier = Modifier.padding(start = 14.dp, end = 8.dp, top = 6.dp, bottom = 8.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Icon(
                    imageVector = NetloomIcons.Meander,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(20.dp),
                )
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = if (plan.mode == TuneMode.PAIR) "${session.netName} + ${session.partnerName}" else session.netName,
                        style = MaterialTheme.typography.bodyMedium,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        text = tr("Length now: %@", length(plan.shownNow)) +
                            if (plan.partner > 0) difference(plan.lengthNow, plan.partnerNow) else "",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                BarIcon(tr("Close"), NetloomIcons.Close, onClose)
            }

            if (plan.partner > 0) {
                val modes = listOf(
                    TuneMode.SINGLE to tr("One track"),
                    TuneMode.SKEW to tr("Equal lengths"),
                    TuneMode.PAIR to tr("Both tracks"),
                )
                SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
                    modes.forEachIndexed { i, (mode, title) ->
                        SegmentedButton(
                            selected = mode == plan.mode,
                            onClick = {
                                focus.clearFocus()
                                onMode(mode)
                            },
                            enabled = !plan.hasPattern, // a pattern stays what it is
                            shape = SegmentedButtonDefaults.itemShape(i, modes.size),
                            icon = {},
                        ) {
                            Text(
                                text = title,
                                style = MaterialTheme.typography.labelSmall,
                                textAlign = TextAlign.Center,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                }
            }

            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                OutlinedTextField(
                    value = text,
                    onValueChange = { value ->
                        text = value
                        if (plan.mode == TuneMode.SKEW) {
                            value.replace(',', '.').toDoubleOrNull()?.takeIf { it.isFinite() }
                                ?.let { v -> onChange { it.copy(target = plan.partnerNow + v) } }
                        } else {
                            parseMillimetres(value)?.let { v -> onChange { it.copy(target = v) } }
                        }
                    },
                    label = { Text(if (plan.mode == TuneMode.SKEW) tr("Difference") else tr("Target")) },
                    suffix = { Text("mm") },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal, imeAction = ImeAction.Done),
                    keyboardActions = KeyboardActions(onDone = { focus.clearFocus() }),
                    modifier = Modifier.weight(1f),
                )
                if (plan.mode != TuneMode.SKEW) {
                    BarIcon(tr("Same length as…"), NetloomIcons.Equal, { choosingNet = true })
                }
                SideMenu(options.side) { side -> onChange { it.copy(side = side) } }
            }

            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Stepper(tr("Height"), options.maxAmplitude, 0.1, Modifier.weight(1f)) { v ->
                    onChange { it.copy(maxAmplitude = v, minAmplitude = min(it.minAmplitude, v)) }
                }
                Stepper(tr("Spacing"), options.spacing, 0.05, Modifier.weight(1f)) { v ->
                    onChange { it.copy(spacing = v) }
                }
            }

            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(
                    text = when {
                        plan.message.isNotEmpty() -> plan.message
                        plan.ok -> tr("New length: %@", length(plan.shownNew)) +
                            if (plan.partner > 0) difference(plan.lengthNew, plan.partnerNew) else ""
                        else -> tr("Enter the wanted length of the net")
                    },
                    style = MaterialTheme.typography.bodySmall,
                    color = when {
                        plan.message.isNotEmpty() && !plan.ok -> MaterialTheme.colorScheme.error
                        plan.message.isNotEmpty() -> MaterialTheme.colorScheme.tertiary
                        plan.ok -> MaterialTheme.colorScheme.primary
                        else -> MaterialTheme.colorScheme.onSurfaceVariant
                    },
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                if (plan.hasPattern) {
                    BarIcon(tr("Remove meanders"), NetloomIcons.Delete, onRemove)
                }
                Button(
                    onClick = {
                        focus.clearFocus()
                        onApply()
                    },
                    enabled = plan.ok,
                ) {
                    Text(tr("Apply"))
                }
            }
        }
    }

    if (choosingNet) {
        ZoneNetPickerDialog(
            nets = nets,
            selectedNet = -1,
            allowsNoNet = false,
            onSelect = { net ->
                choosingNet = false
                netLength(net)?.let { v ->
                    text = formatMillimetres((v * 1000).roundToInt() / 1000.0)
                    onChange { it.copy(target = v) }
                }
            },
            onDismiss = { choosingNet = false },
        )
    }
}

@Composable
private fun BarIcon(name: String, icon: ImageVector, onClick: () -> Unit) {
    NamedIconButton(name = name, onClick = onClick, modifier = Modifier.size(44.dp)) {
        Icon(imageVector = icon, contentDescription = name, modifier = Modifier.size(20.dp))
    }
}

@Composable
private fun SideMenu(side: Int, onSelect: (Int) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box {
        BarIcon(
            tr("Side"),
            when {
                side > 0 -> NetloomIcons.SideRight
                side < 0 -> NetloomIcons.SideLeft
                else -> NetloomIcons.SideBoth
            },
            { open = true },
        )
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            for ((value, title) in listOf(0 to tr("Both sides"), 1 to tr("Right"), -1 to tr("Left"))) {
                DropdownMenuItem(
                    text = { Text(title, fontWeight = if (value == side) FontWeight.SemiBold else FontWeight.Normal) },
                    onClick = {
                        open = false
                        onSelect(value)
                    },
                )
            }
        }
    }
}

@Composable
private fun Stepper(title: String, value: Double, step: Double, modifier: Modifier, onChange: (Double) -> Unit) {
    Row(modifier = modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Column(modifier = Modifier.weight(1f)) {
            Text(
                text = title,
                style = MaterialTheme.typography.labelSmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            Text(text = "${formatMillimetres(value)} mm", style = MaterialTheme.typography.bodySmall, maxLines = 1)
        }
        TextButton(
            onClick = { onChange(max(step, ((value - step) / step).roundToInt() * step)) },
            modifier = Modifier.size(44.dp),
            contentPadding = PaddingValues(0.dp),
        ) { Text("−", style = MaterialTheme.typography.titleMedium) }
        TextButton(
            onClick = { onChange(((value + step) / step).roundToInt() * step) },
            modifier = Modifier.size(44.dp),
            contentPadding = PaddingValues(0.dp),
        ) { Text("+", style = MaterialTheme.typography.titleMedium) }
    }
}
