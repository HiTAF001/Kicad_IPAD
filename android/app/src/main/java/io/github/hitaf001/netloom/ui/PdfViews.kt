// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// PDF output with a preview, matching `PdfSheet` in `App/PdfViews.swift`.

package io.github.hitaf001.netloom.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.pdf.PdfRenderer
import android.os.ParcelFileDescriptor
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.core.LayerKind
import io.github.hitaf001.netloom.core.PdfHoles
import io.github.hitaf001.netloom.core.PdfKind
import io.github.hitaf001.netloom.core.PdfOutput
import io.github.hitaf001.netloom.core.PdfPaper
import io.github.hitaf001.netloom.core.PdfSettings
import io.github.hitaf001.netloom.core.makePdf
import io.github.hitaf001.netloom.core.pdfDefaults
import io.github.hitaf001.netloom.core.pdfLayerSlots
import io.github.hitaf001.netloom.core.pdfPages
import io.github.hitaf001.netloom.tr
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

/** Pages of the finished file, drawn by the system's own PDF renderer. */
private class PreviewPage(val bitmap: Bitmap, val index: Int, val count: Int)

private const val PREVIEW_PIXELS = 1400

private fun renderPage(context: Context, data: ByteArray, page: Int): PreviewPage {
    val file = File.createTempFile("preview", ".pdf", context.cacheDir)

    try {
        file.writeBytes(data)
        ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY).use { descriptor ->
            PdfRenderer(descriptor).use { renderer ->
                val index = page.coerceIn(0, renderer.pageCount - 1)
                renderer.openPage(index).use { p ->
                    val scale = PREVIEW_PIXELS.toFloat() / maxOf(p.width, p.height)
                    val bitmap = Bitmap.createBitmap(
                        (p.width * scale).toInt().coerceAtLeast(1),
                        (p.height * scale).toInt().coerceAtLeast(1),
                        Bitmap.Config.ARGB_8888,
                    )
                    bitmap.eraseColor(android.graphics.Color.WHITE)
                    p.render(bitmap, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY)
                    return PreviewPage(bitmap, index, renderer.pageCount)
                }
            }
        }
    } finally {
        file.delete()
    }
}

