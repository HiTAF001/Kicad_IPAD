// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.core.FootprintLibraryState
import io.github.hitaf001.netloom.core.PcbUpdateReport
import io.github.hitaf001.netloom.core.UpdateLine
import io.github.hitaf001.netloom.tr

private val UpToDateGreen = Color(0xFF2E7D32)

/**
 * "Update PCB from schematic": what the update would change on the board and the button that applies
 * it in one undo step, matching `PcbUpdateSheet` in `App/PlacementViews.swift`.
 */
@Composable
fun PcbUpdatePanel(
    state: BoardUiState,
    onStart: (Int, Double, Double) -> Unit,
    onApply: () -> Unit,
    onClose: () -> Unit,
    onChooseLibraryFolder: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val report = state.pcbUpdate
    val start = rememberSaveable(saver = BoardStart.Saver) { BoardStart() }

    Column(modifier = modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 8.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            TextButton(onClick = onClose) {
                Text(tr("Close"))
            }
            Text(
                text = tr("Update PCB from schematic"),
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f)
                    .padding(horizontal = 8.dp),
            )
            if (state.pcbNeedsStart) {
                val size = start.size
                TextButton(
                    onClick = { if (size != null) onStart(start.layers, size.first, size.second) },
                    enabled = size != null && state.canEdit,
                ) {
                    Text(tr("Continue"))
                }
            } else {
                TextButton(
                    onClick = onApply,
                    enabled = report != null && report.changes > 0 && !report.incomplete && state.canEdit,
                ) {
                    Text(tr("Update PCB"))
                }
            }
        }
        HorizontalDivider()

        val error = state.pcbUpdateError
        when {
            state.pcbNeedsStart -> Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .verticalScroll(rememberScrollState())
                    .padding(16.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                BoardStartFields(start)
            }

            state.pcbUpdateRunning -> Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(24.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                CircularProgressIndicator(strokeWidth = 2.dp, modifier = Modifier.size(20.dp))
                Text(
                    text = tr("Comparing the schematic with the board…"),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }

            report != null -> PcbUpdateReportList(report, state.libraries, onChooseLibraryFolder)

            error != null -> PanelNote(
                icon = NetloomIcons.Warning,
                text = error,
                tint = NetloomWarningOrange,
                modifier = Modifier.padding(16.dp),
            )
        }
    }
}

@Composable
private fun PcbUpdateReportList(
    report: PcbUpdateReport,
    libraries: FootprintLibraryState,
    onChooseLibraryFolder: () -> Unit,
) {
    LazyColumn(
        modifier = Modifier.fillMaxWidth(),
        contentPadding = PaddingValues(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        item {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                when {
                    report.incomplete -> PanelNote(
                        icon = NetloomIcons.Warning,
                        text = tr("Some sub-sheet files are missing; open the whole project folder to update the board."),
                        tint = NetloomWarningOrange,
                    )
                    report.changes == 0 && report.missingFootprints > 0 -> PanelNote(
                        icon = NetloomIcons.Warning,
                        text = tr("Symbols without a footprint: %lld", report.missingFootprints),
                        tint = NetloomWarningOrange,
                    )
                    report.changes == 0 -> PanelNote(
                        icon = NetloomIcons.CheckCircle,
                        text = tr("The board is up to date with the schematic."),
                        tint = UpToDateGreen,
                    )
                    else -> Text(
                        text = tr("Changes to make: %lld", report.changes),
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                    )
                }
                Text(tr("Symbols: %lld", report.symbols), style = MaterialTheme.typography.bodyMedium)
                Text(tr("Footprints on the board: %lld", report.footprints), style = MaterialTheme.typography.bodyMedium)
            }
        }

        if (report.missingFootprints > 0 || report.footprintsAdded > 0) {
            item {
                Column(
                    modifier = Modifier.padding(top = 8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    Text(
                        text = tr("Footprint libraries"),
                        style = MaterialTheme.typography.labelLarge,
                        fontWeight = FontWeight.SemiBold,
                        color = MaterialTheme.colorScheme.primary,
                    )
                    val folder = libraries.folderName
                    val pack = libraries.packTitle
                    if (folder != null || pack == null) {
                        Text(
                            text = if (folder != null) tr("Folder: %@", folder) else tr("No library folder chosen."),
                            style = MaterialTheme.typography.bodyMedium,
                        )
                    }
                    if (pack != null) {
                        Text(tr("Built-in library: %@", pack), style = MaterialTheme.typography.bodyMedium)
                    }
                    OutlinedButton(onClick = onChooseLibraryFolder) {
                        Icon(
                            imageVector = NetloomIcons.FolderAdd,
                            contentDescription = null,
                            modifier = Modifier.size(18.dp),
                        )
                        Text(text = tr("Choose library folder"), modifier = Modifier.padding(start = 8.dp))
                    }
                    Text(
                        text = tr(
                            "Missing footprints are added from a KiCad footprints folder that holds Library.pretty folders.",
                        ),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
        }

        if (report.lines.isNotEmpty()) {
            item {
                Text(
                    text = tr("Changes and messages"),
                    style = MaterialTheme.typography.labelLarge,
                    fontWeight = FontWeight.SemiBold,
                    color = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.padding(top = 8.dp),
                )
            }
            items(report.lines, key = { it.id }) { line ->
                PanelNote(icon = line.icon(), text = line.text, tint = line.tint())
            }
        }
    }
}

private fun UpdateLine.icon(): ImageVector = when {
    isWarning -> NetloomIcons.Warning
    isAction -> NetloomIcons.UpdatePcb
    else -> NetloomIcons.Info
}

@Composable
private fun UpdateLine.tint(): Color = when {
    isWarning -> NetloomWarningOrange
    isAction -> MaterialTheme.colorScheme.primary
    else -> MaterialTheme.colorScheme.onSurfaceVariant
}

@Composable
private fun PanelNote(icon: ImageVector, text: String, tint: Color, modifier: Modifier = Modifier) {
    Row(
        modifier = modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Icon(imageVector = icon, contentDescription = null, tint = tint, modifier = Modifier.size(18.dp))
        Text(text = text, style = MaterialTheme.typography.bodyMedium)
    }
}
