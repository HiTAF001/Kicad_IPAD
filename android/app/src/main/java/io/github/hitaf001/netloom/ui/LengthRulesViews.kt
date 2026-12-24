// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import android.net.Uri
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.RememberObserver
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.NetClassLength
import io.github.hitaf001.netloom.core.NetClassLimits
import io.github.hitaf001.netloom.core.ZRulesHandle
import io.github.hitaf001.netloom.core.classNames
import io.github.hitaf001.netloom.core.generateDru
import io.github.hitaf001.netloom.core.lengths
import io.github.hitaf001.netloom.core.limits
import io.github.hitaf001.netloom.core.setLimits
import io.github.hitaf001.netloom.tr
import java.util.Locale

/** Closes the rules when the panel goes. */
private class LengthRulesHolder(val handle: ZRulesHandle?) : RememberObserver {
    var closed = false
        private set

    override fun onRemembered() = Unit
    override fun onForgotten() = close()
    override fun onAbandoned() = close()

    private fun close() {
        if (closed) return
        closed = true
        handle?.close()
    }
}

/**
 * Length limits per net class, kept as rules in the project's .kicad_dru (`core/src/length_rules.h`), matching
 * `LengthRulesSheet` in `App/LengthRulesViews.swift`. The length tool takes its target from them.
 */
@Composable
fun LengthRulesPanel(
    board: LoadedBoard?,
    projectRulesName: String?,
    designRulesFileName: String,
    canSaveDesignRules: Boolean,
    openRules: () -> ZRulesHandle?,
    onSaveDesignRules: (ByteArray, (Boolean) -> Unit) -> Unit,
    onExportDesignRules: (Uri?, ByteArray, (Boolean) -> Unit) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val holder = remember(board) { LengthRulesHolder(openRules()) }
    val handle = holder.handle
    val classes = remember(holder) { if (holder.closed) emptyList() else handle?.classNames().orEmpty() }
    val lengths = remember(holder) {
        classes.indices.map { i -> if (board != null) handle?.lengths(i, board).orEmpty() else emptyList() }
    }
    var limits by remember(holder) {
        mutableStateOf(List(classes.size) { i -> handle?.limits(i) ?: NetClassLimits() })
    }
    var changed by remember(holder) { mutableStateOf(false) }
    var saving by remember(holder) { mutableStateOf(false) }
    var skippedNote by remember(holder) { mutableStateOf("") }
    var selectedIndex by rememberSaveable(board?.name) { mutableStateOf<Int?>(null) }
    var pendingExportBytes by rememberSaveable { mutableStateOf<ByteArray?>(null) }

    fun written(): ByteArray? {
        if (holder.closed || handle == null) return null
        val (text, skipped) = handle.generateDru()
        skippedNote = skipped
        return text.toByteArray(Charsets.UTF_8)
    }

    val done = { ok: Boolean ->
        saving = false
        if (ok) changed = false
    }
    val exporter = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/octet-stream"),
    ) { uri ->
        val bytes = pendingExportBytes ?: written()
        pendingExportBytes = null
        if (uri != null && bytes != null) {
            saving = true
            onExportDesignRules(uri, bytes, done)
        }
    }

    val active = selectedIndex?.takeIf { !holder.closed && it in classes.indices }
    if (active != null) {
        BackHandler { selectedIndex = null }
        LengthClassDetail(
            className = classes[active],
            limits = limits[active],
            lengths = lengths[active],
            netNames = remember(board) { board?.nets?.associate { it.id to it.name }.orEmpty() },
            onChange = { value ->
                if (!holder.closed && limits[active] != value) {
                    handle?.setLimits(active, value)
                    limits = limits.toMutableList().also { it[active] = value }
                    changed = true
                }
            },
            onBack = { selectedIndex = null },
            onClose = onClose,
            modifier = modifier,
        )
        return
    }

    Column(modifier = modifier.fillMaxWidth()) {
        PanelHeader(title = tr("Length limits"), onClose = onClose)
        HorizontalDivider()
        Column(
            modifier = Modifier
                .weight(1f, fill = false)
                .verticalScroll(rememberScrollState())
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            if (handle == null) {
                ZClassNote(tr("Open a board to set length limits for its net classes."))
                return@Column
            }

            ZClassHeading(tr("Net classes"))
            for (i in classes.indices) {
                ClassRow(classes[i], limits[i], lengths[i], onClick = { selectedIndex = i })
            }
            if (projectRulesName == null) {
                ZClassNote(tr("No project file next to the board: only the Default class is known."))
            }

            HorizontalDivider(Modifier.padding(vertical = 4.dp))
            if (canSaveDesignRules) {
                Button(
                    onClick = {
                        written()?.let { bytes ->
                            saving = true
                            onSaveDesignRules(bytes, done)
                        }
                    },
                    enabled = changed && !saving,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    SaveLabel(tr("Save to %@", designRulesFileName))
                }
            } else {
                OutlinedButton(
                    onClick = {
                        pendingExportBytes = written()
                        try {
                            exporter.launch(designRulesFileName)
                        } catch (_: Exception) {
                            pendingExportBytes = null
                        }
                    },
                    enabled = !saving,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    SaveLabel(tr("Export %@", designRulesFileName))
                }
            }

            ZClassNote(
                tr("Each class with limits becomes a rule in the project's custom rules (.kicad_dru). The design rule checks of KiCad and Netloom use it, and the length tool takes its target from it; other rules in the file stay as they are."),
            )
            if (!canSaveDesignRules) {
                ZClassNote(
                    tr("The board was opened on its own: export the file and put it next to the board, or open the project folder."),
                )
            }
            if (skippedNote.isNotEmpty()) {
                Text(
                    text = tr("Left out, its name cannot be written in a rule: %@", skippedNote),
                    style = MaterialTheme.typography.bodySmall,
                    color = NetloomWarningOrange,
                )
            }
        }
    }
}

