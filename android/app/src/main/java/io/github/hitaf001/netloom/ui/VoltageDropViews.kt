// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import io.github.hitaf001.netloom.core.FlowLoad
import io.github.hitaf001.netloom.core.FlowModel
import io.github.hitaf001.netloom.core.FlowResult
import io.github.hitaf001.netloom.core.FlowShown
import io.github.hitaf001.netloom.core.NativeCore
import io.github.hitaf001.netloom.tr
import java.util.Locale

private fun number(format: String, value: Double): String = String.format(Locale.ROOT, format, value)

private fun volts(v: Double): String = if (v < 1) number("%.2f mV", v * 1000) else number("%.3f V", v)

private fun ohms(r: Double): String = if (r < 1) number("%.2f mΩ", r * 1000) else number("%.3f Ω", r)

private fun watts(p: Double): String = if (p < 1) number("%.2f mW", p * 1000) else number("%.3f W", p)

/** Three digits that count, without an exponent. */
private fun threeDigits(v: Double): String = when {
    v >= 100 -> number("%.0f", v)
    v >= 10 -> number("%.1f", v)
    else -> number("%.2f", v)
}

private fun density(j: Double): String = "${threeDigits(j)} A/mm²"

/** Where the current comes from and goes to; matches `FlowSheet` in `App/VoltageDropViews.swift`. */
@Composable
fun VoltageDropDialog(model: FlowModel, isWide: Boolean, demo: String?, onDismiss: () -> Unit) {
    var choosingNet by remember { mutableStateOf(false) }
    var addingSource by remember { mutableStateOf(false) }
    var addingLoad by remember { mutableStateOf(false) }

    fun close() {
        if (model.running) model.clear()
        onDismiss()
    }

    LaunchedEffect(Unit) {
        if (demo != null && model.sources.isEmpty()) {
            model.chooseExample()
            if (demo == "map") model.calculate(onDismiss)
        }
    }

    Dialog(
        onDismissRequest = ::close,
        properties = DialogProperties(usePlatformDefaultWidth = false, dismissOnClickOutside = false),
    ) {
        ShrinkForKeyboard()

        Surface(
            modifier = if (isWide) {
                Modifier.widthIn(max = 640.dp).fillMaxWidth(0.9f).fillMaxHeight(0.92f)
            } else {
                Modifier.fillMaxSize()
            },
            shape = RoundedCornerShape(if (isWide) 24.dp else 0.dp),
            color = MaterialTheme.colorScheme.surface,
        ) {
            Column(modifier = Modifier.imePadding()) {
                Row(
                    modifier = Modifier.fillMaxWidth().padding(start = 16.dp, end = 8.dp, top = 4.dp, bottom = 4.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = tr("Voltage drop"),
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier.weight(1f),
                    )
                    TextButton(onClick = ::close) { Text(tr("Close")) }
                    TextButton(onClick = { model.calculate(onDismiss) }, enabled = model.canCalculate) {
                        Text(text = tr("Calculate"), fontWeight = FontWeight.SemiBold)
                    }
                }
                HorizontalDivider()
                if (model.running) LinearProgressIndicator(modifier = Modifier.fillMaxWidth())

                Column(
                    modifier = Modifier.weight(1f).verticalScroll(rememberScrollState()).padding(16.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    if (model.nets.isEmpty()) {
                        Text(tr("No net on this board has copper between two pads."))
                    } else {
                        ValueRow(tr("Net"), model.netName, Modifier.clickable { choosingNet = true })
                        Sources(model) { addingSource = true }
                        Loads(model) { addingLoad = true }
                        Conditions(model)
                        model.result?.let { Result(it, onDismiss) }
                    }
                }
            }
        }
    }

    if (choosingNet) {
        ZoneNetPickerDialog(
            nets = model.nets,
            selectedNet = model.net,
            onSelect = {
                model.choose(it)
                choosingNet = false
            },
            onDismiss = { choosingNet = false },
            allowsNoNet = false,
        )
    }
    if (addingSource) {
        PinPicker(model.freePins, { model.sources += it }) { addingSource = false }
    }
    if (addingLoad) {
        PinPicker(model.freePins, { model.loads += FlowLoad(it, "1") }) { addingLoad = false }
    }
}

@Composable
private fun Heading(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.titleSmall,
        color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(top = 8.dp),
    )
}

