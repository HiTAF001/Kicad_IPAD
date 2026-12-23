// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import android.net.Uri
import android.view.WindowManager
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.ime
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButtonDefaults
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
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.compose.ui.window.DialogWindowProvider
import io.github.hitaf001.netloom.canvas.BoardCanvas
import io.github.hitaf001.netloom.core.FileReader
import io.github.hitaf001.netloom.core.PartEditorModel
import io.github.hitaf001.netloom.core.PartField
import io.github.hitaf001.netloom.core.PartInstaller
import io.github.hitaf001.netloom.core.PartKind
import io.github.hitaf001.netloom.core.PartMessage
import io.github.hitaf001.netloom.core.PartTool
import io.github.hitaf001.netloom.core.safeLibraryName
import io.github.hitaf001.netloom.tr
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/*
 * Footprint and symbol editor: the part on a grid with drawing tools, and its fields, items and check
 * beside it. core/PartEditor.kt holds the state. Matches App/PartEditorViews.swift on the iPad.
 */

/** What the side of the editor shows. */
private enum class PartPage { PROPERTIES, ITEMS, CHECK }

/** Drawn over the part while a polygon or a line is being made (the iPad's orange). */
private const val TOOL_COLOR = 0xFFF28C1A.toInt()

/**
 * [canPlace]: the open board or schematic takes this kind of part; [onPlace] gets the library name.
 * [demo]: select, draw or check, for the automatic pictures.
 */
@Composable
fun PartEditorDialog(
    model: PartEditorModel,
    isWide: Boolean,
    canPlace: Boolean,
    onPlace: (String) -> Unit,
    onClose: () -> Unit,
    demo: String? = null,
) {
    var page by remember(model) { mutableStateOf(PartPage.PROPERTIES) }
    var showDiscard by remember(model) { mutableStateOf(false) }

    val leave: () -> Unit = {
        model.commitDraft()
        if (model.modified) showDiscard = true else onClose()
    }

    LaunchedEffect(model, demo) {
        when (demo) {
            "select" -> model.entries.firstOrNull()?.let { model.select(listOf(it.item)) }
            "draw" -> model.demoPolygon()
            "check" -> {
                model.demoMistakes()
                page = PartPage.CHECK
            }
        }
    }

    Dialog(
        // back: first the tool, then the selection, then the editor
        onDismissRequest = {
            when {
                model.tool != null -> model.chooseTool(null)
                model.selectSeveral -> model.chooseSelectSeveral(false)
                model.selection.isNotEmpty() -> model.select(emptyList())
                else -> leave()
            }
        },
        properties = DialogProperties(usePlatformDefaultWidth = false, dismissOnClickOutside = false),
    ) {
        // a dialog is pushed up by the keyboard unless it is told to get smaller
        val window = (LocalView.current.parent as? DialogWindowProvider)?.window
        SideEffect {
            @Suppress("DEPRECATION")
            window?.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE)
        }

        Surface(modifier = Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.surface) {
            Column {
                TopBar(model = model, canPlace = canPlace, onPlace = onPlace, onLeave = leave)
                HorizontalDivider()
                val error = model.openError
                if (error != null) {
                    Text(text = error, color = NetloomWarningOrange, modifier = Modifier.padding(24.dp))
                } else {
                    Editor(model = model, isWide = isWide, page = page, onPage = { page = it })
                }
            }
        }

        if (showDiscard) {
            DiscardDialog(
                model = model,
                onSave = {
                    showDiscard = false
                    if (model.save()) onClose()
                },
                onDiscard = {
                    showDiscard = false
                    onClose()
                },
                onCancel = { showDiscard = false },
            )
        }
    }
}

@Composable
private fun DiscardDialog(model: PartEditorModel, onSave: () -> Unit, onDiscard: () -> Unit, onCancel: () -> Unit) {
    AlertDialog(
        onDismissRequest = onCancel,
        title = { Text(tr("You have unsaved changes")) },
        text = { Text(tr("%@ has unsaved edits.", model.name)) },
        confirmButton = {
            Row {
                TextButton(onClick = onDiscard) {
                    Text(tr("Continue without saving"), color = MaterialTheme.colorScheme.error)
                }
                if (model.fileUri != null) {
                    TextButton(onClick = onSave) { Text(tr("Save")) }
                }
            }
        },
        dismissButton = { TextButton(onClick = onCancel) { Text(tr("Cancel")) } },
    )
}

