// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Checkbox
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.ZoneSheetMode
import io.github.hitaf001.netloom.core.NetEntry
import io.github.hitaf001.netloom.core.PointD
import io.github.hitaf001.netloom.core.ZoneIslandRemoval
import io.github.hitaf001.netloom.core.ZonePadConnection
import io.github.hitaf001.netloom.core.ZoneSettings
import io.github.hitaf001.netloom.core.ZoneSmoothing
import io.github.hitaf001.netloom.formatMillimetres
import io.github.hitaf001.netloom.parseMillimetres
import io.github.hitaf001.netloom.tr
import java.util.Locale

private const val NET_PICKER_LIMIT = 400

private fun parseNonNegative(text: String): Double? {
    val normalized = text.trim().replace(',', '.')
    val v = normalized.toDoubleOrNull() ?: return null
    return if (v.isFinite() && v >= 0.0) v else null
}

private fun parseFiniteDouble(text: String): Double? {
    val normalized = text.trim().replace(',', '.')
    val v = normalized.toDoubleOrNull() ?: return null
    return if (v.isFinite()) v else null
}

private fun parsePriority(text: String): Int? {
    val v = text.trim().toIntOrNull() ?: return null
    return if (v in 0..1000) v else null
}

/**
 * Floating bar below [EditBar] while drawing a copper zone outline: corner count, undo last
 * corner, Cancel and Done (enabled once at least 3 corners are placed).
 */
@Composable
fun ZoneDrawBar(
    cornerCount: Int,
    onUndoCorner: () -> Unit,
    onCancel: () -> Unit,
    onDone: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val statusText = when {
        cornerCount == 0 -> tr("Tap corners of the zone")
        cornerCount < 3 -> tr("%lld corners (at least 3)", cornerCount)
        else -> tr("%lld corners", cornerCount)
    }

    Surface(
        modifier = modifier.padding(horizontal = 8.dp),
        shape = RoundedCornerShape(24.dp),
        color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.88f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.45f)),
        shadowElevation = 4.dp,
    ) {
        Row(
            modifier = Modifier.padding(start = 12.dp, end = 6.dp, top = 2.dp, bottom = 2.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            Icon(
                imageVector = NetloomIcons.Zone,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(18.dp),
            )
            Text(
                text = statusText,
                style = MaterialTheme.typography.bodyMedium,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f, fill = false)
                    .padding(horizontal = 4.dp),
            )
            val undoLabel = tr("Undo")
            NamedIconButton(
                name = undoLabel,
                onClick = onUndoCorner,
                enabled = cornerCount > 0,
                modifier = Modifier.size(36.dp),
            ) {
                Icon(
                    imageVector = NetloomIcons.Undo,
                    contentDescription = undoLabel,
                    modifier = Modifier.size(18.dp),
                )
            }
            TextButton(
                onClick = onCancel,
                contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
            ) {
                Text(tr("Cancel"))
            }
            TextButton(
                onClick = onDone,
                enabled = cornerCount >= 3,
                contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
            ) {
                Text(
                    text = tr("Done"),
                    fontWeight = FontWeight.SemiBold,
                )
            }
        }
    }
}

/** Floating progress card shown over the board while copper zones are filling. */
@Composable
fun ZoneFillProgressBar(
    progress: Float,
    onCancel: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Surface(
        modifier = modifier
            .padding(horizontal = 12.dp)
            .widthIn(min = 240.dp, max = 380.dp),
        shape = RoundedCornerShape(16.dp),
        color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.88f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.45f)),
        shadowElevation = 6.dp,
    ) {
        ZoneFillInlineProgress(
            progress = progress,
            onCancel = onCancel,
            modifier = Modifier.padding(horizontal = 14.dp, vertical = 10.dp),
        )
    }
}

