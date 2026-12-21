// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.core.FootprintEntry
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.NetEntry
import io.github.hitaf001.netloom.core.SchematicSymbolEntry
import io.github.hitaf001.netloom.tr
import java.util.Locale

private enum class SearchScope {
    FOOTPRINTS,
    NETS,
}

private const val RESULT_LIMIT = 300

/**
 * Search panel for footprints/symbols and nets, matching `App/SearchView.swift`.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun SearchPanel(
    board: LoadedBoard?,
    onSelectFootprint: (Int) -> Unit,
    onSelectSymbol: (SchematicSymbolEntry) -> Unit,
    onSelectNet: (Int) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    var query by rememberSaveable { mutableStateOf("") }
    var scope by rememberSaveable { mutableStateOf(SearchScope.FOOTPRINTS) }
    val isSchematic = board?.isSchematic == true
    val unnamedLabel = tr("(unnamed)")
    val backLabel = tr("back")
    val rootSheetLabel = tr("Root sheet")

    Column(modifier = modifier.fillMaxWidth()) {
        PanelHeader(title = tr("Search"), onClose = onClose)
        HorizontalDivider()

        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 10.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            OutlinedTextField(
                value = query,
                onValueChange = { query = it },
                singleLine = true,
                placeholder = {
                    Text(if (scope == SearchScope.FOOTPRINTS) "R12, U3, 10k…" else "GND, VCC, SDA…")
                },
                leadingIcon = {
                    Icon(
                        imageVector = NetloomIcons.Search,
                        contentDescription = null,
                        modifier = Modifier.size(20.dp),
                    )
                },
                trailingIcon = if (query.isNotEmpty()) {
                    {
                        val clearLabel = tr("Close")
                        NamedIconButton(name = clearLabel, onClick = { query = "" }) {
                            Icon(
                                imageVector = NetloomIcons.Close,
                                contentDescription = clearLabel,
                            )
                        }
                    }
                } else {
                    null
                },
                modifier = Modifier.fillMaxWidth(),
            )

            SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
                SegmentedButton(
                    selected = scope == SearchScope.FOOTPRINTS,
                    onClick = { scope = SearchScope.FOOTPRINTS },
                    shape = SegmentedButtonDefaults.itemShape(index = 0, count = 2),
                ) {
                    Text(
                        text = if (isSchematic) tr("Symbol") else tr("Footprint"),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                SegmentedButton(
                    selected = scope == SearchScope.NETS,
                    onClick = { scope = SearchScope.NETS },
                    shape = SegmentedButtonDefaults.itemShape(index = 1, count = 2),
                ) {
                    Text(
                        text = tr("Net"),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
        }

        HorizontalDivider()

        if (board != null) {
            when {
                scope == SearchScope.FOOTPRINTS && isSchematic -> {
                    val matches = remember(board, query) { filterSymbols(board.schematicSymbols, query) }
                    LazyColumn(
                        contentPadding = PaddingValues(vertical = 6.dp),
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        if (matches.isEmpty()) {
                            item(key = "empty_sym") {
                                EmptyResultRow(tr("No matching symbol"))
                            }
                        }
                        items(matches, key = { it.id }) { symbol ->
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .heightIn(min = 48.dp)
                                    .clickable {
                                        onSelectSymbol(symbol)
                                        onClose()
                                    }
                                    .padding(horizontal = 16.dp, vertical = 10.dp),
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                Text(
                                    text = symbol.reference.ifEmpty { unnamedLabel },
                                    style = MaterialTheme.typography.bodyLarge.copy(fontFamily = FontFamily.Monospace),
                                    modifier = Modifier.widthIn(min = 72.dp),
                                )
                                Spacer(modifier = Modifier.width(8.dp))
                                Text(
                                    text = symbol.value,
                                    style = MaterialTheme.typography.bodyMedium,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                    modifier = Modifier.weight(1f),
                                )
                                if (board.sheets.size > 1 && symbol.sheet in board.sheets.indices) {
                                    Spacer(modifier = Modifier.width(8.dp))
                                    Text(
                                        text = board.sheets[symbol.sheet].displayTitle(rootSheetLabel),
                                        style = MaterialTheme.typography.bodySmall,
                                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis,
                                    )
                                }
                            }
                        }
                    }
                }

                scope == SearchScope.FOOTPRINTS -> {
                    val matches = remember(board, query) { filterFootprints(board.footprints, query) }
                    LazyColumn(
                        contentPadding = PaddingValues(vertical = 6.dp),
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        if (matches.isEmpty()) {
                            item(key = "empty_fp") {
                                EmptyResultRow(tr("No matching footprint"))
                            }
                        }
                        items(matches, key = { it.id }) { fp ->
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .heightIn(min = 48.dp)
                                    .clickable {
                                        onSelectFootprint(fp.id)
                                        onClose()
                                    }
                                    .padding(horizontal = 16.dp, vertical = 10.dp),
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                Text(
                                    text = fp.reference.ifEmpty { unnamedLabel },
                                    style = MaterialTheme.typography.bodyLarge.copy(fontFamily = FontFamily.Monospace),
                                    modifier = Modifier.widthIn(min = 72.dp),
                                )
                                Spacer(modifier = Modifier.width(8.dp))
                                Text(
                                    text = fp.value,
                                    style = MaterialTheme.typography.bodyMedium,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                    modifier = Modifier.weight(1f),
                                )
                                if (fp.back) {
                                    Spacer(modifier = Modifier.width(8.dp))
                                    Text(
                                        text = backLabel,
                                        style = MaterialTheme.typography.labelSmall,
                                        color = NetloomWarningOrange,
                                    )
                                }
                            }
                        }
                    }
                }

                else -> {
                    val matches = remember(board, query) { filterNets(board.nets, query) }
                    LazyColumn(
                        contentPadding = PaddingValues(vertical = 6.dp),
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        if (matches.isEmpty()) {
                            item(key = "empty_net") {
                                EmptyResultRow(tr("No matching net"))
                            }
                        }
                        items(matches, key = { it.id }) { net ->
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .heightIn(min = 48.dp)
                                    .clickable {
                                        onSelectNet(net.id)
                                        onClose()
                                    }
                                    .padding(horizontal = 16.dp, vertical = 10.dp),
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                Text(
                                    text = net.name,
                                    style = MaterialTheme.typography.bodyLarge.copy(fontFamily = FontFamily.Monospace),
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun EmptyResultRow(message: String) {
    Text(
        text = message,
        style = MaterialTheme.typography.bodyMedium,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(horizontal = 16.dp, vertical = 14.dp),
    )
}

private fun filterFootprints(all: List<FootprintEntry>, rawQuery: String): List<FootprintEntry> {
    val q = rawQuery.trim()
    val cmp = Comparator<FootprintEntry> { a, b -> naturalCompare(a.reference, b.reference) }
    if (q.isEmpty()) {
        return all.sortedWith(cmp).take(RESULT_LIMIT)
    }
    val lower = q.lowercase(Locale.ROOT)
    val exact = all.filter { it.reference.equals(q, ignoreCase = true) }
    val prefix = all.filter {
        it.reference.lowercase(Locale.ROOT).startsWith(lower) && !it.reference.equals(q, ignoreCase = true)
    }.sortedWith(cmp)
    val rest = all.filter {
        !it.reference.lowercase(Locale.ROOT).startsWith(lower) &&
            (it.reference.contains(q, ignoreCase = true) || it.value.contains(q, ignoreCase = true))
    }.sortedWith(cmp)
    return (exact + prefix + rest).take(RESULT_LIMIT)
}

private fun filterSymbols(all: List<SchematicSymbolEntry>, rawQuery: String): List<SchematicSymbolEntry> {
    val q = rawQuery.trim()
    val cmp = Comparator<SchematicSymbolEntry> { a, b -> naturalCompare(a.reference, b.reference) }
    if (q.isEmpty()) {
        return all.sortedWith(cmp).take(RESULT_LIMIT)
    }
    val lower = q.lowercase(Locale.ROOT)
    val exact = all.filter { it.reference.equals(q, ignoreCase = true) }
    val prefix = all.filter {
        it.reference.lowercase(Locale.ROOT).startsWith(lower) && !it.reference.equals(q, ignoreCase = true)
    }.sortedWith(cmp)
    val rest = all.filter {
        !it.reference.lowercase(Locale.ROOT).startsWith(lower) &&
            (it.reference.contains(q, ignoreCase = true) || it.value.contains(q, ignoreCase = true))
    }.sortedWith(cmp)
    return (exact + prefix + rest).take(RESULT_LIMIT)
}

private fun filterNets(all: List<NetEntry>, rawQuery: String): List<NetEntry> {
    val q = rawQuery.trim()
    val sorted = all.sortedWith { a, b -> naturalCompare(a.name, b.name) }
    if (q.isEmpty()) return sorted.take(RESULT_LIMIT)
    return sorted.filter { it.name.contains(q, ignoreCase = true) }.take(RESULT_LIMIT)
}

/** Natural case-insensitive alphanumeric comparison (`R2` < `R10`). */
private fun naturalCompare(a: String, b: String): Int {
    var ia = 0
    var ib = 0
    val na = a.length
    val nb = b.length

    while (ia < na && ib < nb) {
        val ca = a[ia]
        val cb = b[ib]
        if (ca in '0'..'9' && cb in '0'..'9') {
            var za = ia
            while (za < na && a[za] == '0') za++
            var zb = ib
            while (zb < nb && b[zb] == '0') zb++

            var ea = za
            while (ea < na && a[ea] in '0'..'9') ea++
            var eb = zb
            while (eb < nb && b[eb] in '0'..'9') eb++

            val lenDiff = (ea - za) - (eb - zb)
            if (lenDiff != 0) return lenDiff

            var k = 0
            while (za + k < ea) {
                val diff = a[za + k] - b[zb + k]
                if (diff != 0) return diff
                k++
            }
            val leadDiff = (za - ia) - (zb - ib)
            if (leadDiff != 0) return leadDiff

            ia = ea
            ib = eb
        } else {
            val la = ca.lowercaseChar()
            val lb = cb.lowercaseChar()
            if (la != lb) return la - lb
            ia++
            ib++
        }
    }
    return (na - ia) - (nb - ib)
}
