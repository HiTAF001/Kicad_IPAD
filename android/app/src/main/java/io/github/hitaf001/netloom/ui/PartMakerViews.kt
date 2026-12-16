// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.VerticalDivider
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import io.github.hitaf001.netloom.canvas.BoardCanvas
import io.github.hitaf001.netloom.core.BoardBounds
import io.github.hitaf001.netloom.core.GeneratedLibraryText
import io.github.hitaf001.netloom.core.ItemType
import io.github.hitaf001.netloom.core.LibGen
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.PackageKind
import io.github.hitaf001.netloom.core.PartDraft
import io.github.hitaf001.netloom.core.PartFamily
import io.github.hitaf001.netloom.core.PartInstaller
import io.github.hitaf001.netloom.core.PickedItem
import io.github.hitaf001.netloom.core.PinElectricalType
import io.github.hitaf001.netloom.core.PinRow
import io.github.hitaf001.netloom.core.PinSide
import io.github.hitaf001.netloom.core.RangeText
import io.github.hitaf001.netloom.tr
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.concurrent.atomic.AtomicReference
import kotlin.math.max
import kotlin.math.min

private class PartPreviewHolder {
    var footprint: LoadedBoard? = null
    var symbol: LoadedBoard? = null

    fun closeAll() {
        footprint?.close()
        footprint = null
        symbol?.close()
        symbol = null
    }
}

private class PartBuildOutcome(
    val footprint: GeneratedLibraryText? = null,
    val footprintBoard: LoadedBoard? = null,
    val footprintBounds: BoardBounds? = null,
    val footprintError: String? = null,
    val symbol: GeneratedLibraryText? = null,
    val symbolBoard: LoadedBoard? = null,
    val symbolBounds: BoardBounds? = null,
    val symbolError: String? = null,
) {
    fun closeBoards() {
        footprintBoard?.close()
        symbolBoard?.close()
    }
}

/**
 * Package dimensions and a pin table in, a footprint and a symbol out, added to a KiCad project
 * folder through SAF. Counterpart of `PartMakerSheet` in `App/PartMaker.swift`.
 */
