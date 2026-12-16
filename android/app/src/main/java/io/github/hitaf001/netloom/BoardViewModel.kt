// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom

import android.app.Application
import android.content.Intent
import android.net.Uri
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import io.github.hitaf001.netloom.core.BoardBounds
import io.github.hitaf001.netloom.core.EagleKind
import io.github.hitaf001.netloom.core.FileReader
import io.github.hitaf001.netloom.core.FocusRequest
import io.github.hitaf001.netloom.core.HighlightSpec
import io.github.hitaf001.netloom.core.ItemType
import io.github.hitaf001.netloom.core.LayerKind
import io.github.hitaf001.netloom.core.LayerSlot
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.NamedFile
import io.github.hitaf001.netloom.core.NetloomException
import io.github.hitaf001.netloom.core.ObjectCategory
import io.github.hitaf001.netloom.core.PickedItem
import io.github.hitaf001.netloom.core.PointD
import io.github.hitaf001.netloom.core.ProjectFiles
import io.github.hitaf001.netloom.core.SampleBoard
import io.github.hitaf001.netloom.core.SchematicSymbolEntry
import io.github.hitaf001.netloom.core.Selection
import io.github.hitaf001.netloom.core.SheetEntry
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Locale
import java.util.concurrent.atomic.AtomicReference
import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

/** Side sheet (wide) or modal bottom sheet (narrow) panels in Phase 1. */
enum class ActivePanel {
    LAYERS,
    INFO,
    SEARCH,
    HELP,
}

/** Short notice shown as a snackbar. */
data class SnackbarNotice(
    val id: Int,
    val message: String,
)

/** Immutable UI state observed by Compose screens. */
data class BoardUiState(
    val board: LoadedBoard? = null,
    val isLoading: Boolean = false,
    val loadingName: String = "",
    val errorMessage: String? = null,
    val snackbar: SnackbarNotice? = null,
    val visibleSlots: Set<Int> = emptySet(),
    val hiddenKinds: Set<Int> = emptySet(),
    val flipped: Boolean = false,
    val fitToken: Int = 0,
    val cursorText: String? = null,
    val selection: Selection? = null,
    val highlightWholeNet: Boolean = false,
    val measureMode: Boolean = false,
    val measureA: PointD? = null,
    val measureB: PointD? = null,
    val measureSnapA: Boolean = false,
    val measureSnapB: Boolean = false,
    val focusRequest: FocusRequest? = null,
    val project: ProjectFiles? = null,
    val activePanel: ActivePanel? = null,
) {
    val isSchematicView: Boolean get() = board?.isSchematic == true
    val isFabricationView: Boolean get() = board?.isFabrication == true

    val canSwitchView: Boolean
        get() = project?.hasBoard == true && project.hasSchematic && board != null && !isLoading

    val highlight: HighlightSpec?
        get() {
            val sel = selection ?: return null
            val wholeNet = (highlightWholeNet || sel.item.itemType == ItemType.NOTHING) && sel.item.net > 0
            return HighlightSpec(sel.item, wholeNet)
        }

    val selectedSheetTarget: Int?
        get() {
            val b = board ?: return null
            if (!b.isSchematic) return null
            val item = selection?.item ?: return null
            return when (item.itemType) {
                ItemType.SCH_SHEET -> b.childSheet(item.index)
                ItemType.SCH_SHEET_PIN -> if (item.footprint >= 0) b.childSheet(item.footprint) else null
                else -> null
            }
        }

    val selectedNetOtherSheets: List<SheetEntry>
        get() {
            val b = board ?: return emptyList()
            if (!b.isSchematic) return emptyList()
            val net = selection?.item?.net ?: return emptyList()
            if (net <= 0) return emptyList()
            return b.netSheets(net)
                .filter { it != b.sheetIndex && it in b.sheets.indices }
                .map { b.sheets[it] }
        }

    val measurementSummary: String?
        get() {
            val a = measureA ?: return null
            val b = measureB ?: return null
            val dx = b.x - a.x
            val dy = b.y - a.y
            val dist = hypot(dx, dy)
            // KiCad angle sense: counter-clockwise on screen (Y axis points down).
            var angle = atan2(-dy, dx) * 180.0 / PI
            if (angle < 0.0) angle += 360.0
            return String.format(Locale.US, "%.3f\u00A0mm   ΔX\u00A0%.3f   ΔY\u00A0%.3f   %.1f°", dist, dx, dy, angle)
        }
}

