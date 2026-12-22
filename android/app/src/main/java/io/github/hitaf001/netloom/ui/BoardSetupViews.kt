// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import android.net.Uri
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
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
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.RememberObserver
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardSetupPage
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.NativeCore
import io.github.hitaf001.netloom.core.NetClassPattern
import io.github.hitaf001.netloom.core.NetloomException
import io.github.hitaf001.netloom.core.PredefinedDiffPairSize
import io.github.hitaf001.netloom.core.PredefinedViaSize
import io.github.hitaf001.netloom.core.ProjectRulesHandle
import io.github.hitaf001.netloom.core.addClass
import io.github.hitaf001.netloom.core.addPattern
import io.github.hitaf001.netloom.core.classNames
import io.github.hitaf001.netloom.core.classValue
import io.github.hitaf001.netloom.core.diffPairSizes
import io.github.hitaf001.netloom.core.patterns
import io.github.hitaf001.netloom.core.removeClass
import io.github.hitaf001.netloom.core.removePattern
import io.github.hitaf001.netloom.core.renameClass
import io.github.hitaf001.netloom.core.rule
import io.github.hitaf001.netloom.core.setClassDiameterAndDrill
import io.github.hitaf001.netloom.core.setClassValue
import io.github.hitaf001.netloom.core.setDiffPairSizes
import io.github.hitaf001.netloom.core.setRule
import io.github.hitaf001.netloom.core.setTrackWidths
import io.github.hitaf001.netloom.core.setViaSizes
import io.github.hitaf001.netloom.core.text
import io.github.hitaf001.netloom.core.trackWidths
import io.github.hitaf001.netloom.core.viaSizes
import io.github.hitaf001.netloom.formatMillimetres
import io.github.hitaf001.netloom.tr
import kotlin.math.roundToInt

