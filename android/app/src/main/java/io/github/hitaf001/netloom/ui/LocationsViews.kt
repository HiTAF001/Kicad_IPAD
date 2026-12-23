// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.BoardViewModel
import io.github.hitaf001.netloom.LocationsUiState
import io.github.hitaf001.netloom.core.ProjectEntry
import io.github.hitaf001.netloom.core.ProjectLocation
import io.github.hitaf001.netloom.core.RecentItem
import io.github.hitaf001.netloom.tr
import java.text.DateFormat
import java.util.Date

/**
 * Recent projects and linked folders from any storage provider, with the KiCad projects found in
 * them. Counterpart of `LocationsSheet` in `App/LocationsView.swift`.
 */
@Composable
fun LocationsDialog(
    state: BoardUiState,
    viewModel: BoardViewModel,
    isWide: Boolean,
    onDismiss: () -> Unit,
) {
    val locationsState = state.locationsState
    var selectedLocationId by rememberSaveable(locationsState.initialLocationId) {
        mutableStateOf(locationsState.initialLocationId)
    }

    val linkFolderLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { treeUri ->
        if (treeUri != null) {
            viewModel.addLocation(treeUri)
        }
    }

    val selectedLocation = selectedLocationId?.let { id ->
        locationsState.locations.firstOrNull { it.id == id }
    }
    LaunchedEffect(selectedLocationId, selectedLocation) {
        if (selectedLocationId != null && selectedLocation == null) {
            selectedLocationId = null
        }
    }

    Dialog(
        onDismissRequest = {
            if (selectedLocation != null) {
                selectedLocationId = null
            } else {
                onDismiss()
            }
        },
        properties = DialogProperties(usePlatformDefaultWidth = false, dismissOnClickOutside = false),
    ) {
        ShrinkForKeyboard()

        Surface(
            modifier = if (isWide) {
                Modifier
                    .widthIn(max = 720.dp)
                    .fillMaxWidth(0.9f)
                    .fillMaxHeight(0.9f)
            } else {
                Modifier.fillMaxSize()
            },
            shape = RoundedCornerShape(if (isWide) 24.dp else 0.dp),
            color = MaterialTheme.colorScheme.surface,
        ) {
            if (selectedLocation != null) {
                LocationProjectsContent(
                    location = selectedLocation,
                    locationsState = locationsState,
                    onBack = { selectedLocationId = null },
                    onRefresh = { viewModel.refreshLocation(selectedLocation) },
                    onOpenProject = { entry ->
                        viewModel.openLocationProject(entry, selectedLocation)
                        onDismiss()
                    },
                )
            } else {
                LocationsOverviewContent(
                    locationsState = locationsState,
                    placeNameOf = viewModel::recentPlaceName,
                    onDismiss = onDismiss,
                    onOpenRecent = { item -> viewModel.openRecent(item, closeLocations = true) },
                    onRemoveRecent = viewModel::removeRecent,
                    onSelectLocation = { selectedLocationId = it.id },
                    onRemoveLocation = viewModel::removeLocation,
                    onLinkFolder = {
                        try {
                            linkFolderLauncher.launch(null)
                        } catch (_: Exception) {
                            viewModel.reportLocationLinkError()
                        }
                    },
                )
            }
        }
    }

    val problem = locationsState.lastProblem
    if (problem != null) {
        AlertDialog(
            onDismissRequest = viewModel::clearLocationProblem,
            title = { Text(tr("The item cannot be opened")) },
            text = { Text(problem) },
            confirmButton = {
                TextButton(onClick = viewModel::clearLocationProblem) {
                    Text(tr("OK"))
                }
            },
        )
    }
}