/** Action to execute once another schematic sheet finishes loading. */
sealed interface SheetFollowUp {
    data object None : SheetFollowUp
    data class SelectNet(val net: Int) : SheetFollowUp
    data class SelectSymbol(val index: Int) : SheetFollowUp
}

/**
 * Viewer state and commands, the Android counterpart of `App/BoardStore.swift`.
 * Survives configuration changes (rotation) and frees replaced native board handles safely.
 */
class BoardViewModel(application: Application) : AndroidViewModel(application) {

    private val app: Application get() = getApplication()

    private val _uiState = MutableStateFlow(BoardUiState())
    val uiState: StateFlow<BoardUiState> = _uiState.asStateFlow()

    val samples: List<SampleBoard> = listOf(
        SampleBoard(
            id = "pic_programmer",
            resource = "pic_programmer",
            schematics = listOf("pic_programmer", "pic_sockets"),
        ),
        SampleBoard(
            id = "pic_programmer_sch",
            resource = "pic_programmer",
            schematics = listOf("pic_programmer", "pic_sockets"),
            startWithSchematic = true,
        ),
        SampleBoard(
            id = "ecc83-pp",
            resource = "ecc83-pp",
        ),
    )

    private var parkedView: LoadedBoard? = null
    private var focusCounter: Int = 0
    private var snackbarCounter: Int = 0

    private var launchHandled: Boolean = false
    private var pendingFlip: Boolean = false
    private var pendingPanel: ActivePanel? = null
    private var pendingDemo: String? = null

    override fun onCleared() {
        super.onCleared()
        _uiState.value.board?.close()
        parkedView?.close()
        parkedView = null
    }

    // ---- Launch arguments and intents -------------------------------------------------------

    fun handleInitialIntent(intent: Intent?) {
        if (launchHandled) return
        launchHandled = true
        processIntent(intent)
    }

    fun handleNewIntent(intent: Intent?) {
        processIntent(intent)
    }

    private fun processIntent(intent: Intent?) {
        if (intent == null) return

        if (BuildConfig.DEBUG) {
            val sampleId = intent.getStringExtra("openSample")
            val panel = parsePanel(intent.getStringExtra("panel"))
            val demo = intent.getStringExtra("demo")
            val flip = intent.getBooleanExtra("flip", false)

            if (sampleId != null) {
                val sample = samples.firstOrNull { it.id == sampleId }
                if (sample != null) {
                    pendingFlip = flip
                    pendingPanel = panel
                    pendingDemo = demo
                    openSample(sample)
                    return
                }
            } else if (panel != null) {
                openPanel(panel)
                return
            }
        }

        if (intent.action == Intent.ACTION_VIEW) {
            val uri = intent.data
            if (uri != null) {
                openUri(uri)
            }
        }
    }

    private fun parsePanel(raw: String?): ActivePanel? = when (raw?.lowercase(Locale.ROOT)) {
        "layers" -> ActivePanel.LAYERS
        "info" -> ActivePanel.INFO
        "search" -> ActivePanel.SEARCH
        "help" -> ActivePanel.HELP
        else -> null
    }

    private fun runDemo(demo: String) {
        val board = _uiState.value.board ?: return
        val target = board.footprints.maxByOrNull { it.padCount }?.id ?: 0

        when (demo) {
            "select" -> selectFootprint(target)

            "net" -> {
                val busiest = board.nets.maxByOrNull { board.netPadCount(it.id) }
                if (busiest != null) {
                    selectNet(busiest.id)
                }
            }

            "measure" -> {
                val b = board.bounds
                _uiState.update {
                    it.copy(
                        measureMode = true,
                        selection = null,
                        measureA = PointD(b.minX + b.width * 0.2, b.minY + b.height * 0.3),
                        measureB = PointD(b.minX + b.width * 0.7, b.minY + b.height * 0.7),
                        measureSnapA = false,
                        measureSnapB = false,
                    )
                }
            }

            "labels" -> {
                val bounds = board.boundsOf(PickedItem.footprint(0), wholeNet = false)
                if (bounds != null) {
                    val metrics = app.resources.displayMetrics
                    val widthDp = metrics.widthPixels / metrics.density.coerceAtLeast(1f)
                    val targetBounds = if (widthDp < 700f && bounds.width > 12.0) {
                        val halfW = 6.0
                        val halfH = min(bounds.height / 2.0, 6.0)
                        BoardBounds(
                            minX = bounds.midX - halfW,
                            minY = bounds.midY - halfH,
                            maxX = bounds.midX + halfW,
                            maxY = bounds.midY + halfH,
                        )
                    } else {
                        bounds
                    }
                    focus(targetBounds, minSize = 12.0, reserveRight = false)
                }
            }

            "sheet" -> {
                val child = board.sheets.firstOrNull { it.parent == board.sheetIndex }
                if (child != null) {
                    openSheet(child.id)
                }
            }
        }
    }