@Composable
private fun Sources(model: FlowModel, onAdd: () -> Unit) {
    Heading(tr("Current comes from"))
    for (name in model.sources) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(text = name, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
            RemoveButton { model.sources -= name }
        }
    }
    AddButton(model.freePins.isNotEmpty(), onAdd)
}

@Composable
private fun Loads(model: FlowModel, onAdd: () -> Unit) {
    Heading(tr("Current goes to"))
    for (load in model.loads) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(text = load.name, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
            OutlinedTextField(
                value = load.text,
                onValueChange = { text -> model.loads = model.loads.map { if (it.name == load.name) it.copy(text = text) else it } },
                suffix = { Text("A") },
                singleLine = true,
                isError = load.amps == null,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                modifier = Modifier.width(130.dp),
            )
            RemoveButton { model.loads = model.loads.filter { it.name != load.name } }
        }
    }
    AddButton(model.freePins.isNotEmpty(), onAdd)
}

@Composable
private fun AddButton(enabled: Boolean, onClick: () -> Unit) {
    TextButton(onClick = onClick, enabled = enabled) {
        Icon(NetloomIcons.Plus, contentDescription = null, modifier = Modifier.size(20.dp))
        Text(text = tr("Add pad"), modifier = Modifier.padding(start = 8.dp))
    }
}

@Composable
private fun RemoveButton(onClick: () -> Unit) {
    val name = tr("Delete")
    NamedIconButton(name = name, onClick = onClick) {
        Icon(NetloomIcons.Delete, contentDescription = name, modifier = Modifier.size(20.dp))
    }
}

@Composable
private fun Conditions(model: FlowModel) {
    OutlinedTextField(
        value = model.celsius,
        onValueChange = { model.celsius = it },
        label = { Text(text = tr("Temperature of the copper"), maxLines = 1, overflow = TextOverflow.Ellipsis) },
        suffix = { Text("°C") },
        singleLine = true,
        isError = model.temperature == null,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
        modifier = Modifier.fillMaxWidth().padding(top = 8.dp),
    )
    if (model.error.isNotEmpty()) {
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(NetloomIcons.Warning, contentDescription = null, tint = NetloomWarningOrange)
            Text(text = model.error, color = NetloomWarningOrange, style = MaterialTheme.typography.bodyMedium)
        }
    }
    Text(
        text = tr("Direct current in the copper of this one net, with its layers and plated holes. The way back through another net, and parts in between such as fuses or coils, are not in it."),
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
}

@Composable
private fun Result(result: FlowResult, onShow: () -> Unit) {
    Heading(tr("Result"))
    for (pin in result.pins) {
        if (pin.connected) {
            ValueRow(pin.name, "${volts(pin.drop)} · ${ohms(pin.drop / maxOf(pin.amps, 1e-12))}")
        } else {
            ValueRow(pin.name, tr("Not connected"), color = NetloomWarningOrange)
        }
    }
    ValueRow(tr("Power lost in the copper"), watts(result.watts))
    ValueRow(tr("Largest current density, without sharp corners"), density(result.usualDensity))
    if (result.holes > 0) {
        ValueRow(tr("Largest current through one plated hole"), "${threeDigits(result.holeAmps)} A")
    }
    TextButton(onClick = onShow) { Text(tr("Show on the board")) }
}

