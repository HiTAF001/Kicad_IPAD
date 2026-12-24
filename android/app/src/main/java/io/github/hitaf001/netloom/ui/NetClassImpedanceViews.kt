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
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.RememberObserver
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.NetClassTarget
import io.github.hitaf001.netloom.core.NetClassWidth
import io.github.hitaf001.netloom.core.TraceKind
import io.github.hitaf001.netloom.core.ZRulesHandle
import io.github.hitaf001.netloom.core.classNames
import io.github.hitaf001.netloom.core.generateDru
import io.github.hitaf001.netloom.core.setTarget
import io.github.hitaf001.netloom.core.target
import io.github.hitaf001.netloom.core.widths
import io.github.hitaf001.netloom.formatMillimetres
import io.github.hitaf001.netloom.tr
import java.util.Locale
import kotlin.math.round

private class ZRulesHolder(val handle: ZRulesHandle?) : RememberObserver {
    var closed: Boolean = false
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
 * Net class impedance targets and per-layer widths written to the project's `.kicad_dru`,
 * matching `App/NetClassImpedanceViews.swift`.
 *
 * [initialTarget] (`"z0 zdiff gap"`) is for CI screenshots: it sets the target on the first
 * net class and opens its detail screen.
 */
@Composable
fun NetClassImpedancePanel(
    board: LoadedBoard?,
    projectRulesName: String?,
    designRulesFileName: String,
    canSaveDesignRules: Boolean,
    openRules: () -> ZRulesHandle?,
    onSaveDesignRules: (ByteArray, (Boolean) -> Unit) -> Unit,
    onExportDesignRules: (Uri?, ByteArray, (Boolean) -> Unit) -> Unit,
    onBack: () -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
    initialTarget: String? = null,
    onConsumeInitialTarget: () -> Unit = {},
) {
    val holder = remember(board) { ZRulesHolder(openRules()) }
    val handle = holder.handle

    val classes = remember(holder) { if (holder.closed) emptyList() else handle?.classNames().orEmpty() }
    var targets by remember(holder) {
        mutableStateOf(
            List(classes.size) { i ->
                if (holder.closed) NetClassTarget() else handle?.target(i) ?: NetClassTarget()
            },
        )
    }
    var changed by remember(holder) { mutableStateOf(false) }
    var saving by remember(holder) { mutableStateOf(false) }
    var skippedNote by remember(holder) { mutableStateOf("") }
    var selectedIndex by rememberSaveable(board?.name) { mutableStateOf<Int?>(null) }
    var demoApplied by remember(holder) { mutableStateOf(false) }
    var pendingExportBytes by rememberSaveable { mutableStateOf<ByteArray?>(null) }

    fun updateTarget(cls: Int, target: NetClassTarget) {
        if (holder.closed || handle == null || cls !in targets.indices || targets[cls] == target) return
        handle.setTarget(cls, target)
        targets = targets.toMutableList().also { it[cls] = target }
        changed = true
    }

    val exportLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.CreateDocument("application/octet-stream"),
    ) { uri ->
        val bytes = pendingExportBytes ?: if (!holder.closed && handle != null) {
            handle.generateDru().first.toByteArray(Charsets.UTF_8)
        } else {
            null
        }
        pendingExportBytes = null
        if (uri != null && bytes != null) {
            saving = true
            onExportDesignRules(uri, bytes) { ok ->
                saving = false
                if (ok) changed = false
            }
        }
    }

    LaunchedEffect(holder, initialTarget) {
        if (demoApplied || holder.closed || handle == null || initialTarget == null || classes.isEmpty()) {
            return@LaunchedEffect
        }
        demoApplied = true
        val values = initialTarget.trim()
            .split(Regex("\\s+"))
            .mapNotNull { it.replace(',', '.').toDoubleOrNull()?.takeIf { v -> v.isFinite() && v >= 0.0 } }
        val demo = NetClassTarget(
            z0 = values.getOrElse(0) { 0.0 },
            zDiff = values.getOrElse(1) { 0.0 },
            gap = values.getOrElse(2) { 0.0 },
        )
        updateTarget(0, demo)
        selectedIndex = 0
        onConsumeInitialTarget()
    }

    val activeIndex = selectedIndex?.takeIf { !holder.closed && handle != null && it in classes.indices }