@Composable
fun PartMakerDialog(
    isWide: Boolean,
    initialDemo: Boolean,
    onDismiss: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val holder = remember { PartPreviewHolder() }

    var draft by remember { mutableStateOf(if (initialDemo) PartDraft.demo() else PartDraft()) }
    var footprint by remember { mutableStateOf<GeneratedLibraryText?>(null) }
    var symbol by remember { mutableStateOf<GeneratedLibraryText?>(null) }
    var footprintPreview by remember { mutableStateOf<LoadedBoard?>(null) }
    var symbolPreview by remember { mutableStateOf<LoadedBoard?>(null) }
    var footprintBounds by remember { mutableStateOf<BoardBounds?>(null) }
    var symbolBounds by remember { mutableStateOf<BoardBounds?>(null) }
    var footprintError by remember { mutableStateOf<String?>(null) }
    var symbolError by remember { mutableStateOf<String?>(null) }
    var fitToken by remember { mutableIntStateOf(0) }
    var firstRun by remember { mutableStateOf(true) }

    var installing by remember { mutableStateOf(false) }
    var installed by remember { mutableStateOf<List<String>?>(null) }
    var installError by remember { mutableStateOf<String?>(null) }

    DisposableEffect(Unit) {
        onDispose {
            holder.closeAll()
        }
    }

    val folderPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { treeUri ->
        val fp = footprint
        val sym = symbol
        if (treeUri == null || fp == null || sym == null) return@rememberLauncherForActivityResult
        val libraryName = draft.safeLibraryName
        installing = true
        scope.launch {
            val outcome = withContext(Dispatchers.IO) {
                runCatching {
                    PartInstaller.install(context, fp, sym, libraryName, treeUri)
                }
            }
            installing = false
            outcome.onSuccess { files ->
                installed = files
            }.onFailure { err ->
                installError = err.message?.takeIf { it.isNotBlank() } ?: context.tr("The file could not be written.")
            }
        }
    }

    LaunchedEffect(draft) {
        if (!firstRun) {
            delay(300L)
        }
        firstRun = false
        val snapshot = draft
        val libraryName = snapshot.safeLibraryName
        val pending = AtomicReference<PartBuildOutcome?>(null)
        val outcome = try {
            withContext(Dispatchers.Default) {
                buildPartPreview(snapshot, libraryName).also { pending.set(it) }
            }.also {
                pending.set(null)
            }
        } finally {
            pending.getAndSet(null)?.closeBoards()
        }

        val oldFp = holder.footprint
        val oldSym = holder.symbol
        holder.footprint = outcome.footprintBoard
        holder.symbol = outcome.symbolBoard

        footprint = outcome.footprint
        footprintPreview = outcome.footprintBoard
        footprintBounds = outcome.footprintBounds
        footprintError = outcome.footprintError
        symbol = outcome.symbol
        symbolPreview = outcome.symbolBoard
        symbolBounds = outcome.symbolBounds
        symbolError = outcome.symbolError
        fitToken += 1

        if (oldFp !== outcome.footprintBoard) oldFp?.close()
        if (oldSym !== outcome.symbolBoard) oldSym?.close()
    }

    val notes = remember(footprint, symbol) {
        (footprint?.warnings.orEmpty()) + (symbol?.warnings.orEmpty())
    }

    Dialog(
        onDismissRequest = { if (!installing) onDismiss() },
        properties = DialogProperties(
            usePlatformDefaultWidth = false,
            dismissOnBackPress = !installing,
            dismissOnClickOutside = false,
        ),
    ) {
        Surface(
            modifier = if (isWide) {
                Modifier
                    .widthIn(max = 1040.dp)
                    .fillMaxWidth(0.92f)
                    .fillMaxHeight(0.92f)
            } else {
                Modifier.fillMaxSize()
            },
            shape = RoundedCornerShape(if (isWide) 24.dp else 0.dp),
            color = MaterialTheme.colorScheme.surface,
        ) {
            Column(modifier = Modifier.imePadding()) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 8.dp, vertical = 4.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    TextButton(onClick = onDismiss, enabled = !installing) {
                        Text(tr("Cancel"))
                    }
                    Text(
                        text = tr("New part"),
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier
                            .weight(1f)
                            .padding(horizontal = 8.dp),
                    )
                    TextButton(
                        onClick = {
                            try {
                                folderPicker.launch(null)
                            } catch (_: Exception) {
                                installError = context.tr("The folder could not be read.")
                            }
                        },
                        enabled = footprint != null && symbol != null && !installing,
                    ) {
                        Text(tr("Add to project"))
                    }
                }
                HorizontalDivider()

                if (isWide) {
                    Row(modifier = Modifier.weight(1f)) {
                        PartMakerForm(
                            draft = draft,
                            onDraftChange = { draft = it },
                            warnings = emptyList(),
                            modifier = Modifier
                                .width(420.dp)
                                .fillMaxHeight(),
                        )
                        VerticalDivider()
                        PartMakerWidePreviews(
                            footprintName = footprint?.name,
                            footprintBoard = footprintPreview,
                            footprintBounds = footprintBounds,
                            footprintError = footprintError,
                            symbolName = symbol?.name,
                            symbolBoard = symbolPreview,
                            symbolBounds = symbolBounds,
                            symbolError = symbolError,
                            warnings = notes,
                            fitToken = fitToken,
                            modifier = Modifier
                                .weight(1f)
                                .fillMaxHeight(),
                        )
                    }
                } else {
                    // Fixed preview strip above the scrollable form so GLSurfaceViews never scroll.
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .height(190.dp)
                            .padding(8.dp),
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        PartPreviewBox(
                            title = footprint?.name,
                            board = footprintPreview,
                            bounds = footprintBounds,
                            error = footprintError,
                            placeholder = tr("Enter the package dimensions."),
                            fitToken = fitToken,
                            modifier = Modifier
                                .weight(1f)
                                .fillMaxHeight(),
                        )
                        PartPreviewBox(
                            title = symbol?.name,
                            board = symbolPreview,
                            bounds = symbolBounds,
                            error = symbolError,
                            placeholder = tr("Enter a name and the pins."),
                            fitToken = fitToken,
                            modifier = Modifier
                                .weight(1f)
                                .fillMaxHeight(),
                        )
                    }
                    HorizontalDivider()
                    PartMakerForm(
                        draft = draft,
                        onDraftChange = { draft = it },
                        warnings = notes,
                        modifier = Modifier
                            .weight(1f)
                            .fillMaxWidth(),
                    )
                }
            }
        }
    }

    val addedFiles = installed
    if (addedFiles != null) {
        AlertDialog(
            onDismissRequest = { installed = null },
            title = { Text(tr("Part added")) },
            text = { Text(addedFiles.joinToString("\n")) },
            confirmButton = {
                TextButton(onClick = { installed = null }) {
                    Text(tr("OK"))
                }
            },
        )
    }

    val errorText = installError
    if (errorText != null) {
        AlertDialog(
            onDismissRequest = { installError = null },
            title = { Text(tr("The part could not be added")) },
            text = { Text(errorText) },
            confirmButton = {
                TextButton(onClick = { installError = null }) {
                    Text(tr("OK"))
                }
            },
        )
    }
}