private class ProjectRulesHolder(
    val handle: ProjectRulesHandle?,
    val initialBytes: ByteArray?,
) : RememberObserver {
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

private data class ConstraintFieldSpec(
    val key: String,
    val isInt: Boolean = false,
)

private data class ConstraintGroupSpec(
    val id: String,
    val fields: List<ConstraintFieldSpec>,
)

private val CONSTRAINT_GROUPS: List<ConstraintGroupSpec> = listOf(
    ConstraintGroupSpec(
        id = "copper",
        fields = listOf(
            ConstraintFieldSpec("min_clearance"),
            ConstraintFieldSpec("min_track_width"),
            ConstraintFieldSpec("min_connection"),
            ConstraintFieldSpec("min_copper_edge_clearance"),
        ),
    ),
    ConstraintGroupSpec(
        id = "holes",
        fields = listOf(
            ConstraintFieldSpec("min_through_hole_diameter"),
            ConstraintFieldSpec("min_hole_clearance"),
            ConstraintFieldSpec("min_hole_to_hole"),
        ),
    ),
    ConstraintGroupSpec(
        id = "vias",
        fields = listOf(
            ConstraintFieldSpec("min_via_diameter"),
            ConstraintFieldSpec("min_via_annular_width"),
            ConstraintFieldSpec("min_microvia_diameter"),
            ConstraintFieldSpec("min_microvia_drill"),
        ),
    ),
    ConstraintGroupSpec(
        id = "silkscreen",
        fields = listOf(
            ConstraintFieldSpec("min_silk_clearance"),
            ConstraintFieldSpec("min_text_height"),
            ConstraintFieldSpec("min_text_thickness"),
        ),
    ),
    ConstraintGroupSpec(
        id = "other",
        fields = listOf(
            ConstraintFieldSpec("min_resolved_spokes", isInt = true),
            ConstraintFieldSpec("min_groove_width"),
            ConstraintFieldSpec("solder_mask_to_copper_clearance"),
        ),
    ),
)

private val ALL_CONSTRAINT_SPECS: List<ConstraintFieldSpec> = CONSTRAINT_GROUPS.flatMap { it.fields }

@Composable
private fun constraintGroupTitle(id: String): String = when (id) {
    "copper" -> tr("Copper")
    "holes" -> tr("Holes")
    "vias" -> tr("Vias")
    "silkscreen" -> tr("Silkscreen")
    else -> tr("Other")
}

@Composable
private fun constraintFieldLabel(key: String): String = when (key) {
    "min_clearance" -> tr("Min clearance")
    "min_track_width" -> tr("Min track width")
    "min_connection" -> tr("Min connection width")
    "min_copper_edge_clearance" -> tr("Copper to edge")
    "min_through_hole_diameter" -> tr("Min through hole")
    "min_hole_clearance" -> tr("Hole clearance")
    "min_hole_to_hole" -> tr("Hole to hole")
    "min_via_diameter" -> tr("Min via diameter")
    "min_via_annular_width" -> tr("Min annular width")
    "min_microvia_diameter" -> tr("Min microvia diameter")
    "min_microvia_drill" -> tr("Min microvia drill")
    "min_silk_clearance" -> tr("Silkscreen clearance")
    "min_text_height" -> tr("Min text height")
    "min_text_thickness" -> tr("Min text thickness")
    "min_resolved_spokes" -> tr("Min spokes")
    "min_groove_width" -> tr("Min groove width")
    "solder_mask_to_copper_clearance" -> tr("Solder mask to copper")
    else -> key
}

private val CLASS_FIELD_KEYS: List<String> = listOf(
    "clearance",
    "track_width",
    "via_diameter",
    "via_drill",
    "microvia_diameter",
    "microvia_drill",
    "diff_pair_width",
    "diff_pair_gap",
    "diff_pair_via_gap",
)

@Composable
private fun classFieldLabel(key: String): String = when (key) {
    "clearance" -> tr("Clearance")
    "track_width" -> tr("Track width")
    "via_diameter" -> tr("Via diameter")
    "via_drill" -> tr("Via drill")
    "microvia_diameter" -> tr("Microvia diameter")
    "microvia_drill" -> tr("Microvia drill")
    "diff_pair_width" -> tr("Pair width")
    "diff_pair_gap" -> tr("Pair gap")
    "diff_pair_via_gap" -> tr("Pair via gap")
    else -> key
}

private fun formatRuleValue(v: Double, isInt: Boolean = false): String {
    if (v.isNaN() || !v.isFinite()) return ""
    return if (isInt) v.roundToInt().toString() else formatMillimetres(v)
}

private fun parseRuleNumber(text: String, isInt: Boolean = false): Double? {
    val trimmed = text.trim()
    if (trimmed.isEmpty()) return null
    if (isInt) {
        val n = trimmed.toIntOrNull() ?: return null
        return n.toDouble()
    }
    val v = trimmed.replace(',', '.').toDoubleOrNull() ?: return null
    return if (v.isFinite()) v else null
}

/**
 * Board setup sheet for editing `.kicad_pro` design rules, net classes and pre-defined sizes,
 * matching `App/BoardSetupViews.swift`.
 */
@Composable
fun BoardSetupPanel(
    board: LoadedBoard?,
    page: BoardSetupPage,
    projectRulesFileName: String,
    canSaveProjectRules: Boolean,
    seedPower: Boolean,
    openRules: () -> Pair<ProjectRulesHandle, ByteArray?>?,
    onSelectPage: (BoardSetupPage) -> Unit,
    onSaveProjectRules: (ByteArray, ByteArray?, (Boolean) -> Unit) -> Unit,
    onExportProjectRules: (Uri?, ByteArray, (Boolean) -> Unit) -> Unit,
    onShowError: (String) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    // read here: callbacks cannot read strings
    val invalidNumber = tr("Enter a valid number")
    val editFailed = tr("The edit could not be made.")
    val holder = remember(board, seedPower) {
        val opened = openRules()
        ProjectRulesHolder(opened?.first, opened?.second)
    }
    val handle = holder.handle
    val focusManager = LocalFocusManager.current

    var revision by remember(holder) { mutableIntStateOf(0) }
    var changed by remember(holder) { mutableStateOf(false) }
    var saving by remember(holder) { mutableStateOf(false) }
    var showDiscardDialog by remember { mutableStateOf(false) }
    var selectedClassIndex by rememberSaveable(board?.name) { mutableStateOf<Int?>(null) }
    var pendingExportBytes by remember { mutableStateOf<ByteArray?>(null) }

    // Constraints state (key -> current text, loaded text, error)
    val constraintTexts = remember(holder) {
        mutableStateMapOf<String, String>().apply {
            if (!holder.closed && handle != null) {
                for (spec in ALL_CONSTRAINT_SPECS) {
                    this[spec.key] = formatRuleValue(handle.rule(spec.key), spec.isInt)
                }
            }
        }
    }
    val constraintLoaded = remember(holder) {
        mutableStateMapOf<String, String>().apply {
            putAll(constraintTexts)
        }
    }
    val constraintErrors = remember(holder) { mutableStateMapOf<String, String?>() }

    // Net class detail state (loaded when entering a class)
    val classTexts = remember(holder, selectedClassIndex) {
        mutableStateMapOf<String, String>().apply {
            val cls = selectedClassIndex
            if (!holder.closed && handle != null && cls != null && cls in handle.classNames().indices) {
                for (key in CLASS_FIELD_KEYS) {
                    this[key] = formatRuleValue(handle.classValue(cls, key))
                }
            }
        }
    }
    val classLoaded = remember(holder, selectedClassIndex) {
        mutableStateMapOf<String, String>().apply {
            putAll(classTexts)
        }
    }
    val classErrors = remember(holder, selectedClassIndex) { mutableStateMapOf<String, String?>() }

    val hasPendingConstraints = ALL_CONSTRAINT_SPECS.any { constraintTexts[it.key] != constraintLoaded[it.key] }
    val hasPendingClass = selectedClassIndex != null && CLASS_FIELD_KEYS.any { classTexts[it] != classLoaded[it] }
    val hasChanges = changed || hasPendingConstraints || hasPendingClass

    fun commitConstraint(spec: ConstraintFieldSpec): Boolean {
        if (holder.closed || handle == null) return true
        val current = constraintTexts[spec.key].orEmpty()
        val loaded = constraintLoaded[spec.key].orEmpty()
        if (current == loaded) {
            constraintErrors[spec.key] = null
            return true
        }
        val parsed = parseRuleNumber(current, spec.isInt)
        if (parsed == null) {
            val oldText = formatRuleValue(handle.rule(spec.key), spec.isInt)
            constraintTexts[spec.key] = oldText
            constraintLoaded[spec.key] = oldText
            constraintErrors[spec.key] = invalidNumber
            return false
        }
        return try {
            handle.setRule(spec.key, parsed)
            val savedText = formatRuleValue(handle.rule(spec.key), spec.isInt)
            constraintTexts[spec.key] = savedText
            constraintLoaded[spec.key] = savedText
            constraintErrors[spec.key] = null
            changed = true
            revision += 1
            true
        } catch (e: NetloomException) {
            val oldText = formatRuleValue(handle.rule(spec.key), spec.isInt)
            constraintTexts[spec.key] = oldText
            constraintLoaded[spec.key] = oldText
            constraintErrors[spec.key] = e.message ?: editFailed
            false
        }
    }

    fun commitAllConstraints(): Boolean {
        var allOk = true
        for (spec in ALL_CONSTRAINT_SPECS) {
            if (!commitConstraint(spec)) allOk = false
        }
        return allOk
    }

    fun commitSingleClassField(cls: Int, key: String): Boolean {
        if (holder.closed || handle == null) return true
        val current = classTexts[key].orEmpty()
        val loaded = classLoaded[key].orEmpty()
        if (current == loaded) {
            classErrors[key] = null
            return true
        }
        val trimmed = current.trim()
        val value = if (trimmed.isEmpty()) {
            Double.NaN
        } else {
            val parsed = parseRuleNumber(trimmed)
            if (parsed == null) {
                val oldText = formatRuleValue(handle.classValue(cls, key))
                classTexts[key] = oldText
                classLoaded[key] = oldText
                classErrors[key] = invalidNumber
                return false
            }
            parsed
        }
        return try {
            handle.setClassValue(cls, key, value)
            val savedText = formatRuleValue(handle.classValue(cls, key))
            classTexts[key] = savedText
            classLoaded[key] = savedText
            classErrors[key] = null
            changed = true
            revision += 1
            true
        } catch (e: NetloomException) {
            val oldText = formatRuleValue(handle.classValue(cls, key))
            classTexts[key] = oldText
            classLoaded[key] = oldText
            classErrors[key] = e.message ?: editFailed
            false
        }
    }

    fun commitClassPair(cls: Int, diaKey: String, drillKey: String): Boolean {
        if (holder.closed || handle == null) return true
        val diaDirty = classTexts[diaKey].orEmpty() != classLoaded[diaKey].orEmpty()
        val drillDirty = classTexts[drillKey].orEmpty() != classLoaded[drillKey].orEmpty()
        if (!diaDirty && !drillDirty) {
            classErrors[diaKey] = null
            classErrors[drillKey] = null
            return true
        }
        if (diaDirty && !drillDirty) return commitSingleClassField(cls, diaKey)
        if (!diaDirty && drillDirty) return commitSingleClassField(cls, drillKey)

        // Both changed: parse both and set in diameter-vs-old-drill order.
        val diaTrimmed = classTexts[diaKey].orEmpty().trim()
        val drillTrimmed = classTexts[drillKey].orEmpty().trim()
        val newDia = if (diaTrimmed.isEmpty()) Double.NaN else parseRuleNumber(diaTrimmed)
        val newDrill = if (drillTrimmed.isEmpty()) Double.NaN else parseRuleNumber(drillTrimmed)
        if (newDia == null || newDrill == null) {
            val oldDia = formatRuleValue(handle.classValue(cls, diaKey))
            val oldDrill = formatRuleValue(handle.classValue(cls, drillKey))
            classTexts[diaKey] = oldDia
            classLoaded[diaKey] = oldDia
            classTexts[drillKey] = oldDrill
            classLoaded[drillKey] = oldDrill
            if (newDia == null) classErrors[diaKey] = invalidNumber
            if (newDrill == null) classErrors[drillKey] = invalidNumber
            return false
        }
        return try {
            handle.setClassDiameterAndDrill(cls, diaKey, drillKey, newDia, newDrill)
            val savedDia = formatRuleValue(handle.classValue(cls, diaKey))
            val savedDrill = formatRuleValue(handle.classValue(cls, drillKey))
            classTexts[diaKey] = savedDia
            classLoaded[diaKey] = savedDia
            classTexts[drillKey] = savedDrill
            classLoaded[drillKey] = savedDrill
            classErrors[diaKey] = null
            classErrors[drillKey] = null
            changed = true
            revision += 1
            true
        } catch (e: NetloomException) {
            val oldDia = formatRuleValue(handle.classValue(cls, diaKey))
            val oldDrill = formatRuleValue(handle.classValue(cls, drillKey))
            classTexts[diaKey] = oldDia
            classLoaded[diaKey] = oldDia
            classTexts[drillKey] = oldDrill
            classLoaded[drillKey] = oldDrill
            classErrors[drillKey] = e.message ?: editFailed
            false
        }
    }

    fun commitAllClassFields(cls: Int): Boolean {
        var allOk = true
        for (key in listOf("clearance", "track_width", "diff_pair_width", "diff_pair_gap", "diff_pair_via_gap")) {
            if (!commitSingleClassField(cls, key)) allOk = false
        }
        if (!commitClassPair(cls, "via_diameter", "via_drill")) allOk = false
        if (!commitClassPair(cls, "microvia_diameter", "microvia_drill")) allOk = false
        return allOk
    }

    fun commitActiveInputs(): Boolean {
        focusManager.clearFocus()
        if (page == BoardSetupPage.CONSTRAINTS) {
            return commitAllConstraints()
        }
        val cls = selectedClassIndex
        if (page == BoardSetupPage.NET_CLASSES && cls != null) {
            return commitAllClassFields(cls)
        }
        return true
    }

    val exportLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.CreateDocument("application/octet-stream"),
    ) { uri ->
        val bytes = pendingExportBytes ?: if (!holder.closed && handle != null) handle.text() else null
        pendingExportBytes = null
        if (uri != null && bytes != null) {
            saving = true
            onExportProjectRules(uri, bytes) { ok ->
                saving = false
                if (ok) changed = false
            }
        }
    }

    fun requestCancel() {
        if (hasChanges) {
            showDiscardDialog = true
        } else {
            onClose()
        }
    }

    fun triggerSaveOrExport() {
        if (holder.closed || handle == null || saving) return
        if (!commitActiveInputs()) return
        val bytes = handle.text()
        if (canSaveProjectRules) {
            saving = true
            onSaveProjectRules(bytes, holder.initialBytes) { ok ->
                saving = false
                if (ok) {
                    changed = false
                    onClose()
                }
            }
        } else {
            pendingExportBytes = bytes
            try {
                exportLauncher.launch(projectRulesFileName)
            } catch (_: Exception) {
                pendingExportBytes = null
            }
        }
    }

    val classes = remember(holder, revision) {
        if (holder.closed || handle == null) emptyList() else handle.classNames()
    }
    val activeClassIndex = selectedClassIndex?.takeIf { page == BoardSetupPage.NET_CLASSES && it in classes.indices }

    BackHandler(enabled = activeClassIndex != null || hasChanges) {
        if (activeClassIndex != null) {
            if (commitActiveInputs()) {
                selectedClassIndex = null
            }
        } else if (hasChanges) {
            showDiscardDialog = true
        }
    }

    if (showDiscardDialog) {
        AlertDialog(
            onDismissRequest = { showDiscardDialog = false },
            title = { Text(tr("You have unsaved changes")) },
            text = { Text(tr("Discard your changes to board setup?")) },
            confirmButton = {
                TextButton(
                    onClick = {
                        showDiscardDialog = false
                        onClose()
                    },
                    colors = ButtonDefaults.textButtonColors(contentColor = MaterialTheme.colorScheme.error),
                ) {
                    Text(tr("Discard"))
                }
            },
            dismissButton = {
                TextButton(onClick = { showDiscardDialog = false }) {
                    Text(tr("Cancel"))
                }
            },
        )
    }

    Column(modifier = modifier.fillMaxWidth()) {
        // Header bar
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 8.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            if (activeClassIndex != null) {
                TextButton(
                    onClick = {
                        if (commitActiveInputs()) {
                            selectedClassIndex = null
                        }
                    },
                    contentPadding = PaddingValues(horizontal = 8.dp, vertical = 8.dp),
                ) {
                    Icon(
                        imageVector = NetloomIcons.ChevronLeft,
                        contentDescription = null,
                        modifier = Modifier.size(18.dp),
                    )
                    Text(tr("Net classes"), maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            } else {
                TextButton(
                    onClick = { requestCancel() },
                    contentPadding = PaddingValues(horizontal = 8.dp, vertical = 8.dp),
                ) {
                    Text(tr("Cancel"), maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }

            Text(
                text = if (activeClassIndex != null) classes[activeClassIndex] else tr("Board setup"),
                style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f)
                    .padding(horizontal = 4.dp),
            )

            if (handle != null) {
                TextButton(
                    onClick = { triggerSaveOrExport() },
                    enabled = if (canSaveProjectRules) hasChanges && !saving else !saving,
                    contentPadding = PaddingValues(horizontal = 8.dp, vertical = 8.dp),
                ) {
                    Text(
                        text = if (canSaveProjectRules) tr("Save") else tr("Export"),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
        }
        HorizontalDivider()

        if (handle == null) {
            Column(modifier = Modifier.padding(16.dp)) {
                Text(
                    text = tr("The project file could not be opened."),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            return@Column
        }

        // Three-page selector (shown on top level)
        if (activeClassIndex == null) {
            BoardSetupPageTabs(
                selected = page,
                onSelect = { target ->
                    if (target != page && commitActiveInputs()) {
                        onSelectPage(target)
                    }
                },
                modifier = Modifier.padding(horizontal = 16.dp, vertical = 10.dp),
            )
            HorizontalDivider()
        }

        when {
            page == BoardSetupPage.CONSTRAINTS -> ConstraintsPage(
                constraintTexts = constraintTexts,
                constraintErrors = constraintErrors,
                onValueChange = { key, value ->
                    constraintTexts[key] = value
                    constraintErrors[key] = null
                },
                onCommit = { spec -> commitConstraint(spec) },
                canSaveProjectRules = canSaveProjectRules,
                projectRulesFileName = projectRulesFileName,
                onExport = { triggerSaveOrExport() },
                modifier = Modifier.weight(1f, fill = false),
            )

            page == BoardSetupPage.NET_CLASSES && activeClassIndex != null -> NetClassDetailPage(
                holder = holder,
                handle = handle,
                cls = activeClassIndex,
                className = classes[activeClassIndex],
                revision = revision,
                classTexts = classTexts,
                classErrors = classErrors,
                onValueChange = { key, value ->
                    classTexts[key] = value
                    classErrors[key] = null
                },
                onCommitSingle = { key -> commitSingleClassField(activeClassIndex, key) },
                onCommitPair = { diaKey, drillKey -> commitClassPair(activeClassIndex, diaKey, drillKey) },
                onChanged = {
                    changed = true
                    revision += 1
                },
                onRenamed = {
                    changed = true
                    revision += 1
                },
                onDeleted = {
                    changed = true
                    selectedClassIndex = null
                    revision += 1
                },
                onShowError = onShowError,
                modifier = Modifier.weight(1f, fill = false),
            )

            page == BoardSetupPage.NET_CLASSES -> NetClassesListPage(
                holder = holder,
                handle = handle,
                classes = classes,
                revision = revision,
                onSelectClass = { idx -> selectedClassIndex = idx },
                onChanged = {
                    changed = true
                    revision += 1
                },
                onShowError = onShowError,
                canSaveProjectRules = canSaveProjectRules,
                projectRulesFileName = projectRulesFileName,
                onExport = { triggerSaveOrExport() },
                modifier = Modifier.weight(1f, fill = false),
            )

            page == BoardSetupPage.SIZES -> PredefinedSizesPage(
                holder = holder,
                handle = handle,
                revision = revision,
                onChanged = {
                    changed = true
                    revision += 1
                },
                onShowError = onShowError,
                canSaveProjectRules = canSaveProjectRules,
                projectRulesFileName = projectRulesFileName,
                onExport = { triggerSaveOrExport() },
                modifier = Modifier.weight(1f, fill = false),
            )
        }
    }
}

@Composable
private fun BoardSetupPageTabs(
    selected: BoardSetupPage,
    onSelect: (BoardSetupPage) -> Unit,
    modifier: Modifier = Modifier,
) {
    val tabs = listOf(
        BoardSetupPage.CONSTRAINTS to tr("Constraints"),
        BoardSetupPage.NET_CLASSES to tr("Net classes"),
        BoardSetupPage.SIZES to tr("Sizes"),
    )
    Row(
        modifier = modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        for ((tab, title) in tabs) {
            val active = tab == selected
            Surface(
                modifier = Modifier
                    .weight(1f)
                    .clip(RoundedCornerShape(10.dp))
                    .clickable { onSelect(tab) },
                shape = RoundedCornerShape(10.dp),
                color = if (active) {
                    MaterialTheme.colorScheme.primaryContainer
                } else {
                    MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.45f)
                },
                border = BorderStroke(
                    1.dp,
                    if (active) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant,
                ),
            ) {
                Box(
                    modifier = Modifier.padding(vertical = 8.dp, horizontal = 6.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Text(
                        text = title,
                        style = MaterialTheme.typography.labelMedium,
                        fontWeight = if (active) FontWeight.SemiBold else FontWeight.Normal,
                        color = if (active) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
        }
    }
}

@Composable
private fun ConstraintsPage(
    constraintTexts: Map<String, String>,
    constraintErrors: Map<String, String?>,
    onValueChange: (String, String) -> Unit,
    onCommit: (ConstraintFieldSpec) -> Unit,
    canSaveProjectRules: Boolean,
    projectRulesFileName: String,
    onExport: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Column(
        modifier = modifier
            .fillMaxWidth()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        for ((groupIdx, group) in CONSTRAINT_GROUPS.withIndex()) {
            if (groupIdx > 0) {
                HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))
            }
            BoardSetupHeading(constraintGroupTitle(group.id))
            for (spec in group.fields) {
                RuleNumberField(
                    label = constraintFieldLabel(spec.key),
                    value = constraintTexts[spec.key].orEmpty(),
                    suffix = if (spec.isInt) null else "mm",
                    fallback = formatRuleValue(NativeCore.rulesDefault(spec.key), spec.isInt),
                    errorText = constraintErrors[spec.key],
                    isInt = spec.isInt,
                    onValueChange = { onValueChange(spec.key, it) },
                    onCommit = { onCommit(spec) },
                )
            }
        }

        if (!canSaveProjectRules) {
            ExportOnlyFooter(projectRulesFileName = projectRulesFileName, onExport = onExport)
        }
    }
}

@Composable
private fun NetClassesListPage(
    holder: ProjectRulesHolder,
    handle: ProjectRulesHandle,
    classes: List<String>,
    revision: Int,
    onSelectClass: (Int) -> Unit,
    onChanged: () -> Unit,
    onShowError: (String) -> Unit,
    canSaveProjectRules: Boolean,
    projectRulesFileName: String,
    onExport: () -> Unit,
    modifier: Modifier = Modifier,
) {
    // read here: callbacks cannot read strings
    val editFailed = tr("The edit could not be made.")
    var showAddDialog by remember { mutableStateOf(false) }
    var renameTarget by remember { mutableStateOf<Pair<Int, String>?>(null) }
    var deleteTarget by remember { mutableStateOf<Pair<Int, String>?>(null) }

    val orderedIndices = remember(classes) {
        classes.indices.sortedBy { if (classes[it] == "Default") 0 else 1 }
    }
    val allPatterns = remember(holder, revision) {
        if (holder.closed) emptyList() else handle.patterns()
    }

    if (showAddDialog) {
        ClassNameDialog(
            title = tr("Add net class"),
            initialName = "",
            confirmLabel = tr("Add"),
            onConfirm = { name ->
                if (holder.closed) return@ClassNameDialog null
                try {
                    handle.addClass(name.trim())
                    onChanged()
                    showAddDialog = false
                    null
                } catch (e: NetloomException) {
                    e.message ?: editFailed
                }
            },
            onDismiss = { showAddDialog = false },
        )
    }

    val renaming = renameTarget
    if (renaming != null) {
        ClassNameDialog(
            title = tr("Rename net class"),
            initialName = renaming.second,
            confirmLabel = tr("Rename"),
            onConfirm = { name ->
                if (holder.closed) return@ClassNameDialog null
                try {
                    handle.renameClass(renaming.first, name.trim())
                    onChanged()
                    renameTarget = null
                    null
                } catch (e: NetloomException) {
                    e.message ?: editFailed
                }
            },
            onDismiss = { renameTarget = null },
        )
    }

    val deleting = deleteTarget
    if (deleting != null) {
        AlertDialog(
            onDismissRequest = { deleteTarget = null },
            title = { Text(tr("Delete: %@", deleting.second)) },
            text = { Text(tr("Delete this net class and its net patterns?")) },
            confirmButton = {
                TextButton(
                    onClick = {
                        if (!holder.closed) {
                            try {
                                handle.removeClass(deleting.first)
                                onChanged()
                            } catch (e: NetloomException) {
                                onShowError(e.message ?: editFailed)
                            }
                        }
                        deleteTarget = null
                    },
                    colors = ButtonDefaults.textButtonColors(contentColor = MaterialTheme.colorScheme.error),
                ) {
                    Text(tr("Delete"))
                }
            },
            dismissButton = {
                TextButton(onClick = { deleteTarget = null }) {
                    Text(tr("Cancel"))
                }
            },
        )
    }

    Column(
        modifier = modifier
            .fillMaxWidth()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween,
        ) {
            BoardSetupHeading(tr("Net classes"))
            TextButton(onClick = { showAddDialog = true }) {
                Icon(NetloomIcons.Plus, contentDescription = null, modifier = Modifier.size(18.dp))
                Spacer(modifier = Modifier.width(4.dp))
                Text(tr("Add"))
            }
        }

        for (idx in orderedIndices) {
            val name = classes[idx]
            val isDefault = name == "Default"
            val summary = remember(holder, revision, idx) {
                if (holder.closed) {
                    ""
                } else {
                    val cl = handle.classValue(idx, "clearance")
                    val tw = handle.classValue(idx, "track_width")
                    val parts = ArrayList<String>()
                    if (cl.isFinite()) parts.add("${formatMillimetres(cl)} mm")
                    if (tw.isFinite()) parts.add("${formatMillimetres(tw)} mm")
                    val patCount = allPatterns.count { it.netClass == name }
                    if (patCount > 0) parts.add(patCount.toString())
                    parts.joinToString(" · ")
                }
            }

            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .clickable { onSelectClass(idx) }
                    .heightIn(min = 48.dp)
                    .padding(vertical = 4.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = name,
                        style = MaterialTheme.typography.bodyLarge,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    if (summary.isNotEmpty()) {
                        Text(
                            text = summary,
                            style = MaterialTheme.typography.bodySmall.copy(fontFeatureSettings = "tnum"),
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
                if (!isDefault) {
                    IconButton(
                        onClick = { renameTarget = Pair(idx, name) },
                        modifier = Modifier.size(36.dp),
                    ) {
                        Icon(
                            imageVector = NetloomIcons.Edit,
                            contentDescription = tr("Rename"),
                            tint = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.size(18.dp),
                        )
                    }
                    IconButton(
                        onClick = { deleteTarget = Pair(idx, name) },
                        modifier = Modifier.size(36.dp),
                    ) {
                        Icon(
                            imageVector = NetloomIcons.Delete,
                            contentDescription = tr("Delete"),
                            tint = MaterialTheme.colorScheme.error,
                            modifier = Modifier.size(18.dp),
                        )
                    }
                }
                Icon(
                    imageVector = NetloomIcons.ChevronRight,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.size(18.dp),
                )
            }
            HorizontalDivider()
        }

        if (!canSaveProjectRules) {
            ExportOnlyFooter(projectRulesFileName = projectRulesFileName, onExport = onExport)
        }
    }
}

@Composable
private fun NetClassDetailPage(
    holder: ProjectRulesHolder,
    handle: ProjectRulesHandle,
    cls: Int,
    className: String,
    revision: Int,
    classTexts: Map<String, String>,
    classErrors: Map<String, String?>,
    onValueChange: (String, String) -> Unit,
    onCommitSingle: (String) -> Unit,
    onCommitPair: (String, String) -> Unit,
    onChanged: () -> Unit,
    onRenamed: () -> Unit,
    onDeleted: () -> Unit,
    onShowError: (String) -> Unit,
    modifier: Modifier = Modifier,
) {
    // read here: callbacks cannot read strings
    val editFailed = tr("The edit could not be made.")
    val isDefault = className == "Default"
    var newPattern by rememberSaveable(className) { mutableStateOf("") }
    var patternError by remember(className) { mutableStateOf<String?>(null) }
    var showRenameDialog by remember { mutableStateOf(false) }
    var showDeleteDialog by remember { mutableStateOf(false) }

    val patterns: List<NetClassPattern> = remember(holder, revision, className) {
        if (holder.closed) emptyList() else handle.patterns().filter { it.netClass == className }
    }

    if (showRenameDialog) {
        ClassNameDialog(
            title = tr("Rename net class"),
            initialName = className,
            confirmLabel = tr("Rename"),
            onConfirm = { name ->
                if (holder.closed) return@ClassNameDialog null
                try {
                    handle.renameClass(cls, name.trim())
                    onRenamed()
                    showRenameDialog = false
                    null
                } catch (e: NetloomException) {
                    e.message ?: editFailed
                }
            },
            onDismiss = { showRenameDialog = false },
        )
    }

    if (showDeleteDialog) {
        AlertDialog(
            onDismissRequest = { showDeleteDialog = false },
            title = { Text(tr("Delete: %@", className)) },
            text = { Text(tr("Delete this net class and its net patterns?")) },
            confirmButton = {
                TextButton(
                    onClick = {
                        if (!holder.closed) {
                            try {
                                handle.removeClass(cls)
                                showDeleteDialog = false
                                onDeleted()
                            } catch (e: NetloomException) {
                                showDeleteDialog = false
                                onShowError(e.message ?: editFailed)
                            }
                        }
                    },
                    colors = ButtonDefaults.textButtonColors(contentColor = MaterialTheme.colorScheme.error),
                ) {
                    Text(tr("Delete"))
                }
            },
            dismissButton = {
                TextButton(onClick = { showDeleteDialog = false }) {
                    Text(tr("Cancel"))
                }
            },
        )
    }

    Column(
        modifier = modifier
            .fillMaxWidth()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        for (key in CLASS_FIELD_KEYS) {
            val isPairKey = key == "via_diameter" || key == "via_drill" ||
                key == "microvia_diameter" || key == "microvia_drill"
            RuleNumberField(
                label = classFieldLabel(key),
                value = classTexts[key].orEmpty(),
                suffix = "mm",
                errorText = classErrors[key],
                isInt = false,
                commitOnBlur = !isPairKey,
                onValueChange = { onValueChange(key, it) },
                onCommit = {
                    when (key) {
                        "via_diameter", "via_drill" -> onCommitPair("via_diameter", "via_drill")
                        "microvia_diameter", "microvia_drill" -> onCommitPair("microvia_diameter", "microvia_drill")
                        else -> onCommitSingle(key)
                    }
                },
            )
        }

        if (!isDefault) {
            Text(
                text = tr("Leave a field empty to use the value from Default."),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }

        HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))
        BoardSetupHeading(tr("Net patterns"))

        for (pat in patterns) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 42.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Text(
                    text = pat.pattern,
                    style = MaterialTheme.typography.bodyMedium,
                    modifier = Modifier.weight(1f),
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                IconButton(
                    onClick = {
                        if (holder.closed) return@IconButton
                        try {
                            handle.removePattern(pat.index)
                            patternError = null
                            onChanged()
                        } catch (e: NetloomException) {
                            onShowError(e.message ?: editFailed)
                        }
                    },
                    modifier = Modifier.size(36.dp),
                ) {
                    Icon(
                        imageVector = NetloomIcons.Delete,
                        contentDescription = tr("Delete"),
                        tint = MaterialTheme.colorScheme.error,
                        modifier = Modifier.size(18.dp),
                    )
                }
            }
        }

        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.Top,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            OutlinedTextField(
                value = newPattern,
                onValueChange = {
                    newPattern = it
                    patternError = null
                },
                placeholder = { Text("/VCC*") },
                singleLine = true,
                isError = patternError != null,
                supportingText = patternError?.let { msg -> { Text(msg) } },
                modifier = Modifier.weight(1f),
            )
            OutlinedButton(
                onClick = {
                    if (holder.closed) return@OutlinedButton
                    val trimmed = newPattern.trim()
                    if (trimmed.isEmpty()) return@OutlinedButton
                    try {
                        handle.addPattern(trimmed, className)
                        newPattern = ""
                        patternError = null
                        onChanged()
                    } catch (e: NetloomException) {
                        patternError = e.message ?: editFailed
                    }
                },
                enabled = newPattern.trim().isNotEmpty(),
                modifier = Modifier.padding(top = 6.dp),
            ) {
                Text(tr("Add"))
            }
        }

        if (!isDefault) {
            HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                OutlinedButton(
                    onClick = { showRenameDialog = true },
                    modifier = Modifier.weight(1f),
                ) {
                    Text(tr("Rename"))
                }
                OutlinedButton(
                    onClick = { showDeleteDialog = true },
                    colors = ButtonDefaults.outlinedButtonColors(contentColor = MaterialTheme.colorScheme.error),
                    modifier = Modifier.weight(1f),
                ) {
                    Text(tr("Delete"))
                }
            }
        }
    }
}

@Composable
private fun PredefinedSizesPage(
    holder: ProjectRulesHolder,
    handle: ProjectRulesHandle,
    revision: Int,
    onChanged: () -> Unit,
    onShowError: (String) -> Unit,
    canSaveProjectRules: Boolean,
    projectRulesFileName: String,
    onExport: () -> Unit,
    modifier: Modifier = Modifier,
) {
    // read here: callbacks cannot read strings
    val editFailed = tr("The edit could not be made.")
    val tracks = remember(holder, revision) { if (holder.closed) emptyList() else handle.trackWidths() }
    val vias = remember(holder, revision) { if (holder.closed) emptyList() else handle.viaSizes() }
    val pairs = remember(holder, revision) { if (holder.closed) emptyList() else handle.diffPairSizes() }

    // null = hidden, -1 = add new, >= 0 = edit at index
    var editTrackIndex by remember { mutableStateOf<Int?>(null) }
    var editViaIndex by remember { mutableStateOf<Int?>(null) }
    var editPairIndex by remember { mutableStateOf<Int?>(null) }

    val trackIdx = editTrackIndex
    if (trackIdx != null) {
        val initial = tracks.getOrNull(trackIdx)
        TrackWidthDialog(
            title = if (trackIdx < 0) tr("Add track width") else tr("Track width"),
            initialWidth = initial,
            onConfirm = { width ->
                if (holder.closed) return@TrackWidthDialog null
                val next = tracks.toMutableList()
                if (trackIdx < 0) next.add(width) else next[trackIdx] = width
                try {
                    handle.setTrackWidths(next)
                    onChanged()
                    editTrackIndex = null
                    null
                } catch (e: NetloomException) {
                    e.message ?: editFailed
                }
            },
            onDismiss = { editTrackIndex = null },
        )
    }

    val viaIdx = editViaIndex
    if (viaIdx != null) {
        val initial = vias.getOrNull(viaIdx)
        ViaSizeDialog(
            title = if (viaIdx < 0) tr("Add via size") else tr("Via size"),
            initial = initial,
            onConfirm = { size ->
                if (holder.closed) return@ViaSizeDialog null
                val next = vias.toMutableList()
                if (viaIdx < 0) next.add(size) else next[viaIdx] = size
                try {
                    handle.setViaSizes(next)
                    onChanged()
                    editViaIndex = null
                    null
                } catch (e: NetloomException) {
                    e.message ?: editFailed
                }
            },
            onDismiss = { editViaIndex = null },
        )
    }

    val pairIdx = editPairIndex
    if (pairIdx != null) {
        val initial = pairs.getOrNull(pairIdx)
        DiffPairSizeDialog(
            title = if (pairIdx < 0) tr("Add differential pair size") else tr("Differential pair size"),
            initial = initial,
            onConfirm = { size ->
                if (holder.closed) return@DiffPairSizeDialog null
                val next = pairs.toMutableList()
                if (pairIdx < 0) next.add(size) else next[pairIdx] = size
                try {
                    handle.setDiffPairSizes(next)
                    onChanged()
                    editPairIndex = null
                    null
                } catch (e: NetloomException) {
                    e.message ?: editFailed
                }
            },
            onDismiss = { editPairIndex = null },
        )
    }

    Column(
        modifier = modifier
            .fillMaxWidth()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        // Track widths
        SizeSectionHeader(title = tr("Track widths"), onAdd = { editTrackIndex = -1 })
        for ((i, w) in tracks.withIndex()) {
            SizeRow(
                text = "${formatMillimetres(w)} mm",
                onEdit = { editTrackIndex = i },
                onDelete = {
                    if (holder.closed) return@SizeRow
                    val next = tracks.toMutableList().also { it.removeAt(i) }
                    try {
                        handle.setTrackWidths(next)
                        onChanged()
                    } catch (e: NetloomException) {
                        onShowError(e.message ?: editFailed)
                    }
                },
            )
        }

        HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))

        // Via sizes
        SizeSectionHeader(title = tr("Via sizes"), onAdd = { editViaIndex = -1 })
        for ((i, v) in vias.withIndex()) {
            SizeRow(
                text = "${formatMillimetres(v.diameter)} / ${formatMillimetres(v.drill)} mm",
                onEdit = { editViaIndex = i },
                onDelete = {
                    if (holder.closed) return@SizeRow
                    val next = vias.toMutableList().also { it.removeAt(i) }
                    try {
                        handle.setViaSizes(next)
                        onChanged()
                    } catch (e: NetloomException) {
                        onShowError(e.message ?: editFailed)
                    }
                },
            )
        }

        HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))

        // Differential pair sizes
        SizeSectionHeader(title = tr("Differential pair sizes"), onAdd = { editPairIndex = -1 })
        for ((i, p) in pairs.withIndex()) {
            SizeRow(
                text = "${formatMillimetres(p.width)} / ${formatMillimetres(p.gap)} / ${formatMillimetres(p.viaGap)} mm",
                onEdit = { editPairIndex = i },
                onDelete = {
                    if (holder.closed) return@SizeRow
                    val next = pairs.toMutableList().also { it.removeAt(i) }
                    try {
                        handle.setDiffPairSizes(next)
                        onChanged()
                    } catch (e: NetloomException) {
                        onShowError(e.message ?: editFailed)
                    }
                },
            )
        }

        if (!canSaveProjectRules) {
            ExportOnlyFooter(projectRulesFileName = projectRulesFileName, onExport = onExport)
        }
    }
}

@Composable
private fun SizeSectionHeader(
    title: String,
    onAdd: () -> Unit,
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
    ) {
        BoardSetupHeading(title)
        TextButton(onClick = onAdd) {
            Icon(NetloomIcons.Plus, contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(modifier = Modifier.width(4.dp))
            Text(tr("Add"))
        }
    }
}

@Composable
private fun SizeRow(
    text: String,
    onEdit: () -> Unit,
    onDelete: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable { onEdit() }
            .heightIn(min = 44.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text(
            text = text,
            style = MaterialTheme.typography.bodyMedium.copy(fontFeatureSettings = "tnum"),
            modifier = Modifier.weight(1f),
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
        IconButton(onClick = onDelete, modifier = Modifier.size(36.dp)) {
            Icon(
                imageVector = NetloomIcons.Delete,
                contentDescription = tr("Delete"),
                tint = MaterialTheme.colorScheme.error,
                modifier = Modifier.size(18.dp),
            )
        }
    }
}

@Composable
private fun RuleNumberField(
    label: String,
    value: String,
    suffix: String?,
    errorText: String?,
    isInt: Boolean,
    onValueChange: (String) -> Unit,
    onCommit: () -> Unit,
    commitOnBlur: Boolean = true,
    fallback: String = "",
) {
    var hadFocus by remember { mutableStateOf(false) }
    // an empty field shows what applies without it, next to the unit
    val trailing = listOfNotNull(fallback.takeIf { value.isEmpty() && it.isNotEmpty() }, suffix).joinToString(" ")
    OutlinedTextField(
        value = value,
        onValueChange = onValueChange,
        label = { Text(label) },
        // not the field's own suffix: that one hides while the field is empty
        trailingIcon = trailing.takeIf { it.isNotEmpty() }?.let { s -> { Text(s, modifier = Modifier.padding(end = 12.dp)) } },
        singleLine = true,
        isError = errorText != null,
        supportingText = errorText?.let { msg -> { Text(msg) } },
        keyboardOptions = KeyboardOptions(
            keyboardType = if (isInt) KeyboardType.Number else KeyboardType.Decimal,
            imeAction = ImeAction.Done,
        ),
        keyboardActions = KeyboardActions(onDone = { onCommit() }),
        modifier = Modifier
            .fillMaxWidth()
            .onFocusChanged { state ->
                if (state.isFocused) {
                    hadFocus = true
                } else if (hadFocus) {
                    hadFocus = false
                    if (commitOnBlur) onCommit()
                }
            },
    )
}

@Composable
private fun ClassNameDialog(
    title: String,
    initialName: String,
    confirmLabel: String,
    onConfirm: (String) -> String?,
    onDismiss: () -> Unit,
) {
    var text by remember { mutableStateOf(initialName) }
    var error by remember { mutableStateOf<String?>(null) }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(title) },
        text = {
            OutlinedTextField(
                value = text,
                onValueChange = {
                    text = it
                    error = null
                },
                label = { Text(tr("Name")) },
                singleLine = true,
                isError = error != null,
                supportingText = error?.let { msg -> { Text(msg) } },
                modifier = Modifier.fillMaxWidth(),
            )
        },
        confirmButton = {
            TextButton(
                onClick = { error = onConfirm(text) },
                enabled = text.trim().isNotEmpty(),
            ) {
                Text(confirmLabel)
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(tr("Cancel"))
            }
        },
    )
}

