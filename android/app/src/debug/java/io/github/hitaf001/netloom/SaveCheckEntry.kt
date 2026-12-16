// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom

import android.app.Application
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Process
import androidx.lifecycle.viewModelScope
import io.github.hitaf001.netloom.core.PointD
import io.github.hitaf001.netloom.debug.TestDocumentsProvider
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.yield
import java.io.File

/**
 * Debug-only CI save-check driver triggered by `--es saveCheck <case>`.
 *
 * Copies the bundled `pic_programmer` project plus an unrelated text file into
 * [TestDocumentsProvider]'s folder, opens it via [BoardViewModel.openTreeUri], applies edits using
 * the same view-model functions that UI buttons invoke, calls [BoardViewModel.save], and writes a
 * single result line (`done` or `error: ...`) to `filesDir/save_check_result.txt`.
 */
internal object SaveCheckEntry {

    private const val RESULT_FILE_NAME = "save_check_result.txt"
    private const val UNRELATED_FILE_NAME = "notes.txt"
    private const val UNRELATED_CONTENT = "Netloom save check unrelated file\n"

    private val SAMPLE_FILES = listOf(
        "pic_programmer.kicad_pcb",
        "pic_programmer.kicad_sch",
        "pic_sockets.kicad_sch",
    )

    fun handle(viewModel: BoardViewModel, intent: Intent): Boolean {
        val caseName = intent.getStringExtra("saveCheck") ?: return false
        val app = viewModel.getApplication<Application>()
        val resultFile = File(app.filesDir, RESULT_FILE_NAME)
        resultFile.delete()

        viewModel.viewModelScope.launch {
            val outcome = runCatching {
                runCase(viewModel, app, caseName)
            }
            val line = outcome.fold(
                onSuccess = { "done\n" },
                onFailure = { err ->
                    val detail = err.message?.replace('\n', ' ')?.takeIf { it.isNotBlank() }
                        ?: err.javaClass.simpleName
                    "error: $detail\n"
                },
            )
            withContext(Dispatchers.IO) {
                writeResultAtomically(resultFile, line)
            }
        }
        return true
    }

    private suspend fun runCase(viewModel: BoardViewModel, app: Application, caseName: String) {
        withContext(Dispatchers.IO) {
            prepareSampleFolder(app)
        }

        val treeUri = TestDocumentsProvider.treeUri(app)
        grantLikeSystemPicker(app, treeUri)
        viewModel.openTreeUri(treeUri, recordRecent = false)
        val loaded = awaitLoad(viewModel)
        check(loaded.errorMessage == null) { "Open failed: ${loaded.errorMessage}" }
        check(loaded.board != null) { "Board did not load" }
        check(loaded.hasDocument) { "Editable board document was not created" }
        check(loaded.canSaveInPlace) { "Board URI is not writable through TestDocumentsProvider" }

        when (caseName) {
            "board_edit" -> runBoardEdit(viewModel, addTrack = false)
            "board_track" -> runBoardEdit(viewModel, addTrack = true)
            "board_delete" -> runBoardDelete(viewModel)
            "sch_edit" -> runSchematicEdit(viewModel)
            "undo_roundtrip" -> runUndoRoundtrip(viewModel)
            "fail_restore" -> runFailRestore(viewModel, app)
            "fail_then_save" -> {
                runFailRestore(viewModel, app)
                // Must not ask about a change by another app: the app itself put the old content back.
                saveAndExpectSuccess(viewModel)
            }
            else -> error("Unknown saveCheck case: $caseName")
        }
    }

    /**
     * The system's folder picker hands the app a persistable grant for the whole tree. Nobody does that
     * here, and without it Android reports the app's own provider documents as not writable.
     */
    private fun grantLikeSystemPicker(app: Application, treeUri: Uri) {
        val access = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
        app.grantUriPermission(
            app.packageName,
            treeUri,
            access or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION or Intent.FLAG_GRANT_PREFIX_URI_PERMISSION,
        )
        val granted = app.checkUriPermission(treeUri, Process.myPid(), Process.myUid(), access)
        check(granted == PackageManager.PERMISSION_GRANTED) { "No uri grant for $treeUri" }
    }