private fun buildPartPreview(draft: PartDraft, libraryName: String): PartBuildOutcome {
    var fp: GeneratedLibraryText? = null
    var fpBoard: LoadedBoard? = null
    var fpBounds: BoardBounds? = null
    var fpErr: String? = null

    try {
        val generated = LibGen.footprint(draft.packageJson())
        val board = LoadedBoard.loadFootprintPreview(generated.text, generated.name)
        val bounds = try {
            fitBox(board, PickedItem.footprint(0))
        } catch (t: Throwable) {
            board.close()
            throw t
        }
        fp = generated
        fpBoard = board
        fpBounds = bounds
    } catch (t: Throwable) {
        fpErr = t.message?.takeIf { it.isNotBlank() }
    }

    var sym: GeneratedLibraryText? = null
    var symBoard: LoadedBoard? = null
    var symBounds: BoardBounds? = null
    var symErr: String? = null

    val fpRef = fp?.let { "$libraryName:${it.name}" }.orEmpty()
    if (draft.name.isNotBlank() && draft.pins.isNotEmpty()) {
        try {
            val generated = LibGen.symbol(draft.symbolJson(fpRef))
            val board = LoadedBoard.loadSymbolPreview(generated.text, generated.name)
            val bounds = try {
                fitBox(board, PickedItem.symbol(0))
            } catch (t: Throwable) {
                board.close()
                throw t
            }
            sym = generated
            symBoard = board
            symBounds = bounds
        } catch (t: Throwable) {
            symErr = t.message?.takeIf { it.isNotBlank() }
        }
    }

    return PartBuildOutcome(
        footprint = fp,
        footprintBoard = fpBoard,
        footprintBounds = fpBounds,
        footprintError = fpErr,
        symbol = sym,
        symbolBoard = symBoard,
        symbolBounds = symBounds,
        symbolError = symErr,
    )
}

/** The part and its texts (the board bounds leave out the texts). */
private fun fitBox(board: LoadedBoard, item: PickedItem): BoardBounds {
    val b = board.bounds
    val f = board.boundsOf(item, wholeNet = false) ?: return b
    if (board.isSchematic) {
        val margin = 2.54
        return BoardBounds(
            minX = f.minX - margin,
            minY = f.minY - margin,
            maxX = f.maxX + margin,
            maxY = f.maxY + margin,
        )
    }
    var minX = min(b.minX, f.minX)
    var minY = min(b.minY, f.minY)
    var maxX = max(b.maxX, f.maxX)
    var maxY = max(b.maxY, f.maxY)
    // stats.texts only counts board-level texts, not footprint texts; scan until a run of misses.
    var i = 0
    var misses = 0
    while (i < 256 && (i < board.stats.texts || misses < 16)) {
        val tb = board.boundsOf(PickedItem(type = ItemType.TEXT.raw, index = i), wholeNet = false)
        if (tb != null) {
            minX = min(minX, tb.minX)
            minY = min(minY, tb.minY)
            maxX = max(maxX, tb.maxX)
            maxY = max(maxY, tb.maxY)
            misses = 0
        } else {
            misses += 1
        }
        i += 1
    }
    return BoardBounds(
        minX = minX,
        minY = minY,
        maxX = maxX,
        maxY = maxY,
    )
}

// ---- Previews -------------------------------------------------------------------------------

@Composable
private fun PartMakerWidePreviews(
    footprintName: String?,
    footprintBoard: LoadedBoard?,
    footprintBounds: BoardBounds?,
    footprintError: String?,
    symbolName: String?,
    symbolBoard: LoadedBoard?,
    symbolBounds: BoardBounds?,
    symbolError: String?,
    warnings: List<String>,
    fitToken: Int,
    modifier: Modifier = Modifier,
) {
    Column(
        modifier = modifier.padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        PartPreviewBox(
            title = footprintName,
            board = footprintBoard,
            bounds = footprintBounds,
            error = footprintError,
            placeholder = tr("Enter the package dimensions."),
            fitToken = fitToken,
            modifier = Modifier
                .fillMaxWidth()
                .weight(1f),
        )
        PartPreviewBox(
            title = symbolName,
            board = symbolBoard,
            bounds = symbolBounds,
            error = symbolError,
            placeholder = tr("Enter a name and the pins."),
            fitToken = fitToken,
            modifier = Modifier
                .fillMaxWidth()
                .weight(1f),
        )
        for (note in warnings) {
            Row(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Icon(
                    imageVector = NetloomIcons.Warning,
                    contentDescription = null,
                    tint = NetloomWarningOrange,
                    modifier = Modifier.size(16.dp),
                )
                Text(
                    text = note,
                    style = MaterialTheme.typography.bodySmall,
                    color = NetloomWarningOrange,
                )
            }
        }
    }
}

