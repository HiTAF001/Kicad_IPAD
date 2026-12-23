// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Sub-sheets and buses on a schematic, counterpart of App/SheetViews.swift: the new sheet's name and
// file, new names for sheets and labels, taking nets out of a bus, and the buttons on the selection card.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.BoardViewModel
import io.github.hitaf001.netloom.EditSheet
import io.github.hitaf001.netloom.SchematicDialog
import io.github.hitaf001.netloom.core.SchematicEdit
import io.github.hitaf001.netloom.tr

@Composable
fun SchematicItemDialogs(state: BoardUiState, viewModel: BoardViewModel) {
    when (val dialog = state.schematicDialog) {
        is SchematicDialog.NewSheet -> NewSheetDialog(
            dialog = dialog,
            canEdit = state.canEdit,
            onAdd = { name, file -> viewModel.addSchematicSheet(dialog.at, name, file) },
            onDismiss = viewModel::dismissSchematicDialog,
        )

        is SchematicDialog.Rename -> RenameDialog(
            before = dialog.info.name.orEmpty(),
            canEdit = state.canEdit,
            onSave = { viewModel.renameSchematicItem(dialog.info.item, it) },
            onDismiss = viewModel::dismissSchematicDialog,
        )

        is SchematicDialog.BusNets -> BusNetsDialog(
            nets = dialog.info.busNets.orEmpty(),
            isFlat = dialog.info.busIsFlat,
            canEdit = state.canEdit,
            onAdd = { nets, near -> viewModel.takeOutOfBus(dialog.info, nets, near) },
            onDismiss = viewModel::dismissSchematicDialog,
        )

        null -> Unit
    }
}

@Composable
private fun NameField(value: String, label: String, onChange: (String) -> Unit, onDone: () -> Unit) {
    val focus = remember { FocusRequester() }
    LaunchedEffect(Unit) { focus.requestFocus() }

    OutlinedTextField(
        value = value,
        onValueChange = onChange,
        label = { Text(label) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(
            capitalization = KeyboardCapitalization.None,
            autoCorrectEnabled = false,
            imeAction = ImeAction.Done,
        ),
        keyboardActions = KeyboardActions(onDone = { onDone() }),
        modifier = Modifier
            .fillMaxWidth()
            .focusRequester(focus),
    )
}

/** Name of a new sub-sheet, and which file it shows. */
@Composable
private fun NewSheetDialog(
    dialog: SchematicDialog.NewSheet,
    canEdit: Boolean,
    onAdd: (name: String, file: String?) -> Unit,
    onDismiss: () -> Unit,
) {
    var name by rememberSaveable { mutableStateOf("") }
    var file by rememberSaveable { mutableStateOf<String?>(null) }
    val ready = name.isNotBlank() && canEdit

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(tr("Add sheet")) },
        text = {
            Column(
                modifier = Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                NameField(name, tr("Sheet name"), { name = it }) { if (ready) onAdd(name.trim(), file) }

                if (dialog.files.isNotEmpty()) {
                    Text(tr("File"), style = MaterialTheme.typography.labelLarge)
                    Column {
                        for (choice in listOf<String?>(null) + dialog.files) {
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .selectable(choice == file, role = Role.RadioButton) { file = choice }
                                    .heightIn(min = 44.dp),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(10.dp),
                            ) {
                                RadioButton(selected = choice == file, onClick = null)
                                Text(choice ?: tr("New file"))
                            }
                        }
                    }
                    Text(
                        text = tr("A file can be on several sheets: a change in it shows on all of them."),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
        },
        confirmButton = {
            TextButton(onClick = { onAdd(name.trim(), file) }, enabled = ready) { Text(tr("Add")) }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) { Text(tr("Cancel")) }
        },
    )
}

/** Another name for the selected sheet or label. */
@Composable
private fun RenameDialog(before: String, canEdit: Boolean, onSave: (String) -> Unit, onDismiss: () -> Unit) {
    var name by rememberSaveable { mutableStateOf(before) }
    val ready = name.isNotBlank() && name.trim() != before && canEdit

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(tr("Rename")) },
        text = { NameField(name, tr("Name"), { name = it }) { if (ready) onSave(name.trim()) } },
        confirmButton = {
            TextButton(onClick = { onSave(name.trim()) }, enabled = ready) { Text(tr("Save")) }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) { Text(tr("Cancel")) }
        },
    )
}

