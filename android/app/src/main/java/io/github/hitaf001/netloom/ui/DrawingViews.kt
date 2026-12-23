// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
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
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.ShapeSheetState
import io.github.hitaf001.netloom.TextSheetMode
import io.github.hitaf001.netloom.core.LayerSlot
import io.github.hitaf001.netloom.core.PickedItem
import io.github.hitaf001.netloom.core.ShapeKind
import io.github.hitaf001.netloom.core.ShapeProps
import io.github.hitaf001.netloom.core.TextProps
import io.github.hitaf001.netloom.core.TextRole
import io.github.hitaf001.netloom.formatMillimetres
import io.github.hitaf001.netloom.parseMillimetres
import io.github.hitaf001.netloom.tr

private val SHAPE_WIDTH_PRESETS = listOf(0.05, 0.1, 0.12, 0.15, 0.2, 0.25, 0.5, 1.0)

private fun parseDrawingNonNegative(text: String): Double? {
    val normalized = text.trim().replace(',', '.')
    val v = normalized.toDoubleOrNull() ?: return null
    return if (v.isFinite() && v >= 0.0) v else null
}

private fun parseDrawingFinite(text: String): Double? {
    val normalized = text.trim().replace(',', '.')
    val v = normalized.toDoubleOrNull() ?: return null
    return if (v.isFinite()) v else null
}

@Composable
fun shapeKindTitle(kind: ShapeKind): String = when (kind) {
    ShapeKind.LINE -> tr("Straight line")
    ShapeKind.RECT -> tr("Rectangle")
    ShapeKind.CIRCLE -> tr("Circle")
    ShapeKind.ARC -> tr("Arc")
    ShapeKind.POLYGON -> tr("Polygon")
    ShapeKind.CURVE -> tr("Graphic")
}

/**
 * Floating bar below [EditBar] while drawing a board graphic shape: layer, line width,
 * filled toggle, undo last point, Cancel and (for polygons) Done.
 */
