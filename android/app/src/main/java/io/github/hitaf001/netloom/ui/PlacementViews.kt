// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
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
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.VerticalDivider
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableDoubleStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.listSaver
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.BoardViewModel
import io.github.hitaf001.netloom.FootprintPreview
import io.github.hitaf001.netloom.PlacementSheet
import io.github.hitaf001.netloom.canvas.BoardCanvas
import io.github.hitaf001.netloom.core.FootprintId
import io.github.hitaf001.netloom.core.FootprintLibraryEntry
import io.github.hitaf001.netloom.core.FootprintLibraryState
import io.github.hitaf001.netloom.core.FootprintOrigin
import io.github.hitaf001.netloom.core.PartEditRequest
import io.github.hitaf001.netloom.core.PartKind
import io.github.hitaf001.netloom.formatMillimetres
import io.github.hitaf001.netloom.parseMillimetres
import io.github.hitaf001.netloom.tr

private val COPPER_LAYER_CHOICES = listOf(2, 4, 6)
private val ROTATION_CHOICES = listOf(0.0, 90.0, 180.0, 270.0)

/** The dialog for boards from scratch that is open, matching `App/PlacementViews.swift`. */
@Composable
fun PlacementDialog(
    state: BoardUiState,
    viewModel: BoardViewModel,
    isWide: Boolean,
    onChooseLibraryFolder: () -> Unit,
) {
    when (state.placementSheet) {
        PlacementSheet.NEW_PROJECT -> NewProjectDialog(
            onProject = viewModel::newProject,
            onBoard = viewModel::newBoard,
            onCancel = viewModel::closePlacement,
        )
        PlacementSheet.OUTLINE -> OutlineDialog(viewModel = viewModel)
        PlacementSheet.LIBRARY -> FootprintBrowserDialog(
            state = state,
            viewModel = viewModel,
            isWide = isWide,
            onChooseLibraryFolder = onChooseLibraryFolder,
        )
        PlacementSheet.NEW_PART -> PartMakerDialog(
            isWide = isWide,
            initialDemo = state.partMakerDemo,
            onDismiss = viewModel::closePlacement,
        )
        PlacementSheet.PART_KIND -> PartKindDialog(viewModel = viewModel)
        PlacementSheet.ANTENNA -> AntennaDialog(
            model = viewModel.antenna,
            board = state.board,
            isWide = isWide,
            demo = state.partDemo,
            onFootprint = { viewModel.openPartEditor(PartEditRequest(kind = PartKind.FOOTPRINT, text = it, name = null)) },
            onDismiss = {
                viewModel.antenna.cancel()
                viewModel.closePlacement()
            },
        )
        PlacementSheet.PICTURE -> PictureDialog(
            model = viewModel.picture,
            isWide = isWide,
            canPlace = state.canEdit && state.board != null && !state.isSchematicView,
            demo = state.partDemo == "logo",
            onPlace = viewModel::placePicture,
            onFootprint = { viewModel.openPartEditor(PartEditRequest(kind = PartKind.FOOTPRINT, text = it, name = null)) },
            onDismiss = viewModel::closePlacement,
        )
        PlacementSheet.VOLTAGE_DROP -> VoltageDropDialog(
            model = viewModel.flow,
            isWide = isWide,
            demo = state.partDemo,
            onDismiss = viewModel::closePlacement,
        )
        PlacementSheet.SYMBOLS -> SymbolBrowserDialog(
            state = state,
            viewModel = viewModel,
            isWide = isWide,
        )
        PlacementSheet.LOCATIONS -> LocationsDialog(
            state = state,
            viewModel = viewModel,
            isWide = isWide,
            onDismiss = viewModel::closePlacement,
        )
        null -> Unit
    }
}

@Composable
private fun MillimetreField(label: String, value: String, onChange: (String) -> Unit) {
    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(label) },
        singleLine = true,
        isError = value.isNotBlank() && parseMillimetres(value) == null,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
        modifier = Modifier.fillMaxWidth(),
    )
}

@Composable
private fun FormNote(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
}

/** Copper layers and outline of a board that is about to begin. */
class BoardStart(layers: Int = 2, width: String = "100", height: String = "80") {
    var layers by mutableIntStateOf(layers)
    var width by mutableStateOf(width)
    var height by mutableStateOf(height)

