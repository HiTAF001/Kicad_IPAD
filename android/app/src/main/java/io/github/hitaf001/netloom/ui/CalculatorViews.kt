// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.core.CalculatorResult
import io.github.hitaf001.netloom.core.CalculatorTool
import io.github.hitaf001.netloom.tr

/** What was typed stays until the app is closed: tool id -> a text for every field. */
private val typed = mutableStateMapOf<String, List<String>>()

/** The small calculators; matches `CalculatorsSheet` in `App/CalculatorViews.swift`. */
@Composable
fun CalculatorsPanel(start: String?, onClose: () -> Unit, modifier: Modifier = Modifier) {
    val tools = remember(LocalConfiguration.current) { CalculatorTool.all() }
    var open by rememberSaveable { mutableStateOf(start) }
    val index = tools.indexOfFirst { it.id == open }

    Column(modifier = modifier.fillMaxWidth()) {
        if (index >= 0) {
            BackHandler { open = null }
            BackHeader(tools[index].name, back = tr("Calculators"), onBack = { open = null }, onClose = onClose)
        } else {
            PanelHeader(title = tr("Calculators"), onClose = onClose)
        }

        HorizontalDivider()

        // a scroll place of its own for every tool
        val scroll = remember(index) { ScrollState(0) }
        Column(
            modifier = Modifier
                .weight(1f)
                .fillMaxWidth()
                .imePadding()
                .verticalScroll(scroll)
                .padding(horizontal = 16.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(if (index >= 0) 8.dp else 0.dp),
        ) {
            if (index >= 0) {
                CalculatorForm(index, tools[index])
            } else {
                for (tool in tools) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .clickable { open = tool.id }
                            .heightIn(min = 48.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(tool.name, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
                        Icon(
                            imageVector = NetloomIcons.ChevronRight,
                            contentDescription = null,
                            tint = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.size(18.dp),
                        )
                    }
                }
            }
        }
    }
}

@Composable
internal fun BackHeader(title: String, back: String, onBack: () -> Unit, onClose: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(start = 4.dp, end = 4.dp, top = 6.dp, bottom = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        TextButton(
            onClick = onBack,
            contentPadding = PaddingValues(horizontal = 8.dp, vertical = 8.dp),
            modifier = Modifier.widthIn(max = 148.dp),
        ) {
            Icon(NetloomIcons.ChevronLeft, contentDescription = null, modifier = Modifier.size(18.dp))
            Text(back, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        Text(
            text = title,
            style = MaterialTheme.typography.titleMedium,
            fontWeight = FontWeight.SemiBold,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            textAlign = TextAlign.Center,
            modifier = Modifier.weight(1f),
        )
        val closeLabel = tr("Close")
        NamedIconButton(name = closeLabel, onClick = onClose) {
            Icon(imageVector = NetloomIcons.Close, contentDescription = closeLabel)
        }
    }
}

@Composable
private fun CalculatorForm(index: Int, tool: CalculatorTool) {
    val values = typed[tool.id] ?: tool.fields.map { it.value }
    val result = remember(index, tool, values) { CalculatorResult.of(index, values) }

    fun set(k: Int, text: String) {
        typed[tool.id] = values.mapIndexed { i, old -> if (i == k) text else old }
    }

    tool.fields.forEachIndexed { k, field ->
        if (result.used.getOrElse(k) { true }) {
            if (field.kind == CalculatorTool.Kind.CHOICE) {
                OutputPicker(
                    label = field.label,
                    current = values[k],
                    choices = field.choices.mapIndexed { i, name -> i.toString() to name },
                ) { set(k, it) }
            } else {
                val plain = field.kind == CalculatorTool.Kind.NUMBER && field.unit != "°C"
                OutlinedTextField(
                    value = values[k],
                    onValueChange = { set(k, it) },
                    label = { Text(field.label) },
                    suffix = if (field.unit.isEmpty()) null else ({ Text(field.unit) }),
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(
                        autoCorrectEnabled = false,
                        keyboardType = if (plain) KeyboardType.Decimal else KeyboardType.Ascii,
                    ),
                    modifier = Modifier.fillMaxWidth(),
                )
            }
        }
    }

    if (result.error.isNotEmpty()) {
        Text(result.error, style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.error)
    }

    SelectionContainer {
        Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            for (row in result.rows) {
                CalculatorRow(row)
            }
        }
    }

    HorizontalDivider()
    Text(tool.note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    TextButton(onClick = { typed.remove(tool.id) }, enabled = typed.containsKey(tool.id)) { Text(tr("Start values")) }
}

@Composable
private fun CalculatorRow(row: CalculatorResult.Row) {
    when (row.kind) {
        CalculatorResult.Kind.HEADING -> Text(
            text = row.label,
            style = MaterialTheme.typography.labelLarge,
            color = MaterialTheme.colorScheme.primary,
            fontWeight = FontWeight.SemiBold,
            modifier = Modifier.padding(top = 8.dp),
        )

        CalculatorResult.Kind.NOTE -> Text(
            text = row.value,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )

        CalculatorResult.Kind.RESULT -> Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(12.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(row.label, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))

            if (row.color >= 0) {
                val shape = RoundedCornerShape(3.dp)
                Box(
                    modifier = Modifier
                        .size(width = 28.dp, height = 14.dp)
                        .background(Color(0xFF000000 or row.color.toLong()), shape)
                        .border(0.5.dp, MaterialTheme.colorScheme.outline, shape),
                )
            }

            Text(
                text = row.value,
                style = MaterialTheme.typography.bodyLarge.copy(fontFeatureSettings = "tnum"),
                textAlign = TextAlign.End,
                modifier = Modifier.weight(1.2f, fill = false),
            )
        }
    }
}
