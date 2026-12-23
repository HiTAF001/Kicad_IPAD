// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.core.InfoRow
import io.github.hitaf001.netloom.core.ItemType
import io.github.hitaf001.netloom.core.Selection
import io.github.hitaf001.netloom.tr

/**
 * Floating card describing the selected item, with net highlight, focus, schematic navigation
 * and overlapping-item cycling, matching `App/SelectionCard.swift`.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun SelectionCard(
    state: BoardUiState,
    selection: Selection,
    isWide: Boolean,
    onClose: () -> Unit,
    onToggleHighlightNet: () -> Unit,
    onFocus: () -> Unit,
    onOpenSheet: (Int) -> Unit,
    onShowNetOnSheet: (Int) -> Unit,
    onNextCandidate: () -> Unit,
    onEditZoneProperties: () -> Unit,
    canEditText: Boolean = false,
    canEditShape: Boolean = false,
    onEditTextProperties: () -> Unit = {},
    onEditShapeProperties: () -> Unit = {},
    modifier: Modifier = Modifier,
    onShowInOtherView: () -> Unit = {},
    extraActions: @Composable (PaddingValues) -> Unit = {},
) {
    val hasNet = selection.item.net > 0
    val isNetOnly = selection.item.itemType == ItemType.NOTHING
    val showsNetSection = state.highlightWholeNet && !isNetOnly && selection.netInfo != null
    val otherSheets = state.selectedNetOtherSheets
    val sheetTarget = state.selectedSheetTarget
    val rootSheetLabel = tr("Root sheet")
    var showOtherSheetsMenu by remember { mutableStateOf(false) }

    val cardModifier = if (isWide) {
        modifier.widthIn(max = 380.dp)
    } else {
        modifier.fillMaxWidth()
    }

    Surface(
        modifier = cardModifier,
        shape = RoundedCornerShape(16.dp),
        color = MaterialTheme.colorScheme.surface.copy(alpha = 0.97f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant),
        shadowElevation = 8.dp,
    ) {
        Column(modifier = Modifier.fillMaxWidth()) {
            // Header
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(start = 14.dp, end = 4.dp, top = 8.dp, bottom = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                Icon(
                    imageVector = itemIcon(selection.item.itemType),
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(22.dp),
                )
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = selection.info.title.ifEmpty { tr("Selection") },
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        text = itemKindName(selection.item.itemType),
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                val closeLabel = tr("Close")
                NamedIconButton(name = closeLabel, onClick = onClose) {
                    Icon(
                        imageVector = NetloomIcons.Close,
                        contentDescription = closeLabel,
                    )
                }
            }

            HorizontalDivider()

            // Details rows (scrollable when long)
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false)
                    .heightIn(max = if (isWide) 360.dp else 236.dp)
                    .verticalScroll(rememberScrollState())
                    .padding(horizontal = 14.dp, vertical = 10.dp),
                verticalArrangement = Arrangement.spacedBy(4.dp),
            ) {
                for (row in selection.info.rows) {
                    InfoKeyValueRow(row = row)
                }

                if (showsNetSection && selection.netInfo != null) {
                    HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))
                    Text(
                        text = tr("Net: %@", selection.netInfo.title),
                        style = MaterialTheme.typography.titleSmall,
                        fontWeight = FontWeight.SemiBold,
                    )
                    for (row in selection.netInfo.rows) {
                        InfoKeyValueRow(row = row)
                    }
                }
            }

            HorizontalDivider()

            // Actions
            FlowRow(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 12.dp, vertical = 8.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                val buttonPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp)

                if (hasNet && !isNetOnly) {
                    OutlinedButton(
                        onClick = onToggleHighlightNet,
                        contentPadding = buttonPadding,
                    ) {
                        Icon(
                            imageVector = if (state.highlightWholeNet) {
                                NetloomIcons.Scope
                            } else {
                                NetloomIcons.NetHighlight
                            },
                            contentDescription = null,
                            modifier = Modifier.size(18.dp),
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        Text(
                            text = if (state.highlightWholeNet) {
                                tr("Highlight item")
                            } else {
                                tr("Highlight net")
                            },
                        )
                    }
                }

                OutlinedButton(
                    onClick = onFocus,
                    contentPadding = buttonPadding,
                ) {
                    Icon(
                        imageVector = NetloomIcons.Focus,
                        contentDescription = null,
                        modifier = Modifier.size(18.dp),
                    )
                    Spacer(modifier = Modifier.width(6.dp))
                    Text(tr("Focus"))
                }

                if (state.selectedEditableZone != null && state.canEdit) {
                    OutlinedButton(
                        onClick = onEditZoneProperties,
                        contentPadding = buttonPadding,
                    ) {
                        Icon(
                            imageVector = NetloomIcons.Zone,
                            contentDescription = null,
                            modifier = Modifier.size(18.dp),
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        Text(tr("Zone properties"))
                    }
                }

                if (canEditText) {
                    OutlinedButton(
                        onClick = onEditTextProperties,
                        contentPadding = buttonPadding,
                    ) {
                        Icon(
                            imageVector = NetloomIcons.TextIcon,
                            contentDescription = null,
                            modifier = Modifier.size(18.dp),
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        Text(tr("Text properties"))
                    }
                }

                if (canEditShape) {
                    OutlinedButton(
                        onClick = onEditShapeProperties,
                        contentPadding = buttonPadding,
                    ) {
                        Icon(
                            imageVector = NetloomIcons.Graphic,
                            contentDescription = null,
                            modifier = Modifier.size(18.dp),
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        Text(tr("Shape properties"))
                    }
                }

                extraActions(buttonPadding)

                if (sheetTarget != null) {
                    Button(
                        onClick = { onOpenSheet(sheetTarget) },
                        contentPadding = buttonPadding,
                    ) {
                        Icon(
                            imageVector = NetloomIcons.OpenSheet,
                            contentDescription = null,
                            modifier = Modifier.size(18.dp),
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        Text(tr("Open sheet"))
                    }
                }

                if (otherSheets.isNotEmpty()) {
                    Box {
                        OutlinedButton(
                            onClick = { showOtherSheetsMenu = true },
                            contentPadding = buttonPadding,
                        ) {
                            Icon(
                                imageVector = NetloomIcons.Sheets,
                                contentDescription = null,
                                modifier = Modifier.size(18.dp),
                            )
                            Spacer(modifier = Modifier.width(6.dp))
                            Text(tr("Other sheets"))
                        }
                        DropdownMenu(
                            expanded = showOtherSheetsMenu,
                            onDismissRequest = { showOtherSheetsMenu = false },
                        ) {
                            for (sheet in otherSheets) {
                                val title = sheet.displayTitle(rootSheetLabel)
                                val label = if (sheet.page.isEmpty()) title else "$title (${sheet.page})"
                                DropdownMenuItem(
                                    text = { Text(label) },
                                    onClick = {
                                        showOtherSheetsMenu = false
                                        onShowNetOnSheet(sheet.id)
                                    },
                                )
                            }
                        }
                    }
                }

                if (state.canShowInOtherView) {
                    ShowInOtherViewButton(state, buttonPadding, onShowInOtherView)
                }

                if (selection.candidates.size > 1) {
                    val underneathLabel = tr("Item underneath")
                    OutlinedButton(
                        onClick = onNextCandidate,
                        contentPadding = buttonPadding,
                        modifier = Modifier.semantics {
                            contentDescription = underneathLabel
                        },
                    ) {
                        Icon(
                            imageVector = NetloomIcons.ItemUnderneath,
                            contentDescription = null,
                            modifier = Modifier.size(18.dp),
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        Text("${selection.candidateIndex + 1}/${selection.candidates.size}")
                    }
                }
            }
        }
    }
}

/** "Show on board" / "Show in schematic": the same part in the other view of the project. */
@Composable
private fun ShowInOtherViewButton(state: BoardUiState, padding: PaddingValues, onClick: () -> Unit) {
    OutlinedButton(onClick = onClick, contentPadding = padding) {
        Icon(
            imageVector = if (state.isSchematicView) NetloomIcons.Cpu else NetloomIcons.Schematic,
            contentDescription = null,
            modifier = Modifier.size(18.dp),
        )
        Spacer(modifier = Modifier.width(6.dp))
        Text(if (state.isSchematicView) tr("Show on board") else tr("Show in schematic"))
    }
}