/** Compact progress bar with percentage and Cancel button, shared by the floating card and FabPanel. */
@Composable
fun ZoneFillInlineProgress(
    progress: Float,
    onCancel: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val pct = (progress.coerceIn(0f, 1f) * 100f).toInt()
    Column(
        modifier = modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text(
                text = tr("Filling zones…"),
                style = MaterialTheme.typography.bodyMedium,
                fontWeight = FontWeight.Medium,
                modifier = Modifier.weight(1f),
            )
            if (pct > 0) {
                Text(
                    text = "$pct%",
                    style = MaterialTheme.typography.labelMedium.copy(fontFeatureSettings = "tnum"),
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            TextButton(
                onClick = onCancel,
                contentPadding = PaddingValues(horizontal = 8.dp, vertical = 2.dp),
            ) {
                Text(tr("Cancel"))
            }
        }
        LinearProgressIndicator(
            progress = { progress.coerceIn(0f, 1f) },
            modifier = Modifier.fillMaxWidth(),
        )
    }
}

/**
 * Zone properties sheet used both after drawing a new zone outline ("Add") and when editing a
 * selected copper zone ("Apply").
 */
@Composable
fun ZonePropertiesPanel(
    state: BoardUiState,
    mode: ZoneSheetMode,
    onAdd: (List<PointD>, ZoneSettings) -> Unit,
    onSave: (Int, ZoneSettings, ZoneSettings) -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val board = state.board ?: return
    val initial = when (mode) {
        is ZoneSheetMode.Add -> mode.initial
        is ZoneSheetMode.Edit -> mode.original
    }
    val modeKey = when (mode) {
        is ZoneSheetMode.Add -> "add_${mode.outline.size}_${mode.outline.firstOrNull()}"
        is ZoneSheetMode.Edit -> "edit_${mode.zoneIndex}_${state.boardGeneration}"
    }

    var net by rememberSaveable(modeKey) { mutableIntStateOf(initial.net) }
    var selectedLayers by rememberSaveable(modeKey) { mutableStateOf(initial.layers.toIntArray()) }
    var name by rememberSaveable(modeKey) { mutableStateOf(initial.name) }
    var priorityText by rememberSaveable(modeKey) { mutableStateOf(initial.priority.toString()) }
    var clearanceText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.clearance)) }
    var minWidthText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.minThickness)) }
    var padConnectionRaw by rememberSaveable(modeKey) { mutableIntStateOf(initial.padConnection.raw) }
    var thermalGapText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.thermalGap)) }
    var spokeWidthText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.thermalWidth)) }
    var islandsRaw by rememberSaveable(modeKey) { mutableIntStateOf(initial.islands.raw) }
    var islandAreaText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.islandAreaMin)) }
    var hatch by rememberSaveable(modeKey) { mutableStateOf(initial.hatch) }
    var hatchWidthText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.hatchThickness)) }
    var hatchGapText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.hatchGap)) }
    var hatchAngleText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.hatchAngle)) }
    var smoothingRaw by rememberSaveable(modeKey) { mutableIntStateOf(initial.smoothing.raw) }
    var smoothingRadiusText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.smoothingRadius)) }

    var showNetPicker by remember { mutableStateOf(false) }

    val padConnection = ZonePadConnection.fromRaw(padConnectionRaw)
    val islands = ZoneIslandRemoval.fromRaw(islandsRaw)
    val smoothing = ZoneSmoothing.fromRaw(smoothingRaw)
    val showThermalFields = padConnection == ZonePadConnection.THERMAL || padConnection == ZonePadConnection.THT_THERMAL

    val copperSlots = board.copperSlots
    val selectedLayerSet = selectedLayers.toSet()

    // Validate all inputs against the core's validateZoneSettings rules.
    val parsedPriority = parsePriority(priorityText)
    val parsedClearance = parseMillimetres(clearanceText)?.takeIf { it <= 100.0 }
    val parsedMinWidth = parseMillimetres(minWidthText)?.takeIf { it <= 100.0 }
    val parsedThermalGap = if (showThermalFields) {
        parseMillimetres(thermalGapText)?.takeIf { it <= 100.0 }
    } else {
        initial.thermalGap.takeIf { it > 0.0 && it <= 100.0 } ?: 0.5
    }
    val parsedSpokeWidth = if (showThermalFields) {
        parseMillimetres(spokeWidthText)?.takeIf { it <= 100.0 }
    } else {
        initial.thermalWidth.takeIf { it > 0.0 && it <= 100.0 } ?: 0.5
    }
    val parsedIslandArea = if (islands == ZoneIslandRemoval.BELOW_AREA) {
        parseNonNegative(islandAreaText)
    } else {
        initial.islandAreaMin.takeIf { it.isFinite() && it >= 0.0 } ?: 10.0
    }
    val parsedHatchWidth = if (hatch) {
        parseMillimetres(hatchWidthText)?.takeIf { it <= 100.0 }
    } else {
        initial.hatchThickness.takeIf { it > 0.0 && it <= 100.0 } ?: 1.0
    }
    val parsedHatchGap = if (hatch) {
        parseMillimetres(hatchGapText)?.takeIf { it <= 100.0 }
    } else {
        initial.hatchGap.takeIf { it > 0.0 && it <= 100.0 } ?: 1.5
    }
    val parsedHatchAngle = if (hatch) {
        parseFiniteDouble(hatchAngleText)
    } else {
        initial.hatchAngle.takeIf { it.isFinite() } ?: 45.0
    }
    val parsedSmoothingRadius = if (smoothing != ZoneSmoothing.NONE) {
        parseNonNegative(smoothingRadiusText)?.takeIf { it <= 100.0 }
    } else {
        initial.smoothingRadius.takeIf { it.isFinite() && it >= 0.0 && it <= 100.0 } ?: 0.0
    }

    val orderedLayers = remember(selectedLayerSet, copperSlots, initial.layers) {
        if (selectedLayerSet == initial.layers.toSet()) {
            initial.layers
        } else {
            copperSlots.map { it.boardLayer }.filter { it in selectedLayerSet }
        }
    }

    val valid = orderedLayers.isNotEmpty() &&
        parsedPriority != null &&
        parsedClearance != null &&
        parsedMinWidth != null &&
        parsedThermalGap != null &&
        parsedSpokeWidth != null &&
        parsedIslandArea != null &&
        parsedHatchWidth != null &&
        parsedHatchGap != null &&
        parsedHatchAngle != null &&
        parsedSmoothingRadius != null

    val netName = if (net <= 0) {
        tr("No net")
    } else {
        board.nets.firstOrNull { it.id == net }?.name ?: tr("No net")
    }

    Column(modifier = modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 8.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            TextButton(onClick = onDismiss) {
                Text(tr("Cancel"))
            }
            Text(
                text = tr("Zone properties"),
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f)
                    .padding(horizontal = 8.dp),
            )
            TextButton(
                enabled = valid && state.canEdit,
                onClick = {
                    if (!valid) return@TextButton
                    val built = ZoneSettings(
                        net = net,
                        layers = orderedLayers,
                        name = name.trim(),
                        priority = parsedPriority!!,
                        clearance = parsedClearance!!,
                        minThickness = parsedMinWidth!!,
                        padConnection = padConnection,
                        thermalGap = parsedThermalGap!!,
                        thermalWidth = parsedSpokeWidth!!,
                        islands = islands,
                        islandAreaMin = parsedIslandArea!!,
                        hatch = hatch,
                        hatchThickness = parsedHatchWidth!!,
                        hatchGap = parsedHatchGap!!,
                        hatchAngle = parsedHatchAngle!!,
                        smoothing = smoothing,
                        smoothingRadius = parsedSmoothingRadius!!,
                    )
                    when (mode) {
                        is ZoneSheetMode.Add -> onAdd(mode.outline, built)
                        is ZoneSheetMode.Edit -> onSave(mode.zoneIndex, mode.original, built)
                    }
                },
            ) {
                Text(if (mode is ZoneSheetMode.Add) tr("Add") else tr("Apply"))
            }
        }
        HorizontalDivider()

        Column(
            modifier = Modifier
                .fillMaxWidth()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 16.dp, vertical = 12.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            // Net picker row
            Surface(
                modifier = Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(10.dp))
                    .clickable { showNetPicker = true },
                shape = RoundedCornerShape(10.dp),
                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant),
                color = MaterialTheme.colorScheme.surfaceContainerLowest,
            ) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(min = 48.dp)
                        .padding(horizontal = 12.dp, vertical = 10.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = tr("Net"),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    Spacer(modifier = Modifier.width(12.dp))
                    Text(
                        text = netName,
                        style = MaterialTheme.typography.bodyLarge,
                        fontWeight = FontWeight.Medium,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f),
                    )
                    Icon(
                        imageVector = NetloomIcons.ChevronRight,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.size(18.dp),
                    )
                }
            }

            // Copper layers (checkboxes)
            Text(
                text = tr("Copper layers"),
                style = MaterialTheme.typography.labelLarge,
                color = MaterialTheme.colorScheme.primary,
                fontWeight = FontWeight.SemiBold,
            )
            Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                for (slot in copperSlots) {
                    val layerId = slot.boardLayer
                    val checked = layerId in selectedLayerSet
                    val toggle = {
                        selectedLayers = if (checked) {
                            selectedLayers.filterNot { it == layerId }.toIntArray()
                        } else {
                            selectedLayers + layerId
                        }
                    }
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .clip(RoundedCornerShape(8.dp))
                            .clickable(onClick = toggle)
                            .padding(vertical = 2.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        Checkbox(
                            checked = checked,
                            onCheckedChange = { toggle() },
                        )
                        Box(
                            modifier = Modifier
                                .size(12.dp)
                                .clip(CircleShape)
                                .background(Color(slot.colorArgb).copy(alpha = 1f)),
                        )
                        Text(
                            text = slot.title,
                            style = MaterialTheme.typography.bodyMedium,
                            modifier = Modifier.weight(1f),
                        )
                    }
                }
                if (orderedLayers.isEmpty()) {
                    Text(
                        text = tr("Select at least one copper layer."),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.error,
                    )
                }
            }

            HorizontalDivider()

            // Name and priority
            OutlinedTextField(
                value = name,
                onValueChange = { name = it },
                label = { Text(tr("Name")) },
                singleLine = true,
                keyboardOptions = KeyboardOptions(autoCorrectEnabled = false),
                modifier = Modifier.fillMaxWidth(),
            )

            OutlinedTextField(
                value = priorityText,
                onValueChange = { priorityText = it },
                label = { Text(tr("Priority")) },
                singleLine = true,
                isError = parsedPriority == null,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                modifier = Modifier.fillMaxWidth(),
            )

            ZoneNumberField(
                label = tr("Clearance"),
                suffix = "mm",
                value = clearanceText,
                isError = parsedClearance == null,
                onValueChange = { clearanceText = it },
            )

            ZoneNumberField(
                label = tr("Minimum width"),
                suffix = "mm",
                value = minWidthText,
                isError = parsedMinWidth == null,
                onValueChange = { minWidthText = it },
            )

            HorizontalDivider()

            // Pad connection
            ZoneDropdownRow(
                label = tr("Pad connection"),
                currentLabel = padConnectionLabel(padConnection),
                options = listOf(
                    ZonePadConnection.THERMAL to padConnectionLabel(ZonePadConnection.THERMAL),
                    ZonePadConnection.SOLID to padConnectionLabel(ZonePadConnection.SOLID),
                    ZonePadConnection.NONE to padConnectionLabel(ZonePadConnection.NONE),
                    ZonePadConnection.THT_THERMAL to padConnectionLabel(ZonePadConnection.THT_THERMAL),
                ),
                selected = padConnection,
                onSelect = { padConnectionRaw = it.raw },
            )

            if (showThermalFields) {
                ZoneNumberField(
                    label = tr("Thermal gap"),
                    suffix = "mm",
                    value = thermalGapText,
                    isError = parsedThermalGap == null,
                    onValueChange = { thermalGapText = it },
                )

                ZoneNumberField(
                    label = tr("Spoke width"),
                    suffix = "mm",
                    value = spokeWidthText,
                    isError = parsedSpokeWidth == null,
                    onValueChange = { spokeWidthText = it },
                )
            }

            HorizontalDivider()

            // Island removal
            ZoneDropdownRow(
                label = tr("Island removal"),
                currentLabel = islandRemovalLabel(islands),
                options = listOf(
                    ZoneIslandRemoval.ALWAYS to islandRemovalLabel(ZoneIslandRemoval.ALWAYS),
                    ZoneIslandRemoval.NEVER to islandRemovalLabel(ZoneIslandRemoval.NEVER),
                    ZoneIslandRemoval.BELOW_AREA to islandRemovalLabel(ZoneIslandRemoval.BELOW_AREA),
                ),
                selected = islands,
                onSelect = { islandsRaw = it.raw },
            )

            if (islands == ZoneIslandRemoval.BELOW_AREA) {
                ZoneNumberField(
                    label = tr("Minimum island area"),
                    suffix = "mm²",
                    value = islandAreaText,
                    isError = parsedIslandArea == null,
                    onValueChange = { islandAreaText = it },
                )
            }

            HorizontalDivider()

            // Hatched fill
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 44.dp)
                    .clickable { hatch = !hatch },
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    text = tr("Hatched"),
                    style = MaterialTheme.typography.bodyLarge,
                    modifier = Modifier.weight(1f),
                )
                Switch(
                    checked = hatch,
                    onCheckedChange = { hatch = it },
                )
            }

            if (hatch) {
                ZoneNumberField(
                    label = tr("Hatch line width"),
                    suffix = "mm",
                    value = hatchWidthText,
                    isError = parsedHatchWidth == null,
                    onValueChange = { hatchWidthText = it },
                )

                ZoneNumberField(
                    label = tr("Hatch gap"),
                    suffix = "mm",
                    value = hatchGapText,
                    isError = parsedHatchGap == null,
                    onValueChange = { hatchGapText = it },
                )

                ZoneNumberField(
                    label = tr("Hatch angle"),
                    suffix = "°",
                    value = hatchAngleText,
                    isError = parsedHatchAngle == null,
                    onValueChange = { hatchAngleText = it },
                )
            }

            HorizontalDivider()

            // Corner smoothing
            ZoneDropdownRow(
                label = tr("Corner smoothing"),
                currentLabel = smoothingLabel(smoothing),
                options = listOf(
                    ZoneSmoothing.NONE to smoothingLabel(ZoneSmoothing.NONE),
                    ZoneSmoothing.CHAMFER to smoothingLabel(ZoneSmoothing.CHAMFER),
                    ZoneSmoothing.FILLET to smoothingLabel(ZoneSmoothing.FILLET),
                ),
                selected = smoothing,
                onSelect = { smoothingRaw = it.raw },
            )

            if (smoothing != ZoneSmoothing.NONE) {
                ZoneNumberField(
                    label = tr("Corner radius"),
                    suffix = "mm",
                    value = smoothingRadiusText,
                    isError = parsedSmoothingRadius == null,
                    onValueChange = { smoothingRadiusText = it },
                )
            }
        }
    }

    if (showNetPicker) {
        ZoneNetPickerDialog(
            nets = board.nets,
            selectedNet = net,
            onSelect = {
                net = it
                showNetPicker = false
            },
            onDismiss = { showNetPicker = false },
        )
    }
}

