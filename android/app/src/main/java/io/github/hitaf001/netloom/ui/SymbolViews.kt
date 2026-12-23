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
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.VerticalDivider
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.BoardViewModel
import io.github.hitaf001.netloom.SymbolPreview
import io.github.hitaf001.netloom.canvas.BoardCanvas
import io.github.hitaf001.netloom.tr

private val SYMBOL_ANGLES = listOf(0, 90, 180, 270)

/**
 * Adding a symbol to the schematic: KiCad's symbol library in the app, searched by name,
 * description and keywords, with a preview, the unit and the rotation. Matches `SymbolBrowserView`
 * in `App/SymbolViews.swift`.
 */
@Composable
fun SymbolBrowserDialog(state: BoardUiState, viewModel: BoardViewModel, isWide: Boolean) {
    val browser = state.symbolBrowser
    val preview = browser.preview
    var unit by rememberSaveable(preview?.id?.toString()) { mutableIntStateOf(1) }
    var angle by rememberSaveable { mutableIntStateOf(0) }

    Dialog(
        onDismissRequest = viewModel::closePlacement,
        properties = DialogProperties(usePlatformDefaultWidth = false, dismissOnClickOutside = false),
    ) {
        ShrinkForKeyboard()

        Surface(
            modifier = if (isWide) {
                Modifier.widthIn(max = 960.dp).fillMaxWidth(0.9f).fillMaxHeight(0.92f)
            } else {
                Modifier.fillMaxSize()
            },
            shape = RoundedCornerShape(if (isWide) 24.dp else 0.dp),
            color = MaterialTheme.colorScheme.surface,
        ) {
            Column(modifier = Modifier.imePadding()) {
                Row(
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 4.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    TextButton(onClick = viewModel::closePlacement) { Text(tr("Cancel")) }
                    Text(
                        text = tr("Add symbol"),
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f).padding(horizontal = 8.dp),
                    )
                    NamedIconButton(
                        name = tr("Edit a copy"),
                        onClick = viewModel::editSymbolCopy,
                        enabled = preview != null && !browser.loading,
                    ) {
                        Icon(NetloomIcons.Edit, contentDescription = tr("Edit a copy"))
                    }
                    TextButton(
                        onClick = { viewModel.placeSymbol(unit, angle) },
                        enabled = preview != null && !browser.loading && state.canEdit,
                    ) {
                        Text(tr("Place"))
                    }
                }
                HorizontalDivider()

                val details: @Composable (Modifier) -> Unit = { modifier ->
                    SymbolDetail(
                        preview = preview,
                        error = browser.error,
                        loading = browser.loading,
                        unit = unit,
                        angle = angle,
                        onUnit = { unit = it },
                        onAngle = { angle = it },
                        modifier = modifier,
                    )
                }

                if (isWide) {
                    Row(modifier = Modifier.weight(1f)) {
                        SymbolList(state, viewModel, Modifier.width(320.dp).fillMaxHeight())
                        VerticalDivider()
                        details(Modifier.weight(1f).fillMaxHeight())
                    }
                } else {
                    details(Modifier.fillMaxWidth().height(300.dp))
                    HorizontalDivider()
                    SymbolList(state, viewModel, Modifier.weight(1f).fillMaxWidth())
                }
            }
        }
    }
}