@Composable
private fun LocationsOverviewContent(
    locationsState: LocationsUiState,
    placeNameOf: (RecentItem) -> String,
    onDismiss: () -> Unit,
    onOpenRecent: (RecentItem) -> Unit,
    onRemoveRecent: (String) -> Unit,
    onSelectLocation: (ProjectLocation) -> Unit,
    onRemoveLocation: (String) -> Unit,
    onLinkFolder: () -> Unit,
) {
    val dateFormat = remember { DateFormat.getDateInstance(DateFormat.MEDIUM) }

    Column(modifier = Modifier.fillMaxSize()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 12.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = tr("Projects and locations"),
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f)
                    .padding(horizontal = 4.dp),
            )
            TextButton(onClick = onDismiss) {
                Text(tr("Done"))
            }
        }
        HorizontalDivider()

        LazyColumn(
            modifier = Modifier.weight(1f).fillMaxWidth(),
            contentPadding = PaddingValues(16.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            if (locationsState.recents.isNotEmpty()) {
                item(key = "header-recent") {
                    Text(
                        text = tr("Recent"),
                        style = MaterialTheme.typography.labelLarge,
                        fontWeight = FontWeight.SemiBold,
                        color = MaterialTheme.colorScheme.primary,
                    )
                }
                items(locationsState.recents, key = { "recent-${it.id}" }) { item ->
                    RecentItemRow(
                        item = item,
                        subtitle = placeNameOf(item),
                        dateText = dateFormat.format(Date(item.openedMs)),
                        onClick = { onOpenRecent(item) },
                        onDelete = { onRemoveRecent(item.id) },
                    )
                }
                item(key = "divider-locations") {
                    HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))
                }
            }

            item(key = "header-locations") {
                Text(
                    text = tr("Locations"),
                    style = MaterialTheme.typography.labelLarge,
                    fontWeight = FontWeight.SemiBold,
                    color = MaterialTheme.colorScheme.primary,
                )
            }

            items(locationsState.locations, key = { "loc-${it.id}" }) { location ->
                val count = locationsState.projects[location.id]?.size
                LocationItemRow(
                    location = location,
                    projectCount = count,
                    onClick = { onSelectLocation(location) },
                    onRemove = { onRemoveLocation(location.id) },
                )
            }

            item(key = "link-folder") {
                OutlinedButton(
                    onClick = onLinkFolder,
                    modifier = Modifier.fillMaxWidth().padding(top = 4.dp),
                ) {
                    Icon(
                        imageVector = NetloomIcons.FolderAdd,
                        contentDescription = null,
                        modifier = Modifier.size(18.dp),
                    )
                    Spacer(modifier = Modifier.width(8.dp))
                    Text(tr("Link a folder"))
                }
            }

            item(key = "locations-footer") {
                Text(
                    text = tr(
                        "Link a folder from any storage the Files app shows: Google Drive, OneDrive, Dropbox, Nextcloud, a server or a USB drive. Netloom opens and saves the files right there and does not upload them anywhere itself. Removing a location removes only the link, not your files.",
                    ),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(top = 4.dp),
                )
            }
        }
    }
}