/** The card of several selected items: how many, and what can be done with them together. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun GroupCard(
    state: BoardUiState,
    isWide: Boolean,
    onClear: () -> Unit,
    onFocus: () -> Unit,
    onCopy: () -> Unit,
    onCut: () -> Unit,
    onShowInOtherView: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val count = state.multiSelection.size
    Surface(
        modifier = if (isWide) modifier.widthIn(max = 380.dp) else modifier.fillMaxWidth(),
        shape = RoundedCornerShape(16.dp),
        color = MaterialTheme.colorScheme.surface.copy(alpha = 0.97f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant),
        shadowElevation = 8.dp,
    ) {
        Column(modifier = Modifier.fillMaxWidth()) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(start = 14.dp, end = 4.dp, top = 8.dp, bottom = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                Icon(
                    imageVector = NetloomIcons.SelectArea,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(22.dp),
                )
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = tr("%lld items selected", count),
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                    )
                    Text(
                        text = groupSummary(state),
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                val clearLabel = tr("Select none")
                NamedIconButton(name = clearLabel, onClick = onClear) {
                    Icon(imageVector = NetloomIcons.Close, contentDescription = clearLabel)
                }
            }

            HorizontalDivider()

            FlowRow(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 12.dp, vertical = 8.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                val buttonPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp)
                OutlinedButton(onClick = onFocus, contentPadding = buttonPadding) {
                    Icon(imageVector = NetloomIcons.Focus, contentDescription = null, modifier = Modifier.size(18.dp))
                    Spacer(modifier = Modifier.width(6.dp))
                    Text(tr("Focus"))
                }
                if (state.editMode && state.canEdit) {
                    OutlinedButton(onClick = onCopy, contentPadding = buttonPadding) {
                        Icon(imageVector = NetloomIcons.Copy, contentDescription = null, modifier = Modifier.size(18.dp))
                        Spacer(modifier = Modifier.width(6.dp))
                        Text(tr("Copy"))
                    }
                    OutlinedButton(onClick = onCut, contentPadding = buttonPadding) {
                        Icon(imageVector = NetloomIcons.Cut, contentDescription = null, modifier = Modifier.size(18.dp))
                        Spacer(modifier = Modifier.width(6.dp))
                        Text(tr("Cut"))
                    }
                }
                if (state.canShowInOtherView) {
                    ShowInOtherViewButton(state, buttonPadding, onShowInOtherView)
                }
            }
        }
    }
}

/** "3 footprints, 2 tracks" style summary of a group. */
@Composable
private fun groupSummary(state: BoardUiState): String {
    val counts = state.multiSelection.groupingBy { it.itemType }.eachCount().entries.sortedByDescending { it.value }
    val parts = ArrayList<String>(counts.size)
    for ((type, n) in counts) {
        parts.add("${itemKindName(type)} × $n")
    }
    return parts.joinToString(", ")
}