    /** In mm; null while a number is missing or out of range. */
    val size: Pair<Double, Double>?
        get() {
            val w = parseMillimetres(width)?.takeIf { it in 1.0..1000.0 } ?: return null
            val h = parseMillimetres(height)?.takeIf { it in 1.0..1000.0 } ?: return null
            return w to h
        }

    companion object {
        val Saver = listSaver<BoardStart, String>(
            save = { listOf(it.layers.toString(), it.width, it.height) },
            restore = { BoardStart(it[0].toInt(), it[1], it[2]) },
        )
    }
}

/** The form fields for a [BoardStart]. */
@Composable
fun BoardStartFields(start: BoardStart) {
    Text(tr("Copper layers"), style = MaterialTheme.typography.labelLarge)
    SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
        COPPER_LAYER_CHOICES.forEachIndexed { i, n ->
            SegmentedButton(
                selected = start.layers == n,
                onClick = { start.layers = n },
                shape = SegmentedButtonDefaults.itemShape(index = i, count = COPPER_LAYER_CHOICES.size),
            ) {
                Text("$n")
            }
        }
    }
    Text(
        text = tr("Board outline"),
        style = MaterialTheme.typography.labelLarge,
        modifier = Modifier.padding(top = 6.dp),
    )
    MillimetreField(tr("Width (mm)"), start.width) { start.width = it }
    MillimetreField(tr("Height (mm)"), start.height) { start.height = it }
    FormNote(tr("A rectangle on Edge.Cuts, in the middle of the page."))
}

/** A project from scratch: its name is enough. The schematic is drawn first, the board follows from it. */
@Composable
private fun NewProjectDialog(
    onProject: (String) -> Unit,
    onBoard: (String, Int, Double, Double) -> Unit,
    onCancel: () -> Unit,
) {
    var name by rememberSaveable { mutableStateOf("") }
    var boardOnly by rememberSaveable { mutableStateOf(false) }
    val start = rememberSaveable(saver = BoardStart.Saver) { BoardStart() }
    val size = start.size

    AlertDialog(
        onDismissRequest = onCancel,
        title = { Text(tr("New project")) },
        text = {
            Column(
                modifier = Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                OutlinedTextField(
                    value = name,
                    onValueChange = { name = it },
                    label = { Text(tr("Project name")) },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.Sentences),
                    modifier = Modifier.fillMaxWidth(),
                )
                if (!boardOnly) {
                    FormNote(
                        tr("Begins with an empty schematic: place the parts and wire them. Update PCB from schematic then puts them on the board, and asks for its size and layers."),
                    )
                }
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier
                        .fillMaxWidth()
                        .toggleable(value = boardOnly, role = Role.Switch) { boardOnly = it },
                ) {
                    Text(tr("Board only, without a schematic"), modifier = Modifier.weight(1f))
                    Switch(checked = boardOnly, onCheckedChange = null)
                }
                if (boardOnly) BoardStartFields(start)
            }
        },
        confirmButton = {
            TextButton(
                onClick = { if (!boardOnly) onProject(name) else if (size != null) onBoard(name, start.layers, size.first, size.second) },
                enabled = !boardOnly || size != null,
            ) {
                Text(tr("Create"))
            }
        },
        dismissButton = {
            TextButton(onClick = onCancel) { Text(tr("Cancel")) }
        },
    )
}

/** What comes next while nothing is on the sheet or on the board yet. */
@Composable
fun BlankHint(state: BoardUiState, onAddSymbol: () -> Unit, onUpdatePcb: () -> Unit, modifier: Modifier = Modifier) {
    Surface(
        shape = RoundedCornerShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.92f),
        shadowElevation = 4.dp,
        modifier = modifier.padding(24.dp).widthIn(max = 320.dp),
    ) {
        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(10.dp),
            modifier = Modifier.padding(18.dp),
        ) {
            Text(
                text = if (state.isSchematicView) tr("The schematic is empty") else tr("The board is empty"),
                style = MaterialTheme.typography.titleMedium,
            )
            Text(
                text = if (state.isSchematicView) {
                    tr("Place the parts, then join their pins with wires.")
                } else {
                    tr("The parts come from the schematic.")
                },
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                textAlign = TextAlign.Center,
            )
            Button(onClick = if (state.isSchematicView) onAddSymbol else onUpdatePcb) {
                Text(if (state.isSchematicView) tr("Add symbol") else tr("Update PCB from schematic"))
            }
        }
    }
}