@Composable
private fun PartPreviewBox(
    title: String?,
    board: LoadedBoard?,
    bounds: BoardBounds?,
    error: String?,
    placeholder: String,
    fitToken: Int,
    modifier: Modifier = Modifier,
) {
    Column(
        modifier = modifier,
        verticalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        if (!title.isNullOrEmpty()) {
            Text(
                text = title,
                style = MaterialTheme.typography.bodySmall,
                fontFamily = FontFamily.Monospace,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        }
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .weight(1f)
                .clip(RoundedCornerShape(8.dp))
                .background(MaterialTheme.colorScheme.surfaceContainerLow),
            contentAlignment = Alignment.Center,
        ) {
            when {
                error != null -> Text(
                    text = error,
                    style = MaterialTheme.typography.bodySmall,
                    color = NetloomWarningOrange,
                    modifier = Modifier.padding(12.dp),
                )
                board != null -> PartPreviewCanvas(
                    board = board,
                    bounds = bounds,
                    fitToken = fitToken,
                    modifier = Modifier.fillMaxSize(),
                )
                else -> Text(
                    text = placeholder,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(12.dp),
                )
            }
        }
    }
}

@Composable
private fun PartPreviewCanvas(
    board: LoadedBoard,
    bounds: BoardBounds?,
    fitToken: Int,
    modifier: Modifier = Modifier,
) {
    val visible = remember(board) { board.slots.filter { it.defaultVisible }.map { it.id }.toSet() }
    BoardCanvas(
        board = board,
        visibleSlots = visible,
        hiddenKinds = emptySet(),
        flipped = false,
        fitToken = fitToken,
        highlight = null,
        measureA = null,
        measureB = null,
        focus = null,
        dragPreview = null,
        route = null,
        drcMarkers = emptyList(),
        drcFocus = null,
        demoStroke = null,
        onTap = { _, _ -> },
        onDragBegin = { _, _ -> false },
        onDragSnap = { it },
        onDragEnd = { false },
        routeBuilder = { _, _, _ -> null },
        onRouteFinished = { false },
        onStylus = {},
        fitBounds = bounds,
        modifier = modifier,
    )
}

// ---- Form -----------------------------------------------------------------------------------

@Composable
private fun PartMakerForm(
    draft: PartDraft,
    onDraftChange: (PartDraft) -> Unit,
    warnings: List<String>,
    modifier: Modifier = Modifier,
) {
    Column(
        modifier = modifier
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        for (note in warnings) {
            Row(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Icon(
                    imageVector = NetloomIcons.Warning,
                    contentDescription = null,
                    tint = NetloomWarningOrange,
                    modifier = Modifier.size(16.dp),
                )
                Text(text = note, style = MaterialTheme.typography.bodySmall, color = NetloomWarningOrange)
            }
        }

        PartSectionTitle(tr("Part"))
        OutlinedTextField(
            value = draft.name,
            onValueChange = { onDraftChange(draft.copy(name = it)) },
            label = { Text(tr("Part name (e.g. 74HC595)")) },
            singleLine = true,
            keyboardOptions = KeyboardOptions(
                capitalization = KeyboardCapitalization.Characters,
                autoCorrectEnabled = false,
            ),
            modifier = Modifier.fillMaxWidth(),
        )
        OutlinedTextField(
            value = draft.datasheet,
            onValueChange = { onDraftChange(draft.copy(datasheet = it)) },
            label = { Text(tr("Datasheet link")) },
            singleLine = true,
            keyboardOptions = KeyboardOptions(
                keyboardType = KeyboardType.Uri,
                capitalization = KeyboardCapitalization.None,
                autoCorrectEnabled = false,
            ),
            modifier = Modifier.fillMaxWidth(),
        )

        HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))
        PackageSection(draft = draft, onDraftChange = onDraftChange)

        HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))
        PinSection(draft = draft, onDraftChange = onDraftChange)

        HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))
        PartSectionTitle(tr("Library"))
        OutlinedTextField(
            value = draft.libraryName,
            onValueChange = { onDraftChange(draft.copy(libraryName = it)) },
            label = { Text(tr("Library name")) },
            singleLine = true,
            keyboardOptions = KeyboardOptions(
                capitalization = KeyboardCapitalization.None,
                autoCorrectEnabled = false,
            ),
            modifier = Modifier.fillMaxWidth(),
        )
        PartFormNote(
            tr(
                "In the project folder you choose, the footprint goes into %@.pretty and the symbol into %@.kicad_sym; the library tables get a row for each.",
                draft.safeLibraryName,
                draft.safeLibraryName,
            ),
        )
    }
}