// ---- Top bar --------------------------------------------------------------------------------

@Composable
private fun TopBar(model: PartEditorModel, canPlace: Boolean, onPlace: (String) -> Unit, onLeave: () -> Unit) {
    var showSymbols by remember { mutableStateOf(false) }

    Row(
        modifier = Modifier.fillMaxWidth().padding(horizontal = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        NamedIconButton(name = tr("Close"), onClick = onLeave) { Icon(NetloomIcons.Close, tr("Close")) }
        Text(
            text = if (model.modified) "${model.name} •" else model.name,
            style = MaterialTheme.typography.titleMedium,
            fontWeight = FontWeight.SemiBold,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f).padding(horizontal = 4.dp),
        )
        if (model.symbolNames.size > 1) {
            NamedIconButton(name = tr("Symbols of the file"), onClick = { showSymbols = true }) {
                Icon(NetloomIcons.ListItems, tr("Symbols of the file"))
            }
        }
        if (model.openError == null) {
            NamedIconButton(name = tr("Undo"), onClick = model::undo, enabled = model.canUndo) {
                Icon(NetloomIcons.Undo, tr("Undo"))
            }
            NamedIconButton(name = tr("Redo"), onClick = model::redo, enabled = model.canRedo) {
                Icon(NetloomIcons.Redo, tr("Redo"))
            }
            ViewMenu(model)
            SaveMenu(model = model, canPlace = canPlace, onPlace = onPlace)
        }
    }

    if (showSymbols) {
        SymbolListDialog(
            names = model.symbolNames,
            current = model.name,
            onOpen = {
                showSymbols = false
                model.openSymbol(it)
            },
            onCancel = { showSymbols = false },
        )
    }
}

/** Fit, grid and layers: one button, as the top bar of a phone has no room for three. */
@Composable
private fun ViewMenu(model: PartEditorModel) {
    var expanded by remember { mutableStateOf(false) }

    Box {
        NamedIconButton(name = tr("Grid"), onClick = { expanded = true }) { Icon(NetloomIcons.Grid, tr("Grid")) }
        DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
            DropdownMenuItem(
                text = { Text(tr("Fit")) },
                leadingIcon = { Icon(NetloomIcons.Fit, contentDescription = null) },
                onClick = {
                    expanded = false
                    model.fit()
                },
            )
            HorizontalDivider()
            MenuHeading(tr("Grid"))
            for (step in model.grids) {
                DropdownMenuItem(
                    text = { Text("${gridText(step)} mm") },
                    leadingIcon = {
                        if (step == model.grid) Icon(NetloomIcons.Check, contentDescription = null, modifier = Modifier.size(20.dp))
                    },
                    onClick = {
                        expanded = false
                        model.chooseGrid(step)
                    },
                )
            }
            if (model.kind == PartKind.FOOTPRINT) {
                HorizontalDivider()
                MenuHeading(tr("Layers"))
                for (slot in model.layerSlots) {
                    val visible = model.isVisible(slot)
                    DropdownMenuItem(
                        text = { Text(slot.title) },
                        leadingIcon = { Checkbox(checked = visible, onCheckedChange = null) },
                        onClick = { model.setVisible(slot, !visible) },
                    )
                }
            }
        }
    }
}

@Composable
private fun MenuHeading(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp),
    )
}

private fun gridText(step: Double): String = step.toBigDecimal().stripTrailingZeros().toPlainString()