/** A rectangular board outline added to the open board. */
@Composable
private fun OutlineDialog(viewModel: BoardViewModel) {
    val suggestion = remember { viewModel.outlineSuggestion() }
    var x by rememberSaveable { mutableStateOf(formatMillimetres(suggestion.minX)) }
    var y by rememberSaveable { mutableStateOf(formatMillimetres(suggestion.minY)) }
    var width by rememberSaveable { mutableStateOf(formatMillimetres(suggestion.width)) }
    var height by rememberSaveable { mutableStateOf(formatMillimetres(suggestion.height)) }
    val x0 = parseMillimetres(x)
    val y0 = parseMillimetres(y)
    val w = parseMillimetres(width)?.takeIf { it >= 1.0 }
    val h = parseMillimetres(height)?.takeIf { it >= 1.0 }

    AlertDialog(
        onDismissRequest = viewModel::closePlacement,
        title = { Text(tr("Board outline")) },
        text = {
            Column(
                modifier = Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                MillimetreField(tr("Left edge X (mm)"), x) { x = it }
                MillimetreField(tr("Top edge Y (mm)"), y) { y = it }
                MillimetreField(tr("Width (mm)"), width) { width = it }
                MillimetreField(tr("Height (mm)"), height) { height = it }
                FormNote(
                    tr("Adds a rectangle on Edge.Cuts. To replace the old outline, select it and delete it first."),
                )
            }
        },
        confirmButton = {
            TextButton(
                onClick = {
                    if (x0 != null && y0 != null && w != null && h != null) viewModel.addOutline(x0, y0, w, h)
                },
                enabled = x0 != null && y0 != null && w != null && h != null,
            ) {
                Text(tr("Apply"))
            }
        },
        dismissButton = {
            TextButton(onClick = viewModel::closePlacement) { Text(tr("Cancel")) }
        },
    )
}

// ---- Footprint library ----------------------------------------------------------------------

/**
 * Pick a footprint from a library, preview it and place it on the board. Side by side on wide
 * screens; on phones the list comes first and the picked footprint takes its place.
 */