@Composable
fun ShapeDrawBar(
    state: BoardUiState,
    kind: ShapeKind,
    onSelectLayer: (Int) -> Unit,
    onSelectWidth: (Double) -> Unit,
    onToggleFilled: () -> Unit,
    onUndoPoint: () -> Unit,
    onCancel: () -> Unit,
    onFinish: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val board = state.board ?: return
    val layers = board.boardLayerSlots
    val currentSlot = layers.firstOrNull { it.boardLayer == state.shapeDrawLayer } ?: layers.firstOrNull()
    val pointCount = state.shapeDrawPoints.size
    val autoCount = kind.autoPointCount
    val filled = kind.isFillable && state.shapeDrawFilled

    var showLayerMenu by remember { mutableStateOf(false) }
    var showWidthMenu by remember { mutableStateOf(false) }

    val widthChoices = remember(filled) {
        if (filled) listOf(0.0) + SHAPE_WIDTH_PRESETS else SHAPE_WIDTH_PRESETS
    }

    val statusText = when {
        autoCount != null -> "${shapeKindTitle(kind)} ($pointCount/$autoCount)"
        pointCount == 0 -> shapeKindTitle(kind)
        else -> "${shapeKindTitle(kind)} ($pointCount)"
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
            horizontalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            // the settings scroll on a telephone, the way out stays on the screen
            Row(
                modifier = Modifier
                    .weight(1f, fill = false)
                    .horizontalScroll(rememberScrollState()),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                Icon(
                    imageVector = NetloomIcons.Graphic,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(18.dp),
                )
                Text(
                    text = statusText,
                    style = MaterialTheme.typography.bodyMedium,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                )

                // Layer selector
                Box {
                    Row(
                        modifier = Modifier
                            .clip(RoundedCornerShape(16.dp))
                            .clickable { showLayerMenu = true }
                            .padding(horizontal = 8.dp, vertical = 6.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(6.dp),
                    ) {
                        Box(
                            modifier = Modifier
                                .size(11.dp)
                                .clip(CircleShape)
                                .background(currentSlot?.let { Color(it.colorArgb).copy(alpha = 1f) } ?: Color.Gray),
                        )
                        Text(
                            text = currentSlot?.title ?: "—",
                            style = MaterialTheme.typography.labelLarge,
                            fontWeight = FontWeight.SemiBold,
                            maxLines = 1,
                        )
                    }
                    DropdownMenu(
                        expanded = showLayerMenu,
                        onDismissRequest = { showLayerMenu = false },
                    ) {
                        for (slot in layers) {
                            DropdownMenuItem(
                                text = { Text(slot.title) },
                                leadingIcon = {
                                    Box(
                                        modifier = Modifier
                                            .size(12.dp)
                                            .clip(CircleShape)
                                            .background(Color(slot.colorArgb).copy(alpha = 1f)),
                                    )
                                },
                                trailingIcon = if (slot.boardLayer == state.shapeDrawLayer) {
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
                                    showLayerMenu = false
                                    onSelectLayer(slot.boardLayer)
                                },
                            )
                        }
                    }
                }

                // Line width selector
                Box {
                    Row(
                        modifier = Modifier
                            .clip(RoundedCornerShape(16.dp))
                            .clickable { showWidthMenu = true }
                            .padding(horizontal = 8.dp, vertical = 6.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = "${formatMillimetres(state.shapeDrawWidth)} mm",
                            style = MaterialTheme.typography.labelLarge.copy(fontFeatureSettings = "tnum"),
                        )
                    }
                    DropdownMenu(
                        expanded = showWidthMenu,
                        onDismissRequest = { showWidthMenu = false },
                    ) {
                        for (w in widthChoices) {
                            DropdownMenuItem(
                                text = { Text("${formatMillimetres(w)} mm") },
                                trailingIcon = if (w == state.shapeDrawWidth) {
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
                                    showWidthMenu = false
                                    onSelectWidth(w)
                                },
                            )
                        }
                    }
                }

                // Filled toggle (rectangles, circles, polygons only)
                if (kind.isFillable) {
                    Surface(
                        modifier = Modifier
                            .clip(RoundedCornerShape(16.dp))
                            .clickable(onClick = onToggleFilled),
                        shape = RoundedCornerShape(16.dp),
                        color = if (filled) {
                            MaterialTheme.colorScheme.primaryContainer
                        } else {
                            MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.6f)
                        },
                    ) {
                        Text(
                            text = tr("Filled"),
                            style = MaterialTheme.typography.labelLarge,
                            color = if (filled) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.onSurfaceVariant
                            },
                            modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp),
                        )
                    }
                }
            }

            val undoLabel = tr("Undo")
            NamedIconButton(
                name = undoLabel,
                onClick = onUndoPoint,
                enabled = pointCount > 0,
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

            if (kind == ShapeKind.POLYGON) {
                TextButton(
                    onClick = onFinish,
                    enabled = pointCount >= 3 && state.canEdit,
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
}

/**
 * Text properties sheet used both for adding a new board text ("Add") and for editing an
 * existing board or footprint text ("Apply").
 */
@Composable
fun TextPropertiesPanel(
    state: BoardUiState,
    mode: TextSheetMode,
    onAdd: (TextProps) -> Unit,
    onSave: (PickedItem, TextProps, TextProps) -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val board = state.board ?: return
    val initial = when (mode) {
        is TextSheetMode.Add -> mode.initial
        is TextSheetMode.Edit -> mode.original
    }
    val modeKey = when (mode) {
        is TextSheetMode.Add -> "add_text_${initial.layer}_${state.boardGeneration}"
        is TextSheetMode.Edit -> "edit_text_${mode.item.index}_${mode.item.footprint}_${state.boardGeneration}"
    }
    val isAdd = mode is TextSheetMode.Add
    val layers = board.textLayerSlots

    var text by rememberSaveable(modeKey) { mutableStateOf(initial.text) }
    var layer by rememberSaveable(modeKey) { mutableIntStateOf(initial.layer) }
    var heightText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.height)) }
    var widthText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.width)) }
    var automaticThickness by rememberSaveable(modeKey) { mutableStateOf(initial.thickness <= 0.0) }
    var thicknessText by rememberSaveable(modeKey) {
        mutableStateOf(formatMillimetres(if (initial.thickness > 0.0) initial.thickness else 0.15))
    }
    var angleText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(initial.angle)) }
    var hAlign by rememberSaveable(modeKey) { mutableIntStateOf(initial.hAlign) }
    var vAlign by rememberSaveable(modeKey) { mutableIntStateOf(initial.vAlign) }
    var bold by rememberSaveable(modeKey) { mutableStateOf(initial.bold) }
    var italic by rememberSaveable(modeKey) { mutableStateOf(initial.italic) }
    var mirrored by rememberSaveable(modeKey) { mutableStateOf(initial.mirrored) }
    var mirroredTouched by rememberSaveable(modeKey) { mutableStateOf(!isAdd) }
    var knockout by rememberSaveable(modeKey) { mutableStateOf(initial.knockout) }
    var visible by rememberSaveable(modeKey) { mutableStateOf(initial.visible) }

    val parsedHeight = parseMillimetres(heightText)?.takeIf { it in 0.001..250.0 }
    val parsedWidth = parseMillimetres(widthText)?.takeIf { it in 0.001..250.0 }
    val parsedThickness = if (automaticThickness) {
        0.0
    } else {
        parseMillimetres(thicknessText)?.takeIf { it in 0.001..250.0 }
    }
    val parsedAngle = parseDrawingFinite(angleText)
    val needsText = initial.role == TextRole.BOARD ||
        initial.role == TextRole.REFERENCE ||
        initial.role == TextRole.FOOTPRINT
    val textValid = !needsText || text.isNotBlank()

    val valid = textValid &&
        parsedHeight != null &&
        parsedWidth != null &&
        parsedThickness != null &&
        parsedAngle != null &&
        layers.any { it.boardLayer == layer }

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
                text = if (isAdd) tr("Add text") else tr("Text properties"),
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
                    val built = TextProps(
                        role = initial.role,
                        text = text,
                        layer = layer,
                        width = parsedWidth!!,
                        height = parsedHeight!!,
                        thickness = parsedThickness!!,
                        angle = parsedAngle!!,
                        hAlign = hAlign,
                        vAlign = vAlign,
                        bold = bold,
                        italic = italic,
                        mirrored = mirrored,
                        knockout = knockout,
                        visible = if (initial.role.isFootprintText) visible else true,
                    )
                    when (mode) {
                        is TextSheetMode.Add -> onAdd(built)
                        is TextSheetMode.Edit -> onSave(mode.item, mode.original, built)
                    }
                },
            ) {
                Text(if (isAdd) tr("Add") else tr("Apply"))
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
            OutlinedTextField(
                value = text,
                onValueChange = { text = it },
                label = { Text(tr("Text")) },
                minLines = 2,
                maxLines = 5,
                isError = needsText && text.isBlank(),
                modifier = Modifier.fillMaxWidth(),
            )

            LayerPickerRow(
                layers = layers,
                selectedBoardLayer = layer,
                onSelect = { slot ->
                    layer = slot.boardLayer
                    if (!mirroredTouched) {
                        mirrored = slot.side < 0
                    }
                },
            )

            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                DrawingNumberField(
                    label = tr("Height"),
                    suffix = "mm",
                    value = heightText,
                    onValueChange = { heightText = it },
                    isError = parsedHeight == null,
                    modifier = Modifier.weight(1f),
                )
                DrawingNumberField(
                    label = tr("Width"),
                    suffix = "mm",
                    value = widthText,
                    onValueChange = { widthText = it },
                    isError = parsedWidth == null,
                    modifier = Modifier.weight(1f),
                )
            }

            DrawingSwitchRow(
                label = tr("Automatic thickness"),
                checked = automaticThickness,
                onCheckedChange = { automaticThickness = it },
            )
            if (!automaticThickness) {
                DrawingNumberField(
                    label = tr("Thickness"),
                    suffix = "mm",
                    value = thicknessText,
                    onValueChange = { thicknessText = it },
                    isError = parsedThickness == null,
                    modifier = Modifier.fillMaxWidth(),
                )
            }

            DrawingNumberField(
                label = tr("Angle"),
                suffix = "°",
                value = angleText,
                onValueChange = { angleText = it },
                isError = parsedAngle == null,
                modifier = Modifier.fillMaxWidth(),
            )

            AlignmentRow(
                label = tr("Horizontal alignment"),
                options = listOf(-1 to tr("Left"), 0 to tr("Center"), 1 to tr("Right")),
                selected = hAlign,
                onSelect = { hAlign = it },
            )

            AlignmentRow(
                label = tr("Vertical alignment"),
                options = listOf(-1 to tr("Top"), 0 to tr("Center"), 1 to tr("Bottom")),
                selected = vAlign,
                onSelect = { vAlign = it },
            )

            HorizontalDivider()

            DrawingSwitchRow(
                label = tr("Bold"),
                checked = bold,
                onCheckedChange = { bold = it },
            )
            DrawingSwitchRow(
                label = tr("Italic"),
                checked = italic,
                onCheckedChange = { italic = it },
            )
            DrawingSwitchRow(
                label = tr("Mirrored"),
                checked = mirrored,
                onCheckedChange = {
                    mirroredTouched = true
                    mirrored = it
                },
            )
            DrawingSwitchRow(
                label = tr("Knockout"),
                checked = knockout,
                onCheckedChange = { knockout = it },
            )
            if (initial.role.isFootprintText) {
                DrawingSwitchRow(
                    label = tr("Visible"),
                    checked = visible,
                    onCheckedChange = { visible = it },
                )
            }
        }
    }
}

