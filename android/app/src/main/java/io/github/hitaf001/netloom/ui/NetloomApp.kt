// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import android.app.Activity
import android.content.ClipData
import android.content.Context
import android.content.ContextWrapper
import android.content.Intent
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.union
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.material3.VerticalDivider
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.hitaf001.netloom.ActivePanel
import io.github.hitaf001.netloom.BoardUiState
import io.github.hitaf001.netloom.BoardViewModel
import io.github.hitaf001.netloom.EditSheet
import io.github.hitaf001.netloom.ImpedancePage
import io.github.hitaf001.netloom.PlacementSheet
import io.github.hitaf001.netloom.STEP_MIME_TYPE
import io.github.hitaf001.netloom.SchematicPlaceTool
import io.github.hitaf001.netloom.canvas.BoardCanvas
import io.github.hitaf001.netloom.core.BoardBounds
import io.github.hitaf001.netloom.core.BoardKind
import io.github.hitaf001.netloom.core.ItemType
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.SampleBoard
import io.github.hitaf001.netloom.gridTitle
import io.github.hitaf001.netloom.tr

/**
 * Root Compose UI: top toolbar, schematic sheet bar, OpenGL ES board canvas, floating edit and
 * track-routing bars, status bar, selection card, measure bar, toast with undo, wide side sheet /
 * narrow modal bottom sheets, and unsaved-edits / external-change confirmation dialogs.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun NetloomApp(viewModel: BoardViewModel) {
    val state by viewModel.uiState.collectAsStateWithLifecycle()
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current

    val openFilesLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenMultipleDocuments(),
    ) { uris ->
        if (uris.isNotEmpty()) {
            viewModel.openUris(uris)
        }
    }

    val openFolderLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { treeUri ->
        if (treeUri != null) {
            viewModel.openTreeUri(treeUri)
        }
    }

    val saveAsLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.CreateDocument("application/octet-stream"),
    ) { uri ->
        viewModel.saveAsToUri(uri)
    }

    val saveFolderLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { treeUri ->
        viewModel.saveSchematicToFolder(treeUri)
    }

    val libraryFolderLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { treeUri ->
        viewModel.chooseLibraryFolder(treeUri)
    }
    val chooseLibraryFolder = {
        try {
            libraryFolderLauncher.launch(null)
        } catch (_: Exception) {
            viewModel.showToast(context.tr("The folder could not be read."), isError = true)
        }
    }

    var pickCustomRules by rememberSaveable { mutableStateOf(false) }
    val importRulesLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument(),
    ) { uri ->
        viewModel.importRules(uri, preferCustomRules = pickCustomRules)
    }

    val exportZipLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.CreateDocument("application/zip"),
    ) { uri ->
        viewModel.finishFabExport(uri)
    }

    val exportPdfLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.CreateDocument("application/pdf"),
    ) { uri ->
        viewModel.finishFabExport(uri)
    }

    val exportStepLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.CreateDocument(STEP_MIME_TYPE),
    ) { uri ->
        viewModel.finishFabExport(uri)
    }

    val exportCsvLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.CreateDocument("text/csv"),
    ) { uri ->
        viewModel.finishFabExport(uri)
    }

    val openFiles = { openFilesLauncher.launch(arrayOf("*/*")) }
    val openFolder = { openFolderLauncher.launch(null) }
    val pickRulesFile: (Boolean) -> Unit = { custom ->
        pickCustomRules = custom
        importRulesLauncher.launch(arrayOf("*/*"))
    }

    LaunchedEffect(state.saveAsRequest?.id) {
        val req = state.saveAsRequest ?: return@LaunchedEffect
        viewModel.consumeSaveAsRequest()
        try {
            saveAsLauncher.launch(req.suggestedName)
        } catch (_: Exception) {
            viewModel.saveAsToUri(null)
        }
    }

    LaunchedEffect(state.saveFolderRequest) {
        if (state.saveFolderRequest == null) return@LaunchedEffect
        viewModel.consumeSaveFolderRequest()
        try {
            saveFolderLauncher.launch(null)
        } catch (_: Exception) {
            viewModel.saveSchematicToFolder(null)
        }
    }

    LaunchedEffect(state.fabExportRequest?.id) {
        val req = state.fabExportRequest ?: return@LaunchedEffect
        viewModel.consumeFabExportRequest()
        try {
            when (req.mimeType) {
                "application/zip" -> exportZipLauncher.launch(req.suggestedName)
                "application/pdf" -> exportPdfLauncher.launch(req.suggestedName)
                STEP_MIME_TYPE -> exportStepLauncher.launch(req.suggestedName)
                else -> exportCsvLauncher.launch(req.suggestedName)
            }
        } catch (_: Exception) {
            viewModel.finishFabExport(null)
        }
    }

    LaunchedEffect(state.shareFileRequest?.id) {
        val req = state.shareFileRequest ?: return@LaunchedEffect
        viewModel.consumeShareFileRequest()
        try {
            val send = Intent(Intent.ACTION_SEND).apply {
                type = req.mimeType
                putExtra(Intent.EXTRA_STREAM, req.uri)
                putExtra(Intent.EXTRA_SUBJECT, req.title)
                clipData = ClipData.newRawUri(req.title, req.uri)
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            val chooser = Intent.createChooser(send, req.title).apply {
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            context.startActivity(chooser)
        } catch (_: Exception) {
            viewModel.showToast(context.tr("The file could not be written."), isError = true)
        }
    }

    DisposableEffect(lifecycleOwner) {
        val observer = LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_RESUME) {
                viewModel.checkExternalChanges()
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
        }
    }

    val view = LocalView.current
    DisposableEffect(state.isFullScreen, view) {
        val window = context.findActivity()?.window
        if (window != null) {
            val controller = WindowCompat.getInsetsController(window, view)
            if (state.isFullScreen) {
                controller.systemBarsBehavior =
                    WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                controller.hide(WindowInsetsCompat.Type.systemBars())
            } else {
                controller.show(WindowInsetsCompat.Type.systemBars())
            }
        }
        onDispose {
            val w = context.findActivity()?.window
            if (w != null && state.isFullScreen) {
                WindowCompat.getInsetsController(w, view)
                    .show(WindowInsetsCompat.Type.systemBars())
            }
        }
    }

    // Back undoes one step at a time and ends at the start screen; only from there it leaves the app.
    BackHandler(
        enabled = state.board != null || state.pcbUpdateShown || state.activeEditSheet != null || state.activePanel != null || state.annotateSheetShown,
        onBack = viewModel::goBack,
    )

    // The tuner of a track that is no longer selected goes.
    val tuneLeft = state.tune != null && state.tuneOverlay == null && state.activeTune == null
    LaunchedEffect(tuneLeft) {
        if (tuneLeft) viewModel.endTune()
    }

    // System back exits full-screen mode first.
    BackHandler(
        enabled = state.isFullScreen,
        onBack = viewModel::exitFullScreen,
    )

    val rootSheetLabel = tr("Root sheet")
    val barTitle = remember(state.board, state.docState.modified, rootSheetLabel) {
        val b = state.board ?: return@remember "Netloom"
        val current = b.currentSheet
        if (b.isSchematic && current != null && current.id != 0) {
            "${b.name} › ${current.displayTitle(rootSheetLabel)}"
        } else if (state.docState.modified) {
            "${b.name} •"
        } else {
            b.name
        }
    }

    BoxWithConstraints(modifier = Modifier.fillMaxSize()) {
        val isWide = maxWidth >= 700.dp
        // up to 15 buttons of 48 dp, the way back and some of the title
        val barFitsAll = maxWidth >= 1000.dp
        val sheetMaxHeight = maxHeight * 0.85f
        val safeBottom = WindowInsets.navigationBars.union(WindowInsets.displayCutout)
            .only(WindowInsetsSides.Bottom + WindowInsetsSides.Horizontal)
        val hasSideContent = state.activePanel != null || state.activeEditSheet != null || state.pcbUpdateShown

        Scaffold(
            contentWindowInsets = safeBottom,
            topBar = {
                if (!state.isFullScreen) {
                    Column {
                        NetloomTopBar(
                            title = barTitle,
                            state = state,
                            samples = viewModel.samples,
                            isWide = barFitsAll,
                            isMedium = isWide,
                            onOpenFiles = openFiles,
                            onOpenFolder = openFolder,
                            onOpenLocations = { viewModel.openPlacement(PlacementSheet.LOCATIONS) },
                            onOpenSample = viewModel::openSample,
                            onSwitchView = viewModel::switchView,
                            onToggleEdit = viewModel::toggleEditMode,
                            onToggleFullScreen = viewModel::toggleFullScreen,
                            onToggleMeasure = viewModel::toggleMeasureMode,
                            onToggleFlip = viewModel::toggleFlipped,
                            onToggle3D = { viewModel.setView3D(!state.show3D) },
                            onFit = viewModel::requestFit,
                            onOpenPanel = viewModel::togglePanel,
                            onUpdatePcb = viewModel::updatePcb,
                            onNewProject = { viewModel.openPlacement(PlacementSheet.NEW_PROJECT) },
                            onNewPart = { viewModel.openPlacement(PlacementSheet.PART_KIND) },
                            onAntenna = { viewModel.openPlacement(PlacementSheet.ANTENNA) },
                            onPicture = { viewModel.openPlacement(PlacementSheet.PICTURE) },
                            onVoltageDrop = { viewModel.openPlacement(PlacementSheet.VOLTAGE_DROP) },
                            onHome = viewModel::closeProject,
                        )
                        val board = state.board
                        if (board != null && board.isSchematic && board.sheets.size > 1) {
                            SchematicSheetBar(
                                board = board,
                                onOpenSheet = { viewModel.openSheet(it) },
                            )
                        }
                    }
                }
            },
        ) { innerPadding ->
            val density = LocalDensity.current
            var statusBarHeightPx by remember { mutableIntStateOf(0) }
            // on a telephone the card and the bar of the tuner would cover the meanders between them
            val showSelectionCard = state.selection != null && !state.measureMode && !hasSideContent &&
                (isWide || state.activeTune == null) &&
                (!state.show3D || state.selection?.item?.itemType == ItemType.FOOTPRINT)
            val showGroupCard = state.multiSelection.size >= 2 && !state.measureMode && !hasSideContent && !state.show3D
            val sideEndPadding = if (isWide && hasSideContent) 380.dp else 0.dp
            val showStatusBar = !state.isFullScreen && !state.show3D &&
                (isWide || (!showSelectionCard && !showGroupCard && !hasSideContent))
            val flowResult = viewModel.flow.result?.takeIf { !state.show3D && viewModel.flow.isShownOn(state.board) }
            // a new map: the board makes room for its bar
            var flowBarHeightPx by remember { mutableIntStateOf(0) }
            val flowInsetPx = if (flowResult != null && !state.editMode && !state.measureMode) flowBarHeightPx else 0
            val fitTopInsetPx = if (state.isFullScreen) {
                0f
            } else {
                with(density) { innerPadding.calculateTopPadding().toPx() } + flowInsetPx
            }
            val fitBottomInsetPx = if (state.isFullScreen) {
                0f
            } else {
                with(density) { innerPadding.calculateBottomPadding().toPx() } + statusBarHeightPx.toFloat()
            }

            Box(modifier = Modifier.fillMaxSize()) {
                val board = state.board
                if (board != null) {
                    val checkMarkers = remember(
                        board,
                        state.drcReport,
                        state.drcStale,
                        state.ercReport,
                        state.ercStale,
                    ) {
                        if (board.isSchematic) state.ercMarkers else state.drcMarkers
                    }
                    val checkFocus = if (board.isSchematic) state.ercFocusPosition else state.drcFocusPosition
                    // GL canvas fills the entire window edge to edge, also under the translucent top bar.
                    BoardCanvas(
                        board = board,
                        visibleSlots = state.visibleSlots,
                        hiddenKinds = state.hiddenKinds,
                        flipped = state.flipped,
                        fitToken = state.fitToken,
                        highlight = state.highlight,
                        measureA = state.measureA,
                        measureB = state.measureB,
                        focus = state.focusRequest,
                        dragPreview = state.dragPreview,
                        route = state.routeToolConfig,
                        drcMarkers = checkMarkers,
                        drcFocus = checkFocus,
                        demoStroke = state.demoStroke,
                        onTap = viewModel::handleTap,
                        onDragBegin = viewModel::dragCanBegin,
                        onDragSnap = viewModel::dragSnapped,
                        onDragEnd = viewModel::dragEnded,
                        routeBuilder = viewModel::buildRoute,
                        onRouteFinished = viewModel::finishRoute,
                        schematicWireBuilder = viewModel::buildSchematicWire,
                        onSchematicWireFinished = viewModel::finishSchematicWire,
                        onStylus = viewModel::stylusSeen,
                        fitTopInsetPx = fitTopInsetPx,
                        fitBottomInsetPx = fitBottomInsetPx,
                        onRenderError = viewModel::handleRenderError,
                        zonePolygon = state.zonePreviewPoints,
                        zoneColorArgb = state.previewColorArgb,
                        selectRect = state.selectRect,
                        tune = state.tuneOverlay,
                        flow = viewModel.flow.run { if (isShownOn(board)) overlay else null },
                        modifier = Modifier.fillMaxSize(),
                    )

                    if (state.show3D) {
                        Board3DScreen(
                            board = board,
                            buildScene = viewModel::buildScene,
                            flipped = state.flipped,
                            fitToken = state.fitToken,
                            onFlip = viewModel::setFlipped,
                            onClose = { viewModel.setView3D(false) },
                            selected = state.selectedFootprints,
                            onPick = viewModel::pick3D,
                            modifier = Modifier.fillMaxSize(),
                        )
                    }

                    // Overlays keep Scaffold insets so bars, status pill and cards stay clear of the top bar and cutouts.
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .padding(innerPadding)
                            .consumeWindowInsets(innerPadding),
                    ) {
                        // Status bar (hidden in full screen, in 3D, or on narrow windows with a card/sheet open)
                        if (showStatusBar) {
                            StatusBar(
                                state = state,
                                modifier = Modifier
                                    .align(Alignment.BottomStart)
                                    .onGloballyPositioned { coords ->
                                        statusBarHeightPx = coords.size.height
                                    }
                                    .padding(start = 12.dp, top = 12.dp, bottom = 12.dp, end = 12.dp + sideEndPadding),
                            )
                        }

                        if (!state.isFullScreen && state.measureMode && !state.show3D) {
                            MeasureBar(
                                state = state,
                                onReset = viewModel::clearMeasurement,
                                onClose = { viewModel.setMeasureMode(false) },
                                modifier = Modifier
                                    .align(Alignment.TopCenter)
                                    .padding(end = sideEndPadding),
                            )
                        }

                        if (!state.isFullScreen && !state.editMode && !state.measureMode && flowResult != null) {
                            VoltageDropBar(
                                model = viewModel.flow,
                                result = flowResult,
                                onValues = { viewModel.openPlacement(PlacementSheet.VOLTAGE_DROP) },
                                modifier = Modifier
                                    .align(Alignment.TopCenter)
                                    .onGloballyPositioned { flowBarHeightPx = it.size.height }
                                    .padding(top = 10.dp, end = sideEndPadding),
                            )
                        }

                        if (!state.isFullScreen && state.editMode && !state.show3D) {
                            Column(
                                modifier = Modifier
                                    .align(Alignment.TopCenter)
                                    .padding(top = 10.dp, end = sideEndPadding),
                                horizontalAlignment = Alignment.CenterHorizontally,
                                verticalArrangement = Arrangement.spacedBy(6.dp),
                            ) {
                                if (state.isSchematicView) {
                                    SchematicEditBar(
                                        state = state,
                                        isWide = isWide,
                                        onUndo = viewModel::undo,
                                        onRedo = viewModel::redo,
                                        onToggleWireTool = { viewModel.toggleSchematicWireTool(bus = it) },
                                        onSelectPlaceTool = viewModel::setSchematicPlaceTool,
                                        onAnnotate = viewModel::showAnnotateSheet,
                                        onRotate = viewModel::rotateSchematicSelection,
                                        onMirror = viewModel::mirrorSchematicSelection,
                                        onDelete = viewModel::deleteSchematicSelection,
                                        onToggleSelectTool = viewModel::toggleSelectTool,
                                        onCopy = { viewModel.copyGroup() },
                                        onPaste = viewModel::pasteClipboard,
                                        onOpenSheet = viewModel::openEditSheet,
                                        onAddSymbol = { viewModel.openPlacement(PlacementSheet.SYMBOLS) },
                                        onSave = { viewModel.save() },
                                        onSaveAs = viewModel::saveAs,
                                        onFinishEditing = { viewModel.setEditMode(false) },
                                    )
                                    if (state.schematicWireTool || state.schematicPlaceTool != null) {
                                        SchematicToolBar(
                                            state = state,
                                            onToggleFinger = viewModel::toggleFingerDrawing,
                                            onClose = {
                                                if (state.schematicWireTool) {
                                                    viewModel.setSchematicWireTool(false)
                                                } else {
                                                    viewModel.setSchematicPlaceTool(null)
                                                }
                                            },
                                        )
                                    }
                                } else EditBar(
                                    state = state,
                                    deleteTarget = viewModel.deleteTarget(state),
                                    isWide = isWide,
                                    onUndo = viewModel::undo,
                                    onRedo = viewModel::redo,
                                    onToggleDrawTool = viewModel::toggleDrawTool,
                                    onTuneLength = viewModel::toggleTune,
                                    onToggleZoneDrawTool = viewModel::toggleZoneDrawTool,
                                    onFillZones = viewModel::fillZones,
                                    onAddText = viewModel::openAddText,
                                    onStartShapeDraw = viewModel::startShapeDrawTool,
                                    onRotate = viewModel::rotateSelection,
                                    onFlip = viewModel::flipGroup,
                                    onDelete = viewModel::deleteSelection,
                                    onToggleSelectTool = viewModel::toggleSelectTool,
                                    onCopy = { viewModel.copyGroup() },
                                    onPaste = viewModel::pasteClipboard,
                                    onOpenSheet = viewModel::openEditSheet,
                                    onOpenPlacement = { viewModel.openPlacement(it) },
                                    onSelectGrid = viewModel::setGridStep,
                                    onSave = { viewModel.save() },
                                    onSaveAs = viewModel::saveAs,
                                    onFinishEditing = { viewModel.setEditMode(false) },
                                )
                                if (state.drawTool) {
                                    RouteToolBar(
                                        state = state,
                                        isWide = isWide,
                                        onSelectLayer = viewModel::setRouteLayer,
                                        onSelectWidth = viewModel::setRouteWidth,
                                        onSelectVia = viewModel::setRouteVia,
                                        onSelectPairSize = viewModel::setRoutePairSize,
                                        onTogglePair = viewModel::toggleRoutePair,
                                        onToggleShove = viewModel::toggleRouteShove,
                                        onToggleFinger = viewModel::toggleFingerDrawing,
                                    )
                                }
                                state.activeTune?.let { tune ->
                                    var bar by remember { mutableStateOf<BoardBounds?>(null) }
                                    LaunchedEffect(tune.item, tune.plan.mode, bar != null) {
                                        bar?.let(viewModel::revealTune)
                                    }
                                    TuneBar(
                                        session = tune,
                                        nets = state.board?.nets.orEmpty(),
                                        onChange = viewModel::updateTune,
                                        onMode = viewModel::startTune,
                                        netLength = viewModel::netLength,
                                        onApply = viewModel::applyTune,
                                        onRemove = viewModel::removeTune,
                                        onClose = viewModel::endTune,
                                        modifier = Modifier.onGloballyPositioned {
                                            val box = it.boundsInRoot()
                                            bar = BoardBounds(
                                                minX = box.left.toDouble(),
                                                minY = box.top.toDouble(),
                                                maxX = box.right.toDouble(),
                                                maxY = box.bottom.toDouble(),
                                            )
                                        },
                                    )
                                }
                                if (state.zoneDrawTool) {
                                    ZoneDrawBar(
                                        cornerCount = state.zoneOutlinePoints.size,
                                        onUndoCorner = viewModel::undoZoneCorner,
                                        onCancel = viewModel::cancelZoneDraw,
                                        onDone = viewModel::finishZoneDraw,
                                    )
                                }
                                val shapeKind = state.shapeDrawTool
                                if (shapeKind != null) {
                                    ShapeDrawBar(
                                        state = state,
                                        kind = shapeKind,
                                        onSelectLayer = viewModel::setShapeDrawLayer,
                                        onSelectWidth = viewModel::setShapeDrawWidth,
                                        onToggleFilled = viewModel::toggleShapeDrawFilled,
                                        onUndoPoint = viewModel::undoShapePoint,
                                        onCancel = viewModel::cancelShapeDraw,
                                        onFinish = viewModel::finishShapeDraw,
                                    )
                                }
                                if (flowResult != null) {
                                    VoltageDropBar(
                                        model = viewModel.flow,
                                        result = flowResult,
                                        onValues = { viewModel.openPlacement(PlacementSheet.VOLTAGE_DROP) },
                                    )
                                }
                                if (state.zoneFillRunning) {
                                    ZoneFillProgressBar(
                                        progress = state.zoneFillProgress,
                                        onCancel = viewModel::cancelZoneFill,
                                    )
                                }
                            }
                        } else if (!state.isFullScreen && state.zoneFillRunning && !state.show3D) {
                            ZoneFillProgressBar(
                                progress = state.zoneFillProgress,
                                onCancel = viewModel::cancelZoneFill,
                                modifier = Modifier
                                    .align(Alignment.TopCenter)
                                    .padding(top = 10.dp, end = sideEndPadding),
                            )
                        }

                        val selection = state.selection
                        if (showSelectionCard && selection != null) {
                            val canEditText = remember(selection, state.boardGeneration, state.editMode, state.canEdit) {
                                viewModel.canEditSelectedText(state)
                            }
                            val canEditShape = remember(selection, state.boardGeneration, state.editMode, state.canEdit) {
                                viewModel.canEditSelectedShape(state)
                            }
                            SelectionCard(
                                state = state,
                                selection = selection,
                                isWide = isWide,
                                onClose = viewModel::clearSelection,
                                onToggleHighlightNet = viewModel::toggleHighlightWholeNet,
                                onFocus = viewModel::focusOnSelection,
                                onOpenSheet = { viewModel.openSheet(it) },
                                onShowNetOnSheet = viewModel::showNetOnSheet,
                                onNextCandidate = viewModel::nextCandidate,
                                onEditZoneProperties = viewModel::openZoneProperties,
                                canEditText = canEditText,
                                canEditShape = canEditShape,
                                onEditTextProperties = viewModel::openTextProperties,
                                onEditShapeProperties = viewModel::openShapeProperties,
                                onShowInOtherView = viewModel::showInOtherView,
                                extraActions = { SchematicItemButtons(state, viewModel, it) },
                                modifier = Modifier
                                    .align(
                                        when {
                                            isWide -> Alignment.TopEnd
                                            state.show3D -> Alignment.TopCenter
                                            else -> Alignment.BottomCenter
                                        },
                                    )
                                    .then(
                                        if (isWide && state.isFullScreen) {
                                            Modifier.windowInsetsPadding(
                                                WindowInsets.safeDrawing.only(WindowInsetsSides.Top),
                                            )
                                        } else {
                                            Modifier
                                        },
                                    )
                                    .padding(
                                        top = when {
                                            isWide && state.isFullScreen -> 64.dp
                                            isWide && state.editMode && (
                                                state.drawTool || state.zoneDrawTool || state.shapeDrawTool != null ||
                                                    state.zoneFillRunning ||
                                                    state.schematicWireTool || state.schematicPlaceTool != null
                                                ) -> 118.dp
                                            isWide && state.editMode -> 68.dp
                                            else -> 12.dp
                                        },
                                        start = 12.dp,
                                        end = 12.dp,
                                        bottom = 12.dp,
                                    ),
                            )
                        }

                        if (state.showsBlankHint) {
                            BlankHint(
                                state = state,
                                onAddSymbol = {
                                    viewModel.setEditMode(true)
                                    viewModel.openSymbolsWhenReady()
                                },
                                onUpdatePcb = viewModel::updatePcb,
                                modifier = Modifier.align(Alignment.Center),
                            )
                        }

                        if (showGroupCard) {
                            GroupCard(
                                state = state,
                                isWide = isWide,
                                onClear = viewModel::clearGroup,
                                onFocus = viewModel::focusOnGroupNow,
                                onCopy = { viewModel.copyGroup() },
                                onCut = viewModel::cutGroup,
                                onShowInOtherView = viewModel::showInOtherView,
                                modifier = Modifier
                                    .align(if (isWide) Alignment.TopEnd else Alignment.BottomCenter)
                                    .padding(
                                        top = if (isWide && state.editMode) 68.dp else 12.dp,
                                        start = 12.dp,
                                        end = 12.dp,
                                        bottom = 12.dp,
                                    ),
                            )
                        }

                        val toast = state.toast
                        if (toast != null) {
                            ToastView(
                                toast = toast,
                                canUndo = state.docState.canUndo,
                                canEdit = state.canEdit,
                                onUndo = viewModel::undo,
                                onDismiss = viewModel::dismissToast,
                                modifier = Modifier
                                    .align(Alignment.BottomCenter)
                                    .padding(bottom = 56.dp, start = 16.dp, end = 16.dp + sideEndPadding),
                            )
                        }
                    }

                    if (state.isFullScreen) {
                        val exitLabel = tr("Exit full screen")
                        Surface(
                            modifier = Modifier
                                .align(Alignment.TopEnd)
                                .windowInsetsPadding(
                                    WindowInsets.safeDrawing.only(WindowInsetsSides.Top + WindowInsetsSides.End),
                                )
                                .padding(12.dp),
                            shape = CircleShape,
                            color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.82f),
                            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f)),
                            shadowElevation = 4.dp,
                        ) {
                            NamedIconButton(
                                name = exitLabel,
                                onClick = viewModel::exitFullScreen,
                                modifier = Modifier.size(40.dp),
                            ) {
                                Icon(
                                    imageVector = NetloomIcons.ExitFullScreen,
                                    contentDescription = exitLabel,
                                    modifier = Modifier.size(20.dp),
                                )
                            }
                        }
                    }
                } else {
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .padding(innerPadding)
                            .consumeWindowInsets(innerPadding),
                    ) {
                        WelcomeScreen(
                            samples = viewModel.samples,
                            recents = state.locationsState.recents,
                            onOpenFiles = openFiles,
                            onOpenFolder = openFolder,
                            onNewProject = { viewModel.openPlacement(PlacementSheet.NEW_PROJECT) },
                            onNewPart = { viewModel.openPlacement(PlacementSheet.PART_KIND) },
                            onOpenLocations = { viewModel.openPlacement(PlacementSheet.LOCATIONS) },
                            onOpenCalculators = { viewModel.openPanel(ActivePanel.CALCULATORS) },
                            onOpenRecent = { viewModel.openRecent(it) },
                            onOpenSample = viewModel::openSample,
                            recoverable = state.recoverable,
                            onRecover = viewModel::recover,
                            onForgetRecovery = viewModel::forgetRecovery,
                        )
                    }
                }

                // Wide screens: 380 dp side sheet on the right over the board.
                if (isWide && hasSideContent) {
                    Row(
                        modifier = Modifier
                            .align(Alignment.CenterEnd)
                            .padding(innerPadding)
                            .consumeWindowInsets(innerPadding)
                            .fillMaxHeight()
                            .width(380.dp),
                    ) {
                        VerticalDivider()
                        Surface(
                            modifier = Modifier.fillMaxSize(),
                            color = MaterialTheme.colorScheme.surface,
                            shadowElevation = 8.dp,
                        ) {
                            val editSheet = state.activeEditSheet
                            val panel = state.activePanel
                            when {
                                state.pcbUpdateShown -> PcbUpdatePanel(
                                    state = state,
                                    onApply = viewModel::applyPcbUpdate,
                                    onStart = viewModel::startBoard,
                                    onClose = viewModel::closePcbUpdate,
                                    onChooseLibraryFolder = chooseLibraryFolder,
                                )
                                editSheet != null -> EditSheetContent(
                                    sheet = editSheet,
                                    state = state,
                                    viewModel = viewModel,
                                    modifier = Modifier.imePadding(),
                                )
                                panel != null -> PanelContent(
                                    panel = panel,
                                    state = state,
                                    viewModel = viewModel,
                                    isWide = true,
                                    onPickRules = pickRulesFile,
                                    modifier = Modifier.imePadding(),
                                )
                            }
                        }
                    }
                }

                if (state.isLoading) {
                    LoadingOverlay(
                        name = state.loadingName,
                        modifier = Modifier
                            .align(Alignment.Center)
                            .padding(innerPadding),
                    )
                }
            }
        }

        // Narrow screens: modal bottom sheet for panels and edit sheets.
        if (!isWide && hasSideContent) {
            val editSheet = state.activeEditSheet
            val panel = state.activePanel
            val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
            ModalBottomSheet(
                onDismissRequest = {
                    if (state.pcbUpdateShown) {
                        viewModel.closePcbUpdate()
                    } else if (editSheet != null) {
                        viewModel.closeEditSheet()
                    } else {
                        viewModel.closePanel()
                    }
                },
                sheetState = sheetState,
            ) {
                when {
                    state.pcbUpdateShown -> PcbUpdatePanel(
                        state = state,
                        onApply = viewModel::applyPcbUpdate,
                        onStart = viewModel::startBoard,
                        onClose = viewModel::closePcbUpdate,
                        onChooseLibraryFolder = chooseLibraryFolder,
                        // A fixed height: the sheet stays too low when its content grows while it opens.
                        // ModalBottomSheet already applies BottomSheetDefaults.windowInsets for the nav bar.
                        modifier = Modifier.height(sheetMaxHeight),
                    )
                    editSheet != null -> EditSheetContent(
                        sheet = editSheet,
                        state = state,
                        viewModel = viewModel,
                        modifier = Modifier
                            .heightIn(max = sheetMaxHeight)
                            .imePadding(),
                    )
                    panel != null -> PanelContent(
                        panel = panel,
                        state = state,
                        viewModel = viewModel,
                        isWide = false,
                        onPickRules = pickRulesFile,
                        modifier = Modifier
                            .then(
                                // Fixed height for panels whose content arrives asynchronously, so the sheet
                                // does not stay anchored too low and push content under the navigation bar.
                                if (panel == ActivePanel.DRC || panel == ActivePanel.ERC ||
                                    panel == ActivePanel.FAB || panel == ActivePanel.IMPEDANCE ||
                                    panel == ActivePanel.BOARD_SETUP || panel == ActivePanel.PDF ||
                                    panel == ActivePanel.STEP || panel == ActivePanel.PROJECT_FILE ||
                                    panel == ActivePanel.BOM || panel == ActivePanel.PAGE ||
                                    panel == ActivePanel.CALCULATORS
                                ) {
                                    Modifier.height(sheetMaxHeight)
                                } else {
                                    Modifier.heightIn(max = sheetMaxHeight)
                                },
                            )
                            .imePadding(),
                    )
                }
            }
        }
    }

    val error = state.errorMessage
    if (error == null && state.pendingAction == null) {
        PlacementDialog(
            state = state,
            viewModel = viewModel,
            isWide = LocalConfiguration.current.screenWidthDp >= 700,
            onChooseLibraryFolder = chooseLibraryFolder,
        )
        state.partEditor?.let { editor ->
            PartEditorDialog(
                model = editor,
                isWide = LocalConfiguration.current.screenWidthDp >= 700,
                canPlace = viewModel.canPlacePart,
                onPlace = viewModel::placePart,
                onClose = viewModel::closePartEditor,
                demo = state.partDemo,
            )
        }
        val pendingLabel = state.pendingSchematicLabel
        if (pendingLabel != null) {
            AddLabelDialog(
                pending = pendingLabel,
                initialKind = state.lastLabelKind,
                initialAngle = state.lastLabelAngle,
                canEdit = state.canEdit,
                onAdd = viewModel::confirmSchematicLabel,
                onDismiss = viewModel::dismissSchematicLabel,
            )
        }
        SchematicItemDialogs(state, viewModel)
        if (state.annotateSheetShown) {
            AnnotateDialog(
                initialOrder = state.lastAnnotateOrder,
                initialReset = state.lastAnnotateReset,
                canEdit = state.canEdit,
                onAnnotate = viewModel::annotateSchematic,
                onDismiss = viewModel::dismissAnnotateSheet,
            )
        }
    }
    if (error != null) {
        AlertDialog(
            onDismissRequest = viewModel::clearError,
            title = { Text(tr("The file could not be opened")) },
            text = { Text(error) },
            confirmButton = {
                TextButton(onClick = viewModel::clearError) {
                    Text(tr("OK"))
                }
            },
        )
    }

    if (state.pendingAction != null) {
        AlertDialog(
            onDismissRequest = viewModel::cancelPendingAction,
            title = { Text(tr("You have unsaved changes")) },
            text = { Text(tr("%@ has unsaved edits.", state.documentName)) },
            confirmButton = {
                Column(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalAlignment = Alignment.End,
                ) {
                    // without a file to write to, it asks for one first
                    TextButton(onClick = viewModel::saveAndContinue) {
                        Text(tr("Save"))
                    }
                    TextButton(
                        onClick = viewModel::discardAndContinue,
                        colors = ButtonDefaults.textButtonColors(contentColor = MaterialTheme.colorScheme.error),
                    ) {
                        Text(tr("Continue without saving"))
                    }
                    TextButton(onClick = viewModel::cancelPendingAction) {
                        Text(tr("Cancel"))
                    }
                }
            },
        )
    }

    val extChange = state.externalChange
    if (extChange != null) {
        AlertDialog(
            onDismissRequest = viewModel::dismissExternalChange,
            title = { Text(tr("Changed outside Netloom")) },
            text = {
                Text(
                    if (extChange.whileSaving) {
                        tr(
                            "%@ was changed in another app or on another device after you opened it. Saving here would replace that version.",
                            extChange.names,
                        )
                    } else {
                        tr(
                            "%@ was changed in another app or on another device, for example through Google Drive or OneDrive.",
                            extChange.names,
                        )
                    },
                )
            },
            confirmButton = {
                Column(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalAlignment = Alignment.End,
                ) {
                    if (extChange.whileSaving) {
                        TextButton(
                            onClick = viewModel::overwriteExternalChange,
                            colors = ButtonDefaults.textButtonColors(contentColor = MaterialTheme.colorScheme.error),
                        ) {
                            Text(tr("Replace the other version"))
                        }
                        TextButton(onClick = viewModel::saveAsInsteadOfOverwriting) {
                            Text(tr("Save as…"))
                        }
                        TextButton(onClick = viewModel::dismissExternalChange) {
                            Text(tr("Cancel"))
                        }
                    } else {
                        if (state.unsavedEdits) {
                            TextButton(
                                onClick = viewModel::reloadExternalChange,
                                colors = ButtonDefaults.textButtonColors(contentColor = MaterialTheme.colorScheme.error),
                            ) {
                                Text(tr("Reload and drop my edits"))
                            }
                        } else {
                            TextButton(onClick = viewModel::reloadExternalChange) {
                                Text(tr("Reload"))
                            }
                        }
                        TextButton(onClick = viewModel::dismissExternalChange) {
                            Text(tr("Keep my version"))
                        }
                    }
                }
            },
        )
    }
}