@Composable
private fun SaveMenu(model: PartEditorModel, canPlace: Boolean, onPlace: (String) -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var expanded by remember { mutableStateOf(false) }
    var libraryName by remember { mutableStateOf("Netloom") }
    var askLibrary by remember { mutableStateOf(false) }
    var installed by remember { mutableStateOf<List<String>?>(null) }
    var installError by remember { mutableStateOf<String?>(null) }

    val saveAs = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument(PartInstaller.KICAD_LIB_MIME),
    ) { uri: Uri? ->
        if (uri != null) model.saveTo(uri, FileReader.displayName(context, uri))
    }
    val folderPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { tree: Uri? ->
        if (tree == null) return@rememberLauncherForActivityResult
        val part = model.forLibrary()
        val library = safeLibraryName(libraryName)
        scope.launch {
            val outcome = withContext(Dispatchers.IO) {
                runCatching {
                    if (model.kind == PartKind.FOOTPRINT) {
                        PartInstaller.install(context, part, null, library, tree)
                    } else {
                        PartInstaller.install(context, null, part, library, tree)
                    }
                }
            }
            outcome.onSuccess {
                model.installed()
                installed = it
            }.onFailure {
                installError = it.message?.takeIf { text -> text.isNotBlank() } ?: context.tr("The file could not be written.")
            }
        }
    }

    Box {
        NamedIconButton(name = tr("Save"), onClick = { expanded = true }) { Icon(NetloomIcons.Save, tr("Save")) }
        DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
            if (model.fileUri != null) {
                DropdownMenuItem(
                    text = { Text(tr("Save")) },
                    leadingIcon = { Icon(NetloomIcons.Save, contentDescription = null) },
                    onClick = {
                        expanded = false
                        model.save()
                    },
                )
            }
            if (canPlace) {
                DropdownMenuItem(
                    text = {
                        Text(if (model.kind == PartKind.FOOTPRINT) tr("Place on the board") else tr("Place on the schematic"))
                    },
                    leadingIcon = { Icon(NetloomIcons.AddFootprint, contentDescription = null) },
                    onClick = {
                        expanded = false
                        model.commitDraft()
                        onPlace(safeLibraryName(libraryName))
                    },
                )
            }
            DropdownMenuItem(
                text = { Text(tr("Add to project…")) },
                leadingIcon = { Icon(NetloomIcons.FolderAdd, contentDescription = null) },
                onClick = {
                    expanded = false
                    model.commitDraft()
                    askLibrary = true
                },
            )
            DropdownMenuItem(
                text = { Text(tr("Save as…")) },
                leadingIcon = { Icon(NetloomIcons.Share, contentDescription = null) },
                onClick = {
                    expanded = false
                    model.commitDraft()
                    runCatching { saveAs.launch("${model.fileName}.${model.kind.fileExtension}") }
                },
            )
        }
    }

    if (askLibrary) {
        AlertDialog(
            onDismissRequest = { askLibrary = false },
            title = { Text(tr("Add to project")) },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Text(tr("The part goes into this library of the project; the library table gets a row for it."))
                    OutlinedTextField(
                        value = libraryName,
                        onValueChange = { libraryName = it },
                        label = { Text(tr("Library name")) },
                        singleLine = true,
                        keyboardOptions = KeyboardOptions(autoCorrectEnabled = false),
                        modifier = Modifier.fillMaxWidth(),
                    )
                }
            },
            confirmButton = {
                TextButton(
                    onClick = {
                        askLibrary = false
                        runCatching { folderPicker.launch(null) }
                    },
                ) { Text(tr("Choose project folder")) }
            },
            dismissButton = { TextButton(onClick = { askLibrary = false }) { Text(tr("Cancel")) } },
        )
    }
    installed?.let { files ->
        MessageDialog(title = tr("Part added"), text = files.joinToString("\n")) { installed = null }
    }
    installError?.let { error ->
        MessageDialog(title = tr("The part could not be added"), text = error) { installError = null }
    }
}

@Composable
private fun MessageDialog(title: String, text: String, onDismiss: () -> Unit) {
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(title) },
        text = { Text(text) },
        confirmButton = { TextButton(onClick = onDismiss) { Text(tr("OK")) } },
    )
}

// ---- Canvas ---------------------------------------------------------------------------------