    // ---- Opening files, folders and samples -------------------------------------------------

    fun openUri(uri: Uri) {
        if (_uiState.value.isLoading) return

        val display = FileReader.displayName(app, uri)
        val stem = ProjectFiles.fileStem(display)
        startLoad(stem)

        viewModelScope.launch {
            val result = loadOnBackground {
                val named = FileReader.read(app, uri)
                val name = ProjectFiles.fileStem(named.name)
                when {
                    LoadedBoard.looksLikeSchematic(named.data) ->
                        LoadedBoard.loadSchematic(listOf(named), root = 0, name = name)
                    LoadedBoard.eagleKind(named.data) != EagleKind.NONE ->
                        LoadedBoard.loadBoard(named.data, name = name)
                    LoadedBoard.looksLikeFabrication(named.data) ->
                        LoadedBoard.loadFabrication(listOf(named), name = name)
                    else ->
                        LoadedBoard.loadBoard(named.data, name = name)
                }
            }
            finishLoad(result, project = null)
        }
    }

    fun openUris(uris: List<Uri>) {
        if (uris.isEmpty()) return
        if (uris.size == 1) {
            openUri(uris[0])
            return
        }
        if (_uiState.value.isLoading) return

        val names = uris.map { FileReader.displayName(app, it) }
        val fallback = app.tr("Gerber files")
        val label = ProjectFiles.fabricationName(names, fallback)
        startLoad(label)

        viewModelScope.launch {
            var foundProject: ProjectFiles? = null
            val result = loadOnBackground {
                val projectFiles = FileReader.readProjectUris(app, uris)
                val project = projectFiles?.let { ProjectFiles.from(it, label) }
                if (project != null) {
                    foundProject = project
                    loadProjectInitial(project)
                } else {
                    LoadedBoard.loadFabrication(FileReader.readAllUris(app, uris), name = label)
                }
            }
            finishLoad(result, project = foundProject)
        }
    }

    fun openTreeUri(treeUri: Uri) {
        if (_uiState.value.isLoading) return

        try {
            app.contentResolver.takePersistableUriPermission(
                treeUri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION,
            )
        } catch (_: SecurityException) {
            // Transient permission is still valid for this session.
        }

        val folderName = FileReader.treeName(app, treeUri)
        startLoad(folderName)

        viewModelScope.launch {
            var foundProject: ProjectFiles? = null
            val result = loadOnBackground {
                val projectFiles = FileReader.readProjectTree(app, treeUri)
                val project = projectFiles?.let { ProjectFiles.from(it, folderName) }
                if (project != null) {
                    foundProject = project
                    loadProjectInitial(project)
                } else {
                    LoadedBoard.loadFabrication(FileReader.readAllTree(app, treeUri), name = folderName)
                }
            }
            finishLoad(result, project = foundProject)
        }
    }