    private suspend fun runBoardEdit(viewModel: BoardViewModel, addTrack: Boolean) {
        viewModel.setEditMode(true)
        viewModel.setGridStep(0.0)

        viewModel.selectFootprint(findFootprintId(viewModel, "C1"))
        check(viewModel.dragEnded(PointD(2.54, -1.27))) { "dragEnded(C1) returned false" }
        awaitRebuild(viewModel)

        viewModel.selectFootprint(findFootprintId(viewModel, "C2"))
        viewModel.rotateSelection(90.0)
        awaitRebuild(viewModel)

        viewModel.selectFootprint(findFootprintId(viewModel, "C1"))
        viewModel.setFields(reference = "C1", value = "470uF")
        awaitRebuild(viewModel)

        if (addTrack) {
            viewModel.setDrawTool(true)
            val fCu = checkNotNull(
                viewModel.uiState.value.copperSlots.firstOrNull { it.name == "F.Cu" },
            ) { "F.Cu copper slot not found" }
            viewModel.setRouteLayer(fCu.id)
            viewModel.setRouteWidth(0.25)
            viewModel.setRouteVia(0.6, 0.3)
            if (viewModel.uiState.value.routeSettings.shove) {
                viewModel.toggleRouteShove()
            }
            val route = viewModel.buildRoute(
                points = listOf(PointD(10.0, 10.0), PointD(20.0, 10.0)),
                tolerance = 0.3,
                snapRadius = 0.5,
            )
            check(route != null) { "buildRoute returned null" }
            check(viewModel.finishRoute(route)) { "finishRoute returned false" }
            awaitRebuild(viewModel)
        }

        saveAndExpectSuccess(viewModel)
    }

    private suspend fun runBoardDelete(viewModel: BoardViewModel) {
        viewModel.setEditMode(true)
        viewModel.selectFootprint(findFootprintId(viewModel, "P101"))
        viewModel.deleteSelection()
        awaitRebuild(viewModel)
        saveAndExpectSuccess(viewModel)
    }

    private suspend fun runSchematicEdit(viewModel: BoardViewModel) {
        viewModel.switchView()
        val switched = awaitLoad(viewModel)
        check(switched.isSchematicView) { "Did not switch to schematic view" }
        check(switched.canEditSchematic) { "Schematic is not editable" }

        viewModel.setEditMode(true)
        val editing = awaitLoad(viewModel)
        check(editing.editMode && editing.hasDocument) { "Schematic edit mode did not start" }
        check(editing.canSaveInPlace) { "Schematic URIs are not writable through TestDocumentsProvider" }

        viewModel.selectFootprint(findFootprintId(viewModel, "R18"))
        check(viewModel.dragEnded(PointD(2.54, 0.0))) { "dragEnded(R18) returned false" }
        awaitRebuild(viewModel)

        viewModel.selectFootprint(findFootprintId(viewModel, "R3"))
        viewModel.setFields(reference = "R3", value = "22K")
        awaitRebuild(viewModel)

        saveAndExpectSuccess(viewModel)
    }

    private suspend fun runUndoRoundtrip(viewModel: BoardViewModel) {
        viewModel.setEditMode(true)
        viewModel.setGridStep(0.0)

        viewModel.selectFootprint(findFootprintId(viewModel, "C1"))
        check(viewModel.dragEnded(PointD(2.54, -1.27))) { "dragEnded(C1) returned false" }
        awaitRebuild(viewModel)

        viewModel.selectFootprint(findFootprintId(viewModel, "C2"))
        viewModel.rotateSelection(90.0)
        awaitRebuild(viewModel)

        viewModel.undo()
        awaitRebuild(viewModel)
        viewModel.undo()
        awaitRebuild(viewModel)
        val afterFirstUndo = viewModel.uiState.value
        check(!afterFirstUndo.docState.modified) { "Document still modified after first undo sequence" }
        check(!afterFirstUndo.docState.canUndo) { "Undo stack still non-empty after first undo sequence" }

        viewModel.selectFootprint(findFootprintId(viewModel, "C1"))
        viewModel.setFields(reference = "C1", value = "470uF")
        awaitRebuild(viewModel)
        check(viewModel.uiState.value.docState.modified) { "Document not modified after second edit" }

        viewModel.undo()
        awaitRebuild(viewModel)
        val afterSecondUndo = viewModel.uiState.value
        check(!afterSecondUndo.docState.modified) { "Document still modified after second undo" }
        check(!afterSecondUndo.docState.canUndo) { "Undo stack still non-empty after second undo" }

        viewModel.dismissToast()
        viewModel.save()
        viewModel.uiState.first { !it.isSaving }
        yield()
        val afterSave = viewModel.uiState.value
        if (afterSave.toast?.isError == true) {
            error("Save after undo failed: ${afterSave.toast.text}")
        }
        check(!afterSave.docState.modified) { "Document marked modified after saving unchanged file" }
    }