/** Shape properties sheet for editing an existing graphic shape's layer, line width and fill. */
@Composable
fun ShapePropertiesPanel(
    state: BoardUiState,
    sheet: ShapeSheetState,
    onSave: (PickedItem, ShapeProps, ShapeProps) -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val board = state.board ?: return
    val original = sheet.original
    val modeKey = "edit_shape_${sheet.item.index}_${sheet.item.footprint}_${state.boardGeneration}"
    val layers = board.boardLayerSlots

    var layer by rememberSaveable(modeKey) { mutableIntStateOf(original.layer) }
    var widthText by rememberSaveable(modeKey) { mutableStateOf(formatMillimetres(original.width)) }
    var filled by rememberSaveable(modeKey) { mutableStateOf(original.filled) }

    val effectiveFilled = original.kind.isFillable && filled
    val parsedWidth = parseDrawingNonNegative(widthText)?.takeIf { w ->
        w <= 100.0 && (w > 0.0 || effectiveFilled)
    }
    val valid = parsedWidth != null && layers.any { it.boardLayer == layer }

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
                text = tr("Shape properties"),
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
                    val built = ShapeProps(
                        kind = original.kind,
                        layer = layer,
                        width = parsedWidth!!,
                        filled = effectiveFilled,
                    )
                    onSave(sheet.item, original, built)
                },
            ) {
                Text(tr("Apply"))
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
            LayerPickerRow(
                layers = layers,
                selectedBoardLayer = layer,
                onSelect = { layer = it.boardLayer },
            )

            DrawingNumberField(
                label = tr("Line width"),
                suffix = "mm",
                value = widthText,
                onValueChange = { widthText = it },
                isError = parsedWidth == null,
                modifier = Modifier.fillMaxWidth(),
            )

            if (original.kind.isFillable) {
                DrawingSwitchRow(
                    label = tr("Filled"),
                    checked = filled,
                    onCheckedChange = {
                        filled = it
                        if (!it && parseDrawingNonNegative(widthText) == 0.0) {
                            widthText = formatMillimetres(0.15)
                        }
                    },
                )
            }
        }
    }
}