    fun openSample(sample: SampleBoard) {
        if (_uiState.value.isLoading) return

        startLoad(sample.resource)

        viewModelScope.launch {
            var sampleProject: ProjectFiles? = null
            val result = loadOnBackground {
                val boardFileName = "${sample.resource}.kicad_pcb"
                val boardData = readSampleAsset(boardFileName)
                if (sample.schematics.isEmpty()) {
                    LoadedBoard.loadBoard(boardData, name = sample.resource)
                } else {
                    val schFiles = sample.schematics.map { sch ->
                        val fileName = "$sch.kicad_sch"
                        NamedFile(name = fileName, data = readSampleAsset(fileName))
                    }
                    sampleProject = ProjectFiles(
                        name = sample.resource,
                        board = NamedFile(name = boardFileName, data = boardData),
                        schematic = schFiles,
                    )
                    if (sample.startWithSchematic) {
                        LoadedBoard.loadSchematic(schFiles, root = 0, name = sample.resource)
                    } else {
                        LoadedBoard.loadBoard(boardData, name = sample.resource)
                    }
                }
            }
            finishLoad(result, project = sampleProject)
        }
    }

    private fun readSampleAsset(fileName: String): ByteArray {
        return try {
            app.assets.open("samples/$fileName").use { it.readBytes() }
        } catch (_: Exception) {
            throw NetloomException(app.tr("The sample file is missing from the app."))
        }
    }

    private fun loadProjectInitial(project: ProjectFiles): LoadedBoard {
        val boardFile = project.board
        return if (boardFile != null) {
            LoadedBoard.loadBoard(boardFile.data, name = project.name)
        } else {
            LoadedBoard.loadSchematic(project.schematic, root = -1, name = project.name)
        }
    }

    /**
     * Runs a board load on [Dispatchers.Default] and closes the native handle if the coroutine is
     * cancelled before ownership is handed to the main thread.
     */
    private suspend fun loadOnBackground(block: () -> LoadedBoard): Result<LoadedBoard> {
        val pending = AtomicReference<LoadedBoard?>(null)
        return try {
            val result = withContext(Dispatchers.Default) {
                runCatching {
                    block().also { pending.set(it) }
                }
            }
            pending.set(null)
            result
        } finally {
            pending.getAndSet(null)?.close()
        }
    }

    private fun startLoad(name: String) {
        _uiState.update {
            it.copy(
                isLoading = true,
                loadingName = name,
                errorMessage = null,
            )
        }
    }

    private fun finishLoad(result: Result<LoadedBoard>, project: ProjectFiles?) {
        result.onSuccess { loaded ->
            val oldBoard = _uiState.value.board
            val oldParked = parkedView
            parkedView = null

            val applyFlip = pendingFlip && !loaded.isSchematic
            val panel = pendingPanel
            val demo = pendingDemo
            pendingFlip = false
            pendingPanel = null
            pendingDemo = null

            presentBoard(
                loaded = loaded,
                project = project,
                keepLayers = false,
                initialFlip = applyFlip,
            )

            // Free old board handles only after the new state is published.
            if (oldBoard != null && oldBoard !== loaded) {
                oldBoard.close()
            }
            if (oldParked != null && oldParked !== loaded && oldParked !== oldBoard) {
                oldParked.close()
            }

            if (demo != null) {
                runDemo(demo)
            }

            if (panel != null) {
                viewModelScope.launch {
                    delay(350L)
                    openPanel(panel)
                }
            }
        }.onFailure { error ->
            pendingFlip = false
            pendingPanel = null
            pendingDemo = null
            _uiState.update {
                it.copy(
                    isLoading = false,
                    errorMessage = error.message?.takeIf { m -> m.isNotBlank() }
                        ?: app.tr("The file could not be opened."),
                )
            }
        }
    }

    private fun presentBoard(
        loaded: LoadedBoard,
        project: ProjectFiles?,
        keepLayers: Boolean,
        initialFlip: Boolean = false,
    ) {
        _uiState.update { state ->
            val sameLayers = keepLayers && state.board?.slots?.size == loaded.slots.size
            val visible = if (sameLayers) {
                state.visibleSlots
            } else {
                loaded.slots.filter { it.defaultVisible }.map { it.id }.toSet()
            }
            val hidden = if (sameLayers) state.hiddenKinds else emptySet()

            state.copy(
                board = loaded,
                project = project,
                isLoading = false,
                visibleSlots = visible,
                hiddenKinds = hidden,
                flipped = initialFlip,
                fitToken = state.fitToken + 1,
                cursorText = null,
                selection = null,
                highlightWholeNet = false,
                measureMode = false,
                measureA = null,
                measureB = null,
                measureSnapA = false,
                measureSnapB = false,
                focusRequest = null,
            )
        }
    }

