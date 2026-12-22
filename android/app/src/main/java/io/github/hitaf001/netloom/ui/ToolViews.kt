// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import android.text.format.Formatter
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.core.DRCEntry
import io.github.hitaf001.netloom.core.DRCReport
import io.github.hitaf001.netloom.core.ERCEntry
import io.github.hitaf001.netloom.core.ERCReport
import io.github.hitaf001.netloom.core.ERCSeverity
import io.github.hitaf001.netloom.core.FabFileEntry
import io.github.hitaf001.netloom.core.FabPreset
import io.github.hitaf001.netloom.core.SheetEntry
import io.github.hitaf001.netloom.tr
import java.util.Locale

private const val DRC_GROUP_LIMIT = 300

private data class DrcGroup(
    val code: Int,
    val title: String,
    val isError: Boolean,
    val entries: List<DRCEntry>,
)

private fun groupDrcEntries(report: DRCReport?): List<DrcGroup> {
    if (report == null) return emptyList()
    val order = ArrayList<Int>()
    val byCode = LinkedHashMap<Int, ArrayList<DRCEntry>>()
    for (entry in report.entries) {
        var list = byCode[entry.code]
        if (list == null) {
            list = ArrayList()
            byCode[entry.code] = list
            order.add(entry.code)
        }
        list.add(entry)
    }
    return order.mapNotNull { code ->
        val list = byCode[code] ?: return@mapNotNull null
        val first = list.firstOrNull() ?: return@mapNotNull null
        DrcGroup(
            code = code,
            title = first.title,
            isError = first.isError,
            entries = list,
        )
    }
}

/**
 * Design rule check panel, matching `DRCView` in `App/ToolViews.swift`.
 * Shows error/warning counts, rule source, custom rules, notes, rule pickers and grouped markers.
 */
