// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Page settings, matching `App/PageSettingsViews.swift`: paper size and title block of the board or the
// open sheet, and the drawing sheet the project uses.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.core.PageSettings
import io.github.hitaf001.netloom.core.drawingSheet
import io.github.hitaf001.netloom.core.pageSettings
import io.github.hitaf001.netloom.tr
import java.math.BigDecimal
import java.math.RoundingMode
import java.time.LocalDate

private const val FIRST_COMMENTS = 4

private fun shown(size: Double): String =
    BigDecimal(size).setScale(4, RoundingMode.HALF_UP).stripTrailingZeros().toPlainString()

private fun number(text: String): Double? = text.trim().replace(',', '.').toDoubleOrNull()?.takeIf { it.isFinite() && it > 0 }

@Composable
fun PageSettingsPanel(
    state: BoardUiState,
    sheetCount: Int,
    onApply: (PageSettings, Boolean) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val board = state.board ?: return
    // the page as it was when the panel opened, and again after another sheet or an undo
    val before = remember(board) { board.pageSettings() } ?: return
    val frame = remember(board) { board.drawingSheet() }
    var page by remember(before) { mutableStateOf(before) }
    var portrait by remember(before) { mutableStateOf(before.paper != PageSettings.CUSTOM && before.height > before.width) }
    var width by remember(before) { mutableStateOf(shown(before.width)) }
    var height by remember(before) { mutableStateOf(shown(before.height)) }
    var comments by remember(before) {
        mutableIntStateOf(if (before.comments.drop(FIRST_COMMENTS).any { it.isNotEmpty() }) PageSettings.COMMENTS else FIRST_COMMENTS)
    }
    var everySheet by remember { mutableStateOf(false) }
    val custom = page.paper == PageSettings.CUSTOM

    // what the form says; null while a size of one's own is not a number
    val edited: PageSettings? = if (custom) {
        val w = number(width)
        val h = number(height)

        if (w == null || h == null) {
            null
        } else {
            // what is shown is rounded: a size nobody touched stays as it is
            page.copy(
                width = if (width == shown(before.width)) before.width else w,
                height = if (height == shown(before.height)) before.height else h,
            )
        }
    } else {
        PageSettings.paperSize(page.paper)?.let { (long, short) ->
            page.copy(width = if (portrait) short else long, height = if (portrait) long else short)
        } ?: page
    }

    Column(modifier = modifier.fillMaxWidth()) {
        PanelHeader(title = tr("Page settings"), onClose = onClose)
        HorizontalDivider()

        Column(
            modifier = Modifier
                .weight(1f)
                .fillMaxWidth()
                .imePadding()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 16.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            val customSize = tr("Custom size")
            OutputPicker(
                label = tr("Paper"),
                current = page.paper,
                choices = PageSettings.papers.map { it to if (it == PageSettings.CUSTOM) customSize else it },
            ) { page = page.copy(paper = it) }

            if (custom) {
                Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    PageField(width, tr("Width (mm)"), { width = it }, Modifier.weight(1f), isNumber = true)
                    PageField(height, tr("Height (mm)"), { height = it }, Modifier.weight(1f), isNumber = true)
                }
            } else {
                OutputSwitch(tr("Portrait"), portrait) { portrait = it }
                edited?.let { PageValue(tr("Size"), "${shown(it.width)} × ${shown(it.height)} mm") }
            }

            SectionTitle(tr("Title block"))
            PageField(page.title, tr("Title"), { page = page.copy(title = it) })
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                PageField(page.date, tr("Date"), { page = page.copy(date = it) }, Modifier.weight(1f))
                TextButton(onClick = { page = page.copy(date = LocalDate.now().toString()) }) { Text(tr("Today")) }
            }
            PageField(page.revision, tr("Revision"), { page = page.copy(revision = it) })
            PageField(page.company, tr("Company"), { page = page.copy(company = it) })

            SectionTitle(tr("Comments"))
            for (k in 0 until comments) {
                PageField(page.comments[k], tr("Comment %lld", k + 1), { text ->
                    page = page.copy(comments = page.comments.mapIndexed { i, old -> if (i == k) text else old })
                })
            }
            if (comments < PageSettings.COMMENTS) {
                TextButton(onClick = { comments = PageSettings.COMMENTS }) { Text(tr("More comments")) }
            }

            if (sheetCount > 1) {
                OutputSwitch(tr("Change on every sheet"), everySheet) { everySheet = it }
                PageNote(tr("Only what you change here is changed on the other sheets."))
            }

            HorizontalDivider()
            PageValue(tr("Drawing sheet"), frame.first.ifEmpty { tr("KiCad's own") })
            if (frame.second.isNotEmpty()) {
                Text(
                    text = frame.second,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.error,
                )
            }
            PageNote(
                if (state.isSchematicView) {
                    tr("The border and title block around the page. The project file says which one.")
                } else {
                    tr("The border and title block of the board show in its PDF.")
                },
            )
        }

        HorizontalDivider()
        Button(
            onClick = { edited?.let { onApply(it, everySheet) } },
            enabled = edited != null && edited != before && state.canEdit,
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 10.dp),
        ) {
            Text(tr("Apply"))
        }
    }
}

@Composable
private fun PageField(
    value: String,
    label: String,
    onChange: (String) -> Unit,
    modifier: Modifier = Modifier,
    isNumber: Boolean = false,
) {
    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(label) },
        singleLine = true,
        isError = isNumber && number(value) == null,
        keyboardOptions = if (isNumber) KeyboardOptions(keyboardType = KeyboardType.Decimal) else KeyboardOptions.Default,
        modifier = modifier.fillMaxWidth(),
    )
}

@Composable
private fun PageValue(label: String, value: String) {
    Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(text = label, style = MaterialTheme.typography.bodyLarge)
        Text(
            text = value,
            style = MaterialTheme.typography.bodyLarge,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.End,
            modifier = Modifier.weight(1f),
        )
    }
}

@Composable
private fun PageNote(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
}