    // ---- Project view switching (Board <-> Schematic) ---------------------------------------

    fun switchView() {
        val state = _uiState.value
        val current = state.board ?: return
        val project = state.project ?: return
        if (!state.canSwitchView) return

        val other = parkedView
        if (other != null) {
            parkedView = current
            presentBoard(other, project = project, keepLayers = false)
            return
        }

        val toSchematic = !current.isSchematic
        startLoad(project.name)

        viewModelScope.launch {
            val result = loadOnBackground {
                if (toSchematic) {
                    LoadedBoard.loadSchematic(project.schematic, root = -1, name = project.name)
                } else {
                    val boardFile = project.board
                        ?: throw NetloomException(app.tr("The file could not be opened."))
                    LoadedBoard.loadBoard(boardFile.data, name = project.name)
                }
            }
            result.onSuccess { loaded ->
                parkedView = current
                presentBoard(loaded, project = project, keepLayers = false)
            }.onFailure { error ->
                _uiState.update {
                    it.copy(
                        isLoading = false,
                        errorMessage = error.message?.takeIf { m -> m.isNotBlank() }
                            ?: app.tr("The file could not be opened."),
                    )
                }
            }
        }
    }

    // ---- Schematic sheets -------------------------------------------------------------------

    fun openSheet(index: Int, followUp: SheetFollowUp = SheetFollowUp.None) {
        val state = _uiState.value
        val current = state.board ?: return
        if (!current.isSchematic || index !in current.sheets.indices || state.isLoading) return

        if (index == current.sheetIndex) {
            runFollowUp(followUp)
            return
        }

        val sheetTitle = current.sheets[index].displayTitle(app.tr("Root sheet"))
        startLoad(sheetTitle)

        viewModelScope.launch {
            val result = loadOnBackground { current.openSheet(index) }
            result.onSuccess { loaded ->
                presentBoard(loaded, project = _uiState.value.project, keepLayers = true)
                if (current !== loaded && current !== parkedView) {
                    current.close()
                }
                runFollowUp(followUp)
            }.onFailure { error ->
                _uiState.update { it.copy(isLoading = false) }
                showSnackbar(
                    error.message?.takeIf { m -> m.isNotBlank() }
                        ?: app.tr("The sheet could not be opened."),
                )
            }
        }
    }

    private fun runFollowUp(followUp: SheetFollowUp) {
        when (followUp) {
            SheetFollowUp.None -> Unit
            is SheetFollowUp.SelectNet -> selectNet(followUp.net)
            is SheetFollowUp.SelectSymbol -> selectFootprint(followUp.index)
        }
    }

    fun showNetOnSheet(sheet: Int) {
        val net = _uiState.value.selection?.item?.net ?: return
        if (net <= 0) return
        openSheet(sheet, SheetFollowUp.SelectNet(net))
    }

    fun selectSchematicSymbol(entry: SchematicSymbolEntry) {
        openSheet(entry.sheet, SheetFollowUp.SelectSymbol(entry.index))
    }

    fun goToNet(net: Int) {
        val board = _uiState.value.board ?: return
        if (board.isSchematic) {
            val sheets = board.netSheets(net)
            if (board.sheetIndex !in sheets && sheets.isNotEmpty()) {
                openSheet(sheets.first(), SheetFollowUp.SelectNet(net))
                return
            }
        }
        selectNet(net)
    }

    // ---- Panels, dialogs and notices --------------------------------------------------------

    fun openPanel(panel: ActivePanel) {
        _uiState.update { it.copy(activePanel = panel) }
    }

    fun togglePanel(panel: ActivePanel) {
        _uiState.update {
            it.copy(activePanel = if (it.activePanel == panel) null else panel)
        }
    }

    fun closePanel() {
        _uiState.update { it.copy(activePanel = null) }
    }

    fun clearError() {
        _uiState.update { it.copy(errorMessage = null) }
    }

    fun showSnackbar(message: String) {
        snackbarCounter += 1
        _uiState.update { it.copy(snackbar = SnackbarNotice(snackbarCounter, message)) }
    }

    fun clearSnackbar() {
        _uiState.update { it.copy(snackbar = null) }
    }

    // ---- View state & layer visibility ------------------------------------------------------

