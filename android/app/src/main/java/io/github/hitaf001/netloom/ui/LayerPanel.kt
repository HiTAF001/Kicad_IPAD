// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.core.LayerKind
import io.github.hitaf001.netloom.core.LayerSlot
import io.github.hitaf001.netloom.core.ObjectCategory
import io.github.hitaf001.netloom.tr

private val COPPER_KINDS = setOf(LayerKind.COPPER)
private val TECHNICAL_KINDS = setOf(
    LayerKind.SILK,
    LayerKind.MASK,
    LayerKind.PASTE,
    LayerKind.ADHESIVE,
    LayerKind.FAB,
    LayerKind.COURTYARD,
)
private val OTHER_KINDS = setOf(LayerKind.EDGE, LayerKind.MARGIN, LayerKind.USER)

/**
 * Layer and object visibility panel, matching `App/LayerPanel.swift`.
 */
@Composable
fun LayerPanel(
    state: BoardUiState,
    onShowAllLayers: () -> Unit,
    onShowCopperOnly: () -> Unit,
    onShowSide: (Boolean) -> Unit,
    onSetFlipped: (Boolean) -> Unit,
    onSetSlotVisible: (LayerSlot, Boolean) -> Unit,
    onSetCategoryShown: (ObjectCategory, Boolean) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val board = state.board

    Column(modifier = modifier.fillMaxWidth()) {
        PanelHeader(title = tr("Layers"), onClose = onClose)
        HorizontalDivider()

        if (board != null) {
            if (state.isSchematicView) {
                val schematicSlots = board.slots.filter { it.hasContent }
                LazyColumn(
                    contentPadding = PaddingValues(vertical = 8.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    item(key = "sch_all") {
                        QuickActionRow(
                            icon = NetloomIcons.Layers,
                            title = tr("All layers"),
                            onClick = onShowAllLayers,
                        )
                    }
                    item(key = "sch_header") {
                        SectionTitle(tr("Schematic layers"))
                    }
                    items(schematicSlots, key = { it.id }) { slot ->
                        LayerRow(
                            slot = slot,
                            checked = slot.id in state.visibleSlots,
                            onCheckedChange = { onSetSlotVisible(slot, it) },
                        )
                    }
                }
            } else {
                val copper = slotsOf(board.slots, COPPER_KINDS, includeEmpty = true)
                val technical = slotsOf(board.slots, TECHNICAL_KINDS, includeEmpty = false)
                val other = slotsOf(board.slots, OTHER_KINDS, includeEmpty = false)

                LazyColumn(
                    contentPadding = PaddingValues(vertical = 8.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    item(key = "quick_header") {
                        SectionTitle(tr("Quick select"))
                    }
                    item(key = "quick_all") {
                        QuickActionRow(NetloomIcons.Layers, tr("All layers"), onShowAllLayers)
                    }
                    item(key = "quick_copper") {
                        QuickActionRow(NetloomIcons.Copper, tr("Copper only"), onShowCopperOnly)
                    }
                    item(key = "quick_front") {
                        QuickActionRow(NetloomIcons.FlipTop, tr("Front side only")) { onShowSide(true) }
                    }
                    item(key = "quick_back") {
                        QuickActionRow(NetloomIcons.FlipBottom, tr("Back side only")) { onShowSide(false) }
                    }
                    item(key = "quick_flip") {
                        ToggleRow(
                            icon = NetloomIcons.FlipMirror,
                            title = tr("Bottom view"),
                            checked = state.flipped,
                            onCheckedChange = onSetFlipped,
                        )
                    }

                    item(key = "objects_header") {
                        SectionTitle(tr("Objects"))
                    }
                    items(ObjectCategory.entries, key = { "cat_${it.name}" }) { category ->
                        val shown = category.kinds.none { it in state.hiddenKinds }
                        ToggleRow(
                            icon = categoryIcon(category),
                            title = categoryTitle(category),
                            checked = shown,
                            onCheckedChange = { onSetCategoryShown(category, it) },
                        )
                    }

                    if (copper.isNotEmpty()) {
                        item(key = "copper_header") { SectionTitle(tr("Copper layers")) }
                        items(copper, key = { "c_${it.id}" }) { slot ->
                            LayerRow(
                                slot = slot,
                                checked = slot.id in state.visibleSlots,
                                onCheckedChange = { onSetSlotVisible(slot, it) },
                            )
                        }
                    }

                    if (technical.isNotEmpty()) {
                        item(key = "tech_header") { SectionTitle(tr("Technical layers")) }
                        items(technical, key = { "t_${it.id}" }) { slot ->
                            LayerRow(
                                slot = slot,
                                checked = slot.id in state.visibleSlots,
                                onCheckedChange = { onSetSlotVisible(slot, it) },
                            )
                        }
                    }

                    if (other.isNotEmpty()) {
                        item(key = "other_header") { SectionTitle(tr("Edge and user layers")) }
                        items(other, key = { "o_${it.id}" }) { slot ->
                            LayerRow(
                                slot = slot,
                                checked = slot.id in state.visibleSlots,
                                onCheckedChange = { onSetSlotVisible(slot, it) },
                            )
                        }
                    }
                }
            }
        }
    }
}

private fun slotsOf(
    all: List<LayerSlot>,
    kinds: Set<LayerKind>,
    includeEmpty: Boolean,
): List<LayerSlot> = all
    .filter { it.kind in kinds && (includeEmpty || it.hasContent) }
    .sortedByDescending { it.sortFront }

@Composable
private fun categoryTitle(category: ObjectCategory): String = when (category) {
    ObjectCategory.TRACKS -> tr("Tracks")
    ObjectCategory.VIAS -> tr("Vias")
    ObjectCategory.PADS -> tr("Pads")
    ObjectCategory.ZONES -> tr("Copper zones")
    ObjectCategory.GRAPHICS -> tr("Graphics")
    ObjectCategory.TEXTS -> tr("Texts")
    ObjectCategory.HOLES -> tr("Holes")
    ObjectCategory.LABELS -> tr("Pad numbers and net names")
    ObjectCategory.RATSNEST -> tr("Unconnected (ratsnest)")
}

private fun categoryIcon(category: ObjectCategory): ImageVector = when (category) {
    ObjectCategory.TRACKS -> NetloomIcons.Track
    ObjectCategory.VIAS -> NetloomIcons.Via
    ObjectCategory.PADS -> NetloomIcons.Pad
    ObjectCategory.ZONES -> NetloomIcons.Zone
    ObjectCategory.GRAPHICS -> NetloomIcons.Graphic
    ObjectCategory.TEXTS -> NetloomIcons.TextIcon
    ObjectCategory.HOLES -> NetloomIcons.Hole
    ObjectCategory.LABELS -> NetloomIcons.LabelTag
    ObjectCategory.RATSNEST -> NetloomIcons.Ratsnest
}

@Composable
internal fun PanelHeader(title: String, onClose: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(start = 16.dp, end = 4.dp, top = 6.dp, bottom = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = title,
            style = MaterialTheme.typography.titleMedium,
            fontWeight = FontWeight.SemiBold,
            modifier = Modifier.weight(1f),
        )
        val closeLabel = tr("Close")
        NamedIconButton(name = closeLabel, onClick = onClose) {
            Icon(
                imageVector = NetloomIcons.Close,
                contentDescription = closeLabel,
            )
        }
    }
}

@Composable
internal fun SectionTitle(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        color = MaterialTheme.colorScheme.primary,
        fontWeight = FontWeight.SemiBold,
        modifier = Modifier.padding(start = 16.dp, end = 16.dp, top = 14.dp, bottom = 6.dp),
    )
}

