// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.VerticalDivider
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.DeleteTarget
import io.github.hitaf001.netloom.EditSheet
import io.github.hitaf001.netloom.PendingSchematicLabel
import io.github.hitaf001.netloom.PlacementSheet
import io.github.hitaf001.netloom.GRID_STEPS
import io.github.hitaf001.netloom.SchematicPlaceTool
import io.github.hitaf001.netloom.Toast
import io.github.hitaf001.netloom.core.PairSize
import io.github.hitaf001.netloom.core.ItemType
import io.github.hitaf001.netloom.core.LabelKind
import io.github.hitaf001.netloom.core.ShapeKind
import io.github.hitaf001.netloom.formatMillimetres
import io.github.hitaf001.netloom.gridTitle
import io.github.hitaf001.netloom.parseMillimetres
import io.github.hitaf001.netloom.tr

private val ROUTE_WIDTHS = listOf(0.15, 0.2, 0.25, 0.3, 0.4, 0.5, 0.8, 1.0, 1.5, 2.0)
private val ROUTE_VIAS = listOf(0.45 to 0.2, 0.6 to 0.3, 0.8 to 0.4, 1.0 to 0.5, 1.2 to 0.6)
private val ToastSuccessGreen = Color(0xFF2E7D32)

/**
 * Floating edit toolbar at the top of the board while editing, matching `EditBar` in
 * `App/EditViews.swift`. Horizontally scrollable on narrow phones.
 */