    fun requestFit() {
        _uiState.update { it.copy(fitToken = it.fitToken + 1) }
    }

    fun toggleFlipped() {
        _uiState.update {
            if (it.isSchematicView) it else it.copy(flipped = !it.flipped)
        }
    }

    fun setFlipped(flipped: Boolean) {
        _uiState.update {
            if (it.isSchematicView) it else it.copy(flipped = flipped)
        }
    }

    fun setSlotVisible(slot: LayerSlot, visible: Boolean) {
        _uiState.update { state ->
            val next = if (visible) state.visibleSlots + slot.id else state.visibleSlots - slot.id
            state.copy(visibleSlots = next)
        }
    }

    fun setCategoryShown(category: ObjectCategory, shown: Boolean) {
        _uiState.update { state ->
            val next = state.hiddenKinds.toMutableSet()
            for (kind in category.kinds) {
                if (shown) next.remove(kind) else next.add(kind)
            }
            state.copy(hiddenKinds = next)
        }
    }

    fun showAllLayers() {
        val board = _uiState.value.board ?: return
        _uiState.update { it.copy(visibleSlots = board.slots.map { s -> s.id }.toSet()) }
    }

    fun showCopperOnly() {
        val board = _uiState.value.board ?: return
        val ids = board.slots
            .filter {
                it.kind == LayerKind.COPPER ||
                    it.kind == LayerKind.EDGE ||
                    it.kind == LayerKind.VIRTUAL_SLOT
            }
            .map { it.id }
            .toSet()
        _uiState.update { it.copy(visibleSlots = ids) }
    }

    fun showSide(front: Boolean) {
        val board = _uiState.value.board ?: return
        val side = if (front) 1 else -1
        val ids = board.slots
            .filter {
                it.side == side ||
                    it.kind == LayerKind.EDGE ||
                    it.kind == LayerKind.VIRTUAL_SLOT
            }
            .map { it.id }
            .toSet()
        _uiState.update { it.copy(visibleSlots = ids, flipped = !front) }
    }

    // ---- Taps, selection and focus ----------------------------------------------------------

    fun handleTap(point: PointD, tolerance: Double) {
        val state = _uiState.value
        val board = state.board ?: return

        val cursor = String.format(Locale.US, "X %.3f mm   Y %.3f mm", point.x, point.y)
        _uiState.update { it.copy(cursorText = cursor) }

        if (state.measureMode) {
            measureTap(board, point, tolerance)
            return
        }

        // Tapping the same spot again steps through overlapping candidates.
        val currentSel = state.selection
        if (currentSel != null && currentSel.tapPoint != null && currentSel.candidates.size > 1) {
            val dist = hypot(currentSel.tapPoint.x - point.x, currentSel.tapPoint.y - point.y)
            if (dist <= tolerance) {
                val nextIndex = (currentSel.candidateIndex + 1) % currentSel.candidates.size
                val nextItem = currentSel.candidates[nextIndex]
                val nextSel = currentSel.copy(
                    item = nextItem,
                    info = board.describe(nextItem),
                    netInfo = if (nextItem.net > 0) board.describeNet(nextItem.net) else null,
                    candidateIndex = nextIndex,
                )
                _uiState.update { it.copy(selection = nextSel) }
                return
            }
        }

        val hits = board.pick(
            point = point,
            tolerance = tolerance,
            visible = visibilityBytes(board, state.visibleSlots),
            hiddenKinds = hiddenKindMask(state.hiddenKinds),
            flipped = state.flipped,
        )

        val first = hits.firstOrNull()
        if (first == null) {
            _uiState.update { it.copy(selection = null) }
            return
        }

        selectItem(board, first, hits, point)
    }

    private fun selectItem(
        board: LoadedBoard,
        item: PickedItem,
        candidates: List<PickedItem>,
        tapPoint: PointD?,
    ) {
        val sel = Selection(
            item = item,
            info = board.describe(item),
            netInfo = if (item.net > 0 && item.itemType != ItemType.NOTHING) {
                board.describeNet(item.net)
            } else {
                null
            },
            candidates = candidates,
            candidateIndex = 0,
            tapPoint = tapPoint,
        )
        _uiState.update { it.copy(selection = sel) }
    }