@Composable
fun PdfPanel(
    state: BoardUiState,
    startKind: PdfKind,
    onSave: (String, ByteArray) -> Unit,
    onShare: (String, ByteArray) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val board = state.board ?: return
    val context = LocalContext.current
    val schematic = board.isSchematic
    var settings by remember(schematic, startKind) {
        mutableStateOf(if (schematic) PdfSettings() else board.pdfDefaults(PdfSettings(), startKind))
    }
    var output by remember { mutableStateOf<PdfOutput?>(null) }
    var error by remember { mutableStateOf<String?>(null) }
    var running by remember { mutableStateOf(false) }
    var page by remember { mutableIntStateOf(0) }
    var preview by remember { mutableStateOf<PreviewPage?>(null) }

    val fileName = state.documentName + when {
        schematic -> "-schematic"
        settings.kind == PdfKind.LAYERS -> "-layers"
        settings.kind == PdfKind.ASSEMBLY -> "-assembly"
        else -> "-film"
    } + ".pdf"
    val noLayer = tr("Choose at least one layer.")
    val failed = tr("The PDF could not be made.")

    LaunchedEffect(board, settings) {
        if (!schematic && board.pdfPages(settings).isEmpty()) {
            output = null
            preview = null
            running = false
            error = noLayer
            return@LaunchedEffect
        }
        // A moment, so that quick taps make one file.
        delay(150)
        running = true
        val result = withContext(Dispatchers.Default) {
            runCatching { board.makePdf(state.documentName, settings) }
        }
        running = false
        output = result.getOrNull()
        error = if (output != null) null else result.exceptionOrNull()?.message?.ifBlank { null } ?: failed
        if (output == null) preview = null
    }

    LaunchedEffect(output, page) {
        val data = output?.data ?: return@LaunchedEffect
        preview = withContext(Dispatchers.IO) { runCatching { renderPage(context, data, page) }.getOrNull() }
    }

    Column(modifier = modifier.fillMaxWidth()) {
        PanelHeader(title = tr("PDF output"), onClose = onClose)
        HorizontalDivider()

        PdfPreview(
            shown = preview,
            running = running,
            error = error,
            onPage = { page = it },
        )
        HorizontalDivider()

        Column(
            modifier = Modifier
                .weight(1f, fill = false)
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 16.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(2.dp),
        ) {
            for (note in output?.notes.orEmpty()) {
                Text(
                    text = note,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(vertical = 4.dp),
                )
            }

            if (schematic) {
                if (board.sheets.size > 1) {
                    PdfPicker(
                        label = tr("Sheets"),
                        current = settings.currentSheetOnly,
                        choices = listOf(false to tr("All sheets"), true to tr("This sheet")),
                        onPick = { settings = settings.copy(currentSheetOnly = it) },
                    )
                }
                PdfSwitch(tr("In color"), settings.color) { settings = settings.copy(color = it) }
                PdfSwitch(tr("Border and title block"), settings.frame) { settings = settings.copy(frame = it) }
            } else {
                PdfPicker(
                    label = tr("Contents"),
                    current = settings.kind,
                    choices = listOf(
                        PdfKind.LAYERS to tr("One page per layer"),
                        PdfKind.ASSEMBLY to tr("Assembly drawing"),
                        PdfKind.HOME to tr("Film for making the board at home"),
                    ),
                    onPick = {
                        page = 0
                        settings = board.pdfDefaults(settings, it)
                    },
                )
                PdfBoardOptions(settings = settings, onChange = { settings = it })

                if (settings.kind != PdfKind.ASSEMBLY) {
                    SectionTitle(tr("Layers"))
                    val slots = board.pdfLayerSlots.filter {
                        settings.kind != PdfKind.HOME || it.kind == LayerKind.COPPER || it.kind == LayerKind.MASK
                    }
                    for (slot in slots) {
                        PdfLayerRow(slot.title, slot.boardLayer in settings.layers) {
                            settings = settings.copy(
                                layers = if (slot.boardLayer in settings.layers) {
                                    settings.layers - slot.boardLayer
                                } else {
                                    settings.layers + slot.boardLayer
                                },
                            )
                        }
                    }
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

@Composable
private fun PdfBoardOptions(settings: PdfSettings, onChange: (PdfSettings) -> Unit) {
    val hint = when (settings.kind) {
        PdfKind.LAYERS -> null
        PdfKind.ASSEMBLY -> tr("Pads, silkscreen and board outline. The back is drawn as seen from below.")
        PdfKind.HOME -> tr("Black, in true size. Print without “fit to page” and check one length with a ruler.")
    }
    if (hint != null) {
        Text(
            text = hint,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(bottom = 6.dp),
        )
    }

    if (settings.kind == PdfKind.HOME) {
        PdfSwitch(tr("Printed side lies on the copper"), settings.printOnCopper) {
            onChange(settings.copy(printOnCopper = it))
        }
        PdfSwitch(tr("Negative (for dry film)"), settings.negative) { onChange(settings.copy(negative = it)) }
    } else {
        PdfSwitch(tr("In color"), settings.color) { onChange(settings.copy(color = it)) }
        PdfSwitch(tr("Border and title block"), settings.frame) { onChange(settings.copy(frame = it)) }
        if (settings.kind == PdfKind.LAYERS) {
            PdfSwitch(tr("Mirror the back layers"), settings.mirrorBack) { onChange(settings.copy(mirrorBack = it)) }
        }
        PdfPicker(
            label = tr("Scale"),
            current = settings.trueSize,
            choices = listOf(true to tr("True size (1:1)"), false to tr("Fit the page")),
            onPick = { onChange(settings.copy(trueSize = it)) },
        )
    }

    if (settings.kind != PdfKind.ASSEMBLY) {
        PdfPicker(
            label = tr("Holes"),
            current = settings.holes,
            choices = listOf(
                PdfHoles.NONE to tr("None"),
                PdfHoles.MARKS to tr("Drill marks"),
                PdfHoles.REAL to tr("Real size"),
            ),
            onPick = { onChange(settings.copy(holes = it)) },
        )
    }

    if (settings.kind == PdfKind.HOME || !settings.frame) {
        PdfPicker(
            label = tr("Paper"),
            current = settings.paper,
            choices = PdfPaper.entries.map { it to it.title },
            onPick = { onChange(settings.copy(paper = it)) },
        )
    }
}

@Composable
private fun PdfPreview(shown: PreviewPage?, running: Boolean, error: String?, onPage: (Int) -> Unit) {
    Box(
        modifier = Modifier
            .fillMaxWidth()
            .height(280.dp)
            .background(MaterialTheme.colorScheme.surfaceVariant),
        contentAlignment = Alignment.Center,
    ) {
        if (shown != null) {
            Image(
                bitmap = shown.bitmap.asImageBitmap(),
                contentDescription = tr("PDF output"),
                contentScale = ContentScale.Fit,
                modifier = Modifier
                    .fillMaxSize()
                    .padding(10.dp)
                    .alpha(if (running) 0.4f else 1f),
            )

            if (shown.count > 1) {
                Row(
                    modifier = Modifier
                        .align(Alignment.BottomCenter)
                        .padding(bottom = 6.dp)
                        .background(
                            MaterialTheme.colorScheme.surface.copy(alpha = 0.9f),
                            MaterialTheme.shapes.large,
                        ),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    val previous = tr("Previous page")
                    val next = tr("Next page")
                    NamedIconButton(name = previous, onClick = { onPage((shown.index - 1).coerceAtLeast(0)) }) {
                        Icon(NetloomIcons.ChevronLeft, contentDescription = previous, modifier = Modifier.size(20.dp))
                    }
                    Text(
                        text = "${shown.index + 1} / ${shown.count}",
                        style = MaterialTheme.typography.labelLarge,
                    )
                    NamedIconButton(
                        name = next,
                        onClick = { onPage((shown.index + 1).coerceAtMost(shown.count - 1)) },
                    ) {
                        Icon(NetloomIcons.ChevronRight, contentDescription = next, modifier = Modifier.size(20.dp))
                    }
                }
            }
        } else if (error != null) {
            Text(
                text = error,
                style = MaterialTheme.typography.bodyMedium,
                textAlign = TextAlign.Center,
                modifier = Modifier.padding(24.dp),
            )
        }

        if (running) {
            CircularProgressIndicator()
        }
    }
}

@Composable
private fun PdfSwitch(label: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp)
            .clickable { onChange(!checked) },
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodyLarge,
            modifier = Modifier
                .weight(1f)
                .padding(end = 12.dp),
        )
        Switch(checked = checked, onCheckedChange = onChange)
    }
}

@Composable
private fun PdfLayerRow(title: String, chosen: Boolean, onToggle: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 44.dp)
            .clickable(onClick = onToggle),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(text = title, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
        if (chosen) {
            Icon(
                imageVector = NetloomIcons.Check,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(20.dp),
            )
        }
    }
}

@Composable
private fun <T> PdfPicker(label: String, current: T, choices: List<Pair<T, String>>, onPick: (T) -> Unit) {
    var expanded by remember { mutableStateOf(false) }

    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(text = label, style = MaterialTheme.typography.bodyLarge)
        Box(modifier = Modifier.weight(1f), contentAlignment = Alignment.CenterEnd) {
            TextButton(onClick = { expanded = true }) {
                Text(
                    text = choices.firstOrNull { it.first == current }?.second.orEmpty(),
                    textAlign = TextAlign.End,
                    modifier = Modifier.weight(1f, fill = false),
                )
                Icon(NetloomIcons.ChevronDown, contentDescription = null, modifier = Modifier.size(18.dp))
            }
            DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
                for ((value, title) in choices) {
                    DropdownMenuItem(
                        text = { Text(title) },
                        trailingIcon = if (value == current) {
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
                            expanded = false
                            if (value != current) onPick(value)
                        },
                    )
                }
            }
        }
    }
}