@Composable
private fun Editor(model: PartEditorModel, isWide: Boolean, page: PartPage, onPage: (PartPage) -> Unit) {
    if (isWide) {
        Row(modifier = Modifier.fillMaxSize()) {
            CanvasArea(model, Modifier.weight(1f).fillMaxHeight())
            VerticalDivider()
            SidePanel(model, page, onPage, Modifier.width(340.dp).fillMaxHeight().imePadding())
        }
        return
    }

    BoxWithConstraints(modifier = Modifier.fillMaxSize().imePadding()) {
        // while typing the fields need the room more than the drawing
        val typing = WindowInsets.ime.getBottom(LocalDensity.current) > 0 || maxHeight < 440.dp
        val canvasHeight = maxHeight * (if (typing) 0.3f else 0.52f)
        Column {
            CanvasArea(model, Modifier.fillMaxWidth().height(canvasHeight))
            HorizontalDivider()
            SidePanel(model, page, onPage, Modifier.weight(1f).fillMaxWidth())
        }
    }
}

@Composable
private fun CanvasArea(model: PartEditorModel, modifier: Modifier) {
    val density = LocalDensity.current

    Box(modifier = modifier) {
        BoardCanvas(
            board = model.board,
            visibleSlots = model.visibleSlots,
            hiddenKinds = emptySet(),
            flipped = false,
            fitToken = model.fitToken,
            highlight = model.highlight,
            measureA = null,
            measureB = null,
            focus = model.focus,
            dragPreview = null,
            route = null,
            drcMarkers = emptyList(),
            drcFocus = null,
            demoStroke = null,
            onTap = model::tap,
            onDragBegin = model::dragBegin,
            onDragSnap = model::dragSnap,
            onDragEnd = model::dragEnd,
            routeBuilder = { _, _, _ -> null },
            onRouteFinished = { false },
            onStylus = {},
            fitTopInsetPx = with(density) { 56.dp.toPx() },
            fitBottomInsetPx = with(density) { 64.dp.toPx() },
            zonePolygon = model.toolPoints,
            zoneColorArgb = TOOL_COLOR,
            selectRect = model.selectRect,
            modifier = Modifier.fillMaxSize(),
        )
        HintPill(model, Modifier.align(Alignment.TopCenter).padding(horizontal = 12.dp, vertical = 10.dp))
        Column(
            modifier = Modifier.align(Alignment.BottomCenter).padding(horizontal = 8.dp, vertical = 10.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            if (model.selection.isNotEmpty() && model.tool == null) {
                FloatingBar { SelectionButtons(model) }
            }
            FloatingBar { ToolButtons(model) }
        }
    }
}

@Composable
private fun HintPill(model: PartEditorModel, modifier: Modifier) {
    val context = LocalContext.current
    val message: PartMessage? = model.message
    val tool: PartTool? = model.tool

    LaunchedEffect(message?.id) {
        if (message != null) {
            delay(if (message.isError) 6000L else 2500L)
            model.clearMessage(message.id)
        }
    }

    val text = when {
        message != null -> message.text
        tool != null -> tool.hint(context, model.toolPoints.size)
        model.selectSeveral -> tr("Tap items to add or remove them, or drag a rectangle")
        else -> return
    }
    BarSurface(modifier) {
        Text(
            text = text,
            style = MaterialTheme.typography.bodyMedium,
            color = if (message?.isError == true) NetloomWarningOrange else MaterialTheme.colorScheme.onSurface,
            textAlign = TextAlign.Center,
            modifier = Modifier.padding(horizontal = 14.dp, vertical = 8.dp),
        )
    }
}

@Composable
private fun BarSurface(modifier: Modifier = Modifier, content: @Composable () -> Unit) {
    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(24.dp),
        color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.92f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f)),
        shadowElevation = 2.dp,
        content = content,
    )
}