@Composable
private fun PackageSection(
    draft: PartDraft,
    onDraftChange: (PartDraft) -> Unit,
) {
    var showFamilyMenu by remember { mutableStateOf(false) }

    PartSectionTitle(tr("Package"))
    Box(modifier = Modifier.fillMaxWidth()) {
        OutlinedButton(
            onClick = { showFamilyMenu = true },
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(
                text = draft.family.title(),
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f),
            )
            Icon(NetloomIcons.ChevronDown, contentDescription = null, modifier = Modifier.size(18.dp))
        }
        DropdownMenu(
            expanded = showFamilyMenu,
            onDismissRequest = { showFamilyMenu = false },
            modifier = Modifier.heightIn(max = 420.dp),
        ) {
            for (family in PartFamily.entries) {
                DropdownMenuItem(
                    text = { Text(family.title()) },
                    onClick = {
                        showFamilyMenu = false
                        onDraftChange(draft.selectFamily(family))
                    },
                )
            }
        }
    }

    when (draft.family.kind) {
        PackageKind.CHIP -> ChipFields(draft = draft, onDraftChange = onDraftChange)

        PackageKind.GULLWING_TAB -> {
            LeadCountFields(draft = draft, onDraftChange = onDraftChange)
            GullwingFields(draft = draft, onDraftChange = onDraftChange)
            RangeRow(
                label = tr("Tab width (mm)"),
                value = draft.tabWidth,
                onChange = { onDraftChange(draft.copy(tabWidth = it)) },
            )
            TabPinField(
                value = draft.tabPin,
                onChange = { onDraftChange(draft.copy(tabPin = it)) },
            )
        }

        PackageKind.TAB_SMD -> TabSmdFields(draft = draft, onDraftChange = onDraftChange)

        PackageKind.DIP -> {
            LeadCountFields(draft = draft, onDraftChange = onDraftChange)
            DecimalField(
                label = tr("Row spacing (mm)"),
                value = draft.rowSpacing,
                onChange = { onDraftChange(draft.copy(rowSpacing = it)) },
            )
            DecimalField(
                label = tr("Hole (mm)"),
                value = draft.drill,
                onChange = { onDraftChange(draft.copy(drill = it)) },
            )
        }

        PackageKind.GULLWING_DUAL, PackageKind.GULLWING_QUAD,
        PackageKind.NO_LEAD_DUAL, PackageKind.NO_LEAD_QUAD -> {
            LeadCountFields(draft = draft, onDraftChange = onDraftChange)
            if (draft.family.kind == PackageKind.GULLWING_DUAL || draft.family.kind == PackageKind.GULLWING_QUAD) {
                GullwingFields(draft = draft, onDraftChange = onDraftChange)
            } else {
                RangeRow(
                    label = tr("Body width (mm)"),
                    value = draft.bodyX,
                    onChange = { onDraftChange(draft.copy(bodyX = it)) },
                )
                RangeRow(
                    label = tr("Body length (mm)"),
                    value = draft.bodyY,
                    onChange = { onDraftChange(draft.copy(bodyY = it)) },
                )
                RangeRow(
                    label = tr("Terminal length (mm)"),
                    value = draft.leadLength,
                    onChange = { onDraftChange(draft.copy(leadLength = it)) },
                )
                RangeRow(
                    label = tr("Terminal width (mm)"),
                    value = draft.leadWidth,
                    onChange = { onDraftChange(draft.copy(leadWidth = it)) },
                )
            }

            SwitchRow(
                label = tr("Exposed pad"),
                checked = draft.exposedPad,
                onCheckedChange = { onDraftChange(draft.copy(exposedPad = it)) },
            )
            if (draft.exposedPad) {
                DecimalField(
                    label = tr("Exposed pad width (mm)"),
                    value = draft.epX,
                    onChange = { onDraftChange(draft.copy(epX = it)) },
                )
                DecimalField(
                    label = tr("Exposed pad length (mm)"),
                    value = draft.epY,
                    onChange = { onDraftChange(draft.copy(epY = it)) },
                )
            }
        }
    }

    if (draft.family.kind != PackageKind.DIP) {
        SwitchRow(
            label = tr("Hand soldering (longer pads)"),
            checked = draft.handSolder,
            onCheckedChange = { onDraftChange(draft.copy(handSolder = it)) },
        )
    }

    PartFormNote(
        when (draft.family.kind) {
            PackageKind.CHIP -> tr(
                "Sizes from the KiCad library's tables; another size takes the body and terminal length. Pads follow IPC-7351B (nominal density).",
            )
            PackageKind.TAB_SMD -> tr(
                "Pads as the datasheet's recommended land pattern: pad length along the leads, then width. Left empty, the land pattern the KiCad library uses for this lead count and pitch.",
            )
            else -> tr(
                "Type the minimum and maximum from the datasheet; one value alone is taken as exact. Pads follow IPC-7351B (nominal density), drawings the KiCad library conventions.",
            )
        },
    )
}