@Composable
private fun EditSheetContent(
    sheet: EditSheet,
    state: BoardUiState,
    viewModel: BoardViewModel,
    modifier: Modifier = Modifier,
) {
    when (sheet) {
        EditSheet.FIELDS -> FieldEditPanel(
            state = state,
            onApply = viewModel::setFields,
            onChooseFootprint = viewModel::chooseSymbolFootprint,
            onPickedFootprintUsed = viewModel::pickedFootprintUsed,
            onDismiss = viewModel::closeEditSheet,
            modifier = modifier,
        )
        EditSheet.TRACK_WIDTH -> TrackWidthPanel(
            state = state,
            onApply = viewModel::setTrackWidth,
            onDismiss = viewModel::closeEditSheet,
            modifier = modifier,
        )
        EditSheet.VIA -> ViaPanel(
            state = state,
            onApply = viewModel::setVia,
            onDismiss = viewModel::closeEditSheet,
            modifier = modifier,
        )
        EditSheet.ZONE_PROPERTIES -> {
            val mode = state.zoneSheetMode
            if (mode != null) {
                ZonePropertiesPanel(
                    state = state,
                    mode = mode,
                    onAdd = viewModel::addZone,
                    onSave = viewModel::setZoneProperties,
                    onDismiss = viewModel::closeEditSheet,
                    modifier = modifier,
                )
            }
        }
        EditSheet.TEXT_PROPERTIES -> {
            val mode = state.textSheetMode
            if (mode != null) {
                TextPropertiesPanel(
                    state = state,
                    mode = mode,
                    onAdd = viewModel::addText,
                    onSave = viewModel::setTextProperties,
                    onDismiss = viewModel::closeEditSheet,
                    modifier = modifier,
                )
            }
        }
        EditSheet.SHAPE_PROPERTIES -> {
            val sheetState = state.shapeSheetState
            if (sheetState != null) {
                ShapePropertiesPanel(
                    state = state,
                    sheet = sheetState,
                    onSave = viewModel::setShapeProperties,
                    onDismiss = viewModel::closeEditSheet,
                    modifier = modifier,
                )
            }
        }
    }
}