@Composable
fun DrcPanel(
    state: BoardUiState,
    onRunAgain: () -> Unit,
    onFocusEntry: (DRCEntry) -> Unit,
    onPickProjectRules: () -> Unit,
    onPickCustomRules: () -> Unit,
    onEditRules: () -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val report = state.drcReport
    val groups = remember(report) { groupDrcEntries(report) }

    val rulesText = when (report?.rulesSource) {
        2 -> state.projectRulesName?.let { tr("Rules: %@", it) } ?: tr("Rules: project file")
        1 -> tr("Rules: from the board file (KiCad 5)")
        0 -> tr("Rules: KiCad defaults")
        else -> ""
    }

    Column(modifier = modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = 16.dp, end = 4.dp, top = 6.dp, bottom = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = tr("Design check"),
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.weight(1f),
            )
            val runAgainLabel = tr("Run again")
            NamedIconButton(
                name = runAgainLabel,
                onClick = onRunAgain,
                enabled = !state.drcRunning && state.board != null,
            ) {
                Icon(
                    imageVector = NetloomIcons.Reset,
                    contentDescription = runAgainLabel,
                )
            }
            val closeLabel = tr("Close")
            NamedIconButton(name = closeLabel, onClick = onClose) {
                Icon(
                    imageVector = NetloomIcons.Close,
                    contentDescription = closeLabel,
                )
            }
        }
        HorizontalDivider()

        LazyColumn(
            contentPadding = PaddingValues(bottom = 24.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            item(key = "drc_summary") {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 12.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    when {
                        state.drcRunning -> {
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(10.dp),
                            ) {
                                CircularProgressIndicator(
                                    strokeWidth = 2.dp,
                                    modifier = Modifier.size(20.dp),
                                )
                                Text(
                                    text = tr("Checking…"),
                                    style = MaterialTheme.typography.bodyMedium,
                                )
                            }
                        }

                        report != null -> {
                            val errorsDesc = tr("Errors: %@", report.errors.toString())
                            val warningsDesc = tr("Warnings: %@", report.warnings.toString())
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(16.dp),
                            ) {
                                val errColor = if (report.errors > 0) {
                                    MaterialTheme.colorScheme.error
                                } else {
                                    MaterialTheme.colorScheme.onSurfaceVariant
                                }
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                                    modifier = Modifier.semantics(mergeDescendants = true) {
                                        contentDescription = errorsDesc
                                    },
                                ) {
                                    Icon(
                                        imageVector = NetloomIcons.ErrorOctagon,
                                        contentDescription = null,
                                        tint = errColor,
                                        modifier = Modifier.size(20.dp),
                                    )
                                    Text(
                                        text = report.errors.toString(),
                                        style = MaterialTheme.typography.titleMedium.copy(fontFeatureSettings = "tnum"),
                                        fontWeight = FontWeight.SemiBold,
                                        color = errColor,
                                    )
                                }

                                val warnColor = if (report.warnings > 0) {
                                    NetloomWarningOrange
                                } else {
                                    MaterialTheme.colorScheme.onSurfaceVariant
                                }
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                                    modifier = Modifier.semantics(mergeDescendants = true) {
                                        contentDescription = warningsDesc
                                    },
                                ) {
                                    Icon(
                                        imageVector = NetloomIcons.Warning,
                                        contentDescription = null,
                                        tint = warnColor,
                                        modifier = Modifier.size(20.dp),
                                    )
                                    Text(
                                        text = report.warnings.toString(),
                                        style = MaterialTheme.typography.titleMedium.copy(fontFeatureSettings = "tnum"),
                                        fontWeight = FontWeight.SemiBold,
                                        color = warnColor,
                                    )
                                }

                                Spacer(modifier = Modifier.weight(1f))

                                Text(
                                    text = String.format(Locale.US, "%.0f ms", report.milliseconds),
                                    style = MaterialTheme.typography.bodySmall.copy(fontFeatureSettings = "tnum"),
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                            }

                            if (state.drcStale) {
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                                ) {
                                    Icon(
                                        imageVector = NetloomIcons.Warning,
                                        contentDescription = null,
                                        tint = NetloomWarningOrange,
                                        modifier = Modifier.size(18.dp),
                                    )
                                    Text(
                                        text = tr("The board changed since this check"),
                                        style = MaterialTheme.typography.bodySmall,
                                        color = NetloomWarningOrange,
                                    )
                                }
                            }

                            if (rulesText.isNotEmpty()) {
                                Text(
                                    text = rulesText,
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                            }

                            val customRulesName = state.designRulesSourceName
                            if (customRulesName != null) {
                                Text(
                                    text = tr("Custom rules: %@", customRulesName),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                            }

                            if (report.note.isNotEmpty()) {
                                Text(
                                    text = report.note,
                                    style = MaterialTheme.typography.bodySmall,
                                    color = NetloomWarningOrange,
                                )
                            }
                        }

                        else -> {
                            Text(
                                text = tr("Checks clearances, shorts, holes, the board edge, courtyards and missing connections."),
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                    }
                }

                HorizontalDivider()

                if (state.canOpenBoardSetup) {
                    ToolActionRow(
                        icon = NetloomIcons.Edit,
                        title = tr("Edit rules"),
                        onClick = onEditRules,
                    )
                }
                ToolActionRow(
                    icon = NetloomIcons.Document,
                    title = if (state.projectRulesName == null) {
                        tr("Use rules from a KiCad project file…")
                    } else {
                        tr("Choose another project file…")
                    },
                    onClick = onPickProjectRules,
                )
                ToolActionRow(
                    icon = NetloomIcons.RuleList,
                    title = tr("Use custom rules (.kicad_dru)…"),
                    onClick = onPickCustomRules,
                )
            }

            if (report != null && report.entries.isEmpty() && !state.drcRunning) {
                item(key = "drc_clean") {
                    HorizontalDivider()
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 16.dp, vertical = 14.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(10.dp),
                    ) {
                        Icon(
                            imageVector = NetloomIcons.CheckCircle,
                            contentDescription = null,
                            tint = NetloomSuccessGreen,
                            modifier = Modifier.size(22.dp),
                        )
                        Text(
                            text = tr("No problems found"),
                            style = MaterialTheme.typography.titleSmall,
                            fontWeight = FontWeight.SemiBold,
                            color = NetloomSuccessGreen,
                        )
                    }
                }
            }

            for (group in groups) {
                item(key = "grp_${group.code}") {
                    HorizontalDivider()
                    SectionTitle("${group.title} (${group.entries.size})")
                }
                val shown = group.entries.take(DRC_GROUP_LIMIT)
                items(shown, key = { "drc_${it.id}" }) { entry ->
                    DrcEntryRow(
                        entry = entry,
                        focused = state.drcFocusId == entry.id,
                        onClick = { onFocusEntry(entry) },
                    )
                }
                if (group.entries.size > DRC_GROUP_LIMIT) {
                    item(key = "more_${group.code}") {
                        Text(
                            text = tr("… and %@ more", (group.entries.size - DRC_GROUP_LIMIT).toString()),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp),
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun DrcEntryRow(
    entry: DRCEntry,
    focused: Boolean,
    onClick: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 44.dp)
            .clickable(onClick = onClick)
            .padding(horizontal = 16.dp, vertical = 8.dp),
        verticalAlignment = Alignment.Top,
        horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Icon(
            imageVector = if (entry.isError) NetloomIcons.ErrorOctagon else NetloomIcons.Warning,
            contentDescription = null,
            tint = if (entry.isError) MaterialTheme.colorScheme.error else NetloomWarningOrange,
            modifier = Modifier
                .padding(top = 2.dp)
                .size(18.dp),
        )
        Text(
            text = entry.message,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurface,
            modifier = Modifier.weight(1f),
        )
        if (focused) {
            Icon(
                imageVector = NetloomIcons.Scope,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier
                    .padding(top = 2.dp)
                    .size(18.dp),
            )
        }
    }
}

private data class ErcGroup(
    val code: Int,
    val title: String,
    val severity: ERCSeverity,
    val entries: List<ERCEntry>,
)

private fun groupErcEntries(report: ERCReport?): List<ErcGroup> {
    if (report == null) return emptyList()
    val order = ArrayList<Int>()
    val byCode = LinkedHashMap<Int, ArrayList<ERCEntry>>()
    for (entry in report.entries) {
        var list = byCode[entry.code]
        if (list == null) {
            list = ArrayList()
            byCode[entry.code] = list
            order.add(entry.code)
        }
        list.add(entry)
    }
    return order.mapNotNull { code ->
        val list = byCode[code] ?: return@mapNotNull null
        val first = list.firstOrNull() ?: return@mapNotNull null
        val severity = when {
            list.any { it.isError } -> ERCSeverity.ERROR
            list.any { it.isWarning } -> ERCSeverity.WARNING
            else -> ERCSeverity.EXCLUSION
        }
        ErcGroup(
            code = code,
            title = first.title,
            severity = severity,
            entries = list,
        )
    }
}

private fun ercSheetPath(index: Int, sheets: List<SheetEntry>, rootLabel: String): String {
    if (index !in sheets.indices) return ""
    if (index == 0) return sheets[0].displayTitle(rootLabel)
    val parts = ArrayList<String>()
    var cur = index
    var guard = sheets.size
    while (cur > 0 && cur in sheets.indices && guard > 0) {
        parts.add(sheets[cur].displayTitle(rootLabel))
        cur = sheets[cur].parent
        guard -= 1
    }
    return parts.asReversed().joinToString(" › ")
}

/**
 * Schematic electrical rules check panel, matching `ERCView` in `App/ToolViews.swift`.
 * Shows description, error/warning/excluded counts, rule source, stale banner and grouped violations.
 */
@Composable
fun ErcPanel(
    state: BoardUiState,
    onRunAgain: () -> Unit,
    onFocusEntry: (ERCEntry) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val report = state.ercReport
    val groups = remember(report) { groupErcEntries(report) }
    val rootSheetLabel = tr("Root sheet")
    val sheets = state.board?.sheets ?: emptyList()

    val rulesText = if (state.ercUsedProjectRules) {
        state.projectRulesName?.let { tr("Rules: %@", it) } ?: tr("Rules: project file")
    } else {
        tr("Rules: KiCad defaults")
    }

    Column(modifier = modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = 16.dp, end = 4.dp, top = 6.dp, bottom = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = tr("Electrical Rules Check"),
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.weight(1f),
            )
            val runAgainLabel = tr("Run again")
            NamedIconButton(
                name = runAgainLabel,
                onClick = onRunAgain,
                enabled = !state.ercRunning && state.isSchematicView,
            ) {
                Icon(
                    imageVector = NetloomIcons.Reset,
                    contentDescription = runAgainLabel,
                )
            }
            val closeLabel = tr("Close")
            NamedIconButton(name = closeLabel, onClick = onClose) {
                Icon(
                    imageVector = NetloomIcons.Close,
                    contentDescription = closeLabel,
                )
            }
        }
        HorizontalDivider()

        LazyColumn(
            contentPadding = PaddingValues(bottom = 24.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            item(key = "erc_summary") {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 12.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Text(
                        text = tr("Checks pins, wires, labels, sheets, power pins and references on all sheets."),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )

                    when {
                        state.ercRunning -> {
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(10.dp),
                            ) {
                                CircularProgressIndicator(
                                    strokeWidth = 2.dp,
                                    modifier = Modifier.size(20.dp),
                                )
                                Text(
                                    text = tr("Checking…"),
                                    style = MaterialTheme.typography.bodyMedium,
                                )
                            }
                        }

                        report != null -> {
                            val errorsDesc = tr("Errors: %@", report.errors.toString())
                            val warningsDesc = tr("Warnings: %@", report.warnings.toString())
                            val excludedDesc = tr("Excluded: %@", report.excluded.toString())
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(16.dp),
                            ) {
                                val errColor = if (report.errors > 0) {
                                    MaterialTheme.colorScheme.error
                                } else {
                                    MaterialTheme.colorScheme.onSurfaceVariant
                                }
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                                    modifier = Modifier.semantics(mergeDescendants = true) {
                                        contentDescription = errorsDesc
                                    },
                                ) {
                                    Icon(
                                        imageVector = NetloomIcons.ErrorOctagon,
                                        contentDescription = null,
                                        tint = errColor,
                                        modifier = Modifier.size(20.dp),
                                    )
                                    Text(
                                        text = report.errors.toString(),
                                        style = MaterialTheme.typography.titleMedium.copy(fontFeatureSettings = "tnum"),
                                        fontWeight = FontWeight.SemiBold,
                                        color = errColor,
                                    )
                                }

                                val warnColor = if (report.warnings > 0) {
                                    NetloomWarningOrange
                                } else {
                                    MaterialTheme.colorScheme.onSurfaceVariant
                                }
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                                    modifier = Modifier.semantics(mergeDescendants = true) {
                                        contentDescription = warningsDesc
                                    },
                                ) {
                                    Icon(
                                        imageVector = NetloomIcons.Warning,
                                        contentDescription = null,
                                        tint = warnColor,
                                        modifier = Modifier.size(20.dp),
                                    )
                                    Text(
                                        text = report.warnings.toString(),
                                        style = MaterialTheme.typography.titleMedium.copy(fontFeatureSettings = "tnum"),
                                        fontWeight = FontWeight.SemiBold,
                                        color = warnColor,
                                    )
                                }

                                val exclColor = MaterialTheme.colorScheme.onSurfaceVariant
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                                    modifier = Modifier.semantics(mergeDescendants = true) {
                                        contentDescription = excludedDesc
                                    },
                                ) {
                                    Icon(
                                        imageVector = NetloomIcons.Excluded,
                                        contentDescription = null,
                                        tint = exclColor,
                                        modifier = Modifier.size(20.dp),
                                    )
                                    Text(
                                        text = report.excluded.toString(),
                                        style = MaterialTheme.typography.titleMedium.copy(fontFeatureSettings = "tnum"),
                                        fontWeight = FontWeight.SemiBold,
                                        color = exclColor,
                                    )
                                }

                                Spacer(modifier = Modifier.weight(1f))

                                Text(
                                    text = String.format(Locale.US, "%.0f ms", report.milliseconds),
                                    style = MaterialTheme.typography.bodySmall.copy(fontFeatureSettings = "tnum"),
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                            }

                            if (state.ercStale) {
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                                ) {
                                    Icon(
                                        imageVector = NetloomIcons.Warning,
                                        contentDescription = null,
                                        tint = NetloomWarningOrange,
                                        modifier = Modifier.size(18.dp),
                                    )
                                    Text(
                                        text = tr("The schematic changed since this check"),
                                        style = MaterialTheme.typography.bodySmall,
                                        color = NetloomWarningOrange,
                                    )
                                }
                            }

                            Text(
                                text = rulesText,
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                    }
                }
            }

            if (report != null && report.entries.isEmpty() && !state.ercRunning) {
                item(key = "erc_clean") {
                    HorizontalDivider()
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 16.dp, vertical = 14.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(10.dp),
                    ) {
                        Icon(
                            imageVector = NetloomIcons.CheckCircle,
                            contentDescription = null,
                            tint = NetloomSuccessGreen,
                            modifier = Modifier.size(22.dp),
                        )
                        Text(
                            text = tr("No problems found"),
                            style = MaterialTheme.typography.titleSmall,
                            fontWeight = FontWeight.SemiBold,
                            color = NetloomSuccessGreen,
                        )
                    }
                }
            }

            for (group in groups) {
                item(key = "erc_grp_${group.code}") {
                    HorizontalDivider()
                    SectionTitle("${group.title} (${group.entries.size})")
                }
                val shown = group.entries.take(DRC_GROUP_LIMIT)
                items(shown, key = { "erc_${it.id}" }) { entry ->
                    val sheetLabel = if (sheets.size > 1) {
                        ercSheetPath(entry.sheet, sheets, rootSheetLabel).takeIf { it.isNotEmpty() }
                    } else {
                        null
                    }
                    ErcEntryRow(
                        entry = entry,
                        sheetPath = sheetLabel,
                        focused = state.ercFocusId == entry.id,
                        onClick = { onFocusEntry(entry) },
                    )
                }
                if (group.entries.size > DRC_GROUP_LIMIT) {
                    item(key = "erc_more_${group.code}") {
                        Text(
                            text = tr("… and %@ more", (group.entries.size - DRC_GROUP_LIMIT).toString()),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp),
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun ErcEntryRow(
    entry: ERCEntry,
    sheetPath: String?,
    focused: Boolean,
    onClick: () -> Unit,
) {
    val (icon, tint) = when (entry.severity) {
        ERCSeverity.ERROR -> NetloomIcons.ErrorOctagon to MaterialTheme.colorScheme.error
        ERCSeverity.WARNING -> NetloomIcons.Warning to NetloomWarningOrange
        ERCSeverity.EXCLUSION -> NetloomIcons.Excluded to MaterialTheme.colorScheme.onSurfaceVariant
    }

    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 44.dp)
            .clickable(onClick = onClick)
            .padding(horizontal = 16.dp, vertical = 8.dp),
        verticalAlignment = Alignment.Top,
        horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Icon(
            imageVector = icon,
            contentDescription = null,
            tint = tint,
            modifier = Modifier
                .padding(top = 2.dp)
                .size(18.dp),
        )
        Column(
            modifier = Modifier.weight(1f),
            verticalArrangement = Arrangement.spacedBy(2.dp),
        ) {
            val textColor = if (entry.isExcluded) {
                MaterialTheme.colorScheme.onSurfaceVariant
            } else {
                MaterialTheme.colorScheme.onSurface
            }
            // The message repeats the group title for most checks; the items (pin, wire,
            // label) say which one it is.
            if (entry.message != entry.title || entry.items.isEmpty()) {
                Text(
                    text = entry.message,
                    style = MaterialTheme.typography.bodyMedium,
                    color = textColor,
                )
            }
            for (item in entry.items.take(3)) {
                Text(
                    text = item.description,
                    style = MaterialTheme.typography.bodyMedium,
                    color = textColor,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            if (sheetPath != null) {
                Text(
                    text = sheetPath,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
        if (focused) {
            Icon(
                imageVector = NetloomIcons.Scope,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier
                    .padding(top = 2.dp)
                    .size(18.dp),
            )
        }
    }
}

/**
 * Fabrication files panel, matching `FabView` in `App/ToolViews.swift`, plus Android share
 * (FileProvider) and "View Gerber" to open the generated outputs directly in the Gerber viewer.
 */
@Composable
fun FabPanel(
    state: BoardUiState,
    onSelectPreset: (FabPreset) -> Unit,
    onSetUseAuxOrigin: (Boolean) -> Unit,
    onRunDRC: () -> Unit,
    onFillZones: () -> Unit,
    onCancelZoneFill: () -> Unit,
    onExportZip: () -> Unit,
    onShareZip: () -> Unit,
    onViewGerber: () -> Unit,
    onExportFile: (FabFileEntry) -> Unit,
    onShareFile: (FabFileEntry) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val context = LocalContext.current
    val pkg = state.fabPackage
    val hasZip = pkg != null && (pkg.zip.isNotEmpty() || pkg.boardZip.isNotEmpty())
    var showPresetMenu by remember { mutableStateOf(false) }

    Column(modifier = modifier.fillMaxWidth()) {
        PanelHeader(title = tr("Fabrication files"), onClose = onClose)
        HorizontalDivider()

        LazyColumn(
            contentPadding = PaddingValues(bottom = 24.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            item(key = "fab_options") {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 12.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Text(
                        text = tr(
                            "Gerber (RS-274X X2) for every copper, solder mask, paste and silkscreen layer and the board outline, Excellon drill files, a bill of materials and a placement file. Standard files every board house accepts.",
                        ),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }

                // Board house preset selector
                Box(modifier = Modifier.fillMaxWidth()) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(min = 48.dp)
                            .clickable { showPresetMenu = true }
                            .padding(horizontal = 16.dp, vertical = 8.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = tr("Board house"),
                            style = MaterialTheme.typography.bodyLarge,
                            modifier = Modifier.weight(1f),
                        )
                        Text(
                            text = presetLabel(state.fabPreset),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.primary,
                            fontWeight = FontWeight.Medium,
                        )
                        Spacer(modifier = Modifier.width(4.dp))
                        Icon(
                            imageVector = NetloomIcons.ChevronDown,
                            contentDescription = null,
                            tint = MaterialTheme.colorScheme.primary,
                            modifier = Modifier.size(18.dp),
                        )
                    }

                    DropdownMenu(
                        expanded = showPresetMenu,
                        onDismissRequest = { showPresetMenu = false },
                    ) {
                        for (preset in FabPreset.entries) {
                            DropdownMenuItem(
                                text = { Text(presetLabel(preset)) },
                                trailingIcon = if (preset == state.fabPreset) {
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
                                    showPresetMenu = false
                                    onSelectPreset(preset)
                                },
                            )
                        }
                    }
                }

                if (state.fabPreset != FabPreset.GENERIC) {
                    Text(
                        text = tr(
                            "Upload the Gerber ZIP as the board files. For assembly, upload the BOM and the placement (CPL) file on their own.",
                        ),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(start = 16.dp, end = 16.dp, bottom = 8.dp),
                    )
                }

                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(min = 48.dp)
                        .clickable { onSetUseAuxOrigin(!state.fabUseAuxOrigin) }
                        .padding(horizontal = 16.dp, vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = tr("Coordinates from the drill/place origin"),
                        style = MaterialTheme.typography.bodyMedium,
                        modifier = Modifier
                            .weight(1f)
                            .padding(end = 12.dp),
                    )
                    Switch(
                        checked = state.fabUseAuxOrigin,
                        onCheckedChange = onSetUseAuxOrigin,
                    )
                }
            }

            if (state.fabZonesMayBeStale || state.zoneFillRunning) {
                item(key = "fab_stale_zones") {
                    HorizontalDivider()
                    WarningBanner(
                        text = tr(
                            "This board has copper zones and was edited here. Use Fill zones before ordering, or the copper may be wrong.",
                        ),
                    ) {
                        if (state.zoneFillRunning) {
                            ZoneFillInlineProgress(
                                progress = state.zoneFillProgress,
                                onCancel = onCancelZoneFill,
                            )
                        } else if (state.canEdit) {
                            OutlinedButton(
                                onClick = onFillZones,
                                contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp),
                            ) {
                                Icon(
                                    imageVector = NetloomIcons.FillZones,
                                    contentDescription = null,
                                    modifier = Modifier.size(18.dp),
                                )
                                Spacer(modifier = Modifier.width(6.dp))
                                Text(tr("Fill zones"))
                            }
                        }
                    }
                }
            }

            item(key = "fab_drc_status") {
                HorizontalDivider()
                val report = state.drcReport
                when {
                    state.drcRunning -> {
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 16.dp, vertical = 12.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(10.dp),
                        ) {
                            CircularProgressIndicator(
                                strokeWidth = 2.dp,
                                modifier = Modifier.size(18.dp),
                            )
                            Text(
                                text = tr("Checking…"),
                                style = MaterialTheme.typography.bodyMedium,
                            )
                        }
                    }

                    report != null && !state.drcStale -> {
                        val clean = report.errors == 0
                        val tint = if (clean) NetloomSuccessGreen else MaterialTheme.colorScheme.error
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 16.dp, vertical = 12.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(10.dp),
                        ) {
                            Icon(
                                imageVector = if (clean) NetloomIcons.CheckCircle else NetloomIcons.ErrorOctagon,
                                contentDescription = null,
                                tint = tint,
                                modifier = Modifier.size(20.dp),
                            )
                            Text(
                                text = if (clean) {
                                    tr("Design check: no errors")
                                } else {
                                    tr("Design check: %@ errors", report.errors.toString())
                                },
                                style = MaterialTheme.typography.bodyMedium,
                                fontWeight = FontWeight.Medium,
                                color = tint,
                            )
                        }
                    }

                    else -> {
                        ToolActionRow(
                            icon = NetloomIcons.ShieldCheck,
                            title = tr("Run the design check first"),
                            onClick = onRunDRC,
                        )
                    }
                }
            }

            if (state.fabRunning) {
                item(key = "fab_running") {
                    HorizontalDivider()
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 16.dp, vertical = 14.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(10.dp),
                    ) {
                        CircularProgressIndicator(
                            strokeWidth = 2.dp,
                            modifier = Modifier.size(20.dp),
                        )
                        Text(
                            text = tr("Making the files…"),
                            style = MaterialTheme.typography.bodyMedium,
                        )
                    }
                }
            }

            if (pkg != null && !state.fabRunning) {
                item(key = "fab_actions") {
                    HorizontalDivider()
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 16.dp, vertical = 12.dp),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        Button(
                            onClick = onExportZip,
                            enabled = hasZip,
                            modifier = Modifier.fillMaxWidth(),
                        ) {
                            Icon(
                                imageVector = NetloomIcons.Save,
                                contentDescription = null,
                                modifier = Modifier.size(18.dp),
                            )
                            Spacer(modifier = Modifier.width(8.dp))
                            Text(
                                text = if (state.fabPreset == FabPreset.GENERIC) {
                                    tr("Save ZIP…")
                                } else {
                                    tr("Save Gerber ZIP…")
                                },
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }

                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                        ) {
                            OutlinedButton(
                                onClick = onShareZip,
                                enabled = hasZip,
                                contentPadding = PaddingValues(horizontal = 12.dp, vertical = 8.dp),
                                modifier = Modifier.weight(1f),
                            ) {
                                Icon(
                                    imageVector = NetloomIcons.Share,
                                    contentDescription = null,
                                    modifier = Modifier.size(18.dp),
                                )
                                Spacer(modifier = Modifier.width(6.dp))
                                Text(
                                    text = tr("Share"),
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                )
                            }

                            OutlinedButton(
                                onClick = onViewGerber,
                                enabled = hasZip,
                                contentPadding = PaddingValues(horizontal = 12.dp, vertical = 8.dp),
                                modifier = Modifier.weight(1f),
                            ) {
                                Icon(
                                    imageVector = NetloomIcons.Eye,
                                    contentDescription = null,
                                    modifier = Modifier.size(18.dp),
                                )
                                Spacer(modifier = Modifier.width(6.dp))
                                Text(
                                    text = tr("View Gerber"),
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                )
                            }
                        }
                    }
                }

                if (pkg.warnings.isNotEmpty()) {
                    item(key = "fab_warnings_div") { HorizontalDivider() }
                    items(pkg.warnings.indices.toList(), key = { "fw_$it" }) { idx ->
                        WarningBanner(text = pkg.warnings[idx])
                    }
                }

                item(key = "fab_files_header") {
                    HorizontalDivider()
                    SectionTitle(tr("Files"))
                }

                items(pkg.files, key = { "ff_${it.id}" }) { file ->
                    val sizeText = Formatter.formatFileSize(context, file.size.toLong())
                    FabFileRow(
                        file = file,
                        sizeText = sizeText,
                        showIndividualExport = state.fabPreset != FabPreset.GENERIC && file.data != null,
                        onExport = { onExportFile(file) },
                        onShare = { onShareFile(file) },
                    )
                }
            }
        }
    }
}