/** A floating bar; it scrolls when the screen is too narrow for it. */
@Composable
private fun FloatingBar(content: @Composable RowScope.() -> Unit) {
    BarSurface {
        Row(
            modifier = Modifier.horizontalScroll(rememberScrollState()).padding(horizontal = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
            content = content,
        )
    }
}

@Composable
private fun BarButton(name: String, icon: ImageVector, active: Boolean = false, tint: Color? = null, onClick: () -> Unit) {
    NamedIconButton(
        name = name,
        onClick = onClick,
        colors = if (active) {
            IconButtonDefaults.iconButtonColors(
                containerColor = MaterialTheme.colorScheme.primary,
                contentColor = MaterialTheme.colorScheme.onPrimary,
            )
        } else {
            IconButtonDefaults.iconButtonColors(contentColor = tint ?: MaterialTheme.colorScheme.onSurface)
        },
    ) {
        Icon(icon, contentDescription = name)
    }
}

@Composable
private fun SelectionButtons(model: PartEditorModel) {
    var showCopies by remember { mutableStateOf(false) }

    BarButton(tr("Rotate 90° left"), NetloomIcons.RotateLeft) { model.rotate() }
    BarButton(tr("Mirror left to right"), NetloomIcons.MirrorHorizontal) { model.mirror(leftRight = true) }
    BarButton(tr("Mirror top to bottom"), NetloomIcons.MirrorVertical) { model.mirror(leftRight = false) }
    BarButton(tr("Copies in rows"), NetloomIcons.Copies) {
        model.commitDraft()
        showCopies = true
    }
    BarButton(tr("Delete"), NetloomIcons.Delete, tint = MaterialTheme.colorScheme.error) { model.delete() }

    if (showCopies) {
        CopiesDialog(
            spacing = if (model.kind == PartKind.FOOTPRINT) 2.54 else 5.08,
            onMake = { columns, rows, dx, dy ->
                showCopies = false
                model.duplicate(columns, rows, dx, dy)
            },
            onCancel = { showCopies = false },
        )
    }
}

private fun iconOf(tool: PartTool): ImageVector = when (tool) {
    PartTool.PAD -> NetloomIcons.Pad
    PartTool.PIN -> NetloomIcons.Pin
    PartTool.LINE -> NetloomIcons.Line
    PartTool.RECT -> NetloomIcons.Rectangle
    PartTool.CIRCLE -> NetloomIcons.Circle
    PartTool.ARC -> NetloomIcons.Arc
    PartTool.POLY -> NetloomIcons.Polygon
    PartTool.TEXT -> NetloomIcons.TextFields
}

@Composable
private fun ToolButtons(model: PartEditorModel) {
    val context = LocalContext.current

    BarButton(tr("Select several items"), NetloomIcons.SelectArea, active = model.selectSeveral) {
        model.chooseSelectSeveral(!model.selectSeveral)
    }

    if (model.canFinishPolygon) {
        TextButton(onClick = model::finishPolygon) { Text(tr("Done")) }
    }

    if (model.kind == PartKind.FOOTPRINT && model.tool?.isShape == true) {
        var expanded by remember { mutableStateOf(false) }
        Box {
            TextButton(onClick = { expanded = true }) {
                Text(PartEditorModel.SHAPE_LAYERS.firstOrNull { it.first == model.layer }?.second ?: model.layer, maxLines = 1)
            }
            DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
                for ((id, name) in PartEditorModel.SHAPE_LAYERS) {
                    DropdownMenuItem(
                        text = { Text(name) },
                        onClick = {
                            expanded = false
                            model.layer = id
                        },
                    )
                }
            }
        }
    }

    for (tool in PartTool.of(model.kind)) {
        BarButton(tool.title(context), iconOf(tool), active = model.tool == tool) { model.chooseTool(tool) }
    }
}

