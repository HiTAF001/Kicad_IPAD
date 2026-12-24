// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom

import android.app.ActivityManager
import android.app.Application
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.DocumentsContract
import androidx.core.content.FileProvider
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import io.github.hitaf001.netloom.core.AntennaModel
import io.github.hitaf001.netloom.core.PictureModel
import io.github.hitaf001.netloom.core.BoardBounds
import io.github.hitaf001.netloom.core.BoardDocument
import io.github.hitaf001.netloom.core.BoardKind
import io.github.hitaf001.netloom.core.BoardScene
import io.github.hitaf001.netloom.core.BomPart
import io.github.hitaf001.netloom.core.DRCEntry
import io.github.hitaf001.netloom.core.DRCMarker
import io.github.hitaf001.netloom.core.DRCReport
import io.github.hitaf001.netloom.core.DocumentState
import io.github.hitaf001.netloom.core.ERCEntry
import io.github.hitaf001.netloom.core.ERCReport
import io.github.hitaf001.netloom.core.EagleKind
import io.github.hitaf001.netloom.core.FabFileEntry
import io.github.hitaf001.netloom.core.FabPackage
import io.github.hitaf001.netloom.core.FabPreset
import io.github.hitaf001.netloom.core.FileReader
import io.github.hitaf001.netloom.core.FileWriter
import io.github.hitaf001.netloom.core.FocusRequest
import io.github.hitaf001.netloom.core.FootprintId
import io.github.hitaf001.netloom.core.FootprintLibrary
import io.github.hitaf001.netloom.core.FootprintLibraryState
import io.github.hitaf001.netloom.core.FootprintMatches
import io.github.hitaf001.netloom.core.FootprintOrigin
import io.github.hitaf001.netloom.core.HighlightSpec
import io.github.hitaf001.netloom.core.ItemType
import io.github.hitaf001.netloom.core.LabelKind
import io.github.hitaf001.netloom.core.LayerKind
import io.github.hitaf001.netloom.core.LayerSlot
import io.github.hitaf001.netloom.core.LibraryFootprint
import io.github.hitaf001.netloom.core.SymbolLibrary
import io.github.hitaf001.netloom.core.SymbolMatches
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.LocationScanner
import io.github.hitaf001.netloom.core.NamedFile
import io.github.hitaf001.netloom.core.NativeCore
import io.github.hitaf001.netloom.core.NetloomException
import io.github.hitaf001.netloom.core.ObjectCategory
import io.github.hitaf001.netloom.core.PageSettings
import io.github.hitaf001.netloom.core.PartEditRequest
import io.github.hitaf001.netloom.core.PartEditorModel
import io.github.hitaf001.netloom.core.PartKind
import io.github.hitaf001.netloom.core.PartModels
import io.github.hitaf001.netloom.core.PcbUpdatePlan
import io.github.hitaf001.netloom.core.PcbUpdateReport
import io.github.hitaf001.netloom.core.PdfKind
import io.github.hitaf001.netloom.core.PickedItem
import io.github.hitaf001.netloom.core.PointD
import io.github.hitaf001.netloom.core.ProjectEntry
import io.github.hitaf001.netloom.core.ProjectArchive
import io.github.hitaf001.netloom.core.ProjectContainer
import io.github.hitaf001.netloom.core.ProjectFiles
import io.github.hitaf001.netloom.core.ProjectLocation
import io.github.hitaf001.netloom.core.ProjectLocationsStore
import io.github.hitaf001.netloom.core.ProjectRulesHandle
import io.github.hitaf001.netloom.core.RecentItem
import io.github.hitaf001.netloom.core.RecoveryInfo
import io.github.hitaf001.netloom.core.RecoveryKeeper
import io.github.hitaf001.netloom.core.RecoverySnapshot
import io.github.hitaf001.netloom.core.RecoveryStore
import io.github.hitaf001.netloom.core.PairSize
import io.github.hitaf001.netloom.core.RoutePreview
import io.github.hitaf001.netloom.core.RouteSettings
import io.github.hitaf001.netloom.core.RouteToolConfig
import io.github.hitaf001.netloom.core.SafTree
import io.github.hitaf001.netloom.core.SampleBoard
import io.github.hitaf001.netloom.core.SchematicAnchor
import io.github.hitaf001.netloom.core.SchematicDocument
import io.github.hitaf001.netloom.core.SchematicEdit
import io.github.hitaf001.netloom.core.SchematicItemInfo
import io.github.hitaf001.netloom.core.SchematicSymbolEntry
import io.github.hitaf001.netloom.core.SchematicWirePreview
import io.github.hitaf001.netloom.core.Selection
import io.github.hitaf001.netloom.core.SelectRect
import io.github.hitaf001.netloom.core.ShapeKind
import io.github.hitaf001.netloom.core.ShapeProps
import io.github.hitaf001.netloom.core.ClipboardKind
import io.github.hitaf001.netloom.core.TextProps
import io.github.hitaf001.netloom.core.TextRole
import io.github.hitaf001.netloom.core.toIntArray
import io.github.hitaf001.netloom.core.SheetEntry
import io.github.hitaf001.netloom.core.StackupChange
import io.github.hitaf001.netloom.core.WriteAccessDeniedException
import io.github.hitaf001.netloom.core.ZoneFillHandle
import io.github.hitaf001.netloom.core.ZonePadConnection
import io.github.hitaf001.netloom.core.ZoneSettings
import io.github.hitaf001.netloom.core.ZRulesHandle
import io.github.hitaf001.netloom.core.addClass
import io.github.hitaf001.netloom.core.addZone
import io.github.hitaf001.netloom.core.applyZoneFills
import io.github.hitaf001.netloom.core.openProjectRules
import io.github.hitaf001.netloom.core.openZRules
import io.github.hitaf001.netloom.core.runZoneFill
import io.github.hitaf001.netloom.core.setStackup
import io.github.hitaf001.netloom.core.setZoneSettings
import io.github.hitaf001.netloom.core.TuneHandle
import io.github.hitaf001.netloom.core.TuneMode
import io.github.hitaf001.netloom.core.TuneOptions
import io.github.hitaf001.netloom.core.TuneOverlay
import io.github.hitaf001.netloom.core.FlowModel
import io.github.hitaf001.netloom.core.TuneSession
import io.github.hitaf001.netloom.core.diffPairSizes
import io.github.hitaf001.netloom.core.netLength
import io.github.hitaf001.netloom.core.makeTuner
import io.github.hitaf001.netloom.core.setProject
import io.github.hitaf001.netloom.core.zoneSettings
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import java.util.Locale
import java.util.concurrent.atomic.AtomicReference
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.ceil
import kotlin.math.floor
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.round
import kotlin.math.sin

/** Grid steps offered for moving footprints (mm, 0 = off), matching `gridSteps` in `App/BoardStore.swift`. */
val GRID_STEPS: List<Double> = listOf(0.0, 0.1, 0.25, 0.5, 1.0, 0.635, 1.27, 2.54)

/** Formats a positive millimetre value cleanly like `%g` (e.g. `1.27`, `0.25`, `1`). */
fun formatMillimetres(v: Double): String {
    val rounded = round(v * 1_000_000.0) / 1_000_000.0
    if (rounded == 0.0) return "0"
    val s = String.format(Locale.US, "%.6f", rounded)
    return s.trimEnd('0').trimEnd('.')
}

/** Parses `"0,25"` as well as `"0.25"`, returning `null` for non-positive or non-finite values. */
fun parseMillimetres(text: String): Double? {
    val normalized = text.trim().replace(',', '.')
    val v = normalized.toDoubleOrNull() ?: return null
    return if (v.isFinite() && v > 0.0) v else null
}

/** Localized grid label, e.g. `"1.27 mm (50 mil)"` or `"Grid off"`. */
fun gridTitle(step: Double, offLabel: String): String {
    if (step <= 0.0) return offLabel
    val mil = step / 0.0254
    val roundedMil = round(mil)
    if (abs(mil - roundedMil) < 1e-6 && (roundedMil == 25.0 || roundedMil == 50.0 || roundedMil == 100.0)) {
        return "${formatMillimetres(step)} mm (${formatMillimetres(roundedMil)} mil)"
    }
    return "${formatMillimetres(step)} mm"
}

/** Few systems know model/step: they would add an ending of their own. */
const val STEP_MIME_TYPE: String = "application/octet-stream"

/** Side sheet (wide) or modal bottom sheet (narrow) panels. */
enum class ActivePanel {
    LAYERS,
    INFO,
    SEARCH,
    HELP,
    DRC,
    ERC,
    BOM,
    FAB,
    PDF,
    PAGE,
    STEP,
    IMPEDANCE,
    LENGTH_LIMITS,
    CALCULATORS,
    BOARD_SETUP,
    PROJECT_FILE,
}

/** Active page inside [ActivePanel.BOARD_SETUP]. */
enum class BoardSetupPage {
    CONSTRAINTS,
    NET_CLASSES,
    SIZES,
}

/** Active sub-screen inside [ActivePanel.IMPEDANCE]. */
enum class ImpedancePage {
    CALCULATOR,
    NET_CLASSES,
    STACKUP_EDITOR,
}

/** Edit sheets presented in the side sheet (wide) or modal bottom sheet (narrow). */
enum class EditSheet {
    FIELDS,
    TRACK_WIDTH,
    VIA,
    ZONE_PROPERTIES,
    TEXT_PROPERTIES,
    SHAPE_PROPERTIES,
}

/** Whether the Zone properties sheet is adding a newly drawn zone or editing an existing one. */
sealed interface ZoneSheetMode {
    data class Add(val outline: List<PointD>, val initial: ZoneSettings) : ZoneSheetMode
    data class Edit(val zoneIndex: Int, val original: ZoneSettings) : ZoneSheetMode
}

/** Whether the Text properties sheet is adding a new board text or editing an existing one. */
sealed interface TextSheetMode {
    data class Add(val initial: TextProps) : TextSheetMode
    data class Edit(val item: PickedItem, val original: TextProps) : TextSheetMode
}

/** State of the Shape properties sheet for a selected graphic shape. */
data class ShapeSheetState(
    val item: PickedItem,
    val original: ShapeProps,
)

/** Dialogs for boards from scratch, new parts and locations. */
enum class PlacementSheet {
    NEW_PROJECT,
    OUTLINE,
    LIBRARY,
    NEW_PART,

    /** What kind of new part: from dimensions, an empty footprint or symbol, an antenna. */
    PART_KIND,
    ANTENNA,

    /** A logo or drawing for the board. */
    PICTURE,

    /** Direct current in the copper of a net. */
    VOLTAGE_DROP,
    LOCATIONS,
    SYMBOLS,
}

/** Active tap-to-place schematic tool. */
enum class SchematicPlaceTool {
    LABEL,
    NO_CONNECT,
    JUNCTION,
    SHEET,
}

/** Pending schematic label placement waiting for the user's text, kind and direction. */
data class PendingSchematicLabel(
    val point: PointD,
    val initialText: String = "",
)

/** A question about a sub-sheet, a label or a bus (ui/SheetViews.kt). */
sealed interface SchematicDialog {
    /** Name and file of a sheet at [at]; [files]: what other sheets of the project show. */
    data class NewSheet(val at: PointD, val files: List<String>) : SchematicDialog
    data class Rename(val info: SchematicItemInfo) : SchematicDialog
    data class BusNets(val info: SchematicItemInfo) : SchematicDialog
}

/** Linked project folders, discovered projects and recent items, matching `LocationStore`. */
data class LocationsUiState(
    val locations: List<ProjectLocation> = emptyList(),
    val recents: List<RecentItem> = emptyList(),
    val projects: Map<String, List<ProjectEntry>> = emptyMap(),
    val scanning: Set<String> = emptySet(),
    val problems: Map<String, String> = emptyMap(),
    val lastProblem: String? = null,
    val initialLocationId: String? = null,
)

/** A library footprint with the board that shows it. */
class FootprintPreview(
    val footprint: LibraryFootprint,
    val board: LoadedBoard,
    /** The footprint with its texts, which the board bounds leave out. */
    val bounds: BoardBounds,
)

/** The footprint library browser: the open library, its footprints and the one picked. */
data class FootprintBrowserState(
    val library: String = "",
    val query: String = "",
    val matches: FootprintMatches = FootprintMatches(),
    val loading: Boolean = false,
    val selected: FootprintId? = null,
    val preview: FootprintPreview? = null,
    val error: String? = null,
)

/** A library symbol with the sheet that shows it. */
class SymbolPreview(
    val id: FootprintId,
    /** The symbol as the schematic editor takes it. */
    val text: ByteArray,
    val board: LoadedBoard,
    val bounds: BoardBounds,
    val units: Int,
)

/** The symbol browser: KiCad's symbol library in the app, matching `SymbolBrowser` on the iPad. */
data class SymbolBrowserState(
    /** null = all libraries. */
    val library: String? = null,
    val libraries: List<String> = emptyList(),
    val query: String = "",
    val matches: SymbolMatches = SymbolMatches(),
    val loading: Boolean = false,
    val selected: FootprintId? = null,
    val preview: SymbolPreview? = null,
    val error: String? = null,
    /** "KiCad 10.0.4, CC-BY-SA 4.0"; null when the app has no symbol library. */
    val title: String? = null,
)

/** Floating toast message over the board, with an optional Undo action. */
data class Toast(
    val id: Int,
    val text: String,
    val isError: Boolean = false,
    val offersUndo: Boolean = false,
)

/** Item that "Delete" in the edit bar would remove, with its localized label. */
data class DeleteTarget(
    val item: PickedItem,
    val title: String,
)

/** Triggers SAF `CreateDocument` for "Save as". */
data class SaveAsRequest(
    val id: Int,
    val suggestedName: String,
)

/** Triggers SAF `CreateDocument` for exporting a fabrication ZIP, BOM, CPL or PDF file. */
data class FabExportRequest(
    val id: Int,
    val suggestedName: String,
    val mimeType: String,
)

/** Triggers an Android share chooser (`Intent.ACTION_SEND`) for a FileProvider cache URI. */
data class ShareFileRequest(
    val id: Int,
    val uri: Uri,
    val mimeType: String,
    val title: String,
)

/** An action that would discard unsaved edits, waiting for confirmation. */
sealed interface PendingAction {
    data class OpenUri(val uri: Uri) : PendingAction
    data class OpenUris(val uris: List<Uri>) : PendingAction
    data class OpenTreeUri(val treeUri: Uri) : PendingAction
    data class OpenLocationProject(
        val treeUri: Uri,
        val folderUri: Uri,
        val displayName: String,
        val recentEntry: ProjectEntry? = null,
        val recentLocation: ProjectLocation? = null,
    ) : PendingAction
    data class OpenSample(val sample: SampleBoard) : PendingAction
    class OpenGerber(val name: String, val zipBytes: ByteArray) : PendingAction
    data class NewProject(val name: String) : PendingAction
    data class NewBoard(val name: String, val layers: Int, val width: Double, val height: Double) : PendingAction
    data object CloseProject : PendingAction
}

/** Open files were modified outside Netloom (another app or cloud sync). */
data class ExternalChange(
    val names: String,
    val whileSaving: Boolean,
    val dates: Map<Uri, Long>,
)