@Composable
private fun SymbolList(state: BoardUiState, viewModel: BoardViewModel, modifier: Modifier) {
    val browser = state.symbolBrowser
    var showLibraries by remember { mutableStateOf(false) }
    var search by rememberSaveable(browser.library) { mutableStateOf(browser.query) }
    val listState = rememberLazyListState()

    LaunchedEffect(browser.matches) {
        val shown = browser.matches.items.indexOf(browser.selected)
        listState.scrollToItem(if (shown > 0) shown else 0)
    }

    Column(
        modifier = modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(modifier = Modifier.weight(1f)) {
                TextButton(onClick = { showLibraries = true }, enabled = browser.libraries.isNotEmpty()) {
                    Text(
                        text = browser.library ?: tr("All libraries"),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                    Icon(NetloomIcons.ChevronDown, contentDescription = null, modifier = Modifier.size(18.dp))
                }
                DropdownMenu(expanded = showLibraries, onDismissRequest = { showLibraries = false }) {
                    // 222 libraries: only the rows on screen are made, which needs a fixed size
                    val names = listOf<String?>(null) + browser.libraries
                    val open = names.indexOf(browser.library)
                    LazyColumn(
                        state = rememberLazyListState(initialFirstVisibleItemIndex = maxOf(0, open - 2)),
                        modifier = Modifier.size(width = 300.dp, height = minOf(420.dp, 48.dp * names.size)),
                    ) {
                        items(names, key = { it ?: "" }) { name ->
                            DropdownMenuItem(
                                text = {
                                    Text(
                                        text = name ?: tr("All libraries"),
                                        fontWeight = if (name == browser.library) FontWeight.SemiBold else null,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis,
                                    )
                                },
                                onClick = {
                                    showLibraries = false
                                    viewModel.selectSymbolLibrary(name)
                                },
                            )
                        }
                    }
                }
            }
            if (browser.loading) {
                CircularProgressIndicator(strokeWidth = 2.dp, modifier = Modifier.size(18.dp))
            }
        }

        val title = browser.title
        if (title != null) {
            Text(
                text = tr("Built-in library: %@", title),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        } else if (!browser.loading) {
            Text(
                text = tr("KiCad's symbol library is not in this build."),
                style = MaterialTheme.typography.bodySmall,
                color = NetloomWarningOrange,
            )
        }

        OutlinedTextField(
            value = search,
            onValueChange = {
                search = it
                viewModel.searchSymbols(it)
            },
            placeholder = { Text(tr("Search symbols")) },
            leadingIcon = { Icon(NetloomIcons.Search, contentDescription = null, modifier = Modifier.size(20.dp)) },
            singleLine = true,
            keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.None, autoCorrectEnabled = false),
            modifier = Modifier.fillMaxWidth(),
        )

        LazyColumn(state = listState, modifier = Modifier.weight(1f).fillMaxWidth()) {
            items(browser.matches.items, key = { it.toString() }) { id ->
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .background(
                            color = if (id == browser.selected) MaterialTheme.colorScheme.primaryContainer else Color.Transparent,
                            shape = RoundedCornerShape(8.dp),
                        )
                        .clickable { viewModel.selectSymbol(id) }
                        .padding(horizontal = 10.dp, vertical = 12.dp),
                ) {
                    Text(text = id.name, style = MaterialTheme.typography.bodyMedium, maxLines = 2, overflow = TextOverflow.Ellipsis)
                    if (browser.library == null) {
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
            if (browser.matches.more) {
                item {
                    Text(
                        text = tr("The first %lld symbols are listed; search to find others.", browser.matches.items.size),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(8.dp),
                    )
                }
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun SymbolDetail(
    preview: SymbolPreview?,
    error: String?,
    loading: Boolean,
    unit: Int,
    angle: Int,
    onUnit: (Int) -> Unit,
    onAngle: (Int) -> Unit,
    modifier: Modifier,
) {
    if (preview == null) {
        Box(modifier = modifier.padding(24.dp), contentAlignment = Alignment.Center) {
            when {
                error != null -> Text(text = error, color = NetloomWarningOrange)
                loading -> CircularProgressIndicator(strokeWidth = 2.dp, modifier = Modifier.size(24.dp))
                else -> Text(text = tr("Pick a symbol from the list."), color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
        return
    }

    Column(modifier = modifier) {
        SymbolCanvas(preview, Modifier.weight(1f).fillMaxWidth())
        Column(
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            Text(
                text = preview.id.toString(),
                style = MaterialTheme.typography.bodySmall,
                fontFamily = FontFamily.Monospace,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            if (preview.units > 1) {
                LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                    item { Text(tr("Unit"), style = MaterialTheme.typography.labelLarge) }
                    items((1..preview.units).toList()) { u ->
                        FilterChip(selected = unit == u, onClick = { onUnit(u) }, label = { Text(unitName(u)) })
                    }
                }
            }
            SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
                SYMBOL_ANGLES.forEachIndexed { i, a ->
                    SegmentedButton(
                        selected = angle == a,
                        onClick = { onAngle(a) },
                        shape = SegmentedButtonDefaults.itemShape(index = i, count = SYMBOL_ANGLES.size),
                        icon = {},
                    ) {
                        Text(text = "$a°", maxLines = 1)
                    }
                }
            }
            Text(
                text = tr("Placed in a free spot near the middle of the sheet; drag it into place."),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

/** KiCad's unit names: A ... Z, then AA, AB ... */
internal fun unitName(unit: Int): String {
    var n = unit
    val out = StringBuilder()
    while (n > 0) {
        out.insert(0, 'A' + (n - 1) % 26)
        n = (n - 1) / 26
    }
    return out.toString()
}

/** The sheet showing one symbol; it can be panned and zoomed but not edited. */
@Composable
private fun SymbolCanvas(preview: SymbolPreview, modifier: Modifier) {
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
