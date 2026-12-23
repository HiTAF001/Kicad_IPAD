// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// The open project as one file, or as a folder for KiCad on a computer. Matches `ProjectFileSheet`
// in `App/ProjectFile.swift`.

package io.github.hitaf001.netloom.ui

import android.text.format.Formatter
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardViewModel
import io.github.hitaf001.netloom.core.NamedFile
import io.github.hitaf001.netloom.core.ProjectArchive
import io.github.hitaf001.netloom.core.ProjectContainer
import io.github.hitaf001.netloom.tr
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

@Composable
fun ProjectFilePanel(viewModel: BoardViewModel, documentName: String, onClose: () -> Unit, modifier: Modifier = Modifier) {
    val context = LocalContext.current
    var files by remember { mutableStateOf<List<NamedFile>?>(null) }
    var problems by remember { mutableStateOf<List<String>>(emptyList()) }
    var error by remember { mutableStateOf<String?>(null) }
    val failed = tr("The file could not be read.")
    val noPicker = tr("The file could not be written.")

    val fileLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.CreateDocument("application/octet-stream"),
    ) { uri -> viewModel.saveProjectFile(uri) }
    val folderLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { uri -> viewModel.saveProjectFolder(uri) }

    LaunchedEffect(Unit) {
        try {
            val found = viewModel.projectFiles()
            files = found
            problems = withContext(Dispatchers.Default) { ProjectArchive.problems(found) }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            error = e.message?.ifBlank { null } ?: failed
        }
    }

    Column(modifier = modifier.fillMaxWidth()) {
        PanelHeader(title = tr("Project in one file"), onClose = onClose)
        HorizontalDivider()

        Column(
            modifier = Modifier
                .weight(1f, fill = false)
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 16.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(2.dp),
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 48.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                val known = files
                Text(
                    text = if (known != null) tr("%lld files", known.size) else documentName,
                    style = MaterialTheme.typography.bodyLarge,
                    modifier = Modifier.weight(1f),
                )
                if (known != null) {
                    Text(
                        text = Formatter.formatShortFileSize(context, known.sumOf { it.data.size.toLong() }),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                } else if (error == null) {
                    CircularProgressIndicator(modifier = Modifier.size(22.dp), strokeWidth = 2.dp)
                }
            }

            error?.let { ProblemLine(it) }

            Text(
                text = tr(
                    "A .netloom file holds the whole KiCad project, unchanged: board, sheets, settings and libraries stay together. It is a ZIP file, so any computer can unpack it.",
                ),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(vertical = 6.dp),
            )

            if (problems.isNotEmpty()) {
                HorizontalDivider()
                Text(
                    text = tr("KiCad would miss this"),
                    style = MaterialTheme.typography.titleSmall,
                    modifier = Modifier.padding(top = 10.dp, bottom = 4.dp),
                )
                for (problem in problems) ProblemLine(problem)
            }
        }

        HorizontalDivider()
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 10.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            val ready = files != null
            Button(
                onClick = {
                    try {
                        fileLauncher.launch("$documentName.${ProjectContainer.EXTENSION}")
                    } catch (_: Exception) {
                        error = noPicker
                    }
                },
                enabled = ready,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(tr("Save as one file"))
            }
            OutlinedButton(
                onClick = {
                    try {
                        folderLauncher.launch(null)
                    } catch (_: Exception) {
                        error = noPicker
                    }
                },
                enabled = ready,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(tr("Save as a KiCad folder"))
            }
        }
    }
}

@Composable
private fun ProblemLine(text: String) {
    Row(
        modifier = Modifier.padding(vertical = 4.dp),
        horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Icon(
            imageVector = NetloomIcons.Warning,
            contentDescription = null,
            tint = MaterialTheme.colorScheme.error,
            modifier = Modifier.size(18.dp),
        )
        Text(text = text, style = MaterialTheme.typography.bodySmall)
    }
}