@Composable
private fun ValueRow(
    label: String,
    value: String,
    modifier: Modifier = Modifier,
    color: Color = MaterialTheme.colorScheme.onSurfaceVariant,
) {
    Row(
        modifier = modifier.fillMaxWidth().heightIn(min = 36.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(text = label, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
        Text(text = value, style = MaterialTheme.typography.bodyLarge, color = color)
    }
}

@Composable
private fun PinPicker(pins: List<String>, onPick: (String) -> Unit, onDismiss: () -> Unit) {
    var query by remember { mutableStateOf("") }
    val found = remember(pins, query) { pins.filter { it.contains(query.trim(), ignoreCase = true) } }

    Dialog(onDismissRequest = onDismiss) {
        Surface(
            modifier = Modifier.fillMaxWidth().fillMaxHeight(0.75f),
            shape = RoundedCornerShape(20.dp),
            color = MaterialTheme.colorScheme.surface,
        ) {
            Column {
                Row(
                    modifier = Modifier.fillMaxWidth().padding(start = 16.dp, end = 4.dp, top = 6.dp, bottom = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = tr("Add pad"),
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier.weight(1f),
                    )
                    val close = tr("Close")
                    NamedIconButton(name = close, onClick = onDismiss) {
                        Icon(NetloomIcons.Close, contentDescription = close)
                    }
                }
                OutlinedTextField(
                    value = query,
                    onValueChange = { query = it },
                    placeholder = { Text("U1, J2.1…") },
                    leadingIcon = { Icon(NetloomIcons.Search, contentDescription = null, modifier = Modifier.size(20.dp)) },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.None, autoCorrectEnabled = false),
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp),
                )
                HorizontalDivider()
                LazyColumn(modifier = Modifier.weight(1f).fillMaxWidth()) {
                    items(found, key = { it }) { name ->
                        Text(
                            text = name,
                            style = MaterialTheme.typography.bodyLarge,
                            modifier = Modifier
                                .fillMaxWidth()
                                .clickable {
                                    onPick(name)
                                    onDismiss()
                                }
                                .padding(horizontal = 16.dp, vertical = 14.dp),
                        )
                    }
                }
            }
        }
    }
}

/** What the colours on the board mean, above it like the drawing bars. */
@Composable
fun VoltageDropBar(model: FlowModel, result: FlowResult, onValues: () -> Unit, modifier: Modifier = Modifier) {
    val worst = result.pins.filter { it.connected }.maxByOrNull { it.drop }
    val colors = remember {
        val rgb = NativeCore.flowColors()
        List(rgb.size / 3) { Color(rgb[3 * it], rgb[3 * it + 1], rgb[3 * it + 2]) }
    }

    Surface(
        modifier = modifier.padding(horizontal = 8.dp).widthIn(max = 420.dp),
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
                    imageVector = NetloomIcons.Bolt,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(20.dp),
                )
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = model.netName,
                        style = MaterialTheme.typography.bodyMedium,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        text = tr("Largest drop: %@", worst?.let { "${volts(it.drop)} (${it.name})" }.orEmpty()),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                BarButton(tr("Change values"), NetloomIcons.Edit, onValues)
                BarButton(tr("Close"), NetloomIcons.Close, model::clear)
            }

            SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth().padding(end = 6.dp)) {
                FlowShown.entries.forEachIndexed { i, kind ->
                    SegmentedButton(
                        selected = model.shown == kind,
                        onClick = { model.show(kind) },
                        shape = SegmentedButtonDefaults.itemShape(index = i, count = FlowShown.entries.size),
                        icon = {},
                    ) {
                        Text(
                            text = if (kind == FlowShown.DROP) tr("Voltage drop") else tr("Current density"),
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }

            Row(
                modifier = Modifier.padding(end = 6.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Text(text = "0", style = MaterialTheme.typography.bodySmall)
                Box(
                    modifier = Modifier
                        .weight(1f)
                        .height(10.dp)
                        .background(Brush.horizontalGradient(colors), RoundedCornerShape(5.dp)),
                )
                Text(
                    text = if (model.shown == FlowShown.DROP) volts(result.maxDrop) else "≥ ${density(result.usualDensity)}",
                    style = MaterialTheme.typography.bodySmall,
                )
                if (result.layers.size > 1) LayerMenu(model, result)
            }
        }
    }
}

@Composable
private fun BarButton(name: String, icon: androidx.compose.ui.graphics.vector.ImageVector, onClick: () -> Unit) {
    NamedIconButton(name = name, onClick = onClick, modifier = Modifier.size(44.dp)) {
        Icon(imageVector = icon, contentDescription = name, modifier = Modifier.size(20.dp))
    }
}

@Composable
private fun LayerMenu(model: FlowModel, result: FlowResult) {
    var open by remember { mutableStateOf(false) }
    Box {
        TextButton(onClick = { open = true }) {
            Text(text = result.layers.getOrNull(model.layer)?.name.orEmpty(), maxLines = 1)
            Icon(NetloomIcons.ChevronDown, contentDescription = tr("Layer"), modifier = Modifier.size(18.dp))
        }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            result.layers.forEachIndexed { index, layer ->
                DropdownMenuItem(
                    text = { Text(layer.name) },
                    onClick = {
                        open = false
                        model.show(index)
                    },
                )
            }
        }
    }
}