/** A net class: its limits, and the shortest and longest of its nets now. */
@Composable
private fun ClassRow(name: String, limits: NetClassLimits, now: List<NetClassLength>, onClick: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onClick)
            .heightIn(min = 48.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Column(Modifier.weight(1f)) {
            Text(text = name, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(
                text = if (now.isEmpty()) {
                    tr("No tracks yet")
                } else {
                    tr("%lld nets, %@ to %@", now.size, millimetres(now.first().length), millimetres(now.last().length))
                },
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        Text(
            text = limitSummary(limits),
            style = MaterialTheme.typography.bodySmall.copy(fontFeatureSettings = "tnum"),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

/** The limits of one net class, and how long its nets are now. */
@Composable
private fun LengthClassDetail(
    className: String,
    limits: NetClassLimits,
    lengths: List<NetClassLength>,
    netNames: Map<Int, String>,
    onChange: (NetClassLimits) -> Unit,
    onBack: () -> Unit,
    onClose: () -> Unit,
    modifier: Modifier,
) {
    fun shown(v: Double): String = if (v > 0.0) lengthNumber(v) else ""

    var shortest by rememberSaveable(className) { mutableStateOf(shown(limits.shortest)) }
    var longest by rememberSaveable(className) { mutableStateOf(shown(limits.longest)) }
    var difference by rememberSaveable(className) { mutableStateOf(shown(limits.difference)) }
    var vias by rememberSaveable(className) { mutableStateOf(if (limits.vias >= 0) limits.vias.toString() else "") }

    fun send(inPairs: Boolean = limits.inPairs) = onChange(
        NetClassLimits(
            shortest = parseLength(shortest),
            longest = parseLength(longest),
            difference = parseLength(difference),
            inPairs = inPairs,
            vias = vias.trim().toIntOrNull()?.coerceIn(0, 100_000) ?: -1,
        ),
    )

    Column(modifier = modifier.fillMaxWidth()) {
        BackHeader(title = className, back = tr("Net classes"), onBack = onBack, onClose = onClose)
        HorizontalDivider()
        Column(
            modifier = Modifier
                .weight(1f, fill = false)
                .verticalScroll(rememberScrollState())
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            ZClassHeading(tr("Limits"))
            ZClassNumberField(tr("Shortest"), shortest, { shortest = it; send() }, "mm")
            ZClassNumberField(tr("Longest"), longest, { longest = it; send() }, "mm")
            ZClassNumberField(tr("Largest difference"), difference, { difference = it; send() }, "mm")
            Row(modifier = Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Text(text = tr("Only between the two tracks of a pair"), modifier = Modifier.weight(1f))
                Switch(checked = limits.inPairs, onCheckedChange = { send(inPairs = it) })
            }
            ZClassNumberField(tr("Most vias"), vias, { vias = it; send() }, "")
            ZClassNote(
                tr("Leave a field empty for no limit. Without the switch, each net is compared with the longest one of the class."),
            )

            if (lengths.isNotEmpty()) {
                ZClassHeading(tr("Lengths now"))
                for (net in lengths) {
                    val outside = net.length < limits.shortest - 1e-4 ||
                        (limits.longest > 0.0 && net.length > limits.longest + 1e-4)
                    Row(modifier = Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                        Text(
                            text = netNames[net.net].orEmpty(),
                            modifier = Modifier.weight(1f),
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                        Text(
                            text = millimetres(net.length),
                            style = MaterialTheme.typography.bodyMedium.copy(fontFeatureSettings = "tnum"),
                            color = if (outside) {
                                MaterialTheme.colorScheme.error
                            } else {
                                MaterialTheme.colorScheme.onSurfaceVariant
                            },
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun SaveLabel(text: String) {
    Icon(imageVector = NetloomIcons.Save, contentDescription = null, modifier = Modifier.size(18.dp))
    Spacer(Modifier.width(8.dp))
    Text(text = text, maxLines = 1, overflow = TextOverflow.Ellipsis)
}

@Composable
private fun limitSummary(l: NetClassLimits): String {
    val parts = mutableListOf<String>()
    when {
        l.shortest > 0.0 && l.longest > 0.0 -> parts += "${lengthNumber(l.shortest)} – ${lengthNumber(l.longest)} mm"
        l.shortest > 0.0 -> parts += "≥ ${lengthNumber(l.shortest)} mm"
        l.longest > 0.0 -> parts += "≤ ${lengthNumber(l.longest)} mm"
    }
    if (l.difference > 0.0) parts += "Δ ≤ ${lengthNumber(l.difference)} mm"
    if (l.vias >= 0) parts += tr("Vias: %lld", l.vias)
    return if (parts.isEmpty()) tr("No limits") else parts.joinToString(" · ")
}

private fun parseLength(text: String): Double =
    text.trim().replace(',', '.').toDoubleOrNull()?.takeIf { it.isFinite() && it >= 0.0 } ?: 0.0

/** As the rule has it: up to four decimals. */
private fun lengthNumber(value: Double): String =
    String.format(Locale.ROOT, "%.4f", value).trimEnd('0').trimEnd('.')

private fun millimetres(value: Double): String = String.format(Locale.ROOT, "%.3f mm", value)
