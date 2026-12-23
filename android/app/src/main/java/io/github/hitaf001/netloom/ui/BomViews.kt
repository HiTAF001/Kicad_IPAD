// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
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
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.core.Bom
import io.github.hitaf001.netloom.core.BomLine
import io.github.hitaf001.netloom.core.BomPart
import io.github.hitaf001.netloom.core.makeBom
import io.github.hitaf001.netloom.tr
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** What to buy for the open schematic, over all its sheets. */
@Composable
fun BomPanel(
    state: BoardUiState,
    onShowPart: (BomPart) -> Unit,
    onSave: (String, ByteArray) -> Unit,
    onShare: (String, ByteArray) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val board = state.board ?: return
    var grouped by remember { mutableStateOf(true) }
    var fittedOnly by remember { mutableStateOf(false) }
    var bom by remember { mutableStateOf<Bom?>(null) }
    val fileName = state.documentName + "-bom.csv"

    LaunchedEffect(board, grouped, fittedOnly) {
        bom = withContext(Dispatchers.Default) { board.makeBom(grouped, fittedOnly) }
    }

    Column(modifier = modifier.fillMaxWidth()) {
        PanelHeader(title = tr("Bill of materials"), onClose = onClose)
        HorizontalDivider()

        LazyColumn(
            contentPadding = PaddingValues(vertical = 8.dp),
            modifier = Modifier
                .fillMaxWidth()
                .weight(1f),
        ) {
            item(key = "options") {
                Column(modifier = Modifier.padding(horizontal = 16.dp)) {
                    OutputSwitch(tr("Equal parts on one line"), grouped) { grouped = it }
                    OutputSwitch(tr("Leave out parts that are not fitted (DNP)"), fittedOnly) { fittedOnly = it }
                }
            }

            val shown = bom
            when {
                shown == null -> item(key = "busy") {
                    Box(modifier = Modifier.fillMaxWidth().padding(24.dp), contentAlignment = Alignment.Center) {
                        CircularProgressIndicator()
                    }
                }

                shown.lines.isEmpty() -> item(key = "empty") { BomNote(tr("There are no parts to list.")) }

                else -> {
                    if (shown.unnumbered > 0) {
                        item(key = "unnumbered") {
                            Text(
                                text = tr(
                                    "%lld parts have no number yet. Annotate the schematic first.",
                                    shown.unnumbered,
                                ),
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.error,
                                modifier = Modifier.padding(horizontal = 16.dp, vertical = 6.dp),
                            )
                        }
                    }
                    item(key = "count") {
                        SectionTitle(tr("%lld parts, %lld lines", shown.partCount, shown.lines.size))
                    }
                    items(shown.lines, key = { "${it.id} ${it.references}" }) { line ->
                        BomRow(line, onShowPart)
                        HorizontalDivider(modifier = Modifier.padding(horizontal = 16.dp))
                    }
                    item(key = "hint") { BomNote(tr("Tap a line to find its parts on the schematic.")) }
                }
            }
        }

        HorizontalDivider()
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 10.dp),
            horizontalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            val csv = bom?.takeIf { it.lines.isNotEmpty() }?.csv
            OutlinedButton(
                onClick = { csv?.let { onShare(fileName, it) } },
                enabled = csv != null,
                modifier = Modifier.weight(1f),
            ) {
                Text(tr("Share"))
            }
            Button(
                onClick = { csv?.let { onSave(fileName, it) } },
                enabled = csv != null,
                modifier = Modifier.weight(1f),
            ) {
                Text(tr("Save"))
            }
        }
    }
}

@Composable
private fun BomNote(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(horizontal = 16.dp, vertical = 10.dp),
    )
}

/** One part is found at once; of several the user picks one. */
@Composable
private fun BomRow(line: BomLine, onShowPart: (BomPart) -> Unit) {
    var choosing by remember { mutableStateOf(false) }

    Box {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = 48.dp)
                .clickable { if (line.parts.size == 1) onShowPart(line.parts.first()) else choosing = true }
                .padding(horizontal = 16.dp, vertical = 8.dp),
            horizontalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Text(
                text = "${line.parts.size}×",
                style = MaterialTheme.typography.bodyLarge,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.widthIn(min = 40.dp),
            )
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    text = line.value.ifEmpty { "–" },
                    style = MaterialTheme.typography.bodyLarge,
                    fontWeight = FontWeight.Medium,
                )
                Text(text = line.references.replace(",", ", "), style = MaterialTheme.typography.bodyMedium)
                for (text in listOf(line.footprint.substringAfterLast(':')).filter { it.isNotEmpty() } + line.details) {
                    Text(
                        text = text,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                if (line.notFitted) {
                    Text(
                        text = tr("Not fitted (DNP)"),
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.error,
                    )
                }
            }
        }

        DropdownMenu(expanded = choosing, onDismissRequest = { choosing = false }) {
            for (part in line.parts) {
                DropdownMenuItem(
                    text = { Text(part.reference) },
                    onClick = {
                        choosing = false
                        onShowPart(part)
                    },
                )
            }
        }
    }
}