@Composable
private fun ZoneNumberField(
    label: String,
    suffix: String,
    value: String,
    isError: Boolean,
    onValueChange: (String) -> Unit,
) {
    OutlinedTextField(
        value = value,
        onValueChange = onValueChange,
        label = { Text(label) },
        suffix = { Text(suffix) },
        singleLine = true,
        isError = isError,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
        modifier = Modifier.fillMaxWidth(),
    )
}

@Composable
private fun <T> ZoneDropdownRow(
    label: String,
    currentLabel: String,
    options: List<Pair<T, String>>,
    selected: T,
    onSelect: (T) -> Unit,
) {
    var expanded by remember { mutableStateOf(false) }

    Box(modifier = Modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = 44.dp)
                .clip(RoundedCornerShape(8.dp))
                .clickable { expanded = true }
                .padding(vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = label,
                style = MaterialTheme.typography.bodyLarge,
                modifier = Modifier.weight(1f),
            )
            Text(
                text = currentLabel,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.primary,
                fontWeight = FontWeight.Medium,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            Spacer(modifier = Modifier.width(4.dp))
            Icon(
                imageVector = NetloomIcons.ChevronDown,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(18.dp),
            )
        }

        DropdownMenu(
            expanded = expanded,
            onDismissRequest = { expanded = false },
        ) {
            for ((value, text) in options) {
                DropdownMenuItem(
                    text = { Text(text) },
                    trailingIcon = if (value == selected) {
                        {
                            Icon(
                                imageVector = NetloomIcons.Check,
                                contentDescription = null,
                                tint = MaterialTheme.colorScheme.primary,
                                modifier = Modifier.size(18.dp),
                            )
                        }
                    } else {
                        null
                    },
                    onClick = {
                        expanded = false
                        onSelect(value)
                    },
                )
            }
        }
    }
}