@Composable
private fun LocationProjectsContent(
    location: ProjectLocation,
    locationsState: LocationsUiState,
    onBack: () -> Unit,
    onRefresh: () -> Unit,
    onOpenProject: (ProjectEntry) -> Unit,
) {
    val entries = locationsState.projects[location.id].orEmpty()
    val isScanning = location.id in locationsState.scanning
    val problem = locationsState.problems[location.id]
    val dateTimeFormat = remember { DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT) }

    LaunchedEffect(location.id) {
        onRefresh()
    }

    Column(modifier = Modifier.fillMaxSize()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 8.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            TextButton(onClick = onBack) {
                Text(tr("Locations"))
            }
            Text(
                text = location.name,
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f)
                    .padding(horizontal = 8.dp),
            )
            val refreshLabel = tr("Refresh")
            NamedIconButton(name = refreshLabel, onClick = onRefresh, enabled = !isScanning) {
                Icon(
                    imageVector = NetloomIcons.Reset,
                    contentDescription = refreshLabel,
                )
            }
        }
        HorizontalDivider()

        Box(modifier = Modifier.weight(1f).fillMaxWidth()) {
            if (isScanning && entries.isEmpty()) {
                Column(
                    modifier = Modifier.align(Alignment.Center),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    CircularProgressIndicator(strokeWidth = 2.dp, modifier = Modifier.size(28.dp))
                    Text(
                        text = tr("Looking for projects…"),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            } else {
                LazyColumn(
                    modifier = Modifier.fillMaxSize(),
                    contentPadding = PaddingValues(16.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    if (problem != null) {
                        item(key = "problem") {
                            Row(
                                horizontalArrangement = Arrangement.spacedBy(10.dp),
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                Icon(
                                    imageVector = NetloomIcons.Warning,
                                    contentDescription = null,
                                    tint = NetloomWarningOrange,
                                    modifier = Modifier.size(20.dp),
                                )
                                Text(
                                    text = problem,
                                    style = MaterialTheme.typography.bodyMedium,
                                    color = NetloomWarningOrange,
                                )
                            }
                        }
                    }

                    if (entries.isEmpty() && !isScanning && problem == null) {
                        item(key = "empty") {
                            Text(
                                text = tr("No KiCad projects were found in this folder."),
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                    }

                    items(entries, key = { "proj-${it.relativePath}" }) { entry ->
                        ProjectEntryRow(
                            entry = entry,
                            modifiedText = entry.modifiedMs?.let { dateTimeFormat.format(Date(it)) },
                            onClick = { onOpenProject(entry) },
                        )
                    }

                    if (entries.isNotEmpty()) {
                        item(key = "cloud-footer") {
                            Text(
                                text = tr("Files that are only in the cloud download when you open the project."),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                modifier = Modifier.padding(top = 4.dp),
                            )
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun RecentItemRow(
    item: RecentItem,
    subtitle: String,
    dateText: String,
    onClick: () -> Unit,
    onDelete: () -> Unit,
) {
    Surface(
        shape = RoundedCornerShape(12.dp),
        color = MaterialTheme.colorScheme.surfaceContainerLow,
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick),
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = 12.dp, top = 8.dp, bottom = 8.dp, end = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Icon(
                imageVector = if (item.isFolder) NetloomIcons.Folder else NetloomIcons.Document,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(22.dp),
            )
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    text = item.name,
                    style = MaterialTheme.typography.bodyLarge,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            Text(
                text = dateText,
                style = MaterialTheme.typography.labelSmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
            )
            val removeLabel = tr("Remove from list")
            NamedIconButton(name = removeLabel, onClick = onDelete) {
                Icon(
                    imageVector = NetloomIcons.Close,
                    contentDescription = removeLabel,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.size(18.dp),
                )
            }
        }
    }
}

@Composable
private fun LocationItemRow(
    location: ProjectLocation,
    projectCount: Int?,
    onClick: () -> Unit,
    onRemove: () -> Unit,
) {
    Surface(
        shape = RoundedCornerShape(12.dp),
        color = MaterialTheme.colorScheme.surfaceContainerLow,
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick),
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = 12.dp, top = 8.dp, bottom = 8.dp, end = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Icon(
                imageVector = NetloomIcons.Folder,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(22.dp),
            )
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    text = location.name,
                    style = MaterialTheme.typography.bodyLarge,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                if (projectCount != null) {
                    Text(
                        text = tr("Projects: %lld", projectCount),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
            val removeLabel = tr("Remove from list")
            NamedIconButton(name = removeLabel, onClick = onRemove) {
                Icon(
                    imageVector = NetloomIcons.Close,
                    contentDescription = removeLabel,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.size(18.dp),
                )
            }
            Icon(
                imageVector = NetloomIcons.ChevronRight,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.size(18.dp),
            )
        }
    }
}

@Composable
private fun ProjectEntryRow(
    entry: ProjectEntry,
    modifiedText: String?,
    onClick: () -> Unit,
) {
    val boardLabel = tr("Board")
    val schematicLabel = tr("Schematic")
    val parts = buildList {
        if (entry.hasBoard) add(boardLabel)
        if (entry.hasSchematic) add(schematicLabel)
        if (entry.relativePath.isNotEmpty()) add(entry.relativePath)
    }
    val summary = parts.joinToString(" · ")

    Surface(
        shape = RoundedCornerShape(12.dp),
        color = MaterialTheme.colorScheme.surfaceContainerLow,
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick),
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 12.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Icon(
                imageVector = if (entry.hasBoard) NetloomIcons.Cpu else NetloomIcons.Schematic,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(22.dp),
            )
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    text = entry.name,
                    style = MaterialTheme.typography.bodyLarge,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Text(
                    text = summary,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            if (entry.inCloud) {
                Icon(
                    imageVector = NetloomIcons.CloudDownload,
                    contentDescription = tr("Not downloaded yet"),
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.size(18.dp),
                )
            }
            if (modifiedText != null) {
                Text(
                    text = modifiedText,
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                )
            }
        }
    }
}