    fun nextCandidate() {
        val state = _uiState.value
        val board = state.board ?: return
        val sel = state.selection ?: return
        if (sel.candidates.size <= 1) return

        val nextIndex = (sel.candidateIndex + 1) % sel.candidates.size
        val nextItem = sel.candidates[nextIndex]
        val nextSel = sel.copy(
            item = nextItem,
            info = board.describe(nextItem),
            netInfo = if (nextItem.net > 0) board.describeNet(nextItem.net) else null,
            candidateIndex = nextIndex,
        )
        _uiState.update { it.copy(selection = nextSel) }
    }

    fun toggleHighlightWholeNet() {
        _uiState.update { it.copy(highlightWholeNet = !it.highlightWholeNet) }
    }

    fun clearSelection() {
        _uiState.update { it.copy(selection = null, highlightWholeNet = false) }
    }

    fun selectFootprint(index: Int) {
        val board = _uiState.value.board ?: return
        val item = if (board.isSchematic) PickedItem.symbol(index) else PickedItem.footprint(index)
        selectItem(board, item, listOf(item), tapPoint = null)
        _uiState.update { it.copy(highlightWholeNet = false, measureMode = false) }
        focusOnSelection()
    }

    fun selectNet(net: Int) {
        val board = _uiState.value.board ?: return
        val item = PickedItem.net(net)
        selectItem(board, item, listOf(item), tapPoint = null)
        _uiState.update { it.copy(highlightWholeNet = true, measureMode = false) }
        focusOnSelection()
    }

    fun focusOnSelection() {
        val state = _uiState.value
        val board = state.board ?: return
        val sel = state.selection ?: return
        val wholeNet = sel.item.itemType == ItemType.NOTHING ||
            (state.highlightWholeNet && sel.item.net > 0)
        val bounds = board.boundsOf(sel.item, wholeNet)
        if (bounds != null) {
            focus(bounds, minSize = if (wholeNet) 5.0 else 3.0, reserveRight = true)
        }
    }

    private fun focus(bounds: BoardBounds, minSize: Double, reserveRight: Boolean) {
        val growX = max(0.0, minSize - bounds.width) / 2.0
        val growY = max(0.0, minSize - bounds.height) / 2.0
        val expanded = BoardBounds(
            minX = bounds.minX - growX,
            minY = bounds.minY - growY,
            maxX = bounds.maxX + growX,
            maxY = bounds.maxY + growY,
        )
        focusCounter += 1
        _uiState.update {
            it.copy(focusRequest = FocusRequest(expanded, focusCounter, reserveRight))
        }
    }

    // ---- Measuring --------------------------------------------------------------------------

    fun toggleMeasureMode() {
        setMeasureMode(!_uiState.value.measureMode)
    }

    fun setMeasureMode(enabled: Boolean) {
        _uiState.update { state ->
            if (enabled) {
                state.copy(measureMode = true)
            } else {
                state.copy(
                    measureMode = false,
                    measureA = null,
                    measureB = null,
                    measureSnapA = false,
                    measureSnapB = false,
                )
            }
        }
    }

    fun clearMeasurement() {
        _uiState.update {
            it.copy(
                measureA = null,
                measureB = null,
                measureSnapA = false,
                measureSnapB = false,
            )
        }
    }

    private fun measureTap(board: LoadedBoard, point: PointD, tolerance: Double) {
        val state = _uiState.value
        val snapped = board.snap(point, tolerance, visibilityBytes(board, state.visibleSlots))
        val target = snapped ?: point
        if (state.measureA == null || state.measureB != null) {
            _uiState.update {
                it.copy(
                    measureA = target,
                    measureSnapA = snapped != null,
                    measureB = null,
                    measureSnapB = false,
                )
            }
        } else {
            _uiState.update {
                it.copy(
                    measureB = target,
                    measureSnapB = snapped != null,
                )
            }
        }
    }

    private fun visibilityBytes(board: LoadedBoard, visibleSlots: Set<Int>): ByteArray =
        ByteArray(board.slots.size) { idx -> if (idx in visibleSlots) 1 else 0 }

    private fun hiddenKindMask(hiddenKinds: Set<Int>): Int =
        hiddenKinds.fold(0) { mask, kind -> if (kind in 0 until 32) mask or (1 shl kind) else mask }
}