@Composable
private fun LeadCountFields(
    draft: PartDraft,
    onDraftChange: (PartDraft) -> Unit,
) {
    val label = if (draft.family.kind == PackageKind.GULLWING_TAB) tr("Leads (without the tab)") else tr("Pins")
    OutlinedTextField(
        value = draft.pinCount,
        onValueChange = { onDraftChange(draft.copy(pinCount = it)) },
        label = { Text(label) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
        modifier = Modifier.fillMaxWidth(),
    )
    DecimalField(
        label = tr("Pitch (mm)"),
        value = draft.pitch,
        onChange = { onDraftChange(draft.copy(pitch = it)) },
    )
}

@Composable
private fun GullwingFields(
    draft: PartDraft,
    onDraftChange: (PartDraft) -> Unit,
) {
    RangeRow(tr("Body width (mm)"), draft.bodyX) { onDraftChange(draft.copy(bodyX = it)) }
    RangeRow(tr("Body length (mm)"), draft.bodyY) { onDraftChange(draft.copy(bodyY = it)) }
    RangeRow(tr("Lead span, tip to tip (mm)"), draft.span) { onDraftChange(draft.copy(span = it)) }
    RangeRow(tr("Lead length (mm)"), draft.leadLength) { onDraftChange(draft.copy(leadLength = it)) }
    RangeRow(tr("Lead width (mm)"), draft.leadWidth) { onDraftChange(draft.copy(leadWidth = it)) }
}

@Composable
private fun ChipFields(
    draft: PartDraft,
    onDraftChange: (PartDraft) -> Unit,
) {
    var showSizes by remember { mutableStateOf(false) }
    val selected = draft.family.chipSizes.firstOrNull { it.code == draft.chipSize }
    val currentLabel = if (selected != null) "${selected.code} (${selected.metric} Metric)" else tr("Custom size")

    Box(modifier = Modifier.fillMaxWidth()) {
        OutlinedButton(
            onClick = { showSizes = true },
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(
                text = "${tr("Size")}: $currentLabel",
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f),
            )
            Icon(NetloomIcons.ChevronDown, contentDescription = null, modifier = Modifier.size(18.dp))
        }
        DropdownMenu(
            expanded = showSizes,
            onDismissRequest = { showSizes = false },
            modifier = Modifier.heightIn(max = 380.dp),
        ) {
            for (size in draft.family.chipSizes) {
                DropdownMenuItem(
                    text = { Text("${size.code} (${size.metric} Metric)") },
                    onClick = {
                        showSizes = false
                        onDraftChange(draft.copy(chipSize = size.code))
                    },
                )
            }
            DropdownMenuItem(
                text = { Text(tr("Custom size")) },
                onClick = {
                    showSizes = false
                    onDraftChange(draft.copy(chipSize = ""))
                },
            )
        }
    }

    if (draft.chipSize.isEmpty()) {
        RangeRow(tr("Body length (mm)"), draft.bodyX) { onDraftChange(draft.copy(bodyX = it)) }
        RangeRow(tr("Body width (mm)"), draft.bodyY) { onDraftChange(draft.copy(bodyY = it)) }
        RangeRow(tr("Terminal length (mm)"), draft.leadLength) { onDraftChange(draft.copy(leadLength = it)) }
    }
}