// ---- Side panel -----------------------------------------------------------------------------

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun SidePanel(model: PartEditorModel, page: PartPage, onPage: (PartPage) -> Unit, modifier: Modifier) {
    val count = model.problems.size
    val titles = listOf(
        PartPage.PROPERTIES to tr("Properties"),
        PartPage.ITEMS to tr("Items"),
        PartPage.CHECK to if (count == 0) tr("Check") else "${tr("Check")} ($count)",
    )

    Column(modifier = modifier) {
        SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp)) {
            titles.forEachIndexed { i, (value, title) ->
                SegmentedButton(
                    selected = page == value,
                    onClick = {
                        model.commitDraft()
                        onPage(value)
                    },
                    shape = SegmentedButtonDefaults.itemShape(index = i, count = titles.size),
                    icon = {},
                ) {
                    Text(text = title, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
        }
        when (page) {
            PartPage.PROPERTIES -> FieldList(model)
            PartPage.ITEMS -> ItemList(model)
            PartPage.CHECK -> CheckList(model)
        }
    }
}

@Composable
private fun ItemList(model: PartEditorModel) {
    val state = rememberLazyListState()

    LaunchedEffect(Unit) {
        val at = model.entries.indexOfFirst { model.isSelected(it.item) }
        if (at > 0) state.scrollToItem(at)
    }

    LazyColumn(state = state, modifier = Modifier.fillMaxSize()) {
        items(model.entries, key = { "${it.type}:${it.index}" }) { entry ->
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(
                        if (model.isSelected(entry.item)) MaterialTheme.colorScheme.primary.copy(alpha = 0.18f) else Color.Transparent,
                    )
                    .clickable { model.tapEntry(entry.item) }
                    .heightIn(min = 48.dp)
                    .padding(horizontal = 16.dp, vertical = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                Text(
                    text = entry.title,
                    style = MaterialTheme.typography.bodyLarge,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                Text(
                    text = entry.detail,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    textAlign = TextAlign.End,
                )
            }
            HorizontalDivider()
        }
    }
}

@Composable
private fun CheckList(model: PartEditorModel) {
    LazyColumn(modifier = Modifier.fillMaxSize()) {
        if (model.problems.isEmpty()) {
            item {
                CheckRow(NetloomIcons.CheckCircle, NetloomSuccessGreen, tr("Nothing to correct was found."), null)
            }
        }
        itemsIndexed(model.problems) { _, problem ->
            CheckRow(
                icon = NetloomIcons.Warning,
                tint = NetloomWarningOrange,
                text = problem.text,
                onClick = if (problem.items.isEmpty()) null else ({ model.select(problem.items, showing = true) }),
            )
            HorizontalDivider()
        }
        item {
            Text(
                text = tr("Checked after every change, with KiCad's rules for library parts."),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(16.dp),
            )
        }
    }
}

@Composable
private fun CheckRow(icon: ImageVector, tint: Color, text: String, onClick: (() -> Unit)?) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .then(if (onClick != null) Modifier.clickable(onClick = onClick) else Modifier)
            .heightIn(min = 48.dp)
            .padding(horizontal = 16.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Icon(icon, contentDescription = null, tint = tint)
        Text(text = text, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.weight(1f))
    }
}

// ---- Fields ---------------------------------------------------------------------------------

/** The fields the selected items have in common, or those of the part, in the order of the core. */
@Composable
private fun FieldList(model: PartEditorModel) {
    val heading = when (model.selection.size) {
        0 -> if (model.kind == PartKind.FOOTPRINT) tr("Footprint") else tr("Symbol")
        1 -> model.titleOf(model.selection[0])
        else -> tr("%lld items", model.selection.size)
    }
    val groups = model.fields.groupBy { it.group }
    val state = rememberLazyListState()

    LaunchedEffect(model.selection) { state.scrollToItem(0) }

    LazyColumn(state = state, modifier = Modifier.fillMaxSize()) {
        if (model.selection.isEmpty() && (model.unitCount > 1 || model.bodyStyleCount > 1)) {
            item(key = "view") { ViewRows(model) }
        }
        for ((name, fields) in groups) {
            item(key = "group $name") { FieldHeading(name.ifEmpty { heading }) }
            items(fields, key = { "$name/${it.key}" }) { field -> FieldRow(model, field) }
        }
    }
}

@Composable
private fun FieldHeading(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        fontWeight = FontWeight.SemiBold,
        color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(start = 16.dp, end = 16.dp, top = 14.dp, bottom = 4.dp),
    )
}