@Composable
fun EditBar(
    state: BoardUiState,
    deleteTarget: DeleteTarget?,
    isWide: Boolean,
    onUndo: () -> Unit,
    onRedo: () -> Unit,
    onToggleDrawTool: () -> Unit,
    onToggleZoneDrawTool: () -> Unit,
    onFillZones: () -> Unit,
    onAddText: () -> Unit,
    onStartShapeDraw: (ShapeKind) -> Unit,
    onRotate: (Double) -> Unit,
    onFlip: () -> Unit,
    onDelete: () -> Unit,
    onToggleSelectTool: () -> Unit,
    onCopy: () -> Unit,
    onPaste: () -> Unit,
    onTuneLength: () -> Unit,
    onOpenSheet: (EditSheet) -> Unit,
    onOpenPlacement: (PlacementSheet) -> Unit,
    onSelectGrid: (Double) -> Unit,
    onSave: () -> Unit,
    onSaveAs: () -> Unit,
    onFinishEditing: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val selectedType = state.selection?.item?.itemType ?: ItemType.NOTHING
    val gridOffLabel = tr("Grid off")
    var showGridMenu by remember { mutableStateOf(false) }
    var showShapeMenu by remember { mutableStateOf(false) }

    val buttonWidth = if (isWide) 40.dp else 30.dp
    val buttonHeight = if (isWide) 40.dp else 36.dp
    val iconSize = if (isWide) 20.dp else 17.dp
    val dividerPadding = if (isWide) 3.dp else 0.dp

    val undoLabel = if (state.docState.undoLabel.isEmpty()) {
        tr("Undo")
    } else {
        tr("Undo: %@", state.docState.undoLabel)
    }
    val redoLabel = if (state.docState.redoLabel.isEmpty()) {
        tr("Redo")
    } else {
        tr("Redo: %@", state.docState.redoLabel)
    }
    val group = state.multiSelection.size >= 2
    val deleteLabel = when {
        group -> tr("Delete %lld items", state.multiSelection.size)
        deleteTarget != null -> tr("Delete: %@", deleteTarget.title)
        else -> tr("Delete")
    }
    val gridDesc = tr("Grid: %@", gridTitle(state.gridStep, gridOffLabel))

    Surface(
        modifier = modifier.padding(horizontal = if (isWide) 8.dp else 4.dp),
        shape = RoundedCornerShape(28.dp),
        color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.88f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.5f)),
        shadowElevation = 6.dp,
    ) {
        Row(
            modifier = Modifier.padding(horizontal = if (isWide) 8.dp else 3.dp, vertical = 2.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(if (isWide) 2.dp else 0.dp),
        ) {
            Row(
                modifier = Modifier
                    .weight(1f, fill = false)
                    .scrollingTools(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(if (isWide) 2.dp else 0.dp),
            ) {
                EditBarButton(
                    icon = NetloomIcons.Undo,
                    description = undoLabel,
                    enabled = state.docState.canUndo && state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = onUndo,
                )

                EditBarButton(
                    icon = NetloomIcons.Redo,
                    description = redoLabel,
                    enabled = state.docState.canRedo && state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = onRedo,
                )

                BarDivider(horizontalPadding = dividerPadding)

                SelectAndClipboardButtons(
                    state = state,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onToggleSelectTool = onToggleSelectTool,
                    onCopy = onCopy,
                    onPaste = onPaste,
                )

                BarDivider(horizontalPadding = dividerPadding)

                // Draw tracks toggle
                val drawTracksLabel = if (state.drawTool) tr("Stop drawing tracks") else tr("Draw tracks")
                NamedIconButton(
                    name = drawTracksLabel,
                    onClick = onToggleDrawTool,
                    enabled = state.canEdit || state.drawTool,
                    modifier = Modifier.size(width = buttonWidth, height = buttonHeight),
                ) {
                    Box(
                        modifier = Modifier
                            .size(if (isWide) 34.dp else 28.dp)
                            .clip(CircleShape)
                            .background(
                                if (state.drawTool) {
                                    MaterialTheme.colorScheme.primaryContainer
                                } else {
                                    Color.Transparent
                                },
                            ),
                        contentAlignment = Alignment.Center,
                    ) {
                        Icon(
                            imageVector = NetloomIcons.DrawTrack,
                            contentDescription = drawTracksLabel,
                            tint = if (state.drawTool) {
                                MaterialTheme.colorScheme.primary
                            } else if (state.canEdit) {
                                MaterialTheme.colorScheme.onSurface
                            } else {
                                MaterialTheme.colorScheme.onSurface.copy(alpha = 0.38f)
                            },
                            modifier = Modifier.size(iconSize),
                        )
                    }
                }

                // Draw copper zone toggle
                val drawZoneLabel = if (state.zoneDrawTool) tr("Stop drawing zone") else tr("Draw zone")
                NamedIconButton(
                    name = drawZoneLabel,
                    onClick = onToggleZoneDrawTool,
                    enabled = state.canEdit || state.zoneDrawTool,
                    modifier = Modifier.size(width = buttonWidth, height = buttonHeight),
                ) {
                    Box(
                        modifier = Modifier
                            .size(if (isWide) 34.dp else 28.dp)
                            .clip(CircleShape)
                            .background(
                                if (state.zoneDrawTool) {
                                    MaterialTheme.colorScheme.primaryContainer
                                } else {
                                    Color.Transparent
                                },
                            ),
                        contentAlignment = Alignment.Center,
                    ) {
                        Icon(
                            imageVector = NetloomIcons.Zone,
                            contentDescription = drawZoneLabel,
                            tint = if (state.zoneDrawTool) {
                                MaterialTheme.colorScheme.primary
                            } else if (state.canEdit) {
                                MaterialTheme.colorScheme.onSurface
                            } else {
                                MaterialTheme.colorScheme.onSurface.copy(alpha = 0.38f)
                            },
                            modifier = Modifier.size(iconSize),
                        )
                    }
                }

                EditBarButton(
                    icon = NetloomIcons.FillZones,
                    description = tr("Fill zones"),
                    enabled = state.canEdit && (state.board?.stats?.zones ?: 0) > 0,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = onFillZones,
                )

                EditBarButton(
                    icon = NetloomIcons.TextIcon,
                    description = tr("Text"),
                    enabled = state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = onAddText,
                )

                // Draw graphic shape menu
                Box {
                    val shapeLabel = tr("Shape")
                    val shapeActive = state.shapeDrawTool != null
                    NamedIconButton(
                        name = shapeLabel,
                        onClick = { showShapeMenu = true },
                        enabled = state.canEdit || shapeActive,
                        modifier = Modifier.size(width = buttonWidth, height = buttonHeight),
                    ) {
                        Box(
                            modifier = Modifier
                                .size(if (isWide) 34.dp else 28.dp)
                                .clip(CircleShape)
                                .background(
                                    if (shapeActive) {
                                        MaterialTheme.colorScheme.primaryContainer
                                    } else {
                                        Color.Transparent
                                    },
                                ),
                            contentAlignment = Alignment.Center,
                        ) {
                            Icon(
                                imageVector = NetloomIcons.Graphic,
                                contentDescription = shapeLabel,
                                tint = if (shapeActive) {
                                    MaterialTheme.colorScheme.primary
                                } else if (state.canEdit) {
                                    MaterialTheme.colorScheme.onSurface
                                } else {
                                    MaterialTheme.colorScheme.onSurface.copy(alpha = 0.38f)
                                },
                                modifier = Modifier.size(iconSize),
                            )
                        }
                    }

                    DropdownMenu(
                        expanded = showShapeMenu,
                        onDismissRequest = { showShapeMenu = false },
                    ) {
                        val shapes = listOf(
                            ShapeKind.LINE,
                            ShapeKind.RECT,
                            ShapeKind.CIRCLE,
                            ShapeKind.ARC,
                            ShapeKind.POLYGON,
                        )
                        for (kind in shapes) {
                            DropdownMenuItem(
                                text = { Text(shapeKindTitle(kind)) },
                                trailingIcon = if (state.shapeDrawTool == kind) {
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
                                    showShapeMenu = false
                                    onStartShapeDraw(kind)
                                },
                            )
                        }
                    }
                }

                BarDivider(horizontalPadding = dividerPadding)

                EditBarButton(
                    icon = NetloomIcons.RotateLeft,
                    description = tr("Rotate 90° left"),
                    enabled = (state.editFootprint != null || group) && state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = { onRotate(90.0) },
                )

                EditBarButton(
                    icon = NetloomIcons.RotateRight,
                    description = tr("Rotate 90° right"),
                    enabled = (state.editFootprint != null || group) && state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = { onRotate(-90.0) },
                )

                EditBarButton(
                    icon = NetloomIcons.FlipSide,
                    description = tr("Flip to the other side"),
                    enabled = (state.editFootprint != null || group) && state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = onFlip,
                )

                EditBarButton(
                    icon = NetloomIcons.Delete,
                    description = deleteLabel,
                    enabled = (deleteTarget != null || group) && state.canEdit,
                    destructive = true,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = onDelete,
                )

                when {
                    state.editFootprint != null -> {
                        EditBarButton(
                            icon = NetloomIcons.TextFields,
                            description = tr("Reference and value"),
                            enabled = state.canEdit,
                            buttonWidth = buttonWidth,
                            buttonHeight = buttonHeight,
                            iconSize = iconSize,
                            onClick = { onOpenSheet(EditSheet.FIELDS) },
                        )
                    }
                    selectedType == ItemType.TRACK || selectedType == ItemType.ARC -> {
                        EditBarButton(
                            icon = NetloomIcons.TrackWidth,
                            description = tr("Track width"),
                            enabled = state.canEdit,
                            buttonWidth = buttonWidth,
                            buttonHeight = buttonHeight,
                            iconSize = iconSize,
                            onClick = { onOpenSheet(EditSheet.TRACK_WIDTH) },
                        )
                        EditBarButton(
                            icon = NetloomIcons.Meander,
                            description = tr("Tune length"),
                            enabled = state.canEdit,
                            buttonWidth = buttonWidth,
                            buttonHeight = buttonHeight,
                            iconSize = iconSize,
                            onClick = onTuneLength,
                        )
                    }
                    selectedType == ItemType.VIA -> {
                        EditBarButton(
                            icon = NetloomIcons.Via,
                            description = tr("Via diameter and hole"),
                            enabled = state.canEdit,
                            buttonWidth = buttonWidth,
                            buttonHeight = buttonHeight,
                            iconSize = iconSize,
                            onClick = { onOpenSheet(EditSheet.VIA) },
                        )
                    }
                    state.selectedEditableZone != null -> {
                        EditBarButton(
                            icon = NetloomIcons.Zone,
                            description = tr("Zone properties"),
                            enabled = state.canEdit,
                            buttonWidth = buttonWidth,
                            buttonHeight = buttonHeight,
                            iconSize = iconSize,
                            onClick = { onOpenSheet(EditSheet.ZONE_PROPERTIES) },
                        )
                    }
                }

                BarDivider(horizontalPadding = dividerPadding)

                EditBarButton(
                    icon = NetloomIcons.AddFootprint,
                    description = tr("Add footprint"),
                    enabled = state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = { onOpenPlacement(PlacementSheet.LIBRARY) },
                )

                EditBarButton(
                    icon = NetloomIcons.BoardOutline,
                    description = tr("Board outline"),
                    enabled = state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = { onOpenPlacement(PlacementSheet.OUTLINE) },
                )

                BarDivider(horizontalPadding = dividerPadding)

                // Grid picker
                Box {
                    Row(
                        modifier = Modifier
                            .clip(RoundedCornerShape(18.dp))
                            .clickable { showGridMenu = true }
                            .semantics { contentDescription = gridDesc }
                            .padding(horizontal = if (isWide) 8.dp else 3.dp, vertical = if (isWide) 8.dp else 6.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(if (isWide) 4.dp else 2.dp),
                    ) {
                        Icon(
                            imageVector = NetloomIcons.Grid,
                            contentDescription = null,
                            modifier = Modifier.size(if (isWide) 18.dp else 16.dp),
                        )
                        Text(
                            text = if (state.gridStep > 0.0) formatMillimetres(state.gridStep) else "—",
                            style = MaterialTheme.typography.labelMedium.copy(fontFeatureSettings = "tnum"),
                        )
                    }

                    DropdownMenu(
                        expanded = showGridMenu,
                        onDismissRequest = { showGridMenu = false },
                    ) {
                        for (step in GRID_STEPS) {
                            DropdownMenuItem(
                                text = { Text(gridTitle(step, gridOffLabel)) },
                                trailingIcon = if (step == state.gridStep) {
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
                                    showGridMenu = false
                                    onSelectGrid(step)
                                },
                            )
                        }
                    }
                }
            }

            BarDivider(horizontalPadding = dividerPadding)

            SaveMenuButton(
                state = state,
                buttonWidth = buttonWidth,
                buttonHeight = buttonHeight,
                iconSize = iconSize,
                onSave = onSave,
                onSaveAs = onSaveAs,
            )

            if (state.isRebuilding || state.isSaving) {
                val updatingDesc = tr("Updating the board")
                CircularProgressIndicator(
                    strokeWidth = 2.dp,
                    modifier = Modifier
                        .padding(horizontal = 6.dp)
                        .size(18.dp)
                        .semantics { contentDescription = updatingDesc },
                )
            }

            val finishEditLabel = tr("Finish editing")
            NamedIconButton(
                name = finishEditLabel,
                onClick = onFinishEditing,
                modifier = Modifier.size(width = buttonWidth, height = buttonHeight),
            ) {
                Icon(
                    imageVector = NetloomIcons.Close,
                    contentDescription = finishEditLabel,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.size(iconSize),
                )
            }
        }
    }
}

/** "Save" / "Save as" menu with a dot while there are unsaved changes. */
@Composable
private fun SaveMenuButton(
    state: BoardUiState,
    buttonWidth: Dp,
    buttonHeight: Dp,
    iconSize: Dp,
    onSave: () -> Unit,
    onSaveAs: () -> Unit,
) {
    var showSaveMenu by remember { mutableStateOf(false) }
    val saveDesc = if (state.docState.modified) tr("Save (unsaved changes)") else tr("Save")

    Box {
        NamedIconButton(
            name = saveDesc,
            onClick = { showSaveMenu = true },
            enabled = state.canEdit,
            modifier = Modifier.size(width = buttonWidth, height = buttonHeight),
        ) {
            Box(contentAlignment = Alignment.TopEnd) {
                Icon(
                    imageVector = NetloomIcons.Save,
                    contentDescription = saveDesc,
                    modifier = Modifier.size(iconSize),
                )
                if (state.docState.modified) {
                    Box(
                        modifier = Modifier
                            .size(8.dp)
                            .clip(CircleShape)
                            .background(NetloomWarningOrange),
                    )
                }
            }
        }

        DropdownMenu(
            expanded = showSaveMenu,
            onDismissRequest = { showSaveMenu = false },
        ) {
            DropdownMenuItem(
                text = { Text(if (state.canSaveInPlace) tr("Save") else tr("Save…")) },
                leadingIcon = {
                    Icon(NetloomIcons.Save, contentDescription = null, modifier = Modifier.size(18.dp))
                },
                onClick = {
                    showSaveMenu = false
                    onSave()
                },
            )
            DropdownMenuItem(
                text = { Text(tr("Save as…")) },
                leadingIcon = {
                    Icon(NetloomIcons.Save, contentDescription = null, modifier = Modifier.size(18.dp))
                },
                onClick = {
                    showSaveMenu = false
                    onSaveAs()
                },
            )
        }
    }
}

/**
 * Floating toolbar while a schematic is edited, matching `SchematicEditBar` in
 * `App/EditViews.swift`: undo, redo, draw wire, add menu, rotate, mirror, delete, fields, save.
 */
@Composable
fun SchematicEditBar(
    state: BoardUiState,
    isWide: Boolean,
    onUndo: () -> Unit,
    onRedo: () -> Unit,
    onToggleWireTool: (bus: Boolean) -> Unit,
    onSelectPlaceTool: (SchematicPlaceTool) -> Unit,
    onAnnotate: () -> Unit,
    onRotate: () -> Unit,
    onMirror: (Boolean) -> Unit,
    onDelete: () -> Unit,
    onToggleSelectTool: () -> Unit,
    onCopy: () -> Unit,
    onPaste: () -> Unit,
    onOpenSheet: (EditSheet) -> Unit,
    onAddSymbol: () -> Unit,
    onSave: () -> Unit,
    onSaveAs: () -> Unit,
    onFinishEditing: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val buttonWidth = if (isWide) 40.dp else 30.dp
    val buttonHeight = if (isWide) 40.dp else 36.dp
    val iconSize = if (isWide) 20.dp else 17.dp
    val dividerPadding = if (isWide) 3.dp else 0.dp
    val docState = state.docState
    var showAddMenu by remember { mutableStateOf(false) }
    val group = state.multiSelection.size >= 2

    Surface(
        modifier = modifier.padding(horizontal = if (isWide) 8.dp else 4.dp),
        shape = RoundedCornerShape(28.dp),
        color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.88f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.5f)),
        shadowElevation = 6.dp,
    ) {
        Row(
            modifier = Modifier.padding(horizontal = if (isWide) 8.dp else 3.dp, vertical = 2.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(if (isWide) 2.dp else 0.dp),
        ) {
            Row(
                modifier = Modifier
                    .weight(1f, fill = false)
                    .scrollingTools(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(if (isWide) 2.dp else 0.dp),
            ) {
                EditBarButton(
                    icon = NetloomIcons.Undo,
                    description = if (docState.undoLabel.isEmpty()) tr("Undo") else tr("Undo: %@", docState.undoLabel),
                    enabled = docState.canUndo && state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = onUndo,
                )
                EditBarButton(
                    icon = NetloomIcons.Redo,
                    description = if (docState.redoLabel.isEmpty()) tr("Redo") else tr("Redo: %@", docState.redoLabel),
                    enabled = docState.canRedo && state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = onRedo,
                )

                BarDivider(horizontalPadding = dividerPadding)

                SelectAndClipboardButtons(
                    state = state,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onToggleSelectTool = onToggleSelectTool,
                    onCopy = onCopy,
                    onPaste = onPaste,
                )

                BarDivider(horizontalPadding = dividerPadding)

                // Draw wire toggle
                val drawWireLabel = tr("Draw wire")
                val drawsWire = state.schematicWireTool && !state.schematicDrawsBus
                NamedIconButton(
                    name = drawWireLabel,
                    onClick = { onToggleWireTool(false) },
                    enabled = state.canEdit || state.schematicWireTool,
                    modifier = Modifier.size(width = buttonWidth, height = buttonHeight),
                ) {
                    Box(
                        modifier = Modifier
                            .size(if (isWide) 34.dp else 28.dp)
                            .clip(CircleShape)
                            .background(
                                if (drawsWire) {
                                    MaterialTheme.colorScheme.primaryContainer
                                } else {
                                    Color.Transparent
                                },
                            ),
                        contentAlignment = Alignment.Center,
                    ) {
                        Icon(
                            imageVector = NetloomIcons.DrawTrack,
                            contentDescription = drawWireLabel,
                            tint = if (drawsWire) {
                                MaterialTheme.colorScheme.primary
                            } else if (state.canEdit) {
                                MaterialTheme.colorScheme.onSurface
                            } else {
                                MaterialTheme.colorScheme.onSurface.copy(alpha = 0.38f)
                            },
                            modifier = Modifier.size(iconSize),
                        )
                    }
                }

                // Add menu: symbol, bus, sheet, label, no-connect flag, junction
                val addLabel = tr("Add")
                val drawsBus = state.schematicWireTool && state.schematicDrawsBus
                val placeActive = state.schematicPlaceTool != null || drawsBus
                Box {
                    NamedIconButton(
                        name = addLabel,
                        onClick = { showAddMenu = true },
                        enabled = state.canEdit || placeActive,
                        modifier = Modifier.size(width = buttonWidth, height = buttonHeight),
                    ) {
                        Box(
                            modifier = Modifier
                                .size(if (isWide) 34.dp else 28.dp)
                                .clip(CircleShape)
                                .background(
                                    if (placeActive) {
                                        MaterialTheme.colorScheme.primaryContainer
                                    } else {
                                        Color.Transparent
                                    },
                                ),
                            contentAlignment = Alignment.Center,
                        ) {
                            Icon(
                                imageVector = NetloomIcons.Plus,
                                contentDescription = addLabel,
                                tint = if (placeActive) {
                                    MaterialTheme.colorScheme.primary
                                } else if (state.canEdit) {
                                    MaterialTheme.colorScheme.onSurface
                                } else {
                                    MaterialTheme.colorScheme.onSurface.copy(alpha = 0.38f)
                                },
                                modifier = Modifier.size(iconSize),
                            )
                        }
                    }

                    DropdownMenu(
                        expanded = showAddMenu,
                        onDismissRequest = { showAddMenu = false },
                    ) {
                        DropdownMenuItem(
                            text = { Text(tr("Add symbol")) },
                            leadingIcon = {
                                Icon(NetloomIcons.Cpu, contentDescription = null, modifier = Modifier.size(18.dp))
                            },
                            onClick = {
                                showAddMenu = false
                                onAddSymbol()
                            },
                        )
                        AddMenuItem(tr("Draw bus"), NetloomIcons.Bus, checked = drawsBus) {
                            showAddMenu = false
                            onToggleWireTool(true)
                        }
                        AddMenuItem(
                            text = tr("Add sheet"),
                            icon = NetloomIcons.Sheets,
                            checked = state.schematicPlaceTool == SchematicPlaceTool.SHEET,
                        ) {
                            showAddMenu = false
                            onSelectPlaceTool(SchematicPlaceTool.SHEET)
                        }
                        DropdownMenuItem(
                            text = { Text(tr("Add label")) },
                            leadingIcon = {
                                Icon(NetloomIcons.LabelTag, contentDescription = null, modifier = Modifier.size(18.dp))
                            },
                            trailingIcon = if (state.schematicPlaceTool == SchematicPlaceTool.LABEL) {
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
                                showAddMenu = false
                                onSelectPlaceTool(SchematicPlaceTool.LABEL)
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(tr("Add no-connect flag")) },
                            leadingIcon = {
                                Icon(NetloomIcons.NoConnect, contentDescription = null, modifier = Modifier.size(18.dp))
                            },
                            trailingIcon = if (state.schematicPlaceTool == SchematicPlaceTool.NO_CONNECT) {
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
                                showAddMenu = false
                                onSelectPlaceTool(SchematicPlaceTool.NO_CONNECT)
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(tr("Add junction")) },
                            leadingIcon = {
                                Icon(NetloomIcons.Junction, contentDescription = null, modifier = Modifier.size(18.dp))
                            },
                            trailingIcon = if (state.schematicPlaceTool == SchematicPlaceTool.JUNCTION) {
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
                                showAddMenu = false
                                onSelectPlaceTool(SchematicPlaceTool.JUNCTION)
                            },
                        )
                    }
                }

                EditBarButton(
                    icon = NetloomIcons.Annotate,
                    description = tr("Annotate"),
                    enabled = state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = onAnnotate,
                )

                BarDivider(horizontalPadding = dividerPadding)

                EditBarButton(
                    icon = NetloomIcons.RotateLeft,
                    description = tr("Rotate 90° left"),
                    enabled = (state.schematicCanRotate || group) && state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = onRotate,
                )
                EditBarButton(
                    icon = NetloomIcons.MirrorHorizontal,
                    description = tr("Mirror left to right"),
                    enabled = (state.schematicCanRotate || group) && state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = { onMirror(false) },
                )
                EditBarButton(
                    icon = NetloomIcons.MirrorVertical,
                    description = tr("Mirror top to bottom"),
                    enabled = (state.schematicCanRotate || group) && state.canEdit,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = { onMirror(true) },
                )
                EditBarButton(
                    icon = NetloomIcons.Delete,
                    description = if (group) tr("Delete %lld items", state.multiSelection.size) else tr("Delete"),
                    enabled = (state.schematicEditItem != null || group) && state.canEdit,
                    destructive = true,
                    buttonWidth = buttonWidth,
                    buttonHeight = buttonHeight,
                    iconSize = iconSize,
                    onClick = onDelete,
                )
                if (state.editFootprint != null) {
                    EditBarButton(
                        icon = NetloomIcons.TextFields,
                        description = tr("Reference and value"),
                        enabled = state.canEdit,
                        buttonWidth = buttonWidth,
                        buttonHeight = buttonHeight,
                        iconSize = iconSize,
                        onClick = { onOpenSheet(EditSheet.FIELDS) },
                    )
                }
            }

            BarDivider(horizontalPadding = dividerPadding)

            SaveMenuButton(
                state = state,
                buttonWidth = buttonWidth,
                buttonHeight = buttonHeight,
                iconSize = iconSize,
                onSave = onSave,
                onSaveAs = onSaveAs,
            )

            if (state.isRebuilding || state.isSaving) {
                val updatingDesc = tr("Updating the board")
                CircularProgressIndicator(
                    strokeWidth = 2.dp,
                    modifier = Modifier
                        .padding(horizontal = 6.dp)
                        .size(18.dp)
                        .semantics { contentDescription = updatingDesc },
                )
            }

            val finishEditLabel = tr("Finish editing")
            NamedIconButton(
                name = finishEditLabel,
                onClick = onFinishEditing,
                modifier = Modifier.size(width = buttonWidth, height = buttonHeight),
            ) {
                Icon(
                    imageVector = NetloomIcons.Close,
                    contentDescription = finishEditLabel,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.size(iconSize),
                )
            }
        }
    }
}

@Composable
private fun AddMenuItem(text: String, icon: ImageVector, checked: Boolean, onClick: () -> Unit) {
    DropdownMenuItem(
        text = { Text(text) },
        leadingIcon = { Icon(icon, contentDescription = null, modifier = Modifier.size(18.dp)) },
        trailingIcon = if (checked) {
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
        onClick = onClick,
    )
}

/**
 * Floating hint pill under [SchematicEditBar] while drawing schematic wires or placing
 * labels, no-connect flags or junctions.
 */
@Composable
fun SchematicToolBar(
    state: BoardUiState,
    onToggleFinger: () -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val placeTool = state.schematicPlaceTool
    val isWire = state.schematicWireTool
    if (!isWire && placeTool == null) return

    val icon = when {
        isWire -> if (state.schematicDrawsBus) NetloomIcons.Bus else NetloomIcons.DrawTrack
        placeTool == SchematicPlaceTool.SHEET -> NetloomIcons.Sheets
        placeTool == SchematicPlaceTool.LABEL -> NetloomIcons.LabelTag
        placeTool == SchematicPlaceTool.NO_CONNECT -> NetloomIcons.NoConnect
        else -> NetloomIcons.Junction
    }
    val text = when {
        isWire -> state.schematicWireHint
            ?: if (state.schematicDrawsBus) tr("Draw where the bus goes") else tr("Draw from a pin or wire end")
        placeTool == SchematicPlaceTool.SHEET -> tr("Tap where the sheet goes")
        placeTool == SchematicPlaceTool.LABEL -> tr("Tap where the label goes")
        placeTool == SchematicPlaceTool.NO_CONNECT -> tr("Tap the pin to leave unconnected")
        else -> tr("Tap where the junction goes")
    }

    Surface(
        modifier = modifier.padding(horizontal = 8.dp),
        shape = RoundedCornerShape(24.dp),
        color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.88f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.45f)),
        shadowElevation = 4.dp,
    ) {
        Row(
            modifier = Modifier.padding(start = 12.dp, end = 4.dp, top = 2.dp, bottom = 2.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(18.dp),
            )
            Text(
                text = text,
                style = MaterialTheme.typography.bodyMedium,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f, fill = false)
                    .padding(horizontal = 4.dp),
            )
            if (isWire) {
                RouteToggleIconButton(
                    icon = NetloomIcons.FingerDraw,
                    description = tr("Draw with a finger too"),
                    checked = state.fingerDrawing,
                    onClick = onToggleFinger,
                )
            }
            val closeLabel = tr("Close")
            NamedIconButton(
                name = closeLabel,
                onClick = onClose,
                modifier = Modifier.size(36.dp),
            ) {
                Icon(
                    imageVector = NetloomIcons.Close,
                    contentDescription = closeLabel,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.size(18.dp),
                )
            }
        }
    }
}

