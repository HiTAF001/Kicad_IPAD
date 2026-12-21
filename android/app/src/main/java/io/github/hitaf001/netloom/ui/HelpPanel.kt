// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.R
import io.github.hitaf001.netloom.core.ModelPack
import io.github.hitaf001.netloom.core.NativeCore
import io.github.hitaf001.netloom.tr

/**
 * Viewer help and about panel, matching `HelpView` in `App/ContentView.swift` for Phase 1 features.
 */
@Composable
fun HelpPanel(
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val coreVersion = remember { NativeCore.coreVersion() }
    val context = LocalContext.current
    val hasModels = remember { ModelPack.handle(context) != 0L }

    Column(modifier = modifier.fillMaxWidth()) {
        PanelHeader(title = tr("Help"), onClose = onClose)
        HorizontalDivider()

        LazyColumn(
            contentPadding = PaddingValues(bottom = 24.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            item(key = "gestures") {
                SectionTitle(tr("Gestures"))
                HelpRow(
                    icon = NetloomIcons.GestureDrag,
                    title = tr("Drag with one or two fingers"),
                    detail = tr("Pans the board"),
                )
                HelpRow(
                    icon = NetloomIcons.Fit,
                    title = tr("Pinch"),
                    detail = tr("Zooms in and out"),
                )
                HelpRow(
                    icon = NetloomIcons.GestureTap,
                    title = tr("Double tap"),
                    detail = tr("Zooms in 2× where you tap"),
                )
                HelpRow(
                    icon = NetloomIcons.Fit,
                    title = tr("Two-finger tap"),
                    detail = tr("Fits the board to the screen"),
                )
                HelpRow(
                    icon = NetloomIcons.Scope,
                    title = tr("Tap"),
                    detail = tr("Selects an item (pad, via, track, footprint, zone…) and shows its details"),
                )
                HelpRow(
                    icon = NetloomIcons.ItemUnderneath,
                    title = tr("Tap the same spot again"),
                    detail = tr("Steps through overlapping items"),
                )
                HelpRow(
                    icon = NetloomIcons.MouseWheel,
                    title = tr("Mouse wheel"),
                    detail = tr("Zooms in and out"),
                )
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 8.dp),
                    horizontalArrangement = Arrangement.spacedBy(14.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Icon(
                        imageVector = NetloomIcons.Info,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.primary,
                        modifier = Modifier.size(22.dp),
                    )
                    Text(
                        text = tr("Touch and hold a button to see its name"),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }

            item(key = "tools") {
                SectionTitle(tr("Tools"))
                HelpRow(
                    icon = NetloomIcons.NetHighlight,
                    title = tr("Highlight net"),
                    detail = tr("Brightens everything on the selected item's net and dims the rest"),
                )
                HelpRow(
                    icon = NetloomIcons.Search,
                    title = tr("Search"),
                    detail = tr("Finds a footprint (R12, U3, 10k) or net (GND, SDA) and goes there"),
                )
                HelpRow(
                    icon = NetloomIcons.Ruler,
                    title = tr("Measure"),
                    detail = tr("Tap two points: distance, ΔX, ΔY and angle. Snaps to pad/via centres"),
                )
                HelpRow(
                    icon = NetloomIcons.LabelTag,
                    title = tr("Pad and net names"),
                    detail = tr("Pad numbers and net names appear as you zoom in"),
                )
                HelpRow(
                    icon = NetloomIcons.Cube,
                    title = tr("3D view"),
                    detail = tr("Shows the board with its parts in 3D"),
                )
                HelpRow(
                    icon = NetloomIcons.RotateLeft,
                    title = tr("Gestures in the 3D view"),
                    detail = tr("One finger turns the board, two fingers move and zoom it"),
                )
                HelpRow(
                    icon = NetloomIcons.Folder,
                    title = tr("Viewing Gerber files"),
                    detail = tr(
                        "Open the Gerber and drill files of any CAD program (several at once, their folder or a ZIP) to look at them layer by layer before ordering",
                    ),
                )
                HelpRow(
                    icon = NetloomIcons.FolderOpen,
                    title = tr("Eagle files"),
                    detail = tr(
                        "Autodesk Eagle boards (.brd) and schematics (.sch, Eagle 6 and later) open for viewing; open their folder to switch between board and schematic",
                    ),
                )
            }

            item(key = "editing") {
                SectionTitle(tr("Editing"))
                HelpRow(
                    icon = NetloomIcons.Edit,
                    title = tr("Edit"),
                    detail = tr("Opens the edit bar. Tapping a pad selects its footprint"),
                )
                HelpRow(
                    icon = NetloomIcons.GestureDrag,
                    title = tr("Drag the selected footprint"),
                    detail = tr("Moves it and snaps it to the grid; dragging elsewhere pans the board"),
                )
                HelpRow(
                    icon = NetloomIcons.RotateLeft,
                    title = tr("Rotate"),
                    detail = tr("Rotates the footprint by 90°"),
                )
                HelpRow(
                    icon = NetloomIcons.Delete,
                    title = tr("Delete"),
                    detail = tr("Deletes a footprint, track, via, zone, graphic or text"),
                )
                HelpRow(
                    icon = NetloomIcons.TextFields,
                    title = tr("Reference / value, track width, via"),
                    detail = tr("Appear in the bar depending on the selection"),
                )
                HelpRow(
                    icon = NetloomIcons.Undo,
                    title = tr("Undo / Redo"),
                    detail = tr("Every edit can be undone"),
                )
                HelpRow(
                    icon = NetloomIcons.Save,
                    title = tr("Save"),
                    detail = tr("Writes the file back; only changed items are rewritten, the rest stays byte for byte the same"),
                )
                HelpRow(
                    icon = NetloomIcons.Ratsnest,
                    title = "Ratsnest",
                    detail = tr("Thin lines between unconnected pads; can be hidden in the Layers panel"),
                )
                Text(
                    text = tr("Copper zone fills are not recalculated automatically. After edits, use Fill zones in the edit bar."),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(horizontal = 16.dp, vertical = 6.dp),
                )
            }

            item(key = "routing") {
                SectionTitle(tr("Tracks, design check and fabrication"))
                HelpRow(
                    icon = NetloomIcons.DrawTrack,
                    title = tr("Draw tracks"),
                    detail = tr("In the edit bar. Draw with a stylus from a pad, via or track end: the line becomes a clean 45° track that locks onto the copper"),
                )
                HelpRow(
                    icon = NetloomIcons.Layers,
                    title = tr("Layer, width and via"),
                    detail = tr("Chosen in the drawing bar. Starting or ending on a track of another layer adds a via"),
                )
                HelpRow(
                    icon = NetloomIcons.HandStop,
                    title = tr("Shorts are refused"),
                    detail = tr("A track that would touch another net is not added; red rings show where"),
                )
                HelpRow(
                    icon = NetloomIcons.ShieldCheck,
                    title = tr("Design check"),
                    detail = tr("Clearances, shorts, holes, board edge, courtyards and missing connections, with the rules of the KiCad project file when available"),
                )
                HelpRow(
                    icon = NetloomIcons.ShippingBox,
                    title = tr("Fabrication files"),
                    detail = tr("Gerber, drill, bill of materials and placement files in one ZIP for any board house"),
                )
            }

            item(key = "schematics") {
                SectionTitle(tr("Schematics"))
                HelpRow(
                    icon = NetloomIcons.FolderOpen,
                    title = tr("Open the project folder"),
                    detail = tr("Brings every sheet of a schematic; a single .kicad_sch file shows only its own sheet"),
                )
                HelpRow(
                    icon = NetloomIcons.Sheets,
                    title = tr("Sheets"),
                    detail = tr("Lists the sheets of the hierarchy; \"Parent sheet\" goes one level up"),
                )
                HelpRow(
                    icon = NetloomIcons.OpenSheet,
                    title = tr("Tap a sheet box"),
                    detail = tr("\"Open sheet\" in its card goes into that sheet"),
                )
                HelpRow(
                    icon = NetloomIcons.NetHighlight,
                    title = tr("Highlight net"),
                    detail = tr("Shows the net on this sheet; \"Other sheets\" jumps to where it continues"),
                )
                HelpRow(
                    icon = NetloomIcons.Search,
                    title = tr("Search"),
                    detail = tr("Finds symbols and nets on every sheet"),
                )
                HelpRow(
                    icon = NetloomIcons.Schematic,
                    title = tr("Board / Schematic"),
                    detail = tr("Switches between the board and the schematic of a project; board edits are kept"),
                )
            }

            item(key = "layers") {
                SectionTitle(tr("Layers"))
                Text(
                    text = tr(
                        "In the Layers panel you can turn layers and object types (tracks, vias, pads, zones, texts, holes) on and off. \"View from bottom\" shows the board from the back.",
                    ),
                    style = MaterialTheme.typography.bodyMedium,
                    modifier = Modifier.padding(horizontal = 16.dp, vertical = 6.dp),
                )
            }

            item(key = "about") {
                SectionTitle(tr("About"))
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(14.dp),
                ) {
                    Image(
                        painter = painterResource(R.drawable.netloom_mark),
                        contentDescription = null,
                        modifier = Modifier.size(64.dp),
                    )
                    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        Text(
                            text = "Netloom",
                            style = MaterialTheme.typography.titleMedium,
                            fontWeight = FontWeight.SemiBold,
                        )
                        Text(
                            text = "Fatih Yenigün",
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
                Text(
                    text = tr(
                        "Netloom opens and edits KiCad .kicad_pcb files and shows .kicad_sch schematics. It is an independent app, not affiliated with the KiCad project. The public source code is licensed under GPL-3.0.",
                    ),
                    style = MaterialTheme.typography.bodyMedium,
                    modifier = Modifier.padding(horizontal = 16.dp, vertical = 6.dp),
                )
                if (hasModels) {
                    Text(
                        text = tr(
                            "The footprints and 3D models are from the KiCad libraries, licensed under CC-BY-SA 4.0. The 3D models were converted to triangles for this app.",
                        ),
                        style = MaterialTheme.typography.bodyMedium,
                        modifier = Modifier.padding(horizontal = 16.dp, vertical = 6.dp),
                    )
                }
                Text(
                    text = tr("Core version %@", coreVersion),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp),
                )
            }
        }
    }
}

@Composable
private fun HelpRow(
    icon: ImageVector,
    title: String,
    detail: String,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 16.dp, vertical = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(14.dp),
        verticalAlignment = Alignment.Top,
    ) {
        Icon(
            imageVector = icon,
            contentDescription = null,
            tint = MaterialTheme.colorScheme.primary,
            modifier = Modifier
                .padding(top = 2.dp)
                .size(22.dp),
        )
        Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(
                text = title,
                style = MaterialTheme.typography.bodyLarge,
            )
            Text(
                text = detail,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}