@Composable
private fun TabSmdFields(
    draft: PartDraft,
    onDraftChange: (PartDraft) -> Unit,
) {
    OutlinedTextField(
        value = draft.pinCount,
        onValueChange = { onDraftChange(draft.copy(pinCount = it)) },
        label = { Text(tr("Leads (without the tab)")) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
        modifier = Modifier.fillMaxWidth(),
    )
    OutlinedTextField(
        value = draft.pitch,
        onValueChange = { onDraftChange(draft.copy(pitch = it)) },
        label = { Text(tr("Pitch (mm)")) },
        placeholder = { Text(tr("Automatic")) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
        modifier = Modifier.fillMaxWidth(),
    )
    SwitchRow(
        label = tr("Centre lead cut (the tab takes its number)"),
        checked = draft.cutCentre,
        onCheckedChange = { onDraftChange(draft.copy(cutCentre = it)) },
    )
    TabPinField(
        value = draft.tabPin,
        onChange = { onDraftChange(draft.copy(tabPin = it)) },
    )
    SizeRow(
        label = tr("Lead pad (mm)"),
        length = draft.leadPadX,
        width = draft.leadPadY,
        onLength = { onDraftChange(draft.copy(leadPadX = it)) },
        onWidth = { onDraftChange(draft.copy(leadPadY = it)) },
    )
    SizeRow(
        label = tr("Tab pad (mm)"),
        length = draft.tabPadX,
        width = draft.tabPadY,
        onLength = { onDraftChange(draft.copy(tabPadX = it)) },
        onWidth = { onDraftChange(draft.copy(tabPadY = it)) },
    )
    OutlinedTextField(
        value = draft.landLength,
        onValueChange = { onDraftChange(draft.copy(landLength = it)) },
        label = { Text(tr("Land pattern length (mm)")) },
        placeholder = { Text(tr("Automatic")) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
        modifier = Modifier.fillMaxWidth(),
    )
    RangeRow(tr("Body along the leads (mm)"), draft.bodyX) { onDraftChange(draft.copy(bodyX = it)) }
    RangeRow(tr("Body across the leads (mm)"), draft.bodyY) { onDraftChange(draft.copy(bodyY = it)) }
}

@Composable
private fun TabPinField(value: String, onChange: (String) -> Unit) {
    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(tr("Tab pin number")) },
        placeholder = { Text(tr("Automatic")) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
        modifier = Modifier.fillMaxWidth(),
    )
}

@Composable
private fun DecimalField(label: String, value: String, onChange: (String) -> Unit) {
    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(label) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
        modifier = Modifier.fillMaxWidth(),
    )
}

@Composable
private fun RangeRow(
    label: String,
    value: RangeText,
    onChange: (RangeText) -> Unit,
) {
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(
            text = label,
            style = MaterialTheme.typography.labelMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            OutlinedTextField(
                value = value.min,
                onValueChange = { onChange(value.copy(min = it)) },
                placeholder = { Text(tr("min")) },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                modifier = Modifier.weight(1f),
            )
            Text("–", color = MaterialTheme.colorScheme.onSurfaceVariant)
            OutlinedTextField(
                value = value.max,
                onValueChange = { onChange(value.copy(max = it)) },
                placeholder = { Text(tr("max")) },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                modifier = Modifier.weight(1f),
            )
        }
    }
}

@Composable
private fun SizeRow(
    label: String,
    length: String,
    width: String,
    onLength: (String) -> Unit,
    onWidth: (String) -> Unit,
) {
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(
            text = label,
            style = MaterialTheme.typography.labelMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            OutlinedTextField(
                value = length,
                onValueChange = onLength,
                placeholder = { Text(tr("length")) },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                modifier = Modifier.weight(1f),
            )
            Text("×", color = MaterialTheme.colorScheme.onSurfaceVariant)
            OutlinedTextField(
                value = width,
                onValueChange = onWidth,
                placeholder = { Text(tr("width")) },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                modifier = Modifier.weight(1f),
            )
        }
    }
}

@Composable
private fun SwitchRow(
    label: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodyMedium,
            modifier = Modifier.weight(1f),
        )
        Switch(checked = checked, onCheckedChange = onCheckedChange)
    }
}

@Composable
private fun PinSection(
    draft: PartDraft,
    onDraftChange: (PartDraft) -> Unit,
) {
    PartSectionTitle(tr("Pins"))

    for (row in draft.pins) {
        key(row.id) {
            PinRowEditor(
                row = row,
                onChange = { updated ->
                    val current = draft.pins.indexOfFirst { it.id == row.id }
                    if (current >= 0) {
                        val next = draft.pins.toMutableList()
                        next[current] = updated
                        onDraftChange(draft.copy(pins = next))
                    }
                },
                onDelete = {
                    val current = draft.pins.indexOfFirst { it.id == row.id }
                    if (current >= 0) {
                        val next = draft.pins.toMutableList()
                        next.removeAt(current)
                        onDraftChange(draft.copy(pins = next))
                    }
                },
            )
        }
    }

    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        TextButton(
            onClick = {
                onDraftChange(draft.copy(pins = draft.pins + PinRow(number = "${draft.pins.size + 1}")))
            },
        ) {
            Icon(NetloomIcons.Plus, contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(modifier = Modifier.width(6.dp))
            Text(tr("Add pin"))
        }
        Spacer(modifier = Modifier.weight(1f))
        val targetPins = draft.footprintPinCount
        if (targetPins != null && targetPins in 1..1024 && draft.pins.size != targetPins) {
            TextButton(onClick = { onDraftChange(draft.numberPins(targetPins)) }) {
                Text(tr("Make %lld rows", targetPins))
            }
        }
    }

    if (draft.pinMismatch) {
        Text(
            text = tr("The table has %lld pins, the package %lld.", draft.pins.size, draft.footprintPinCount ?: 0),
            style = MaterialTheme.typography.bodySmall,
            color = NetloomWarningOrange,
        )
    } else {
        PartFormNote(tr("Names like ~OE or /RESET get an overbar. Same-named power pins (GND, VCC) are stacked."))
    }
}

