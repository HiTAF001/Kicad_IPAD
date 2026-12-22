// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// The board as a STEP file for mechanical CAD, matching `StepSheet` in `App/StepViews.swift`.

package io.github.hitaf001.netloom.ui

import android.text.format.Formatter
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
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.core.BoardScene
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.StepOrigin
import io.github.hitaf001.netloom.core.StepOutput
import io.github.hitaf001.netloom.core.StepParts
import io.github.hitaf001.netloom.core.StepSettings
import io.github.hitaf001.netloom.core.makeStep
import io.github.hitaf001.netloom.tr
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

@Composable
fun StepPanel(
    state: BoardUiState,
    buildScene: (LoadedBoard) -> BoardScene?,
    onSave: (String, ByteArray) -> Unit,
    onShare: (String, ByteArray) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val board = state.board ?: return
    val context = LocalContext.current
    var settings by remember { mutableStateOf(StepSettings()) }
    var output by remember { mutableStateOf<StepOutput?>(null) }
    var error by remember { mutableStateOf<String?>(null) }
    var running by remember { mutableStateOf(false) }

    val fileName = state.documentName + ".step"
    val failed = tr("The STEP file could not be made.")

    LaunchedEffect(board, settings) {
        // A moment, so that quick taps make one file.
        delay(150)
        running = true
        val wanted = settings
        val result = withContext(Dispatchers.Default) {
            runCatching {
                val scene = if (wanted.parts == StepParts.NONE) null else buildScene(board)
                try {
                    board.makeStep(state.documentName, wanted, scene)
                } finally {
                    scene?.close()
                }
            }
        }
        running = false
        output = result.getOrNull()
        error = if (output != null) null else result.exceptionOrNull()?.message?.ifBlank { null } ?: failed
    }

    Column(modifier = modifier.fillMaxWidth()) {
        PanelHeader(title = tr("3D model (STEP)"), onClose = onClose)
        HorizontalDivider()

        Column(
            modifier = Modifier
                .weight(1f, fill = false)
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 16.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(2.dp),
        ) {
            OutputPicker(
                label = tr("Parts"),
                current = settings.parts,
                choices = listOf(
                    StepParts.MODELS to tr("With 3D models"),
                    StepParts.BOXES to tr("As boxes"),
                    StepParts.NONE to tr("Board only"),
                ),
                onPick = { settings = settings.copy(parts = it) },
            )
            OutputSwitch(tr("Holes of vias"), settings.viaHoles) { settings = settings.copy(viaHoles = it) }
            OutputPicker(
                label = tr("Origin"),
                current = settings.origin,
                choices = listOf(
                    StepOrigin.CENTRE to tr("Middle of the board"),
                    StepOrigin.DRILL to tr("Drill origin"),
                    StepOrigin.PAGE to tr("Corner of the sheet"),
                ),
                onPick = { settings = settings.copy(origin = it) },
            )
            Text(
                text = tr(
                    "For mechanical design, such as an enclosure: Fusion, FreeCAD, SolidWorks and other CAD programs open STEP files. The board is exact; round parts are made of small flat faces.",
                ),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(vertical = 6.dp),
            )
            HorizontalDivider()

            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 48.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(text = fileName, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
                val made = output
                if (running) {
                    CircularProgressIndicator(modifier = Modifier.size(22.dp), strokeWidth = 2.dp)
                } else if (made != null) {
                    Text(
                        text = Formatter.formatShortFileSize(context, made.data.size.toLong()),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }

            for (note in listOfNotNull(error) + output?.notes.orEmpty()) {
                Text(
                    text = note,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(vertical = 4.dp),
                )
            }
        }

        HorizontalDivider()
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 10.dp),
            horizontalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            val data = output?.data
            OutlinedButton(
                onClick = { data?.let { onShare(fileName, it) } },
                enabled = data != null && !running,
                modifier = Modifier.weight(1f),
            ) {
                Text(tr("Share"))
            }
            Button(
                onClick = { data?.let { onSave(fileName, it) } },
                enabled = data != null && !running,
                modifier = Modifier.weight(1f),
            ) {
                Text(tr("Save"))
            }
        }
    }
}