    private suspend fun runFailRestore(viewModel: BoardViewModel, app: Application) {
        viewModel.setEditMode(true)
        viewModel.setGridStep(0.0)

        viewModel.selectFootprint(findFootprintId(viewModel, "C1"))
        check(viewModel.dragEnded(PointD(2.54, -1.27))) { "dragEnded(C1) returned false" }
        awaitRebuild(viewModel)
        check(viewModel.uiState.value.docState.modified) { "Expected modified document before failed save" }
        check(viewModel.uiState.value.docState.canUndo) { "Expected undo history before failed save" }

        viewModel.dismissToast()
        TestDocumentsProvider.setFailAfterBytes(1000L)
        viewModel.save()
        viewModel.uiState.first { !it.isSaving }
        yield()
        withContext(Dispatchers.IO) {
            TestDocumentsProvider.awaitPendingFault()
        }

        val afterFail = viewModel.uiState.value
        check(afterFail.docState.modified) { "Document lost modified flag after failed save" }
        check(afterFail.docState.canUndo) { "Document lost undo history after failed save" }
        check(afterFail.toast?.isError == true) { "Expected error toast after failed save" }

        val backupFiles = File(app.filesDir, "backup").listFiles { f -> f.isFile && !f.name.startsWith(".") }
        check(backupFiles != null && backupFiles.isNotEmpty()) {
            "Expected pre-overwrite backup in filesDir/backup"
        }
    }

    private suspend fun awaitLoad(viewModel: BoardViewModel): BoardUiState {
        viewModel.uiState.first { !it.isLoading }
        yield()
        return viewModel.uiState.value
    }

    private suspend fun awaitRebuild(viewModel: BoardViewModel): BoardUiState {
        viewModel.uiState.first { !it.isRebuilding && !it.isLoading }
        yield()
        val st = viewModel.uiState.value
        if (st.toast?.isError == true) {
            error("Edit failed: ${st.toast.text}")
        }
        return st
    }

    private suspend fun saveAndExpectSuccess(viewModel: BoardViewModel) {
        viewModel.dismissToast()
        viewModel.save()
        viewModel.uiState.first { !it.isSaving }
        yield()
        val st = viewModel.uiState.value
        check(st.externalChange == null) { "Unexpected external-change prompt during save" }
        check(st.saveAsRequest == null) { "Unexpected Save-as prompt during save" }
        check(st.saveFolderRequest == null) { "Unexpected Save-folder prompt during save" }
        if (st.toast?.isError == true) {
            error("Save failed: ${st.toast.text}")
        }
        check(!st.docState.modified) { "Document still marked modified after save" }
    }

    private fun findFootprintId(viewModel: BoardViewModel, reference: String): Int {
        val board = checkNotNull(viewModel.uiState.value.board) { "No board open" }
        val match = board.footprints.firstOrNull { it.reference == reference }
        return checkNotNull(match) { "Item '$reference' not found" }.id
    }

    private fun prepareSampleFolder(app: Application) {
        TestDocumentsProvider.clearFailAfterBytes()
        TestDocumentsProvider.awaitPendingFault()
        val dir = TestDocumentsProvider.rootDir(app)
        if (dir.exists()) {
            dir.deleteRecursively()
        }
        check(dir.mkdirs() || dir.isDirectory) { "Could not create provider folder" }
        for (name in SAMPLE_FILES) {
            val bytes = app.assets.open("samples/$name").use { it.readBytes() }
            File(dir, name).writeBytes(bytes)
        }
        File(dir, UNRELATED_FILE_NAME).writeText(UNRELATED_CONTENT, Charsets.UTF_8)
    }

    private fun writeResultAtomically(target: File, text: String) {
        val tmp = File(target.parentFile, ".${target.name}.tmp")
        tmp.writeText(text, Charsets.UTF_8)
        if (!tmp.renameTo(target)) {
            target.writeText(text, Charsets.UTF_8)
            tmp.delete()
        }
    }
}