@Composable
private fun PinRowEditor(
    row: PinRow,
    onChange: (PinRow) -> Unit,
    onDelete: () -> Unit,
) {
    var showTypeMenu by remember(row.id) { mutableStateOf(false) }
    var showSideMenu by remember(row.id) { mutableStateOf(false) }

    Surface(
        shape = RoundedCornerShape(10.dp),
        color = MaterialTheme.colorScheme.surfaceContainerLow,
        modifier = Modifier.fillMaxWidth(),
    ) {
        Column(
            modifier = Modifier.padding(8.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                OutlinedTextField(
                    value = row.number,
                    onValueChange = { onChange(row.copy(number = it)) },
                    placeholder = { Text(tr("No.")) },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(
                        capitalization = KeyboardCapitalization.Characters,
                        autoCorrectEnabled = false,
                    ),
                    modifier = Modifier.width(68.dp),
                )
                OutlinedTextField(
                    value = row.name,
                    onValueChange = { onChange(row.copy(name = it)) },
                    placeholder = { Text(tr("Name")) },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(
                        capitalization = KeyboardCapitalization.Characters,
                        autoCorrectEnabled = false,
                    ),
                    modifier = Modifier.weight(1f),
                )
                IconButton(onClick = onDelete) {
                    Icon(
                        imageVector = NetloomIcons.Delete,
                        contentDescription = tr("Delete"),
                        modifier = Modifier.size(18.dp),
                    )
                }
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Box(modifier = Modifier.weight(1f)) {
                    TextButton(onClick = { showTypeMenu = true }) {
                        Text(
                            text = "${tr("Type")}: ${row.type.title()}",
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            modifier = Modifier.weight(1f, fill = false),
                        )
                        Icon(NetloomIcons.ChevronDown, contentDescription = null, modifier = Modifier.size(16.dp))
                    }
                    DropdownMenu(
                        expanded = showTypeMenu,
                        onDismissRequest = { showTypeMenu = false },
                        modifier = Modifier.heightIn(max = 360.dp),
                    ) {
                        for (type in PinElectricalType.entries) {
                            DropdownMenuItem(
                                text = { Text(type.title()) },
                                onClick = {
                                    showTypeMenu = false
                                    onChange(row.copy(type = type))
                                },
                            )
                        }
                    }
                }
                Box(modifier = Modifier.weight(1f, fill = false)) {
                    TextButton(onClick = { showSideMenu = true }) {
                        Text(
                            text = "${tr("Side")}: ${row.side.title()}",
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            modifier = Modifier.weight(1f, fill = false),
                        )
                        Icon(NetloomIcons.ChevronDown, contentDescription = null, modifier = Modifier.size(16.dp))
                    }
                    DropdownMenu(
                        expanded = showSideMenu,
                        onDismissRequest = { showSideMenu = false },
                    ) {
                        for (side in PinSide.entries) {
                            DropdownMenuItem(
                                text = { Text(side.title()) },
                                onClick = {
                                    showSideMenu = false
                                    onChange(row.copy(side = side))
                                },
                            )
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun PartSectionTitle(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        fontWeight = FontWeight.SemiBold,
        color = MaterialTheme.colorScheme.primary,
    )
}

@Composable
private fun PartFormNote(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
}

@Composable
private fun PartFamily.title(): String = when (this) {
    PartFamily.RESISTOR -> tr("Chip resistor")
    PartFamily.CAPACITOR -> tr("Chip capacitor")
    PartFamily.INDUCTOR -> tr("Chip inductor")
    PartFamily.TO252 -> "TO-252 (DPAK)"
    PartFamily.TO263 -> "TO-263 (D²PAK)"
    PartFamily.TO268 -> "TO-268 (D³PAK)"
    else -> rawValue
}

@Composable
private fun PinElectricalType.title(): String = when (this) {
    PinElectricalType.INPUT -> tr("Input")
    PinElectricalType.OUTPUT -> tr("Output")
    PinElectricalType.BIDIRECTIONAL -> tr("Bidirectional")
    PinElectricalType.TRI_STATE -> tr("Tri-state")
    PinElectricalType.PASSIVE -> tr("Passive")
    PinElectricalType.POWER_IN -> tr("Power input")
    PinElectricalType.POWER_OUT -> tr("Power output")
    PinElectricalType.OPEN_COLLECTOR -> tr("Open collector")
    PinElectricalType.OPEN_EMITTER -> tr("Open emitter")
    PinElectricalType.NO_CONNECT -> tr("Not connected")
    PinElectricalType.UNSPECIFIED -> tr("Unspecified")
    PinElectricalType.FREE -> tr("Free pin")
}

@Composable
private fun PinSide.title(): String = when (this) {
    PinSide.AUTOMATIC -> tr("Automatic")
    PinSide.LEFT -> tr("Left")
    PinSide.RIGHT -> tr("Right")
    PinSide.TOP -> tr("Top")
    PinSide.BOTTOM -> tr("Bottom")
}