@Composable
private fun LayerPickerRow(
    layers: List<LayerSlot>,
    selectedBoardLayer: Int,
    onSelect: (LayerSlot) -> Unit,
) {
    var expanded by remember { mutableStateOf(false) }
    val selectedSlot = layers.firstOrNull { it.boardLayer == selectedBoardLayer }

    Box(modifier = Modifier.fillMaxWidth()) {
        Surface(
            modifier = Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(10.dp))
                .clickable { expanded = true },
            shape = RoundedCornerShape(10.dp),
            color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.45f),
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant),
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 12.dp, vertical = 10.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Text(
                    text = tr("Layer"),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.weight(1f),
                )
                Box(
                    modifier = Modifier
                        .size(12.dp)
                        .clip(CircleShape)
                        .background(selectedSlot?.let { Color(it.colorArgb).copy(alpha = 1f) } ?: Color.Gray),
                )
                Text(
                    text = selectedSlot?.title ?: "—",
                    style = MaterialTheme.typography.bodyMedium,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Icon(
                    imageVector = NetloomIcons.ChevronDown,
                    contentDescription = null,
                    modifier = Modifier.size(18.dp),
                )
            }
        }

        DropdownMenu(
            expanded = expanded,
            onDismissRequest = { expanded = false },
        ) {
            for (slot in layers) {
                DropdownMenuItem(
                    text = { Text(slot.title) },
                    leadingIcon = {
                        Box(
                            modifier = Modifier
                                .size(12.dp)
                                .clip(CircleShape)
                                .background(Color(slot.colorArgb).copy(alpha = 1f)),
                        )
                    },
                    trailingIcon = if (slot.boardLayer == selectedBoardLayer) {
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
                        onSelect(slot)
                    },
                )
            }
        }
    }
}

