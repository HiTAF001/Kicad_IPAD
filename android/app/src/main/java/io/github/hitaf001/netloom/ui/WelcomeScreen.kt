// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import android.text.format.DateUtils
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.R
import io.github.hitaf001.netloom.core.RecentItem
import io.github.hitaf001.netloom.core.RecoveryInfo
import io.github.hitaf001.netloom.core.SampleBoard
import io.github.hitaf001.netloom.tr

/** Localized display title of a built-in [SampleBoard]. */
@Composable
fun sampleTitle(sample: SampleBoard): String = when (sample.id) {
    "pic_programmer" -> tr("PIC programmer (2 layers)")
    "pic_programmer_sch" -> tr("PIC programmer schematic (2 sheets)")
    "ecc83-pp" -> tr("ECC83 tube amplifier (2 layers)")
    "usb-pair" -> tr("Differential pairs (2 layers)")
    else -> sample.id
}

/** Start screen shown before any file is opened, matching `WelcomeView` in `App/ContentView.swift`. */
@Composable
fun WelcomeScreen(
    samples: List<SampleBoard>,
    recents: List<RecentItem>,
    onOpenFiles: () -> Unit,
    onOpenFolder: () -> Unit,
    onNewProject: () -> Unit,
    onNewPart: () -> Unit,
    onOpenLocations: () -> Unit,
    onOpenCalculators: () -> Unit,
    onOpenRecent: (RecentItem) -> Unit,
    onOpenSample: (SampleBoard) -> Unit,
    modifier: Modifier = Modifier,
    recoverable: List<RecoveryInfo> = emptyList(),
    onRecover: (RecoveryInfo) -> Unit = {},
    onForgetRecovery: (RecoveryInfo) -> Unit = {},
) {
    BoxWithConstraints(modifier = modifier.fillMaxSize()) {
        val isWide = maxWidth >= 700.dp

        Column(
            modifier = Modifier
                .fillMaxSize()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 24.dp, vertical = 10.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(if (isWide) 12.dp else 8.dp, Alignment.CenterVertically),
        ) {
            Icon(
                imageVector = NetloomIcons.Cpu,
                contentDescription = null,
                tint = NetloomCpuRed,
                modifier = Modifier.size(if (isWide) 44.dp else 40.dp),
            )

            Column(
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(2.dp),
            ) {
                Text(
                    text = "Netloom",
                    style = MaterialTheme.typography.headlineMedium,
                    fontWeight = FontWeight.Bold,
                )
                Text(
                    text = tr("PCB viewer and editor for KiCad files"),
                    style = MaterialTheme.typography.titleMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    textAlign = TextAlign.Center,
                )
            }

            if (recoverable.isNotEmpty()) {
                RecoveryCard(
                    items = recoverable,
                    onRecover = onRecover,
                    onForget = onForgetRecovery,
                    modifier = Modifier.widthIn(max = 380.dp).fillMaxWidth(),
                )
            }

            if (isWide) {
                Row(
                    modifier = Modifier.widthIn(max = 760.dp).fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(20.dp),
                    verticalAlignment = Alignment.Top,
                ) {
                    WelcomeActionsColumn(
                        onOpenFiles = onOpenFiles,
                        onOpenFolder = onOpenFolder,
                        onNewProject = onNewProject,
                        onNewPart = onNewPart,
                        onOpenLocations = onOpenLocations,
                        onOpenCalculators = onOpenCalculators,
                        modifier = Modifier.weight(1f),
                    )
                    Column(
                        modifier = Modifier.weight(1f),
                        verticalArrangement = Arrangement.spacedBy(10.dp),
                    ) {
                        if (recents.isNotEmpty()) {
                            WelcomeRecentCard(
                                recents = recents,
                                onOpenRecent = onOpenRecent,
                                modifier = Modifier.fillMaxWidth(),
                            )
                        }
                        WelcomeSamplesCard(
                            samples = samples,
                            onOpenSample = onOpenSample,
                            modifier = Modifier.fillMaxWidth(),
                        )
                    }
                }
            } else {
                WelcomeActionsColumn(
                    onOpenFiles = onOpenFiles,
                    onOpenFolder = onOpenFolder,
                    onNewProject = onNewProject,
                    onNewPart = onNewPart,
                    onOpenLocations = onOpenLocations,
                    onOpenCalculators = onOpenCalculators,
                    modifier = Modifier.widthIn(max = 360.dp).fillMaxWidth(),
                )

                if (recents.isNotEmpty()) {
                    WelcomeRecentCard(
                        recents = recents,
                        onOpenRecent = onOpenRecent,
                        modifier = Modifier.widthIn(max = 380.dp).fillMaxWidth(),
                    )
                }

                Text(
                    text = tr(
                        "Boards (.kicad_pcb) and schematics (.kicad_sch) open directly; pick the project folder to get every sheet and switch between board and schematic. Gerber and drill files can be opened too: pick them all at once, their folder or their ZIP.",
                    ),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    textAlign = TextAlign.Center,
                    modifier = Modifier.widthIn(max = 460.dp),
                )

                WelcomeSamplesCard(
                    samples = samples,
                    onOpenSample = onOpenSample,
                    modifier = Modifier.widthIn(max = 380.dp).fillMaxWidth(),
                )
            }

            if (isWide) {
                Text(
                    text = tr(
                        "Boards (.kicad_pcb) and schematics (.kicad_sch) open directly; pick the project folder to get every sheet and switch between board and schematic. Gerber and drill files can be opened too: pick them all at once, their folder or their ZIP.",
                    ),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    textAlign = TextAlign.Center,
                    modifier = Modifier.widthIn(max = 640.dp),
                )
            }

            Text(
                text = tr(
                    "Opens KiCad 4 – 10 board files and KiCad 6 – 10 schematics. Pick files or a project folder from the Files app.",
                ),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                textAlign = TextAlign.Center,
                modifier = Modifier.widthIn(max = if (isWide) 640.dp else 460.dp),
            )

            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Image(
                    painter = painterResource(R.drawable.netloom_mark),
                    contentDescription = null,
                    modifier = Modifier.size(26.dp),
                )
                Text(
                    text = "Netloom",
                    style = MaterialTheme.typography.bodySmall,
                    fontWeight = FontWeight.Medium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}

@Composable
private fun WelcomeActionsColumn(
    onOpenFiles: () -> Unit,
    onOpenFolder: () -> Unit,
    onNewProject: () -> Unit,
    onNewPart: () -> Unit,
    onOpenLocations: () -> Unit,
    onOpenCalculators: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Column(
        modifier = modifier,
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Button(
            onClick = onOpenFiles,
            modifier = Modifier.fillMaxWidth().height(44.dp),
        ) {
            Icon(
                imageVector = NetloomIcons.Folder,
                contentDescription = null,
                modifier = Modifier.size(20.dp),
            )
            Spacer(modifier = Modifier.width(8.dp))
            Text(tr("Open files"))
        }

        OutlinedButton(
            onClick = onOpenFolder,
            modifier = Modifier.fillMaxWidth().height(44.dp),
        ) {
            Icon(
                imageVector = NetloomIcons.FolderOpen,
                contentDescription = null,
                modifier = Modifier.size(20.dp),
            )
            Spacer(modifier = Modifier.width(8.dp))
            Text(tr("Open the project folder"))
        }

        OutlinedButton(
            onClick = onNewProject,
            modifier = Modifier.fillMaxWidth().height(44.dp),
        ) {
            Icon(
                imageVector = NetloomIcons.NewBoard,
                contentDescription = null,
                modifier = Modifier.size(20.dp),
            )
            Spacer(modifier = Modifier.width(8.dp))
            Text(tr("New project"))
        }

        OutlinedButton(
            onClick = onNewPart,
            modifier = Modifier.fillMaxWidth().height(44.dp),
        ) {
            Icon(
                imageVector = NetloomIcons.Cpu,
                contentDescription = null,
                modifier = Modifier.size(20.dp),
            )
            Spacer(modifier = Modifier.width(8.dp))
            Text(tr("New part"))
        }

        OutlinedButton(
            onClick = onOpenLocations,
            modifier = Modifier.fillMaxWidth().height(44.dp),
        ) {
            Icon(
                imageVector = NetloomIcons.Locations,
                contentDescription = null,
                modifier = Modifier.size(20.dp),
            )
            Spacer(modifier = Modifier.width(8.dp))
            Text(tr("Projects and locations"))
        }

        OutlinedButton(
            onClick = onOpenCalculators,
            modifier = Modifier.fillMaxWidth().height(44.dp),
        ) {
            Icon(
                imageVector = NetloomIcons.Calculator,
                contentDescription = null,
                modifier = Modifier.size(20.dp),
            )
            Spacer(modifier = Modifier.width(8.dp))
            Text(tr("Calculators"))
        }
    }
}

/** What was open and not saved when the app was ended. */
@Composable
private fun RecoveryCard(
    items: List<RecoveryInfo>,
    onRecover: (RecoveryInfo) -> Unit,
    onForget: (RecoveryInfo) -> Unit,
    modifier: Modifier = Modifier,
) {
    var deleting by remember { mutableStateOf<RecoveryInfo?>(null) }
    val context = LocalContext.current

    Surface(
        shape = RoundedCornerShape(14.dp),
        color = MaterialTheme.colorScheme.tertiaryContainer,
        contentColor = MaterialTheme.colorScheme.onTertiaryContainer,
        modifier = modifier,
    ) {
        Column(
            modifier = Modifier.padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text(tr("Unsaved work"), style = MaterialTheme.typography.titleMedium)
            Text(tr("Netloom ended before these changes were saved."), style = MaterialTheme.typography.bodySmall)

            for (item in items) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text(item.name, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(
                            text = DateUtils.formatDateTime(
                                context,
                                item.date,
                                DateUtils.FORMAT_SHOW_DATE or DateUtils.FORMAT_SHOW_TIME or DateUtils.FORMAT_ABBREV_MONTH,
                            ),
                            style = MaterialTheme.typography.bodySmall,
                        )
                    }
                    Button(onClick = { onRecover(item) }) { Text(tr("Restore")) }
                    IconButton(onClick = { deleting = item }) {
                        Icon(NetloomIcons.Delete, contentDescription = tr("Delete"), modifier = Modifier.size(22.dp))
                    }
                }
            }
        }
    }

    deleting?.let { item ->
        AlertDialog(
            onDismissRequest = { deleting = null },
            text = { Text(tr("Delete the unsaved changes? They cannot be restored afterwards.")) },
            confirmButton = {
                TextButton(
                    onClick = {
                        deleting = null
                        onForget(item)
                    },
                ) { Text(tr("Delete")) }
            },
            dismissButton = { TextButton(onClick = { deleting = null }) { Text(tr("Cancel")) } },
        )
    }
}

@Composable
private fun WelcomeRecentCard(
    recents: List<RecentItem>,
    onOpenRecent: (RecentItem) -> Unit,
    modifier: Modifier = Modifier,
) {
    Surface(
        shape = RoundedCornerShape(14.dp),
        color = MaterialTheme.colorScheme.surfaceContainerLow,
        modifier = modifier,
    ) {
        Column(
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(0.dp),
        ) {
            Text(
                text = tr("Recent"),
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.padding(bottom = 2.dp),
            )
            for (item in recents.take(5)) {
                TextButton(
                    onClick = { onOpenRecent(item) },
                    contentPadding = PaddingValues(horizontal = 4.dp, vertical = 4.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(10.dp),
                    ) {
                        Icon(
                            imageVector = if (item.isFolder) NetloomIcons.Folder else NetloomIcons.Document,
                            contentDescription = null,
                            modifier = Modifier.size(20.dp),
                        )
                        Text(
                            text = item.name,
                            textAlign = TextAlign.Start,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun WelcomeSamplesCard(
    samples: List<SampleBoard>,
    onOpenSample: (SampleBoard) -> Unit,
    modifier: Modifier = Modifier,
) {
    Surface(
        shape = RoundedCornerShape(14.dp),
        color = MaterialTheme.colorScheme.surfaceContainerLow,
        modifier = modifier,
    ) {
        Column(
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(0.dp),
        ) {
            Text(
                text = tr("Samples"),
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.padding(bottom = 2.dp),
            )
            for (sample in samples) {
                TextButton(
                    onClick = { onOpenSample(sample) },
                    contentPadding = PaddingValues(horizontal = 4.dp, vertical = 4.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(10.dp),
                    ) {
                        Icon(
                            imageVector = NetloomIcons.Samples,
                            contentDescription = null,
                            modifier = Modifier.size(20.dp),
                        )
                        Text(
                            text = sampleTitle(sample),
                            textAlign = TextAlign.Start,
                        )
                    }
                }
            }
        }
    }
}