@Composable
private fun FootprintBrowserDialog(
    state: BoardUiState,
    viewModel: BoardViewModel,
    isWide: Boolean,
    onChooseLibraryFolder: () -> Unit,
) {
    var reference by rememberSaveable { mutableStateOf("") }
    var value by rememberSaveable { mutableStateOf("") }
    var angle by rememberSaveable { mutableDoubleStateOf(0.0) }
    var back by rememberSaveable { mutableStateOf(false) }
    var showDetail by rememberSaveable { mutableStateOf(false) }
    val preview = state.browser.preview
    val detailOnly = !isWide && showDetail && preview != null

    Dialog(
        onDismissRequest = { if (detailOnly) showDetail = false else viewModel.closePlacement() },
        properties = DialogProperties(usePlatformDefaultWidth = false, dismissOnClickOutside = false),
    ) {
        ShrinkForKeyboard()

        Surface(
            modifier = if (isWide) {
                Modifier
                    .widthIn(max = 960.dp)
                    .fillMaxWidth(0.9f)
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
                    TextButton(
                        onClick = { if (detailOnly) showDetail = false else viewModel.closePlacement() },
                    ) {
                        Text(if (detailOnly) tr("Library") else tr("Cancel"))
                    }
                    Text(
                        text = if (state.footprintPicking) tr("Choose footprint") else tr("Add footprint"),
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier
                            .weight(1f)
                            .padding(horizontal = 8.dp),
                    )
                    if (state.footprintPicking) {
                        TextButton(
                            onClick = viewModel::pickLibraryFootprint,
                            enabled = preview != null && !state.browser.loading,
                        ) {
                            Text(tr("Choose"))
                        }
                    } else {
                        NamedIconButton(
                            name = tr("Edit a copy"),
                            onClick = viewModel::editFootprintCopy,
                            enabled = preview != null && !state.browser.loading,
                        ) {
                            Icon(NetloomIcons.Edit, contentDescription = tr("Edit a copy"))
                        }
                        TextButton(
                            onClick = { viewModel.placeFootprint(reference.trim(), value.trim(), angle, back) },
                            enabled = preview != null && !state.browser.loading && state.canEdit,
                        ) {
                            Text(tr("Place"))
                        }
                    }
                }
                HorizontalDivider()

                val list: @Composable (Modifier) -> Unit = { modifier ->
                    FootprintList(
                        state = state,
                        onSelectLibrary = viewModel::selectLibrary,
                        onSearch = viewModel::searchLibrary,
                        onChooseLibraryFolder = onChooseLibraryFolder,
                        onSelect = {
                            if (it != state.browser.selected || preview == null) {
                                viewModel.selectLibraryFootprint(it)
                            } else if (!isWide) {
                                showDetail = true
                            }
                        },
                        modifier = modifier,
                    )
                }

                if (isWide) {
                    Row(modifier = Modifier.weight(1f)) {
                        list(Modifier.width(320.dp).fillMaxHeight())
                        VerticalDivider()
                        FootprintDetail(
                            preview = preview,
                            error = state.browser.error,
                            loading = state.browser.loading,
                            reference = reference,
                            value = value,
                            angle = angle,
                            onReference = { reference = it },
                            onValue = { value = it },
                            onAngle = { angle = it },
                            back = back,
                            onBack = { back = it },
                            picking = state.footprintPicking,
                            modifier = Modifier.weight(1f).fillMaxHeight(),
                        )
                    }
                } else {
                    FootprintPreviewPane(
                        preview = preview,
                        error = state.browser.error,
                        loading = state.browser.loading,
                        modifier = Modifier.fillMaxWidth().height(210.dp),
                    )
                    HorizontalDivider()
                    if (showDetail && preview != null) {
                        Column(
                            modifier = Modifier
                                .weight(1f)
                                .fillMaxWidth()
                                .verticalScroll(rememberScrollState()),
                        ) {
                            FootprintPlacementFields(
                                preview = preview,
                                reference = reference,
                                value = value,
                                angle = angle,
                                onReference = { reference = it },
                                onValue = { value = it },
                                onAngle = { angle = it },
                                back = back,
                                onBack = { back = it },
                                picking = state.footprintPicking,
                            )
                        }
                    } else {
                        if (preview != null) {
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .clickable { showDetail = true }
                                    .padding(horizontal = 16.dp, vertical = 10.dp),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                Text(
                                    text = preview.footprint.id,
                                    style = MaterialTheme.typography.bodySmall,
                                    fontFamily = FontFamily.Monospace,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                    modifier = Modifier.weight(1f),
                                )
                                Icon(
                                    imageVector = NetloomIcons.Edit,
                                    contentDescription = tr("Reference and value"),
                                    tint = MaterialTheme.colorScheme.primary,
                                    modifier = Modifier.size(18.dp),
                                )
                                Icon(
                                    imageVector = NetloomIcons.ChevronRight,
                                    contentDescription = null,
                                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                                    modifier = Modifier.size(18.dp),
                                )
                            }
                            HorizontalDivider()
                        }
                        list(Modifier.weight(1f).fillMaxWidth())
                    }
                }
            }
        }
    }
}

@Composable
private fun libraryTitle(entry: FootprintLibraryEntry): String =
    when (entry.origin) {
        FootprintOrigin.ALL -> tr("All libraries")
        FootprintOrigin.EXAMPLES -> tr("Examples")
        FootprintOrigin.FOLDER, FootprintOrigin.PACK -> entry.name
    }

/** The folder the libraries come from, or why none were found, and the KiCad library in the app. */
@Composable
private fun LibraryFolderNotes(libraries: FootprintLibraryState) {
    val folder = libraries.folderName
    if (folder != null) {
        FormNote(tr("Folder: %@", folder))
    }
    val pack = libraries.packTitle
    if (pack != null) {
        FormNote(tr("Built-in library: %@", pack))
    }
    val problem = libraries.problem
    if (problem != null) {
        Text(text = problem, style = MaterialTheme.typography.bodySmall, color = NetloomWarningOrange)
    }
}