@Composable
private fun DrawingNumberField(
    label: String,
    suffix: String,
    value: String,
    onValueChange: (String) -> Unit,
    isError: Boolean,
    modifier: Modifier = Modifier,
) {
    OutlinedTextField(
        value = value,
        onValueChange = onValueChange,
        label = { Text(label) },
        suffix = { Text(suffix) },
        singleLine = true,
        isError = isError,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
        modifier = modifier,
    )
}

@Composable
private fun DrawingSwitchRow(
    label: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable { onCheckedChange(!checked) }
            .padding(vertical = 2.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodyMedium,
        )
        Switch(
            checked = checked,
            onCheckedChange = onCheckedChange,
        )
    }
}

@Composable
private fun AlignmentRow(
    label: String,
    options: List<Pair<Int, String>>,
    selected: Int,
    onSelect: (Int) -> Unit,
) {
    Column(
        modifier = Modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.labelMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            for ((value, title) in options) {
                val active = value == selected
                Surface(
                    modifier = Modifier
                        .weight(1f)
                        .clip(RoundedCornerShape(10.dp))
                        .clickable { onSelect(value) },
                    shape = RoundedCornerShape(10.dp),
                    color = if (active) {
                        MaterialTheme.colorScheme.primaryContainer
                    } else {
                        MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.45f)
                    },
                    border = BorderStroke(
                        1.dp,
                        if (active) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant,
                    ),
                ) {
                    Box(
                        modifier = Modifier.padding(vertical = 8.dp, horizontal = 6.dp),
                        contentAlignment = Alignment.Center,
                    ) {
                        Text(
                            text = title,
                            style = MaterialTheme.typography.labelMedium,
                            fontWeight = if (active) FontWeight.SemiBold else FontWeight.Normal,
                            color = if (active) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.onSurface
                            },
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
        }
    }
}