@Composable
internal fun ZoneNetPickerDialog(
    nets: List<NetEntry>,
    selectedNet: Int,
    onSelect: (Int) -> Unit,
    onDismiss: () -> Unit,
    allowsNoNet: Boolean = true,
) {
    var query by rememberSaveable { mutableStateOf("") }
    val noNetLabel = tr("No net")
    val filtered = remember(nets, query) {
        val needle = query.trim().lowercase(Locale.ROOT)
        if (needle.isEmpty()) {
            nets.take(NET_PICKER_LIMIT)
        } else {
            nets.filter { it.name.lowercase(Locale.ROOT).contains(needle) }.take(NET_PICKER_LIMIT)
        }
    }
    val showNoNet = allowsNoNet &&
        (query.isBlank() || noNetLabel.lowercase(Locale.ROOT).contains(query.trim().lowercase(Locale.ROOT)))

    Dialog(onDismissRequest = onDismiss) {
        Surface(
            modifier = Modifier
                .fillMaxWidth()
                .fillMaxHeight(0.75f),
            shape = RoundedCornerShape(20.dp),
            color = MaterialTheme.colorScheme.surface,
        ) {
            Column(modifier = Modifier.fillMaxWidth()) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(start = 16.dp, end = 4.dp, top = 6.dp, bottom = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = tr("Net"),
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier.weight(1f),
                    )
                    val closeLabel = tr("Close")
                    NamedIconButton(name = closeLabel, onClick = onDismiss) {
                        Icon(
                            imageVector = NetloomIcons.Close,
                            contentDescription = closeLabel,
                        )
                    }
                }
                HorizontalDivider()

                OutlinedTextField(
                    value = query,
                    onValueChange = { query = it },
                    placeholder = { Text("GND, VCC, SDA…") },
                    leadingIcon = {
                        Icon(
                            imageVector = NetloomIcons.Search,
                            contentDescription = null,
                            modifier = Modifier.size(20.dp),
                        )
                    },
                    trailingIcon = if (query.isNotEmpty()) {
                        {
                            val clearLabel = tr("Close")
                            NamedIconButton(name = clearLabel, onClick = { query = "" }) {
                                Icon(
                                    imageVector = NetloomIcons.Close,
                                    contentDescription = clearLabel,
                                )
                            }
                        }
                    } else {
                        null
                    },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(
                        capitalization = KeyboardCapitalization.None,
                        autoCorrectEnabled = false,
                    ),
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 10.dp),
                )

                HorizontalDivider()

                LazyColumn(
                    modifier = Modifier
                        .weight(1f)
                        .fillMaxWidth(),
                    contentPadding = PaddingValues(vertical = 4.dp),
                ) {
                    if (showNoNet) {
                        item(key = "net_0") {
                            NetPickerRow(
                                name = noNetLabel,
                                selected = selectedNet == 0,
                                onClick = { onSelect(0) },
                            )
                        }
                    }
                    items(filtered, key = { "net_${it.id}" }) { entry ->
                        NetPickerRow(
                            name = entry.name,
                            selected = selectedNet == entry.id,
                            onClick = { onSelect(entry.id) },
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun NetPickerRow(
    name: String,
    selected: Boolean,
    onClick: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 46.dp)
            .clickable(onClick = onClick)
            .padding(horizontal = 16.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Text(
            text = name,
            style = MaterialTheme.typography.bodyMedium,
            fontWeight = if (selected) FontWeight.SemiBold else null,
            color = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f),
        )
        if (selected) {
            Icon(
                imageVector = NetloomIcons.Check,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(18.dp),
            )
        }
    }
}

@Composable
private fun padConnectionLabel(mode: ZonePadConnection): String = when (mode) {
    ZonePadConnection.THERMAL -> tr("Thermal relief")
    ZonePadConnection.SOLID -> tr("Solid")
    ZonePadConnection.NONE -> tr("None")
    ZonePadConnection.THT_THERMAL -> tr("Thermal for through-hole only")
}

@Composable
private fun islandRemovalLabel(mode: ZoneIslandRemoval): String = when (mode) {
    ZoneIslandRemoval.ALWAYS -> tr("Always")
    ZoneIslandRemoval.NEVER -> tr("Never")
    ZoneIslandRemoval.BELOW_AREA -> tr("Below area")
}

@Composable
private fun smoothingLabel(mode: ZoneSmoothing): String = when (mode) {
    ZoneSmoothing.NONE -> tr("None")
    ZoneSmoothing.CHAMFER -> tr("Chamfer")
    ZoneSmoothing.FILLET -> tr("Fillet")
}