/** Dialog for adding a local, global or hierarchical label at a snapped schematic point. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun AddLabelDialog(
    pending: PendingSchematicLabel,
    initialKind: Int,
    initialAngle: Int,
    canEdit: Boolean,
    onAdd: (text: String, kind: Int, angle: Int) -> Unit,
    onDismiss: () -> Unit,
) {
    var text by rememberSaveable(pending.point.x, pending.point.y, pending.initialText) {
        mutableStateOf(pending.initialText)
    }
    var kind by rememberSaveable(pending.point.x, pending.point.y) {
        mutableIntStateOf(initialKind)
    }
    var angle by rememberSaveable(pending.point.x, pending.point.y) {
        mutableIntStateOf(initialAngle)
    }
    val focusRequester = remember { FocusRequester() }
    val labelKinds = listOf(
        LabelKind.LOCAL to tr("Local label"),
        LabelKind.GLOBAL to tr("Global label"),
        LabelKind.HIERARCHICAL to tr("Hierarchical label"),
    )
    val labelDirections = listOf(
        0 to tr("Right"),
        90 to tr("Up"),
        180 to tr("Left"),
        270 to tr("Down"),
    )

    LaunchedEffect(pending.point.x, pending.point.y) {
        focusRequester.requestFocus()
    }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(tr("Add label")) },
        text = {
            Column(
                modifier = Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                OutlinedTextField(
                    value = text,
                    onValueChange = { text = it },
                    label = { Text(tr("Label text")) },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(
                        capitalization = KeyboardCapitalization.None,
                        autoCorrectEnabled = false,
                        imeAction = ImeAction.Done,
                    ),
                    keyboardActions = KeyboardActions(
                        onDone = {
                            if (text.isNotBlank() && canEdit) {
                                onAdd(text, kind, angle)
                            }
                        },
                    ),
                    modifier = Modifier
                        .fillMaxWidth()
                        .focusRequester(focusRequester),
                )

                Text(tr("Label type"), style = MaterialTheme.typography.labelLarge)
                SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
                    labelKinds.forEachIndexed { i, (value, label) ->
                        SegmentedButton(
                            selected = kind == value,
                            onClick = { kind = value },
                            shape = SegmentedButtonDefaults.itemShape(index = i, count = labelKinds.size),
                            icon = {},
                        ) {
                            Text(
                                text = label,
                                style = MaterialTheme.typography.labelSmall,
                                textAlign = TextAlign.Center,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                }

                Text(tr("Text direction"), style = MaterialTheme.typography.labelLarge)
                SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
                    labelDirections.forEachIndexed { i, (deg, label) ->
                        SegmentedButton(
                            selected = angle == deg,
                            onClick = { angle = deg },
                            shape = SegmentedButtonDefaults.itemShape(index = i, count = labelDirections.size),
                            icon = {},
                        ) {
                            Text(
                                text = label,
                                style = MaterialTheme.typography.labelSmall,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(
                onClick = { onAdd(text, kind, angle) },
                enabled = text.isNotBlank() && canEdit,
            ) {
                Text(tr("Add"))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(tr("Cancel"))
            }
        },
    )
}

/** Dialog for bulk-annotating symbol references across all sheets of the schematic. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun AnnotateDialog(
    initialOrder: Int,
    initialReset: Boolean,
    canEdit: Boolean,
    onAnnotate: (order: Int, reset: Boolean) -> Unit,
    onDismiss: () -> Unit,
) {
    var order by rememberSaveable { mutableIntStateOf(initialOrder) }
    var reset by rememberSaveable { mutableStateOf(initialReset) }
    val orders = listOf(
        0 to tr("By X position"),
        1 to tr("By Y position"),
    )
    val modes = listOf(
        false to tr("Keep existing references"),
        true to tr("Renumber all symbols"),
    )

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(tr("Annotate Schematic")) },
        text = {
            Column(
                modifier = Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                Text(
                    text = tr("Gives every symbol without a number (R?, U?) a reference, on all sheets."),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )

                Text(tr("Numbering order"), style = MaterialTheme.typography.labelLarge)
                SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
                    orders.forEachIndexed { i, (value, label) ->
                        SegmentedButton(
                            selected = order == value,
                            onClick = { order = value },
                            shape = SegmentedButtonDefaults.itemShape(index = i, count = orders.size),
                            icon = {},
                        ) {
                            Text(
                                text = label,
                                style = MaterialTheme.typography.labelSmall,
                                textAlign = TextAlign.Center,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                }

                SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
                    modes.forEachIndexed { i, (value, label) ->
                        SegmentedButton(
                            selected = reset == value,
                            onClick = { reset = value },
                            shape = SegmentedButtonDefaults.itemShape(index = i, count = modes.size),
                            icon = {},
                        ) {
                            Text(
                                text = label,
                                style = MaterialTheme.typography.labelSmall,
                                textAlign = TextAlign.Center,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(
                onClick = { onAnnotate(order, reset) },
                enabled = canEdit,
            ) {
                Text(tr("Annotate"))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(tr("Cancel"))
            }
        },
    )
}

/** A size to choose from a menu, ticked when it is the one in use. */
@Composable
private fun SizeMenuItem(text: String, selected: Boolean, onClick: () -> Unit) {
    DropdownMenuItem(
        text = { Text(text) },
        trailingIcon = if (selected) {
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
        onClick = onClick,
    )
}

/**
 * Second floating bar under [EditBar] while drawing tracks, matching `RouteToolBar` in
 * `App/ToolViews.swift`: copper layer, track width (of a pair: with its gap), via preset, one track or
 * a pair, shove toggle, finger drawing, and live route status hint.
 */
@Composable
fun RouteToolBar(
    state: BoardUiState,
    isWide: Boolean,
    onSelectLayer: (Int) -> Unit,
    onSelectWidth: (Double) -> Unit,
    onSelectVia: (Double, Double) -> Unit,
    onSelectPairSize: (PairSize) -> Unit,
    onTogglePair: () -> Unit,
    onToggleShove: () -> Unit,
    onToggleFinger: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val copperSlots = state.copperSlots
    val currentSlot = copperSlots.firstOrNull { it.id == state.routeSettings.slot }
    var showLayerMenu by remember { mutableStateOf(false) }
    var showWidthMenu by remember { mutableStateOf(false) }
    var showViaMenu by remember { mutableStateOf(false) }

    val layerDesc = tr("Copper layer")
    val pair = state.routeSettings.pair
    val pairSize = state.routeSettings.pairSize
    val widthDesc = if (pair) tr("Pair width and gap") else tr("Track width")
    val viaDesc = tr("Via diameter and hole")

    Column(
        modifier = modifier.padding(horizontal = 8.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        Surface(
            shape = RoundedCornerShape(24.dp),
            color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.88f),
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.35f)),
            shadowElevation = 4.dp,
        ) {
            Row(
                modifier = Modifier
                    .scrollingTools()
                    .padding(horizontal = 10.dp, vertical = 2.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                // Copper layer picker
                Box {
                    Row(
                        modifier = Modifier
                            .clip(RoundedCornerShape(16.dp))
                            .clickable { showLayerMenu = true }
                            .semantics { contentDescription = layerDesc }
                            .padding(horizontal = 8.dp, vertical = 6.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(6.dp),
                    ) {
                        val dotColor = currentSlot?.let { Color(it.colorArgb).copy(alpha = 1f) } ?: Color.Gray
                        Box(
                            modifier = Modifier
                                .size(12.dp)
                                .clip(CircleShape)
                                .background(dotColor),
                        )
                        Text(
                            text = currentSlot?.title ?: "—",
                            style = MaterialTheme.typography.labelLarge,
                            fontWeight = FontWeight.SemiBold,
                        )
                    }

                    DropdownMenu(
                        expanded = showLayerMenu,
                        onDismissRequest = { showLayerMenu = false },
                    ) {
                        for (slot in copperSlots) {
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
                                trailingIcon = if (slot.id == state.routeSettings.slot) {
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
                                    onSelectLayer(slot.id)
                                },
                            )
                        }
                    }
                }

                // Track width picker
                Box {
                    Row(
                        modifier = Modifier
                            .clip(RoundedCornerShape(16.dp))
                            .clickable { showWidthMenu = true }
                            .semantics { contentDescription = widthDesc }
                            .padding(horizontal = 8.dp, vertical = 6.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(4.dp),
                    ) {
                        Icon(
                            imageVector = NetloomIcons.Track,
                            contentDescription = null,
                            modifier = Modifier.size(16.dp),
                        )
                        Text(
                            text = when {
                                !pair -> "${formatMillimetres(state.routeSettings.width)} mm"
                                pairSize == PairSize.OF_NET_CLASS -> tr("Net class")
                                else -> "${formatMillimetres(pairSize.width)}/${formatMillimetres(pairSize.gap)}"
                            },
                            style = MaterialTheme.typography.labelLarge.copy(fontFeatureSettings = "tnum"),
                        )
                    }

                    DropdownMenu(
                        expanded = showWidthMenu,
                        onDismissRequest = { showWidthMenu = false },
                    ) {
                        if (pair) {
                            for (size in listOf(PairSize.OF_NET_CLASS) + state.pairSizes) {
                                SizeMenuItem(
                                    text = if (size == PairSize.OF_NET_CLASS) {
                                        tr("From the net class")
                                    } else {
                                        "${formatMillimetres(size.width)} / ${formatMillimetres(size.gap)} mm"
                                    },
                                    selected = size == pairSize,
                                    onClick = {
                                        showWidthMenu = false
                                        onSelectPairSize(size)
                                    },
                                )
                            }
                        } else {
                            for (w in ROUTE_WIDTHS) {
                                SizeMenuItem(
                                    text = "${formatMillimetres(w)} mm",
                                    selected = w == state.routeSettings.width,
                                    onClick = {
                                        showWidthMenu = false
                                        onSelectWidth(w)
                                    },
                                )
                            }
                        }
                    }
                }

                // Via size / drill picker
                Box {
                    Row(
                        modifier = Modifier
                            .clip(RoundedCornerShape(16.dp))
                            .clickable { showViaMenu = true }
                            .semantics { contentDescription = viaDesc }
                            .padding(horizontal = 8.dp, vertical = 6.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(4.dp),
                    ) {
                        Icon(
                            imageVector = NetloomIcons.Via,
                            contentDescription = null,
                            modifier = Modifier.size(16.dp),
                        )
                        Text(
                            text = "${formatMillimetres(state.routeSettings.viaSize)}/${formatMillimetres(state.routeSettings.viaDrill)}",
                            style = MaterialTheme.typography.labelLarge.copy(fontFeatureSettings = "tnum"),
                        )
                    }

                    DropdownMenu(
                        expanded = showViaMenu,
                        onDismissRequest = { showViaMenu = false },
                    ) {
                        for ((size, drill) in ROUTE_VIAS) {
                            val selected = size == state.routeSettings.viaSize && drill == state.routeSettings.viaDrill
                            DropdownMenuItem(
                                text = { Text("${formatMillimetres(size)} / ${formatMillimetres(drill)} mm") },
                                trailingIcon = if (selected) {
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
                                    showViaMenu = false
                                    onSelectVia(size, drill)
                                },
                            )
                        }
                    }
                }

                RouteToggleIconButton(
                    icon = NetloomIcons.Equal,
                    description = tr("Draw both tracks of a pair"),
                    checked = pair,
                    onClick = onTogglePair,
                )

                // Push-and-shove toggle
                RouteToggleIconButton(
                    icon = NetloomIcons.Shove,
                    description = tr("Push other tracks aside"),
                    checked = state.routeSettings.shove,
                    onClick = onToggleShove,
                )

                // Finger drawing toggle
                RouteToggleIconButton(
                    icon = NetloomIcons.FingerDraw,
                    description = tr("Draw with a finger too"),
                    checked = state.fingerDrawing,
                    onClick = onToggleFinger,
                )

                // Inline route hint on wide screens
                val hint = state.routeHint
                if (isWide && hint != null) {
                    Text(
                        text = hint,
                        style = MaterialTheme.typography.bodySmall,
                        color = if (state.routeHintIsProblem) {
                            MaterialTheme.colorScheme.error
                        } else {
                            MaterialTheme.colorScheme.onSurfaceVariant
                        },
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier
                            .widthIn(max = 320.dp)
                            .padding(horizontal = 4.dp),
                    )
                }
            }
        }

        // Compact route hint pill below the bar on narrow phones
        val hint = state.routeHint
        if (!isWide && hint != null) {
            Surface(
                shape = RoundedCornerShape(16.dp),
                color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.88f),
                border = BorderStroke(
                    1.dp,
                    if (state.routeHintIsProblem) {
                        MaterialTheme.colorScheme.error.copy(alpha = 0.5f)
                    } else {
                        MaterialTheme.colorScheme.outlineVariant
                    },
                ),
                shadowElevation = 2.dp,
            ) {
                Text(
                    text = hint,
                    style = MaterialTheme.typography.bodySmall,
                    color = if (state.routeHintIsProblem) {
                        MaterialTheme.colorScheme.error
                    } else {
                        MaterialTheme.colorScheme.onSurfaceVariant
                    },
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.padding(horizontal = 12.dp, vertical = 4.dp),
                )
            }
        }
    }
}

@Composable
private fun RouteToggleIconButton(
    icon: ImageVector,
    description: String,
    checked: Boolean,
    onClick: () -> Unit,
) {
    NamedIconButton(
        name = description,
        onClick = onClick,
        modifier = Modifier.size(36.dp),
    ) {
        Box(
            modifier = Modifier
                .size(32.dp)
                .clip(CircleShape)
                .background(
                    if (checked) MaterialTheme.colorScheme.primaryContainer else Color.Transparent,
                ),
            contentAlignment = Alignment.Center,
        ) {
            Icon(
                imageVector = icon,
                contentDescription = description,
                tint = if (checked) {
                    MaterialTheme.colorScheme.primary
                } else {
                    MaterialTheme.colorScheme.onSurfaceVariant
                },
                modifier = Modifier.size(18.dp),
            )
        }
    }
}

/** The select tool and the clipboard buttons both edit bars share. */
@Composable
private fun SelectAndClipboardButtons(
    state: BoardUiState,
    buttonWidth: Dp,
    buttonHeight: Dp,
    iconSize: Dp,
    onToggleSelectTool: () -> Unit,
    onCopy: () -> Unit,
    onPaste: () -> Unit,
) {
    val selectLabel = if (state.selectTool) tr("Stop selecting several items") else tr("Select several items")
    NamedIconButton(
        name = selectLabel,
        onClick = onToggleSelectTool,
        enabled = state.canEdit || state.selectTool,
        modifier = Modifier.size(width = buttonWidth, height = buttonHeight),
    ) {
        Box(
            modifier = Modifier
                .size(buttonHeight - 6.dp)
                .clip(CircleShape)
                .background(if (state.selectTool) MaterialTheme.colorScheme.primaryContainer else Color.Transparent),
            contentAlignment = Alignment.Center,
        ) {
            Icon(
                imageVector = NetloomIcons.SelectArea,
                contentDescription = selectLabel,
                tint = when {
                    state.selectTool -> MaterialTheme.colorScheme.primary
                    state.canEdit -> MaterialTheme.colorScheme.onSurface
                    else -> MaterialTheme.colorScheme.onSurface.copy(alpha = 0.38f)
                },
                modifier = Modifier.size(iconSize),
            )
        }
    }
    EditBarButton(
        icon = NetloomIcons.Copy,
        description = tr("Copy"),
        enabled = state.canCopy,
        buttonWidth = buttonWidth,
        buttonHeight = buttonHeight,
        iconSize = iconSize,
        onClick = onCopy,
    )
    EditBarButton(
        icon = NetloomIcons.Paste,
        description = tr("Paste"),
        enabled = state.canEdit,
        buttonWidth = buttonWidth,
        buttonHeight = buttonHeight,
        iconSize = iconSize,
        onClick = onPaste,
    )
}

@Composable
private fun EditBarButton(
    icon: ImageVector,
    description: String,
    enabled: Boolean,
    buttonWidth: Dp,
    buttonHeight: Dp,
    iconSize: Dp,
    destructive: Boolean = false,
    onClick: () -> Unit,
) {
    NamedIconButton(
        name = description,
        onClick = onClick,
        enabled = enabled,
        modifier = Modifier.size(width = buttonWidth, height = buttonHeight),
    ) {
        Icon(
            imageVector = icon,
            contentDescription = description,
            tint = when {
                !enabled -> MaterialTheme.colorScheme.onSurface.copy(alpha = 0.38f)
                destructive -> MaterialTheme.colorScheme.error
                else -> MaterialTheme.colorScheme.onSurface
            },
            modifier = Modifier.size(iconSize),
        )
    }
}

@Composable
private fun BarDivider(horizontalPadding: Dp = 3.dp) {
    VerticalDivider(
        modifier = Modifier
            .height(22.dp)
            .padding(horizontal = horizontalPadding),
    )
}

// ---- Edit panels (side sheet on wide screens, modal bottom sheet on narrow screens) ---------

@Composable
fun FieldEditPanel(
    state: BoardUiState,
    onApply: (String, String, String?) -> Unit,
    onChooseFootprint: () -> Unit,
    onPickedFootprintUsed: () -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val fp = state.editFootprint
    val board = state.board
    val isSchematic = board?.isSchematic == true
    val entry = fp?.let { board?.footprints?.getOrNull(it) }
    var reference by rememberSaveable(fp) { mutableStateOf(entry?.reference.orEmpty()) }
    var value by rememberSaveable(fp) { mutableStateOf(entry?.value.orEmpty()) }
    var footprint by rememberSaveable(fp) {
        mutableStateOf(if (isSchematic && fp != null) board?.symbolField(fp, "Footprint").orEmpty() else "")
    }
    var loaded by rememberSaveable(fp) { mutableStateOf(entry != null) }

    LaunchedEffect(entry) {
        if (!loaded && entry != null && fp != null) {
            loaded = true
            reference = entry.reference
            value = entry.value
            if (isSchematic) {
                footprint = board?.symbolField(fp, "Footprint").orEmpty()
            }
        }
    }

    // a footprint picked in the library browser
    LaunchedEffect(state.pickedFootprint) {
        state.pickedFootprint?.let {
            footprint = it
            onPickedFootprintUsed()
        }
    }

    Column(modifier = modifier.fillMaxWidth()) {
        EditSheetHeader(
            title = if (isSchematic) tr("Symbol fields") else tr("Reference and value"),
            canApply = reference.trim().isNotEmpty(),
            onCancel = onDismiss,
            onApply = {
                onApply(reference, value, if (isSchematic) footprint.trim() else null)
                onDismiss()
            },
        )
        HorizontalDivider()

        Column(
            modifier = Modifier
                .fillMaxWidth()
                .verticalScroll(rememberScrollState())
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            OutlinedTextField(
                value = reference,
                onValueChange = { reference = it },
                label = { Text(tr("Reference (e.g. R12)")) },
                singleLine = true,
                keyboardOptions = KeyboardOptions(
                    capitalization = KeyboardCapitalization.Characters,
                    autoCorrectEnabled = false,
                ),
                modifier = Modifier.fillMaxWidth(),
            )

            OutlinedTextField(
                value = value,
                onValueChange = { value = it },
                label = { Text(tr("Value (e.g. 10k)")) },
                singleLine = true,
                keyboardOptions = KeyboardOptions(autoCorrectEnabled = false),
                modifier = Modifier.fillMaxWidth(),
            )

            Text(
                text = tr("Text position and size stay the same; only the text changes."),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )

            if (isSchematic) {
                Text(tr("Footprint"), style = MaterialTheme.typography.labelLarge)
                OutlinedTextField(
                    value = footprint,
                    onValueChange = { footprint = it },
                    label = { Text(tr("Library:Footprint (empty for none)")) },
                    singleLine = true,
                    textStyle = LocalTextStyle.current.copy(fontFamily = FontFamily.Monospace),
                    keyboardOptions = KeyboardOptions(
                        capitalization = KeyboardCapitalization.None,
                        autoCorrectEnabled = false,
                    ),
                    modifier = Modifier.fillMaxWidth(),
                )
                OutlinedButton(onClick = onChooseFootprint) {
                    Text(tr("Choose from library"))
                }
                Text(
                    text = tr("All units of the part get the same footprint; Update PCB from schematic places it."),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun TrackWidthPanel(
    state: BoardUiState,
    onApply: (Double) -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val item = state.selection?.item
    val initialWidth = remember(item, state.board) {
        if (item != null && state.board != null) {
            val w = state.board.trackWidth(item)
            if (w > 0.0) formatMillimetres(w) else ""
        } else {
            ""
        }
    }
    var text by rememberSaveable(item?.type, item?.index) { mutableStateOf(initialWidth) }
    val parsed = parseMillimetres(text)

    Column(modifier = modifier.fillMaxWidth()) {
        EditSheetHeader(
            title = tr("Track width"),
            canApply = parsed != null,
            onCancel = onDismiss,
            onApply = {
                if (parsed != null) {
                    onApply(parsed)
                }
                onDismiss()
            },
        )
        HorizontalDivider()

        Column(
            modifier = Modifier
                .fillMaxWidth()
                .verticalScroll(rememberScrollState())
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            OutlinedTextField(
                value = text,
                onValueChange = { text = it },
                label = { Text(tr("Width")) },
                suffix = { Text("mm") },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                modifier = Modifier.fillMaxWidth(),
            )

            Text(
                text = tr("Only the selected track segment changes. Copper zone fills are not recalculated automatically; use Fill zones to update them."),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )

            Text(
                text = tr("Presets"),
                style = MaterialTheme.typography.labelLarge,
                color = MaterialTheme.colorScheme.primary,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.padding(top = 4.dp),
            )

            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                for (preset in ROUTE_WIDTHS) {
                    val label = formatMillimetres(preset)
                    OutlinedButton(
                        onClick = { text = label },
                        contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp),
                    ) {
                        Text(label)
                    }
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun ViaPanel(
    state: BoardUiState,
    onApply: (Double, Double) -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val item = state.selection?.item
    val geom = remember(item, state.board) {
        if (item != null && item.itemType == ItemType.VIA && state.board != null) {
            state.board.viaGeometry(item.index)
        } else {
            null
        }
    }
    var sizeText by rememberSaveable(item?.type, item?.index) {
        mutableStateOf(geom?.let { formatMillimetres(it.size) }.orEmpty())
    }
    var drillText by rememberSaveable(item?.type, item?.index) {
        mutableStateOf(geom?.let { formatMillimetres(it.drill) }.orEmpty())
    }

    val parsedSize = parseMillimetres(sizeText)
    val parsedDrill = parseMillimetres(drillText)
    val valid = parsedSize != null && parsedDrill != null && parsedDrill < parsedSize

    Column(modifier = modifier.fillMaxWidth()) {
        EditSheetHeader(
            title = tr("Via"),
            canApply = valid,
            onCancel = onDismiss,
            onApply = {
                if (parsedSize != null && parsedDrill != null && parsedDrill < parsedSize) {
                    onApply(parsedSize, parsedDrill)
                }
                onDismiss()
            },
        )
        HorizontalDivider()

        Column(
            modifier = Modifier
                .fillMaxWidth()
                .verticalScroll(rememberScrollState())
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            OutlinedTextField(
                value = sizeText,
                onValueChange = { sizeText = it },
                label = { Text(tr("Diameter")) },
                suffix = { Text("mm") },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                modifier = Modifier.fillMaxWidth(),
            )

            OutlinedTextField(
                value = drillText,
                onValueChange = { drillText = it },
                label = { Text(tr("Hole")) },
                suffix = { Text("mm") },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                modifier = Modifier.fillMaxWidth(),
            )

            val showErrorHint = !valid && sizeText.isNotEmpty()
            Text(
                text = if (showErrorHint) {
                    tr("The hole must be smaller than the via diameter — check the values.")
                } else {
                    tr("The hole must be smaller than the via diameter.")
                },
                style = MaterialTheme.typography.bodySmall,
                color = if (showErrorHint) {
                    MaterialTheme.colorScheme.error
                } else {
                    MaterialTheme.colorScheme.onSurfaceVariant
                },
            )

            Text(
                text = tr("Presets"),
                style = MaterialTheme.typography.labelLarge,
                color = MaterialTheme.colorScheme.primary,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.padding(top = 4.dp),
            )

            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                for ((size, drill) in ROUTE_VIAS) {
                    val s = formatMillimetres(size)
                    val d = formatMillimetres(drill)
                    OutlinedButton(
                        onClick = {
                            sizeText = s
                            drillText = d
                        },
                        contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp),
                    ) {
                        Text("$s / $d")
                    }
                }
            }
        }
    }
}

@Composable
private fun EditSheetHeader(
    title: String,
    canApply: Boolean,
    onCancel: () -> Unit,
    onApply: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 8.dp, vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        TextButton(onClick = onCancel) {
            Text(tr("Cancel"))
        }
        Text(
            text = title,
            style = MaterialTheme.typography.titleMedium,
            fontWeight = FontWeight.SemiBold,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier
                .weight(1f)
                .padding(horizontal = 8.dp),
        )
        TextButton(
            onClick = onApply,
            enabled = canApply,
        ) {
            Text(tr("Apply"))
        }
    }
}

// ---- Floating toast with optional Undo action -----------------------------------------------

@Composable
fun ToastView(
    toast: Toast,
    canUndo: Boolean,
    canEdit: Boolean,
    onUndo: () -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Surface(
        modifier = modifier
            .widthIn(max = 560.dp)
            .clickable(onClick = onDismiss),
        shape = RoundedCornerShape(28.dp),
        color = MaterialTheme.colorScheme.surface.copy(alpha = 0.97f),
        border = BorderStroke(
            width = 1.dp,
            color = if (toast.isError) {
                NetloomWarningOrange.copy(alpha = 0.7f)
            } else {
                MaterialTheme.colorScheme.outlineVariant
            },
        ),
        shadowElevation = 6.dp,
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            Icon(
                imageVector = if (toast.isError) NetloomIcons.Warning else NetloomIcons.CheckCircle,
                contentDescription = null,
                tint = if (toast.isError) NetloomWarningOrange else ToastSuccessGreen,
                modifier = Modifier.size(20.dp),
            )

            Text(
                text = toast.text,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 3,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f, fill = false),
            )

            if (toast.offersUndo && canUndo) {
                TextButton(
                    onClick = {
                        onDismiss()
                        onUndo()
                    },
                    enabled = canEdit,
                    contentPadding = PaddingValues(horizontal = 8.dp, vertical = 4.dp),
                ) {
                    Text(
                        text = tr("Undo"),
                        fontWeight = FontWeight.SemiBold,
                    )
                }
            }
        }
    }
}