/** Immutable UI state observed by Compose screens. */
data class BoardUiState(
    val board: LoadedBoard? = null,
    val isLoading: Boolean = false,
    val loadingName: String = "",
    val errorMessage: String? = null,
    val visibleSlots: Set<Int> = emptySet(),
    val hiddenKinds: Set<Int> = emptySet(),
    val flipped: Boolean = false,
    val fitToken: Int = 0,
    /** The board in 3D is wanted; see [show3D]. */
    val view3D: Boolean = false,
    /** Full-screen viewing mode (not persisted across sessions). */
    val isFullScreen: Boolean = false,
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
    // Editing (Phase 2)
    val editMode: Boolean = false,
    val hasDocument: Boolean = false,
    val docState: DocumentState = DocumentState(),
    val hasParkedUnsavedEdits: Boolean = false,
    /** A zipped project was changed and has no file of its own yet. */
    val containerPending: Boolean = false,
    /** Unsaved work of earlier sessions, for the start screen. */
    val recoverable: List<RecoveryInfo> = emptyList(),
    val canSaveInPlace: Boolean = false,
    val isRebuilding: Boolean = false,
    val isSaving: Boolean = false,
    val dragPreview: PointD? = null,
    /** The select tool: a drag draws a selection rectangle, a tap adds or removes an item. */
    val selectTool: Boolean = false,
    /** Several items selected together (two or more; one item stays in [selection]). */
    val multiSelection: List<PickedItem> = emptyList(),
    /** The selection rectangle being drawn. */
    val selectRect: SelectRect? = null,
    val gridStep: Double = 1.27,
    val activeEditSheet: EditSheet? = null,
    val toast: Toast? = null,
    val pendingAction: PendingAction? = null,
    val externalChange: ExternalChange? = null,
    val saveAsRequest: SaveAsRequest? = null,
    // Track routing (Phase 3)
    val drawTool: Boolean = false,
    val routeSettings: RouteSettings = RouteSettings(),
    /** Sizes for drawing a pair: those the project lists (Board setup), else common ones. */
    val pairSizes: List<PairSize> = PairSize.COMMON,
    val fingerDrawing: Boolean = true,
    val routeHint: String? = null,
    val routeHintIsProblem: Boolean = false,
    val demoStroke: List<PointD>? = null,
    // Schematic wire and placement tools
    val schematicWireTool: Boolean = false,
    val schematicWireHint: String? = null,
    val schematicPlaceTool: SchematicPlaceTool? = null,
    val pendingSchematicLabel: PendingSchematicLabel? = null,
    /** The wire tool draws a bus. */
    val schematicDrawsBus: Boolean = false,
    val schematicDialog: SchematicDialog? = null,
    val lastLabelKind: Int = LabelKind.LOCAL,
    val lastLabelAngle: Int = 0,
    val annotateSheetShown: Boolean = false,
    val lastAnnotateOrder: Int = 0,
    val lastAnnotateReset: Boolean = false,
    // Copper zones (fill, draw, properties)
    val zoneFillRunning: Boolean = false,
    val zoneFillProgress: Float = 0f,
    val zonesStale: Boolean = false,
    val zoneDrawTool: Boolean = false,
    val zoneOutlinePoints: List<PointD> = emptyList(),
    val zoneSheetMode: ZoneSheetMode? = null,
    /** Length tuning of the selected track (ui/TuneViews.kt). */
    val tune: TuneSession? = null,
    // Texts and graphic shapes
    val textSheetMode: TextSheetMode? = null,
    val shapeSheetState: ShapeSheetState? = null,
    val shapeDrawTool: ShapeKind? = null,
    val shapeDrawPoints: List<PointD> = emptyList(),
    val shapeDrawLayer: Int = -1,
    val shapeDrawWidth: Double = 0.15,
    val shapeDrawFilled: Boolean = false,
    // Design rule check (Phase 4)
    val boardGeneration: Int = 0,
    val drcReport: DRCReport? = null,
    val drcRunning: Boolean = false,
    val drcFocusId: Int? = null,
    val drcBoardGeneration: Int = -1,
    val projectRulesName: String? = null,
    val designRulesSourceName: String? = null,
    // Electrical rules check (schematic)
    val schematicGeneration: Int = 0,
    val ercReport: ERCReport? = null,
    val ercRunning: Boolean = false,
    val ercFocusId: Int? = null,
    val ercSchematicGeneration: Int = -1,
    val ercUsedProjectRules: Boolean = false,
    // Fabrication outputs (Phase 5)
    val fabPackage: FabPackage? = null,
    val fabRunning: Boolean = false,
    val fabUseAuxOrigin: Boolean = false,
    val fabPreset: FabPreset = FabPreset.GENERIC,
    val fabBoardGeneration: Int = -1,
    val fabExportRequest: FabExportRequest? = null,
    /** Contents the PDF panel starts with. */
    val pdfStartKind: PdfKind = PdfKind.LAYERS,
    val shareFileRequest: ShareFileRequest? = null,
    // Schematic editing and "Update PCB from schematic" (Phase 6)
    /** The shown schematic's files are at hand, so edit mode can turn them into a document. */
    val hasSchematicSource: Boolean = false,
    val parkedCanSaveInPlace: Boolean = false,
    /** Asks the UI for a folder (`OpenDocumentTree`) that takes every sheet file. */
    val saveFolderRequest: Int? = null,
    val pcbUpdateShown: Boolean = false,
    /** Nothing is on the board yet: its layers and outline are asked for before the parts go on it. */
    val pcbNeedsStart: Boolean = false,
    val pcbUpdateRunning: Boolean = false,
    val pcbUpdate: PcbUpdateReport? = null,
    val pcbUpdateError: String? = null,
    val placementSheet: PlacementSheet? = null,
    val partMakerDemo: Boolean = false,

    /** The footprint and symbol editor, over everything else while it is not null. */
    val partEditor: PartEditorModel? = null,

    /** Automatic pictures: what the editor or the antenna shows ("select", "draw", "check", "tune"). */
    val partDemo: String? = null,
    val libraries: FootprintLibraryState = FootprintLibraryState(),
    val browser: FootprintBrowserState = FootprintBrowserState(),
    /** the footprint library is open to pick a symbol's Footprint field, not to place */
    val footprintPicking: Boolean = false,
    /** "Library:Name" picked for the field sheet, until the sheet has taken it */
    val pickedFootprint: String? = null,
    val symbolBrowser: SymbolBrowserState = SymbolBrowserState(),
    val locationsState: LocationsUiState = LocationsUiState(),
    // Impedance sub-screens (Phase 8)
    val impedancePage: ImpedancePage = ImpedancePage.CALCULATOR,
    val designRulesFileName: String = "board.kicad_dru",
    val canSaveDesignRules: Boolean = false,
    // Board setup (.kicad_pro design rules and net classes)
    val projectRulesFileName: String = "board.kicad_pro",
    val boardSetupPage: BoardSetupPage = BoardSetupPage.CONSTRAINTS,
    val boardSetupSeedPower: Boolean = false,
) {
    val isSchematicView: Boolean get() = board?.isSchematic == true
    val isFabricationView: Boolean get() = board?.isFabrication == true
    val isImportedView: Boolean get() = board?.isImported == true
    val isViewOnly: Boolean get() = isFabricationView || isSchematicView || isImportedView
    val documentName: String get() = board?.name ?: "board"

    /** Boards can be looked at in 3D; schematics and fabrication files cannot. */
    val canShow3D: Boolean get() = board != null && !isSchematicView && !isFabricationView
    val show3D: Boolean get() = view3D && canShow3D

    val canEdit: Boolean get() = hasDocument && board != null && !isRebuilding && !isLoading && !isSaving && !zoneFillRunning
    val canEditStackup: Boolean get() = canEdit && !isViewOnly && board?.kind == BoardKind.PCB
    /** Schematics, boards and imported designs; Gerber files have no layers to choose from. */
    val canMakePdf: Boolean get() = board != null && !isFabricationView
    val canMakeStep: Boolean get() = canMakePdf && !isSchematicView
    /** KiCad boards and schematics that can be edited have page settings. */
    val canSetPage: Boolean
        get() = board != null && !isFabricationView && !isImportedView && if (isSchematicView) canEditSchematic else hasDocument
    val canMakeProjectFile: Boolean
        get() = board != null && !isFabricationView && !isImportedView && !isLoading && !isRebuilding
    val canOpenBoardSetup: Boolean get() = board != null && board.kind == BoardKind.PCB && !isViewOnly && project?.isEagle != true
    val unsavedEdits: Boolean get() = docState.modified || hasParkedUnsavedEdits || containerPending

    /** Every view with unsaved edits can be written back to the files it came from. */
    val canSaveAllInPlace: Boolean
        get() = (!docState.modified || canSaveInPlace) && (!hasParkedUnsavedEdits || parkedCanSaveInPlace)

    /** A schematic whose files can be edited: a project, a sample or one sheet file. */
    val canEditSchematic: Boolean get() = isSchematicView && !isImportedView && hasSchematicSource

    /** The board of a project that also has its schematic. */
    val canUpdateFromSchematic: Boolean
        get() = project?.hasSchematic == true && hasDocument && board != null && !isViewOnly

    /** What schematic edits apply to: the selected item, a pin standing for its symbol. */
    val schematicEditItem: PickedItem?
        get() {
            val item = selection?.item ?: return null
            if (!isSchematicView) return null
            return when (item.itemType) {
                ItemType.SCH_PIN -> if (item.footprint >= 0) PickedItem.symbol(item.footprint) else null
                ItemType.SCH_SYMBOL, ItemType.SCH_WIRE, ItemType.SCH_JUNCTION, ItemType.SCH_LABEL,
                ItemType.SCH_SHEET, ItemType.SCH_NOTE, ItemType.SCH_SHEET_PIN -> item
                else -> null
            }
        }

    /** Symbols and labels turn and mirror. */
    val schematicCanRotate: Boolean
        get() {
            val type = schematicEditItem?.itemType ?: return false
            return type == ItemType.SCH_SYMBOL || type == ItemType.SCH_LABEL
        }

    /** The selected symbol goes on the board but has no footprint yet. */
    val schematicNeedsFootprint: Boolean
        get() {
            val item = schematicEditItem?.takeIf { it.itemType == ItemType.SCH_SYMBOL } ?: return false
            val symbol = board?.footprints?.getOrNull(item.index) ?: return false
            return !symbol.reference.startsWith("#") && board.symbolField(item.index, "Footprint").isBlank()
        }

    /**
     * The project has its schematic, and that or the board is on screen. A board that is still missing is
     * added by then.
     */
    val canUpdatePcb: Boolean
        get() = canUpdateFromSchematic || (
            isSchematicView && project?.hasSchematic == true && !project.isEagle && board != null &&
                !isLoading && !isRebuilding && !isSaving
            )

    /** What comes next while nothing is on the sheet or on the board yet; out of the way of a tool in use. */
    val showsBlankHint: Boolean
        get() = board?.isBlank == true && !isLoading && !isRebuilding && !measureMode && !drawTool && !zoneDrawTool &&
            shapeDrawTool == null && !schematicWireTool && schematicPlaceTool == null &&
            (if (isSchematicView) canEditSchematic else canUpdatePcb)

    val canSwitchView: Boolean
        get() = project?.hasBoard == true && project.hasSchematic && board != null &&
            !isLoading && !isRebuilding && !isSaving

    val copperSlots: List<LayerSlot> get() = board?.copperSlots ?: emptyList()

    val drcStale: Boolean
        get() = drcReport != null && board != null && drcBoardGeneration != boardGeneration

    val hasDrcMarkers: Boolean
        get() = drcReport != null && !drcStale && drcReport.entries.isNotEmpty()

    val drcMarkers: List<DRCMarker>
        get() {
            val report = drcReport
            if (report == null || drcStale) return emptyList()
            return report.entries.map { DRCMarker(position = it.position, isError = it.isError) }
        }

    val drcFocusPosition: PointD?
        get() {
            val id = drcFocusId ?: return null
            val report = drcReport ?: return null
            if (drcStale) return null
            return report.entries.getOrNull(id)?.position
        }

    val ercStale: Boolean
        get() = ercReport != null && isSchematicView && ercSchematicGeneration != schematicGeneration

    val hasErcMarkers: Boolean
        get() = ercReport != null && isSchematicView && !ercStale && ercReport.entries.any { !it.isExcluded }

    val ercMarkers: List<DRCMarker>
        get() {
            val b = board ?: return emptyList()
            val report = ercReport
            if (!b.isSchematic || report == null || ercStale) return emptyList()
            return report.entries.mapNotNull { entry ->
                if (entry.sheet != b.sheetIndex || entry.isExcluded) return@mapNotNull null
                if (entry.items.isEmpty() && entry.position.x == 0.0 && entry.position.y == 0.0) return@mapNotNull null
                DRCMarker(position = entry.position, isError = entry.isError)
            }
        }

    val ercFocusPosition: PointD?
        get() {
            val b = board ?: return null
            val id = ercFocusId ?: return null
            val report = ercReport ?: return null
            if (!b.isSchematic || ercStale) return null
            val entry = report.entries.getOrNull(id) ?: return null
            if (entry.sheet != b.sheetIndex) return null
            if (entry.items.isEmpty() && entry.position.x == 0.0 && entry.position.y == 0.0) return null
            return entry.position
        }

    val fabStale: Boolean
        get() = fabPackage != null && board != null && fabBoardGeneration != boardGeneration

    /**
     * The board has copper zones and was edited since the last fill, so the copper in the Gerbers
     * may no longer match the tracks and parts.
     */
    val fabZonesMayBeStale: Boolean
        get() {
            val b = board ?: return false
            if (b.stats.zones <= 0) return false
            return zonesStale
        }

    /** Board zone index when the selected item is an editable board-level copper zone. */
    val selectedEditableZone: Int?
        get() {
            val b = board ?: return null
            if (isViewOnly || !hasDocument) return null
            val item = selection?.item ?: return null
            if (item.itemType != ItemType.ZONE) return null
            if (item.footprint >= 0) return null
            if (b.zoneSettings(item.index) == null) return null
            return item.index
        }

    /** The length tuner, while the track it is for stays selected and no other tool is on. */
    val activeTune: TuneSession?
        get() = tune?.takeIf {
            !it.committed && editMode && !show3D && it.boardGeneration == boardGeneration &&
                selection?.item == it.item && !drawTool && !zoneDrawTool && shapeDrawTool == null
        }

    val tuneOverlay: TuneOverlay?
        get() = tune?.takeIf { it.boardGeneration == boardGeneration && (it.committed || activeTune != null) }
            ?.plan?.overlay

    /** Polygon corners shown on the canvas while drawing a shape, a zone, or configuring a zone. */
    val zonePreviewPoints: List<PointD>
        get() = when {
            shapeDrawTool != null -> shapeDrawPoints
            zoneDrawTool -> zoneOutlinePoints
            activeEditSheet == EditSheet.ZONE_PROPERTIES && zoneSheetMode is ZoneSheetMode.Add ->
                zoneSheetMode.outline
            else -> emptyList()
        }

    /** Colour of the active drawing layer (shape layer when drawing shapes, else active copper). */
    val previewColorArgb: Int
        get() {
            val b = board
            if (shapeDrawTool != null && b != null) {
                return b.boardLayerSlots.firstOrNull { it.boardLayer == shapeDrawLayer }?.colorArgb
                    ?: activeCopperColorArgb
            }
            return activeCopperColorArgb
        }

    /** Colour of the active copper layer for zone polygon previews. */
    val activeCopperColorArgb: Int
        get() {
            val b = board ?: return 0xFFC73333.toInt()
            val copper = b.copperSlots
            if (copper.isEmpty()) return 0xFFC73333.toInt()
            val active = copper.firstOrNull { it.id == routeSettings.slot }
                ?: if (flipped) copper.last() else copper.first()
            return active.colorArgb
        }

    val routeToolConfig: RouteToolConfig?
        get() {
            val b = board ?: return null
            if (schematicWireTool && isSchematicView && hasDocument) {
                val slotName = if (schematicDrawsBus) "Sch.Buses" else "Sch.Wires"
                val wireColor = b.slots.firstOrNull { it.name == slotName }?.colorArgb ?: 0xFF009600.toInt()
                return RouteToolConfig(
                    settings = routeSettings,
                    colorArgb = wireColor,
                    allowFinger = fingerDrawing,
                    isSchematicWire = true,
                )
            }
            if (!drawTool) return null
            val slot = routeSettings.slot
            if (slot !in b.slots.indices) return null
            return RouteToolConfig(
                settings = routeSettings,
                colorArgb = b.slots[slot].colorArgb,
                allowFinger = fingerDrawing,
            )
        }

    /**
     * The footprint edits apply to: the selected footprint, or the footprint of a selected pad. In a
     * schematic, the selected symbol or the symbol of a selected pin.
     */
    val editFootprint: Int?
        get() {
            if (isSchematicView) {
                return schematicEditItem?.takeIf { it.itemType == ItemType.SCH_SYMBOL }?.index
            }
            val item = selection?.item ?: return null
            if (item.itemType == ItemType.FOOTPRINT) return item.index
            return if (item.footprint >= 0) item.footprint else null
        }

    val highlight: HighlightSpec?
        get() {
            if (multiSelection.size >= 2) {
                return HighlightSpec(multiSelection[0], wholeNet = false, others = multiSelection.drop(1))
            }
            val sel = selection ?: return null
            val wholeNet = (highlightWholeNet || sel.item.itemType == ItemType.NOTHING) && sel.item.net > 0
            return HighlightSpec(sel.item, wholeNet)
        }

    /** Whether Copy has something to copy: the group, or one item the edit bar works on. */
    val canCopy: Boolean
        get() {
            if (!editMode) return false
            if (multiSelection.isNotEmpty()) return true
            if (isSchematicView) return schematicEditItem != null
            val type = selection?.item?.itemType ?: return false
            return editFootprint != null || type == ItemType.TRACK || type == ItemType.ARC ||
                type == ItemType.VIA || type == ItemType.SHAPE || type == ItemType.TEXT || type == ItemType.ZONE
        }

    /** Whether the selection has a part to show in the other view ("Show on board" / "Show in schematic"). */
    val canShowInOtherView: Boolean
        get() {
            if (!canSwitchView) return false
            val items = multiSelection.ifEmpty { listOfNotNull(selection?.item) }
            return items.any { item ->
                item.itemType == ItemType.FOOTPRINT || item.itemType == ItemType.SCH_SYMBOL ||
                    (item.itemType == ItemType.SCH_PIN && item.footprint >= 0) ||
                    (board?.isSchematic == false && item.footprint >= 0)
            }
        }

    /** Footprints whose 3D parts are highlighted: the selection and the group. */
    val selectedFootprints: IntArray
        get() {
            if (isSchematicView) return IntArray(0)
            val items = multiSelection.ifEmpty { listOfNotNull(selection?.item) }
            return items.mapNotNull { item ->
                if (item.itemType == ItemType.FOOTPRINT) item.index else item.footprint.takeIf { it >= 0 }
            }.distinct().toIntArray()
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
    data class FocusErc(val entry: ERCEntry) : SheetFollowUp
}

/**
 * Board viewer, editor and track-routing state and commands, the Android counterpart of
 * `App/BoardStore.swift`. Survives configuration changes (rotation) and frees native handles safely.
 */
class BoardViewModel(application: Application) : AndroidViewModel(application) {

    private val app: Application get() = getApplication()
    private val prefs = application.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
    private val locationsStore = ProjectLocationsStore(application)

    private val _uiState = MutableStateFlow(
        BoardUiState(
            gridStep = loadSavedGridStep(),
            fingerDrawing = prefs.getBoolean(KEY_FINGER_DRAW, true),
            fabPreset = FabPreset.fromRaw(prefs.getInt(KEY_FAB_PRESET, FabPreset.GENERIC.raw)),
            locationsState = LocationsUiState(
                locations = locationsStore.loadLocations(),
                recents = locationsStore.loadRecents(),
            ),
        ),
    )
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
        SampleBoard(
            id = "usb-pair",
            resource = "usb-pair",
            hasRules = true,
        ),
    )

    /** A view with its document: the one on screen, or the project's other one while it waits. */
    private class ParkedView(
        val board: LoadedBoard,
        val document: BoardDocument?,
        val fileUri: Uri?,
        val fileWritable: Boolean,
        val docState: DocumentState,
        val schDocument: SchematicDocument? = null,
        val boardEditDepth: Int = 0,
        val zonesCleanDepths: Set<Int> = setOf(0),
    ) {
        fun withState(next: DocumentState, uri: Uri? = fileUri, writable: Boolean = fileWritable): ParkedView =
            ParkedView(board, document, uri, writable, next, schDocument, boardEditDepth, zonesCleanDepths)

        fun close() {
            board.close()
            document?.close()
            schDocument?.close()
        }
    }

    private class LoadedPayload(
        val board: LoadedBoard,
        val document: BoardDocument?,
        val schDocument: SchematicDocument? = null,
    ) {
        fun close() {
            board.close()
            document?.close()
            schDocument?.close()
        }
    }

    /** The open schematic's files and where each one came from (no uri: a sample). */
    private class SchematicSource(
        val files: List<NamedFile>,
        val uris: Map<String, Uri>,
        val writable: Boolean,
        /** Project file and drawing sheets: read with them, never written. */
        val pageFiles: List<NamedFile> = emptyList(),
    )

    private sealed interface Reselect {
        data object None : Reselect
        data class Item(val item: PickedItem) : Reselect
        data class Footprint(val reference: String, val index: Int) : Reselect
        data class Items(val items: List<PickedItem>) : Reselect
    }

    private var document: BoardDocument? = null
    private var schDocument: SchematicDocument? = null
    private var schematicSource: SchematicSource? = null
    /** schematic edits that follow the current one, each after the rebuild of the one before */
    private val pendingSchematicEdits = ArrayDeque<(LoadedBoard, SchematicDocument) -> Unit>()
    private var pcbPlan: PcbUpdatePlan? = null
    private var pcbPlanSchematic: LoadedBoard? = null
    private var pcbUpdateGeneration: Int = 0
    private val library = FootprintLibrary(application)
    private val symbols = SymbolLibrary(application)
    private var symbolGeneration: Int = 0
    private var browserGeneration: Int = 0
    private var focusAfterRebuild: Boolean = false
    private var fileUri: Uri? = null
    private var fileWritable: Boolean = false
    private var projectFolderUri: Uri? = null

    /** 3D models inside the open board and in its project folder. */
    private var partModels = PartModels(null, null)
    private var projectTreeUri: Uri? = null

    /** The open project came out of one file; [projectFolderUri] is its working folder then. */
    private var container: ProjectContainer? = null
    private var projectFileUris: Map<String, Uri> = emptyMap()
    private var parkedView: ParkedView? = null

    /** Keeps a copy of unsaved work for the case that the app is ended. */
    private val recoveryStore = RecoveryStore.of(application)
    private val recovery = RecoveryKeeper(recoveryStore, viewModelScope)

    private var focusCounter: Int = 0
    private var toastCounter: Int = 0
    private var toastJob: Job? = null
    private var saveAsCounter: Int = 0
    private var saveAsIsParked: Boolean = false
    private var rebuildGeneration: Int = 0
    private var pendingActionAfterSave: PendingAction? = null

    // Copper zones: stale-fill tracking across edits/undo/redo and background fill task
    private var boardEditDepth: Int = 0
    private var zonesCleanDepths: MutableSet<Int> = mutableSetOf(0)
    private var lastEditDepthBeforeRebuild: Int = 0
    private var lastZonesCleanDepthsBeforeRebuild: Set<Int> = setOf(0)
    private var zoneFillGeneration: Int = 0
    private var activeZoneFill: ZoneFillHandle? = null
    private var zoneFillCancelled: Boolean = false
    private var fillZonesAfterRebuild: Boolean = false
    private var updatePcbAfterSwitch: Boolean = false
    private var updatePcbAfterRebuild: Boolean = false
    private var symbolsWhenEditing: Boolean = false

    // DRC and fabrication rules / export state
    private var projectRules: ByteArray? = null
    private var tuner: TuneHandle? = null
    private var designRulesText: ByteArray? = null
    private var drcRunGeneration: Int = 0
    private var ercRunGeneration: Int = 0
    private var openErcAfterRebuild: Boolean = false
    private var fabRunGeneration: Int = 0
    private var fabExportCounter: Int = 0
    private var pendingFabExportBytes: ByteArray? = null
    private var shareCounter: Int = 0

    // External change watching
    private var watchedFiles: MutableMap<Uri, Long> = LinkedHashMap()
    private var announcedChanges: MutableMap<Uri, Long> = LinkedHashMap()
    private var watchGeneration: Int = 0
    private var checkingChanges: Boolean = false

    // Debug launch extras
    private var launchHandled: Boolean = false
    private var pendingFlip: Boolean = false
    private var pendingPanel: ActivePanel? = null
    private var pendingEditSheet: EditSheet? = null
    private var pendingDemo: String? = null
    private var pendingPlacement: PlacementSheet? = null

    /** Kept while the app runs, so that a calculated antenna is still there when the dialog is opened again. */
    val antenna = AntennaModel(viewModelScope)
    val picture = PictureModel(viewModelScope)

    /** Keeps the voltage drop on the board while its dialog is closed. */
    val flow = FlowModel(viewModelScope)
    private var pendingPartDemo: Boolean = false
    private var schematicDemo: Boolean = false

    /** CI screenshots: "symbols" or "placesymbol" once the schematic can be edited. */
    private var symbolDemo: String? = null

    /** CI screenshots: "schwire", "schlabel" or "annotate" once the schematic can be edited. */
    private var schematicToolDemo: String? = null
    private var demoTapAfterEdits: PointD? = null
    /** The page settings of a schematic wait for its files to become a document. */
    private var openPageAfterEditing = false

    /** Line the impedance panel starts with (launch extra of the CI screenshots). */
    var impedanceLine: String? = null
        private set

    /** Net class target the impedance panel starts with (launch extra of the CI screenshots). */
    var impedanceTarget: String? = null
        private set

    private var pendingStackupEditor: Boolean = false

    init {
        viewModelScope.launch {
            while (isActive) {
                delay(EXTERNAL_CHECK_INTERVAL_MS)
                checkExternalChanges()
            }
        }

        recovery.isUnsaved = { _uiState.value.unsavedEdits }
        recovery.snapshot = { recoverySnapshot() }
        viewModelScope.launch {
            // the generation too: a second edit of the same kind leaves the document's state as it was
            _uiState.map { listOf(it.docState, it.hasParkedUnsavedEdits, it.boardGeneration, it.containerPending) }
                .distinctUntilChanged()
                .collect { recovery.changed() }
        }
        lookForRecovery()

        // working folders of one-file projects that no kept copy needs
        val started = System.currentTimeMillis()
        viewModelScope.launch {
            val wanted = recoveryStore.all().mapNotNull { it.work }.toSet()
            withContext(Dispatchers.IO) { ProjectContainer.removeOthers(app, wanted, started) }
        }
    }

    // ---- Unsaved work that survives the end of the app (core/Recovery.kt) -------------------

    /** The app goes to the background, from where it can be ended without another word. */
    fun keepUnsavedWork() {
        recovery.keepNow()
        _uiState.value.partEditor?.recovery?.keepNow()
    }

    /** Everything that is open, as it is now; null while it cannot be read. */
    private fun recoverySnapshot(): RecoverySnapshot? {
        val state = _uiState.value
        // a background task reads the documents meanwhile
        if (state.isRebuilding || state.isLoading) return null
        val board = state.board ?: return null
        val project = state.project
        val parked = parkedView
        val doc = document ?: parked?.document
        val sch = schDocument ?: parked?.schDocument
        val boardUri = if (document != null) fileUri else parked?.fileUri
        val entries = ArrayList<RecoveryInfo.Entry>()
        val files = ArrayList<ByteArray>()

        fun add(name: String, role: RecoveryInfo.Role, modified: Boolean, data: ByteArray) {
            entries.add(RecoveryInfo.Entry(name, role, modified))
            files.add(data)
        }

        if (doc != null) {
            val name = project?.board?.name
                ?: boardUri?.let { FileReader.displayName(app, it) }
                ?: "${board.name}.kicad_pcb"
            add(name, RecoveryInfo.Role.BOARD, doc.state().modified, doc.text())
        } else {
            project?.board?.let { add(it.name, RecoveryInfo.Role.BOARD, false, it.data) }
        }

        if (sch != null) {
            for (i in 0 until sch.fileCount) {
                add(sch.fileName(i), RecoveryInfo.Role.SHEET, sch.isFileModified(i), sch.fileText(i))
            }
        } else {
            for (file in project?.schematic ?: schematicSource?.files.orEmpty()) {
                add(file.name, RecoveryInfo.Role.SHEET, false, file.data)
            }
        }

        project?.projectRules?.let { add(it.name, RecoveryInfo.Role.PROJECT, false, projectRules ?: it.data) }
        project?.designRules?.let { add(it.name, RecoveryInfo.Role.RULES, false, designRulesText ?: it.data) }
        for (file in project?.drawingSheets.orEmpty()) add(file.name, RecoveryInfo.Role.DRAWING_SHEET, false, file.data)

        // an empty text of an edited file: the document is on its way out
        if (entries.isEmpty() || entries.indices.any { entries[it].modified && files[it].isEmpty() }) return null

        val sheetBoard = if (board.isSchematic) board else parked?.board?.takeIf { it.isSchematic }
        val info = RecoveryInfo(
            id = recovery.id,
            kind = when {
                project != null -> RecoveryInfo.Kind.PROJECT
                doc != null -> RecoveryInfo.Kind.BOARD
                else -> RecoveryInfo.Kind.SCHEMATIC
            },
            name = project?.name ?: board.name,
            files = entries,
            folder = projectFolderUri?.toString(),
            tree = projectTreeUri?.toString(),
            file = boardUri?.toString(),
            work = container?.work,
            container = container?.uri?.toString(),
            uris = (projectFileUris + schematicSource?.uris.orEmpty()).mapValues { it.value.toString() },
            onSchematic = board.isSchematic,
            sheet = sheetBoard?.sheetIndex ?: 0,
            zonesStale = when {
                document != null -> boardEditDepth !in zonesCleanDepths
                parked?.document != null -> parked.boardEditDepth !in parked.zonesCleanDepths
                else -> false
            },
            known = watchedFiles.entries.associate { it.key.toString() to it.value },
        )
        return RecoverySnapshot(info, files)
    }

    private fun lookForRecovery() {
        viewModelScope.launch {
            val found = recoveryStore.all()
            _uiState.update { state ->
                val open = setOfNotNull(recovery.id, state.partEditor?.recovery?.id)
                state.copy(recoverable = found.filter { it.id !in open })
            }
        }
    }

    fun forgetRecovery(info: RecoveryInfo) {
        recoveryStore.remove(info.id)
        _uiState.update { state -> state.copy(recoverable = state.recoverable.filter { it.id != info.id }) }
    }

    /** What a kept copy opens as. */
    private class RecoveredDesign(val board: ParkedView?, val schematic: ParkedView?) {
        fun close() {
            board?.close()
            schematic?.close()
        }
    }

    /** Opens the unsaved work again: still unsaved, and "Save" writes where it would have written. */
    fun recover(info: RecoveryInfo) {
        val state = _uiState.value
        if (state.isLoading || state.isSaving || state.board != null) return
        startLoad(info.name)

        viewModelScope.launch {
            val outcome = runCatching {
                val files = recoveryStore.read(info)
                if (info.kind == RecoveryInfo.Kind.FOOTPRINT || info.kind == RecoveryInfo.Kind.SYMBOL) {
                    recoverPart(info, files.first())
                } else {
                    finishRecovery(info, files, withContext(Dispatchers.Default) { recoverDesign(info, files) })
                }
            }
            val error = outcome.exceptionOrNull() ?: return@launch
            if (error is CancellationException) throw error
            _uiState.update {
                it.copy(isLoading = false, errorMessage = localizeError(error, app.tr("The file could not be opened.")))
            }
        }
    }

    private suspend fun recoverPart(info: RecoveryInfo, text: ByteArray) {
        val uri = info.file?.let(Uri::parse)
        val writable = uri != null && withContext(Dispatchers.IO) { FileWriter.canWrite(app, uri) }
        _uiState.update { state ->
            state.copy(isLoading = false, recoverable = state.recoverable.filter { it.id != info.id })
        }
        openPartEditor(
            PartEditRequest(
                kind = if (info.kind == RecoveryInfo.Kind.FOOTPRINT) PartKind.FOOTPRINT else PartKind.SYMBOL,
                text = text,
                name = info.name.takeIf { info.kind == RecoveryInfo.Kind.SYMBOL },
                uri = uri.takeIf { writable },
                fileName = info.files.first().name,
                recovered = info.id,
            ),
        )
    }

    private fun sheetFiles(info: RecoveryInfo, files: List<ByteArray>): List<NamedFile> =
        info.files.indices.filter { info.files[it].role == RecoveryInfo.Role.SHEET }
            .map { NamedFile(info.files[it].name, files[it]) }

    /** The project file and drawing sheets among them. */
    private fun pageFiles(info: RecoveryInfo, files: List<ByteArray>): List<NamedFile> =
        listOf(RecoveryInfo.Role.PROJECT, RecoveryInfo.Role.DRAWING_SHEET).flatMap { role ->
            info.files.indices.filter { info.files[it].role == role }.map { NamedFile(info.files[it].name, files[it]) }
        }

    private fun recoverDesign(info: RecoveryInfo, files: List<ByteArray>): RecoveredDesign {
        var board: ParkedView? = null
        var schematic: ParkedView? = null

        try {
            // a view without edits that was not shown is read again when it is wanted
            val b = info.files.indexOfFirst { it.role == RecoveryInfo.Role.BOARD }
            if (b >= 0 && (info.files[b].modified || !info.onSchematic)) {
                val doc = BoardDocument.create(files[b])
                if (info.files[b].modified) doc.markUnsaved()
                val loaded = try {
                    LoadedBoard.load(doc, name = info.name, fileSize = files[b].size)
                } catch (t: Throwable) {
                    doc.close()
                    throw t
                }
                val uri = (info.uris[info.files[b].name] ?: info.file)?.let(Uri::parse)
                board = ParkedView(
                    board = loaded,
                    document = doc,
                    fileUri = uri,
                    fileWritable = uri != null && FileWriter.canWrite(app, uri),
                    docState = doc.state(),
                    zonesCleanDepths = if (info.zonesStale) emptySet() else setOf(0),
                )
            }

            val sheets = sheetFiles(info, files)
            val all = sheets + pageFiles(info, files)
            val changed = info.files.filter { it.role == RecoveryInfo.Role.SHEET && it.modified }.map { it.name }.toSet()
            if (changed.isNotEmpty()) {
                val doc = SchematicDocument.create(
                    names = Array(all.size) { all[it].name },
                    datas = Array(all.size) { all[it].data },
                    root = -1,
                )
                val loaded = try {
                    for (i in 0 until doc.fileCount) {
                        if (doc.fileName(i) in changed) doc.markUnsaved(i)
                    }
                    LoadedBoard.load(doc, sheet = info.sheet, name = info.name, fileSize = sheets.sumOf { it.data.size })
                } catch (t: Throwable) {
                    doc.close()
                    throw t
                }
                schematic = ParkedView(loaded, null, null, false, doc.state(), schDocument = doc)
            } else if (info.onSchematic && sheets.isNotEmpty()) {
                val loaded = LoadedBoard.loadSchematic(all, root = -1, name = info.name)
                schematic = ParkedView(loaded, null, null, false, DocumentState())
            }
            return RecoveredDesign(board, schematic)
        } catch (t: Throwable) {
            board?.close()
            schematic?.close()
            throw t
        }
    }

    private suspend fun finishRecovery(info: RecoveryInfo, files: List<ByteArray>, design: RecoveredDesign) {
        val shown = if (info.onSchematic) design.schematic ?: design.board else design.board ?: design.schematic
        val problem = shown?.let { checkGraphicsMemory(it.board) }
        if (shown == null || problem != null || _uiState.value.board != null) {
            design.close()
            throw NetloomException(problem ?: app.tr("The file could not be opened."))
        }

        fun named(role: RecoveryInfo.Role): NamedFile? =
            info.files.indexOfFirst { it.role == role }.takeIf { it >= 0 }?.let { NamedFile(info.files[it].name, files[it]) }

        val sheets = sheetFiles(info, files)
        val uris = info.uris.mapValues { Uri.parse(it.value) }
        val sheetUris = uris.filterKeys { name -> sheets.any { it.name == name } }
        val sheetsWritable = sheets.isNotEmpty() && withContext(Dispatchers.IO) {
            sheets.all { file -> sheetUris[file.name]?.let { FileWriter.canWrite(app, it) } == true }
        }
        val project = if (info.kind != RecoveryInfo.Kind.PROJECT) null else ProjectFiles(
            name = info.name,
            board = named(RecoveryInfo.Role.BOARD),
            schematic = sheets,
            projectRules = named(RecoveryInfo.Role.PROJECT),
            designRules = named(RecoveryInfo.Role.RULES),
            drawingSheets = info.files.indices.filter { info.files[it].role == RecoveryInfo.Role.DRAWING_SHEET }
                .map { NamedFile(info.files[it].name, files[it]) },
        )

        // the kept copy stays until this is saved
        recovery.begin(info.id)
        val kept = info.work?.let { ProjectContainer.existing(app, it, info.container?.let(Uri::parse), info.name) }
        replaceContainer(kept)
        parkedView = if (design.board != null && design.schematic != null) {
            if (info.onSchematic) design.board else design.schematic
        } else {
            null
        }
        // a working folder that is gone: the project needs a new place
        projectFolderUri = if (info.work != null) kept?.folderUri else info.folder?.let(Uri::parse)
        projectTreeUri = info.tree?.let(Uri::parse)
        partModels.close()
        partModels = PartModels(
            projectTreeUri ?: projectFolderUri,
            if (projectTreeUri != null) projectFolderUri else projectFolderUri?.let(SafTree::root),
        )
        projectFileUris = if (project != null) uris else emptyMap()
        schematicSource = if (sheets.isEmpty()) null else SchematicSource(sheets, sheetUris, sheetsWritable, project?.pageFiles.orEmpty())
        presentView(view = shown, project = project, keepLayers = false, resetRules = true)

        // the versions the edits were made on, not today's: a change made since is noticed
        watchGeneration += 1
        watchedFiles.clear()
        for (uri in watchList()) {
            info.known[uri.toString()]?.let { watchedFiles[uri] = it }
        }

        _uiState.update { state -> state.copy(recoverable = state.recoverable.filter { it.id != info.id }) }
        if (kept != null && kept.uri == null) _uiState.update { it.copy(containerPending = true) }
        if (document != null || schDocument != null) setEditMode(true)
        showToast(app.tr("Your unsaved work is back. Save it to keep it."))
        checkExternalChanges()
    }

    private fun loadSavedGridStep(): Double {
        if (!prefs.contains(KEY_GRID_STEP)) return 1.27
        val raw = java.lang.Double.longBitsToDouble(prefs.getLong(KEY_GRID_STEP, java.lang.Double.doubleToRawLongBits(1.27)))
        return if (raw.isFinite() && raw >= 0.0) raw else 1.27
    }

    override fun onCleared() {
        super.onCleared()
        abortZoneFill()
        dropPcbPlan()
        endTune()
        partModels.close()
        antenna.close()
        picture.close()
        flow.close()
        _uiState.value.partEditor?.close()
        _uiState.value.browser.preview?.board?.close()
        _uiState.value.board?.close()
        document?.close()
        document = null
        schDocument?.close()
        schDocument = null
        parkedView?.close()
        parkedView = null
    }

    // ---- Launch arguments and intents -------------------------------------------------------

    /**
     * [again]: the app was ended in the background and comes back with an old intent. Unsaved work is offered
     * first then: the file as it was before the edits would look as if they were lost.
     */
    fun handleInitialIntent(intent: Intent?, again: Boolean = false) {
        if (launchHandled) return
        launchHandled = true

        if (!again) {
            processIntent(intent)
            return
        }

        viewModelScope.launch {
            if (recoveryStore.all().isEmpty() && _uiState.value.board == null) processIntent(intent)
        }
    }

    fun handleNewIntent(intent: Intent?) {
        processIntent(intent)
    }

    private fun processIntent(intent: Intent?) {
        if (intent == null) return

        if (BuildConfig.DEBUG) {
            if (SaveCheckEntry.handle(this, intent)) return
            val sampleId = intent.getStringExtra("openSample")
            val rawPanel = intent.getStringExtra("panel")
            val panelLower = rawPanel?.lowercase(Locale.ROOT)
            val panel = parsePanel(rawPanel)
            val editSheet = parseEditSheet(rawPanel)
            val placement = parsePlacementSheet(rawPanel)
            val demo = intent.getStringExtra("demo")
            val demoLocation = intent.getBooleanExtra("demoLocation", false)
            impedanceLine = intent.getStringExtra("impedanceLine")
            impedanceTarget = intent.getStringExtra("impedanceTarget")
            pendingStackupEditor = intent.getBooleanExtra("stackupEditor", false)
            val flip = intent.getBooleanExtra("flip", false)
            val partDemo = intent.getStringExtra("partDemo")
            _uiState.update { it.copy(partDemo = partDemo) }

            // footprint | symbol "Library:Name", with partDemo
            for ((key, kind) in listOf("footprint" to PartKind.FOOTPRINT, "symbol" to PartKind.SYMBOL)) {
                val id = intent.getStringExtra(key) ?: continue
                openLibraryPart(kind, id)
                return
            }

            if (demoLocation) {
                prepareDemoLocation(openSheet = placement == PlacementSheet.LOCATIONS, openFirst = panelLower == "location")
                if (sampleId == null && placement == PlacementSheet.LOCATIONS) return
            }

            if (sampleId != null) {
                val sample = samples.firstOrNull { it.id == sampleId }
                if (sample != null) {
                    pendingFlip = flip
                    pendingPanel = panel
                    pendingEditSheet = editSheet
                    pendingDemo = demo
                    pendingPlacement = placement
                    pendingPartDemo = placement == PlacementSheet.NEW_PART
                    openSample(sample)
                    return
                }
            } else if (demo == "newboard") {
                runNewBoardDemo()
                return
            } else if (demo == "newproject") {
                newProject("Amplifier")
                return
            } else if (demo == "schwire" || demo == "schlabel" || demo == "annotate" || demo == "schpaste" ||
                demo == "schsheet" || demo == "schbus"
            ) {
                val sample = samples.firstOrNull { it.id == "pic_programmer_sch" }
                if (sample != null) {
                    pendingDemo = demo
                    openSample(sample)
                    return
                }
            } else if (placement != null) {
                val initialLoc = if (panelLower == "location") {
                    _uiState.value.locationsState.locations.firstOrNull()?.id
                } else {
                    null
                }
                openPlacement(
                    sheet = placement,
                    demo = placement == PlacementSheet.NEW_PART,
                    initialLocationId = initialLoc,
                )
                return
            } else if (panel != null) {
                openPanel(panel)
                return
            } else if (demo != null && intent.data == null && _uiState.value.board != null) {
                runDemo(demo) // on what is open
                return
            }
        }

        if (intent.action == Intent.ACTION_VIEW) {
            val uri = intent.data
            if (uri != null) {
                // debug builds: a demo (e.g. "view3d") also runs on a file opened this way
                if (BuildConfig.DEBUG) pendingDemo = intent.getStringExtra("demo")
                openUri(uri)
            }
        }
    }

    private fun parsePanel(raw: String?): ActivePanel? = when (raw?.lowercase(Locale.ROOT)) {
        "layers" -> ActivePanel.LAYERS
        "info" -> ActivePanel.INFO
        "search" -> ActivePanel.SEARCH
        "help" -> ActivePanel.HELP
        "drc" -> ActivePanel.DRC
        "erc" -> ActivePanel.ERC
        "bom" -> ActivePanel.BOM
        "page" -> ActivePanel.PAGE
        "fab" -> ActivePanel.FAB
        "impedance" -> ActivePanel.IMPEDANCE
        "lengthrules" -> ActivePanel.LENGTH_LIMITS
        "calculators" -> ActivePanel.CALCULATORS
        "boardsetup" -> ActivePanel.BOARD_SETUP
        "pdf" -> ActivePanel.PDF
        "step" -> ActivePanel.STEP
        "projectfile" -> ActivePanel.PROJECT_FILE
        else -> null
    }

    private fun parseEditSheet(raw: String?): EditSheet? = when (raw?.lowercase(Locale.ROOT)) {
        "fields" -> EditSheet.FIELDS
        "trackwidth" -> EditSheet.TRACK_WIDTH
        "via" -> EditSheet.VIA
        else -> null
    }

    private fun parsePlacementSheet(raw: String?): PlacementSheet? = when (raw?.lowercase(Locale.ROOT)) {
        "newproject" -> PlacementSheet.NEW_PROJECT
        "outline" -> PlacementSheet.OUTLINE
        "library" -> PlacementSheet.LIBRARY
        "newpart" -> PlacementSheet.NEW_PART
        "partkind" -> PlacementSheet.PART_KIND
        "antenna" -> PlacementSheet.ANTENNA
        "picture" -> PlacementSheet.PICTURE
        "voltagedrop" -> PlacementSheet.VOLTAGE_DROP
        "symbols" -> PlacementSheet.SYMBOLS
        "locations", "location" -> PlacementSheet.LOCATIONS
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
                        editMode = false,
                        drawTool = false,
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

            "edit" -> {
                setEditMode(true)
                selectFootprint(target)
                rotateSelection(90.0)
            }

            // A track made longer by meanders, before it is applied.
            "tune" -> {
                setEditMode(true)
                val track = PickedItem(type = ItemType.TRACK.raw, index = 40)
                selectItem(board, track, emptyList(), tapPoint = null)
                startTune()
                updateTune { it.copy(target = it.target + 12.5) }
                val path = _uiState.value.tuneOverlay?.paths?.firstOrNull().orEmpty()
                if (path.isNotEmpty()) {
                    focus(
                        bounds = BoardBounds(
                            minX = path.minOf { it.x } - 4.0,
                            minY = path.minOf { it.y } - 6.0,
                            maxX = path.maxOf { it.x } + 4.0,
                            maxY = path.maxOf { it.y } + 2.0,
                        ),
                        minSize = 10.0,
                        reserveRight = false,
                    )
                }
            }

            // Both tracks of the USB pair from one stroke (sample usb-pair).
            "pair" -> {
                setDrawTool(true)
                toggleRoutePair()
                val stroke = listOf(PointD(107.0, 110.0), PointD(114.0, 110.0), PointD(118.0, 106.0), PointD(126.9, 106.0))
                _uiState.update { it.copy(demoStroke = stroke) }
                focus(bounds = BoardBounds(101.0, 100.0, 134.0, 116.0), minSize = 20.0, reserveRight = false)
            }

            // The shorter track to the length of the other one, or both to the length the rules ask for.
            "tuneskew", "tunepair" -> {
                val pair = demo == "tunepair"
                setEditMode(true)
                val track = PickedItem(type = ItemType.TRACK.raw, index = if (pair) 9 else 11)
                selectItem(board, track, emptyList(), tapPoint = null)
                startTune(if (pair) TuneMode.PAIR else TuneMode.SKEW)
                val path = _uiState.value.tuneOverlay?.paths?.firstOrNull().orEmpty()
                if (path.isNotEmpty()) {
                    focus(
                        bounds = BoardBounds(
                            minX = path.minOf { it.x } - 3.0,
                            minY = path.minOf { it.y } - 5.0,
                            maxX = path.maxOf { it.x } + 3.0,
                            maxY = path.maxOf { it.y } + 2.0,
                        ),
                        minSize = 8.0,
                        reserveRight = false,
                    )
                }
            }

            "route" -> {
                setDrawTool(true)
                val pose = board.footprintPose(target) ?: return
                val start = board.snap(
                    point = pose.position,
                    tolerance = 6.0,
                    visible = visibilityBytes(board, _uiState.value.visibleSlots),
                ) ?: pose.position

                fun makeStroke(dx: Double, dy: Double): List<PointD> = List(61) { i ->
                    val t = i / 60.0
                    PointD(
                        x = start.x + dx * t,
                        y = start.y + (if (t < 0.5) 0.0 else dy * (t - 0.5) * 2.0) + 0.25 * sin(t * 19.0),
                    )
                }

                val tries = listOf(
                    14.0 to 9.0, -14.0 to 9.0, 14.0 to -9.0, -14.0 to -9.0,
                    10.0 to 4.0, -10.0 to 4.0, 10.0 to -4.0, -10.0 to -4.0,
                    6.0 to 3.0, -6.0 to 3.0, 6.0 to -3.0, -6.0 to -3.0,
                )
                var chosen = makeStroke(14.0, 9.0)
                val settings = _uiState.value.routeSettings

                for ((dx, dy) in tries) {
                    val points = makeStroke(dx, dy)
                    val ok = board.buildRoute(
                        points = points,
                        settings = settings,
                        tolerance = 0.3,
                        snapRadius = 1.0,
                        clearance = 0.2,
                    )?.use { it.canCommit } == true
                    if (ok) {
                        chosen = points
                        break
                    }
                }

                _uiState.update { it.copy(demoStroke = chosen) }

                val minX = chosen.minOf { it.x }
                val minY = chosen.minOf { it.y }
                val maxX = chosen.maxOf { it.x }
                val maxY = chosen.maxOf { it.y }
                focus(
                    bounds = BoardBounds(minX - 6.0, minY - 6.0, maxX + 6.0, maxY + 6.0),
                    minSize = 20.0,
                    reserveRight = false,
                )
            }

            "sheet" -> {
                val child = board.sheets.firstOrNull { it.parent == board.sheetIndex }
                if (child != null) {
                    openSheet(child.id)
                }
            }

            "view3d" -> setView3D(true)

            // Several footprints taken with a left-to-right selection rectangle (kept on screen).
            "multiselect" -> runMultiSelectDemo(board, target)

            // A board text selected in edit mode with its properties sheet open.
            "textprops" -> runTextPropsDemo(board)

            // Shape drawing tool (polygon) active with three points set.
            "drawshape" -> runDrawShapeDemo(board)

            // Board setup sheet: constraints or net classes page (seeds "Power" if no .kicad_pro).
            "boardsetup" -> openBoardSetupDemo(BoardSetupPage.CONSTRAINTS)
            "netclasses" -> openBoardSetupDemo(BoardSetupPage.NET_CLASSES)

            // A footprint selected on the board, then the schematic with the same symbol selected.
            "crossprobe" -> {
                selectFootprint(target)
                switchView()
            }

            // A footprint selected and drawn highlighted in the 3D view.
            "select3d" -> {
                selectFootprint(target)
                setView3D(true)
            }

            "drc" -> openPanel(ActivePanel.DRC)

            "fab" -> openPanel(ActivePanel.FAB)

            // The PDF panel; films for making the board at home.
            "pdf" -> openPanel(ActivePanel.PDF)
            "pdfhome" -> {
                _uiState.update { it.copy(pdfStartKind = PdfKind.HOME) }
                openPanel(ActivePanel.PDF)
            }

            "step" -> openPanel(ActivePanel.STEP)
            "bom" -> openPanel(ActivePanel.BOM)
            "page" -> openPageSettings()
            "save" -> save()

            "pcbupdate" -> planPcbUpdate()

            // Edit mode on a schematic, a small symbol dragged down with its wires.
            "schedit" -> {
                schematicDemo = true
                setEditMode(true)
            }

            // The symbol library over a schematic in edit mode, or an op-amp placed on it.
            "symbols", "placesymbol", "symbolfields" -> {
                symbolDemo = demo
                setEditMode(true)
            }

            // Schematic wire preview, label dialog, annotate dialog or ERC over pic_programmer in edit mode.
            "schwire", "schlabel", "annotate", "erc", "schpaste", "schsheet", "schbus" -> {
                if (schDocument != null) {
                    setEditMode(true)
                    runSchematicToolDemo(demo)
                } else {
                    schematicToolDemo = demo
                    setEditMode(true)
                }
            }

            "gerber" -> {
                val name = board.name
                startLoad(name)
                viewModelScope.launch {
                    val result = loadOnBackground {
                        val zip = board.makeFabrication(
                            baseName = name,
                            useAuxOrigin = false,
                            preset = FabPreset.GENERIC,
                        ).zip
                        LoadedPayload(
                            LoadedBoard.loadFabrication(
                                files = listOf(NamedFile(name = "$name-fab.zip", data = zip)),
                                name = name,
                            ),
                            null,
                        )
                    }
                    finishLoad(
                        result = result,
                        fileUri = null,
                        fileWritable = false,
                        project = null,
                        folderUri = null,
                        fileUris = emptyMap(),
                    )
                }
            }
        }
    }

    // ---- Opening files, folders and samples -------------------------------------------------

    fun openUri(uri: Uri, recordRecent: Boolean = true) {
        // a library part opens in its editor, over the project
        if (PartKind.of(FileReader.displayName(app, uri)) != null) {
            openPartFile(uri)
            return
        }
        if (_uiState.value.unsavedEdits) {
            _uiState.update { it.copy(pendingAction = PendingAction.OpenUri(uri)) }
            return
        }
        if (_uiState.value.isLoading || _uiState.value.isSaving) return

        takePersistablePermission(uri)
        val display = FileReader.displayName(app, uri)
        if (recordRecent) {
            val nextRecents = locationsStore.notePickedFile(_uiState.value.locationsState.recents, uri, display)
            _uiState.update { it.copy(locationsState = it.locationsState.copy(recents = nextRecents)) }
        }
        val stem = ProjectFiles.fileStem(display)
        startLoad(stem)

        viewModelScope.launch {
            var writable = false
            var sheetFile: NamedFile? = null
            var folder: OpenedFolder? = null
            val result = loadOnBackground {
                val named = FileReader.read(app, uri)
                val name = ProjectFiles.fileStem(named.name)
                val opened = unpackProject(named, uri, name)
                if (opened != null) {
                    folder = opened
                    return@loadOnBackground opened.payload
                }
                when {
                    LoadedBoard.looksLikeSchematic(named.data) -> {
                        sheetFile = named
                        writable = FileWriter.canWrite(app, uri)
                        LoadedPayload(LoadedBoard.loadSchematic(listOf(named), root = 0, name = name), null)
                    }
                    LoadedBoard.eagleKind(named.data) != EagleKind.NONE ->
                        LoadedPayload(LoadedBoard.loadBoard(named.data, name = name), null)
                    LoadedBoard.looksLikeFabrication(named.data) ->
                        LoadedPayload(LoadedBoard.loadFabrication(listOf(named), name = name), null)
                    else -> {
                        writable = FileWriter.canWrite(app, uri)
                        val doc = BoardDocument.create(named.data)
                        val board = try {
                            LoadedBoard.load(doc, name = name, fileSize = named.data.size)
                        } catch (t: Throwable) {
                            doc.close()
                            throw t
                        }
                        LoadedPayload(board, doc)
                    }
                }
            }
            val opened = folder
            if (opened != null) {
                finishLoad(
                    result = result,
                    fileUri = opened.boardUri,
                    fileWritable = opened.boardUri != null,
                    project = opened.project,
                    folderUri = opened.container.folderUri,
                    fileUris = opened.uris,
                    newContainer = opened.container,
                )
                return@launch
            }
            finishLoad(
                result = result,
                fileUri = uri,
                fileWritable = writable,
                project = null,
                folderUri = null,
                fileUris = emptyMap(),
                sheetFile = sheetFile,
            )
        }
    }

    // ---- Projects in one file (core/ProjectContainer.kt) --------------------------------------

    /** A one-file project, unpacked and loaded. */
    private class OpenedFolder(
        val container: ProjectContainer,
        val payload: LoadedPayload,
        val project: ProjectFiles,
        val boardUri: Uri?,
        val uris: Map<String, Uri>,
    )

    /** null: not a project in one file (a zip may hold fabrication files). Background thread. */
    private fun unpackProject(file: NamedFile, uri: Uri, name: String): OpenedFolder? {
        val isOurs = ProjectContainer.isProjectFile(file.name)
        if (!isOurs && !ProjectArchive.isZip(file.data)) return null

        val opened = try {
            // a zip from KiCad stays as it is, and so does a file that may only be read
            ProjectContainer.unpack(app, file.data, uri.takeIf { isOurs && FileWriter.canWrite(app, it) }, name)
        } catch (e: NetloomException) {
            if (isOurs) throw e
            return null
        }

        return openedFolder(opened)
    }

    /** Reads the project in a working folder; the folder goes when that fails. Background thread. */
    private fun openedFolder(opened: ProjectContainer): OpenedFolder {
        try {
            val read = FileReader.readProjectTreeWithUris(app, opened.folderUri)
            val project = read?.let { ProjectFiles.from(it.files, opened.name) }
                ?: throw NetloomException(app.tr("The file could not be opened."))
            return OpenedFolder(
                container = opened,
                payload = loadProjectInitial(project),
                project = project,
                boardUri = project.board?.takeIf { !project.isEagle }?.let { read.urisByName[it.name] },
                uris = read.urisByName,
            )
        } catch (t: Throwable) {
            opened.removeFolder()
            throw t
        }
    }

    private fun replaceContainer(new: ProjectContainer?) {
        val old = container
        container = new
        _uiState.update { it.copy(containerPending = false) }
        if (old != null && old.work != new?.work) {
            viewModelScope.launch { withContext(Dispatchers.IO) { old.removeFolder() } }
        }
    }

    /** Writes into the project's folder, and the one file it came from with it. Background thread. */
    private fun writeToProject(write: () -> Unit) {
        write()
        container?.write(app)
    }

    /** After [writeToProject]: a project without a file of its own still has to get one. */
    private fun noteProjectWritten() {
        if (container != null && container?.uri == null) _uiState.update { it.copy(containerPending = true) }
    }

    /** What the user knows as the saved file. */
    private fun savedName(uri: Uri): String = FileReader.displayName(app, container?.uri ?: uri)

    /** The project's files as they are now, with the edits: for one file or a folder of its own. */
    suspend fun projectFiles(): List<NamedFile> {
        val folder = projectFolderUri
        val tree = projectTreeUri ?: folder
        val name = _uiState.value.documentName
        val rules = projectRules.takeIf { folder == null }
        val designRules = designRulesText.takeIf { folder == null }
        var snapshot = recoverySnapshot()

        // while the board is being built again its text cannot be read
        repeat(100) {
            if (snapshot != null) return@repeat
            delay(100L)
            snapshot = recoverySnapshot()
        }
        val current = snapshot ?: throw NetloomException(app.tr("The file could not be read."))

        return withContext(Dispatchers.IO) {
            val files = LinkedHashMap<String, NamedFile>()
            if (folder != null && tree != null) {
                val root = if (projectTreeUri != null) folder else SafTree.root(folder)
                for (file in ProjectArchive.filesIn(app, tree, root)) files[file.name] = file
            }
            // what was not changed here is newest in the folder
            for ((i, entry) in current.info.files.withIndex()) {
                if (entry.modified || entry.name !in files) files[entry.name] = NamedFile(entry.name, current.files[i])
            }
            if (files.isEmpty()) throw NetloomException(app.tr("The folder is empty."))

            // KiCad opens a project by this file
            val board = files.keys.firstOrNull { it.lowercase(Locale.ROOT).endsWith(".kicad_pcb") }
            val stem = (board ?: files.keys.firstOrNull() ?: name).substringBeforeLast('.')
            if (files.keys.none { it.lowercase(Locale.ROOT).endsWith(".kicad_pro") }) {
                files["$stem.kicad_pro"] = NamedFile("$stem.kicad_pro", rules ?: "{}\n".toByteArray())
            }
            if (designRules != null && files.keys.none { it.lowercase(Locale.ROOT).endsWith(".kicad_dru") }) {
                files["$stem.kicad_dru"] = NamedFile("$stem.kicad_dru", designRules)
            }
            files.values.toList()
        }
    }

    /** Writes the project into one file the user chose, and goes on working in that. */
    fun saveProjectFile(uri: Uri?) {
        val state = _uiState.value
        if (uri == null || state.isSaving || state.isLoading) return
        _uiState.update { it.copy(isSaving = true) }

        viewModelScope.launch {
            val outcome = runCatching {
                val files = projectFiles()
                withContext(Dispatchers.IO) { FileWriter.write(app, uri, ProjectArchive.pack(files)) }
            }
            _uiState.update { it.copy(isSaving = false) }
            outcome.onSuccess {
                recovery.drop()
                parkedView?.close()
                parkedView = null
                _uiState.update {
                    it.copy(
                        docState = it.docState.copy(modified = false),
                        hasParkedUnsavedEdits = false,
                        containerPending = false,
                    )
                }
                closePanel()
                showToast(app.tr("Saved: %@", FileReader.displayName(app, uri)))
                openUri(uri)
            }.onFailure { showSaveError(it) }
        }
    }

    /** Writes the project as a folder of KiCad files into the folder the user chose. */
    fun saveProjectFolder(treeUri: Uri?) {
        val state = _uiState.value
        if (treeUri == null || state.isSaving || state.isLoading) return
        val name = state.documentName
        _uiState.update { it.copy(isSaving = true) }

        viewModelScope.launch {
            val outcome = runCatching {
                val files = projectFiles()
                withContext(Dispatchers.IO) { FileWriter.writeToTree(app, treeUri, files, name, ownFolder = true) }
            }
            _uiState.update { it.copy(isSaving = false) }
            outcome.onSuccess {
                closePanel()
                showToast(app.tr("Saved: %@", name))
            }.onFailure { showSaveError(it) }
        }
    }

    private fun showSaveError(error: Throwable) {
        val msg = error.message?.takeIf { it.isNotBlank() } ?: app.tr("The file could not be written.")
        showToast(app.tr("Could not save: %@", msg), isError = true)
    }

    fun openUris(uris: List<Uri>) {
        if (uris.isEmpty()) return
        if (uris.size == 1) {
            openUri(uris[0])
            return
        }
        if (_uiState.value.unsavedEdits) {
            _uiState.update { it.copy(pendingAction = PendingAction.OpenUris(uris)) }
            return
        }
        if (_uiState.value.isLoading || _uiState.value.isSaving) return

        for (uri in uris) {
            takePersistablePermission(uri)
        }

        val names = uris.map { FileReader.displayName(app, it) }
        val fallback = app.tr("Gerber files")
        val label = ProjectFiles.fabricationName(names, fallback)
        startLoad(label)

        viewModelScope.launch {
            var foundProject: ProjectFiles? = null
            var boardUri: Uri? = null
            var writable = false
            var urisByName: Map<String, Uri> = emptyMap()

            val result = loadOnBackground {
                val read = FileReader.readProjectUrisWithUris(app, uris)
                val project = read?.let { ProjectFiles.from(it.files, label) }
                if (project != null) {
                    foundProject = project
                    urisByName = read.urisByName
                    val boardFile = project.board
                    if (boardFile != null && !project.isEagle) {
                        boardUri = read.urisByName[boardFile.name]
                        writable = boardUri != null && FileWriter.canWrite(app, boardUri!!)
                    }
                    loadProjectInitial(project)
                } else {
                    LoadedPayload(
                        LoadedBoard.loadFabrication(FileReader.readAllUris(app, uris), name = label),
                        null,
                    )
                }
            }
            finishLoad(
                result = result,
                fileUri = boardUri,
                fileWritable = writable,
                project = foundProject,
                folderUri = null,
                fileUris = urisByName,
            )
        }
    }

    fun openTreeUri(treeUri: Uri, recordRecent: Boolean = true) {
        if (_uiState.value.unsavedEdits) {
            _uiState.update { it.copy(pendingAction = PendingAction.OpenTreeUri(treeUri)) }
            return
        }
        if (_uiState.value.isLoading || _uiState.value.isSaving) return

        takePersistablePermission(treeUri)
        val folderName = FileReader.treeName(app, treeUri)
        if (recordRecent) {
            val nextRecents = locationsStore.notePickedFolder(_uiState.value.locationsState.recents, treeUri, folderName)
            _uiState.update { it.copy(locationsState = it.locationsState.copy(recents = nextRecents)) }
        }
        startLoad(folderName)

        viewModelScope.launch {
            var foundProject: ProjectFiles? = null
            var boardUri: Uri? = null
            var writable = false
            var urisByName: Map<String, Uri> = emptyMap()

            val result = loadOnBackground {
                val read = FileReader.readProjectTreeWithUris(app, treeUri)
                val project = read?.let { ProjectFiles.from(it.files, folderName) }
                if (project != null) {
                    foundProject = project
                    urisByName = read.urisByName
                    val boardFile = project.board
                    if (boardFile != null && !project.isEagle) {
                        boardUri = read.urisByName[boardFile.name]
                        writable = boardUri != null && FileWriter.canWrite(app, boardUri!!)
                    }
                    loadProjectInitial(project)
                } else {
                    LoadedPayload(
                        LoadedBoard.loadFabrication(FileReader.readAllTree(app, treeUri), name = folderName),
                        null,
                    )
                }
            }
            finishLoad(
                result = result,
                fileUri = boardUri,
                fileWritable = writable,
                project = foundProject,
                folderUri = if (foundProject != null) treeUri else null,
                fileUris = urisByName,
            )
        }
    }

    fun openSample(sample: SampleBoard) {
        if (_uiState.value.unsavedEdits) {
            _uiState.update { it.copy(pendingAction = PendingAction.OpenSample(sample)) }
            return
        }
        if (_uiState.value.isLoading || _uiState.value.isSaving) return

        startLoad(sample.resource)

        viewModelScope.launch {
            var sampleProject: ProjectFiles? = null
            val result = loadOnBackground {
                val boardFileName = "${sample.resource}.kicad_pcb"
                val boardData = readSampleAsset(boardFileName)
                if (sample.hasRules) {
                    sampleProject = ProjectFiles(
                        name = sample.resource,
                        board = NamedFile(name = boardFileName, data = boardData),
                        schematic = emptyList(),
                        projectRules = "${sample.resource}.kicad_pro".let { NamedFile(it, readSampleAsset(it)) },
                        designRules = "${sample.resource}.kicad_dru".let { NamedFile(it, readSampleAsset(it)) },
                    )
                }
                if (sample.schematics.isEmpty()) {
                    val doc = BoardDocument.create(boardData)
                    val board = try {
                        LoadedBoard.load(doc, name = sample.resource, fileSize = boardData.size)
                    } catch (t: Throwable) {
                        doc.close()
                        throw t
                    }
                    LoadedPayload(board, doc)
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
                        LoadedPayload(
                            LoadedBoard.loadSchematic(schFiles, root = 0, name = sample.resource),
                            null,
                        )
                    } else {
                        val doc = BoardDocument.create(boardData)
                        val board = try {
                            LoadedBoard.load(doc, name = sample.resource, fileSize = boardData.size)
                        } catch (t: Throwable) {
                            doc.close()
                            throw t
                        }
                        LoadedPayload(board, doc)
                    }
                }
            }
            finishLoad(
                result = result,
                fileUri = null,
                fileWritable = false,
                project = sampleProject,
                folderUri = null,
                fileUris = emptyMap(),
            )
        }
    }

    private fun takePersistablePermission(uri: Uri) {
        val rw = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
        try {
            app.contentResolver.takePersistableUriPermission(uri, rw)
        } catch (_: SecurityException) {
            try {
                app.contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            } catch (_: SecurityException) {
                // Transient permission is still valid for this session.
            }
        }
    }

    private fun readSampleAsset(fileName: String): ByteArray {
        return try {
            app.assets.open("samples/$fileName").use { it.readBytes() }
        } catch (_: Exception) {
            throw NetloomException(app.tr("The sample file is missing from the app."))
        }
    }

    private fun loadProjectInitial(project: ProjectFiles): LoadedPayload {
        val boardFile = project.board
        return when {
            boardFile != null && project.isEagle ->
                LoadedPayload(LoadedBoard.loadBoard(boardFile.data, name = project.name), null)
            boardFile != null -> {
                val doc = BoardDocument.create(boardFile.data)
                val board = try {
                    LoadedBoard.load(doc, name = project.name, fileSize = boardFile.data.size)
                } catch (t: Throwable) {
                    doc.close()
                    throw t
                }
                // work on a project starts in the schematic: a board that nothing is on yet can wait
                if (board.isBlank && project.hasSchematic) {
                    board.close()
                    doc.close()
                    LoadedPayload(LoadedBoard.loadSchematic(project.schematicFiles, root = -1, name = project.name), null)
                } else {
                    LoadedPayload(board, doc)
                }
            }
            else ->
                LoadedPayload(LoadedBoard.loadSchematic(project.schematicFiles, root = -1, name = project.name), null)
        }
    }

    /**
     * Runs a board load on [Dispatchers.Default] and closes the native handles if the coroutine is
     * cancelled before ownership is handed to the main thread.
     */
    private suspend fun loadOnBackground(block: () -> LoadedPayload): Result<LoadedPayload> {
        val pending = AtomicReference<LoadedPayload?>(null)
        return try {
            val result = withContext(Dispatchers.Default) {
                try {
                    Result.success(block().also { pending.set(it) })
                } catch (e: CancellationException) {
                    throw e
                } catch (_: OutOfMemoryError) {
                    Result.failure(NetloomException(app.tr("Out of memory.")))
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }
            pending.set(null)
            result
        } finally {
            pending.getAndSet(null)?.close()
        }
    }

    /** Translates known native C++ fallback messages and JVM OOM errors to the active app locale. */
    private fun localizeError(error: Throwable, fallback: String): String {
        if (error is OutOfMemoryError) return app.tr("Out of memory.")
        val raw = error.message?.takeIf { it.isNotBlank() } ?: return fallback
        return when (raw) {
            "Out of memory." -> app.tr("Out of memory.")
            "No schematic file was found." -> app.tr("No schematic file was found.")
            "The files could not be opened." -> app.tr("The files could not be opened.")
            "The file could not be opened." -> app.tr("The file could not be opened.")
            "The sheet could not be opened." -> app.tr("The sheet could not be opened.")
            "The board could not be built." -> app.tr("The board could not be built.")
            "The edit could not be made." -> app.tr("The edit could not be made.")
            else -> raw
        }
    }

    /** Returns an error message when the board's vertex/index buffers exceed safe device memory. */
    private fun checkGraphicsMemory(board: LoadedBoard): String? {
        val am = app.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
        val memInfo = ActivityManager.MemoryInfo()
        val totalMem = if (am != null) {
            am.getMemoryInfo(memInfo)
            memInfo.totalMem
        } else {
            0L
        }
        val limit = if (totalMem > 0L) {
            minOf(Int.MAX_VALUE.toLong(), maxOf(256L * 1024L * 1024L, totalMem / 2L))
        } else {
            Int.MAX_VALUE.toLong()
        }
        val vBytes = board.vertexBytes
        val iBytes = board.indexBytes
        if (vBytes <= limit && iBytes <= limit && (vBytes + iBytes) <= limit) {
            return null
        }
        val vMB = ((vBytes + 1_048_575L) / 1_048_576L).toInt()
        val iMB = ((iBytes + 1_048_575L) / 1_048_576L).toInt()
        return app.tr(
            "The board is too large for this device's graphics memory (%lld MB vertices, %lld MB indices).",
            vMB,
            iMB,
        )
    }

    /** Called when the OpenGL ES renderer could not allocate or upload the board's GPU buffers. */
    fun handleRenderError(status: Int, vertexMB: Int, indexMB: Int) {
        val message = if (status == 1) {
            app.tr(
                "The board is too large for this device's graphics memory (%lld MB vertices, %lld MB indices).",
                vertexMB,
                indexMB,
            )
        } else {
            app.tr("Could not allocate graphics memory (the board may be too large).")
        }
        _uiState.update { it.copy(errorMessage = message) }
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

    private fun finishLoad(
        result: Result<LoadedPayload>,
        fileUri: Uri?,
        fileWritable: Boolean,
        project: ProjectFiles?,
        folderUri: Uri?,
        fileUris: Map<String, Uri>,
        sheetFile: NamedFile? = null,
        treeUri: Uri? = null,
        newContainer: ProjectContainer? = null,
    ) {
        result.onSuccess { payload ->
            val memError = checkGraphicsMemory(payload.board)
            if (memError != null) {
                newContainer?.removeFolder()
                payload.close()
                pendingPlacement = null
                pendingPartDemo = false
                pendingFlip = false
                pendingPanel = null
                pendingEditSheet = null
                pendingDemo = null
                pendingStackupEditor = false
                impedanceTarget = null
                _uiState.update { it.copy(isLoading = false, errorMessage = memError) }
                return
            }

            val oldBoard = _uiState.value.board
            val oldDocument = document
            val oldSchDocument = schDocument
            val oldParked = parkedView
            recovery.begin()
            replaceContainer(newContainer)
            parkedView = null
            projectFolderUri = folderUri
            projectTreeUri = treeUri
            partModels.close()
            // a folder that was picked itself comes as its tree only
            partModels = PartModels(treeUri ?: folderUri, if (treeUri != null) folderUri else folderUri?.let(SafTree::root))
            projectFileUris = fileUris
            schematicSource = when {
                sheetFile != null && fileUri != null ->
                    SchematicSource(listOf(sheetFile), mapOf(sheetFile.name to fileUri), fileWritable)
                project != null && project.hasSchematic && !project.isEagle ->
                    SchematicSource(
                        files = project.schematic,
                        uris = fileUris.filterKeys { name -> project.schematic.any { it.name == name } },
                        writable = false, // asked for when editing starts
                        pageFiles = project.pageFiles,
                    )
                else -> null
            }

            val applyFlip = pendingFlip && !payload.board.isSchematic
            val panel = pendingPanel
            val editSheet = pendingEditSheet
            val demo = pendingDemo
            val placement = pendingPlacement
            val partDemo = pendingPartDemo
            pendingFlip = false
            pendingPanel = null
            pendingEditSheet = null
            pendingDemo = null
            pendingPlacement = null
            pendingPartDemo = false

            val view = ParkedView(
                board = payload.board,
                document = payload.document,
                fileUri = if (payload.document != null) fileUri else null,
                fileWritable = if (payload.document != null) fileWritable else false,
                docState = payload.document?.state() ?: DocumentState(),
            )

            presentView(
                view = view,
                project = project,
                keepLayers = false,
                initialFlip = applyFlip,
                resetRules = true,
            )

            // Free old native handles only after the new state is published.
            if (oldBoard != null && oldBoard !== payload.board) {
                oldBoard.close()
            }
            if (oldDocument != null && oldDocument !== payload.document) {
                oldDocument.close()
            }
            oldSchDocument?.close()
            oldParked?.close()

            if (demo != null) {
                pendingEditSheet = editSheet
                if (demo == "gerber" && panel != null) {
                    // Gerber demo starts a second load; open the requested panel after it finishes.
                    pendingPanel = panel
                }
                runDemo(demo)
            } else if (editSheet != null) {
                pendingEditSheet = editSheet
            }

            // If no rebuild is in flight, open any requested edit sheet directly.
            val sheetToOpen = pendingEditSheet
            if (sheetToOpen != null && !_uiState.value.isRebuilding) {
                pendingEditSheet = null
                viewModelScope.launch {
                    delay(350L)
                    openEditSheet(sheetToOpen)
                }
            }

            if (panel != null && demo != "gerber") {
                viewModelScope.launch {
                    delay(350L)
                    openPanel(panel)
                }
            }
            if (placement != null) openPlacement(placement, demo = partDemo)
        }.onFailure { error ->
            pendingPlacement = null
            pendingPartDemo = false
            pendingFlip = false
            pendingPanel = null
            pendingEditSheet = null
            pendingDemo = null
            pendingStackupEditor = false
            impedanceTarget = null
            _uiState.update {
                it.copy(
                    isLoading = false,
                    errorMessage = localizeError(error, app.tr("The file could not be opened.")),
                )
            }
        }
    }

    private fun presentView(
        view: ParkedView,
        project: ProjectFiles?,
        keepLayers: Boolean,
        initialFlip: Boolean = false,
        resetRules: Boolean = false,
    ) {
        rebuildGeneration += 1
        drcRunGeneration += 1
        if (!keepLayers) {
            ercRunGeneration += 1
            openErcAfterRebuild = false
        }
        fabRunGeneration += 1
        abortZoneFill()
        fillZonesAfterRebuild = false
        boardEditDepth = view.boardEditDepth
        zonesCleanDepths = view.zonesCleanDepths.toMutableSet()
        pendingFabExportBytes = null
        pendingSchematicEdits.clear()
        focusAfterRebuild = false
        dropPcbPlan()
        document = view.document
        schDocument = view.schDocument
        fileUri = view.fileUri
        fileWritable = view.fileWritable

        if (resetRules) {
            val pro = if (project != null && !project.isEagle) project.projectRules else null
            val dru = if (project != null && !project.isEagle) project.designRules else null
            projectRules = pro?.data?.takeIf { it.isNotEmpty() }
            designRulesText = dru?.data?.takeIf { it.isNotEmpty() }
        }
        val nextProjectRulesName = if (resetRules) {
            if (projectRules != null) project?.projectRules?.let { ProjectFiles.lastPathComponent(it.name) } else null
        } else {
            _uiState.value.projectRulesName
        }
        val nextDesignRulesName = if (resetRules) {
            if (designRulesText != null) project?.designRules?.let { ProjectFiles.lastPathComponent(it.name) } else null
        } else {
            _uiState.value.designRulesSourceName
        }
        val nextDesignRulesFileName = when {
            project?.designRules != null -> ProjectFiles.lastPathComponent(project.designRules.name)
            project?.board != null -> "${ProjectFiles.fileStem(project.board.name)}.kicad_dru"
            view.fileUri != null -> "${ProjectFiles.fileStem(FileReader.displayName(app, view.fileUri))}.kicad_dru"
            else -> "${view.board.name}.kicad_dru"
        }
        val nextProjectRulesFileName = when {
            project?.projectRules != null -> ProjectFiles.lastPathComponent(project.projectRules.name)
            project?.board != null -> "${ProjectFiles.fileStem(project.board.name)}.kicad_pro"
            view.fileUri != null -> "${ProjectFiles.fileStem(FileReader.displayName(app, view.fileUri))}.kicad_pro"
            else -> "${view.board.name}.kicad_pro"
        }
        val nextCanSaveDesignRules = projectFolderUri != null &&
            project != null &&
            project.board != null &&
            !project.isEagle &&
            view.fileWritable &&
            view.board.kind == BoardKind.PCB

        _uiState.update { state ->
            val sameLayers = keepLayers && state.board?.slots?.size == view.board.slots.size
            val visible = if (sameLayers) {
                state.visibleSlots
            } else {
                view.board.slots.filter { it.defaultVisible }.map { it.id }.toSet()
            }
            val hidden = if (sameLayers) state.hiddenKinds else emptySet()
            val nextPanel = if (
                state.activePanel == ActivePanel.DRC ||
                state.activePanel == ActivePanel.FAB ||
                state.activePanel == ActivePanel.PDF ||
                state.activePanel == ActivePanel.BOM ||
                state.activePanel == ActivePanel.PAGE ||
                state.activePanel == ActivePanel.STEP ||
                state.activePanel == ActivePanel.BOARD_SETUP ||
                (!keepLayers && state.activePanel == ActivePanel.ERC)
            ) {
                null
            } else {
                state.activePanel
            }

            state.copy(
                board = view.board,
                boardGeneration = state.boardGeneration + 1,
                project = project,
                isLoading = false,
                visibleSlots = visible,
                hiddenKinds = hidden,
                flipped = initialFlip,
                fitToken = state.fitToken + 1,
                view3D = state.view3D && keepLayers,
                isFullScreen = state.isFullScreen && keepLayers,
                cursorText = null,
                selection = null,
                selectTool = false,
                multiSelection = emptyList(),
                selectRect = null,
                highlightWholeNet = false,
                measureMode = false,
                measureA = null,
                measureB = null,
                measureSnapA = false,
                measureSnapB = false,
                focusRequest = null,
                activePanel = nextPanel,
                editMode = false,
                hasDocument = view.document != null || view.schDocument != null,
                docState = view.docState,
                hasParkedUnsavedEdits = parkedView?.docState?.modified == true,
                canSaveInPlace = canWriteBack(view, project),
                parkedCanSaveInPlace = parkedView?.let { canWriteBack(it, project) } == true,
                hasSchematicSource = schematicSource != null,
                pcbUpdateShown = false,
                pcbUpdateRunning = false,
                pcbUpdate = null,
                pcbUpdateError = null,
                isRebuilding = false,
                dragPreview = null,
                activeEditSheet = null,
                drawTool = false,
                routeSettings = state.routeSettings.copy(slot = -1),
                routeHint = null,
                routeHintIsProblem = false,
                demoStroke = null,
                schematicWireTool = false,
                schematicWireHint = null,
                schematicPlaceTool = null,
                pendingSchematicLabel = null,
                schematicDialog = null,
                annotateSheetShown = false,
                zoneFillRunning = false,
                zoneFillProgress = 0f,
                zonesStale = boardEditDepth !in zonesCleanDepths,
                zoneDrawTool = false,
                zoneOutlinePoints = emptyList(),
                zoneSheetMode = null,
                textSheetMode = null,
                shapeSheetState = null,
                shapeDrawTool = null,
                shapeDrawPoints = emptyList(),
                drcReport = null,
                drcRunning = false,
                drcFocusId = null,
                drcBoardGeneration = -1,
                schematicGeneration = if (keepLayers) state.schematicGeneration else state.schematicGeneration + 1,
                ercReport = if (keepLayers) state.ercReport else null,
                ercRunning = if (keepLayers) state.ercRunning else false,
                ercFocusId = if (keepLayers) state.ercFocusId else null,
                ercSchematicGeneration = if (keepLayers) state.ercSchematicGeneration else -1,
                ercUsedProjectRules = if (keepLayers) state.ercUsedProjectRules else false,
                projectRulesName = nextProjectRulesName,
                designRulesSourceName = nextDesignRulesName,
                designRulesFileName = nextDesignRulesFileName,
                canSaveDesignRules = nextCanSaveDesignRules,
                projectRulesFileName = nextProjectRulesFileName,
                boardSetupPage = BoardSetupPage.CONSTRAINTS,
                boardSetupSeedPower = false,
                impedancePage = ImpedancePage.CALCULATOR,
                fabPackage = null,
                fabRunning = false,
                fabBoardGeneration = -1,
                fabExportRequest = null,
            )
        }

        watch(watchList())
        applyCrossProbe()
    }

    /** Whether "Save" can write [view] over the file or files it was opened from. */
    private fun canWriteBack(view: ParkedView, project: ProjectFiles?): Boolean = when {
        view.schDocument != null -> schematicSource?.writable == true
        view.document != null -> if (view.fileUri != null) view.fileWritable else addedBoard(project) != null
        else -> false
    }

    /** A board that was added to the project here: it has no file in the project folder yet. */
    private fun addedBoard(project: ProjectFiles?): String? =
        project?.takeIf { projectFolderUri != null && !it.isEagle }?.board?.name?.takeIf { projectFileUris[it] == null }

    // ---- Project view switching (Board <-> Schematic) ---------------------------------------

    /**
     * Switches between the board and the schematic of the open project; the other view (including
     * any unsaved board edits and undo history) is kept in [parkedView].
     */
    fun switchView() {
        val state = _uiState.value
        val current = state.board ?: return
        val project = state.project ?: return
        if (!state.canSwitchView) return
        pendingCross = crossSource(state, explicit = nextCrossExplicit)

        val parked = ParkedView(
            board = current,
            document = document,
            fileUri = fileUri,
            fileWritable = fileWritable,
            docState = state.docState,
            schDocument = schDocument,
            boardEditDepth = boardEditDepth,
            zonesCleanDepths = zonesCleanDepths.toSet(),
        )

        val other = parkedView
        if (other != null) {
            parkedView = parked
            presentView(other, project = project, keepLayers = false)
            continuePcbUpdate()
            return
        }

        val toSchematic = !current.isSchematic
        val boardUri = project.board?.let { projectFileUris[it.name] }
        startLoad(project.name)

        viewModelScope.launch {
            var writable = false
            val result = loadOnBackground {
                if (toSchematic) {
                    LoadedPayload(
                        LoadedBoard.loadSchematic(project.schematicFiles, root = -1, name = project.name),
                        null,
                    )
                } else {
                    val boardFile = project.board
                        ?: throw NetloomException(app.tr("The file could not be opened."))
                    if (project.isEagle) {
                        LoadedPayload(LoadedBoard.loadBoard(boardFile.data, name = project.name), null)
                    } else {
                        writable = boardUri != null && FileWriter.canWrite(app, boardUri)
                        val doc = BoardDocument.create(boardFile.data)
                        val loaded = try {
                            LoadedBoard.load(doc, name = project.name, fileSize = boardFile.data.size)
                        } catch (t: Throwable) {
                            doc.close()
                            throw t
                        }
                        LoadedPayload(loaded, doc)
                    }
                }
            }
            result.onSuccess { payload ->
                val memError = checkGraphicsMemory(payload.board)
                if (memError != null) {
                    payload.close()
                    _uiState.update { it.copy(isLoading = false, errorMessage = memError) }
                    return@launch
                }
                parkedView = parked
                val nextView = ParkedView(
                    board = payload.board,
                    document = payload.document,
                    fileUri = if (payload.document != null) boardUri else null,
                    fileWritable = if (payload.document != null) writable else false,
                    docState = payload.document?.state() ?: DocumentState(),
                )
                presentView(nextView, project = project, keepLayers = false)
                continuePcbUpdate()
            }.onFailure { error ->
                updatePcbAfterSwitch = false
                pendingCross = null
                _uiState.update {
                    it.copy(
                        isLoading = false,
                        errorMessage = localizeError(error, app.tr("The file could not be opened.")),
                    )
                }
            }
        }
    }

    // ---- Several items at once, flipping, the clipboard, cross-probing (week plan step 3) ---

    /** What a one-finger drag does while a group selection is possible. */
    private enum class GroupDrag { RECT, MOVE }

    private var groupDrag: GroupDrag? = null
    private var groupDragStart = PointD(0.0, 0.0)
    private var lastTapPoint: PointD? = null

    /** The selection to find in the other view of the project after [switchView]. */
    private data class CrossSource(
        val items: List<PickedItem>,
        val fromSchematic: Boolean,
        val sheet: Int,
        val explicit: Boolean,
    )

    private var pendingCross: CrossSource? = null

    fun toggleSelectTool() {
        setSelectTool(!_uiState.value.selectTool)
    }

    /** The select tool: a drag draws a selection rectangle, a tap adds or removes an item. */
    fun setSelectTool(enabled: Boolean) {
        val state = _uiState.value
        if (enabled == state.selectTool) return
        if (enabled && (!state.editMode || !state.canEdit)) return

        _uiState.update { s ->
            if (enabled) {
                s.copy(
                    selectTool = true,
                    drawTool = false,
                    zoneDrawTool = false,
                    zoneOutlinePoints = emptyList(),
                    shapeDrawTool = null,
                    shapeDrawPoints = emptyList(),
                    schematicWireTool = false,
                    schematicWireHint = null,
                    schematicPlaceTool = null,
                    pendingSchematicLabel = null,
                    schematicDialog = null,
                    measureMode = false,
                    activeEditSheet = null,
                    zoneSheetMode = null,
                    textSheetMode = null,
                    shapeSheetState = null,
                    multiSelection = s.multiSelection.ifEmpty { listOfNotNull(groupItemOf(s)) },
                )
            } else {
                s.copy(selectTool = false, selectRect = null)
            }
        }
    }

    /** The one item a group starts from: the item the edit bar works on. */
    private fun groupItemOf(state: BoardUiState): PickedItem? {
        if (state.isSchematicView) return state.schematicEditItem
        state.editFootprint?.let { return PickedItem.footprint(it) }
        val item = state.selection?.item ?: return null
        return item.takeIf {
            it.itemType == ItemType.TRACK || it.itemType == ItemType.ARC || it.itemType == ItemType.VIA ||
                it.itemType == ItemType.SHAPE || it.itemType == ItemType.TEXT || it.itemType == ItemType.ZONE
        }
    }

    /** The items a group action works on: the group, else the one selected item. */
    private fun groupItems(state: BoardUiState): List<PickedItem> =
        state.multiSelection.ifEmpty { listOfNotNull(groupItemOf(state)) }

    private fun sameItem(a: PickedItem, b: PickedItem): Boolean = a.type == b.type && a.index == b.index

    /** One item keeps the normal selection card and edit bar; several show the group bar. */
    private fun setGroup(board: LoadedBoard, items: List<PickedItem>) {
        when (items.size) {
            0 -> _uiState.update { it.copy(multiSelection = emptyList(), selection = null, highlightWholeNet = false) }
            1 -> {
                selectItem(board, items[0], items, tapPoint = null)
                _uiState.update { it.copy(multiSelection = items, highlightWholeNet = false) }
            }
            else -> _uiState.update {
                it.copy(multiSelection = items, selection = null, highlightWholeNet = false, activeEditSheet = null)
            }
        }
    }

    fun clearGroup() {
        _uiState.update { it.copy(multiSelection = emptyList(), selection = null, selectRect = null) }
    }

    private fun groupCandidates(state: BoardUiState, board: LoadedBoard, point: PointD, tolerance: Double): List<PickedItem> {
        val hits = board.pick(
            point = point,
            tolerance = tolerance,
            visible = visibilityBytes(board, state.visibleSlots),
            hiddenKinds = hiddenKindMask(state.hiddenKinds),
            flipped = if (state.isSchematicView) false else state.flipped,
        )
        return if (state.isSchematicView) schematicEditCandidates(hits) else editCandidates(hits)
    }

    /** A tap with the select tool adds the item under the finger to the group or takes it out. */
    private fun toggleGroupItem(state: BoardUiState, board: LoadedBoard, point: PointD, tolerance: Double) {
        val hit = groupCandidates(state, board, point, tolerance).firstOrNull() ?: return
        val current = groupItems(state)
        val next = if (current.any { sameItem(it, hit) }) current.filterNot { sameItem(it, hit) } else current + hit
        setGroup(board, next)
    }

    /** Called first by [dragCanBegin]: a drag on the group moves it, elsewhere the select tool draws a rectangle. */
    private fun groupDragCanBegin(state: BoardUiState, board: LoadedBoard, point: PointD, tolerance: Double): Boolean? {
        groupDrag = null
        if (!state.editMode || !state.canEdit || state.drawTool || state.zoneDrawTool || state.shapeDrawTool != null) {
            return null
        }
        val singleMovable = if (!state.isSchematicView && state.editFootprint == null && state.multiSelection.isEmpty()) {
            state.selection?.item?.takeIf { it.itemType == ItemType.TEXT || it.itemType == ItemType.SHAPE }
        } else {
            null
        }
        if (!state.selectTool && state.multiSelection.size < 2 && singleMovable == null) return null

        val group = if (singleMovable != null) listOf(singleMovable) else state.multiSelection
        if (group.size >= 2 || singleMovable != null || (state.selectTool && group.isNotEmpty())) {
            val hits = groupCandidates(state, board, point, tolerance)
            if (hits.any { h -> group.any { sameItem(it, h) } }) {
                groupDrag = GroupDrag.MOVE
                return true
            }
        }
        if (!state.selectTool) return null

        groupDrag = GroupDrag.RECT
        groupDragStart = point
        _uiState.update { it.copy(selectRect = SelectRect(point, point)) }
        return true
    }

    private fun groupStep(state: BoardUiState): Double =
        if (state.isSchematicView) SCHEMATIC_GRID else state.gridStep

    private fun snapGroupDelta(state: BoardUiState, raw: PointD): PointD {
        val step = groupStep(state)
        if (step <= 0.0) return raw
        return PointD(roundHalfAwayFromZero(raw.x / step) * step, roundHalfAwayFromZero(raw.y / step) * step)
    }

    /** [dragSnapped] while a group drag runs; null otherwise. */
    private fun groupDragSnapped(raw: PointD): PointD? {
        val state = _uiState.value
        return when (groupDrag) {
            GroupDrag.RECT -> {
                val end = PointD(groupDragStart.x + raw.x, groupDragStart.y + raw.y)
                _uiState.update { it.copy(selectRect = SelectRect(groupDragStart, end)) }
                PointD(0.0, 0.0)
            }
            GroupDrag.MOVE -> snapGroupDelta(state, raw)
            null -> null
        }
    }

    /** [dragEnded] while a group drag runs; null otherwise. */
    private fun groupDragEnded(raw: PointD): Boolean? {
        val mode = groupDrag ?: return null
        groupDrag = null
        val state = _uiState.value
        val board = state.board ?: return false

        if (mode == GroupDrag.RECT) {
            val rect = SelectRect(groupDragStart, PointD(groupDragStart.x + raw.x, groupDragStart.y + raw.y))
            _uiState.update { it.copy(selectRect = null) }
            val found = board.pickRect(
                a = rect.start,
                b = rect.end,
                inside = rect.inside,
                visible = visibilityBytes(board, state.visibleSlots),
                hiddenKinds = hiddenKindMask(state.hiddenKinds),
                flipped = if (state.isSchematicView) false else state.flipped,
            )
            val current = groupItems(state)
            val merged = (current + found).distinctBy { it.type to it.index }
            setGroup(board, merged)
            return false
        }

        val delta = snapGroupDelta(state, raw)
        if (hypot(delta.x, delta.y) <= 1e-6) return false
        val items = groupItems(state)
        if (items.isEmpty()) return false

        if (state.isSchematicView) {
            return performSchematic(Reselect.Items(items)) { b, doc ->
                SchematicEdit.move(doc, b, items.toIntArray(), delta.x, delta.y, drag = true)
            }
        }
        return if (perform(Reselect.Items(items)) { b, doc -> b.moveItems(items, delta.x, delta.y, doc) }) {
            _uiState.update { it.copy(dragPreview = delta) }
            true
        } else {
            false
        }
    }

    /** Rotates the group (or the selected item); the schematic always turns 90° counter-clockwise, as KiCad's R. */
    fun rotateGroup(degrees: Double = 90.0) {
        val state = _uiState.value
        val items = groupItems(state)
        if (items.isEmpty()) return
        if (state.isSchematicView) {
            performSchematic(Reselect.Items(items)) { b, doc -> SchematicEdit.rotateItems(doc, b, items.toIntArray()) }
            return
        }
        val board = state.board ?: return
        val centre = board.selectionCentre(items) ?: return
        perform(Reselect.Items(items)) { b, doc -> b.rotateItems(items, centre, degrees, doc) }
    }

    /** Flips the group (or the selected footprint) to the other side, as KiCad's F. */
    fun flipGroup() {
        val state = _uiState.value
        if (state.isSchematicView) return
        val items = groupItems(state)
        if (items.isEmpty()) return
        val board = state.board ?: return
        val centre = board.selectionCentre(items) ?: return
        val toBack = items.any { it.itemType == ItemType.FOOTPRINT && board.footprints.getOrNull(it.index)?.back == false }
        if (perform(Reselect.Items(items)) { b, doc -> b.flipItems(items, centre, doc) }) {
            showToast(if (toBack) app.tr("Moved to the back side") else app.tr("Moved to the front side"))
        }
    }

    /** Mirrors the schematic group: [vertical] = top and bottom (KiCad's X), else left and right (Y). */
    fun mirrorGroup(vertical: Boolean) {
        val state = _uiState.value
        if (!state.isSchematicView) return
        val items = groupItems(state)
        if (items.isEmpty()) return
        performSchematic(Reselect.Items(items)) { b, doc ->
            SchematicEdit.mirrorItems(doc, b, items.toIntArray(), mirrorX = vertical)
        }
    }

    fun deleteGroup() {
        val state = _uiState.value
        val items = groupItems(state)
        if (items.isEmpty()) return
        val deleted = if (state.isSchematicView) {
            performSchematic(Reselect.None) { b, doc -> SchematicEdit.delete(doc, b, items.toIntArray()) }
        } else {
            perform(Reselect.None) { b, doc -> b.deleteItems(items, doc) }
        }
        if (deleted) {
            _uiState.update { it.copy(multiSelection = emptyList(), selection = null) }
            showToast(app.tr("%lld items deleted", items.size), offersUndo = true)
        }
    }

    /** Copies the group as KiCad clipboard text, which KiCad can paste too. */
    fun copyGroup(): Boolean {
        val state = _uiState.value
        val board = state.board ?: return false
        val items = groupItems(state)
        if (items.isEmpty()) return false

        val text = try {
            if (state.isSchematicView) {
                val doc = schDocument ?: return false
                val centre = groupBounds(board, items)?.let { PointD(it.midX, (it.minY + it.maxY) / 2.0) }
                    ?: return false
                val anchor = snapGroupPoint(state, centre)
                SchematicEdit.copy(doc, board, items.toIntArray(), anchor.x, anchor.y)
            } else {
                val doc = document ?: return false
                val centre = board.selectionCentre(items) ?: return false
                board.copy(items, snapGroupPoint(state, centre), doc)
            }
        } catch (t: Throwable) {
            null
        }
        if (text.isNullOrEmpty()) {
            showToast(app.tr("These items cannot be copied."), isError = true)
            return false
        }

        val clipboard = app.getSystemService(ClipboardManager::class.java) ?: return false
        clipboard.setPrimaryClip(ClipData.newPlainText("KiCad", text))
        showToast(app.tr("%lld items copied", items.size))
        return true
    }

    fun cutGroup() {
        if (copyGroup()) {
            deleteGroup()
        }
    }

    /** Pastes KiCad clipboard text at the last tapped point (else the middle of the board); the pasted items become the group. */
    fun pasteClipboard() {
        val state = _uiState.value
        val board = state.board ?: return
        if (!state.editMode || !state.canEdit) return

        val clipboard = app.getSystemService(ClipboardManager::class.java)
        val text = clipboard?.primaryClip?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.coerceToText(app)?.toString()
        val kind = NativeCore.clipboardKind(text)
        val fits = if (state.isSchematicView) {
            kind == ClipboardKind.SCHEMATIC
        } else {
            kind == ClipboardKind.BOARD || kind == ClipboardKind.FOOTPRINT
        }
        if (text == null || !fits) {
            showToast(
                if (state.isSchematicView) {
                    app.tr("The clipboard holds no schematic items.")
                } else {
                    app.tr("The clipboard holds no board items.")
                },
                isError = true,
            )
            return
        }

        val bounds = board.bounds
        val at = snapGroupPoint(state, lastTapPoint ?: PointD(bounds.midX, (bounds.minY + bounds.maxY) / 2.0))
        var first = -1
        val pasted = if (state.isSchematicView) {
            performSchematic(Reselect.None) { b, doc -> first = SchematicEdit.paste(doc, b, text, at.x, at.y) }
        } else {
            perform(Reselect.None) { b, doc -> first = b.paste(text, at, doc) }
        }
        if (pasted && first >= 0) {
            pendingGroupSince = first
        }
    }

    /** Document position of the first pasted item, to select the pasted items after the rebuild. */
    private var pendingGroupSince: Int? = null

    private fun snapGroupPoint(state: BoardUiState, p: PointD): PointD {
        val step = groupStep(state)
        if (step <= 0.0) return p
        return PointD(roundHalfAwayFromZero(p.x / step) * step, roundHalfAwayFromZero(p.y / step) * step)
    }

    private fun groupBounds(board: LoadedBoard, items: List<PickedItem>): BoardBounds? {
        var out: BoardBounds? = null
        for (item in items) {
            val b = board.boundsOf(item, wholeNet = false) ?: continue
            out = out?.let {
                BoardBounds(minOf(it.minX, b.minX), minOf(it.minY, b.minY), maxOf(it.maxX, b.maxX), maxOf(it.maxY, b.maxY))
            } ?: b
        }
        return out
    }

    fun focusOnGroupNow() {
        focusOnGroup()
    }

    private fun focusOnGroup() {
        val state = _uiState.value
        val board = state.board ?: return
        val bounds = groupBounds(board, groupItems(state)) ?: return
        focus(bounds, minSize = 3.0, reserveRight = true)
    }

    /** The group after a rebuild: the same items, or the pasted ones. */
    private fun restoreGroup(reselect: Reselect, loaded: LoadedBoard): List<PickedItem> {
        val since = pendingGroupSince
        pendingGroupSince = null
        if (since != null) return loaded.itemsSince(since)
        return when (reselect) {
            is Reselect.Items -> reselect.items.takeIf { it.size >= 2 }.orEmpty()
            else -> emptyList()
        }
    }

    /** Flips the selected footprint to the other side (KiCad's F). */
    fun flipFootprint() {
        flipGroup()
    }

    // ---- Cross-probing: the same part in the schematic, on the board and in 3D -------------

    private fun crossSource(state: BoardUiState, explicit: Boolean): CrossSource? {
        val board = state.board ?: return null
        val items = state.multiSelection.ifEmpty { listOfNotNull(state.selection?.item) }
        if (items.isEmpty()) return null
        return CrossSource(items, board.isSchematic, board.sheetIndex, explicit)
    }

    /** Board footprints of the symbols (or their pins) of a schematic selection. */
    private fun crossFootprints(source: CrossSource, pcb: LoadedBoard, sch: LoadedBoard): List<Int> =
        source.items.mapNotNull { item ->
            when (item.itemType) {
                ItemType.SCH_SYMBOL -> item.index
                ItemType.SCH_PIN -> item.footprint.takeIf { it >= 0 }
                else -> null
            }
        }.distinct().mapNotNull { pcb.crossFootprint(sch, source.sheet, it) }.distinct()

    /** Schematic symbols (sheet, index) of the footprints of a board selection. */
    private fun crossSymbolsOf(source: CrossSource, pcb: LoadedBoard, sch: LoadedBoard): List<Pair<Int, Int>> =
        source.items.mapNotNull { item ->
            if (item.itemType == ItemType.FOOTPRINT) item.index else item.footprint.takeIf { it >= 0 }
        }.distinct().flatMap { pcb.crossSymbols(sch, it) }.distinct()

    /** The next [switchView] comes from "Show on board" / "Show in schematic": say so when nothing matches. */
    private var nextCrossExplicit = false

    /** "Show on board" / "Show in schematic": the other view with the same part selected. */
    fun showInOtherView() {
        if (!_uiState.value.canShowInOtherView) return
        nextCrossExplicit = true
        switchView()
        nextCrossExplicit = false
    }

    /** Selects in the view just shown what was selected in the other one. */
    private fun applyCrossProbe() {
        val source = pendingCross ?: return
        pendingCross = null
        val state = _uiState.value
        val board = state.board ?: return
        val other = parkedView?.board ?: return
        if (board.isSchematic == source.fromSchematic) return

        if (!board.isSchematic) {
            val items = crossFootprints(source, board, other)
                .filter { it in board.footprints.indices }
                .map { PickedItem.footprint(it) }
            if (items.isEmpty()) {
                if (source.explicit) showToast(app.tr("No matching part in the other view."), isError = true)
                return
            }
            setGroup(board, items)
            if (items.size == 1) focusOnSelection() else focusOnGroup()
            return
        }

        val symbols = crossSymbolsOf(source, other, board)
        if (symbols.isEmpty()) {
            if (source.explicit) showToast(app.tr("No matching part in the other view."), isError = true)
            return
        }
        val sheet = if (symbols.any { it.first == board.sheetIndex }) board.sheetIndex else symbols.first().first
        val here = symbols.filter { it.first == sheet }.map { it.second }
        if (sheet == board.sheetIndex) {
            setGroup(board, here.map { PickedItem.symbol(it) })
            if (here.size == 1) focusOnSelection() else focusOnGroup()
        } else {
            openSheet(sheet, SheetFollowUp.SelectSymbol(here.first()))
        }
    }

    /** A tap in the 3D view: the part's footprint becomes the selection (-1 clears it). */
    fun pick3D(footprint: Int) {
        val board = _uiState.value.board ?: return
        if (footprint < 0 || footprint !in board.footprints.indices) {
            _uiState.update { it.copy(selection = null, multiSelection = emptyList()) }
            return
        }
        val item = PickedItem.footprint(footprint)
        selectItem(board, item, listOf(item), tapPoint = null)
        _uiState.update { it.copy(multiSelection = emptyList(), highlightWholeNet = false) }
    }

    // ---- Pending action dialogs (never lose edits) ------------------------------------------

    /** Back to the start screen. What belongs to the app and not to the project stays as it is. */
    fun closeProject() {
        val state = _uiState.value
        val board = state.board ?: return
        if (state.isLoading || state.isSaving) return
        if (state.unsavedEdits) {
            _uiState.update { it.copy(pendingAction = PendingAction.CloseProject) }
            return
        }

        rebuildGeneration += 1
        drcRunGeneration += 1
        ercRunGeneration += 1
        openErcAfterRebuild = false
        fabRunGeneration += 1
        abortZoneFill()
        fillZonesAfterRebuild = false
        boardEditDepth = 0
        zonesCleanDepths = mutableSetOf(0)
        pendingFabExportBytes = null
        pendingSchematicEdits.clear()
        focusAfterRebuild = false
        dropPcbPlan()
        val oldDocument = document
        val oldSchDocument = schDocument
        val oldParked = parkedView
        document = null
        schDocument = null
        parkedView = null
        recovery.drop()
        recovery.begin()
        replaceContainer(null)
        schematicSource = null
        fileUri = null
        fileWritable = false
        projectFolderUri = null
        projectTreeUri = null
        partModels.close()
        partModels = PartModels(null, null)
        projectFileUris = emptyMap()
        projectRules = null
        designRulesText = null

        _uiState.update {
            BoardUiState(
                boardGeneration = it.boardGeneration + 1,
                fitToken = it.fitToken,
                gridStep = it.gridStep,
                fingerDrawing = it.fingerDrawing,
                lastLabelKind = it.lastLabelKind,
                lastLabelAngle = it.lastLabelAngle,
                lastAnnotateOrder = it.lastAnnotateOrder,
                lastAnnotateReset = it.lastAnnotateReset,
                routeSettings = it.routeSettings.copy(slot = -1),
                fabUseAuxOrigin = it.fabUseAuxOrigin,
                fabPreset = it.fabPreset,
                toast = it.toast,
                libraries = it.libraries,
                browser = it.browser,
                locationsState = it.locationsState,
                recoverable = it.recoverable,
            )
        }
        watch(emptyList())
        lookForRecovery()

        // Free the native handles only after the new state is published.
        board.close()
        oldDocument?.close()
        oldSchDocument?.close()
        oldParked?.close()
    }

    /** One step of the system's back key; only the start screen with nothing open leaves the app. */
    fun goBack() {
        val state = _uiState.value
        val board = state.board
        when {
            state.isFullScreen -> exitFullScreen()
            state.zoneFillRunning -> cancelZoneFill()
            state.annotateSheetShown -> dismissAnnotateSheet()
            state.pendingSchematicLabel != null -> dismissSchematicLabel()
            state.pcbUpdateShown -> closePcbUpdate()
            state.activeEditSheet != null -> closeEditSheet()
            state.activePanel == ActivePanel.IMPEDANCE && state.impedancePage != ImpedancePage.CALCULATOR ->
                openImpedancePage(ImpedancePage.CALCULATOR)
            state.activePanel != null -> closePanel()
            state.show3D -> setView3D(false)
            state.zoneDrawTool -> cancelZoneDraw()
            state.shapeDrawTool != null -> cancelShapeDraw()
            state.drawTool -> setDrawTool(false)
            state.schematicWireTool -> setSchematicWireTool(false)
            state.schematicPlaceTool != null -> setSchematicPlaceTool(null)
            state.selection != null -> clearSelection()
            state.measureMode -> setMeasureMode(false)
            state.editMode -> setEditMode(false)
            board != null && board.isSchematic && (board.currentSheet?.parent ?: -1) >= 0 ->
                openSheet(board.currentSheet?.parent ?: 0)
            else -> closeProject()
        }
    }

    fun cancelPendingAction() {
        pendingActionAfterSave = null
        _uiState.update { it.copy(pendingAction = null) }
    }

    fun discardAndContinue() {
        val state = _uiState.value
        val action = state.pendingAction ?: return
        if (state.isLoading || state.isSaving) return
        pendingActionAfterSave = null

        recovery.drop()
        // Clear modified flags so the action proceeds; handles are closed when replaced.
        parkedView?.close()
        parkedView = null

        _uiState.update {
            it.copy(
                pendingAction = null,
                docState = it.docState.copy(modified = false),
                hasParkedUnsavedEdits = false,
                containerPending = false,
            )
        }

        executePendingAction(action)
    }

    fun saveAndContinue() {
        val state = _uiState.value
        val action = state.pendingAction ?: return
        pendingActionAfterSave = action
        _uiState.update { it.copy(pendingAction = null) }

        saveNextUnsaved()
    }

    /**
     * Saves the view on screen, then the parked one; runs the waiting action once nothing is unsaved.
     * Called again after each successful save.
     */
    private fun saveNextUnsaved() {
        val parked = parkedView
        when {
            _uiState.value.docState.modified -> save(overwrite = false)
            parked != null && parked.docState.modified -> saveParked(parked, overwrite = false)
            _uiState.value.containerPending -> askForProjectFile()
            else -> {
                val next = pendingActionAfterSave
                pendingActionAfterSave = null
                if (next != null) executePendingAction(next)
                return
            }
        }
        // A save that could not start must not leave the action waiting for a later one.
        val now = _uiState.value
        if (!now.isSaving && now.saveAsRequest == null && now.saveFolderRequest == null && now.externalChange == null) {
            pendingActionAfterSave = null
        }
    }

    private fun executePendingAction(action: PendingAction) {
        when (action) {
            is PendingAction.OpenUri -> openUri(action.uri)
            is PendingAction.OpenUris -> openUris(action.uris)
            is PendingAction.OpenTreeUri -> openTreeUri(action.treeUri)
            is PendingAction.OpenLocationProject -> {
                if (action.recentEntry != null && action.recentLocation != null) {
                    openLocationProject(action.recentEntry, action.recentLocation)
                } else {
                    openLocationProject(action.treeUri, action.folderUri, action.displayName)
                }
            }
            is PendingAction.OpenSample -> openSample(action.sample)
            is PendingAction.OpenGerber -> openGerberZip(action.name, action.zipBytes)
            is PendingAction.NewProject -> newProject(action.name)
            is PendingAction.NewBoard -> newBoard(action.name, action.layers, action.width, action.height)
            PendingAction.CloseProject -> closeProject()
        }
    }

    // ---- Schematic sheets -------------------------------------------------------------------

    fun openSheet(index: Int, followUp: SheetFollowUp = SheetFollowUp.None) {
        val state = _uiState.value
        val current = state.board ?: return
        if (!current.isSchematic || index !in current.sheets.indices) return
        if (state.isLoading || state.isRebuilding || state.isSaving) return

        if (index == current.sheetIndex) {
            runFollowUp(followUp)
            return
        }

        if (state.annotateSheetShown) {
            dismissAnnotateSheet()
        }

        val sheetTitle = current.sheets[index].displayTitle(app.tr("Root sheet"))
        startLoad(sheetTitle)

        val schDoc = schDocument
        val editing = state.editMode

        viewModelScope.launch {
            val result = loadOnBackground {
                val sheet = if (schDoc != null) {
                    LoadedBoard.load(schDoc, sheet = index, name = current.name, fileSize = current.fileSize)
                } else {
                    current.openSheet(index)
                }
                LoadedPayload(sheet, null)
            }
            result.onSuccess { payload ->
                val view = ParkedView(
                    board = payload.board,
                    document = null,
                    fileUri = null,
                    fileWritable = false,
                    docState = schDoc?.state() ?: DocumentState(),
                    schDocument = schDoc,
                )
                presentView(view, project = _uiState.value.project, keepLayers = true)
                if (current !== payload.board && current !== parkedView?.board) {
                    current.close()
                }
                if (editing && schDoc != null) {
                    setEditMode(true)
                }
                runFollowUp(followUp)
            }.onFailure { error ->
                _uiState.update { it.copy(isLoading = false) }
                showToast(
                    localizeError(error, app.tr("The sheet could not be opened.")),
                    isError = true,
                )
            }
        }
    }

    private fun runFollowUp(followUp: SheetFollowUp) {
        when (followUp) {
            SheetFollowUp.None -> Unit
            is SheetFollowUp.SelectNet -> selectNet(followUp.net)
            is SheetFollowUp.SelectSymbol -> selectFootprint(followUp.index)
            is SheetFollowUp.FocusErc -> applyErcFocus(followUp.entry)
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

    fun showBomPart(part: BomPart) {
        openSheet(part.sheet, SheetFollowUp.SelectSymbol(part.symbol))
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

    // ---- Panels, edit sheets, dialogs and toasts --------------------------------------------

    fun openPanel(panel: ActivePanel) {
        val state = _uiState.value
        if ((panel == ActivePanel.DRC || panel == ActivePanel.FAB) && (state.board == null || state.isViewOnly)) {
            return
        }
        if (panel == ActivePanel.BOARD_SETUP && !state.canOpenBoardSetup) {
            return
        }
        if (panel == ActivePanel.PDF && !state.canMakePdf) {
            return
        }
        if (panel == ActivePanel.PAGE && !state.canSetPage) {
            return
        }
        if (panel == ActivePanel.STEP && !state.canMakeStep) {
            return
        }
        if (panel == ActivePanel.PROJECT_FILE && !state.canMakeProjectFile) {
            return
        }
        if ((panel == ActivePanel.ERC || panel == ActivePanel.BOM) && !state.isSchematicView) {
            return
        }
        closePcbUpdate()
        val page = if (panel == ActivePanel.IMPEDANCE) initialImpedancePage(state) else ImpedancePage.CALCULATOR
        _uiState.update {
            it.copy(
                activePanel = panel,
                activeEditSheet = null,
                zoneSheetMode = null,
                impedancePage = page,
                boardSetupSeedPower = false,
            )
        }
        triggerPanelWork(panel)
    }

    // ---- Page settings ------------------------------------------------------------------------

    /** The page of a board or schematic; a schematic becomes a document first. */
    fun openPageSettings() {
        val state = _uiState.value
        if (!state.canSetPage || state.isLoading || state.isRebuilding) return
        if (state.isSchematicView && schDocument == null) {
            openPageAfterEditing = true
            setEditMode(true)
            return
        }
        state.board?.let(::attachProject)
        setEditMode(true)
        openPanel(ActivePanel.PAGE)
    }

    /** Files of the schematic, for "every sheet"; 1 for a board. */
    fun pageSheetCount(): Int = if (_uiState.value.isSchematicView) schDocument?.fileCount ?: 1 else 1

    /** The border and title block of a board's pages come from its project. */
    fun attachProject(board: LoadedBoard) {
        if (board.kind != BoardKind.PCB) return
        val state = _uiState.value
        val project = state.project
        val rules = projectRules?.let { NamedFile(project?.projectRules?.name ?: state.projectRulesFileName, it) }
        val stem = project?.board?.name ?: "${ProjectFiles.fileStem(state.projectRulesFileName)}.kicad_pcb"
        board.setProject(listOfNotNull(rules ?: project?.projectRules) + project?.drawingSheets.orEmpty(), stem)
    }

    /** One undo step; [everySheet]: what is changed here is changed on the other sheets too. */
    fun setPage(page: PageSettings, everySheet: Boolean) {
        val done = if (_uiState.value.isSchematicView) {
            performSchematic(Reselect.None) { board, doc -> SchematicEdit.setPage(doc, board, page, everySheet) }
        } else {
            perform(Reselect.None, keepsZones = true) { board, doc -> board.setPage(page, doc) }
        }
        // a size KiCad does not take keeps the panel open, with the reason
        if (done) closePanel()
    }

    fun openBoardSetup(page: BoardSetupPage = BoardSetupPage.CONSTRAINTS) {
        if (!_uiState.value.canOpenBoardSetup) return
        closePcbUpdate()
        _uiState.update {
            it.copy(
                activePanel = ActivePanel.BOARD_SETUP,
                activeEditSheet = null,
                zoneSheetMode = null,
                boardSetupPage = page,
                boardSetupSeedPower = false,
            )
        }
    }

    fun setBoardSetupPage(page: BoardSetupPage) {
        _uiState.update { it.copy(boardSetupPage = page) }
    }

    fun togglePanel(panel: ActivePanel) {
        val state = _uiState.value
        val opening = state.activePanel != panel
        if (opening && panel == ActivePanel.PAGE) {
            openPageSettings()
            return
        }
        if (opening && (panel == ActivePanel.DRC || panel == ActivePanel.FAB) &&
            (state.board == null || state.isViewOnly)
        ) {
            return
        }
        if (opening && panel == ActivePanel.BOARD_SETUP && !state.canOpenBoardSetup) {
            return
        }
        if (opening && panel == ActivePanel.PDF && !state.canMakePdf) {
            return
        }
        if (opening && panel == ActivePanel.STEP && !state.canMakeStep) {
            return
        }
        if (opening && panel == ActivePanel.PROJECT_FILE && !state.canMakeProjectFile) {
            return
        }
        if (opening && (panel == ActivePanel.ERC || panel == ActivePanel.BOM) && !state.isSchematicView) {
            return
        }
        closePcbUpdate()
        val page = if (opening && panel == ActivePanel.IMPEDANCE) {
            initialImpedancePage(state)
        } else {
            ImpedancePage.CALCULATOR
        }
        if (!opening && panel == ActivePanel.IMPEDANCE) {
            impedanceTarget = null
            pendingStackupEditor = false
        }
        _uiState.update {
            it.copy(
                activePanel = if (opening) panel else null,
                activeEditSheet = null,
                zoneSheetMode = null,
                impedancePage = page,
                boardSetupSeedPower = false,
            )
        }
        if (opening) {
            triggerPanelWork(panel)
        }
    }

    private fun initialImpedancePage(state: BoardUiState): ImpedancePage {
        val openStackup = pendingStackupEditor
        pendingStackupEditor = false
        if (state.canEditStackup && openStackup) {
            return ImpedancePage.STACKUP_EDITOR
        }
        if (state.board?.kind == BoardKind.PCB && impedanceTarget != null) {
            return ImpedancePage.NET_CLASSES
        }
        return ImpedancePage.CALCULATOR
    }

    fun consumeImpedanceTarget() {
        impedanceTarget = null
    }

    fun openImpedancePage(page: ImpedancePage) {
        if (page == ImpedancePage.STACKUP_EDITOR && !_uiState.value.canEditStackup) return
        if (page == ImpedancePage.NET_CLASSES && _uiState.value.board?.kind != BoardKind.PCB) return
        if (page == ImpedancePage.CALCULATOR) {
            impedanceTarget = null
        }
        _uiState.update { it.copy(activePanel = ActivePanel.IMPEDANCE, impedancePage = page) }
    }

    private fun triggerPanelWork(panel: ActivePanel) {
        val state = _uiState.value
        when (panel) {
            ActivePanel.DRC -> {
                if (state.drcReport == null || state.drcStale) {
                    runDRC()
                }
            }
            ActivePanel.ERC -> {
                if (state.ercReport == null || state.ercStale) {
                    runErc()
                }
            }
            ActivePanel.FAB -> {
                if (state.fabPackage == null || state.fabStale) {
                    makeFabrication()
                }
            }
            else -> Unit
        }
    }

    fun closePanel() {
        impedanceTarget = null
        pendingStackupEditor = false
        _uiState.update {
            it.copy(
                activePanel = null,
                impedancePage = ImpedancePage.CALCULATOR,
                boardSetupSeedPower = false,
            )
        }
    }

    fun openEditSheet(sheet: EditSheet) {
        if (sheet == EditSheet.ZONE_PROPERTIES) {
            openZoneProperties()
            return
        }
        if (sheet == EditSheet.TEXT_PROPERTIES) {
            openTextProperties()
            return
        }
        if (sheet == EditSheet.SHAPE_PROPERTIES) {
            openShapeProperties()
            return
        }
        closePcbUpdate()
        _uiState.update {
            it.copy(
                activeEditSheet = sheet,
                zoneSheetMode = null,
                textSheetMode = null,
                shapeSheetState = null,
                activePanel = null,
                impedancePage = ImpedancePage.CALCULATOR,
            )
        }
    }

    fun closeEditSheet() {
        _uiState.update {
            it.copy(
                activeEditSheet = null,
                zoneSheetMode = null,
                textSheetMode = null,
                shapeSheetState = null,
            )
        }
    }

    fun clearError() {
        _uiState.update { it.copy(errorMessage = null) }
    }

    fun showToast(text: String, isError: Boolean = false, offersUndo: Boolean = false) {
        toastCounter += 1
        val id = toastCounter
        _uiState.update { it.copy(toast = Toast(id = id, text = text, isError = isError, offersUndo = offersUndo)) }
        toastJob?.cancel()
        toastJob = viewModelScope.launch {
            delay(if (isError) 5_000L else 3_000L)
            _uiState.update { state ->
                if (state.toast?.id == id) state.copy(toast = null) else state
            }
        }
    }

    fun dismissToast() {
        toastJob?.cancel()
        toastJob = null
        _uiState.update { it.copy(toast = null) }
    }

    // ---- View state & layer visibility ------------------------------------------------------

    fun requestFit() {
        _uiState.update { it.copy(fitToken = it.fitToken + 1) }
    }

    /** Toggles full-screen viewing; entering full screen cancels active draw and measure tools. */
    fun toggleFullScreen() {
        val state = _uiState.value
        if (state.isFullScreen) {
            exitFullScreen()
            return
        }
        if (state.board == null) return
        if (state.zoneDrawTool) cancelZoneDraw()
        if (state.shapeDrawTool != null) cancelShapeDraw()
        if (state.drawTool) setDrawTool(false)
        if (state.schematicWireTool) setSchematicWireTool(false)
        if (state.schematicPlaceTool != null || state.pendingSchematicLabel != null) setSchematicPlaceTool(null)
        if (state.annotateSheetShown) dismissAnnotateSheet()
        if (state.measureMode || state.measureA != null) setMeasureMode(false)
        _uiState.update { it.copy(isFullScreen = true) }
    }

    /** Leaves full-screen viewing mode if active. */
    fun exitFullScreen() {
        _uiState.update { if (it.isFullScreen) it.copy(isFullScreen = false) else it }
    }

    /** [board] in 3D; slow, for a background thread. */
    fun buildScene(board: LoadedBoard): BoardScene? = BoardScene.build(getApplication(), board, partModels)

    fun setView3D(enabled: Boolean) {
        _uiState.update {
            if (enabled) {
                it.copy(
                    view3D = true,
                    selection = null,
                    measureMode = false,
                    drawTool = false,
                    zoneDrawTool = false,
                    zoneOutlinePoints = emptyList(),
                    shapeDrawTool = null,
                    shapeDrawPoints = emptyList(),
                    schematicWireTool = false,
                    schematicWireHint = null,
                    schematicPlaceTool = null,
                    pendingSchematicLabel = null,
                    schematicDialog = null,
                    annotateSheetShown = false,
                    demoStroke = null,
                    activePanel = null,
                )
            } else {
                it.copy(view3D = false)
            }
        }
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
        lastTapPoint = point

        if (state.selectTool && state.editMode) {
            toggleGroupItem(state, board, point, tolerance)
            return
        }
        if (state.multiSelection.isNotEmpty()) {
            _uiState.update { it.copy(multiSelection = emptyList()) }
        }

        if (state.measureMode) {
            measureTap(board, point, tolerance)
            return
        }

        if (state.zoneDrawTool && !state.isSchematicView) {
            addZoneCorner(point)
            return
        }

        if (state.shapeDrawTool != null && !state.isSchematicView) {
            addShapePoint(point)
            return
        }

        if (state.schematicWireTool && state.isSchematicView) {
            return
        }

        val placeTool = state.schematicPlaceTool
        if (placeTool != null && state.isSchematicView) {
            handleSchematicPlaceTap(board, point, tolerance, placeTool)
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
                _uiState.update { it.copy(selection = nextSel, activeEditSheet = null) }
                return
            }
        }

        var hits = board.pick(
            point = point,
            tolerance = tolerance,
            visible = visibilityBytes(board, state.visibleSlots),
            hiddenKinds = hiddenKindMask(state.hiddenKinds),
            flipped = state.flipped,
        )

        if (state.editMode) {
            hits = if (state.isSchematicView) schematicEditCandidates(hits) else editCandidates(hits)
        }

        val first = hits.firstOrNull()
        if (first == null) {
            _uiState.update { it.copy(selection = null, activeEditSheet = null) }
            return
        }

        selectItem(board, first, hits, point)
        if (_uiState.value.activeEditSheet != null) {
            _uiState.update { it.copy(activeEditSheet = null) }
        }
    }

    /** In edit mode a pad or footprint text stands for its footprint. */
    private fun editCandidates(hits: List<PickedItem>): List<PickedItem> {
        val out = ArrayList<PickedItem>(hits.size)
        for (h in hits) {
            val item = if (h.footprint >= 0 && h.itemType != ItemType.FOOTPRINT) {
                PickedItem.footprint(h.footprint)
            } else {
                h
            }
            if (out.none { it.type == item.type && it.index == item.index }) {
                out.add(item)
            }
        }
        return out
    }

    private fun promoteSelectionForEditing() {
        val state = _uiState.value
        val board = state.board ?: return
        val sel = state.selection ?: return
        if (!state.editMode || state.isSchematicView) return
        if (sel.item.itemType == ItemType.FOOTPRINT || sel.item.footprint < 0) return

        val item = PickedItem.footprint(sel.item.footprint)
        val promoted = Selection(
            item = item,
            info = board.describe(item),
            netInfo = null,
            candidates = editCandidates(sel.candidates),
            candidateIndex = 0,
            tapPoint = sel.tapPoint,
        )
        _uiState.update { it.copy(selection = promoted, highlightWholeNet = false) }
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
        _uiState.update {
            it.copy(
                selection = sel,
                schematicWireTool = false,
                schematicWireHint = null,
                schematicPlaceTool = null,
                pendingSchematicLabel = null,
                schematicDialog = null,
                annotateSheetShown = false,
                demoStroke = null,
            )
        }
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
        _uiState.update { it.copy(selection = nextSel, activeEditSheet = null) }
    }

    fun toggleHighlightWholeNet() {
        _uiState.update { it.copy(highlightWholeNet = !it.highlightWholeNet) }
    }

    fun clearSelection() {
        _uiState.update { it.copy(selection = null, highlightWholeNet = false, activeEditSheet = null) }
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
            it.copy(focusRequest = FocusRequest(expanded, focusCounter, reserveRight), view3D = false)
        }
    }

    // ---- Measuring --------------------------------------------------------------------------

    fun toggleMeasureMode() {
        setMeasureMode(!_uiState.value.measureMode)
    }

    fun setMeasureMode(enabled: Boolean) {
        _uiState.update { state ->
            if (enabled) {
                state.copy(
                    measureMode = true,
                    view3D = false,
                    editMode = false,
                    drawTool = false,
                    zoneDrawTool = false,
                    zoneOutlinePoints = emptyList(),
                    shapeDrawTool = null,
                    shapeDrawPoints = emptyList(),
                    activeEditSheet = null,
                    zoneSheetMode = null,
                    textSheetMode = null,
                    shapeSheetState = null,
                    routeHint = null,
                    routeHintIsProblem = false,
                    demoStroke = null,
                    schematicWireTool = false,
                    schematicWireHint = null,
                    schematicPlaceTool = null,
                    pendingSchematicLabel = null,
                    schematicDialog = null,
                    annotateSheetShown = false,
                )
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

    // ---- Editing (Phase 2) ------------------------------------------------------------------

    fun toggleEditMode() {
        setEditMode(!_uiState.value.editMode)
    }

    fun setEditMode(enabled: Boolean) {
        val state = _uiState.value
        if (enabled == state.editMode) return
        if (enabled) {
            if (state.isSchematicView) {
                if (!state.canEditSchematic) return
                if (schDocument == null) {
                    beginSchematicEditing() // edits need the schematic's files as a document
                    return
                }
            } else if (state.isViewOnly || document == null) {
                return
            }
        }

        _uiState.update { s ->
            if (enabled) {
                s.copy(
                    editMode = true,
                    view3D = false,
                    measureMode = false,
                    measureA = null,
                    measureB = null,
                    measureSnapA = false,
                    measureSnapB = false,
                )
            } else {
                s.copy(
                    editMode = false,
                    selectTool = false,
                    multiSelection = emptyList(),
                    selectRect = null,
                    drawTool = false,
                    zoneDrawTool = false,
                    zoneOutlinePoints = emptyList(),
                    shapeDrawTool = null,
                    shapeDrawPoints = emptyList(),
                    activeEditSheet = null,
                    zoneSheetMode = null,
                    textSheetMode = null,
                    shapeSheetState = null,
                    routeHint = null,
                    routeHintIsProblem = false,
                    demoStroke = null,
                    schematicWireTool = false,
                    schematicWireHint = null,
                    schematicPlaceTool = null,
                    pendingSchematicLabel = null,
                    schematicDialog = null,
                    annotateSheetShown = false,
                )
            }
        }

        if (enabled) {
            promoteSelectionForEditing()
        }
    }

    fun setGridStep(step: Double) {
        val safe = if (step.isFinite() && step >= 0.0) step else 0.0
        prefs.edit().putLong(KEY_GRID_STEP, java.lang.Double.doubleToRawLongBits(safe)).apply()
        _uiState.update { it.copy(gridStep = safe) }
    }

    /** What "Delete" would remove, with a localized label for buttons and toasts. */
    fun deleteTarget(state: BoardUiState = _uiState.value): DeleteTarget? {
        val board = state.board ?: return null
        val sel = state.selection ?: return null
        if (board.isSchematic) return null // see deleteSchematicSelection
        val fp = state.editFootprint
        if (fp != null) {
            val ref = board.footprints.getOrNull(fp)?.reference.orEmpty()
            return DeleteTarget(
                item = PickedItem.footprint(fp),
                title = ref.ifEmpty { app.tr("Footprint") },
            )
        }
        return when (sel.item.itemType) {
            ItemType.TRACK, ItemType.ARC -> DeleteTarget(sel.item, app.tr("Track"))
            ItemType.VIA -> DeleteTarget(sel.item, app.tr("Via"))
            ItemType.ZONE -> DeleteTarget(sel.item, app.tr("Zone"))
            ItemType.SHAPE -> DeleteTarget(sel.item, app.tr("Graphic"))
            ItemType.TEXT -> DeleteTarget(sel.item, app.tr("Text"))
            else -> null
        }
    }

    private fun perform(
        reselect: Reselect,
        isZoneFill: Boolean = false,
        keepsZones: Boolean = false,
        op: (LoadedBoard, BoardDocument) -> Unit,
    ): Boolean {
        val state = _uiState.value
        val board = state.board ?: return false
        val doc = document ?: return false
        if (state.isRebuilding || state.isSaving || state.isLoading || state.zoneFillRunning) return false

        try {
            op(board, doc)
        } catch (t: Throwable) {
            showToast(localizeError(t, app.tr("The edit could not be made.")), isError = true)
            return false
        }

        lastEditDepthBeforeRebuild = boardEditDepth
        lastZonesCleanDepthsBeforeRebuild = zonesCleanDepths.toSet()
        val zonesStayClean = keepsZones && boardEditDepth in zonesCleanDepths
        boardEditDepth += 1
        zonesCleanDepths.removeAll { it >= boardEditDepth }
        if (isZoneFill || zonesStayClean) {
            zonesCleanDepths.add(boardEditDepth)
        }

        rebuild(reselect)
        return true
    }

    private fun rebuild(reselect: Reselect, retryAfterFailure: Boolean = true) {
        val board = _uiState.value.board ?: return
        val doc = document
        val schDoc = if (board.isSchematic) schDocument else null
        if (doc == null && schDoc == null) return

        rebuildGeneration += 1
        val generation = rebuildGeneration
        val name = board.name
        val size = board.fileSize
        val sheet = board.sheetIndex
        val updatedDocState = schDoc?.state() ?: doc?.state() ?: DocumentState()

        _uiState.update {
            it.copy(
                docState = updatedDocState,
                zonesStale = if (schDoc == null) boardEditDepth !in zonesCleanDepths else it.zonesStale,
                isRebuilding = true,
            )
        }

        // Not Main.immediate: a small board can be built before this returns, and what an edit still sets after
        // it was started (the drag preview, the edits that come next) would then come after its end.
        viewModelScope.launch(Dispatchers.Main) {
            val result = loadOnBackground {
                val rebuilt = when {
                    schDoc != null -> LoadedBoard.load(schDoc, sheet = sheet, name = name, fileSize = size)
                    doc != null -> LoadedBoard.load(doc, name = name, fileSize = size)
                    else -> throw NetloomException(app.tr("The board could not be built."))
                }
                LoadedPayload(rebuilt, null)
            }
            finishRebuild(result, generation = generation, reselect = reselect, retryAfterFailure = retryAfterFailure)
        }
    }

    private fun finishRebuild(
        result: Result<LoadedPayload>,
        generation: Int,
        reselect: Reselect,
        retryAfterFailure: Boolean,
    ) {
        if (generation != rebuildGeneration) {
            result.getOrNull()?.board?.close()
            return
        }

        result.onSuccess { payload ->
            val oldState = _uiState.value
            val oldBoard = oldState.board
            val wasDrcRunning = oldState.drcRunning
            val wasErcRunning = oldState.ercRunning
            val loaded = payload.board
            val slotCount = loaded.slots.size
            val group = restoreGroup(reselect, loaded)
            val restored = if (group.size == 1) {
                restoreSelection(Reselect.Item(group[0]), loaded)
            } else if (group.isEmpty()) {
                restoreSelection(reselect, loaded)
            } else {
                null
            }
            val sheetToOpen = pendingEditSheet
            pendingEditSheet = null

            if (wasDrcRunning) {
                drcRunGeneration += 1
            }
            if (wasErcRunning && loaded.isSchematic) {
                ercRunGeneration += 1
            }
            if (oldState.fabRunning || oldState.activePanel == ActivePanel.FAB) {
                fabRunGeneration += 1
            }

            _uiState.update { state ->
                state.copy(
                    board = loaded,
                    boardGeneration = state.boardGeneration + 1,
                    schematicGeneration = if (loaded.isSchematic) {
                        state.schematicGeneration + 1
                    } else {
                        state.schematicGeneration
                    },
                    isRebuilding = false,
                    dragPreview = null,
                    visibleSlots = state.visibleSlots.filterTo(LinkedHashSet()) { it < slotCount },
                    selection = restored,
                    multiSelection = group,
                    activeEditSheet = sheetToOpen ?: state.activeEditSheet,
                    drcRunning = false,
                    ercRunning = if (loaded.isSchematic) false else state.ercRunning,
                    fabRunning = false,
                )
            }

            if (oldBoard != null && oldBoard !== loaded && oldBoard !== parkedView?.board) {
                oldBoard.close()
            }

            if (focusAfterRebuild) {
                focusAfterRebuild = false
                focusOnSelection()
            }

            val shouldFillZones = fillZonesAfterRebuild && !loaded.isSchematic
            fillZonesAfterRebuild = false

            val shouldOpenErc = openErcAfterRebuild && loaded.isSchematic
            if (loaded.isSchematic) {
                openErcAfterRebuild = false
            }

            if (shouldOpenErc) {
                openPanel(ActivePanel.ERC)
            } else if (wasErcRunning && _uiState.value.activePanel == ActivePanel.ERC && loaded.isSchematic) {
                runErc()
            }
            if (wasDrcRunning && _uiState.value.activePanel == ActivePanel.DRC && !shouldFillZones) {
                runDRC()
            }
            if (_uiState.value.activePanel == ActivePanel.FAB && !shouldFillZones) {
                makeFabrication()
            }
            if (shouldFillZones) {
                fillZones()
            }
            if (updatePcbAfterRebuild) {
                updatePcbAfterRebuild = false
                _uiState.update { it.copy(pcbUpdateRunning = false) }
                planPcbUpdate()
            }

            val nextEdit = pendingSchematicEdits.removeFirstOrNull()
            if (nextEdit != null) {
                performSchematic(reselect, nextEdit)
            } else {
                demoTapAfterEdits?.let { point ->
                    demoTapAfterEdits = null
                    handleTap(point, 0.5)
                    focusOnSelection()
                }
            }
        }.onFailure { error ->
            pendingEditSheet = null
            pendingSchematicEdits.clear()
            focusAfterRebuild = false
            openErcAfterRebuild = false
            fillZonesAfterRebuild = false
            _uiState.update { it.copy(isRebuilding = false, dragPreview = null) }
            if (updatePcbAfterRebuild) {
                updatePcbAfterRebuild = false
                closePcbUpdate()
            }
            val msg = localizeError(error, app.tr("The board could not be built."))
            showToast(app.tr("The board could not be updated: %@", msg), isError = true)

            if (retryAfterFailure && (schDocument?.undo() ?: document?.undo()) == true) {
                if (schDocument == null) {
                    boardEditDepth = lastEditDepthBeforeRebuild
                    zonesCleanDepths = lastZonesCleanDepthsBeforeRebuild.toMutableSet()
                }
                rebuild(Reselect.None, retryAfterFailure = false)
            }
        }
    }

    private fun restoreSelection(reselect: Reselect, loaded: LoadedBoard): Selection? {
        val item: PickedItem = when (reselect) {
            Reselect.None -> return null
            is Reselect.Item -> reselect.item
            is Reselect.Items -> reselect.items.singleOrNull() ?: return null
            is Reselect.Footprint -> {
                val matches = loaded.footprints.filter { it.reference == reselect.reference }
                when {
                    matches.size == 1 -> PickedItem.footprint(matches[0].id)
                    reselect.index in loaded.footprints.indices -> PickedItem.footprint(reselect.index)
                    else -> return null
                }
            }
        }

        val info = loaded.describe(item)
        if (info.title.isEmpty() && info.rows.isEmpty()) return null

        return Selection(
            item = item,
            info = info,
            netInfo = if (item.net > 0 && item.itemType != ItemType.NOTHING) {
                loaded.describeNet(item.net)
            } else {
                null
            },
            candidates = listOf(item),
            candidateIndex = 0,
            tapPoint = null,
        )
    }

    fun rotateSelection(degrees: Double) {
        if (_uiState.value.multiSelection.size >= 2) {
            rotateGroup(degrees)
            return
        }
        val fp = _uiState.value.editFootprint ?: return
        perform(Reselect.Item(PickedItem.footprint(fp))) { board, doc ->
            board.rotateFootprint(fp, degrees, doc)
        }
    }

    fun deleteSelection() {
        if (_uiState.value.multiSelection.size >= 2) {
            deleteGroup()
            return
        }
        val target = deleteTarget() ?: return
        if (perform(Reselect.None) { board, doc -> board.delete(target.item, doc) }) {
            _uiState.update { it.copy(selection = null) }
            showToast(app.tr("%@ deleted", target.title), offersUndo = true)
        }
    }

    fun setFields(reference: String, value: String, footprint: String? = null) {
        val state = _uiState.value
        val board = state.board ?: return
        val fp = state.editFootprint ?: return
        val entry = board.footprints.getOrNull(fp) ?: return

        val newRef = if (reference != entry.reference) reference else null
        val newVal = if (value != entry.value) value else null
        val newFootprint = footprint?.takeIf { board.isSchematic && it != board.symbolField(fp, "Footprint") }
        if (newRef == null && newVal == null && newFootprint == null) return

        if (board.isSchematic) {
            setSchematicFields(fp, newRef, newVal, newFootprint)
            return
        }

        perform(Reselect.Item(PickedItem.footprint(fp))) { b, doc ->
            b.setReferenceAndValue(fp, newRef, newVal, doc)
        }
    }

    fun setTrackWidth(width: Double) {
        val sel = _uiState.value.selection ?: return
        if (sel.item.itemType != ItemType.TRACK && sel.item.itemType != ItemType.ARC) return
        perform(Reselect.Item(sel.item)) { board, doc ->
            board.setTrackWidth(sel.item, width, doc)
        }
    }

    // ---- Length tuning (ui/TuneViews.kt) ----

    fun toggleTune() {
        if (_uiState.value.activeTune != null) endTune() else startTune()
    }

    /** Also changes what gets longer; what is shown stays when that is not possible. */
    fun startTune(mode: TuneMode = TuneMode.SINGLE) {
        val state = _uiState.value
        val board = state.board ?: return
        val item = state.selection?.item ?: return
        if (!state.canEdit || (item.itemType != ItemType.TRACK && item.itemType != ItemType.ARC)) return

        fun name(net: Int): String = board.nets.firstOrNull { it.id == net }?.name.orEmpty()

        try {
            val handle = board.makeTuner(item, mode, projectRules, designRulesText) ?: return
            tuner?.close()
            tuner = handle
            val options = handle.defaults() ?: return endTune()
            val plan = handle.plan(options) ?: return endTune()
            _uiState.update {
                it.copy(
                    tune = TuneSession(
                        boardGeneration = it.boardGeneration,
                        item = item,
                        netName = name(plan.net),
                        partnerName = name(plan.partner),
                        options = options,
                        plan = plan,
                    ),
                )
            }
        } catch (t: Throwable) {
            showToast(localizeError(t, app.tr("The edit could not be made.")), isError = true)
        }
    }

    /** Moves the board when the [bar] with the numbers (in pixels of the board's surface) covers the meanders. */
    fun revealTune(bar: BoardBounds) {
        val bounds = _uiState.value.activeTune?.plan?.overlay?.meanderBounds() ?: return
        focusCounter += 1
        _uiState.update {
            it.copy(focusRequest = FocusRequest(bounds, focusCounter, reserveRight = false, besideBar = bar))
        }
    }

    fun updateTune(change: (TuneOptions) -> TuneOptions) {
        val session = _uiState.value.activeTune ?: return
        val options = change(session.options)
        if (options == session.options) return
        val plan = tuner?.plan(options) ?: return
        _uiState.update { it.copy(tune = session.copy(options = options, plan = plan)) }
    }

    fun applyTune() {
        val session = _uiState.value.activeTune ?: return
        if (session.plan.ok) commitTune(session)
    }

    /** The plain line again in place of the pattern. */
    fun removeTune() {
        val session = _uiState.value.activeTune ?: return
        val plan = tuner?.plan(null) ?: return
        commitTune(session.copy(plan = plan))
    }

    private fun commitTune(session: TuneSession) {
        val handle = tuner ?: return
        if (perform(Reselect.None) { board, doc -> board.applyTune(handle, doc) }) {
            _uiState.update { it.copy(tune = session.copy(committed = true)) }
            val length = String.format(Locale.ROOT, "%.3f mm", session.plan.shownNew)
            showToast(app.tr("New length: %@", length), offersUndo = true)
        }
    }

    fun endTune() {
        tuner?.close()
        tuner = null
        _uiState.update { if (it.tune == null) it else it.copy(tune = null) }
    }

    fun netLength(net: Int): Double? {
        val board = _uiState.value.board ?: return null
        return if (net > 0) board.netLength(net).takeIf { it > 0.0 } else null
    }

    fun setVia(size: Double, drill: Double) {
        val sel = _uiState.value.selection ?: return
        if (sel.item.itemType != ItemType.VIA) return
        perform(Reselect.Item(sel.item)) { board, doc ->
            board.setVia(sel.item.index, size, drill, doc)
        }
    }

    /** Applies stackup edits as one undo step through [perform]. */
    fun setStackup(changes: List<StackupChange>, copperFinish: String?): Boolean {
        if (!_uiState.value.canEditStackup) return false
        return perform(Reselect.None) { board, doc ->
            doc.setStackup(board, changes, copperFinish)
        }
    }

    private fun undoReselect(): Reselect {
        val state = _uiState.value
        val board = state.board ?: return Reselect.None
        if (state.isSchematicView) return Reselect.None
        val fp = state.editFootprint ?: return Reselect.None
        val entry = board.footprints.getOrNull(fp) ?: return Reselect.None
        return Reselect.Footprint(reference = entry.reference, index = fp)
    }

    fun undo() {
        val state = _uiState.value
        if (!state.canEdit) return

        val label = state.docState.undoLabel
        val reselect = undoReselect()
        if ((schDocument?.undo() ?: document?.undo()) != true) return

        if (schDocument == null) {
            lastEditDepthBeforeRebuild = boardEditDepth
            lastZonesCleanDepthsBeforeRebuild = zonesCleanDepths.toSet()
            boardEditDepth = (boardEditDepth - 1).coerceAtLeast(0)
        }
        rebuild(reselect)
        if (label.isNotEmpty()) {
            showToast(app.tr("Undone: %@", label))
        }
    }

    fun redo() {
        val state = _uiState.value
        if (!state.canEdit) return

        val label = state.docState.redoLabel
        val reselect = undoReselect()
        if ((schDocument?.redo() ?: document?.redo()) != true) return

        if (schDocument == null) {
            lastEditDepthBeforeRebuild = boardEditDepth
            lastZonesCleanDepthsBeforeRebuild = zonesCleanDepths.toSet()
            boardEditDepth += 1
        }
        rebuild(reselect)
        if (label.isNotEmpty()) {
            showToast(app.tr("Redone: %@", label))
        }
    }

    // ---- Copper zones: fill, draw polygon, properties ---------------------------------------

    /** Fills all copper zones on a background thread with live progress and cancellation. */
    fun fillZones() {
        val state = _uiState.value
        val board = state.board ?: return
        val doc = document ?: return
        if (state.isViewOnly || state.isRebuilding || state.isSaving || state.isLoading || state.zoneFillRunning) {
            return
        }

        val fill = ZoneFillHandle.create()
        if (fill == null) {
            showToast(app.tr("The zones could not be filled."), isError = true)
            return
        }

        zoneFillGeneration += 1
        val runGen = zoneFillGeneration
        zoneFillCancelled = false
        activeZoneFill = fill
        val proBytes = projectRules
        val druBytes = designRulesText

        _uiState.update {
            it.copy(
                zoneFillRunning = true,
                zoneFillProgress = 0f,
                zoneDrawTool = false,
                zoneOutlinePoints = emptyList(),
                shapeDrawTool = null,
                shapeDrawPoints = emptyList(),
            )
        }

        viewModelScope.launch {
            val progressJob = launch {
                while (isActive) {
                    delay(80L)
                    val p = fill.progress().toFloat().coerceIn(0f, 1f)
                    if (runGen == zoneFillGeneration) {
                        _uiState.update { it.copy(zoneFillProgress = p) }
                    }
                }
            }

            try {
                val outcome = withContext(Dispatchers.Default) {
                    try {
                        Result.success(board.runZoneFill(fill = fill, project = proBytes, designRules = druBytes))
                    } catch (e: CancellationException) {
                        throw e
                    } catch (_: OutOfMemoryError) {
                        Result.failure(NetloomException(app.tr("Out of memory.")))
                    } catch (e: Exception) {
                        Result.failure(e)
                    }
                }
                progressJob.cancel()

                if (runGen != zoneFillGeneration) return@launch
                val wasCancelled = zoneFillCancelled
                activeZoneFill = null
                _uiState.update { it.copy(zoneFillRunning = false, zoneFillProgress = 0f) }

                if (wasCancelled) return@launch
                if (_uiState.value.board !== board || document !== doc) return@launch

                val error = outcome.exceptionOrNull()
                if (error != null) {
                    showToast(localizeError(error, app.tr("The zones could not be filled.")), isError = true)
                    return@launch
                }

                if (outcome.getOrNull() != true) {
                    val note = fill.note()
                    showToast(note.ifEmpty { app.tr("The zones could not be filled.") }, isError = true)
                    return@launch
                }

                val filledCount = fill.zones()
                val reselect = _uiState.value.selection?.item?.let { Reselect.Item(it) } ?: Reselect.None
                if (perform(reselect = reselect, isZoneFill = true) { b, d -> b.applyZoneFills(fill, d) }) {
                    showToast(app.tr("Filled %lld zones", filledCount), offersUndo = true)
                }
            } finally {
                progressJob.cancel()
                if (activeZoneFill === fill) {
                    activeZoneFill = null
                }
                fill.close()
            }
        }
    }

    /** Cancels an in-flight zone fill requested by the user. */
    fun cancelZoneFill() {
        val fill = activeZoneFill ?: return
        zoneFillCancelled = true
        fill.cancel()
    }

    private fun abortZoneFill() {
        zoneFillGeneration += 1
        zoneFillCancelled = true
        activeZoneFill?.cancel()
        activeZoneFill = null
    }

    fun toggleZoneDrawTool() {
        setZoneDrawTool(!_uiState.value.zoneDrawTool)
    }

    fun setZoneDrawTool(enabled: Boolean) {
        val state = _uiState.value
        if (enabled == state.zoneDrawTool) return
        if (enabled && (state.isViewOnly || document == null || !state.canEdit)) return

        _uiState.update { s ->
            if (enabled) {
                s.copy(
                    editMode = true,
                    view3D = false,
                    measureMode = false,
                    measureA = null,
                    measureB = null,
                    measureSnapA = false,
                    measureSnapB = false,
                    drawTool = false,
                    selectTool = false,
                    selectRect = null,
                    routeHint = null,
                    routeHintIsProblem = false,
                    demoStroke = null,
                    schematicWireTool = false,
                    schematicWireHint = null,
                    schematicPlaceTool = null,
                    pendingSchematicLabel = null,
                    schematicDialog = null,
                    annotateSheetShown = false,
                    selection = null,
                    multiSelection = emptyList(),
                    highlightWholeNet = false,
                    activeEditSheet = null,
                    zoneSheetMode = null,
                    textSheetMode = null,
                    shapeSheetState = null,
                    shapeDrawTool = null,
                    shapeDrawPoints = emptyList(),
                    zoneDrawTool = true,
                    zoneOutlinePoints = emptyList(),
                )
            } else {
                s.copy(
                    zoneDrawTool = false,
                    zoneOutlinePoints = emptyList(),
                )
            }
        }
    }

    private fun addZoneCorner(rawPoint: PointD) {
        val state = _uiState.value
        val step = state.gridStep
        val snapped = if (step > 0.0) {
            PointD(
                roundHalfAwayFromZero(rawPoint.x / step) * step,
                roundHalfAwayFromZero(rawPoint.y / step) * step,
            )
        } else {
            rawPoint
        }
        val current = state.zoneOutlinePoints
        val last = current.lastOrNull()
        if (last != null && hypot(last.x - snapped.x, last.y - snapped.y) <= 1e-6) {
            return
        }
        _uiState.update { it.copy(zoneOutlinePoints = it.zoneOutlinePoints + snapped) }
    }

    fun undoZoneCorner() {
        _uiState.update { s ->
            if (s.zoneOutlinePoints.isEmpty()) s else s.copy(zoneOutlinePoints = s.zoneOutlinePoints.dropLast(1))
        }
    }

    fun cancelZoneDraw() {
        _uiState.update { it.copy(zoneDrawTool = false, zoneOutlinePoints = emptyList()) }
    }

    /** Finishes drawing the zone outline (>= 3 points) and opens the Zone properties sheet with defaults. */
    fun finishZoneDraw() {
        val state = _uiState.value
        val board = state.board ?: return
        val outline = state.zoneOutlinePoints
        if (outline.size < 3 || state.isViewOnly || !state.canEdit) return

        val defaults = defaultZoneSettings(board, state)
        closePcbUpdate()
        _uiState.update {
            it.copy(
                zoneDrawTool = false,
                zoneOutlinePoints = emptyList(),
                activePanel = null,
                activeEditSheet = EditSheet.ZONE_PROPERTIES,
                zoneSheetMode = ZoneSheetMode.Add(outline = outline, initial = defaults),
            )
        }
    }

    private fun defaultZoneSettings(board: LoadedBoard, state: BoardUiState): ZoneSettings {
        val defaultNet = board.nets.firstOrNull { it.name == "GND" }?.id
            ?: board.nets.firstOrNull()?.id
            ?: 0
        val copper = board.copperSlots
        val activeSlot = copper.firstOrNull { it.id == state.routeSettings.slot }
            ?: if (state.flipped) copper.lastOrNull() else copper.firstOrNull()
        val defaultLayers = listOfNotNull(activeSlot?.boardLayer?.takeIf { it >= 0 })
            .ifEmpty { listOf(0) }
        return ZoneSettings(
            net = defaultNet,
            layers = defaultLayers,
            name = "",
            priority = 0,
            clearance = 0.5,
            minThickness = 0.25,
            padConnection = ZonePadConnection.THERMAL,
            thermalGap = 0.5,
            thermalWidth = 0.5,
        )
    }

    /** Opens the Zone properties sheet for the currently selected editable copper zone. */
    fun openZoneProperties() {
        val state = _uiState.value
        val board = state.board ?: return
        val zoneIndex = state.selectedEditableZone ?: return
        val current = board.zoneSettings(zoneIndex) ?: return
        closePcbUpdate()
        _uiState.update {
            it.copy(
                zoneDrawTool = false,
                zoneOutlinePoints = emptyList(),
                activePanel = null,
                activeEditSheet = EditSheet.ZONE_PROPERTIES,
                zoneSheetMode = ZoneSheetMode.Edit(zoneIndex = zoneIndex, original = current),
            )
        }
    }

    /** Adds a drawn zone to the document, reloads the board, and then fills zones automatically. */
    fun addZone(outline: List<PointD>, settings: ZoneSettings) {
        closeEditSheet()
        if (outline.size < 3) return
        fillZonesAfterRebuild = true
        val started = perform(Reselect.None) { board, doc ->
            board.addZone(outline, settings, doc)
        }
        if (!started) {
            fillZonesAfterRebuild = false
        }
    }

    /** Saves changes to an existing zone, reloads the board, and fills zones automatically. */
    fun setZoneProperties(zoneIndex: Int, original: ZoneSettings, settings: ZoneSettings) {
        closeEditSheet()
        if (settings.sameAs(original)) return
        fillZonesAfterRebuild = true
        val started = perform(
            Reselect.Item(PickedItem(type = ItemType.ZONE.raw, index = zoneIndex, net = settings.net)),
        ) { board, doc ->
            board.setZoneSettings(zoneIndex, settings, doc)
        }
        if (!started) {
            fillZonesAfterRebuild = false
        }
    }

    // ---- Board texts and graphic shapes -----------------------------------------------------

    fun canEditSelectedText(state: BoardUiState): Boolean {
        if (!state.editMode || state.isViewOnly || state.isSchematicView || !state.canEdit) return false
        if (state.multiSelection.size >= 2) return false
        val item = state.selection?.item ?: return false
        if (item.itemType != ItemType.TEXT) return false
        val board = state.board ?: return false
        val doc = document ?: return false
        return board.textProps(item, doc) != null
    }

    fun canEditSelectedShape(state: BoardUiState): Boolean {
        if (!state.editMode || state.isViewOnly || state.isSchematicView || !state.canEdit) return false
        if (state.multiSelection.size >= 2) return false
        val item = state.selection?.item ?: return false
        if (item.itemType != ItemType.SHAPE) return false
        val board = state.board ?: return false
        val doc = document ?: return false
        return board.shapeProps(item, doc) != null
    }

    private fun defaultSilkLayer(board: LoadedBoard, flipped: Boolean, forText: Boolean): Int {
        val slots = if (forText) board.textLayerSlots else board.boardLayerSlots
        val targetSide = if (flipped) -1 else 1
        val chosen = slots.firstOrNull { it.kind == LayerKind.SILK && it.side == targetSide }
            ?: slots.firstOrNull { it.kind == LayerKind.SILK }
            ?: slots.firstOrNull()
        return chosen?.boardLayer ?: 0
    }

    /** Opens the Text properties sheet to add a new board text with defaults. */
    fun openAddText() {
        val state = _uiState.value
        val board = state.board ?: return
        if (!state.editMode || state.isViewOnly || state.isSchematicView || !state.canEdit || document == null) return
        val layer = defaultSilkLayer(board, state.flipped, forText = true)
        val slot = board.textLayerSlots.firstOrNull { it.boardLayer == layer }
        val defaults = TextProps(
            role = TextRole.BOARD,
            text = "",
            layer = layer,
            width = 1.0,
            height = 1.0,
            thickness = 0.0,
            angle = 0.0,
            hAlign = 0,
            vAlign = 0,
            bold = false,
            italic = false,
            mirrored = (slot?.side ?: 1) < 0,
            knockout = false,
            visible = true,
        )
        closePcbUpdate()
        _uiState.update {
            it.copy(
                drawTool = false,
                zoneDrawTool = false,
                zoneOutlinePoints = emptyList(),
                shapeDrawTool = null,
                shapeDrawPoints = emptyList(),
                selectTool = false,
                selectRect = null,
                activePanel = null,
                activeEditSheet = EditSheet.TEXT_PROPERTIES,
                zoneSheetMode = null,
                shapeSheetState = null,
                textSheetMode = TextSheetMode.Add(defaults),
            )
        }
    }

    /** Opens the Text properties sheet for the currently selected text item. */
    fun openTextProperties() {
        val state = _uiState.value
        val board = state.board ?: return
        val doc = document ?: return
        if (!state.editMode || state.isViewOnly || state.isSchematicView || !state.canEdit) return
        val item = state.selection?.item ?: return
        if (item.itemType != ItemType.TEXT) return
        val props = board.textProps(item, doc) ?: return
        closePcbUpdate()
        _uiState.update {
            it.copy(
                drawTool = false,
                zoneDrawTool = false,
                zoneOutlinePoints = emptyList(),
                shapeDrawTool = null,
                shapeDrawPoints = emptyList(),
                activePanel = null,
                activeEditSheet = EditSheet.TEXT_PROPERTIES,
                zoneSheetMode = null,
                shapeSheetState = null,
                textSheetMode = TextSheetMode.Edit(item = item, original = props),
            )
        }
    }

    /** Adds a board text at [lastTapPoint] (else the middle of the board) and selects it. */
    fun addText(props: TextProps) {
        val state = _uiState.value
        val board = state.board ?: return
        closeEditSheet()
        val bounds = board.bounds
        val at = snapGroupPoint(state, lastTapPoint ?: PointD(bounds.midX, (bounds.minY + bounds.maxY) / 2.0))
        val nextIndex = board.drawingCount(ItemType.TEXT)
        perform(Reselect.Item(PickedItem(type = ItemType.TEXT.raw, index = nextIndex))) { b, doc ->
            b.addText(at, props, doc)
        }
    }

    /** Updates an existing text item's properties, keeping it selected. */
    fun setTextProperties(item: PickedItem, original: TextProps, props: TextProps) {
        closeEditSheet()
        if (props == original) return
        // a hidden text is no longer on the board, its number belongs to the next one
        perform(if (props.visible) Reselect.Item(item) else Reselect.None) { board, doc ->
            board.setText(item, props, doc)
        }
    }

    /** Opens the Shape properties sheet for the currently selected graphic shape. */
    fun openShapeProperties() {
        val state = _uiState.value
        val board = state.board ?: return
        val doc = document ?: return
        if (!state.editMode || state.isViewOnly || state.isSchematicView || !state.canEdit) return
        val item = state.selection?.item ?: return
        if (item.itemType != ItemType.SHAPE) return
        val props = board.shapeProps(item, doc) ?: return
        closePcbUpdate()
        _uiState.update {
            it.copy(
                drawTool = false,
                zoneDrawTool = false,
                zoneOutlinePoints = emptyList(),
                shapeDrawTool = null,
                shapeDrawPoints = emptyList(),
                activePanel = null,
                activeEditSheet = EditSheet.SHAPE_PROPERTIES,
                zoneSheetMode = null,
                textSheetMode = null,
                shapeSheetState = ShapeSheetState(item = item, original = props),
            )
        }
    }

    /** Updates an existing graphic shape's properties, keeping it selected. */
    fun setShapeProperties(item: PickedItem, original: ShapeProps, props: ShapeProps) {
        closeEditSheet()
        if (props == original) return
        perform(Reselect.Item(item)) { board, doc ->
            board.setShape(item, props, doc)
        }
    }

    /** Starts (or switches) the interactive graphic shape drawing tool. */
    fun startShapeDrawTool(kind: ShapeKind) {
        val state = _uiState.value
        val board = state.board ?: return
        if (kind == ShapeKind.CURVE) return
        if (state.isViewOnly || state.isSchematicView || document == null || !state.canEdit) return
        val layer = if (state.shapeDrawLayer >= 0 && board.boardLayerSlots.any { it.boardLayer == state.shapeDrawLayer }) {
            state.shapeDrawLayer
        } else {
            defaultSilkLayer(board, state.flipped, forText = false)
        }
        _uiState.update { s ->
            s.copy(
                editMode = true,
                view3D = false,
                measureMode = false,
                measureA = null,
                measureB = null,
                measureSnapA = false,
                measureSnapB = false,
                drawTool = false,
                routeHint = null,
                routeHintIsProblem = false,
                demoStroke = null,
                selectTool = false,
                selectRect = null,
                multiSelection = emptyList(),
                zoneDrawTool = false,
                zoneOutlinePoints = emptyList(),
                schematicWireTool = false,
                schematicWireHint = null,
                schematicPlaceTool = null,
                pendingSchematicLabel = null,
                schematicDialog = null,
                annotateSheetShown = false,
                selection = null,
                highlightWholeNet = false,
                activeEditSheet = null,
                zoneSheetMode = null,
                textSheetMode = null,
                shapeSheetState = null,
                shapeDrawTool = kind,
                shapeDrawPoints = emptyList(),
                shapeDrawLayer = layer,
            )
        }
    }

    fun setShapeDrawLayer(boardLayer: Int) {
        _uiState.update { it.copy(shapeDrawLayer = boardLayer) }
    }

    fun setShapeDrawWidth(width: Double) {
        if (!width.isFinite() || width < 0.0) return
        _uiState.update { it.copy(shapeDrawWidth = width) }
    }

    fun toggleShapeDrawFilled() {
        _uiState.update { s ->
            val nextFilled = !s.shapeDrawFilled
            val nextWidth = if (!nextFilled && s.shapeDrawWidth == 0.0) 0.15 else s.shapeDrawWidth
            s.copy(shapeDrawFilled = nextFilled, shapeDrawWidth = nextWidth)
        }
    }

    private fun addShapePoint(rawPoint: PointD) {
        val state = _uiState.value
        val kind = state.shapeDrawTool ?: return
        val step = state.gridStep
        val snapped = if (step > 0.0) {
            PointD(
                roundHalfAwayFromZero(rawPoint.x / step) * step,
                roundHalfAwayFromZero(rawPoint.y / step) * step,
            )
        } else {
            rawPoint
        }
        val current = state.shapeDrawPoints
        val last = current.lastOrNull()
        if (last != null && hypot(last.x - snapped.x, last.y - snapped.y) <= 1e-6) {
            return
        }
        val next = current + snapped
        val auto = kind.autoPointCount
        if (auto != null && next.size >= auto) {
            if (commitShape(kind, next)) {
                _uiState.update { it.copy(shapeDrawPoints = emptyList()) }
            }
        } else {
            _uiState.update { it.copy(shapeDrawPoints = next) }
        }
    }

    fun undoShapePoint() {
        _uiState.update { s ->
            if (s.shapeDrawPoints.isEmpty()) s else s.copy(shapeDrawPoints = s.shapeDrawPoints.dropLast(1))
        }
    }

    fun cancelShapeDraw() {
        _uiState.update { it.copy(shapeDrawTool = null, shapeDrawPoints = emptyList()) }
    }

    /** Finishes a polygon shape (>= 3 points) and keeps the polygon tool active for the next one. */
    fun finishShapeDraw() {
        val state = _uiState.value
        val kind = state.shapeDrawTool ?: return
        if (kind != ShapeKind.POLYGON || state.shapeDrawPoints.size < 3) return
        if (commitShape(kind, state.shapeDrawPoints)) {
            _uiState.update { it.copy(shapeDrawPoints = emptyList()) }
        }
    }

    private fun commitShape(kind: ShapeKind, points: List<PointD>): Boolean {
        val state = _uiState.value
        val props = ShapeProps(
            kind = kind,
            layer = state.shapeDrawLayer,
            width = state.shapeDrawWidth,
            filled = kind.isFillable && state.shapeDrawFilled,
        )
        return perform(Reselect.None) { board, doc ->
            board.addShape(points, props, doc)
        }
    }

    // ---- Dragging footprints with grid snapping ---------------------------------------------

    fun dragCanBegin(point: PointD, tolerance: Double): Boolean {
        val state = _uiState.value
        state.board?.let { b -> groupDragCanBegin(state, b, point, tolerance)?.let { return it } }
        if (!state.editMode || state.drawTool || state.zoneDrawTool || state.shapeDrawTool != null ||
            state.schematicWireTool || state.schematicPlaceTool != null || !state.canEdit
        ) {
            return false
        }
        val board = state.board ?: return false

        if (state.isSchematicView) {
            val item = state.schematicEditItem ?: return false
            val candidates = schematicEditCandidates(
                board.pick(
                    point = point,
                    tolerance = tolerance,
                    visible = visibilityBytes(board, state.visibleSlots),
                    hiddenKinds = hiddenKindMask(state.hiddenKinds),
                    flipped = false,
                ),
            )
            return candidates.any { it.type == item.type && it.index == item.index }
        }

        val fp = state.editFootprint ?: return false

        val hits = board.pick(
            point = point,
            tolerance = tolerance,
            visible = visibilityBytes(board, state.visibleSlots),
            hiddenKinds = hiddenKindMask(state.hiddenKinds),
            flipped = state.flipped,
        )
        return hits.any { it.footprint == fp || (it.itemType == ItemType.FOOTPRINT && it.index == fp) }
    }

    /** Offset that places the footprint anchor onto the active grid step (schematics: 50 mil steps). */
    fun dragSnapped(raw: PointD): PointD {
        groupDragSnapped(raw)?.let { return it }
        val state = _uiState.value
        if (state.isSchematicView) {
            return PointD(
                roundHalfAwayFromZero(raw.x / SCHEMATIC_GRID) * SCHEMATIC_GRID,
                roundHalfAwayFromZero(raw.y / SCHEMATIC_GRID) * SCHEMATIC_GRID,
            )
        }
        val step = state.gridStep
        if (step <= 0.0) return raw
        val board = state.board ?: return raw
        val fp = state.editFootprint ?: return raw
        val pose = board.footprintPose(fp) ?: return raw

        val targetX = pose.position.x + raw.x
        val targetY = pose.position.y + raw.y
        val snappedX = roundHalfAwayFromZero(targetX / step) * step
        val snappedY = roundHalfAwayFromZero(targetY / step) * step
        return PointD(snappedX - pose.position.x, snappedY - pose.position.y)
    }

    fun dragEnded(raw: PointD): Boolean {
        groupDragEnded(raw)?.let { return it }
        val delta = dragSnapped(raw)
        if (hypot(delta.x, delta.y) <= 1e-6) return false

        if (_uiState.value.isSchematicView) {
            val item = _uiState.value.schematicEditItem ?: return false
            return performSchematic(Reselect.Item(item)) { board, doc ->
                SchematicEdit.move(doc, board, item.toIntArray(), delta.x, delta.y, drag = true)
            }
        }

        val fp = _uiState.value.editFootprint ?: return false

        return if (perform(Reselect.Item(PickedItem.footprint(fp))) { board, doc ->
                board.moveFootprint(fp, delta.x, delta.y, doc)
            }
        ) {
            _uiState.update { it.copy(dragPreview = delta) }
            true
        } else {
            false
        }
    }

    // ---- Schematic editing (Phase 6) --------------------------------------------------------

    /** Turns the shown schematic into an editable document, staying on the same sheet. */
    private fun beginSchematicEditing() {
        val state = _uiState.value
        val current = state.board ?: return
        val source = schematicSource ?: return
        if (state.isLoading || state.isRebuilding || state.isSaving) return

        val files = source.files + source.pageFiles
        val sheet = current.sheetIndex
        val name = current.name
        startLoad(name)

        viewModelScope.launch {
            var writable = false
            val result = loadOnBackground {
                writable = source.files.all { file ->
                    source.uris[file.name]?.let { FileWriter.canWrite(app, it) } == true
                }
                val doc = SchematicDocument.create(
                    names = Array(files.size) { files[it].name },
                    datas = Array(files.size) { files[it].data },
                    root = -1,
                )
                val board = try {
                    LoadedBoard.load(doc, sheet = sheet, name = name, fileSize = current.fileSize)
                } catch (t: Throwable) {
                    doc.close()
                    throw t
                }
                LoadedPayload(board, null, doc)
            }
            result.onSuccess { payload ->
                schematicSource = SchematicSource(source.files, source.uris, writable, source.pageFiles)
                presentView(
                    view = ParkedView(
                        board = payload.board,
                        document = null,
                        fileUri = null,
                        fileWritable = false,
                        docState = payload.schDocument?.state() ?: DocumentState(),
                        schDocument = payload.schDocument,
                    ),
                    project = _uiState.value.project,
                    keepLayers = true,
                )
                current.close()
                setEditMode(true)

                if (symbolsWhenEditing) {
                    symbolsWhenEditing = false
                    openPlacement(PlacementSheet.SYMBOLS)
                }
                if (schematicDemo) {
                    schematicDemo = false
                    runSchematicDemo()
                }
                symbolDemo?.let {
                    symbolDemo = null
                    runSymbolDemo(it)
                }
                schematicToolDemo?.let {
                    schematicToolDemo = null
                    runSchematicToolDemo(it)
                }
                if (openPageAfterEditing) {
                    openPageAfterEditing = false
                    openPanel(ActivePanel.PAGE)
                }
            }.onFailure { error ->
                openPageAfterEditing = false
                schematicDemo = false
                symbolDemo = null
                schematicToolDemo = null
                _uiState.update { it.copy(isLoading = false) }
                showToast(
                    localizeError(error, app.tr("The file could not be opened.")),
                    isError = true,
                )
            }
        }
    }

    /** CI screenshots: the symbol library searched for an op-amp, or one placed in the middle of the sheet. */
    private fun runSymbolDemo(demo: String) {
        if (demo == "symbols") {
            _uiState.update { it.copy(symbolBrowser = it.symbolBrowser.copy(query = "op amp dual")) }
            openPlacement(PlacementSheet.SYMBOLS)
            return
        }
        if (demo == "symbolfields") {
            // the fields of the first symbol with a footprint, as the edit bar's text button opens them
            val board = _uiState.value.board ?: return
            val symbol = board.footprints.indices.firstOrNull { i ->
                !board.footprints[i].reference.startsWith("#") && board.symbolField(i, "Footprint").isNotEmpty()
            } ?: return
            selectFootprint(symbol)
            openEditSheet(EditSheet.FIELDS)
            return
        }
        viewModelScope.launch {
            val text = withContext(Dispatchers.IO) { symbols.read(FootprintId("Amplifier_Operational", "LM358")) }
                ?: return@launch
            uiState.first { !it.isRebuilding && it.canEdit }
            placeSymbol("Amplifier_Operational", text, unit = 1, angle = 0)
        }
    }

    private fun runSchematicDemo() {
        val board = _uiState.value.board ?: return
        val symbol = board.footprints.firstOrNull { it.padCount == 2 } ?: board.footprints.firstOrNull() ?: return
        val item = PickedItem.symbol(symbol.id)
        selectItem(board, item, listOf(item), null)
        performSchematic(Reselect.Item(item)) { b, doc ->
            SchematicEdit.move(doc, b, item.toIntArray(), 0.0, 5.08, drag = true)
        }
    }

    /** In edit mode a pin stands for its symbol. */
    private fun schematicEditCandidates(hits: List<PickedItem>): List<PickedItem> {
        val out = ArrayList<PickedItem>(hits.size)
        for (h in hits) {
            val item = if (h.itemType == ItemType.SCH_PIN && h.footprint >= 0) PickedItem.symbol(h.footprint) else h
            if (out.none { it.type == item.type && it.index == item.index }) {
                out.add(item)
            }
        }
        return out
    }

    /** Runs one edit against the open sheet, then rebuilds it in the background. */
    private fun performSchematic(reselect: Reselect, op: (LoadedBoard, SchematicDocument) -> Unit): Boolean {
        val state = _uiState.value
        val board = state.board ?: return false
        val doc = schDocument ?: return false
        if (!board.isSchematic || state.isRebuilding || state.isSaving || state.isLoading) return false

        try {
            op(board, doc)
        } catch (t: Throwable) {
            showToast(localizeError(t, app.tr("The edit could not be made.")), isError = true)
            return false
        }

        rebuild(reselect)
        return true
    }

    fun rotateSchematicSelection() {
        if (_uiState.value.multiSelection.size >= 2) {
            rotateGroup(90.0)
            return
        }
        val state = _uiState.value
        val item = state.schematicEditItem ?: return
        if (!state.schematicCanRotate) return
        performSchematic(Reselect.Item(item)) { board, doc ->
            SchematicEdit.rotate(doc, board, item.toIntArray())
        }
    }

    fun mirrorSchematicSelection(vertical: Boolean) {
        if (_uiState.value.multiSelection.size >= 2) {
            mirrorGroup(vertical)
            return
        }
        val state = _uiState.value
        val item = state.schematicEditItem ?: return
        if (!state.schematicCanRotate) return
        performSchematic(Reselect.Item(item)) { board, doc ->
            SchematicEdit.mirror(doc, board, item.toIntArray(), mirrorX = vertical)
        }
    }

    fun deleteSchematicSelection() {
        if (_uiState.value.multiSelection.size >= 2) {
            deleteGroup()
            return
        }
        val state = _uiState.value
        val item = state.schematicEditItem ?: return
        val title = state.selection?.info?.title.orEmpty()
        val deleted = performSchematic(Reselect.None) { board, doc ->
            SchematicEdit.delete(doc, board, item.toIntArray())
        }
        if (deleted) {
            _uiState.update { it.copy(selection = null) }
            showToast(app.tr("%@ deleted", title), offersUndo = true)
        }
    }

    // ---- Schematic wire & placement tools ---------------------------------------------------

    fun toggleSchematicWireTool(bus: Boolean = false) {
        val state = _uiState.value
        setSchematicWireTool(!(state.schematicWireTool && state.schematicDrawsBus == bus), bus)
    }

    fun setSchematicWireTool(enabled: Boolean, bus: Boolean = false) {
        val state = _uiState.value
        if (enabled == state.schematicWireTool && (!enabled || bus == state.schematicDrawsBus)) return
        if (enabled && (!state.isSchematicView || schDocument == null)) return

        _uiState.update { s ->
            if (enabled) {
                s.copy(
                    editMode = true,
                    view3D = false,
                    measureMode = false,
                    measureA = null,
                    measureB = null,
                    measureSnapA = false,
                    measureSnapB = false,
                    drawTool = false,
                    routeHint = null,
                    routeHintIsProblem = false,
                    zoneDrawTool = false,
                    zoneOutlinePoints = emptyList(),
                    zoneSheetMode = null,
                    shapeDrawTool = null,
                    shapeDrawPoints = emptyList(),
                    textSheetMode = null,
                    shapeSheetState = null,
                    schematicWireTool = true,
                    schematicDrawsBus = bus,
                    schematicWireHint = null,
                    schematicPlaceTool = null,
                    pendingSchematicLabel = null,
                    schematicDialog = null,
                    annotateSheetShown = false,
                    selection = null,
                    highlightWholeNet = false,
                    activeEditSheet = null,
                    demoStroke = null,
                )
            } else {
                s.copy(
                    schematicWireTool = false,
                    schematicWireHint = null,
                    demoStroke = null,
                )
            }
        }
    }

    fun buildSchematicWire(points: List<PointD>, snapRadius: Double): SchematicWirePreview? {
        val state = _uiState.value
        val board = state.board ?: return null
        if (!state.schematicWireTool || !state.isSchematicView || state.isRebuilding || state.isSaving) {
            return null
        }
        if (points.size < 2) {
            updateSchematicWireHint(null)
            return null
        }
        val xy = DoubleArray(points.size * 2)
        for (i in points.indices) {
            xy[i * 2] = points[i].x
            xy[i * 2 + 1] = points[i].y
        }
        val raw = SchematicEdit.routePreview(board, xy, SCHEMATIC_GRID, snapRadius)
        if (raw.size < 6) {
            updateSchematicWireHint(null)
            return null
        }
        val startKind = raw[0].toInt()
        val endKind = raw[1].toInt()
        val count = (raw.size - 2) / 2
        val wirePoints = ArrayList<PointD>(count)
        for (i in 0 until count) {
            wirePoints.add(PointD(raw[2 + i * 2], raw[3 + i * 2]))
        }
        val preview = SchematicWirePreview(wirePoints, startKind, endKind)
        updateSchematicWireHint(preview)
        return preview
    }

    fun finishSchematicWire(preview: SchematicWirePreview?): Boolean {
        updateSchematicWireHint(null)
        if (preview == null || !preview.canCommit) return false
        val xy = DoubleArray(preview.points.size * 2)
        for (i in preview.points.indices) {
            xy[i * 2] = preview.points[i].x
            xy[i * 2 + 1] = preview.points[i].y
        }
        val bus = _uiState.value.schematicDrawsBus
        return performSchematic(Reselect.None) { board, doc ->
            if (bus) SchematicEdit.addBus(doc, board, xy) else SchematicEdit.addWire(doc, board, xy)
        }
    }

    private fun updateSchematicWireHint(preview: SchematicWirePreview?) {
        val text = preview?.let {
            "${schematicAnchorName(it.startKind)} → ${schematicAnchorName(it.endKind)}"
        }
        if (text != _uiState.value.schematicWireHint) {
            _uiState.update { it.copy(schematicWireHint = text) }
        }
    }

    private fun schematicAnchorName(kind: Int): String = when (kind) {
        SchematicAnchor.PIN -> app.tr("Pin")
        SchematicAnchor.WIRE_END -> app.tr("Wire end")
        SchematicAnchor.WIRE -> app.tr("Wire")
        SchematicAnchor.LABEL -> app.tr("Label")
        SchematicAnchor.JUNCTION -> app.tr("Junction")
        SchematicAnchor.SHEET_PIN -> app.tr("Sheet pin")
        SchematicAnchor.BUS_ENTRY -> app.tr("Bus entry")
        else -> app.tr("Grid point")
    }

    fun setSchematicPlaceTool(tool: SchematicPlaceTool?) {
        val state = _uiState.value
        if (tool == state.schematicPlaceTool && state.pendingSchematicLabel == null) return
        if (tool != null && (!state.isSchematicView || schDocument == null)) return

        _uiState.update { s ->
            if (tool != null) {
                s.copy(
                    editMode = true,
                    view3D = false,
                    measureMode = false,
                    measureA = null,
                    measureB = null,
                    measureSnapA = false,
                    measureSnapB = false,
                    drawTool = false,
                    routeHint = null,
                    routeHintIsProblem = false,
                    zoneDrawTool = false,
                    zoneOutlinePoints = emptyList(),
                    zoneSheetMode = null,
                    shapeDrawTool = null,
                    shapeDrawPoints = emptyList(),
                    textSheetMode = null,
                    shapeSheetState = null,
                    schematicWireTool = false,
                    schematicWireHint = null,
                    schematicPlaceTool = tool,
                    pendingSchematicLabel = null,
                    schematicDialog = null,
                    annotateSheetShown = false,
                    selection = null,
                    highlightWholeNet = false,
                    activeEditSheet = null,
                    demoStroke = null,
                )
            } else {
                s.copy(
                    schematicPlaceTool = null,
                    pendingSchematicLabel = null,
                    schematicDialog = null,
                )
            }
        }
    }

    private fun handleSchematicPlaceTap(
        board: LoadedBoard,
        point: PointD,
        tolerance: Double,
        tool: SchematicPlaceTool,
    ) {
        if (!_uiState.value.canEdit || schDocument == null) return
        val snapRadius = (tolerance * (16.0 / 12.0)).coerceIn(0.15, 3.0)
        val snapped = SchematicEdit.snap(board, point.x, point.y, SCHEMATIC_GRID, snapRadius) ?: return
        val target = snapped.point

        when (tool) {
            SchematicPlaceTool.LABEL -> {
                _uiState.update { it.copy(pendingSchematicLabel = PendingSchematicLabel(point = target)) }
            }
            SchematicPlaceTool.NO_CONNECT -> {
                performSchematic(Reselect.None) { b, doc ->
                    SchematicEdit.addNoConnect(doc, b, target.x, target.y)
                }
            }
            SchematicPlaceTool.JUNCTION -> {
                performSchematic(Reselect.None) { b, doc ->
                    SchematicEdit.addJunction(doc, b, target.x, target.y)
                }
            }
            SchematicPlaceTool.SHEET -> askForNewSheet(board, target)
        }
    }

    fun confirmSchematicLabel(text: String, kind: Int, angle: Int) {
        val pending = _uiState.value.pendingSchematicLabel ?: return
        val trimmed = text.trim()
        if (trimmed.isEmpty()) return
        _uiState.update {
            it.copy(
                pendingSchematicLabel = null,
                lastLabelKind = kind,
                lastLabelAngle = angle,
            )
        }
        performSchematic(Reselect.None) { board, doc ->
            SchematicEdit.addLabel(doc, board, pending.point.x, pending.point.y, trimmed, kind, angle)
        }
    }

    fun dismissSchematicLabel() {
        _uiState.update { it.copy(pendingSchematicLabel = null) }
    }

    private fun askForNewSheet(board: LoadedBoard, at: PointD) {
        val doc = schDocument ?: return
        val root = board.sheets.firstOrNull()?.file
        val own = board.sheets.getOrNull(board.sheetIndex)?.file
        val files = (0 until doc.fileCount).map { doc.fileName(it) }.filter { it != root && it != own }.sorted()
        _uiState.update { it.copy(schematicDialog = SchematicDialog.NewSheet(at, files)) }
    }

    /** [file]: one of the project's, null for a new one. The new sheet box gets selected. */
    fun addSchematicSheet(at: PointD, name: String, file: String?) {
        dismissSchematicDialog()
        val board = _uiState.value.board ?: return
        val index = (board.sheets.filter { it.parent == board.sheetIndex }.maxOfOrNull { it.sheetItem } ?: -1) + 1
        val sheet = PickedItem(type = ItemType.SCH_SHEET.raw, index = index)

        // KiCad's own box is as large as the user draws it; this one has room for seven pins on a side
        val added = performSchematic(Reselect.Item(sheet)) { b, doc ->
            SchematicEdit.addSheet(doc, b, at, width = 30.48, height = 20.32, name = name, file = file)
        }
        if (added) setSchematicPlaceTool(null)
    }

    fun openSchematicDialog(dialog: SchematicDialog) {
        if (_uiState.value.canEdit && schDocument != null) _uiState.update { it.copy(schematicDialog = dialog) }
    }

    fun dismissSchematicDialog() {
        _uiState.update { if (it.schematicDialog != null) it.copy(schematicDialog = null) else it }
    }

    fun renameSchematicItem(item: PickedItem, name: String) {
        dismissSchematicDialog()
        performSchematic(Reselect.Item(item)) { board, doc ->
            if (item.itemType == ItemType.SCH_SHEET) {
                SchematicEdit.setSheetName(doc, board, item.index, name)
            } else {
                SchematicEdit.setLabelText(doc, board, item.index, name)
            }
        }
    }

    fun importSheetPins(sheet: PickedItem) {
        var added = 0
        val done = performSchematic(Reselect.Item(sheet)) { board, doc ->
            added = SchematicEdit.importSheetPins(doc, board, sheet.index)
        }
        if (done) showToast(app.tr("Pins added: %lld", added), offersUndo = true)
    }

    fun setSchematicLabelShape(label: PickedItem, shape: Int) {
        performSchematic(Reselect.Item(label)) { board, doc ->
            SchematicEdit.setLabelShape(doc, board, label.index, shape)
        }
    }

    /** [near]: above or to the left of the bus. */
    fun takeOutOfBus(info: SchematicItemInfo, nets: List<String>, near: Boolean) {
        dismissSchematicDialog()
        val board = _uiState.value.board ?: return
        val box = board.boundsOf(info.item, wholeNet = false) ?: return
        val tap = lastTapPoint?.takeIf {
            it.x > box.minX - 3 && it.x < box.maxX + 3 && it.y > box.minY - 3 && it.y < box.maxY + 3
        }
        val at = tap ?: PointD(box.midX, box.midY)

        performSchematic(Reselect.Item(info.item)) { b, doc ->
            SchematicEdit.unfoldBus(
                doc, b, info.item.index, at, nets,
                toLeft = !info.busIsFlat && near,
                up = info.busIsFlat && near,
            )
        }
    }

    fun showAnnotateSheet() {
        val state = _uiState.value
        if (!state.isSchematicView || schDocument == null) return
        _uiState.update {
            it.copy(
                editMode = true,
                schematicWireTool = false,
                schematicWireHint = null,
                schematicPlaceTool = null,
                pendingSchematicLabel = null,
                schematicDialog = null,
                demoStroke = null,
                annotateSheetShown = true,
            )
        }
    }

    fun dismissAnnotateSheet() {
        _uiState.update { if (it.annotateSheetShown) it.copy(annotateSheetShown = false) else it }
    }

    fun annotateSchematic(order: Int, reset: Boolean) {
        _uiState.update {
            it.copy(
                annotateSheetShown = false,
                lastAnnotateOrder = order,
                lastAnnotateReset = reset,
            )
        }
        var changed = 0
        val ok = performSchematic(Reselect.None) { board, doc ->
            changed = SchematicEdit.annotate(doc, board, order, reset)
        }
        if (!ok) return
        if (changed == 0) {
            showToast(app.tr("All symbols already have a number"))
        } else {
            showToast(app.tr("References changed: %lld", changed), offersUndo = true)
        }
    }

    private fun runMultiSelectDemo(board: LoadedBoard, target: Int) {
        setEditMode(true)
        setSelectTool(true)
        val b = board.boundsOf(PickedItem.footprint(target), wholeNet = false) ?: return
        val rect = SelectRect(PointD(b.minX - 12.0, b.minY - 8.0), PointD(b.maxX + 12.0, b.maxY + 8.0))
        val state = _uiState.value
        val found = board.pickRect(
            a = rect.start,
            b = rect.end,
            inside = true,
            visible = visibilityBytes(board, state.visibleSlots),
            hiddenKinds = hiddenKindMask(state.hiddenKinds),
            flipped = state.flipped,
        )
        setGroup(board, found)
        _uiState.update { it.copy(selectRect = rect) }
        focus(BoardBounds(rect.start.x, rect.start.y, rect.end.x, rect.end.y), minSize = 30.0, reserveRight = true)
    }

    private fun runTextPropsDemo(board: LoadedBoard) {
        setEditMode(true)
        val doc = document ?: return
        val count = board.drawingCount(ItemType.TEXT)
        var chosen: PickedItem? = null
        var fallback: PickedItem? = null
        for (i in 0 until count) {
            val candidate = PickedItem(type = ItemType.TEXT.raw, index = i)
            val props = board.textProps(candidate, doc) ?: continue
            if (props.role == TextRole.BOARD) {
                chosen = candidate
                break
            }
            if (fallback == null) {
                fallback = candidate
            }
        }
        val item = chosen ?: fallback ?: return
        selectItem(board, item, listOf(item), tapPoint = null)
        board.boundsOf(item, wholeNet = false)?.let { focus(it, minSize = 18.0, reserveRight = true) }
        openTextProperties()
    }

    private fun runDrawShapeDemo(board: LoadedBoard) {
        setEditMode(true)
        startShapeDrawTool(ShapeKind.POLYGON)
        val b = board.bounds
        val cx = b.midX
        val cy = (b.minY + b.maxY) / 2.0
        val pts = listOf(
            PointD(cx - 10.0, cy - 6.0),
            PointD(cx + 10.0, cy - 6.0),
            PointD(cx + 4.0, cy + 8.0),
        )
        for (p in pts) {
            addShapePoint(p)
        }
        focus(
            BoardBounds(cx - 18.0, cy - 14.0, cx + 18.0, cy + 16.0),
            minSize = 30.0,
            reserveRight = false,
        )
    }

    private fun openBoardSetupDemo(page: BoardSetupPage) {
        if (!_uiState.value.canOpenBoardSetup) return
        closePcbUpdate()
        _uiState.update {
            it.copy(
                activePanel = ActivePanel.BOARD_SETUP,
                activeEditSheet = null,
                zoneSheetMode = null,
                boardSetupPage = page,
                boardSetupSeedPower = (projectRules == null),
            )
        }
    }

    private fun runSchematicToolDemo(demo: String) {
        val board = _uiState.value.board ?: return
        when (demo) {
            "schwire" -> {
                setSchematicWireTool(true)
                val symbol = board.footprints.firstOrNull { !it.reference.startsWith("#") && it.padCount >= 4 }
                    ?: board.footprints.firstOrNull()
                    ?: return
                val pose = board.footprintPose(symbol.id) ?: return
                val start = SchematicEdit.snap(board, pose.position.x, pose.position.y, SCHEMATIC_GRID, 12.0)?.point
                    ?: pose.position

                fun makeStroke(end: PointD): List<PointD> = List(41) { i ->
                    val t = i / 40.0
                    val dx = end.x - start.x
                    val dy = end.y - start.y
                    PointD(
                        x = start.x + dx * t,
                        y = start.y + (if (t < 0.5) 0.0 else dy * (t - 0.5) * 2.0) + 0.35 * sin(t * 15.0),
                    )
                }

                val offsets = listOf(
                    15.24 to 10.16, -15.24 to 10.16, 15.24 to -10.16, -15.24 to -10.16,
                    12.7 to 7.62, -12.7 to 7.62, 10.16 to 5.08,
                )
                var chosen = makeStroke(PointD(start.x + 15.24, start.y + 10.16))
                for ((dx, dy) in offsets) {
                    val candidateEnd = SchematicEdit.snap(
                        board,
                        start.x + dx,
                        start.y + dy,
                        SCHEMATIC_GRID,
                        6.0,
                    )
                    if (candidateEnd != null && candidateEnd.anchorKind != SchematicAnchor.NONE &&
                        hypot(candidateEnd.point.x - start.x, candidateEnd.point.y - start.y) >= 5.0
                    ) {
                        val stroke = makeStroke(candidateEnd.point)
                        if (buildSchematicWire(stroke, snapRadius = 2.0) != null) {
                            chosen = stroke
                            break
                        }
                    }
                }
                buildSchematicWire(chosen, snapRadius = 2.0)
                _uiState.update { it.copy(demoStroke = chosen) }

                val minX = chosen.minOf { it.x }
                val minY = chosen.minOf { it.y }
                val maxX = chosen.maxOf { it.x }
                val maxY = chosen.maxOf { it.y }
                focus(
                    bounds = BoardBounds(minX - 10.0, minY - 10.0, maxX + 10.0, maxY + 10.0),
                    minSize = 30.0,
                    reserveRight = false,
                )
            }

            "schlabel" -> {
                setSchematicPlaceTool(SchematicPlaceTool.LABEL)
                val target = SchematicEdit.snap(board, board.bounds.midX, board.bounds.midY, SCHEMATIC_GRID, 12.0)?.point
                    ?: PointD(board.bounds.midX, board.bounds.midY)
                _uiState.update {
                    it.copy(
                        pendingSchematicLabel = PendingSchematicLabel(
                            point = target,
                            initialText = "SDA",
                        ),
                    )
                }
            }

            "annotate" -> {
                showAnnotateSheet()
            }

            // A sub-sheet with a file of its own above the drawing.
            "schsheet" -> {
                focusAfterRebuild = true
                addSchematicSheet(PointD(25.4, 25.4), "Amplifier", null)
            }

            // A bus with its label and six of its nets taken out.
            "schbus" -> {
                val from = PointD(25.4, 27.94)
                fun line(b: LoadedBoard): Int = b.pick(
                    point = PointD(from.x + 1.27, from.y),
                    tolerance = 0.5,
                    visible = visibilityBytes(b, _uiState.value.visibleSlots),
                    hiddenKinds = 0,
                    flipped = false,
                ).firstOrNull { it.itemType == ItemType.SCH_WIRE }?.index ?: 0

                val drawn = performSchematic(Reselect.None) { b, doc ->
                    SchematicEdit.addBus(doc, b, doubleArrayOf(from.x, from.y, from.x + 35.56, from.y))
                }
                if (drawn) {
                    pendingSchematicEdits.clear()
                    pendingSchematicEdits.add { b, doc ->
                        SchematicEdit.addLabel(doc, b, from.x, from.y, "D[0..7]", LabelKind.LOCAL, 0)
                    }
                    pendingSchematicEdits.add { b, doc ->
                        SchematicEdit.unfoldBus(
                            doc, b, line(b), PointD(from.x + 2.54, from.y), (0 until 6).map { "D$it" },
                            toLeft = false,
                            up = false,
                        )
                    }
                    demoTapAfterEdits = PointD(from.x + 33.02, from.y)
                }
            }

            // A symbol taken with a selection rectangle, copied, and pasted to the right of the sheet.
            "schpaste" -> {
                setSelectTool(true)
                val symbol = board.footprints.firstOrNull { !it.reference.startsWith("#") && it.padCount >= 4 }
                    ?: return
                val b = board.boundsOf(PickedItem.symbol(symbol.id), wholeNet = false) ?: return
                val state = _uiState.value
                val found = board.pickRect(
                    a = PointD(b.minX - 5.0, b.minY - 5.0),
                    b = PointD(b.maxX + 5.0, b.maxY + 5.0),
                    inside = true,
                    visible = visibilityBytes(board, state.visibleSlots),
                    hiddenKinds = hiddenKindMask(state.hiddenKinds),
                    flipped = state.flipped,
                )
                setGroup(board, found)
                if (!copyGroup()) return
                val sheet = board.bounds
                lastTapPoint = PointD(sheet.maxX + 30.0, (sheet.minY + sheet.maxY) / 2.0)
                pasteClipboard()
                focus(
                    BoardBounds(sheet.minX, sheet.minY, sheet.maxX + 30.0 + (b.maxX - b.minX), sheet.maxY),
                    minSize = 30.0,
                    reserveRight = true,
                )
            }

            "erc" -> {
                val visible = visibilityBytes(board, _uiState.value.visibleSlots)
                var targetWire: PickedItem? = null

                for (fp in board.footprints) {
                    if (fp.reference.startsWith("#")) continue
                    val b = board.boundsOf(PickedItem.symbol(fp.id), wholeNet = false) ?: continue
                    val probes = listOf(
                        PointD(b.minX, b.midY),
                        PointD(b.maxX, b.midY),
                        PointD(b.midX, b.minY),
                        PointD(b.midX, b.maxY),
                        PointD(b.minX, b.minY),
                        PointD(b.maxX, b.maxY),
                    )
                    for (probe in probes) {
                        val snap = SchematicEdit.snap(board, probe.x, probe.y, SCHEMATIC_GRID, 6.0)
                        if (snap == null || snap.anchorKind != SchematicAnchor.PIN) continue
                        val hits = board.pick(
                            point = snap.point,
                            tolerance = 0.5,
                            visible = visible,
                            hiddenKinds = 0,
                            flipped = false,
                        )
                        val wire = hits.firstOrNull { it.itemType == ItemType.SCH_WIRE }
                        if (wire != null) {
                            targetWire = wire
                            break
                        }
                    }
                    if (targetWire != null) break
                }

                val wire = targetWire
                if (wire != null && performSchematic(Reselect.None) { b, doc ->
                        SchematicEdit.delete(doc, b, wire.toIntArray())
                    }
                ) {
                    openErcAfterRebuild = true
                } else {
                    openPanel(ActivePanel.ERC)
                }
            }
        }
    }

    /**
     * Reference, value and footprint of a symbol: one edit each (null = unchanged), each after
     * the rebuild of the one before.
     */
    private fun setSchematicFields(symbol: Int, reference: String?, value: String?, footprint: String?) {
        val edits = listOf("Reference" to reference, "Value" to value, "Footprint" to footprint)
            .mapNotNull { (name, text) ->
                text?.let { { board: LoadedBoard, doc: SchematicDocument -> SchematicEdit.setField(doc, board, symbol, name, it) } }
            }
        val first = edits.firstOrNull() ?: return
        if (performSchematic(Reselect.Item(PickedItem.symbol(symbol)), first)) {
            pendingSchematicEdits.clear()
            pendingSchematicEdits.addAll(edits.drop(1))
        }
    }

    /** Opens the footprint library to pick the selected symbol's footprint; the field sheet stays. */
    fun chooseSymbolFootprint() {
        val state = _uiState.value
        if (!state.isSchematicView) return
        _uiState.update { it.copy(placementSheet = PlacementSheet.LIBRARY, footprintPicking = true) }
        showLibrary(state.browser.library, state.browser.query, state.browser.selected)
    }

    /** The footprint shown in the library goes to the field sheet. */
    fun pickLibraryFootprint() {
        val id = _uiState.value.browser.selected ?: return
        closePlacement()
        _uiState.update { it.copy(pickedFootprint = id.toString()) }
    }

    fun pickedFootprintUsed() {
        _uiState.update { it.copy(pickedFootprint = null) }
    }

    // ---- Update PCB from schematic (Phase 6) ------------------------------------------------

    /**
     * "Update PCB from schematic" from either view. A board that nothing is on yet gets its layers and its
     * outline first.
     */
    fun updatePcb() {
        val state = _uiState.value
        val board = state.board ?: return
        if (!state.canUpdatePcb) return
        when {
            board.isSchematic -> {
                val project = state.project
                if (project != null && !project.hasBoard) {
                    // it gets its file with the first save
                    _uiState.update { it.copy(project = project.copy(board = ProjectArchive.newBoard(project.schematicFiles))) }
                }
                updatePcbAfterSwitch = true
                switchView()
            }
            board.isBlank -> {
                dropPcbPlan()
                _uiState.update {
                    it.copy(
                        pcbUpdateShown = true,
                        pcbNeedsStart = true,
                        pcbUpdate = null,
                        pcbUpdateError = null,
                        activePanel = null,
                        activeEditSheet = null,
                    )
                }
            }
            else -> planPcbUpdate()
        }
    }

    private fun continuePcbUpdate() {
        if (!updatePcbAfterSwitch) return
        updatePcbAfterSwitch = false
        updatePcb()
    }

    /** The layers and the outline of a blank board, then the comparison with the schematic. */
    fun startBoard(layers: Int, width: Double, height: Double) {
        val state = _uiState.value
        if (!state.pcbNeedsStart || !state.canEdit) return // a second tap
        updatePcbAfterRebuild = true
        _uiState.update { it.copy(pcbNeedsStart = false, pcbUpdateRunning = true) }
        if (!perform(Reselect.None) { board, doc -> board.start(layers, width, height, doc) }) {
            updatePcbAfterRebuild = false
            _uiState.update { it.copy(pcbNeedsStart = true, pcbUpdateRunning = false) }
        }
    }

    /** Compares the project's schematic (with its unsaved edits) with the open board. */
    fun planPcbUpdate() {
        val state = _uiState.value
        val board = state.board ?: return
        val project = state.project ?: return
        if (!state.canUpdateFromSchematic || !state.canEdit || state.pcbUpdateRunning) return

        dropPcbPlan()
        val generation = pcbUpdateGeneration
        val parkedSchematic = parkedView?.board?.takeIf { it.isSchematic }
        _uiState.update {
            it.copy(
                pcbUpdateShown = true,
                pcbUpdateRunning = true,
                pcbUpdate = null,
                pcbUpdateError = null,
                activePanel = null,
                activeEditSheet = null,
            )
        }

        viewModelScope.launch {
            var libraries = state.libraries
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val own = if (parkedSchematic == null) {
                        LoadedBoard.loadSchematic(project.schematicFiles, root = -1, name = project.name)
                    } else {
                        null
                    }
                    val schematic = parkedSchematic ?: own!!
                    val plan = try {
                        PcbUpdatePlan.create(schematic, board)
                    } catch (t: Throwable) {
                        own?.close()
                        throw t
                    }
                    if (plan == null) {
                        own?.close()
                        throw NetloomException(app.tr("The schematic could not be compared with the board."))
                    }
                    libraries = library.state()
                    for (id in plan.neededFootprints) {
                        val footprint = library.read(id) ?: continue
                        // A library file that cannot be used leaves its line in the report as it is.
                        runCatching { plan.resolveFootprint(footprint.id, footprint.text) }
                    }
                    Triple(plan, own, PcbUpdateReport.fromPlan(plan))
                }
            }
            _uiState.update { it.copy(libraries = libraries) }

            if (generation != pcbUpdateGeneration) {
                result.getOrNull()?.let { (plan, own, _) ->
                    plan.close()
                    own?.close()
                }
                return@launch
            }

            result.onSuccess { (plan, own, report) ->
                pcbPlan = plan
                pcbPlanSchematic = own
                _uiState.update { it.copy(pcbUpdateRunning = false, pcbUpdate = report, pcbUpdateError = null) }
            }.onFailure { error ->
                val msg = localizeError(error, app.tr("The schematic could not be compared with the board."))
                _uiState.update { it.copy(pcbUpdateRunning = false, pcbUpdate = null, pcbUpdateError = msg) }
            }
        }
    }

    /** Applies the plan on screen as one undo step; saving stays with the user. */
    fun applyPcbUpdate() {
        val plan = pcbPlan
        if (plan == null || plan.board !== _uiState.value.board) {
            planPcbUpdate() // the board changed since the plan was made
            return
        }
        if (perform(Reselect.None) { _, doc -> plan.apply(doc) }) {
            _uiState.update { it.copy(selection = null) }
            closePcbUpdate()
            setEditMode(true)
            showToast(app.tr("The board was updated from the schematic."), offersUndo = true)
        }
    }

    fun closePcbUpdate() {
        dropPcbPlan()
        _uiState.update {
            it.copy(
                pcbUpdateShown = false,
                pcbNeedsStart = false,
                pcbUpdateRunning = false,
                pcbUpdate = null,
                pcbUpdateError = null,
            )
        }
    }

    /** Frees the plan and lets a comparison still running end without a result. */
    private fun dropPcbPlan() {
        pcbUpdateGeneration += 1
        pcbPlan?.close()
        pcbPlan = null
        pcbPlanSchematic?.close()
        pcbPlanSchematic = null
    }

    // ---- Boards from scratch, new part & locations ------------------------------------------

    fun openPlacement(
        sheet: PlacementSheet,
        demo: Boolean = false,
        initialLocationId: String? = null,
    ) {
        val state = _uiState.value
        val needsBoard = sheet == PlacementSheet.OUTLINE || sheet == PlacementSheet.LIBRARY
        if (needsBoard && (document == null || state.isViewOnly)) return
        if (sheet == PlacementSheet.SYMBOLS && (schDocument == null || !state.isSchematicView)) return
        if (sheet == PlacementSheet.VOLTAGE_DROP) {
            val board = state.board?.takeIf { !it.isSchematic } ?: return
            flow.prepare(board, state.selection?.item)
        }
        closePcbUpdate()
        _uiState.update {
            it.copy(
                placementSheet = sheet,
                partMakerDemo = sheet == PlacementSheet.NEW_PART && demo,
                activePanel = null,
                activeEditSheet = null,
                zoneSheetMode = null,
                textSheetMode = null,
                shapeSheetState = null,
                schematicWireTool = if (sheet == PlacementSheet.SYMBOLS) false else it.schematicWireTool,
                schematicWireHint = if (sheet == PlacementSheet.SYMBOLS) null else it.schematicWireHint,
                schematicPlaceTool = if (sheet == PlacementSheet.SYMBOLS) null else it.schematicPlaceTool,
                pendingSchematicLabel = if (sheet == PlacementSheet.SYMBOLS) null else it.pendingSchematicLabel,
                annotateSheetShown = false,
                demoStroke = if (sheet == PlacementSheet.SYMBOLS) null else it.demoStroke,
                locationsState = it.locationsState.copy(
                    initialLocationId = if (sheet == PlacementSheet.LOCATIONS) initialLocationId else null,
                ),
            )
        }
        if (sheet == PlacementSheet.LIBRARY) {
            showLibrary(state.browser.library, state.browser.query, state.browser.selected)
        }
        if (sheet == PlacementSheet.SYMBOLS) {
            val browser = state.symbolBrowser
            showSymbols(browser.library, browser.query, browser.selected)
        }
    }

    fun closePlacement() {
        browserGeneration += 1
        _uiState.update {
            it.copy(
                placementSheet = null,
                partMakerDemo = false,
                footprintPicking = false,
                browser = it.browser.copy(loading = false),
                symbolBrowser = it.symbolBrowser.copy(loading = false),
                locationsState = it.locationsState.copy(initialLocationId = null),
            )
        }
        replacePreview(null)
        symbolGeneration += 1
        replaceSymbolPreview(null)
    }

    // ---- Footprint and symbol editor (core/PartEditor.kt) -----------------------------------

    fun openPartEditor(request: PartEditRequest) {
        closePlacement()
        closePcbUpdate()
        val old = _uiState.value.partEditor
        _uiState.update { it.copy(partEditor = PartEditorModel(app, request), activePanel = null, activeEditSheet = null) }
        old?.close()
    }

    fun closePartEditor() {
        val old = _uiState.value.partEditor ?: return
        old.recovery.drop() // saved, or given up in the editor's own dialog
        _uiState.update { it.copy(partEditor = null) }
        old.close()
    }

    fun newPart(kind: PartKind) = openPartEditor(PartEditRequest(kind = kind, text = null, name = null))

    private fun openPartFile(uri: Uri) {
        // another file is not opened over changes that would be lost
        if (_uiState.value.partEditor?.modified == true) {
            _uiState.value.partEditor?.show(app.tr("You have unsaved changes"), isError = true)
            return
        }
        takePersistablePermission(uri)
        viewModelScope.launch {
            val read = withContext(Dispatchers.IO) { runCatching { FileReader.read(app, uri) to FileWriter.canWrite(app, uri) } }
            read.onSuccess { (file, writable) ->
                val kind = PartKind.of(file.name) ?: return@onSuccess
                openPartEditor(
                    PartEditRequest(kind = kind, text = file.data, name = null, uri = uri.takeIf { writable }, fileName = file.name),
                )
            }.onFailure { e ->
                showToast(localizeError(e, app.tr("The file could not be opened.")))
            }
        }
    }

    /** The footprint on show in the browser, as a new part. */
    fun editFootprintCopy() {
        val footprint = _uiState.value.browser.preview?.footprint ?: return
        openPartEditor(PartEditRequest(kind = PartKind.FOOTPRINT, text = footprint.text, name = null))
    }

    fun editSymbolCopy() {
        val preview = _uiState.value.symbolBrowser.preview ?: return
        openPartEditor(PartEditRequest(kind = PartKind.SYMBOL, text = preview.text, name = preview.id.name))
    }

    /** A part of the libraries inside the app ("Library:Name"), for automatic pictures. */
    private fun openLibraryPart(kind: PartKind, id: String) {
        viewModelScope.launch {
            val at = FootprintId(library = id.substringBefore(':'), name = id.substringAfter(':'))
            val text = withContext(Dispatchers.IO) {
                runCatching {
                    if (kind == PartKind.FOOTPRINT) {
                        val packs = library.state().libraries.filter { it.origin != FootprintOrigin.EXAMPLES }
                        packs.firstNotNullOfOrNull { pack ->
                            library.search(pack, at.name, MAX_LISTED_FOOTPRINTS).items.firstOrNull { it == at }
                        }?.let { library.read(it)?.text }
                    } else {
                        symbols.read(at)
                    }
                }.getOrNull()
            } ?: return@launch
            openPartEditor(PartEditRequest(kind = kind, text = text, name = if (kind == PartKind.SYMBOL) at.name else null))
        }
    }

    val canPlacePart: Boolean
        get() {
            val state = _uiState.value
            return state.canEdit && state.isSchematicView == (state.partEditor?.kind == PartKind.SYMBOL)
        }

    /** Puts the part of the editor on the open board or schematic. */
    fun placePart(library: String) {
        val editor = _uiState.value.partEditor ?: return
        val text = editor.ownText()
        val id = "$library:${editor.name}"
        val unit = editor.unit
        val kind = editor.kind
        closePartEditor()
        if (kind == PartKind.FOOTPRINT) {
            placeFootprint(LibraryFootprint(id = id, text = text), reference = "", value = "", angle = 0.0)
        } else {
            placeSymbol(library, text, unit, angle = 0)
        }
    }

    // ---- Symbols for the schematic ----------------------------------------------------------

    /** Lists the symbols of [library] (null = all) that match [query] and shows [selected] or the first. */
    private fun showSymbols(library: String?, query: String, selected: FootprintId?) {
        symbolGeneration += 1
        val generation = symbolGeneration
        _uiState.update { it.copy(symbolBrowser = it.symbolBrowser.copy(library = library, query = query, loading = true)) }
        viewModelScope.launch {
            val (names, title, matches) = withContext(Dispatchers.IO) {
                Triple(symbols.libraries, symbols.title, symbols.search(query, library, MAX_LISTED_FOOTPRINTS))
            }
            if (generation != symbolGeneration) return@launch
            _uiState.update {
                it.copy(
                    symbolBrowser = it.symbolBrowser.copy(
                        libraries = names,
                        title = title,
                        matches = matches,
                        loading = false,
                        error = null,
                    ),
                )
            }
            selectSymbol(selected?.takeIf { it in matches.items } ?: matches.items.firstOrNull())
        }
    }

    fun selectSymbolLibrary(name: String?) = showSymbols(name, query = "", selected = null)

    fun searchSymbols(query: String) {
        val browser = _uiState.value.symbolBrowser
        if (query != browser.query) showSymbols(browser.library, query, selected = null)
    }

    /** Reads a symbol and shows it on a sheet of its own. */
    fun selectSymbol(id: FootprintId?) {
        symbolGeneration += 1
        val generation = symbolGeneration
        _uiState.update {
            it.copy(symbolBrowser = it.symbolBrowser.copy(selected = id, loading = id != null, error = null))
        }
        if (id == null) {
            replaceSymbolPreview(null)
            return
        }
        if (id == _uiState.value.symbolBrowser.preview?.id) {
            _uiState.update { it.copy(symbolBrowser = it.symbolBrowser.copy(loading = false)) }
            return
        }

        viewModelScope.launch {
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val text = symbols.read(id) ?: throw NetloomException(app.tr("The file could not be opened."))
                    val board = LoadedBoard.loadSymbolPreview(text, id.name)
                    val units = NativeCore.symbolUnitCount(text).coerceAtLeast(1)
                    SymbolPreview(id, text, board, board.previewFitBounds(PickedItem.symbol(0)), units)
                }
            }
            if (generation != symbolGeneration) {
                result.getOrNull()?.board?.close()
                return@launch
            }
            _uiState.update {
                it.copy(
                    symbolBrowser = it.symbolBrowser.copy(
                        loading = false,
                        error = result.exceptionOrNull()?.let { e -> localizeError(e, app.tr("The file could not be opened.")) },
                    ),
                )
            }
            replaceSymbolPreview(result.getOrNull())
        }
    }

    private fun replaceSymbolPreview(next: SymbolPreview?) {
        val old = _uiState.value.symbolBrowser.preview
        _uiState.update { it.copy(symbolBrowser = it.symbolBrowser.copy(preview = next)) }
        if (old !== next) old?.board?.close()
    }

    /** Places the symbol on show in the middle of the sheet, selected for moving. */
    fun placeSymbol(unit: Int, angle: Int) {
        val preview = _uiState.value.symbolBrowser.preview ?: return
        closePlacement()
        placeSymbol(preview.id.library, preview.text, unit.coerceIn(1, preview.units), angle)
    }

    /** A symbol in the middle of the sheet, or beside what is there, on KiCad's 1.27 mm grid, selected; new symbols come after the others. */
    private fun placeSymbol(library: String, text: ByteArray, unit: Int, angle: Int) {
        val board = _uiState.value.board ?: return
        val grid = 1.27
        val x = Math.round(board.bounds.midX / grid) * grid
        val y = Math.round(board.bounds.midY / grid) * grid
        val index = board.footprints.size
        focusAfterRebuild = true
        val placed = performSchematic(Reselect.Item(PickedItem.symbol(index))) { b, doc ->
            SchematicEdit.addSymbol(doc, b, library, text, unit, x, y, angle)
        }
        if (!placed) focusAfterRebuild = false
    }

    /** A project as KiCad starts one, with an empty schematic and an empty board; the schematic opens for editing. */
    fun newProject(typed: String) {
        closePlacement()
        if (_uiState.value.unsavedEdits) {
            _uiState.update { it.copy(pendingAction = PendingAction.NewProject(typed)) }
            return
        }
        if (_uiState.value.isLoading || _uiState.value.isSaving) return

        startLoad(typed.ifBlank { app.tr("New project") })
        viewModelScope.launch {
            var opened: OpenedFolder? = null
            val result = loadOnBackground {
                val made = openedFolder(ProjectContainer.newProject(app, typed))
                opened = made
                made.payload
            }
            finishLoad(
                result = result,
                fileUri = opened?.boardUri,
                fileWritable = opened?.boardUri != null,
                project = opened?.project,
                folderUri = opened?.container?.folderUri,
                fileUris = opened?.uris.orEmpty(),
                newContainer = opened?.container,
            )
            if (result.isSuccess && _uiState.value.board != null) {
                noteProjectWritten() // it has no file yet
                setEditMode(true)
            }
        }
    }

    /** The symbol browser, as soon as the schematic can be edited. */
    fun openSymbolsWhenReady() {
        if (schDocument != null) openPlacement(PlacementSheet.SYMBOLS) else symbolsWhenEditing = true
    }

    /** A new board with a rectangular outline in the middle of the page, opened for editing. */
    fun newBoard(typed: String, layers: Int, width: Double, height: Double) {
        closePlacement()
        if (_uiState.value.unsavedEdits) {
            _uiState.update { it.copy(pendingAction = PendingAction.NewBoard(typed, layers, width, height)) }
            return
        }
        if (_uiState.value.isLoading || _uiState.value.isSaving) return

        val name = typed.trim().ifEmpty { app.tr("New board") }
        startLoad(name)
        viewModelScope.launch {
            val result = loadOnBackground {
                val doc = BoardDocument.createNew(layers)
                try {
                    val x0 = roundHalfAwayFromZero(148.5 - width / 2)
                    val y0 = roundHalfAwayFromZero(105.0 - height / 2)
                    LoadedBoard.load(doc, name = name, fileSize = 0).use { empty ->
                        empty.addOutline(listOf(PointD(x0, y0), PointD(x0 + width, y0 + height)), doc)
                    }
                    LoadedPayload(LoadedBoard.load(doc, name = name, fileSize = 0), doc)
                } catch (t: Throwable) {
                    doc.close()
                    throw t
                }
            }
            finishLoad(
                result = result,
                fileUri = null,
                fileWritable = false,
                project = null,
                folderUri = null,
                fileUris = emptyMap(),
            )
            if (result.isSuccess) setEditMode(true)
        }
    }

    /** Outline rectangle to start from: around what is on the board, else 100 x 80 mm mid-page. */
    fun outlineSuggestion(): BoardBounds {
        val board = _uiState.value.board
        if (board == null || !board.hasContent || board.bounds.width < 1.0 || board.bounds.height < 1.0) {
            return BoardBounds(98.5, 65.0, 198.5, 145.0)
        }
        val b = board.bounds
        return BoardBounds(floor(b.minX - 2), floor(b.minY - 2), ceil(b.maxX + 2), ceil(b.maxY + 2))
    }

    fun addOutline(x: Double, y: Double, width: Double, height: Double) {
        closePlacement()
        perform(Reselect.None) { board, doc ->
            board.addOutline(listOf(PointD(x, y), PointD(x + width, y + height)), doc)
        }
    }

    /** Shows the footprints of the library called [name] (else of the first one) that match [query]. */
    private fun showLibrary(name: String, query: String, selected: FootprintId?) {
        browserGeneration += 1
        val generation = browserGeneration
        _uiState.update { it.copy(browser = it.browser.copy(query = query, loading = true)) }
        viewModelScope.launch {
            val (libraries, entry, matches) = withContext(Dispatchers.IO) {
                val found = library.state()
                val entry = found.libraries.firstOrNull { it.name == name }
                    ?: found.libraries.first { it.name == found.firstLibraryName }
                Triple(found, entry, library.search(entry, query, MAX_LISTED_FOOTPRINTS))
            }
            if (generation != browserGeneration) return@launch
            _uiState.update {
                it.copy(
                    libraries = libraries,
                    browser = it.browser.copy(library = entry.name, matches = matches, loading = false, error = null),
                )
            }
            selectLibraryFootprint(selected?.takeIf { it in matches.items } ?: matches.items.firstOrNull())
        }
    }

    fun selectLibrary(name: String) = showLibrary(name, query = "", selected = null)

    /** Searches the open library as the user types and shows the best match. */
    fun searchLibrary(query: String) {
        val browser = _uiState.value.browser
        if (query != browser.query) showLibrary(browser.library, query, selected = null)
    }

    /** A library folder picked in the system's file browser. */
    fun chooseLibraryFolder(treeUri: Uri?) {
        if (treeUri == null) return
        _uiState.update { it.copy(browser = it.browser.copy(loading = true)) }
        viewModelScope.launch {
            val libraries = withContext(Dispatchers.IO) { library.choose(treeUri) }
            _uiState.update { it.copy(libraries = libraries, browser = it.browser.copy(loading = false)) }
            val state = _uiState.value
            if (state.placementSheet == PlacementSheet.LIBRARY) {
                showLibrary(libraries.firstLibraryName, query = "", selected = null)
            } else if (state.pcbUpdateShown) {
                planPcbUpdate() // the new folder may have the missing footprints
            }
        }
    }

    /** Reads a footprint of the open library and shows it. */
    fun selectLibraryFootprint(id: FootprintId?) {
        browserGeneration += 1
        val generation = browserGeneration
        _uiState.update {
            it.copy(browser = it.browser.copy(selected = id, loading = id != null, error = null))
        }
        if (id == null) {
            replacePreview(null)
            return
        }
        if (id.toString() == _uiState.value.browser.preview?.footprint?.id) {
            _uiState.update { it.copy(browser = it.browser.copy(loading = false)) }
            return
        }

        viewModelScope.launch {
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val footprint = library.read(id)
                        ?: throw NetloomException(app.tr("The file could not be opened."))
                    val board = LoadedBoard.loadFootprintPreview(footprint.text, id.name)
                    val fit = board.previewFitBounds(PickedItem.footprint(0))
                    FootprintPreview(footprint, board, fit)
                }
            }
            if (generation != browserGeneration) {
                result.getOrNull()?.board?.close()
                return@launch
            }
            val error = result.exceptionOrNull()
            _uiState.update {
                it.copy(
                    browser = it.browser.copy(
                        loading = false,
                        error = error?.let { e ->
                            localizeError(e, app.tr("The file could not be opened."))
                        },
                    ),
                )
            }
            replacePreview(result.getOrNull())
        }
    }

    private fun replacePreview(next: FootprintPreview?) {
        val old = _uiState.value.browser.preview
        _uiState.update { it.copy(browser = it.browser.copy(preview = next)) }
        if (old !== next) old?.board?.close()
    }

    /** Places the footprint on show below the board (as KiCad does), selected for moving. */
    fun placeFootprint(reference: String, value: String, angle: Double, back: Boolean = false) {
        val footprint = _uiState.value.browser.preview?.footprint ?: return
        closePlacement()
        placeFootprint(footprint, reference, value, angle, back = back)
    }

    /** Puts a picture on the board; it belongs to no library: the name in the file. */
    fun placePicture(text: ByteArray, back: Boolean) {
        closePlacement()
        placeFootprint(LibraryFootprint(id = "", text = text), reference = "", value = "", angle = 0.0, back = back)
    }

    private fun placeFootprint(
        footprint: LibraryFootprint,
        reference: String,
        value: String,
        angle: Double,
        focus: Boolean = true,
        back: Boolean = false,
    ) {
        val board = _uiState.value.board ?: return
        val b = board.bounds
        val position = if (board.hasContent) {
            PointD(roundHalfAwayFromZero(b.midX), roundHalfAwayFromZero(b.maxY + 10))
        } else {
            PointD(148.5, 105.0)
        }
        setEditMode(true)
        // the new part is dragged into place next: a drawing tool would take the finger
        _uiState.update {
            it.copy(
                drawTool = false,
                zoneDrawTool = false,
                zoneOutlinePoints = emptyList(),
                shapeDrawTool = null,
                shapeDrawPoints = emptyList(),
                selectTool = false,
                selectRect = null,
            )
        }
        focusAfterRebuild = focus
        val placed = perform(Reselect.Footprint(reference, board.footprints.size)) { current, doc ->
            if (back) {
                current.placeFootprint(footprint, position, angle, back = true, reference, value, doc)
            } else {
                current.addFootprint(footprint, position, angle, reference, value, doc)
            }
        }
        if (!placed) focusAfterRebuild = false
    }

    /** CI screenshot: a new board with one of the bundled footprints placed on it. */
    private fun runNewBoardDemo() {
        newBoard(typed = "", layers = 2, width = 60.0, height = 40.0)
        viewModelScope.launch {
            val footprint = withContext(Dispatchers.IO) {
                val examples = library.state().libraries.first { it.origin == FootprintOrigin.EXAMPLES }
                val found = library.search(examples, "", MAX_LISTED_FOOTPRINTS).items
                val preferred = found.firstOrNull { it.name == "R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal" }
                    ?: found.firstOrNull()
                preferred?.let { library.read(it) }
            } ?: return@launch
            uiState.first { it.hasDocument && !it.isLoading && it.editMode }
            placeFootprint(footprint, reference = "R1", value = "10k", angle = 0.0, focus = false)
            val placed = uiState.first { !it.isRebuilding && (it.board?.footprints?.isNotEmpty() == true) }
            placed.board?.let { focus(it.bounds, minSize = 10.0, reserveRight = true) }
        }
    }

    // ---- Projects and locations (App/ProjectLocations.swift) --------------------------------

    /** Links a picked SAF tree folder as a location and scans it for KiCad projects. */
    fun addLocation(treeUri: Uri) {
        viewModelScope.launch {
            val outcome = withContext(Dispatchers.IO) {
                runCatching {
                    locationsStore.addLocation(_uiState.value.locationsState.locations, treeUri)
                }
            }
            outcome.onSuccess { (nextLocations, location) ->
                _uiState.update { it.copy(locationsState = it.locationsState.copy(locations = nextLocations)) }
                refreshLocation(location)
            }.onFailure {
                reportLocationLinkError()
            }
        }
    }

    /** Removes a linked location, drops its recent entries and releases its persisted permission if unused. */
    fun removeLocation(locationId: String) {
        val locState = _uiState.value.locationsState
        val openTrees = listOfNotNull(projectTreeUri?.toString(), projectFolderUri?.toString())
        val (nextLocations, nextRecents) = locationsStore.removeLocation(
            locations = locState.locations,
            recents = locState.recents,
            locationId = locationId,
            libraryTreeUri = library.treeUriString(),
            openProjectTreeUris = openTrees,
        )
        _uiState.update { state ->
            state.copy(
                locationsState = state.locationsState.copy(
                    locations = nextLocations,
                    recents = nextRecents,
                    projects = state.locationsState.projects - locationId,
                    scanning = state.locationsState.scanning - locationId,
                    problems = state.locationsState.problems - locationId,
                ),
            )
        }
    }

    /** Scans [location] for KiCad projects on `Dispatchers.IO` using `SafTree`. */
    fun refreshLocation(location: ProjectLocation) {
        if (location.id in _uiState.value.locationsState.scanning) return
        _uiState.update { state ->
            state.copy(
                locationsState = state.locationsState.copy(
                    scanning = state.locationsState.scanning + location.id,
                    problems = state.locationsState.problems - location.id,
                ),
            )
        }
        viewModelScope.launch {
            val outcome = withContext(Dispatchers.IO) {
                runCatching { LocationScanner.projects(app, location) }
            }
            _uiState.update { state ->
                val locState = state.locationsState
                if (locState.locations.none { it.id == location.id }) {
                    return@update state.copy(
                        locationsState = locState.copy(scanning = locState.scanning - location.id),
                    )
                }
                val nextScanning = locState.scanning - location.id
                outcome.fold(
                    onSuccess = { found ->
                        state.copy(
                            locationsState = locState.copy(
                                scanning = nextScanning,
                                projects = locState.projects + (location.id to found),
                                problems = locState.problems - location.id,
                            ),
                        )
                    },
                    onFailure = { err ->
                        val msg = err.message?.takeIf { it.isNotBlank() } ?: app.tr("The folder could not be read.")
                        state.copy(
                            locationsState = locState.copy(
                                scanning = nextScanning,
                                problems = locState.problems + (location.id to msg),
                            ),
                        )
                    },
                )
            }
        }
    }

    /** Opens a KiCad project found inside a linked location and remembers it in recents. */
    fun openLocationProject(entry: ProjectEntry, location: ProjectLocation) {
        if (_uiState.value.unsavedEdits) {
            _uiState.update {
                it.copy(
                    pendingAction = PendingAction.OpenLocationProject(
                        treeUri = location.uri,
                        folderUri = entry.folderUri,
                        displayName = entry.name,
                        recentEntry = entry,
                        recentLocation = location,
                    ),
                )
            }
            return
        }
        if (_uiState.value.isLoading || _uiState.value.isSaving) return
        val nextRecents = locationsStore.noteOpenedProject(_uiState.value.locationsState.recents, entry, location)
        _uiState.update { it.copy(locationsState = it.locationsState.copy(recents = nextRecents)) }
        openLocationProject(location.uri, entry.folderUri, entry.name)
    }

    private fun openLocationProject(treeUri: Uri, folderUri: Uri, displayName: String) {
        if (_uiState.value.unsavedEdits) {
            _uiState.update {
                it.copy(pendingAction = PendingAction.OpenLocationProject(treeUri, folderUri, displayName))
            }
            return
        }
        if (_uiState.value.isLoading || _uiState.value.isSaving) return

        startLoad(displayName)
        viewModelScope.launch {
            var foundProject: ProjectFiles? = null
            var boardUri: Uri? = null
            var writable = false
            var urisByName: Map<String, Uri> = emptyMap()

            val result = loadOnBackground {
                if (folderUri.scheme == "file") {
                    val path = folderUri.path ?: throw NetloomException(app.tr("The folder could not be read."))
                    val files = FileReader.readLocalProjectDir(app, File(path))
                        ?: throw NetloomException(app.tr("The file could not be opened."))
                    val project = ProjectFiles.from(files, displayName)
                        ?: throw NetloomException(app.tr("The file could not be opened."))
                    foundProject = project
                    loadProjectInitial(project)
                } else {
                    val read = FileReader.readProjectFolderWithUris(app, treeUri, folderUri)
                    val project = read?.let { ProjectFiles.from(it.files, displayName) }
                    if (project != null) {
                        foundProject = project
                        urisByName = read.urisByName
                        val boardFile = project.board
                        if (boardFile != null && !project.isEagle) {
                            boardUri = read.urisByName[boardFile.name]
                            writable = boardUri != null && FileWriter.canWrite(app, boardUri!!)
                        }
                        loadProjectInitial(project)
                    } else {
                        LoadedPayload(
                            LoadedBoard.loadFabrication(
                                FileReader.readAllFolder(app, treeUri, folderUri),
                                name = displayName,
                            ),
                            null,
                        )
                    }
                }
            }
            finishLoad(
                result = result,
                fileUri = boardUri,
                fileWritable = writable,
                project = foundProject,
                folderUri = if (foundProject != null && folderUri.scheme != "file") folderUri else null,
                fileUris = urisByName,
                treeUri = if (foundProject != null && folderUri.scheme != "file") treeUri else null,
            )
        }
    }

    /** Opens a recent file, folder or location project; reports a clear message if unreachable. */
    fun openRecent(item: RecentItem, closeLocations: Boolean = false) {
        if (_uiState.value.isLoading || _uiState.value.isSaving) return
        val locations = _uiState.value.locationsState.locations
        viewModelScope.launch {
            val reachable = withContext(Dispatchers.IO) {
                locationsStore.canReach(item, locations)
            }
            if (!reachable) {
                val message = app.tr(
                    "“%@” cannot be reached any more. It may have been moved, renamed or deleted.",
                    item.name,
                )
                if (closeLocations) {
                    _uiState.update { it.copy(locationsState = it.locationsState.copy(lastProblem = message)) }
                } else {
                    _uiState.update { it.copy(errorMessage = message) }
                }
                return@launch
            }
            if (_uiState.value.isLoading || _uiState.value.isSaving) return@launch

            val nextRecents = locationsStore.touchRecent(_uiState.value.locationsState.recents, item)
            _uiState.update { it.copy(locationsState = it.locationsState.copy(recents = nextRecents)) }
            if (closeLocations) {
                closePlacement()
            }

            val parsed = Uri.parse(item.uri)
            when {
                item.locationId != null -> openLocationProject(
                    treeUri = Uri.parse(item.treeUri ?: item.uri),
                    folderUri = parsed,
                    displayName = item.name,
                )
                item.isFolder -> openTreeUri(parsed, recordRecent = false)
                else -> openUri(parsed, recordRecent = false)
            }
        }
    }

    fun removeRecent(id: String) {
        val nextRecents = locationsStore.removeRecent(_uiState.value.locationsState.recents, id)
        _uiState.update { it.copy(locationsState = it.locationsState.copy(recents = nextRecents)) }
    }

    fun recentPlaceName(item: RecentItem): String =
        locationsStore.placeName(item, _uiState.value.locationsState.locations)

    fun reportLocationLinkError() {
        _uiState.update {
            it.copy(locationsState = it.locationsState.copy(lastProblem = app.tr("The folder could not be linked.")))
        }
    }

    fun clearLocationProblem() {
        _uiState.update { it.copy(locationsState = it.locationsState.copy(lastProblem = null)) }
    }

    /** CI screenshot helper (`--ez demoLocation true`): copies bundled samples into a demo location. */
    private fun prepareDemoLocation(openSheet: Boolean, openFirst: Boolean) {
        viewModelScope.launch {
            val (nextLocations, nextRecents) = withContext(Dispatchers.IO) {
                locationsStore.ensureDemoLocation(
                    _uiState.value.locationsState.locations,
                    _uiState.value.locationsState.recents,
                )
            }
            _uiState.update { state ->
                state.copy(
                    locationsState = state.locationsState.copy(
                        locations = nextLocations,
                        recents = nextRecents,
                    ),
                )
            }
            val first = nextLocations.firstOrNull()
            if (first != null) {
                refreshLocation(first)
            }
            if (openSheet) {
                openPlacement(
                    sheet = PlacementSheet.LOCATIONS,
                    initialLocationId = if (openFirst) first?.id else null,
                )
            }
        }
    }

    // ---- Drawing tracks (Phase 3) -----------------------------------------------------------

    fun toggleDrawTool() {
        setDrawTool(!_uiState.value.drawTool)
    }

    fun setDrawTool(enabled: Boolean) {
        val state = _uiState.value
        if (enabled == state.drawTool) return
        if (enabled && (state.isViewOnly || document == null)) return

        if (enabled) {
            val chosenSlot = chooseRouteLayer(state)
            _uiState.update { s ->
                s.copy(
                    editMode = true,
                    view3D = false,
                    measureMode = false,
                    measureA = null,
                    measureB = null,
                    measureSnapA = false,
                    measureSnapB = false,
                    drawTool = true,
                    selectTool = false,
                    selectRect = null,
                    zoneDrawTool = false,
                    zoneOutlinePoints = emptyList(),
                    shapeDrawTool = null,
                    shapeDrawPoints = emptyList(),
                    schematicWireTool = false,
                    schematicWireHint = null,
                    schematicPlaceTool = null,
                    pendingSchematicLabel = null,
                    schematicDialog = null,
                    annotateSheetShown = false,
                    selection = null,
                    multiSelection = emptyList(),
                    highlightWholeNet = false,
                    activeEditSheet = null,
                    zoneSheetMode = null,
                    textSheetMode = null,
                    shapeSheetState = null,
                    routeSettings = s.routeSettings.copy(slot = chosenSlot),
                    routeHint = null,
                    routeHintIsProblem = false,
                    demoStroke = null,
                )
            }
        } else {
            _uiState.update { s ->
                s.copy(
                    drawTool = false,
                    routeHint = null,
                    routeHintIsProblem = false,
                    demoStroke = null,
                )
            }
        }
    }

    private fun chooseRouteLayer(state: BoardUiState): Int {
        val copper = state.copperSlots
        if (copper.isEmpty()) return -1
        val current = state.routeSettings.slot
        if (copper.any { it.id == current }) return current
        return (if (state.flipped) copper.last() else copper.first()).id
    }

    fun setRouteLayer(slot: Int) {
        _uiState.update { it.copy(routeSettings = it.routeSettings.copy(slot = slot)) }
    }

    fun setRouteWidth(width: Double) {
        _uiState.update { it.copy(routeSettings = it.routeSettings.copy(width = width)) }
    }

    fun setRouteVia(size: Double, drill: Double) {
        _uiState.update { it.copy(routeSettings = it.routeSettings.copy(viaSize = size, viaDrill = drill)) }
    }

    fun toggleRouteShove() {
        _uiState.update { it.copy(routeSettings = it.routeSettings.copy(shove = !it.routeSettings.shove)) }
    }

    fun toggleRoutePair() {
        val listed = runCatching { openProjectRules(projectRules)?.use { it.diffPairSizes() } }.getOrNull().orEmpty()
            .filter { it.width > 0.0 && it.gap > 0.0 }
            .map { PairSize(it.width, it.gap) }
            .distinct()
        _uiState.update {
            it.copy(
                routeSettings = it.routeSettings.copy(pair = !it.routeSettings.pair),
                pairSizes = listed.ifEmpty { PairSize.COMMON },
            )
        }
    }

    fun setRoutePairSize(size: PairSize) {
        _uiState.update { it.copy(routeSettings = it.routeSettings.copy(pairSize = size)) }
    }

    fun toggleFingerDrawing() {
        val next = !_uiState.value.fingerDrawing
        prefs.edit().putBoolean(KEY_FINGER_DRAW, next).apply()
        _uiState.update { it.copy(fingerDrawing = next) }
    }

    fun buildRoute(points: List<PointD>, tolerance: Double, snapRadius: Double): RoutePreview? {
        val state = _uiState.value
        val board = state.board ?: return null
        if (!state.drawTool || state.isRebuilding || state.isSaving || state.routeSettings.slot < 0) {
            return null
        }
        val preview = board.buildRoute(
            points = points,
            settings = state.routeSettings,
            tolerance = tolerance,
            snapRadius = snapRadius,
            clearance = 0.2,
            project = projectRules,
        )
        updateRouteHint(board, preview)
        return preview
    }

    private fun updateRouteHint(board: LoadedBoard, preview: RoutePreview?) {
        var text: String? = null
        var problem = false

        if (preview != null) {
            when {
                preview.message.isNotEmpty() -> {
                    text = preview.message
                    problem = preview.blocked
                }
                preview.tooClose -> {
                    text = if (preview.partner > 0) {
                        app.tr("Too close to other copper")
                    } else {
                        app.tr("Closer than 0.2 mm to other copper")
                    }
                    problem = true
                }
                preview.ok -> {
                    fun named(net: Int, mm: Double): String {
                        val netName = if (net > 0) board.nets.firstOrNull { it.id == net }?.name else null
                        val length = String.format(Locale.US, "%.2f mm", mm)
                        return if (netName != null) "$netName · $length" else length
                    }
                    text = named(preview.net, preview.length)
                    if (preview.partner > 0) {
                        val difference = String.format(Locale.US, "%.2f mm", abs(preview.length - preview.partnerLength))
                        text = "$text · ${named(preview.partner, preview.partnerLength)} · " +
                            app.tr("Difference: %@", difference)
                    }
                    if (preview.shovedLines > 0) {
                        text = "$text · ${app.tr("Pushed aside: %lld", preview.shovedLines)}"
                    }
                }
            }
        }

        val current = _uiState.value
        if (text != current.routeHint || problem != current.routeHintIsProblem) {
            _uiState.update { it.copy(routeHint = text, routeHintIsProblem = problem) }
        }
    }

    fun finishRoute(route: RoutePreview?): Boolean {
        if (route == null) {
            _uiState.update { it.copy(routeHint = null, routeHintIsProblem = false) }
            return false
        }
        return route.use { r ->
            if (!r.canCommit) {
                if (r.message.isNotEmpty()) {
                    showToast(r.message, isError = r.blocked)
                }
                return@use false
            }

            val note = r.message
            val started = perform(Reselect.None) { board, doc -> board.commitRoute(r, doc) }
            if (started && note.isNotEmpty()) {
                showToast(note)
            }
            started
        }
    }

    /** First stylus touch turns finger drawing off so fingers pan and zoom the board. */
    fun stylusSeen() {
        if (prefs.getBoolean(KEY_STYLUS_SEEN, false)) return
        prefs.edit().putBoolean(KEY_STYLUS_SEEN, true).apply()
        if (_uiState.value.fingerDrawing) {
            prefs.edit().putBoolean(KEY_FINGER_DRAW, false).apply()
            _uiState.update { it.copy(fingerDrawing = false) }
            showToast(app.tr("Stylus draws; fingers move the board"))
        }
    }

    // ---- Design rule check (Phase 4) --------------------------------------------------------

    fun runDRC() {
        val state = _uiState.value
        val board = state.board ?: return
        if (state.drcRunning || state.isViewOnly) return

        drcRunGeneration += 1
        val runGen = drcRunGeneration
        val checkedGen = state.boardGeneration
        val proBytes = projectRules
        val druBytes = designRulesText

        _uiState.update { it.copy(drcRunning = true, drcFocusId = null) }

        viewModelScope.launch {
            val report = withContext(Dispatchers.Default) {
                board.runDRC(project = proBytes, designRules = druBytes)
            }
            if (runGen != drcRunGeneration) return@launch
            _uiState.update {
                it.copy(
                    drcRunning = false,
                    drcReport = report,
                    drcBoardGeneration = checkedGen,
                )
            }
        }
    }

    fun focusDRC(entry: DRCEntry) {
        val state = _uiState.value
        val board = state.board ?: return
        val r = 2.0
        focus(
            bounds = BoardBounds(
                minX = entry.position.x - r,
                minY = entry.position.y - r,
                maxX = entry.position.x + r,
                maxY = entry.position.y + r,
            ),
            minSize = 4.0,
            reserveRight = true,
        )

        var nextSelection = state.selection
        val itemA = entry.itemA
        if (itemA != null) {
            val info = board.describe(itemA)
            if (info.title.isNotEmpty() || info.rows.isNotEmpty()) {
                nextSelection = Selection(
                    item = itemA,
                    info = info,
                    netInfo = if (itemA.net > 0) board.describeNet(itemA.net) else null,
                    candidates = listOfNotNull(entry.itemA, entry.itemB),
                    candidateIndex = 0,
                    tapPoint = null,
                )
            }
        }

        _uiState.update {
            it.copy(
                drcFocusId = entry.id,
                selection = nextSelection,
                highlightWholeNet = false,
            )
        }
    }

    fun clearDRC() {
        _uiState.update { it.copy(drcReport = null, drcFocusId = null, drcBoardGeneration = -1) }
    }

    // ---- Electrical rules check (schematic) -------------------------------------------------

    fun runErc() {
        val state = _uiState.value
        val board = state.board ?: return
        if (state.ercRunning || !board.isSchematic) return

        ercRunGeneration += 1
        val runGen = ercRunGeneration
        val checkedGen = state.schematicGeneration
        val proBytes = projectRules
        val usedProject = proBytes != null && proBytes.isNotEmpty()

        _uiState.update { it.copy(ercRunning = true, ercFocusId = null) }

        viewModelScope.launch {
            val report = withContext(Dispatchers.Default) {
                board.runErc(project = proBytes)
            }
            if (runGen != ercRunGeneration) return@launch
            _uiState.update {
                it.copy(
                    ercRunning = false,
                    ercReport = report,
                    ercSchematicGeneration = checkedGen,
                    ercUsedProjectRules = usedProject,
                )
            }
        }
    }

    fun focusErcEntry(entry: ERCEntry) {
        val board = _uiState.value.board ?: return
        if (!board.isSchematic) return

        if (entry.sheet in board.sheets.indices && entry.sheet != board.sheetIndex) {
            openSheet(entry.sheet, SheetFollowUp.FocusErc(entry))
            return
        }

        applyErcFocus(entry)
    }

    private fun applyErcFocus(entry: ERCEntry) {
        if (entry.items.isNotEmpty() || entry.position.x != 0.0 || entry.position.y != 0.0) {
            val r = 8.0
            focus(
                bounds = BoardBounds(
                    minX = entry.position.x - r,
                    minY = entry.position.y - r,
                    maxX = entry.position.x + r,
                    maxY = entry.position.y + r,
                ),
                minSize = 16.0,
                reserveRight = true,
            )
        }

        _uiState.update { it.copy(ercFocusId = entry.id) }
    }

    fun clearErc() {
        _uiState.update {
            it.copy(
                ercReport = null,
                ercFocusId = null,
                ercSchematicGeneration = -1,
                ercUsedProjectRules = false,
            )
        }
    }

    /**
     * Imports a user-picked `.kicad_pro` or `.kicad_dru` file and immediately re-runs DRC.
     */
    fun importRules(uri: Uri?, preferCustomRules: Boolean = false) {
        if (uri == null) return
        val startBoard = _uiState.value.board ?: return
        if (_uiState.value.isViewOnly) return
        viewModelScope.launch {
            val result = withContext(Dispatchers.IO) {
                runCatching { FileReader.read(app, uri) }
            }
            result.onSuccess { named ->
                val currentBoard = _uiState.value.board
                if (currentBoard == null || _uiState.value.isViewOnly) return@launch
                if (currentBoard !== startBoard &&
                    (startBoard.lineage == 0 || currentBoard.lineage != startBoard.lineage)
                ) {
                    return@launch
                }
                val ext = ProjectFiles.pathExtension(named.name)
                val isDru = when (ext) {
                    "kicad_dru" -> true
                    "kicad_pro" -> false
                    else -> preferCustomRules
                }
                val baseName = ProjectFiles.lastPathComponent(named.name)
                drcRunGeneration += 1
                if (isDru) {
                    designRulesText = named.data
                    _uiState.update { it.copy(designRulesSourceName = baseName, drcRunning = false) }
                } else {
                    projectRules = named.data
                    _uiState.update { it.copy(projectRulesName = baseName, drcRunning = false) }
                }
                runDRC()
            }.onFailure { error ->
                val msg = error.message?.takeIf { it.isNotBlank() } ?: app.tr("The file could not be read.")
                showToast(msg, isError = true)
            }
        }
    }

    // ---- Net class impedance rules (Phase 8) ------------------------------------------------

    /** Opens net class impedance rules for the open PCB from the project's `.kicad_pro` and `.kicad_dru`. */
    fun openNetClassImpedance(): ZRulesHandle? {
        val board = _uiState.value.board ?: return null
        if (board.kind != BoardKind.PCB) return null
        return openZRules(board, projectJson = projectRules, dru = designRulesText)
    }

    /**
     * Writes the `.kicad_dru` file beside the board inside the open SAF project folder, matching
     * `saveDesignRules` in `App/BoardStore.swift`.
     */
    fun saveDesignRules(bytes: ByteArray, onResult: (Boolean) -> Unit = {}) {
        val state = _uiState.value
        val startBoard = state.board
        val folderUri = projectFolderUri
        val treeUri = projectTreeUri
        val project = state.project
        val boardRelPath = project?.board?.name
        if (startBoard == null || folderUri == null || project == null || boardRelPath == null || project.isEagle ||
            !state.canSaveDesignRules || state.isLoading || state.isSaving
        ) {
            onResult(false)
            return
        }

        val parentRel = boardRelPath.substringBeforeLast('/', missingDelimiterValue = "")
        val druFileName = project.designRules?.let { ProjectFiles.lastPathComponent(it.name) }
            ?: "${ProjectFiles.fileStem(boardRelPath)}.kicad_dru"
        val druRelPath = project.designRules?.name
            ?: if (parentRel.isEmpty()) druFileName else "$parentRel/$druFileName"
        val existingUri = projectFileUris[druRelPath]

        _uiState.update { it.copy(isSaving = true) }

        viewModelScope.launch {
            val outcome = withContext(Dispatchers.IO) {
                runCatching {
                    val targetUri = existingUri ?: resolveOrCreateProjectSibling(
                        folderUri = folderUri,
                        treeUri = treeUri,
                        relativePath = druRelPath,
                        fileName = druFileName,
                    )
                    writeToProject { writeBytesAllowEmpty(targetUri, bytes) }
                    targetUri
                }
            }
            _uiState.update { it.copy(isSaving = false) }
            outcome.onSuccess { writtenUri ->
                val current = _uiState.value.board
                val sameBoard = current != null && (
                    current === startBoard ||
                        (startBoard.lineage != 0 && current.lineage == startBoard.lineage)
                    )
                if (sameBoard) {
                    noteProjectWritten()
                    projectFileUris = projectFileUris + (druRelPath to writtenUri)
                    designRulesText = bytes.takeIf { it.isNotEmpty() }
                    val rerunDrc = _uiState.value.drcReport != null || _uiState.value.drcRunning
                    if (rerunDrc) {
                        drcRunGeneration += 1
                    }
                    _uiState.update {
                        it.copy(
                            designRulesSourceName = druFileName,
                            designRulesFileName = druFileName,
                            drcRunning = if (rerunDrc) false else it.drcRunning,
                        )
                    }
                    watch(watchList())
                    if (rerunDrc) {
                        runDRC()
                    }
                }
                showToast(app.tr("Saved: %@", druFileName))
                onResult(true)
            }.onFailure { error ->
                if (error is WriteAccessDeniedException) {
                    _uiState.update { it.copy(canSaveDesignRules = false) }
                } else {
                    watch(watchList()) // the old content was put back, with a new date
                }
                val msg = error.message?.takeIf { it.isNotBlank() } ?: app.tr("The file could not be written.")
                showToast(app.tr("Could not save: %@", msg), isError = true)
                onResult(false)
            }
        }
    }

    /** Writes an exported `.kicad_dru` to a user-picked SAF URI. */
    fun exportDesignRulesToUri(uri: Uri?, bytes: ByteArray, onResult: (Boolean) -> Unit = {}) {
        if (uri == null) {
            onResult(false)
            return
        }
        viewModelScope.launch {
            val outcome = withContext(Dispatchers.IO) {
                runCatching {
                    writeBytesAllowEmpty(uri, bytes)
                    FileReader.displayName(app, uri)
                }
            }
            outcome.onSuccess { savedName ->
                showToast(app.tr("Saved: %@", savedName))
                onResult(true)
            }.onFailure { error ->
                val msg = error.message?.takeIf { it.isNotBlank() } ?: app.tr("The file could not be written.")
                showToast(app.tr("Could not save: %@", msg), isError = true)
                onResult(false)
            }
        }
    }

    // ---- Board setup: .kicad_pro design rules and net classes -------------------------------

    /**
     * Opens a `kp_rules` handle on the open board's `.kicad_pro` bytes together with a snapshot of
     * the starting bytes (for conflict detection on save). Returns `null` if unavailable or invalid.
     */
    fun openProjectRulesEditor(): Pair<ProjectRulesHandle, ByteArray?>? {
        val state = _uiState.value
        if (!state.canOpenBoardSetup) return null
        val initial = projectRules?.copyOf()
        val handle = openProjectRules(initial) ?: return null
        if (state.boardSetupSeedPower && initial == null) {
            runCatching { handle.addClass("Power") }
        }
        return Pair(handle, initial)
    }

    /**
     * Writes the edited `.kicad_pro` next to the board inside the open SAF project folder.
     * Re-reads the file first and refuses if it changed outside Netloom since the sheet opened.
     */
    fun saveProjectRules(
        bytes: ByteArray,
        initialBytes: ByteArray?,
        onResult: (Boolean) -> Unit = {},
    ) {
        val state = _uiState.value
        val startBoard = state.board
        val folderUri = projectFolderUri
        val treeUri = projectTreeUri
        val project = state.project
        val boardRelPath = project?.board?.name
        if (startBoard == null || folderUri == null || project == null || boardRelPath == null || project.isEagle ||
            !state.canSaveDesignRules || state.isLoading || state.isSaving
        ) {
            onResult(false)
            return
        }

        val parentRel = boardRelPath.substringBeforeLast('/', missingDelimiterValue = "")
        val proFileName = project.projectRules?.let { ProjectFiles.lastPathComponent(it.name) }
            ?: "${ProjectFiles.fileStem(boardRelPath)}.kicad_pro"
        val proRelPath = project.projectRules?.name
            ?: if (parentRel.isEmpty()) proFileName else "$parentRel/$proFileName"
        val existingUri = projectFileUris[proRelPath]

        _uiState.update { it.copy(isSaving = true) }

        viewModelScope.launch {
            val outcome = withContext(Dispatchers.IO) {
                runCatching {
                    val currentUri = existingUri ?: findProjectSibling(
                        folderUri = folderUri,
                        treeUri = treeUri,
                        relativePath = proRelPath,
                        fileName = proFileName,
                    )
                    if (currentUri != null) {
                        val onDisk = try {
                            FileReader.read(app, currentUri).data
                        } catch (_: Exception) {
                            throw ProjectRulesConflictException()
                        }
                        val matches = if (initialBytes == null) {
                            onDisk.isEmpty()
                        } else {
                            onDisk.contentEquals(initialBytes)
                        }
                        if (!matches) {
                            throw ProjectRulesConflictException()
                        }
                    } else if (initialBytes != null) {
                        throw ProjectRulesConflictException()
                    }
                    val targetUri = currentUri ?: resolveOrCreateProjectSibling(
                        folderUri = folderUri,
                        treeUri = treeUri,
                        relativePath = proRelPath,
                        fileName = proFileName,
                    )
                    writeToProject { writeBytesAllowEmpty(targetUri, bytes) }
                    targetUri
                }
            }
            _uiState.update { it.copy(isSaving = false) }
            outcome.onSuccess { writtenUri ->
                val current = _uiState.value.board
                val sameBoard = current != null && (
                    current === startBoard ||
                        (startBoard.lineage != 0 && current.lineage == startBoard.lineage)
                    )
                if (sameBoard) {
                    noteProjectWritten()
                    projectFileUris = projectFileUris + (proRelPath to writtenUri)
                    projectRules = bytes.takeIf { it.isNotEmpty() }
                    val rerunDrc = _uiState.value.drcReport != null || _uiState.value.drcRunning
                    if (rerunDrc) {
                        drcRunGeneration += 1
                    }
                    _uiState.update {
                        it.copy(
                            projectRulesName = proFileName,
                            projectRulesFileName = proFileName,
                            drcRunning = if (rerunDrc) false else it.drcRunning,
                        )
                    }
                    watch(watchList())
                    if (rerunDrc) {
                        runDRC()
                    }
                }
                showToast(app.tr("Saved: %@", proFileName))
                onResult(true)
            }.onFailure { error ->
                if (error is ProjectRulesConflictException) {
                    showToast(
                        app.tr("The project file was changed outside Netloom. Open the board again to edit it."),
                        isError = true,
                    )
                    onResult(false)
                    return@onFailure
                }
                if (error is WriteAccessDeniedException) {
                    _uiState.update { it.copy(canSaveDesignRules = false) }
                } else {
                    watch(watchList())
                }
                val msg = error.message?.takeIf { it.isNotBlank() } ?: app.tr("The file could not be written.")
                showToast(app.tr("Could not save: %@", msg), isError = true)
                onResult(false)
            }
        }
    }

    /** Writes an exported `.kicad_pro` to a user-picked SAF URI. */
    fun exportProjectRulesToUri(uri: Uri?, bytes: ByteArray, onResult: (Boolean) -> Unit = {}) {
        exportDesignRulesToUri(uri, bytes, onResult)
    }

    private fun findProjectSibling(
        folderUri: Uri,
        treeUri: Uri?,
        relativePath: String,
        fileName: String,
    ): Uri? {
        val effectiveTree = treeUri ?: folderUri
        var dirUri = if (treeUri != null) folderUri else SafTree.root(effectiveTree)
        val dirParts = relativePath.substringBeforeLast('/', missingDelimiterValue = "")
            .split('/')
            .filter { it.isNotEmpty() && it != "." && it != ".." }
        for (part in dirParts) {
            val child = SafTree.children(app, effectiveTree, dirUri)
                .firstOrNull { it.isFolder && it.name == part }
                ?: return null
            dirUri = child.uri
        }
        return SafTree.children(app, effectiveTree, dirUri)
            .firstOrNull { !it.isFolder && it.name == fileName }
            ?.uri
    }

    private class ProjectRulesConflictException : Exception()

    private fun resolveOrCreateProjectSibling(
        folderUri: Uri,
        treeUri: Uri?,
        relativePath: String,
        fileName: String,
    ): Uri {
        val failed = app.tr("The file could not be written.")
        val effectiveTree = treeUri ?: folderUri
        var dirUri = if (treeUri != null) folderUri else SafTree.root(effectiveTree)
        val dirParts = relativePath.substringBeforeLast('/', missingDelimiterValue = "")
            .split('/')
            .filter { it.isNotEmpty() && it != "." && it != ".." }
        for (part in dirParts) {
            val child = SafTree.children(app, effectiveTree, dirUri)
                .firstOrNull { it.isFolder && it.name == part }
                ?: throw IOException(failed)
            dirUri = child.uri
        }
        val existingInDir = SafTree.children(app, effectiveTree, dirUri)
            .firstOrNull { !it.isFolder && it.name == fileName }
            ?.uri
        if (existingInDir != null) return existingInDir
        if (SafTree.isLocal(dirUri)) {
            val file = File(dirUri.path ?: throw IOException(failed), fileName)
            file.createNewFile()
            return Uri.fromFile(file)
        }
        return try {
            DocumentsContract.createDocument(
                app.contentResolver,
                dirUri,
                "application/octet-stream",
                fileName,
            ) ?: throw IOException(failed)
        } catch (e: SecurityException) {
            throw WriteAccessDeniedException(e.message?.takeIf { it.isNotBlank() } ?: failed, e)
        } catch (e: UnsupportedOperationException) {
            throw WriteAccessDeniedException(e.message?.takeIf { it.isNotBlank() } ?: failed, e)
        }
    }

    private fun writeBytesAllowEmpty(uri: Uri, data: ByteArray) {
        FileWriter.write(app, uri, data, allowEmpty = true)
    }

    // ---- Fabrication outputs (Phase 5) ------------------------------------------------------

    fun setFabPreset(preset: FabPreset) {
        if (_uiState.value.fabPreset == preset) return
        prefs.edit().putInt(KEY_FAB_PRESET, preset.raw).apply()
        fabRunGeneration += 1
        _uiState.update {
            it.copy(
                fabPreset = preset,
                fabPackage = null,
                fabRunning = false,
                fabBoardGeneration = -1,
            )
        }
        makeFabrication()
    }

    fun setFabUseAuxOrigin(useAuxOrigin: Boolean) {
        if (_uiState.value.fabUseAuxOrigin == useAuxOrigin) return
        fabRunGeneration += 1
        _uiState.update {
            it.copy(
                fabUseAuxOrigin = useAuxOrigin,
                fabPackage = null,
                fabRunning = false,
                fabBoardGeneration = -1,
            )
        }
        makeFabrication()
    }

    fun makeFabrication() {
        val state = _uiState.value
        val board = state.board ?: return
        if (state.fabRunning || state.isViewOnly) return

        fabRunGeneration += 1
        val runGen = fabRunGeneration
        val madeGen = state.boardGeneration
        val name = state.documentName
        val aux = state.fabUseAuxOrigin
        val preset = state.fabPreset

        _uiState.update { it.copy(fabRunning = true) }

        viewModelScope.launch {
            val pkg = withContext(Dispatchers.Default) {
                board.makeFabrication(baseName = name, useAuxOrigin = aux, preset = preset)
            }
            if (runGen != fabRunGeneration) return@launch
            _uiState.update {
                it.copy(
                    fabRunning = false,
                    fabPackage = pkg,
                    fabBoardGeneration = madeGen,
                )
            }
        }
    }

    /** Saves the ZIP via SAF `CreateDocument` (all files for generic, Gerber+drill for a board house). */
    fun exportFabrication() {
        val state = _uiState.value
        val pkg = state.fabPackage ?: return
        val houseZip = state.fabPreset != FabPreset.GENERIC && pkg.boardZip.isNotEmpty()
        val data = if (houseZip) pkg.boardZip else pkg.zip
        if (data.isEmpty()) return

        fabExportCounter += 1
        pendingFabExportBytes = data
        val fileName = state.documentName + if (houseZip) "-gerbers.zip" else "-fab.zip"
        _uiState.update {
            it.copy(
                fabExportRequest = FabExportRequest(
                    id = fabExportCounter,
                    suggestedName = fileName,
                    mimeType = "application/zip",
                ),
            )
        }
    }

    /** Saves one BOM or placement (CPL) CSV file via SAF `CreateDocument`. */
    fun exportFabFile(file: FabFileEntry) {
        val data = file.data ?: return
        if (data.isEmpty()) return

        fabExportCounter += 1
        pendingFabExportBytes = data
        _uiState.update {
            it.copy(
                fabExportRequest = FabExportRequest(
                    id = fabExportCounter,
                    suggestedName = file.name,
                    mimeType = "text/csv",
                ),
            )
        }
    }

    /** Saves a finished PDF via SAF `CreateDocument`. */
    fun exportPdf(fileName: String, data: ByteArray) = exportOutput(fileName, "application/pdf", data)

    /** Saves a finished STEP file via SAF `CreateDocument`. */
    fun exportStep(fileName: String, data: ByteArray) = exportOutput(fileName, STEP_MIME_TYPE, data)

    private fun exportOutput(fileName: String, mimeType: String, data: ByteArray) {
        if (data.isEmpty()) return
        fabExportCounter += 1
        pendingFabExportBytes = data
        _uiState.update {
            it.copy(
                fabExportRequest = FabExportRequest(
                    id = fabExportCounter,
                    suggestedName = fileName,
                    mimeType = mimeType,
                ),
            )
        }
    }

    /** Saves a finished bill of materials via SAF `CreateDocument`. */
    fun exportBom(fileName: String, data: ByteArray) = exportOutput(fileName, "text/csv", data)

    fun shareBom(fileName: String, data: ByteArray) {
        if (data.isEmpty()) return
        shareBytes(fileName = fileName, mimeType = "text/csv", data = data)
    }

    /** Shares a finished PDF (other apps print it, too). */
    fun sharePdf(fileName: String, data: ByteArray) {
        if (data.isEmpty()) return
        shareBytes(fileName = fileName, mimeType = "application/pdf", data = data)
    }

    fun shareStep(fileName: String, data: ByteArray) {
        if (data.isEmpty()) return
        shareBytes(fileName = fileName, mimeType = STEP_MIME_TYPE, data = data)
    }

    fun consumeFabExportRequest() {
        _uiState.update { it.copy(fabExportRequest = null) }
    }

    fun finishFabExport(uri: Uri?) {
        val bytes = pendingFabExportBytes
        pendingFabExportBytes = null
        _uiState.update { it.copy(fabExportRequest = null) }
        if (uri == null || bytes == null || bytes.isEmpty()) return

        viewModelScope.launch {
            val outcome = withContext(Dispatchers.IO) {
                runCatching {
                    FileWriter.write(app, uri, bytes)
                    FileReader.displayName(app, uri)
                }
            }
            outcome.onSuccess { savedName ->
                showToast(app.tr("Saved %@", savedName))
            }.onFailure { error ->
                val msg = error.message?.takeIf { it.isNotBlank() } ?: app.tr("The file could not be written.")
                showToast(app.tr("Could not save: %@", msg), isError = true)
            }
        }
    }

    /** Shares the generated ZIP through `FileProvider` from the app's cache directory. */
    fun shareFabrication() {
        val state = _uiState.value
        val pkg = state.fabPackage ?: return
        val houseZip = state.fabPreset != FabPreset.GENERIC && pkg.boardZip.isNotEmpty()
        val data = if (houseZip) pkg.boardZip else pkg.zip
        if (data.isEmpty()) return
        val fileName = state.documentName + if (houseZip) "-gerbers.zip" else "-fab.zip"
        shareBytes(fileName = fileName, mimeType = "application/zip", data = data)
    }

    /** Shares one BOM or placement (CPL) CSV file through `FileProvider` from the app's cache directory. */
    fun shareFabFile(file: FabFileEntry) {
        val data = file.data ?: return
        if (data.isEmpty()) return
        shareBytes(fileName = file.name, mimeType = "text/csv", data = data)
    }

    private fun shareBytes(fileName: String, mimeType: String, data: ByteArray) {
        viewModelScope.launch {
            val outcome = withContext(Dispatchers.IO) {
                runCatching {
                    val dir = File(app.cacheDir, "fab")
                    if (!dir.exists() && !dir.mkdirs() && !dir.isDirectory) {
                        throw IOException(app.tr("The file could not be written."))
                    }
                    val safeName = fileName
                        .replace('/', '_')
                        .replace('\\', '_')
                        .replace("..", "_")
                        .let { if (it.isBlank() || it == ".") "netloom-fab.zip" else it }
                    val target = File(dir, safeName)
                    target.writeBytes(data)
                    FileProvider.getUriForFile(
                        app,
                        "${app.packageName}.fileprovider",
                        target,
                    )
                }
            }
            outcome.onSuccess { uri ->
                shareCounter += 1
                _uiState.update {
                    it.copy(
                        shareFileRequest = ShareFileRequest(
                            id = shareCounter,
                            uri = uri,
                            mimeType = mimeType,
                            title = fileName,
                        ),
                    )
                }
            }.onFailure { error ->
                val msg = error.message?.takeIf { it.isNotBlank() } ?: app.tr("The file could not be written.")
                showToast(app.tr("Could not save: %@", msg), isError = true)
            }
        }
    }

    fun consumeShareFileRequest() {
        _uiState.update { it.copy(shareFileRequest = null) }
    }

    /** Opens the generated Gerber ZIP in the built-in Gerber viewer. */
    fun viewGeneratedGerber() {
        val state = _uiState.value
        val pkg = state.fabPackage ?: return
        val zip = if (pkg.boardZip.isNotEmpty()) pkg.boardZip else pkg.zip
        if (zip.isEmpty()) return
        openGerberZip(name = state.documentName, zipBytes = zip)
    }

    fun openGerberZip(name: String, zipBytes: ByteArray) {
        if (_uiState.value.unsavedEdits) {
            _uiState.update { it.copy(pendingAction = PendingAction.OpenGerber(name, zipBytes)) }
            return
        }
        if (_uiState.value.isLoading || _uiState.value.isSaving) return

        startLoad(name)
        viewModelScope.launch {
            val result = loadOnBackground {
                LoadedPayload(
                    LoadedBoard.loadFabrication(
                        files = listOf(NamedFile(name = "$name-fab.zip", data = zipBytes)),
                        name = name,
                    ),
                    null,
                )
            }
            finishLoad(
                result = result,
                fileUri = null,
                fileWritable = false,
                project = null,
                folderUri = null,
                fileUris = emptyMap(),
            )
        }
    }

    // ---- Saving and Save as -----------------------------------------------------------------

    fun save(overwrite: Boolean = false) {
        if (askForProjectFile()) return
        val schDoc = schDocument
        if (schDoc != null) {
            saveSchematic(schDoc, isParked = false, overwrite = overwrite)
            return
        }
        val doc = document ?: return
        saveTargetDocument(
            doc = doc,
            uri = fileUri,
            writable = fileWritable,
            isParked = false,
            overwrite = overwrite,
        )
    }

    /** A zip from KiCad stays as it is: the project gets a file of its own. */
    private fun askForProjectFile(): Boolean {
        if (container == null || container?.uri != null) return false
        pendingActionAfterSave = null
        openPanel(ActivePanel.PROJECT_FILE)
        return true
    }

    /** Saves the project's other view without showing it. */
    private fun saveParked(parked: ParkedView, overwrite: Boolean) {
        if (askForProjectFile()) return
        if (parked.schDocument != null) {
            saveSchematic(parked.schDocument, isParked = true, overwrite = overwrite)
        } else if (parked.document != null) {
            saveTargetDocument(
                doc = parked.document,
                uri = parked.fileUri,
                writable = parked.fileWritable,
                isParked = true,
                overwrite = overwrite,
            )
        }
    }

    /** Writes the changed sheet files back to where they were opened from. */
    private fun saveSchematic(doc: SchematicDocument, isParked: Boolean, overwrite: Boolean) {
        val state = _uiState.value
        val source = schematicSource ?: return
        if (state.isRebuilding || state.isSaving || state.isLoading) return

        // Every changed file's text is in memory before the first one is written.
        val files = (0 until doc.fileCount).filter { doc.isFileModified(it) }
        val names = files.map { doc.fileName(it) }
        val texts = files.map { doc.fileText(it) }

        // a sheet that was added here gets its file in the project folder
        val folder = projectFolderUri
        val tree = projectTreeUri ?: folder
        val root = if (projectTreeUri != null) folder else folder?.let(SafTree::root)
        val fresh = names.filter { source.uris[it] == null }
        if (!source.writable || (fresh.isNotEmpty() && (tree == null || root == null)) || texts.any { it.isEmpty() }) {
            requestSaveAs(isParked)
            return
        }

        _uiState.update { it.copy(isSaving = true) }
        val knownDates = watchedFiles.toMap()

        viewModelScope.launch {
            if (!overwrite && files.isNotEmpty() && knownDates.isNotEmpty()) {
                val nowDates = withContext(Dispatchers.IO) { modificationDates(knownDates.keys) }
                val outside = findChangedUris(knownDates, nowDates)
                if (outside.isNotEmpty()) {
                    _uiState.update { it.copy(isSaving = false) }
                    announceExternalChange(outside, nowDates, whileSaving = true)
                    return@launch
                }
            }

            // another file may have got the name of a new sheet meanwhile
            val there = HashMap<String, Uri>()
            if (tree != null && root != null) {
                withContext(Dispatchers.IO) {
                    for (name in fresh) {
                        runCatching { FileWriter.find(app, tree, root, name) }.getOrNull()?.let { there[name] = it }
                    }
                }
            }
            if (!overwrite && there.isNotEmpty()) {
                _uiState.update { it.copy(isSaving = false) }
                announceExternalChange(there.values.toList(), emptyMap(), whileSaving = true)
                return@launch
            }

            val written = ArrayList<Int>()
            val places = LinkedHashMap<String, Uri>()
            val outcome = withContext(Dispatchers.IO) {
                runCatching {
                    writeToProject {
                        for (i in files.indices) {
                            val target = source.uris[names[i]] ?: there[names[i]]
                                ?: FileWriter.create(app, tree!!, root!!, names[i])
                            places[names[i]] = target
                            FileWriter.write(app, target, texts[i])
                            // one that is only in the working folder is not saved yet
                            if (container == null) written.add(files[i])
                        }
                    }
                    if (container != null) written.addAll(files.toList())
                }
            }

            for (file in written) {
                doc.markSaved(file)
            }
            val denied = outcome.exceptionOrNull() is WriteAccessDeniedException
            if (denied || fresh.isNotEmpty()) {
                schematicSource = SchematicSource(source.files, source.uris + places, writable = !denied, source.pageFiles)
            }
            schematicSaved(doc, isParked)

            outcome.onSuccess {
                val name = (container?.uri ?: places.values.singleOrNull())?.let { FileReader.displayName(app, it) }
                    ?: _uiState.value.documentName
                showToast(app.tr("Saved: %@", name))
                resumePendingAfterSaveIfReady()
            }.onFailure { error ->
                if (denied) {
                    requestSaveAs(isParked)
                } else {
                    pendingActionAfterSave = null
                    val msg = error.message?.takeIf { it.isNotBlank() } ?: app.tr("The file could not be written.")
                    showToast(
                        app.tr("Could not save: %@. Use \"Save as\" to save it somewhere else.", msg),
                        isError = true,
                    )
                }
            }
        }
    }

    /** Shows the document's new state after a save, wherever the document is now. */
    private fun schematicSaved(doc: SchematicDocument, wasParked: Boolean) {
        val next = doc.state()
        val writable = schematicSource?.writable == true
        val parked = parkedView
        if (wasParked && parked != null && parked.schDocument === doc) {
            parkedView = parked.withState(next)
            _uiState.update {
                it.copy(isSaving = false, hasParkedUnsavedEdits = next.modified, parkedCanSaveInPlace = writable)
            }
        } else if (schDocument === doc) {
            _uiState.update { it.copy(isSaving = false, docState = next, canSaveInPlace = writable) }
        } else {
            _uiState.update { it.copy(isSaving = false) }
        }
        watch(watchList())
    }

    fun consumeSaveFolderRequest() {
        _uiState.update { it.copy(saveFolderRequest = null) }
    }

    /** Writes every sheet file into the folder the user picked ("Save as" of a schematic). */
    fun saveSchematicToFolder(treeUri: Uri?) {
        _uiState.update { it.copy(saveFolderRequest = null) }
        val isParked = saveAsIsParked
        val doc = if (isParked) parkedView?.schDocument else schDocument
        val state = _uiState.value
        if (treeUri == null || doc == null || state.isRebuilding || state.isSaving || state.isLoading) {
            pendingActionAfterSave = null
            return
        }

        val files = doc.allFiles().map { NamedFile(name = it.name, data = it.data) }
        val folderName = (if (isParked) parkedView?.board?.name.orEmpty() else state.documentName)
            .ifEmpty { "schematic" }
        _uiState.update { it.copy(isSaving = true) }

        viewModelScope.launch {
            val outcome = withContext(Dispatchers.IO) {
                runCatching {
                    takePersistablePermission(treeUri)
                    FileWriter.writeToTree(app, treeUri, files, folderName)
                }
            }
            outcome.onSuccess { uris ->
                doc.markSaved()
                schematicSource = SchematicSource(files, uris, writable = true)
                schematicSaved(doc, isParked)
                showToast(app.tr("Saved: %@", FileReader.treeName(app, treeUri)))
                resumePendingAfterSaveIfReady()
            }.onFailure { error ->
                pendingActionAfterSave = null
                _uiState.update { it.copy(isSaving = false) }
                val msg = error.message?.takeIf { it.isNotBlank() } ?: app.tr("The file could not be written.")
                showToast(app.tr("Could not save: %@", msg), isError = true)
            }
        }
    }

    private fun saveTargetDocument(
        doc: BoardDocument,
        uri: Uri?,
        writable: Boolean,
        isParked: Boolean,
        overwrite: Boolean,
    ) {
        val state = _uiState.value
        if (state.isRebuilding || state.isSaving || state.isLoading) return

        val folder = projectFolderUri
        val tree = projectTreeUri ?: folder
        val root = if (projectTreeUri != null) folder else folder?.let(SafTree::root)
        val added = if (uri == null && tree != null && root != null) addedBoard(state.project) else null
        if (added == null && (uri == null || !writable)) {
            requestSaveAs(isParked)
            return
        }

        // Write the complete file text to memory first on the main thread before streaming.
        val bytes = doc.text()
        if (bytes.isEmpty()) {
            pendingActionAfterSave = null
            showToast(
                app.tr("Could not save: %@. Use \"Save as\" to save it somewhere else.", app.tr("The file could not be written.")),
                isError = true,
            )
            return
        }

        _uiState.update { it.copy(isSaving = true) }
        val knownDates = watchedFiles.toMap()

        viewModelScope.launch {
            if (!overwrite && knownDates.isNotEmpty()) {
                val nowDates = withContext(Dispatchers.IO) { modificationDates(knownDates.keys) }
                val changed = findChangedUris(knownDates, nowDates)
                if (changed.isNotEmpty()) {
                    _uiState.update { it.copy(isSaving = false) }
                    announceExternalChange(changed, nowDates, whileSaving = true)
                    return@launch
                }
            }

            // another file may have got the name of a board that was added here
            val there = if (added == null) {
                null
            } else {
                withContext(Dispatchers.IO) { runCatching { FileWriter.find(app, tree!!, root!!, added) }.getOrNull() }
            }
            if (!overwrite && there != null) {
                _uiState.update { it.copy(isSaving = false) }
                announceExternalChange(listOf(there), emptyMap(), whileSaving = true)
                return@launch
            }

            var place = uri ?: there
            val writeOutcome = withContext(Dispatchers.IO) {
                runCatching {
                    writeToProject {
                        val target = place ?: FileWriter.create(app, tree!!, root!!, added!!)
                        place = target
                        FileWriter.write(app, target, bytes)
                        target
                    }
                }
            }

            _uiState.update { it.copy(isSaving = false) }
            place?.takeIf { added != null }?.let { target ->
                projectFileUris = projectFileUris + (added!! to target)
                val p = parkedView
                if (isParked && p != null && p.document === doc) {
                    parkedView = p.withState(p.docState, uri = target, writable = true)
                } else if (!isParked && document === doc) {
                    fileUri = target
                    fileWritable = true
                }
            }

            writeOutcome.onSuccess {
                doc.markSaved()
                val nextDocState = doc.state()
                if (isParked) {
                    val p = parkedView
                    if (p != null && p.document === doc) {
                        parkedView = p.withState(nextDocState)
                        _uiState.update { it.copy(hasParkedUnsavedEdits = nextDocState.modified) }
                        watch(watchList())
                    }
                } else if (document === doc) {
                    _uiState.update { it.copy(docState = nextDocState) }
                    watch(watchList())
                }
                place?.let { showToast(app.tr("Saved: %@", savedName(it))) }
                resumePendingAfterSaveIfReady()
            }.onFailure { error ->
                if (error is WriteAccessDeniedException) {
                    if (isParked) {
                        val p = parkedView
                        if (p != null && p.document === doc) {
                            parkedView = p.withState(p.docState, writable = false)
                            _uiState.update { it.copy(parkedCanSaveInPlace = false) }
                        }
                    } else if (document === doc) {
                        fileWritable = false
                        _uiState.update { it.copy(canSaveInPlace = false) }
                    }
                    requestSaveAs(isParked)
                } else {
                    pendingActionAfterSave = null
                    val msg = error.message?.takeIf { it.isNotBlank() } ?: app.tr("The file could not be written.")
                    showToast(
                        app.tr("Could not save: %@. Use \"Save as\" to save it somewhere else.", msg),
                        isError = true,
                    )
                    // Putting the old content back gave the file a new date: not a change by another app.
                    watch(watchList())
                }
            }
        }
    }

    fun saveAs() {
        requestSaveAs(isParked = false)
    }

    /** Asks for a new place: a file for a board, a folder for the sheets of a schematic. */
    private fun requestSaveAs(isParked: Boolean) {
        val state = _uiState.value
        val parked = parkedView
        val schDoc = if (isParked) parked?.schDocument else schDocument
        val doc = if (isParked) parked?.document else document
        if (state.isRebuilding || state.isSaving || state.isLoading) return
        // Ensure the document is still open before launching the picker.
        val isOpen = if (schDoc != null) {
            schDoc.withHandleOrNull { true } == true
        } else {
            doc?.withHandleOrNull { true } == true
        }
        if (!isOpen) return

        // the board alone, saved elsewhere, would leave its project behind
        if (container != null) {
            pendingActionAfterSave = null
            openPanel(ActivePanel.PROJECT_FILE)
            return
        }

        saveAsCounter += 1
        saveAsIsParked = isParked
        if (schDoc != null) {
            _uiState.update { it.copy(saveFolderRequest = saveAsCounter) }
        } else {
            val name = if (isParked) parked?.board?.name ?: state.documentName else state.documentName
            _uiState.update { it.copy(saveAsRequest = SaveAsRequest(saveAsCounter, "$name.kicad_pcb")) }
        }
    }

    fun consumeSaveAsRequest() {
        _uiState.update { it.copy(saveAsRequest = null) }
    }

    fun saveAsToUri(uri: Uri?) {
        _uiState.update { it.copy(saveAsRequest = null) }
        if (uri == null) {
            pendingActionAfterSave = null
            return
        }

        val isParked = saveAsIsParked
        val doc = (if (isParked) parkedView?.document else document) ?: return
        val state = _uiState.value
        if (state.isRebuilding || state.isSaving || state.isLoading) return

        // Write the complete file text to memory first before streaming.
        val bytes = doc.text()
        if (bytes.isEmpty()) {
            pendingActionAfterSave = null
            showToast(app.tr("Could not save: %@", app.tr("The file could not be written.")), isError = true)
            return
        }

        _uiState.update { it.copy(isSaving = true) }

        viewModelScope.launch {
            val writeOutcome = withContext(Dispatchers.IO) {
                runCatching { FileWriter.write(app, uri, bytes) }
            }

            _uiState.update { it.copy(isSaving = false) }

            writeOutcome.onSuccess {
                takePersistablePermission(uri)
                doc.markSaved()
                val nextDocState = doc.state()
                if (isParked) {
                    val p = parkedView
                    if (p != null && p.document === doc) {
                        parkedView = p.withState(nextDocState, uri = uri, writable = true)
                        _uiState.update {
                            it.copy(hasParkedUnsavedEdits = nextDocState.modified, parkedCanSaveInPlace = true)
                        }
                        watch(watchList())
                    }
                } else if (document === doc) {
                    fileUri = uri
                    fileWritable = true
                    val stem = ProjectFiles.fileStem(FileReader.displayName(app, uri))
                    val nextDruName = "$stem.kicad_dru"
                    val nextProName = "$stem.kicad_pro"
                    _uiState.update {
                        it.copy(
                            docState = nextDocState,
                            canSaveInPlace = true,
                            designRulesFileName = nextDruName,
                            projectRulesFileName = it.projectRulesName ?: nextProName,
                        )
                    }
                    watch(watchList())
                }
                showToast(app.tr("Saved: %@", FileReader.displayName(app, uri)))
                resumePendingAfterSaveIfReady()
            }.onFailure { error ->
                pendingActionAfterSave = null
                val msg = error.message?.takeIf { it.isNotBlank() } ?: app.tr("The file could not be written.")
                showToast(app.tr("Could not save: %@", msg), isError = true)
            }
        }
    }

    private fun resumePendingAfterSaveIfReady() {
        if (pendingActionAfterSave != null) {
            saveNextUnsaved()
        }
    }

    // ---- External change watching -----------------------------------------------------------

    private fun watchList(): List<Uri> {
        // the working folder is the app's own; only the one file can change elsewhere
        container?.let { return listOfNotNull(it.uri) }
        val sheets = schematicSource?.uris?.values?.toList().orEmpty()
        val boards = listOfNotNull(fileUri, parkedView?.fileUri)
        if (projectFolderUri != null && projectFileUris.isNotEmpty()) {
            return (projectFileUris.values + sheets + boards).distinct()
        }
        return (sheets + boards).distinct()
    }

    private fun watch(uris: List<Uri>) {
        watchGeneration += 1
        watchedFiles.clear()
        announcedChanges.clear()
        if (uris.isEmpty()) return

        val generation = watchGeneration
        viewModelScope.launch {
            val dates = withContext(Dispatchers.IO) { modificationDates(uris) }
            if (generation == watchGeneration) {
                watchedFiles.clear()
                watchedFiles.putAll(dates)
            }
        }
    }

    fun checkExternalChanges() {
        val state = _uiState.value
        if (watchedFiles.isEmpty() || state.externalChange != null || state.isLoading || state.isSaving ||
            checkingChanges
        ) {
            return
        }

        checkingChanges = true
        val known = watchedFiles.toMap()
        val generation = watchGeneration

        viewModelScope.launch {
            val now = withContext(Dispatchers.IO) { modificationDates(known.keys) }
            checkingChanges = false
            if (generation != watchGeneration || _uiState.value.externalChange != null) return@launch

            val changed = findChangedUris(known, now).filter { announcedChanges[it] != now[it] }
            if (changed.isNotEmpty()) {
                announceExternalChange(changed, now, whileSaving = false)
            }
        }
    }

    private fun announceExternalChange(changed: List<Uri>, now: Map<Uri, Long>, whileSaving: Boolean) {
        for (uri in changed) {
            now[uri]?.let { announcedChanges[uri] = it }
        }
        val names = changed.map { FileReader.displayName(app, it) }.sorted().joinToString(", ")
        _uiState.update {
            it.copy(externalChange = ExternalChange(names = names, whileSaving = whileSaving, dates = now))
        }
    }

    fun dismissExternalChange() {
        val change = _uiState.value.externalChange ?: return
        _uiState.update { it.copy(externalChange = null) }
        if (change.whileSaving) {
            pendingActionAfterSave = null
        } else {
            for ((uri, date) in change.dates) {
                if (uri in watchedFiles) {
                    watchedFiles[uri] = date
                }
            }
        }
    }

    fun reloadExternalChange() {
        val state = _uiState.value
        if (state.isLoading || state.isSaving) return
        _uiState.update { it.copy(externalChange = null) }
        val folder = projectFolderUri.takeIf { container == null }
        val tree = projectTreeUri
        val files = if (container != null) {
            listOfNotNull(container?.uri)
        } else if (state.project != null && projectFileUris.size > 1) {
            projectFileUris.values.toList()
        } else {
            listOfNotNull(fileUri ?: parkedView?.fileUri ?: schematicSource?.uris?.values?.singleOrNull())
        }
        if (folder == null && files.isEmpty()) return

        recovery.drop()
        parkedView?.close()
        parkedView = null
        _uiState.update {
            it.copy(
                docState = it.docState.copy(modified = false),
                hasParkedUnsavedEdits = false,
                containerPending = false,
            )
        }
        if (tree != null && folder != null) {
            openLocationProject(tree, folder, state.documentName)
        } else if (folder != null) {
            openTreeUri(folder, recordRecent = false)
        } else {
            openUris(files)
        }
    }

    fun overwriteExternalChange() {
        _uiState.update { it.copy(externalChange = null) }
        val parked = parkedView
        if (!_uiState.value.docState.modified && parked != null && parked.docState.modified) {
            saveParked(parked, overwrite = true)
        } else {
            save(overwrite = true)
        }
    }

    fun saveAsInsteadOfOverwriting() {
        _uiState.update { it.copy(externalChange = null) }
        requestSaveAs(isParked = !_uiState.value.docState.modified && parkedView?.docState?.modified == true)
    }

    private fun modificationDates(uris: Collection<Uri>): Map<Uri, Long> {
        val out = LinkedHashMap<Uri, Long>(uris.size)
        for (uri in uris) {
            FileReader.lastModified(app, uri)?.let { out[uri] = it }
        }
        return out
    }

    private fun findChangedUris(known: Map<Uri, Long>, now: Map<Uri, Long>): List<Uri> =
        known.keys.filter { uri ->
            val before = known[uri] ?: return@filter false
            val after = now[uri] ?: return@filter false
            after - before > 500L
        }

    // ---- Core bitmask helpers ---------------------------------------------------------------

    private fun visibilityBytes(board: LoadedBoard, visibleSlots: Set<Int>): ByteArray =
        ByteArray(board.slots.size) { idx -> if (idx in visibleSlots) 1 else 0 }

    private fun hiddenKindMask(hiddenKinds: Set<Int>): Int =
        hiddenKinds.fold(0) { mask, kind -> if (kind in 0 until 32) mask or (1 shl kind) else mask }

    private fun roundHalfAwayFromZero(v: Double): Double =
        if (v >= 0.0) floor(v + 0.5) else ceil(v - 0.5)

    companion object {
        private const val PREFS_NAME = "netloom_prefs"
        private const val KEY_GRID_STEP = "grid_step"
        private const val KEY_FINGER_DRAW = "finger_draw"
        private const val KEY_STYLUS_SEEN = "stylus_seen"
        private const val KEY_FAB_PRESET = "fab_preset"
        private const val EXTERNAL_CHECK_INTERVAL_MS = 20_000L
        private const val MAX_LISTED_FOOTPRINTS = 500

        /** KiCad's 50 mil schematic grid (mm). */
        private const val SCHEMATIC_GRID = 1.27
    }
}