@Composable
private fun presetLabel(preset: FabPreset): String = when (preset) {
    FabPreset.GENERIC -> tr("Any board house")
    FabPreset.JLCPCB -> "JLCPCB"
    FabPreset.PCBWAY -> "PCBWay"
}

private fun fabFileIcon(kind: String): ImageVector = when (kind) {
    "gerber" -> NetloomIcons.Layers
    "drill" -> NetloomIcons.Hole
    "bom" -> NetloomIcons.RuleList
    "positions" -> NetloomIcons.Scope
    else -> NetloomIcons.Document
}

@Composable
private fun FabFileRow(
    file: FabFileEntry,
    sizeText: String,
    showIndividualExport: Boolean,
    onExport: () -> Unit,
    onShare: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 44.dp)
            .padding(
                start = 16.dp,
                end = if (showIndividualExport) 4.dp else 16.dp,
                top = 4.dp,
                bottom = 4.dp,
            ),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Icon(
            imageVector = fabFileIcon(file.kind),
            contentDescription = null,
            tint = MaterialTheme.colorScheme.primary,
            modifier = Modifier.size(18.dp),
        )
        Text(
            text = file.name,
            style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f),
        )
        Text(
            text = sizeText,
            style = MaterialTheme.typography.labelSmall.copy(fontFeatureSettings = "tnum"),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        if (showIndividualExport) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                val saveFileLabel = tr("Save %@", file.name)
                NamedIconButton(
                    name = saveFileLabel,
                    onClick = onExport,
                    modifier = Modifier.size(36.dp),
                ) {
                    Icon(
                        imageVector = NetloomIcons.Save,
                        contentDescription = saveFileLabel,
                        tint = MaterialTheme.colorScheme.primary,
                        modifier = Modifier.size(18.dp),
                    )
                }
                val shareFileLabel = tr("Share %@", file.name)
                NamedIconButton(
                    name = shareFileLabel,
                    onClick = onShare,
                    modifier = Modifier.size(36.dp),
                ) {
                    Icon(
                        imageVector = NetloomIcons.Share,
                        contentDescription = shareFileLabel,
                        tint = MaterialTheme.colorScheme.primary,
                        modifier = Modifier.size(18.dp),
                    )
                }
            }
        }
    }
}

@Composable
private fun ToolActionRow(
    icon: ImageVector,
    title: String,
    onClick: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp)
            .clickable(onClick = onClick)
            .padding(horizontal = 16.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Icon(
            imageVector = icon,
            contentDescription = null,
            tint = MaterialTheme.colorScheme.primary,
            modifier = Modifier.size(20.dp),
        )
        Text(
            text = title,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.primary,
        )
    }
}

@Composable
private fun WarningBanner(
    text: String,
    action: (@Composable () -> Unit)? = null,
) {
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 16.dp, vertical = 8.dp),
        shape = RoundedCornerShape(10.dp),
        color = NetloomWarningOrange.copy(alpha = 0.1f),
        border = BorderStroke(1.dp, NetloomWarningOrange.copy(alpha = 0.35f)),
    ) {
        Column(
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 10.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Row(
                verticalAlignment = Alignment.Top,
                horizontalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                Icon(
                    imageVector = NetloomIcons.Warning,
                    contentDescription = null,
                    tint = NetloomWarningOrange,
                    modifier = Modifier
                        .padding(top = 2.dp)
                        .size(18.dp),
                )
                Text(
                    text = text,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurface,
                )
            }
            if (action != null) {
                action()
            }
        }
    }
}