/** The nets of the selected bus: the chosen ones leave it side by side, each with its label. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun BusNetsDialog(
    nets: List<String>,
    isFlat: Boolean,
    canEdit: Boolean,
    onAdd: (nets: List<String>, near: Boolean) -> Unit,
    onDismiss: () -> Unit,
) {
    var chosen by remember { mutableStateOf(emptySet<String>()) }
    var near by rememberSaveable { mutableStateOf(false) }
    val sides = listOf(
        true to if (isFlat) tr("Above") else tr("Left"),
        false to if (isFlat) tr("Below") else tr("Right"),
    )

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(tr("Take nets out")) },
        text = {
            if (nets.isEmpty()) {
                Text(tr("The bus has no name yet. Put a label such as D[0..7] on it first."))
            } else {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
                        sides.forEachIndexed { i, (value, label) ->
                            SegmentedButton(
                                selected = near == value,
                                onClick = { near = value },
                                shape = SegmentedButtonDefaults.itemShape(index = i, count = sides.size),
                                icon = {},
                            ) {
                                Text(label)
                            }
                        }
                    }
                    TextButton(onClick = { chosen = nets.toSet() }) { Text(tr("Select all")) }
                    LazyColumn(modifier = Modifier.heightIn(max = 320.dp)) {
                        items(nets) { net ->
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .toggleable(net in chosen, role = Role.Checkbox) { on ->
                                        chosen = if (on) chosen + net else chosen - net
                                    }
                                    .heightIn(min = 44.dp),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(10.dp),
                            ) {
                                Checkbox(checked = net in chosen, onCheckedChange = null)
                                Text(net)
                            }
                        }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(
                onClick = { onAdd(nets.filter { it in chosen }, near) },
                enabled = chosen.isNotEmpty() && canEdit,
            ) {
                Text(tr("Add"))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) { Text(tr("Cancel")) }
        },
    )
}

/** What the selection card offers for a sheet, a label or a bus while editing. */
@Composable
fun SchematicItemButtons(state: BoardUiState, viewModel: BoardViewModel, padding: PaddingValues) {
    val board = state.board ?: return
    val item = state.schematicEditItem ?: return
    if (!state.editMode || !state.canEdit) return

    if (state.schematicNeedsFootprint) {
        CardButton(tr("Choose footprint"), NetloomIcons.Cpu, padding) { viewModel.openEditSheet(EditSheet.FIELDS) }
    }

    val info = remember(board, item) { SchematicEdit.itemInfo(board, item) } ?: return

    if (info.name != null) {
        CardButton(tr("Rename"), NetloomIcons.Edit, padding) {
            viewModel.openSchematicDialog(SchematicDialog.Rename(info))
        }
    }
    if (info.missingPins > 0) {
        CardButton(tr("Import pins (%lld)", info.missingPins), NetloomIcons.SheetPin, padding) {
            viewModel.importSheetPins(info.item)
        }
    }
    if (info.busNets != null) {
        CardButton(tr("Take nets out"), NetloomIcons.Bus, padding) {
            viewModel.openSchematicDialog(SchematicDialog.BusNets(info))
        }
    }
    info.labelShape?.let { shape ->
        var open by remember { mutableStateOf(false) }
        val names = listOf(tr("Input"), tr("Output"), tr("Bidirectional"), tr("Tri-state"), tr("Passive"))
        Box {
            CardButton(names.getOrElse(shape) { names[0] }, NetloomIcons.MirrorHorizontal, padding) { open = true }
            DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
                names.forEachIndexed { value, name ->
                    DropdownMenuItem(
                        text = { Text(name) },
                        trailingIcon = if (value == shape) {
                            { Icon(NetloomIcons.Check, contentDescription = null, modifier = Modifier.size(18.dp)) }
                        } else {
                            null
                        },
                        onClick = {
                            open = false
                            if (value != shape) viewModel.setSchematicLabelShape(info.item, value)
                        },
                    )
                }
            }
        }
    }
}

@Composable
private fun CardButton(text: String, icon: ImageVector, padding: PaddingValues, onClick: () -> Unit) {
    OutlinedButton(onClick = onClick, contentPadding = padding) {
        Icon(icon, contentDescription = null, modifier = Modifier.size(18.dp))
        Spacer(modifier = Modifier.width(6.dp))
        Text(text)
    }
}