@Composable
private fun TrackWidthDialog(
    title: String,
    initialWidth: Double?,
    onConfirm: (Double) -> String?,
    onDismiss: () -> Unit,
) {
    val invalidNumber = tr("Enter a valid number")
    var text by remember { mutableStateOf(initialWidth?.let { formatMillimetres(it) }.orEmpty()) }
    var error by remember { mutableStateOf<String?>(null) }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(title) },
        text = {
            OutlinedTextField(
                value = text,
                onValueChange = {
                    text = it
                    error = null
                },
                label = { Text(tr("Width")) },
                suffix = { Text("mm") },
                singleLine = true,
                isError = error != null,
                supportingText = error?.let { msg -> { Text(msg) } },
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                modifier = Modifier.fillMaxWidth(),
            )
        },
        confirmButton = {
            TextButton(
                onClick = {
                    val v = parseRuleNumber(text)
                    error = if (v == null) invalidNumber else onConfirm(v)
                },
            ) {
                Text(tr("OK"))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(tr("Cancel"))
            }
        },
    )
}

@Composable
private fun ViaSizeDialog(
    title: String,
    initial: PredefinedViaSize?,
    onConfirm: (PredefinedViaSize) -> String?,
    onDismiss: () -> Unit,
) {
    val invalidNumber = tr("Enter a valid number")
    var diaText by remember { mutableStateOf(initial?.let { formatMillimetres(it.diameter) }.orEmpty()) }
    var drillText by remember { mutableStateOf(initial?.let { formatMillimetres(it.drill) }.orEmpty()) }
    var error by remember { mutableStateOf<String?>(null) }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(title) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(
                    value = diaText,
                    onValueChange = {
                        diaText = it
                        error = null
                    },
                    label = { Text(tr("Diameter")) },
                    suffix = { Text("mm") },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                    modifier = Modifier.fillMaxWidth(),
                )
                OutlinedTextField(
                    value = drillText,
                    onValueChange = {
                        drillText = it
                        error = null
                    },
                    label = { Text(tr("Hole")) },
                    suffix = { Text("mm") },
                    singleLine = true,
                    isError = error != null,
                    supportingText = error?.let { msg -> { Text(msg) } },
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                    modifier = Modifier.fillMaxWidth(),
                )
            }
        },
        confirmButton = {
            TextButton(
                onClick = {
                    val dia = parseRuleNumber(diaText)
                    val drill = parseRuleNumber(drillText)
                    error = if (dia == null || drill == null) {
                        invalidNumber
                    } else {
                        onConfirm(PredefinedViaSize(dia, drill))
                    }
                },
            ) {
                Text(tr("OK"))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(tr("Cancel"))
            }
        },
    )
}