@Composable
private fun ViewRows(model: PartEditorModel) {
    Column {
        FieldHeading(tr("Shown"))
        if (model.unitCount > 1) {
            ChoiceRow(
                label = tr("Unit"),
                current = unitName(model.unit),
                choices = (1..model.unitCount).map { "$it" to unitName(it) },
            ) { model.setView(it.toInt(), model.bodyStyle) }
        }
        if (model.bodyStyleCount > 1) {
            ChoiceRow(
                label = tr("Body style"),
                current = "${model.bodyStyle}",
                choices = (1..model.bodyStyleCount).map { "$it" to "$it" },
            ) { model.setView(model.unit, it.toInt()) }
        }
    }
}

@Composable
private fun FieldRow(model: PartEditorModel, field: PartField) {
    when (field.type) {
        "flag" -> Row(
            modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp).padding(horizontal = 16.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(text = field.label, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
            Switch(
                checked = !field.mixed && field.value == "1",
                onCheckedChange = { model.set(field.key, if (it) "1" else "0") },
            )
        }

        "choice" -> ChoiceRow(
            label = field.label,
            current = if (field.mixed) "…" else field.choices.firstOrNull { it.value == field.value }?.label ?: field.value,
            choices = field.choices.map { it.value to it.label },
        ) { model.set(field.key, it) }

        "action" -> TextButton(
            onClick = { model.set(field.key, "1") },
            modifier = Modifier.padding(horizontal = 4.dp),
        ) {
            Text(
                text = field.label,
                color = if (field.key.endsWith("remove")) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.primary,
            )
        }

        else -> TypedRow(model, field)
    }
}

/** A field that is typed; it is applied when the keyboard is finished with or something else is tapped. */
@Composable
private fun TypedRow(model: PartEditorModel, field: PartField) {
    val focus = LocalFocusManager.current
    val stored = if (field.mixed) "" else field.value
    var text by remember(field.key, model.revision) { mutableStateOf(stored) }
    var focused by remember { mutableStateOf(false) }
    val long = field.type == "long_text"
    val number = field.type == "number"

    val input: @Composable (Modifier) -> Unit = { modifier ->
        BasicTextField(
            value = text,
            onValueChange = { typed ->
                text = typed
                // numbers may be typed with a decimal comma
                val clean = if (number) typed.replace(',', '.').trim() else typed
                model.typing(field.key, if (typed == stored) null else clean)
            },
            singleLine = !long,
            maxLines = if (long) 5 else 1,
            textStyle = MaterialTheme.typography.bodyLarge.copy(
                color = MaterialTheme.colorScheme.onSurface,
                textAlign = if (long) TextAlign.Start else TextAlign.End,
            ),
            cursorBrush = SolidColor(MaterialTheme.colorScheme.primary),
            keyboardOptions = KeyboardOptions(
                autoCorrectEnabled = long,
                // the decimal pad of some keyboards has no minus sign
                keyboardType = if (number) KeyboardType.Number else KeyboardType.Text,
                imeAction = if (long) ImeAction.Default else ImeAction.Done,
            ),
            keyboardActions = KeyboardActions(
                onDone = {
                    model.commitDraft()
                    focus.clearFocus()
                },
            ),
            decorationBox = { inner ->
                Box(contentAlignment = if (long) Alignment.CenterStart else Alignment.CenterEnd) {
                    if (field.mixed && text.isEmpty()) {
                        Text("…", color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    inner()
                }
            },
            modifier = modifier
                .background(MaterialTheme.colorScheme.surfaceContainerHigh, RoundedCornerShape(8.dp))
                .padding(horizontal = 10.dp, vertical = 9.dp)
                .onFocusChanged {
                    if (focused && !it.isFocused) model.commitDraft()
                    focused = it.isFocused
                },
        )
    }

    if (long) {
        Column(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 6.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            Text(field.label, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            input(Modifier.fillMaxWidth())
        }
        return
    }

    Row(
        modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp).padding(horizontal = 16.dp, vertical = 3.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text(text = field.label, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
        input(if (number) Modifier.width(112.dp) else Modifier.weight(1.2f))
        if (field.unit.isNotEmpty()) {
            Text(
                text = field.unit,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.widthIn(min = 26.dp),
            )
        }
    }
}

/** [choices]: value to shown name. */
@Composable
internal fun ChoiceRow(label: String, current: String, choices: List<Pair<String, String>>, onPick: (String) -> Unit) {
    var expanded by remember { mutableStateOf(false) }

    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable { expanded = true }
            .heightIn(min = 48.dp)
            .padding(horizontal = 16.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text(text = label, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
        Box {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(text = current, color = MaterialTheme.colorScheme.primary, textAlign = TextAlign.End)
                Icon(
                    NetloomIcons.ChevronDown,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(18.dp),
                )
            }
            DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
                for ((value, title) in choices) {
                    DropdownMenuItem(
                        text = { Text(title) },
                        onClick = {
                            expanded = false
                            onPick(value)
                        },
                    )
                }
            }
        }
    }
}

// ---- Dialogs --------------------------------------------------------------------------------

/** How many copies, and how far apart. */
@Composable
private fun CopiesDialog(spacing: Double, onMake: (Int, Int, Double, Double) -> Unit, onCancel: () -> Unit) {
    var columns by remember { mutableIntStateOf(1) }
    var rows by remember { mutableIntStateOf(2) }
    var dx by remember { mutableStateOf("$spacing") }
    var dy by remember { mutableStateOf("$spacing") }
    val x = dx.replace(',', '.').trim().toDoubleOrNull()?.takeIf { it.isFinite() }
    val y = dy.replace(',', '.').trim().toDoubleOrNull()?.takeIf { it.isFinite() }

    AlertDialog(
        onDismissRequest = onCancel,
        title = { Text(tr("Copies in rows")) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                CountRow(tr("Columns: %lld", columns), columns) { columns = it }
                SpacingField(tr("Column spacing"), dx) { dx = it }
                DialogNote(tr("To the right; a negative spacing goes to the left."))
                CountRow(tr("Rows: %lld", rows), rows) { rows = it }
                SpacingField(tr("Row spacing"), dy) { dy = it }
                DialogNote(
                    tr("Downwards; a negative spacing goes up. The selected items are the first place, and the numbers of pads and pins count on."),
                )
            }
        },
        confirmButton = {
            TextButton(
                onClick = { if (x != null && y != null) onMake(columns, rows, x, y) },
                enabled = columns * rows >= 2 && x != null && y != null,
            ) { Text(tr("Make")) }
        },
        dismissButton = { TextButton(onClick = onCancel) { Text(tr("Cancel")) } },
    )
}

@Composable
private fun DialogNote(text: String) {
    Text(text = text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

@Composable
private fun CountRow(label: String, value: Int, onChange: (Int) -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Text(text = label, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
        TextButton(onClick = { onChange(value - 1) }, enabled = value > 1) { Text("−", style = MaterialTheme.typography.titleLarge) }
        TextButton(onClick = { onChange(value + 1) }, enabled = value < 100) { Text("+", style = MaterialTheme.typography.titleLarge) }
    }
}

@Composable
private fun SpacingField(label: String, value: String, onChange: (String) -> Unit) {
    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(label) },
        suffix = { Text("mm") },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
        modifier = Modifier.fillMaxWidth(),
    )
}

/** The symbols of a library file. */
@Composable
private fun SymbolListDialog(names: List<String>, current: String, onOpen: (String) -> Unit, onCancel: () -> Unit) {
    var search by remember { mutableStateOf("") }
    val found = if (search.isBlank()) names else names.filter { it.contains(search.trim(), ignoreCase = true) }

    AlertDialog(
        onDismissRequest = onCancel,
        title = { Text(tr("Symbols of the file")) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(
                    value = search,
                    onValueChange = { search = it },
                    placeholder = { Text(tr("Search symbols")) },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(autoCorrectEnabled = false),
                    modifier = Modifier.fillMaxWidth(),
                )
                LazyColumn(modifier = Modifier.weight(1f, fill = false)) {
                    items(found) { name ->
                        Row(
                            modifier = Modifier.fillMaxWidth().clickable { onOpen(name) }.heightIn(min = 48.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Text(text = name, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
                            if (name == current) Icon(NetloomIcons.Check, contentDescription = null)
                        }
                    }
                }
            }
        },
        confirmButton = { TextButton(onClick = onCancel) { Text(tr("Cancel")) } },
    )
}