@Composable
private fun InfoKeyValueRow(row: InfoRow) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        verticalAlignment = Alignment.Top,
    ) {
        Text(
            text = row.key,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.width(118.dp),
        )
        Text(
            text = row.value,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurface,
            modifier = Modifier.weight(1f),
        )
    }
}

/**
 * Floating bar shown at the top of the canvas while measuring, matching `MeasureBar` in
 * `App/SelectionCard.swift`.
 */
@Composable
fun MeasureBar(
    state: BoardUiState,
    onReset: () -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val summary = state.measurementSummary

    Surface(
        modifier = modifier.padding(horizontal = 12.dp, vertical = 10.dp),
        shape = RoundedCornerShape(28.dp),
        color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.88f),
        border = BorderStroke(1.dp, NetloomMeasureYellow.copy(alpha = 0.7f)),
        shadowElevation = 6.dp,
    ) {
        Row(
            modifier = Modifier.padding(start = 14.dp, end = 4.dp, top = 4.dp, bottom = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Icon(
                imageVector = NetloomIcons.Ruler,
                contentDescription = null,
                tint = NetloomWarningOrange,
                modifier = Modifier.size(20.dp),
            )

            Column(modifier = Modifier.weight(1f, fill = false)) {
                if (summary != null) {
                    Text(
                        text = summary,
                        style = MaterialTheme.typography.bodyMedium.copy(
                            fontWeight = FontWeight.SemiBold,
                            fontFeatureSettings = "tnum",
                        ),
                    )
                    if (state.measureSnapA || state.measureSnapB) {
                        Text(
                            text = tr("snapped to pad/via centre"),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                } else if (state.measureA != null) {
                    Text(
                        text = tr("Tap the second point"),
                        style = MaterialTheme.typography.bodyMedium,
                    )
                } else {
                    Text(
                        text = tr("Tap the first point to measure (snaps to pad and via centres)"),
                        style = MaterialTheme.typography.bodyMedium,
                    )
                }
            }

            val resetLabel = tr("Reset measurement")
            NamedIconButton(
                name = resetLabel,
                onClick = onReset,
                enabled = state.measureA != null,
            ) {
                Icon(
                    imageVector = NetloomIcons.Reset,
                    contentDescription = resetLabel,
                )
            }

            val closeLabel = tr("Close measurement")
            NamedIconButton(name = closeLabel, onClick = onClose) {
                Icon(
                    imageVector = NetloomIcons.Close,
                    contentDescription = closeLabel,
                )
            }
        }
    }
}

@Composable
private fun itemKindName(type: ItemType): String = when (type) {
    ItemType.PAD -> tr("Pad")
    ItemType.VIA -> tr("Via")
    ItemType.TRACK -> tr("Track")
    ItemType.ARC -> tr("Arc track")
    ItemType.FOOTPRINT -> tr("Footprint")
    ItemType.ZONE -> tr("Copper zone")
    ItemType.SHAPE -> tr("Graphic")
    ItemType.TEXT -> tr("Text")
    ItemType.NOTHING -> tr("Net")
    ItemType.SCH_SYMBOL -> tr("Symbol")
    ItemType.SCH_PIN -> tr("Pin")
    ItemType.SCH_WIRE -> tr("Wire")
    ItemType.SCH_JUNCTION -> tr("Junction")
    ItemType.SCH_LABEL -> tr("Label")
    ItemType.SCH_SHEET -> tr("Sheet")
    ItemType.SCH_NOTE -> tr("Note")
    ItemType.SCH_SHEET_PIN -> tr("Sheet pin")
}

private fun itemIcon(type: ItemType): ImageVector = when (type) {
    ItemType.PAD -> NetloomIcons.Pad
    ItemType.VIA -> NetloomIcons.Via
    ItemType.TRACK, ItemType.ARC -> NetloomIcons.Track
    ItemType.FOOTPRINT -> NetloomIcons.Cpu
    ItemType.ZONE -> NetloomIcons.Zone
    ItemType.SHAPE -> NetloomIcons.Graphic
    ItemType.TEXT -> NetloomIcons.TextIcon
    ItemType.NOTHING -> NetloomIcons.NetHighlight
    ItemType.SCH_SYMBOL -> NetloomIcons.Cpu
    ItemType.SCH_PIN -> NetloomIcons.Pin
    ItemType.SCH_WIRE -> NetloomIcons.Track
    ItemType.SCH_JUNCTION -> NetloomIcons.Junction
    ItemType.SCH_LABEL -> NetloomIcons.LabelTag
    ItemType.SCH_SHEET -> NetloomIcons.Sheets
    ItemType.SCH_NOTE -> NetloomIcons.Note
    ItemType.SCH_SHEET_PIN -> NetloomIcons.SheetPin
}