@Composable
private fun FootprintList(
    state: BoardUiState,
    onSelectLibrary: (String) -> Unit,
    onSearch: (String) -> Unit,
    onChooseLibraryFolder: () -> Unit,
    onSelect: (FootprintId) -> Unit,
    modifier: Modifier = Modifier,
) {
    var showLibraries by remember { mutableStateOf(false) }
    var search by rememberSaveable(state.browser.library) { mutableStateOf(state.browser.query) }
    val current = state.libraries.libraries.firstOrNull { it.name == state.browser.library }
    val matches = state.browser.matches
    val listState = rememberLazyListState()

    LaunchedEffect(matches) {
        val shown = matches.items.indexOf(state.browser.selected)
        listState.scrollToItem(if (shown > 0) shown else 0)
    }

    Column(
        modifier = modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(modifier = Modifier.weight(1f)) {
                TextButton(onClick = { showLibraries = true }) {
                    Text(
                        text = current?.let { libraryTitle(it) } ?: tr("Library"),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                    Icon(NetloomIcons.ChevronDown, contentDescription = null, modifier = Modifier.size(18.dp))
                }
                DropdownMenu(
                    expanded = showLibraries,
                    onDismissRequest = { showLibraries = false },
                ) {
                    // KiCad has 155 libraries: only the rows on screen are made, which needs a fixed size
                    val libraries = state.libraries.libraries
                    val open = libraries.indexOf(current)
                    LazyColumn(
                        state = rememberLazyListState(initialFirstVisibleItemIndex = maxOf(0, open - 2)),
                        modifier = Modifier.size(width = 300.dp, height = minOf(420.dp, 48.dp * libraries.size)),
                    ) {
                        items(libraries, key = { it.name }) { entry ->
                            DropdownMenuItem(
                                text = {
                                    Text(
                                        text = libraryTitle(entry),
                                        fontWeight = if (entry == current) FontWeight.SemiBold else null,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis,
                                    )
                                },
                                onClick = {
                                    showLibraries = false
                                    onSelectLibrary(entry.name)
                                },
                            )
                        }
                    }
                }
            }
            if (state.browser.loading) {
                CircularProgressIndicator(strokeWidth = 2.dp, modifier = Modifier.size(18.dp))
            }
            val chooseFolderLabel = tr("Choose library folder")
            NamedIconButton(name = chooseFolderLabel, onClick = onChooseLibraryFolder) {
                Icon(NetloomIcons.FolderAdd, contentDescription = chooseFolderLabel)
            }
        }

        LibraryFolderNotes(state.libraries)

        OutlinedTextField(
            value = search,
            onValueChange = {
                search = it
                onSearch(it)
            },
            placeholder = { Text(tr("Search footprints")) },
            leadingIcon = {
                Icon(NetloomIcons.Search, contentDescription = null, modifier = Modifier.size(20.dp))
            },
            singleLine = true,
            keyboardOptions = KeyboardOptions(
                capitalization = KeyboardCapitalization.None,
                autoCorrectEnabled = false,
            ),
            modifier = Modifier.fillMaxWidth(),
        )

        LazyColumn(state = listState, modifier = Modifier.weight(1f).fillMaxWidth()) {
            items(matches.items, key = { it.toString() }) { id ->
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .background(
                            color = if (id == state.browser.selected) {
                                MaterialTheme.colorScheme.primaryContainer
                            } else {
                                Color.Transparent
                            },
                            shape = RoundedCornerShape(8.dp),
                        )
                        .clickable { onSelect(id) }
                        .padding(horizontal = 10.dp, vertical = 12.dp),
                ) {
                    Text(
                        text = id.name,
                        style = MaterialTheme.typography.bodyMedium,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                    if (current?.origin == FootprintOrigin.ALL) {
                        Text(
                            text = id.library,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
            if (matches.more) {
                item {
                    FormNote(tr("The first %lld footprints are listed; search to find others.", matches.items.size))
                }
            }
        }
    }
}

@Composable
private fun FootprintPreviewPane(
    preview: FootprintPreview?,
    error: String?,
    loading: Boolean,
    modifier: Modifier = Modifier,
) {
    if (preview == null) {
        Box(modifier = modifier.padding(24.dp), contentAlignment = Alignment.Center) {
            when {
                error != null -> Text(text = error, color = NetloomWarningOrange)
                loading -> CircularProgressIndicator(strokeWidth = 2.dp, modifier = Modifier.size(24.dp))
                else -> Text(
                    text = tr("Pick a footprint from the list."),
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    } else {
        FootprintCanvas(preview = preview, modifier = modifier)
    }
}

@Composable
private fun FootprintDetail(
    preview: FootprintPreview?,
    error: String?,
    loading: Boolean,
    reference: String,
    value: String,
    angle: Double,
    onReference: (String) -> Unit,
    onValue: (String) -> Unit,
    onAngle: (Double) -> Unit,
    back: Boolean = false,
    onBack: (Boolean) -> Unit = {},
    picking: Boolean = false,
    modifier: Modifier = Modifier,
) {
    if (preview == null) {
        FootprintPreviewPane(preview = null, error = error, loading = loading, modifier = modifier)
        return
    }

    Column(modifier = modifier.verticalScroll(rememberScrollState())) {
        FootprintCanvas(preview = preview, modifier = Modifier.fillMaxWidth().height(260.dp))
        FootprintPlacementFields(
            preview = preview,
            reference = reference,
            value = value,
            angle = angle,
            onReference = onReference,
            onValue = onValue,
            onAngle = onAngle,
            back = back,
            onBack = onBack,
            picking = picking,
        )
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun FootprintPlacementFields(
    preview: FootprintPreview,
    reference: String,
    value: String,
    angle: Double,
    onReference: (String) -> Unit,
    onValue: (String) -> Unit,
    onAngle: (Double) -> Unit,
    back: Boolean = false,
    onBack: (Boolean) -> Unit = {},
    picking: Boolean = false,
) {
    Column(
        modifier = Modifier.padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Text(
            text = preview.footprint.id,
            style = MaterialTheme.typography.bodySmall,
            fontFamily = FontFamily.Monospace,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        // picking a symbol's footprint: the id is all that matters
        if (picking) {
            return@Column
        }
        OutlinedTextField(
            value = reference,
            onValueChange = onReference,
            label = { Text(tr("Reference (e.g. R12)")) },
            singleLine = true,
            keyboardOptions = KeyboardOptions(
                capitalization = KeyboardCapitalization.Characters,
                autoCorrectEnabled = false,
            ),
            modifier = Modifier.fillMaxWidth(),
        )
        OutlinedTextField(
            value = value,
            onValueChange = onValue,
            label = { Text(tr("Value (e.g. 10k)")) },
            singleLine = true,
            keyboardOptions = KeyboardOptions(autoCorrectEnabled = false),
            modifier = Modifier.fillMaxWidth(),
        )
        Text(tr("Rotation"), style = MaterialTheme.typography.labelLarge)
        SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
            ROTATION_CHOICES.forEachIndexed { i, a ->
                SegmentedButton(
                    selected = angle == a,
                    onClick = { onAngle(a) },
                    shape = SegmentedButtonDefaults.itemShape(index = i, count = ROTATION_CHOICES.size),
                    icon = {},
                ) {
                    Text(text = "${a.toInt()}°", maxLines = 1)
                }
            }
        }
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(tr("Back side"), style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
            Switch(checked = back, onCheckedChange = onBack)
        }
        FormNote(
            if (back) {
                tr("Placed on the back side below the board outline; drag it into place.")
            } else {
                tr("Placed on the front side below the board outline; drag it into place.")
            },
        )
    }
}

/** What the new part is to be. */
@Composable
private fun PartKindDialog(viewModel: BoardViewModel) {
    val choices = listOf(
        Triple(tr("From package dimensions"), NetloomIcons.Cpu) { viewModel.openPlacement(PlacementSheet.NEW_PART) },
        Triple(tr("Empty footprint"), NetloomIcons.Pad) { viewModel.newPart(PartKind.FOOTPRINT) },
        Triple(tr("Empty symbol"), NetloomIcons.Pin) { viewModel.newPart(PartKind.SYMBOL) },
        Triple(tr("Antenna"), NetloomIcons.Antenna) { viewModel.openPlacement(PlacementSheet.ANTENNA) },
        Triple(tr("Picture"), NetloomIcons.Picture) { viewModel.openPlacement(PlacementSheet.PICTURE) },
    )

    AlertDialog(
        onDismissRequest = viewModel::closePlacement,
        title = { Text(tr("New part")) },
        text = {
            Column {
                for ((title, icon, action) in choices) {
                    Row(
                        modifier = Modifier.fillMaxWidth().clickable(onClick = action).heightIn(min = 52.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(14.dp),
                    ) {
                        Icon(icon, contentDescription = null, tint = MaterialTheme.colorScheme.primary)
                        Text(text = title, style = MaterialTheme.typography.bodyLarge)
                    }
                }
            }
        },
        confirmButton = { TextButton(onClick = viewModel::closePlacement) { Text(tr("Cancel")) } },
    )
}

/** The board canvas showing one footprint; it can be panned and zoomed but not edited. */
@Composable
private fun FootprintCanvas(preview: FootprintPreview, modifier: Modifier = Modifier) {
    val board = preview.board
    val visible = remember(board) { board.slots.filter { it.defaultVisible }.map { it.id }.toSet() }

    BoardCanvas(
        board = board,
        visibleSlots = visible,
        hiddenKinds = emptySet(),
        flipped = false,
        fitToken = 0,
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
        fitBounds = preview.bounds,
        modifier = modifier,
    )
}