@Composable
private fun PanelContent(
    panel: ActivePanel,
    state: BoardUiState,
    viewModel: BoardViewModel,
    isWide: Boolean,
    onPickRules: (Boolean) -> Unit,
    modifier: Modifier = Modifier,
) {
    when (panel) {
        ActivePanel.LAYERS -> LayerPanel(
            state = state,
            onShowAllLayers = viewModel::showAllLayers,
            onShowCopperOnly = viewModel::showCopperOnly,
            onShowSide = viewModel::showSide,
            onSetFlipped = viewModel::setFlipped,
            onSetSlotVisible = viewModel::setSlotVisible,
            onSetCategoryShown = viewModel::setCategoryShown,
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.INFO -> {
            val board = state.board
            if (board != null) {
                BoardInfoPanel(
                    board = board,
                    onClose = viewModel::closePanel,
                    modifier = modifier,
                )
            }
        }

        ActivePanel.SEARCH -> SearchPanel(
            board = state.board,
            onSelectFootprint = viewModel::selectFootprint,
            onSelectSymbol = viewModel::selectSchematicSymbol,
            onSelectNet = viewModel::goToNet,
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.CALCULATORS -> CalculatorsPanel(
            start = state.partDemo,
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.HELP -> HelpPanel(
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.DRC -> DrcPanel(
            state = state,
            onRunAgain = viewModel::runDRC,
            onFocusEntry = { entry ->
                viewModel.focusDRC(entry)
                if (!isWide) {
                    viewModel.closePanel()
                }
            },
            onPickProjectRules = { onPickRules(false) },
            onPickCustomRules = { onPickRules(true) },
            onEditRules = { viewModel.openBoardSetup() },
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.ERC -> ErcPanel(
            state = state,
            onRunAgain = viewModel::runErc,
            onFocusEntry = { entry ->
                viewModel.focusErcEntry(entry)
                if (!isWide) {
                    viewModel.closePanel()
                }
            },
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.IMPEDANCE -> when (state.impedancePage) {
            ImpedancePage.CALCULATOR -> ImpedancePanel(
                board = state.board,
                onClose = viewModel::closePanel,
                initialLine = viewModel.impedanceLine,
                onOpenNetClasses = if (state.board?.kind == BoardKind.PCB) {
                    { viewModel.openImpedancePage(ImpedancePage.NET_CLASSES) }
                } else {
                    null
                },
                onEditStackup = if (state.canEditStackup) {
                    { viewModel.openImpedancePage(ImpedancePage.STACKUP_EDITOR) }
                } else {
                    null
                },
                modifier = modifier,
            )

            ImpedancePage.NET_CLASSES -> NetClassImpedancePanel(
                board = state.board,
                projectRulesName = state.projectRulesName,
                designRulesFileName = state.designRulesFileName,
                canSaveDesignRules = state.canSaveDesignRules,
                openRules = viewModel::openNetClassImpedance,
                onSaveDesignRules = viewModel::saveDesignRules,
                onExportDesignRules = viewModel::exportDesignRulesToUri,
                onBack = { viewModel.openImpedancePage(ImpedancePage.CALCULATOR) },
                onClose = viewModel::closePanel,
                initialTarget = viewModel.impedanceTarget,
                onConsumeInitialTarget = viewModel::consumeImpedanceTarget,
                modifier = modifier,
            )

            ImpedancePage.STACKUP_EDITOR -> StackupEditorPanel(
                board = state.board,
                canEditStackup = state.canEditStackup,
                onApply = { changes, finish -> viewModel.setStackup(changes, finish) },
                onBack = { viewModel.openImpedancePage(ImpedancePage.CALCULATOR) },
                modifier = modifier,
            )
        }
        ActivePanel.LENGTH_LIMITS -> LengthRulesPanel(
            board = state.board,
            projectRulesName = state.projectRulesName,
            designRulesFileName = state.designRulesFileName,
            canSaveDesignRules = state.canSaveDesignRules,
            openRules = viewModel::openNetClassImpedance,
            onSaveDesignRules = viewModel::saveDesignRules,
            onExportDesignRules = viewModel::exportDesignRulesToUri,
            onClose = viewModel::closePanel,
            modifier = modifier,
        )
        ActivePanel.FAB -> FabPanel(
            state = state,
            onSelectPreset = viewModel::setFabPreset,
            onSetUseAuxOrigin = viewModel::setFabUseAuxOrigin,
            onRunDRC = viewModel::runDRC,
            onFillZones = viewModel::fillZones,
            onCancelZoneFill = viewModel::cancelZoneFill,
            onExportZip = viewModel::exportFabrication,
            onShareZip = viewModel::shareFabrication,
            onViewGerber = viewModel::viewGeneratedGerber,
            onExportFile = viewModel::exportFabFile,
            onShareFile = viewModel::shareFabFile,
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.BOM -> BomPanel(
            state = state,
            onShowPart = { part ->
                viewModel.showBomPart(part)
                if (!isWide) {
                    viewModel.closePanel()
                }
            },
            onSave = viewModel::exportBom,
            onShare = viewModel::shareBom,
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.PAGE -> PageSettingsPanel(
            state = state,
            sheetCount = viewModel.pageSheetCount(),
            onApply = viewModel::setPage,
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.PDF -> PdfPanel(
            state = state,
            attachProject = viewModel::attachProject,
            startKind = state.pdfStartKind,
            onSave = viewModel::exportPdf,
            onShare = viewModel::sharePdf,
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.STEP -> StepPanel(
            state = state,
            buildScene = viewModel::buildScene,
            onSave = viewModel::exportStep,
            onShare = viewModel::shareStep,
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.PROJECT_FILE -> ProjectFilePanel(
            viewModel = viewModel,
            documentName = state.documentName,
            onClose = viewModel::closePanel,
            modifier = modifier,
        )

        ActivePanel.BOARD_SETUP -> BoardSetupPanel(
            board = state.board,
            page = state.boardSetupPage,
            projectRulesFileName = state.projectRulesFileName,
            canSaveProjectRules = state.canSaveDesignRules,
            seedPower = state.boardSetupSeedPower,
            openRules = viewModel::openProjectRulesEditor,
            onSelectPage = viewModel::setBoardSetupPage,
            onSaveProjectRules = viewModel::saveProjectRules,
            onExportProjectRules = viewModel::exportProjectRulesToUri,
            onShowError = { msg -> viewModel.showToast(msg, isError = true) },
            onClose = viewModel::closePanel,
            modifier = modifier,
        )
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun NetloomTopBar(
    title: String,
    state: BoardUiState,
    samples: List<SampleBoard>,
    isWide: Boolean,
    isMedium: Boolean,
    onOpenFiles: () -> Unit,
    onOpenFolder: () -> Unit,
    onOpenLocations: () -> Unit,
    onOpenSample: (SampleBoard) -> Unit,
    onSwitchView: () -> Unit,
    onToggleEdit: () -> Unit,
    onToggleFullScreen: () -> Unit,
    onToggleMeasure: () -> Unit,
    onToggleFlip: () -> Unit,
    onToggle3D: () -> Unit,
    onFit: () -> Unit,
    onOpenPanel: (ActivePanel) -> Unit,
    onUpdatePcb: () -> Unit,
    onNewProject: () -> Unit,
    onNewPart: () -> Unit,
    onAntenna: () -> Unit,
    onPicture: () -> Unit,
    onVoltageDrop: () -> Unit,
    onHome: () -> Unit,
) {
    var showOpenMenu by remember { mutableStateOf(false) }
    var showSamplesMenu by remember { mutableStateOf(false) }
    var showOverflowMenu by remember { mutableStateOf(false) }
    val overflowScroll = rememberScrollState()

    // opens at its top, not where it was left scrolled to
    LaunchedEffect(showOverflowMenu) {
        if (showOverflowMenu) overflowScroll.scrollTo(0)
    }

    val hasBoard = state.board != null
    val hasBothViews = state.project?.hasBoard == true && state.project.hasSchematic
    val canShowEdit = hasBoard && (state.canEditSchematic || (!state.isViewOnly && state.hasDocument))
    val canShowPcbTools = hasBoard && !state.isViewOnly
    val barContainerColor = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.82f)

    TopAppBar(
        windowInsets = TopAppBarDefaults.windowInsets.union(
            WindowInsets.displayCutout.only(WindowInsetsSides.Horizontal + WindowInsetsSides.Top),
        ),
        colors = TopAppBarDefaults.topAppBarColors(
            containerColor = barContainerColor,
            scrolledContainerColor = barContainerColor,
        ),
        title = {
            Text(
                text = title,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        },
        navigationIcon = {
            if (hasBoard) {
                val homeLabel = tr("Start screen")
                NamedIconButton(name = homeLabel, onClick = onHome) {
                    Icon(
                        imageVector = NetloomIcons.ChevronLeft,
                        contentDescription = homeLabel,
                    )
                }
            }
        },
        actions = {
            if (isWide || !hasBoard) {
                // Open menu (files or project folder)
                Box {
                    val openLabel = tr("Open")
                    NamedIconButton(name = openLabel, onClick = { showOpenMenu = true }) {
                        Icon(
                            imageVector = NetloomIcons.Folder,
                            contentDescription = openLabel,
                        )
                    }
                    DropdownMenu(
                        expanded = showOpenMenu,
                        onDismissRequest = { showOpenMenu = false },
                    ) {
                        DropdownMenuItem(
                            text = { Text(tr("Open files")) },
                            leadingIcon = {
                                Icon(NetloomIcons.Folder, contentDescription = null, modifier = Modifier.size(20.dp))
                            },
                            onClick = {
                                showOpenMenu = false
                                onOpenFiles()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(tr("Open the project folder")) },
                            leadingIcon = {
                                Icon(NetloomIcons.FolderOpen, contentDescription = null, modifier = Modifier.size(20.dp))
                            },
                            onClick = {
                                showOpenMenu = false
                                onOpenFolder()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(tr("Projects and locations")) },
                            leadingIcon = {
                                Icon(NetloomIcons.Locations, contentDescription = null, modifier = Modifier.size(20.dp))
                            },
                            onClick = {
                                showOpenMenu = false
                                onOpenLocations()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(tr("New project")) },
                            leadingIcon = {
                                Icon(NetloomIcons.NewBoard, contentDescription = null, modifier = Modifier.size(20.dp))
                            },
                            onClick = {
                                showOpenMenu = false
                                onNewProject()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(tr("New part")) },
                            leadingIcon = {
                                Icon(NetloomIcons.Cpu, contentDescription = null, modifier = Modifier.size(20.dp))
                            },
                            onClick = {
                                showOpenMenu = false
                                onNewPart()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(tr("Impedance")) },
                            leadingIcon = {
                                Icon(NetloomIcons.Impedance, contentDescription = null, modifier = Modifier.size(20.dp))
                            },
                            onClick = {
                                showOpenMenu = false
                                onOpenPanel(ActivePanel.IMPEDANCE)
                            },
                        )
                        if (state.board?.isSchematic == false) {
                            DropdownMenuItem(
                                text = { Text(tr("Length limits")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Meander, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOpenMenu = false
                                    onOpenPanel(ActivePanel.LENGTH_LIMITS)
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(tr("Voltage drop")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Bolt, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOpenMenu = false
                                    onVoltageDrop()
                                },
                            )
                        }
                        DropdownMenuItem(
                            text = { Text(tr("Antenna")) },
                            leadingIcon = {
                                Icon(NetloomIcons.Antenna, contentDescription = null, modifier = Modifier.size(20.dp))
                            },
                            onClick = {
                                showOpenMenu = false
                                onAntenna()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(tr("Picture")) },
                            leadingIcon = {
                                Icon(NetloomIcons.Picture, contentDescription = null, modifier = Modifier.size(20.dp))
                            },
                            onClick = {
                                showOpenMenu = false
                                onPicture()
                            },
                        )
                    }
                }

                // Samples menu; with a board open they are one step away on the start screen
                if (!hasBoard) Box {
                    val samplesLabel = tr("Samples")
                    NamedIconButton(name = samplesLabel, onClick = { showSamplesMenu = true }) {
                        Icon(
                            imageVector = NetloomIcons.Samples,
                            contentDescription = samplesLabel,
                        )
                    }
                    DropdownMenu(
                        expanded = showSamplesMenu,
                        onDismissRequest = { showSamplesMenu = false },
                    ) {
                        for (sample in samples) {
                            DropdownMenuItem(
                                text = { Text(sampleTitle(sample)) },
                                onClick = {
                                    showSamplesMenu = false
                                    onOpenSample(sample)
                                },
                            )
                        }
                    }
                }
            }

            if (hasBoard) {
                if (isWide) {
                    if (hasBothViews) {
                        val switchViewLabel = if (state.isSchematicView) tr("Board") else tr("Schematic")
                        NamedIconButton(
                            name = switchViewLabel,
                            onClick = onSwitchView,
                            enabled = state.canSwitchView,
                        ) {
                            Icon(
                                imageVector = if (state.isSchematicView) NetloomIcons.Cpu else NetloomIcons.Schematic,
                                contentDescription = switchViewLabel,
                            )
                        }
                    }

                    if (canShowEdit) {
                        val editLabel = if (state.editMode) tr("Finish editing") else tr("Edit")
                        NamedIconButton(name = editLabel, onClick = onToggleEdit) {
                            Icon(
                                imageVector = NetloomIcons.Edit,
                                contentDescription = editLabel,
                                tint = if (state.editMode) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    if (state.canUpdatePcb) {
                        val updatePcbLabel = tr("Update PCB from schematic")
                        NamedIconButton(
                            name = updatePcbLabel,
                            onClick = onUpdatePcb,
                            enabled = state.isSchematicView || state.canEdit,
                        ) {
                            Icon(
                                imageVector = NetloomIcons.UpdatePcb,
                                contentDescription = updatePcbLabel,
                                tint = if (state.pcbUpdateShown) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    if (canShowPcbTools) {
                        val drcLabel = tr("Design check")
                        NamedIconButton(name = drcLabel, onClick = { onOpenPanel(ActivePanel.DRC) }) {
                            Icon(
                                imageVector = if (!state.hasDrcMarkers) {
                                    NetloomIcons.ShieldCheck
                                } else {
                                    NetloomIcons.ShieldAlert
                                },
                                contentDescription = drcLabel,
                                tint = if (state.activePanel == ActivePanel.DRC) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }

                        val fabLabel = tr("Fabrication files")
                        NamedIconButton(name = fabLabel, onClick = { onOpenPanel(ActivePanel.FAB) }) {
                            Icon(
                                imageVector = NetloomIcons.ShippingBox,
                                contentDescription = fabLabel,
                                tint = if (state.activePanel == ActivePanel.FAB) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    if (state.isSchematicView) {
                        val ercLabel = tr("Electrical Rules Check")
                        NamedIconButton(name = ercLabel, onClick = { onOpenPanel(ActivePanel.ERC) }) {
                            Icon(
                                imageVector = if (!state.hasErcMarkers) {
                                    NetloomIcons.ShieldCheck
                                } else {
                                    NetloomIcons.ShieldAlert
                                },
                                contentDescription = ercLabel,
                                tint = if (state.activePanel == ActivePanel.ERC) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    if (state.isSchematicView) {
                        val bomLabel = tr("Bill of materials")
                        NamedIconButton(name = bomLabel, onClick = { onOpenPanel(ActivePanel.BOM) }) {
                            Icon(
                                imageVector = NetloomIcons.RuleList,
                                contentDescription = bomLabel,
                                tint = if (state.activePanel == ActivePanel.BOM) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    if (!state.isSchematicView) {
                        val impedanceLabel = tr("Impedance")
                        NamedIconButton(name = impedanceLabel, onClick = { onOpenPanel(ActivePanel.IMPEDANCE) }) {
                            Icon(
                                imageVector = NetloomIcons.Impedance,
                                contentDescription = impedanceLabel,
                                tint = if (state.activePanel == ActivePanel.IMPEDANCE) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    val calculatorsLabel = tr("Calculators")
                    NamedIconButton(name = calculatorsLabel, onClick = { onOpenPanel(ActivePanel.CALCULATORS) }) {
                        Icon(
                            imageVector = NetloomIcons.Calculator,
                            contentDescription = calculatorsLabel,
                            tint = if (state.activePanel == ActivePanel.CALCULATORS) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.onSurface
                            },
                        )
                    }

                    if (state.canSetPage) {
                        val pageLabel = tr("Page settings")
                        NamedIconButton(name = pageLabel, onClick = { onOpenPanel(ActivePanel.PAGE) }) {
                            Icon(
                                imageVector = NetloomIcons.Page,
                                contentDescription = pageLabel,
                                tint = if (state.activePanel == ActivePanel.PAGE) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    if (state.canMakePdf) {
                        val pdfLabel = tr("PDF output")
                        NamedIconButton(name = pdfLabel, onClick = { onOpenPanel(ActivePanel.PDF) }) {
                            Icon(
                                imageVector = NetloomIcons.Document,
                                contentDescription = pdfLabel,
                                tint = if (state.activePanel == ActivePanel.PDF) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    if (state.canMakeProjectFile) {
                        val fileLabel = tr("Project in one file")
                        NamedIconButton(name = fileLabel, onClick = { onOpenPanel(ActivePanel.PROJECT_FILE) }) {
                            Icon(
                                imageVector = NetloomIcons.ProjectFile,
                                contentDescription = fileLabel,
                                tint = if (state.activePanel == ActivePanel.PROJECT_FILE) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    if (state.canMakeStep) {
                        val stepLabel = tr("3D model (STEP)")
                        NamedIconButton(name = stepLabel, onClick = { onOpenPanel(ActivePanel.STEP) }) {
                            Icon(
                                imageVector = NetloomIcons.Mechanical,
                                contentDescription = stepLabel,
                                tint = if (state.activePanel == ActivePanel.STEP) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    if (state.canOpenBoardSetup) {
                        val boardSetupLabel = tr("Board setup")
                        NamedIconButton(name = boardSetupLabel, onClick = { onOpenPanel(ActivePanel.BOARD_SETUP) }) {
                            Icon(
                                imageVector = NetloomIcons.RuleList,
                                contentDescription = boardSetupLabel,
                                tint = if (state.activePanel == ActivePanel.BOARD_SETUP) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    val fullScreenLabel = tr("Full screen")
                    NamedIconButton(name = fullScreenLabel, onClick = onToggleFullScreen) {
                        Icon(
                            imageVector = NetloomIcons.FullScreen,
                            contentDescription = fullScreenLabel,
                        )
                    }

                    val searchLabel = tr("Search")
                    NamedIconButton(name = searchLabel, onClick = { onOpenPanel(ActivePanel.SEARCH) }) {
                        Icon(
                            imageVector = NetloomIcons.Search,
                            contentDescription = searchLabel,
                            tint = if (state.activePanel == ActivePanel.SEARCH) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.onSurface
                            },
                        )
                    }

                    val measureLabel = tr("Measure")
                    NamedIconButton(name = measureLabel, onClick = onToggleMeasure) {
                        Icon(
                            imageVector = NetloomIcons.Ruler,
                            contentDescription = measureLabel,
                            tint = if (state.measureMode) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.onSurface
                            },
                        )
                    }

                    if (state.canShow3D) {
                        val view3DLabel = tr("3D view")
                        NamedIconButton(name = view3DLabel, onClick = onToggle3D) {
                            Icon(
                                imageVector = NetloomIcons.Cube,
                                contentDescription = view3DLabel,
                                tint = if (state.show3D) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    if (!state.isSchematicView) {
                        val flipLabel = if (state.flipped) tr("View from top") else tr("View from bottom")
                        NamedIconButton(name = flipLabel, onClick = onToggleFlip) {
                            Icon(
                                imageVector = if (state.flipped) NetloomIcons.FlipTop else NetloomIcons.FlipBottom,
                                contentDescription = flipLabel,
                            )
                        }
                    }

                    val fitLabel = tr("Fit")
                    NamedIconButton(name = fitLabel, onClick = onFit) {
                        Icon(
                            imageVector = NetloomIcons.Fit,
                            contentDescription = fitLabel,
                        )
                    }

                    val layersLabel = tr("Layers")
                    NamedIconButton(name = layersLabel, onClick = { onOpenPanel(ActivePanel.LAYERS) }) {
                        Icon(
                            imageVector = NetloomIcons.Layers,
                            contentDescription = layersLabel,
                            tint = if (state.activePanel == ActivePanel.LAYERS) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.onSurface
                            },
                        )
                    }

                    val infoLabel = tr("Info")
                    NamedIconButton(name = infoLabel, onClick = { onOpenPanel(ActivePanel.INFO) }) {
                        Icon(
                            imageVector = NetloomIcons.Info,
                            contentDescription = infoLabel,
                            tint = if (state.activePanel == ActivePanel.INFO) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.onSurface
                            },
                        )
                    }
                } else {
                    // Narrow screens: most-used actions inline, the rest in an overflow menu.
                    if (canShowEdit) {
                        val editLabel = if (state.editMode) tr("Finish editing") else tr("Edit")
                        NamedIconButton(name = editLabel, onClick = onToggleEdit) {
                            Icon(
                                imageVector = NetloomIcons.Edit,
                                contentDescription = editLabel,
                                tint = if (state.editMode) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                    }

                    if (isMedium) {
                        if (hasBothViews) {
                            val switchViewLabel = if (state.isSchematicView) tr("Board") else tr("Schematic")
                            NamedIconButton(
                                name = switchViewLabel,
                                onClick = onSwitchView,
                                enabled = state.canSwitchView,
                            ) {
                                Icon(
                                    imageVector = if (state.isSchematicView) NetloomIcons.Cpu else NetloomIcons.Schematic,
                                    contentDescription = switchViewLabel,
                                )
                            }
                        }
                        if (state.canShow3D) {
                            val view3DLabel = tr("3D view")
                            NamedIconButton(name = view3DLabel, onClick = onToggle3D) {
                                Icon(
                                    imageVector = NetloomIcons.Cube,
                                    contentDescription = view3DLabel,
                                    tint = if (state.show3D) {
                                        MaterialTheme.colorScheme.primary
                                    } else {
                                        MaterialTheme.colorScheme.onSurface
                                    },
                                )
                            }
                        }
                        val measureLabel = tr("Measure")
                        NamedIconButton(name = measureLabel, onClick = onToggleMeasure) {
                            Icon(
                                imageVector = NetloomIcons.Ruler,
                                contentDescription = measureLabel,
                                tint = if (state.measureMode) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurface
                                },
                            )
                        }
                        val fitLabel = tr("Fit")
                        NamedIconButton(name = fitLabel, onClick = onFit) {
                            Icon(imageVector = NetloomIcons.Fit, contentDescription = fitLabel)
                        }
                    }

                    val layersLabel = tr("Layers")
                    NamedIconButton(name = layersLabel, onClick = { onOpenPanel(ActivePanel.LAYERS) }) {
                        Icon(
                            imageVector = NetloomIcons.Layers,
                            contentDescription = layersLabel,
                            tint = if (state.activePanel == ActivePanel.LAYERS) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.onSurface
                            },
                        )
                    }

                    val searchLabel = tr("Search")
                    NamedIconButton(name = searchLabel, onClick = { onOpenPanel(ActivePanel.SEARCH) }) {
                        Icon(
                            imageVector = NetloomIcons.Search,
                            contentDescription = searchLabel,
                        )
                    }

                    Box {
                        val moreLabel = tr("More")
                        NamedIconButton(name = moreLabel, onClick = { showOverflowMenu = true }) {
                            Icon(
                                imageVector = NetloomIcons.More,
                                contentDescription = moreLabel,
                            )
                        }
                        DropdownMenu(
                            expanded = showOverflowMenu,
                            onDismissRequest = { showOverflowMenu = false },
                            scrollState = overflowScroll,
                        ) {
                            DropdownMenuItem(
                                text = { Text(tr("Full screen")) },
                                leadingIcon = {
                                    Icon(
                                        NetloomIcons.FullScreen,
                                        contentDescription = null,
                                        modifier = Modifier.size(20.dp),
                                    )
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onToggleFullScreen()
                                },
                            )
                            if (state.canShow3D) {
                                DropdownMenuItem(
                                    text = { Text(if (state.show3D) tr("Close the 3D view") else tr("3D view")) },
                                    leadingIcon = {
                                        Icon(NetloomIcons.Cube, contentDescription = null, modifier = Modifier.size(20.dp))
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onToggle3D()
                                    },
                                )
                            }

                            if (state.canUpdatePcb) {
                                DropdownMenuItem(
                                    text = { Text(tr("Update PCB from schematic")) },
                                    leadingIcon = {
                                        Icon(
                                            NetloomIcons.UpdatePcb,
                                            contentDescription = null,
                                            modifier = Modifier.size(20.dp),
                                        )
                                    },
                                    enabled = state.isSchematicView || state.canEdit,
                                    onClick = {
                                        showOverflowMenu = false
                                        onUpdatePcb()
                                    },
                                )
                            }

                            if (canShowPcbTools) {
                                DropdownMenuItem(
                                    text = { Text(tr("Design check")) },
                                    leadingIcon = {
                                        Icon(
                                            if (!state.hasDrcMarkers) {
                                                NetloomIcons.ShieldCheck
                                            } else {
                                                NetloomIcons.ShieldAlert
                                            },
                                            contentDescription = null,
                                            modifier = Modifier.size(20.dp),
                                        )
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onOpenPanel(ActivePanel.DRC)
                                    },
                                )

                                DropdownMenuItem(
                                    text = { Text(tr("Fabrication files")) },
                                    leadingIcon = {
                                        Icon(
                                            NetloomIcons.ShippingBox,
                                            contentDescription = null,
                                            modifier = Modifier.size(20.dp),
                                        )
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onOpenPanel(ActivePanel.FAB)
                                    },
                                )
                            }

                            if (state.isSchematicView) {
                                DropdownMenuItem(
                                    text = { Text(tr("Electrical Rules Check")) },
                                    leadingIcon = {
                                        Icon(
                                            if (!state.hasErcMarkers) {
                                                NetloomIcons.ShieldCheck
                                            } else {
                                                NetloomIcons.ShieldAlert
                                            },
                                            contentDescription = null,
                                            modifier = Modifier.size(20.dp),
                                        )
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onOpenPanel(ActivePanel.ERC)
                                    },
                                )
                                DropdownMenuItem(
                                    text = { Text(tr("Bill of materials")) },
                                    leadingIcon = {
                                        Icon(NetloomIcons.RuleList, contentDescription = null, modifier = Modifier.size(20.dp))
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onOpenPanel(ActivePanel.BOM)
                                    },
                                )
                            }

                            DropdownMenuItem(
                                text = { Text(tr("Measure")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Ruler, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onToggleMeasure()
                                },
                            )

                            if (hasBothViews) {
                                DropdownMenuItem(
                                    text = { Text(if (state.isSchematicView) tr("Board") else tr("Schematic")) },
                                    leadingIcon = {
                                        Icon(
                                            if (state.isSchematicView) NetloomIcons.Cpu else NetloomIcons.Schematic,
                                            contentDescription = null,
                                            modifier = Modifier.size(20.dp),
                                        )
                                    },
                                    enabled = state.canSwitchView,
                                    onClick = {
                                        showOverflowMenu = false
                                        onSwitchView()
                                    },
                                )
                            }

                            if (!state.isSchematicView) {
                                DropdownMenuItem(
                                    text = {
                                        Text(if (state.flipped) tr("View from top") else tr("View from bottom"))
                                    },
                                    leadingIcon = {
                                        Icon(
                                            if (state.flipped) NetloomIcons.FlipTop else NetloomIcons.FlipBottom,
                                            contentDescription = null,
                                            modifier = Modifier.size(20.dp),
                                        )
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onToggleFlip()
                                    },
                                )
                            }

                            DropdownMenuItem(
                                text = { Text(tr("Fit")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Fit, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onFit()
                                },
                            )

                            DropdownMenuItem(
                                text = { Text(tr("Info")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Info, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onOpenPanel(ActivePanel.INFO)
                                },
                            )

                            HorizontalDivider()

                            DropdownMenuItem(
                                text = { Text(tr("Open files")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Folder, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onOpenFiles()
                                },
                            )

                            DropdownMenuItem(
                                text = { Text(tr("Open the project folder")) },
                                leadingIcon = {
                                    Icon(
                                        NetloomIcons.FolderOpen,
                                        contentDescription = null,
                                        modifier = Modifier.size(20.dp),
                                    )
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onOpenFolder()
                                },
                            )

                            DropdownMenuItem(
                                text = { Text(tr("Projects and locations")) },
                                leadingIcon = {
                                    Icon(
                                        NetloomIcons.Locations,
                                        contentDescription = null,
                                        modifier = Modifier.size(20.dp),
                                    )
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onOpenLocations()
                                },
                            )

                            DropdownMenuItem(
                                text = { Text(tr("New project")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.NewBoard, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onNewProject()
                                },
                            )

                            DropdownMenuItem(
                                text = { Text(tr("New part")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Cpu, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onNewPart()
                                },
                            )

                            DropdownMenuItem(
                                text = { Text(tr("Impedance")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Impedance, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onOpenPanel(ActivePanel.IMPEDANCE)
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(tr("Voltage drop")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Bolt, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onVoltageDrop()
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(tr("Antenna")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Antenna, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onAntenna()
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(tr("Picture")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Picture, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onPicture()
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(tr("Calculators")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Calculator, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onOpenPanel(ActivePanel.CALCULATORS)
                                },
                            )

                            if (state.canSetPage) {
                                DropdownMenuItem(
                                    text = { Text(tr("Page settings")) },
                                    leadingIcon = {
                                        Icon(NetloomIcons.Page, contentDescription = null, modifier = Modifier.size(20.dp))
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onOpenPanel(ActivePanel.PAGE)
                                    },
                                )
                            }

                            if (state.canMakePdf) {
                                DropdownMenuItem(
                                    text = { Text(tr("PDF output")) },
                                    leadingIcon = {
                                        Icon(NetloomIcons.Document, contentDescription = null, modifier = Modifier.size(20.dp))
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onOpenPanel(ActivePanel.PDF)
                                    },
                                )
                            }

                            if (state.canMakeProjectFile) {
                                DropdownMenuItem(
                                    text = { Text(tr("Project in one file")) },
                                    leadingIcon = {
                                        Icon(NetloomIcons.ProjectFile, contentDescription = null, modifier = Modifier.size(20.dp))
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onOpenPanel(ActivePanel.PROJECT_FILE)
                                    },
                                )
                            }

                            if (state.canMakeStep) {
                                DropdownMenuItem(
                                    text = { Text(tr("3D model (STEP)")) },
                                    leadingIcon = {
                                        Icon(NetloomIcons.Mechanical, contentDescription = null, modifier = Modifier.size(20.dp))
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onOpenPanel(ActivePanel.STEP)
                                    },
                                )
                            }

                            if (state.canOpenBoardSetup) {
                                DropdownMenuItem(
                                    text = { Text(tr("Board setup")) },
                                    leadingIcon = {
                                        Icon(NetloomIcons.RuleList, contentDescription = null, modifier = Modifier.size(20.dp))
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onOpenPanel(ActivePanel.BOARD_SETUP)
                                    },
                                )
                            }

                            HorizontalDivider()

                            for (sample in samples) {
                                DropdownMenuItem(
                                    text = { Text(sampleTitle(sample)) },
                                    leadingIcon = {
                                        Icon(
                                            NetloomIcons.Samples,
                                            contentDescription = null,
                                            modifier = Modifier.size(20.dp),
                                        )
                                    },
                                    onClick = {
                                        showOverflowMenu = false
                                        onOpenSample(sample)
                                    },
                                )
                            }

                            HorizontalDivider()

                            DropdownMenuItem(
                                text = { Text(tr("Help")) },
                                leadingIcon = {
                                    Icon(NetloomIcons.Help, contentDescription = null, modifier = Modifier.size(20.dp))
                                },
                                onClick = {
                                    showOverflowMenu = false
                                    onOpenPanel(ActivePanel.HELP)
                                },
                            )
                        }
                    }
                }
            }

            if (isWide || !hasBoard) {
                val helpLabel = tr("Help")
                NamedIconButton(name = helpLabel, onClick = { onOpenPanel(ActivePanel.HELP) }) {
                    Icon(
                        imageVector = NetloomIcons.Help,
                        contentDescription = helpLabel,
                        tint = if (state.activePanel == ActivePanel.HELP) {
                            MaterialTheme.colorScheme.primary
                        } else {
                            MaterialTheme.colorScheme.onSurface
                        },
                    )
                }
            }
        },
    )
}

/**
 * Compact sheet navigation bar shown below the toolbar for multi-sheet schematics,
 * matching `sheetMenu` in `App/ContentView.swift`.
 */
@Composable
private fun SchematicSheetBar(
    board: LoadedBoard,
    onOpenSheet: (Int) -> Unit,
) {
    val rootSheetLabel = tr("Root sheet")
    val current = board.currentSheet
    var showSheetMenu by remember { mutableStateOf(false) }

    Surface(
        color = MaterialTheme.colorScheme.surfaceContainerLow.copy(alpha = 0.82f),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Column {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .windowInsetsPadding(WindowInsets.displayCutout.only(WindowInsetsSides.Horizontal))
                    .padding(horizontal = 8.dp, vertical = 2.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(4.dp),
            ) {
                if (current != null && current.parent >= 0) {
                    TextButton(onClick = { onOpenSheet(current.parent) }) {
                        Icon(
                            imageVector = NetloomIcons.ParentSheet,
                            contentDescription = null,
                            modifier = Modifier.size(18.dp),
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        Text(
                            text = tr("Parent sheet"),
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }

                Box(modifier = Modifier.weight(1f, fill = false)) {
                    TextButton(onClick = { showSheetMenu = true }) {
                        Icon(
                            imageVector = NetloomIcons.Sheets,
                            contentDescription = null,
                            modifier = Modifier.size(18.dp),
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        val currentLabel = current?.let { s ->
                            val t = s.displayTitle(rootSheetLabel)
                            if (s.page.isEmpty()) t else "$t (${s.page})"
                        } ?: tr("Sheets")
                        Text(
                            text = currentLabel,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }

                    DropdownMenu(
                        expanded = showSheetMenu,
                        onDismissRequest = { showSheetMenu = false },
                    ) {
                        for (sheet in board.sheets) {
                            val indent = "    ".repeat(sheet.depth.coerceAtLeast(0))
                            val page = if (sheet.page.isEmpty()) "" else "  (${sheet.page})"
                            val label = indent + sheet.displayTitle(rootSheetLabel) + page
                            DropdownMenuItem(
                                text = { Text(label) },
                                trailingIcon = if (sheet.id == board.sheetIndex) {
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
                                    showSheetMenu = false
                                    onOpenSheet(sheet.id)
                                },
                            )
                        }
                    }
                }
            }
            HorizontalDivider()
        }
    }
}

@Composable
private fun StatusBar(
    state: BoardUiState,
    modifier: Modifier = Modifier,
) {
    val board = state.board
    val gridOffLabel = tr("Grid off")
    val missingSheets = board != null && board.isSchematic && board.missingSheetFiles.isNotEmpty() &&
        state.cursorText == null

    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(24.dp),
        color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.88f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f)),
        shadowElevation = 2.dp,
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            when {
                state.drawTool -> {
                    Icon(
                        imageVector = NetloomIcons.DrawTrack,
                        contentDescription = null,
                        modifier = Modifier.size(16.dp),
                    )
                    Text(
                        text = if (state.fingerDrawing) {
                            tr("Draw from a pad, via or track end · Two fingers move the board")
                        } else {
                            tr("Draw with a stylus from a pad, via or track end · Fingers move the board")
                        },
                        style = MaterialTheme.typography.bodySmall,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                }

                state.schematicWireTool -> {
                    Icon(
                        imageVector = if (state.schematicDrawsBus) NetloomIcons.Bus else NetloomIcons.DrawTrack,
                        contentDescription = null,
                        modifier = Modifier.size(16.dp),
                    )
                    Text(
                        text = if (state.schematicDrawsBus) tr("Draw bus") else tr("Draw wire"),
                        style = MaterialTheme.typography.bodySmall,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                }

                state.schematicPlaceTool != null -> {
                    val tool = state.schematicPlaceTool
                    Icon(
                        imageVector = when (tool) {
                            SchematicPlaceTool.LABEL -> NetloomIcons.LabelTag
                            SchematicPlaceTool.NO_CONNECT -> NetloomIcons.NoConnect
                            SchematicPlaceTool.JUNCTION -> NetloomIcons.Junction
                            SchematicPlaceTool.SHEET -> NetloomIcons.Sheets
                        },
                        contentDescription = null,
                        modifier = Modifier.size(16.dp),
                    )
                    Text(
                        text = when (tool) {
                            SchematicPlaceTool.LABEL -> tr("Add label")
                            SchematicPlaceTool.NO_CONNECT -> tr("Add no-connect flag")
                            SchematicPlaceTool.JUNCTION -> tr("Add junction")
                            SchematicPlaceTool.SHEET -> tr("Add sheet")
                        },
                        style = MaterialTheme.typography.bodySmall,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                }

                state.editMode && state.isSchematicView -> {
                    Icon(
                        imageVector = NetloomIcons.GestureDrag,
                        contentDescription = null,
                        modifier = Modifier.size(16.dp),
                    )
                    Text(
                        text = if (state.schematicEditItem != null) {
                            tr("Drag it to move it on the 1.27 mm grid; connected wires follow")
                        } else {
                            tr("Editing: select a symbol, label or wire")
                        },
                        style = MaterialTheme.typography.bodySmall,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                }

                state.editMode && state.shapeDrawTool != null -> {
                    Icon(
                        imageVector = NetloomIcons.Graphic,
                        contentDescription = null,
                        modifier = Modifier.size(16.dp),
                    )
                    Text(
                        text = tr("Tap to set the points of the shape"),
                        style = MaterialTheme.typography.bodySmall,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                }

                state.editMode && state.editFootprint != null -> {
                    Icon(
                        imageVector = NetloomIcons.GestureDrag,
                        contentDescription = null,
                        modifier = Modifier.size(16.dp),
                    )
                    Text(
                        text = tr("Drag the footprint to move it · %@", gridTitle(state.gridStep, gridOffLabel)),
                        style = MaterialTheme.typography.bodySmall,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                }

                state.editMode -> {
                    Icon(
                        imageVector = NetloomIcons.Edit,
                        contentDescription = null,
                        modifier = Modifier.size(16.dp),
                    )
                    Text(
                        text = tr("Editing: select a footprint, track, via, zone or text"),
                        style = MaterialTheme.typography.bodySmall,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                }

                missingSheets -> {
                    Icon(
                        imageVector = NetloomIcons.Warning,
                        contentDescription = null,
                        tint = NetloomWarningOrange,
                        modifier = Modifier.size(16.dp),
                    )
                    Text(
                        text = tr("Some sub-sheet files are missing: open the project folder to see every sheet"),
                        style = MaterialTheme.typography.bodySmall,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                }

                state.cursorText != null -> {
                    Icon(
                        imageVector = NetloomIcons.Scope,
                        contentDescription = null,
                        modifier = Modifier.size(16.dp),
                    )
                    Text(
                        text = state.cursorText,
                        style = MaterialTheme.typography.bodySmall.copy(fontFeatureSettings = "tnum"),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                }

                else -> {
                    Text(
                        text = tr("Tap: select · Tap again: item underneath · Double tap: zoom · Two fingers: fit"),
                        style = MaterialTheme.typography.bodySmall,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                }
            }

            if (state.flipped) {
                Text(
                    text = tr("BOTTOM VIEW"),
                    style = MaterialTheme.typography.labelSmall,
                    fontWeight = FontWeight.SemiBold,
                    color = NetloomWarningOrange,
                    maxLines = 1,
                    softWrap = false,
                )
            }
        }
    }
}

@Composable
private fun LoadingOverlay(
    name: String,
    modifier: Modifier = Modifier,
) {
    Surface(
        modifier = modifier.padding(24.dp),
        shape = RoundedCornerShape(16.dp),
        color = MaterialTheme.colorScheme.surface.copy(alpha = 0.94f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant),
        shadowElevation = 8.dp,
    ) {
        Column(
            modifier = Modifier.padding(horizontal = 28.dp, vertical = 22.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            CircularProgressIndicator()
            Text(
                text = tr("Loading %@…", name),
                style = MaterialTheme.typography.titleMedium,
            )
        }
    }
}

/** Walks [ContextWrapper] layers to locate the hosting [Activity]. */
private tailrec fun Context.findActivity(): Activity? = when (this) {
    is Activity -> this
    is ContextWrapper -> baseContext.findActivity()
    else -> null
}