@Composable
private fun DiffPairSizeDialog(
    title: String,
    initial: PredefinedDiffPairSize?,
    onConfirm: (PredefinedDiffPairSize) -> String?,
    onDismiss: () -> Unit,
) {
    val invalidNumber = tr("Enter a valid number")
    var widthText by remember { mutableStateOf(initial?.let { formatMillimetres(it.width) }.orEmpty()) }
    var gapText by remember { mutableStateOf(initial?.let { formatMillimetres(it.gap) }.orEmpty()) }
    var viaGapText by remember { mutableStateOf(initial?.let { formatMillimetres(it.viaGap) }.orEmpty()) }
    var error by remember { mutableStateOf<String?>(null) }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(title) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(
                    value = widthText,
                    onValueChange = {
                        widthText = it
                        error = null
                    },
                    label = { Text(tr("Pair width")) },
                    suffix = { Text("mm") },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                    modifier = Modifier.fillMaxWidth(),
                )
                OutlinedTextField(
                    value = gapText,
                    onValueChange = {
                        gapText = it
                        error = null
                    },
                    label = { Text(tr("Pair gap")) },
                    suffix = { Text("mm") },
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                    modifier = Modifier.fillMaxWidth(),
                )
                OutlinedTextField(
                    value = viaGapText,
                    onValueChange = {
                        viaGapText = it
                        error = null
                    },
                    label = { Text(tr("Pair via gap")) },
                    suffix = { Text("mm") },
                    singleLine = true,
                    isError = error != null,
                    supportingText = error?.let { msg -> { Text(msg) } },
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
                    modifier = Modifier.fillMaxWidth(),
                )
            }
        },
        confirmButton = {
            TextButton(
                onClick = {
                    val w = parseRuleNumber(widthText)
                    val g = parseRuleNumber(gapText)
                    val vg = if (viaGapText.trim().isEmpty()) 0.0 else parseRuleNumber(viaGapText)
                    error = if (w == null || g == null || vg == null) {
                        invalidNumber
                    } else {
                        onConfirm(PredefinedDiffPairSize(w, g, vg))
                    }
                },
            ) {
                Text(tr("OK"))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(tr("Cancel"))
            }
        },
    )
}

@Composable
private fun ExportOnlyFooter(
    projectRulesFileName: String,
    onExport: () -> Unit,
) {
    HorizontalDivider(modifier = Modifier.padding(vertical = 4.dp))
    OutlinedButton(
        onClick = onExport,
        modifier = Modifier.fillMaxWidth(),
    ) {
        Icon(NetloomIcons.Save, contentDescription = null, modifier = Modifier.size(18.dp))
        Spacer(modifier = Modifier.width(8.dp))
        Text(tr("Export %@", projectRulesFileName), maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
    Text(
        text = tr(
            "The board was opened on its own: export the file and put it next to the board, or open the project folder.",
        ),
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
}

@Composable
private fun BoardSetupHeading(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.titleSmall,
        fontWeight = FontWeight.SemiBold,
        color = MaterialTheme.colorScheme.primary,
    )
}