    if (activeIndex != null && handle != null) {
        BackHandler { selectedIndex = null }
        NetClassTargetDetail(
            holder = holder,
            handle = handle,
            className = classes[activeIndex],
            index = activeIndex,
            target = targets[activeIndex],
            onTargetChange = { updateTarget(activeIndex, it) },
            onBack = { selectedIndex = null },
            onClose = onClose,
            modifier = modifier,
        )
    } else {
        Column(modifier = modifier.fillMaxWidth()) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 8.dp, vertical = 4.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                TextButton(
                    onClick = onBack,
                    contentPadding = PaddingValues(horizontal = 8.dp, vertical = 8.dp),
                ) {
                    Text(tr("Impedance"), maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                Text(
                    text = tr("Net class impedance"),
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier
                        .weight(1f)
                        .padding(horizontal = 4.dp),
                )
                TextButton(
                    onClick = onClose,
                    contentPadding = PaddingValues(horizontal = 8.dp, vertical = 8.dp),
                ) {
                    Text(tr("Close"), maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
            HorizontalDivider()

            Column(
                modifier = Modifier
                    .weight(1f, fill = false)
                    .verticalScroll(rememberScrollState())
                    .padding(16.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                if (handle == null) {
                    ZClassNote(tr("Open a board to set impedance targets for its net classes."))
                } else {
                    ZClassHeading(tr("Net classes"))
                    for (i in classes.indices) {
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .clickable { selectedIndex = i }
                                .heightIn(min = 48.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                        ) {
                            Text(
                                text = classes[i],
                                style = MaterialTheme.typography.bodyLarge,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                                modifier = Modifier.weight(1f),
                            )
                            Text(
                                text = targetSummary(targets[i]),
                                style = MaterialTheme.typography.bodyMedium.copy(fontFeatureSettings = "tnum"),
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                maxLines = 1,
                            )
                            Icon(
                                imageVector = NetloomIcons.ChevronRight,
                                contentDescription = null,
                                tint = MaterialTheme.colorScheme.onSurfaceVariant,
                                modifier = Modifier.size(18.dp),
                            )
                        }
                    }

                    if (projectRulesName == null) {
                        ZClassNote(tr("No project file next to the board: only the Default class is known."))
                    }

                    HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))

                    if (canSaveDesignRules) {
                        Button(
                            onClick = {
                                if (holder.closed) return@Button
                                val (druText, skipped) = handle.generateDru()
                                skippedNote = skipped
                                saving = true
                                onSaveDesignRules(druText.toByteArray(Charsets.UTF_8)) { ok ->
                                    saving = false
                                    if (ok) changed = false
                                }
                            },
                            enabled = changed && !saving,
                            modifier = Modifier.fillMaxWidth(),
                        ) {
                            Icon(
                                imageVector = NetloomIcons.Save,
                                contentDescription = null,
                                modifier = Modifier.size(18.dp),
                            )
                            Spacer(modifier = Modifier.width(8.dp))
                            Text(
                                text = tr("Save to %@", designRulesFileName),
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    } else {
                        OutlinedButton(
                            onClick = {
                                if (holder.closed) return@OutlinedButton
                                val (druText, skipped) = handle.generateDru()
                                skippedNote = skipped
                                pendingExportBytes = druText.toByteArray(Charsets.UTF_8)
                                try {
                                    exportLauncher.launch(designRulesFileName)
                                } catch (_: Exception) {
                                    pendingExportBytes = null
                                }
                            },
                            enabled = !saving,
                            modifier = Modifier.fillMaxWidth(),
                        ) {
                            Icon(
                                imageVector = NetloomIcons.Save,
                                contentDescription = null,
                                modifier = Modifier.size(18.dp),
                            )
                            Spacer(modifier = Modifier.width(8.dp))
                            Text(
                                text = tr("Export %@", designRulesFileName),
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }

                    ZClassNote(
                        tr(
                            "Each target becomes a width rule per copper layer in the project's custom rules (.kicad_dru), with the tolerance as its minimum and maximum width. KiCad's design rule check and router use these rules; other rules in the file stay as they are.",
                        ),
                    )
                    if (!canSaveDesignRules) {
                        ZClassNote(
                            tr(
                                "The board was opened on its own: export the file and put it next to the board, or open the project folder.",
                            ),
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
    }
}

@Composable
private fun NetClassTargetDetail(
    holder: ZRulesHolder,
    handle: ZRulesHandle,
    className: String,
    index: Int,
    target: NetClassTarget,
    onTargetChange: (NetClassTarget) -> Unit,
    onBack: () -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    var z0Text by rememberSaveable(className, index) { mutableStateOf(if (target.z0 > 0.0) formatZNumber(target.z0) else "") }
    var zDiffText by rememberSaveable(className, index) {
        mutableStateOf(if (target.zDiff > 0.0) formatZNumber(target.zDiff) else "")
    }
    var gapText by rememberSaveable(className, index) { mutableStateOf(if (target.gap > 0.0) formatZNumber(target.gap) else "") }
    var toleranceText by rememberSaveable(className, index) { mutableStateOf(formatZNumber(target.tolerance)) }

    fun applyFields(
        nextZ0: String = z0Text,
        nextZDiff: String = zDiffText,
        nextGap: String = gapText,
        nextTol: String = toleranceText,
    ) {
        z0Text = nextZ0
        zDiffText = nextZDiff
        gapText = nextGap
        toleranceText = nextTol
        onTargetChange(
            NetClassTarget(
                z0 = parseZNonNegative(nextZ0) ?: 0.0,
                zDiff = parseZNonNegative(nextZDiff) ?: 0.0,
                gap = parseZNonNegative(nextGap) ?: 0.0,
                tolerance = parseZNonNegative(nextTol) ?: 5.0,
            ),
        )
    }

    val widths = remember(holder, index, target) {
        if (!holder.closed && target.isSet) handle.widths(index) else emptyList()
    }

    Column(modifier = modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 8.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            TextButton(
                onClick = onBack,
                contentPadding = PaddingValues(horizontal = 8.dp, vertical = 8.dp),
                modifier = Modifier.widthIn(max = 128.dp),
            ) {
                Text(tr("Net classes"), maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Text(
                text = className,
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f)
                    .padding(horizontal = 4.dp),
            )
            TextButton(
                onClick = onClose,
                contentPadding = PaddingValues(horizontal = 8.dp, vertical = 8.dp),
            ) {
                Text(tr("Close"), maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
        }
        HorizontalDivider()

        Column(
            modifier = Modifier
                .weight(1f, fill = false)
                .verticalScroll(rememberScrollState())
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            ZClassHeading(tr("Target"))
            ZClassNumberField(
                label = tr("Single-ended impedance"),
                value = z0Text,
                onChange = { applyFields(nextZ0 = it) },
                unit = "Ω",
            )
            ZClassNumberField(
                label = tr("Differential impedance"),
                value = zDiffText,
                onChange = { applyFields(nextZDiff = it) },
                unit = "Ω",
            )
            ZClassNumberField(
                label = tr("Gap between the traces"),
                value = gapText,
                onChange = { applyFields(nextGap = it) },
                unit = "mm",
            )
            ZClassNumberField(
                label = tr("Tolerance"),
                value = toleranceText,
                onChange = { applyFields(nextTol = it) },
                unit = "%",
            )
            ZClassNote(
                tr(
                    "Leave an impedance empty for no rule. A differential target needs the gap; its rule applies to the class's differential pairs.",
                ),
            )

            if (target.isSet) {
                ZClassHeading(tr("Width per layer"))
                for (w in widths) {
                    ZClassWidthRow(width = w, target = target)
                }
                ZClassNote(
                    tr(
                        "From the board's stackup: microstrip on outer layers (without solder mask, like KiCad's calculator), stripline on inner layers, at 1 GHz.",
                    ),
                )
            }
        }
    }
}

@Composable
private fun ZClassWidthRow(width: NetClassWidth, target: NetClassTarget) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 2.dp),
        verticalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text(
                text = width.layerName,
                style = MaterialTheme.typography.bodyMedium,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.weight(1f),
            )
            Text(
                text = when (width.kind) {
                    TraceKind.MICROSTRIP -> tr("Microstrip")
                    TraceKind.STRIPLINE -> tr("Stripline")
                    TraceKind.NONE -> tr("No reference plane")
                },
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        if (width.kind != TraceKind.NONE) {
            if (target.z0 > 0.0) {
                ZClassRangeRow(tr("Width"), width.width, width.widthMin, width.widthMax)
            }
            if (target.zDiff > 0.0 && target.gap > 0.0) {
                ZClassRangeRow(tr("Pair width"), width.pairWidth, width.pairMin, width.pairMax)
            }
        }
    }
}

@Composable
private fun ZClassRangeRow(title: String, value: Double, lo: Double, hi: Double) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text(
            text = title,
            style = MaterialTheme.typography.bodySmall,
            modifier = Modifier.weight(1f),
        )
        if (value > 0.0) {
            val formatted = if (lo > 0.0 && hi > 0.0) {
                String.format(Locale.US, "%.3f mm (%.3f – %.3f)", value, lo, hi)
            } else {
                String.format(Locale.US, "%.3f mm", value)
            }
            Text(
                text = formatted,
                style = MaterialTheme.typography.bodySmall.copy(fontFeatureSettings = "tnum"),
            )
        } else {
            Text(
                text = tr("Out of range"),
                style = MaterialTheme.typography.bodySmall,
                color = NetloomWarningOrange,
            )
        }
    }
}

@Composable
private fun targetSummary(t: NetClassTarget): String {
    val z0 = formatZNumber(t.z0)
    val zDiff = formatZNumber(t.zDiff)
    return when {
        !t.isSet -> tr("No target")
        t.z0 > 0.0 && t.zDiff > 0.0 && t.gap > 0.0 -> tr("%@ Ω · %@ Ω pair", z0, zDiff)
        t.z0 > 0.0 -> "$z0 Ω"
        else -> tr("%@ Ω pair", zDiff)
    }
}

@Composable
internal fun ZClassHeading(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        fontWeight = FontWeight.SemiBold,
        color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(top = 6.dp),
    )
}

@Composable
internal fun ZClassNote(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
}

@Composable
internal fun ZClassNumberField(
    label: String,
    value: String,
    onChange: (String) -> Unit,
    unit: String,
) {
    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(text = label, maxLines = 1, overflow = TextOverflow.Ellipsis) },
        suffix = { Text(unit) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
        modifier = Modifier.fillMaxWidth(),
    )
}

private fun parseZNonNegative(text: String): Double? =
    text.trim().replace(',', '.').toDoubleOrNull()?.takeIf { it.isFinite() && it >= 0.0 }

private fun formatZNumber(v: Double): String = formatMillimetres(round(v * 10_000.0) / 10_000.0)