@Composable
private fun QuickActionRow(
    icon: ImageVector,
    title: String,
    onClick: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp)
            .clickable(onClick = onClick)
            .padding(horizontal = 16.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Icon(
            imageVector = icon,
            contentDescription = null,
            tint = MaterialTheme.colorScheme.primary,
            modifier = Modifier.size(20.dp),
        )
        Spacer(modifier = Modifier.width(14.dp))
        Text(
            text = title,
            style = MaterialTheme.typography.bodyLarge,
            color = MaterialTheme.colorScheme.primary,
        )
    }
}

@Composable
private fun ToggleRow(
    icon: ImageVector,
    title: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp)
            .clickable { onCheckedChange(!checked) }
            .padding(horizontal = 16.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Icon(
            imageVector = icon,
            contentDescription = null,
            tint = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.size(20.dp),
        )
        Spacer(modifier = Modifier.width(14.dp))
        Text(
            text = title,
            style = MaterialTheme.typography.bodyLarge,
            modifier = Modifier.weight(1f),
        )
        Switch(checked = checked, onCheckedChange = onCheckedChange)
    }
}

@Composable
private fun LayerRow(
    slot: LayerSlot,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
) {
    val rawColor = Color(slot.colorArgb)
    val swatchColor = rawColor.copy(alpha = rawColor.alpha.coerceAtLeast(0.5f))

    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp)
            .clickable { onCheckedChange(!checked) }
            .padding(horizontal = 16.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Box(
            modifier = Modifier
                .size(22.dp)
                .clip(RoundedCornerShape(4.dp))
                .background(swatchColor)
                .border(
                    width = 1.dp,
                    color = MaterialTheme.colorScheme.outline.copy(alpha = 0.45f),
                    shape = RoundedCornerShape(4.dp),
                ),
        )

        Column(modifier = Modifier.weight(1f)) {
            Text(
                text = slot.title,
                style = MaterialTheme.typography.bodyLarge,
                color = if (slot.hasContent) {
                    MaterialTheme.colorScheme.onSurface
                } else {
                    MaterialTheme.colorScheme.onSurfaceVariant
                },
            )
            val sub = slot.subtitle
            if (sub != null) {
                Text(
                    text = sub,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }

        Switch(checked = checked, onCheckedChange = onCheckedChange)
    }
}
