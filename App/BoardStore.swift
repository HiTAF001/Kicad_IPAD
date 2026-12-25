// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import Foundation
import SwiftUI
import UIKit
import UniformTypeIdentifiers
import simd

extension UTType {
    /// Declared in Info.plist (UTImportedTypeDeclarations).
    static let kicadPCB = UTType(importedAs: "org.kicad.pcb")
    static let kicadSchematic = UTType(importedAs: "org.kicad.schematic")
    static let eagleBoard = UTType(importedAs: "io.github.hitaf001.netloom.eagle-board")
    static let eagleSchematic = UTType(importedAs: "io.github.hitaf001.netloom.eagle-schematic")
}

struct SampleBoard: Identifiable {
    let id: String
    let title: String
    /// Board file in the bundle (without extension).
    var resource: String
    /// Schematic files in the bundle, root first (without extension).
    var schematics: [String] = []
    /// Open the schematic instead of the board.
    var startWithSchematic = false
    /// It has a .kicad_pro and a .kicad_dru.
    var hasRules = false

    init(id: String, title: String, schematics: [String] = [], startWithSchematic: Bool = false, hasRules: Bool = false,
         resource: String? = nil) {
        self.hasRules = hasRules
        self.id = id
        self.title = title
        self.resource = resource ?? id
        self.schematics = schematics
        self.startWithSchematic = startWithSchematic
    }
}

/// The files of a KiCad project: its board and its schematic, either of which can be shown.
struct ProjectFiles {
    var name: String
    var board: (name: String, data: Data)?
    var schematic: [(name: String, data: Data)]
    /// Autodesk Eagle files (.brd / .sch): for viewing only.
    var isEagle = false
    /// Project settings file (.kicad_pro) in the folder, if present.
    var projectFile: (name: String, data: Data)? = nil
    /// Drawing sheets (.kicad_wks): the border and title block the project can ask for.
    var drawingSheets: [(name: String, data: Data)] = []

    /// What the core reads for the page: the project file and the drawing sheets.
    var pageFiles: [(name: String, data: Data)] { (projectFile.map { [$0] } ?? []) + drawingSheets }
    /// The sheets, then the files for their page.
    var schematicFiles: [(name: String, data: Data)] { schematic + (isEagle ? [] : pageFiles) }

    var hasBoard: Bool { board != nil }
    var hasSchematic: Bool { !schematic.isEmpty }

    /// Sorts files read from a folder into a project; nil when there is no board or schematic.
    static func from(files: [(name: String, data: Data)], name: String) -> ProjectFiles? {
        func ext(_ n: String) -> String { (n as NSString).pathExtension.lowercased() }
        func stem(_ n: String) -> String { ((n as NSString).lastPathComponent as NSString).deletingPathExtension }

        var schematics = files.filter { ext($0.name) == "kicad_sch" }
        var boards = files.filter { ext($0.name) == "kicad_pcb" }
        let projectFiles = files.filter { ext($0.name) == "kicad_pro" }
        let projectStems = Set(projectFiles.map { stem($0.name) })
        var isEagle = false

        if schematics.isEmpty && boards.isEmpty {
            // an Autodesk Eagle design
            boards = files.filter { ext($0.name) == "brd" && LoadedBoard.eagleKind($0.data) == Int32(KP_EAGLE_BOARD) }
            schematics = files.filter { ext($0.name) == "sch" && LoadedBoard.eagleKind($0.data) == Int32(KP_EAGLE_SCHEMATIC) }
            isEagle = true
        }

        guard !schematics.isEmpty || !boards.isEmpty else { return nil }

        // the board of the project file, else the one nearest the top of the folder
        let board = boards.first { projectStems.contains(stem($0.name)) }
            ?? boards.min { a, b in
                let da = a.name.filter { $0 == "/" }.count, db = b.name.filter { $0 == "/" }.count
                return da != db ? da < db : a.name < b.name
            }
        let title = projectStems.first ?? board.map { stem($0.name) } ?? name

        if isEagle, let board {
            // the schematic of the board first (Eagle keeps them side by side, same name)
            schematics.sort { a, b in (stem(a.name) == stem(board.name) ? 0 : 1, a.name) < (stem(b.name) == stem(board.name) ? 0 : 1, b.name) }
        }

        let projectFile: (name: String, data: Data)? = isEagle ? nil : (
            board.flatMap { b in projectFiles.first { stem($0.name) == stem(b.name) } }
                ?? projectFiles.min { a, b in
                    let da = a.name.filter { $0 == "/" }.count, db = b.name.filter { $0 == "/" }.count
                    return da != db ? da < db : a.name < b.name
                }
        )

        return ProjectFiles(name: title, board: board, schematic: schematics, isEagle: isEagle,
                            projectFile: projectFile, drawingSheets: files.filter { ext($0.name) == "kicad_wks" })
    }
}

/// A board or schematic kept aside while the other view of the project is shown.
struct ParkedView {
    let board: LoadedBoard
    let document: BoardDocument?
    let fileURL: URL?
    var docState: DocumentState
    var schDocument: SchematicDocument? = nil
    var boardEditDepth: Int = 0
    var zonesCleanDepths: Set<Int> = [0]
}

/// What to do once another sheet is open.
enum SheetFollowUp {
    case none
    case selectNet(Int32)
    case selectSymbol(Int)
    case focusERC(ERCEntry)
}

/// What is selected and what the user can cycle through at the same spot.
struct Selection: Equatable {
    var item: PickedItem
    var info: ItemDescription
    var netInfo: ItemDescription?
    var candidates: [PickedItem]
    var candidateIndex: Int
    var tapPoint: SIMD2<Double>?
}

/// What the renderer should light up.
struct HighlightSpec: Equatable {
    var item: PickedItem
    var wholeNet: Bool
    /// The rest of a multi-selection.
    var others: [PickedItem] = []
}

/// Ask the renderer to frame a region.
struct FocusRequest: Equatable {
    var bounds: BoardBounds
    var id: Int
    /// Keep the right side free for the selection card.
    var reserveRight: Bool
    /// A bar over the board, in the window: the region only comes out from under it, or into view.
    var besideBar: CGRect?
}

/// Short message over the board.
struct Toast: Identifiable, Equatable {
    let id: Int
    let text: String
    let isError: Bool
    /// Offer "Undo" next to the message.
    let offersUndo: Bool
}

/// Sheets of the edit mode.
enum EditSheet: String, Identifiable {
    case fields, trackWidth, via, zoneProperties, textProperties, shapeProperties, schLabel
    case schSheet, schRename, schBusNets

    var id: String { rawValue }
}

/// Whether the Text properties sheet is adding a new board text or editing an existing one.
enum TextSheetMode: Equatable {
    case add(initial: TextProps)
    case edit(item: PickedItem, original: TextProps)
}

/// State of the Shape properties sheet for a selected graphic shape.
struct ShapeSheetState: Equatable {
    let item: PickedItem
    let original: ShapeProps
}

/// Schematic tap-to-place tools (chosen from the Add menu).
enum SchematicPlaceTool: Equatable {
    case label
    case noConnect
    case junction
    case sheet

    var hint: LocalizedStringKey {
        switch self {
        case .sheet: return "Tap where the sheet goes"
        case .label: return "Tap where the label goes"
        case .noConnect: return "Tap the pin to leave unconnected"
        case .junction: return "Tap where the junction goes"
        }
    }

    var systemImage: String {
        switch self {
        case .label: return "tag"
        case .noConnect: return "xmark"
        case .junction: return "circle.fill"
        case .sheet: return "rectangle.stack.badge.plus"
        }
    }
}

/// Whether the Zone properties sheet is adding a newly drawn zone or editing an existing one.
enum ZoneSheetMode: Equatable {
    case add(outline: [SIMD2<Double>], initial: ZoneSettings)
    case edit(zoneIndex: Int, original: ZoneSettings)
}

/// Something that would throw away unsaved edits, waiting for the user's answer.
enum PendingAction {
    case open(URL)
    case openFiles([URL])
    case openSample(SampleBoard)
    case newProject(name: String)
    case newBoard(name: String, layers: Int, width: Double, height: Double)
    case close
}

/// The open files were changed outside Netloom (another app, or another device through the
/// cloud storage they are in).
struct ExternalChange: Identifiable, Equatable {
    let id = UUID()
    /// The changed file names, for the message.
    let names: String
    /// Found while saving: writing would replace the other version.
    let whileSaving: Bool
    /// Modification dates seen, so the same change is announced once.
    let dates: [URL: Date]
}

/// Grid steps offered for moving footprints (mm, 0 = off).
let gridSteps: [Double] = [0, 0.1, 0.25, 0.5, 1.0, 0.635, 1.27, 2.54]

func gridTitle(_ step: Double) -> String {
    if step <= 0 {
        return String(localized: "Grid off")
    }

    let mil = step / 0.0254

    if abs(mil - mil.rounded()) < 1e-6, [25.0, 50.0, 100.0].contains(mil.rounded()) {
        return String(format: "%g mm (%g mil)", step, mil.rounded())
    }

    return String(format: "%g mm", step)
}

@MainActor
final class BoardStore: ObservableObject {
    @Published private(set) var board: LoadedBoard? {
        didSet {
            if let t = tune, t.handle.board !== board {
                tune = nil
            }
        }
    }
    @Published private(set) var isLoading = false
    @Published private(set) var loadingName = ""
    @Published var errorMessage: String?
    @Published var visibleSlots: Set<Int> = []
    @Published var hiddenKinds: Set<Int> = []
    @Published var flipped = false
    @Published private(set) var fitToken = 0
    /// The board in 3D is wanted; see show3D.
    @Published private(set) var view3D = false
    /// Hides the floating top bar, tool bars, hint pill and system bars (not persisted).
    @Published var isFullScreen = false
    @Published var cursorText: String?

    // selection & highlight
    @Published private(set) var selection: Selection? {
        didSet {
            if let t = tune, !t.committed, selection?.item != t.item {
                tune = nil
            }
        }
    }
    /// Length tuning of the selected track (TuneViews.swift).
    @Published private(set) var tune: TuneSession?
    @Published var highlightWholeNet = false

    // several items at once (week plan step 3; see the extension at the end of this file)
    @Published private(set) var selectTool = false
    /// Two or more items selected together (one item stays in selection too).
    @Published private(set) var multiSelection: [PickedItem] = []
    /// The selection rectangle being drawn.
    @Published private(set) var selectRect: SelectRect?
    private var groupDrag: GroupDrag?
    private var groupDragStart = SIMD2<Double>(0, 0)
    private var lastTapPoint: SIMD2<Double>?
    private var pendingCross: CrossSource?
    private var nextCrossExplicit = false
    /// Document position of the first pasted item, to select the pasted items after the rebuild.
    private var pendingGroupSince: Int?

    // measuring
    @Published var measureMode = false {
        didSet {
            if !measureMode {
                measureA = nil
                measureB = nil
                return
            }

            view3D = false
            clearSchematicTools()

            if editMode {
                editMode = false
            }
        }
    }
    @Published private(set) var measureA: SIMD2<Double>?
    @Published private(set) var measureB: SIMD2<Double>?
    @Published private(set) var measureSnapA = false
    @Published private(set) var measureSnapB = false

    @Published private(set) var focusRequest: FocusRequest?
    private var focusCounter = 0

    // editing
    @Published var editMode = false {
        didSet {
            if editMode && (isFabricationView || isImportedView) {
                editMode = false // Gerber and Eagle files are for viewing only
                return
            }

            if editMode && isSchematicView && schDocument == nil {
                guard canEditSchematic else {
                    editMode = false
                    return
                }

                beginSchematicEditing() // edits need the schematic's files as a document
            }

            if editMode && !oldValue {
                view3D = false
            }

            if editMode && measureMode {
                measureMode = false
            }

            if editMode != oldValue {
                promoteSelectionForEditing()
            }

            if !editMode && drawTool {
                drawTool = false
            }

            if !editMode && zoneDrawTool {
                zoneDrawTool = false
            }

            if !editMode && shapeDrawTool != nil {
                cancelShapeDraw()
            }

            if !editMode && (selectTool || !multiSelection.isEmpty) {
                selectTool = false
                multiSelection = []
                selectRect = nil
            }

            if !editMode {
                clearSchematicTools()
            }
        }
    }
    @Published private(set) var docState = DocumentState() {
        didSet { recovery.changed() }
    }
    /// Keeps a copy of unsaved work for the case that the app is ended (Recovery.swift).
    let recovery = RecoveryKeeper()
    /// Unsaved work of earlier sessions, offered on the start screen.
    @Published private(set) var recoverable: [RecoveryInfo] = []
    @Published private(set) var isRebuilding = false
    @Published private(set) var dragPreview: SIMD2<Double>?
    @Published var gridStep: Double = 1.27 {
        didSet { UserDefaults.standard.set(gridStep, forKey: "NetloomGridStep") }
    }
    @Published var activeSheet: EditSheet?
    @Published private(set) var toast: Toast?
    @Published var pendingAction: PendingAction?
    /// Waits until "Save as" has written the file; a cancelled "Save as" leaves it behind unused.
    private var actionAfterSaveAs: PendingAction?
    @Published var showExporter = false
    private(set) var exportData = Data()

    // pencil track drawing
    @Published var drawTool = false {
        didSet {
            guard drawTool != oldValue else { return }

            if drawTool && isViewOnly {
                drawTool = false
                return
            }

            if drawTool {
                if !editMode {
                    editMode = true
                }

                if zoneDrawTool {
                    zoneDrawTool = false
                }

                if shapeDrawTool != nil {
                    cancelShapeDraw()
                }

                if selectTool {
                    setSelectTool(false)
                }

                clearSchematicTools()
                selection = nil
                chooseRouteLayer()
            }

            routeHint = nil
            demoStroke = nil
        }
    }
    @Published var routeSettings = RouteSettings()
    @Published var fingerDrawing: Bool = (UserDefaults.standard.object(forKey: "NetloomFingerDraw") as? Bool) ?? true {
        didSet { UserDefaults.standard.set(fingerDrawing, forKey: "NetloomFingerDraw") }
    }
    @Published private(set) var routeHint: String?
    @Published private(set) var routeHintIsProblem = false
    @Published private(set) var demoStroke: [SIMD2<Double>]?

    // copper zones (fill, draw, properties)
    @Published private(set) var zoneFillRunning = false
    @Published private(set) var zoneFillProgress: Double = 0
    @Published private(set) var zonesStale = false
    @Published var zoneDrawTool = false {
        didSet {
            guard zoneDrawTool != oldValue else { return }

            if zoneDrawTool && (isViewOnly || document == nil || !canEdit) {
                zoneDrawTool = false
                return
            }

            if zoneDrawTool {
                if !editMode {
                    editMode = true
                }

                if drawTool {
                    drawTool = false
                }

                if shapeDrawTool != nil {
                    cancelShapeDraw()
                }

                if selectTool {
                    setSelectTool(false)
                }

                if measureMode {
                    measureMode = false
                }

                clearSchematicTools()
                view3D = false
                selection = nil
                multiSelection = []
                highlightWholeNet = false
                activeSheet = nil
                zoneSheetMode = nil
                textSheetMode = nil
                shapeSheetState = nil
                chooseRouteLayer()
                zoneOutlinePoints = []
            } else {
                zoneOutlinePoints = []
            }
        }
    }
    @Published private(set) var zoneOutlinePoints: [SIMD2<Double>] = []
    @Published var zoneSheetMode: ZoneSheetMode?

    // board texts and graphic shapes
    @Published var textSheetMode: TextSheetMode?
    @Published var shapeSheetState: ShapeSheetState?
    @Published private(set) var shapeDrawTool: ShapeKind?
    @Published private(set) var shapeDrawPoints: [SIMD2<Double>] = []
    @Published var shapeDrawLayer: Int = -1
    @Published var shapeDrawWidth: Double = 0.15
    @Published var shapeDrawFilled = false

    private var boardEditDepth = 0
    private var zonesCleanDepths: Set<Int> = [0]
    private var lastEditDepthBeforeRebuild = 0
    private var lastZonesCleanDepthsBeforeRebuild: Set<Int> = [0]
    private var zoneFillGeneration = 0
    private var activeZoneFill: ZoneFillHandle?
    private var zoneFillCancelled = false
    private var zoneFillProgressTask: Task<Void, Never>?
    private var fillZonesAfterRebuild = false

    // design rule check
    @Published private(set) var drcReport: DRCReport?
    @Published private(set) var drcRunning = false
    @Published var showDRC = false
    @Published private(set) var drcFocusID: Int?
    @Published private(set) var projectRulesName: String?
    @Published var showRulesImporter = false
    private var projectRules: Data?
    private var projectRulesURL: URL?
    private var pairSizesRead: (project: Data?, sizes: [PairSize])?
    @Published var showBoardSetup = false
    @Published var boardSetupPage: BoardSetupPage = .constraints
    @Published var boardSetupSeedPower = false
    // YH0: the project's custom rules (.kicad_dru next to the board), for net class impedance
    @Published private(set) var designRulesText: Data?
    /// Name of the custom rules file the design check uses (next to the board or imported).
    @Published private(set) var designRulesSourceName: String?
    private var designRulesURL: URL?
    private var drcBoard: ObjectIdentifier?

    // electrical rules check (schematic)
    @Published private(set) var ercReport: ERCReport?
    @Published private(set) var ercRunning = false
    @Published var showERC = false
    @Published private(set) var ercFocusID: Int?
    @Published private(set) var ercUsedProjectRules = false
    @Published private(set) var schematicRevision = 0
    private var ercRevision = -1
    private var ercRunGeneration = 0
    private var openErcAfterRebuild = false

    // fabrication outputs
    @Published var showFab = false
    @Published private(set) var fabPackage: FabPackage?
    @Published private(set) var fabRunning = false
    @Published var fabUseAuxOrigin = false {
        didSet { if fabUseAuxOrigin != oldValue { fabPackage = nil } }
    }
    /// Board house the files are made for (remembered between launches).
    @Published var fabPreset = FabPreset(rawValue: UserDefaults.standard.integer(forKey: "NetloomFabPreset")) ?? .generic {
        didSet {
            if fabPreset != oldValue {
                UserDefaults.standard.set(fabPreset.rawValue, forKey: "NetloomFabPreset")
                fabPackage = nil
            }
        }
    }
    @Published var showFabExporter = false

    // PDF output
    @Published var showPdf = false
    @Published var showBom = false
    @Published var showPageSettings = false
    /// The page settings of a schematic wait for its files to become a document.
    private var openPageAfterEditing = false
    @Published var showStep = false
    /// The footprint and symbol editor over the open document; nil = closed.
    @Published var partRequest: PartEditRequest?
    /// Contents the PDF sheet starts with (CI screenshots), nil = one page per layer.
    private(set) var pdfDemoKind: PdfKind?
    private(set) var fabExportData = Data()
    private(set) var fabExportName = "board-fab.zip"
    private var fabBoard: ObjectIdentifier?

    private var document: BoardDocument?
    private var fileURL: URL?

    /// Board and schematic of the open project (when it has both, the toolbar switches).
    @Published private(set) var project: ProjectFiles?
    private var parkedView: ParkedView?
    private var toastCounter = 0
    private var rebuildGeneration = 0

    /// Set from launch arguments (used by the CI screenshot job).
    @Published var autoPanel: String?

    // boards from scratch and library footprints
    @Published var showNewProject = false
    /// The next project to be shown was just made: drawing starts at once.
    private var startsNewProject = false
    @Published var showOutline = false
    @Published var showLibrary = false
    /// The symbol library over a schematic being edited.
    @Published var showSymbols = false
    let library = FootprintLibrary()
    private var focusAfterRebuild = false

    // update PCB from schematic
    @Published var showPcbUpdate = false
    /// Nothing is on the board yet: its layers and outline are asked for before the parts go on it.
    @Published private(set) var pcbNeedsStart = false
    private var symbolsWhenEditing = false
    private var updatePcbAfterSwitch = false
    private var updatePcbAfterRebuild = false
    @Published private(set) var pcbUpdate: PcbUpdateReport?
    @Published private(set) var pcbUpdateRunning = false
    @Published private(set) var pcbUpdateError: String?
    private var pcbPlan: PcbUpdatePlan?

    // schematic editing (only while a sheet of it is shown; parked with the view otherwise)
    private var schDocument: SchematicDocument?
    /// Where an edited schematic goes: the project folder, or the one schematic file opened.
    private var projectFolderURL: URL? {
        didSet {
            partModels = PartModels(folder: projectFolderURL)
        }
    }

    /// 3D models inside the open board and in its project folder.
    private(set) var partModels = PartModels(folder: nil)
    private var pendingFolderURL: URL?
    private var schematicFileURL: URL?
    private var schematicDemo = false
    /// CI screenshots: "symbols" or "placesymbol" once the schematic can be edited.
    private var symbolDemo: String?
    /// schematic edits that follow the current one, each after the rebuild of the one before
    private var pendingSchematicEdits: [(LoadedBoard, SchematicDocument) throws -> Void] = []
    private var demoTapAfterEdits: SIMD2<Double>?
    @Published var showSchematicExporter = false
    private(set) var schematicExport = SaveJob(files: [])

    // schematic wire drawing and tap-to-place tools
    @Published var schWireTool = false {
        didSet {
            guard schWireTool != oldValue else { return }

            if schWireTool && (!isSchematicView || schDocument == nil) {
                schWireTool = false
                return
            }

            if schWireTool {
                if !editMode {
                    editMode = true
                }

                if schPlaceTool != nil {
                    schPlaceTool = nil
                }

                if drawTool {
                    drawTool = false
                }

                if zoneDrawTool {
                    zoneDrawTool = false
                }

                if shapeDrawTool != nil {
                    cancelShapeDraw()
                }

                if measureMode {
                    measureMode = false
                }

                selection = nil
                highlightWholeNet = false

                if activeSheet == .schLabel {
                    activeSheet = nil
                }

                if annotateSheetShown {
                    annotateSheetShown = false
                }
            } else {
                pendingSchWire = nil
                schDrawsBus = false
            }

            schWireHint = nil
            demoStroke = nil
        }
    }
    /// The wire tool draws a bus.
    @Published private(set) var schDrawsBus = false
    @Published private(set) var schWireHint: String?
    @Published private(set) var pendingSchWire: SchematicWirePreview?
    @Published var schPlaceTool: SchematicPlaceTool? = nil {
        didSet {
            guard schPlaceTool != oldValue else { return }

            if schPlaceTool != nil && (!isSchematicView || schDocument == nil) {
                schPlaceTool = nil
                return
            }

            if schPlaceTool != nil {
                if !editMode {
                    editMode = true
                }

                if schWireTool {
                    schWireTool = false
                }

                if drawTool {
                    drawTool = false
                }

                if zoneDrawTool {
                    zoneDrawTool = false
                }

                if shapeDrawTool != nil {
                    cancelShapeDraw()
                }

                if measureMode {
                    measureMode = false
                }

                selection = nil
                highlightWholeNet = false

                if annotateSheetShown {
                    annotateSheetShown = false
                }
            } else {
                if activeSheet == .schLabel {
                    activeSheet = nil
                }

                clearPendingLabel()
            }
        }
    }
    private(set) var lastLabelKind: SchematicLabelKind = .local
    private(set) var lastLabelAngle = 0
    private var pendingLabelPoint: SIMD2<Double>?
    private var pendingSheetPoint: SIMD2<Double>?
    private(set) var pendingLabelInitialText = ""
    @Published var annotateSheetShown = false {
        didSet {
            guard annotateSheetShown != oldValue else { return }

            if annotateSheetShown && (!isSchematicView || schDocument == nil) {
                annotateSheetShown = false
                return
            }

            if annotateSheetShown {
                if schWireTool {
                    schWireTool = false
                }

                if schPlaceTool != nil {
                    schPlaceTool = nil
                }

                schWireHint = nil
                pendingSchWire = nil
                clearPendingLabel()
            }
        }
    }
    private(set) var lastAnnotateOrder = 0
    private(set) var lastAnnotateReset = false

    // changes made elsewhere: the open files with the modification dates read or saved here
    @Published var externalChange: ExternalChange?
    private var watchedFiles: [URL: Date] = [:]
    /// The one file (.netloom) the open project came from; projectFolderURL is its working folder then.
    private var container: ProjectContainer?
    private var pendingContainer: ProjectContainer?
    /// Something was written into the working folder of a project that has no file yet.
    private var containerPending = false {
        didSet { recovery.changed() }
    }
    @Published var showProjectFile = false
    /// Bookmarks for the recovery copy, made once per document and place.
    private var recoveryPlace: (id: UUID, file: URL?, folderMark: Data?, fileMark: Data?)?
    private var announcedChanges: [URL: Date] = [:]
    private var watchGeneration = 0
    private var checkingChanges = false
    private var changeTimer: Timer?

    let samples = [
        SampleBoard(id: "pic_programmer", title: String(localized: "PIC programmer (2 layers)"),
                    schematics: ["pic_programmer", "pic_sockets"]),
        SampleBoard(id: "pic_programmer_sch", title: String(localized: "PIC programmer schematic (2 sheets)"),
                    schematics: ["pic_programmer", "pic_sockets"], startWithSchematic: true,
                    resource: "pic_programmer"),
        SampleBoard(id: "ecc83-pp", title: String(localized: "ECC83 tube amplifier (2 layers)")),
        SampleBoard(id: "usb-pair", title: String(localized: "Differential pairs (2 layers)"), hasRules: true)
    ]

    private var launchHandled = false
    private var pendingFlip = false
    private var pendingFullScreen = false
    private var pendingPanel: String?
    /// The sample being opened, when it has rules beside it
    private var pendingSampleRules: URL?
    private var pendingActions: [String] = []

    init() {
        CoreLocalization.install()

        recovery.isUnsaved = { [weak self] in self?.unsavedEdits == true }
        recovery.snapshot = { [weak self] in self?.recoverySnapshot() }

        let saved = UserDefaults.standard.double(forKey: "NetloomGridStep")

        if UserDefaults.standard.object(forKey: "NetloomGridStep") != nil, saved >= 0 {
            gridStep = saved
        }

        // a file in cloud storage can change on another device while it is open here
        changeTimer = Timer.scheduledTimer(withTimeInterval: 20, repeats: true) { [weak self] _ in
            Task { @MainActor in
                self?.checkExternalChanges()
            }
        }
    }

    var highlight: HighlightSpec? {
        if multiSelection.count >= 2 {
            return HighlightSpec(item: multiSelection[0], wholeNet: false, others: Array(multiSelection.dropFirst()))
        }

        guard let selection else { return nil }
        return HighlightSpec(item: selection.item,
                             wholeNet: (highlightWholeNet || selection.item.itemType == .nothing)
                                 && selection.item.net > 0)
    }

    /// The footprint edits apply to: the selected footprint, or the footprint of a selected pad.
    var editFootprint: Int? {
        guard let item = selection?.item else { return nil }

        if item.itemType == .footprint || item.itemType == .schSymbol {
            return Int(item.index)
        }

        return item.footprint >= 0 ? Int(item.footprint) : nil
    }

    /// Plain-file boards (samples) can only be saved under a new name.
    var canSaveInPlace: Bool { schDocument != nil ? schematicSaveTarget != nil : fileURL != nil }

    var canEdit: Bool {
        (document != nil || schDocument != nil) && board != nil && !isRebuilding && !isLoading && !zoneFillRunning
    }

    var documentName: String { board?.name ?? "board" }
    /// The open board came from Gerber / drill files (no editing, checks or exports).
    var isFabricationView: Bool { board?.isFabrication == true }
    /// A schematic sheet is shown.
    var isSchematicView: Bool { board?.isSchematic == true }
    /// Gerber files and schematics: no editing, design check or fabrication output.
    var isViewOnly: Bool { isFabricationView || isSchematicView || isImportedView }
    /// Read from another program's files (Autodesk Eagle): for viewing only.
    var isImportedView: Bool { board?.isImported == true }

    /// Boards can be looked at in 3D; schematics and fabrication files cannot.
    var canShow3D: Bool { board != nil && !isSchematicView && !isFabricationView }
    var show3D: Bool { view3D && canShow3D }

    /// Unsaved edits, also of a board kept aside while its schematic is shown.
    var unsavedEdits: Bool { docState.modified || parkedView?.docState.modified == true || containerPending }

    /// The project has both a board and a schematic.
    var canSwitchView: Bool {
        project?.hasBoard == true && project?.hasSchematic == true && board != nil && !isLoading && !isRebuilding
    }

    // MARK: - Launch arguments (CI screenshots)

    /// -NetloomOpenSample <id>  -NetloomFlip YES  -NetloomPanel info|layers|search
    /// -NetloomDemo select|net|measure|labels|edit|route|drc|fab|gerber|view3d
    func handleLaunchArguments() {
        guard !launchHandled else { return }

        launchHandled = true
        let defaults = UserDefaults.standard

        if let name = defaults.string(forKey: "NetloomProjectFile") {
            openDemoProjectFile(name)
        } else if let id = defaults.string(forKey: "NetloomOpenSample"),
           let sample = samples.first(where: { $0.id == id }) {
            pendingFlip = defaults.bool(forKey: "NetloomFlip")
            pendingFullScreen = defaults.bool(forKey: "NetloomFullScreen")
            pendingPanel = defaults.string(forKey: "NetloomPanel")

            if pendingPanel == nil, defaults.bool(forKey: "NetloomZoneProperties") {
                pendingPanel = "zoneproperties"
            }

            if let demo = defaults.string(forKey: "NetloomDemo") {
                pendingActions.append(demo)
            }

            openSample(sample)
        } else if defaults.string(forKey: "NetloomDemo") == "newboard" {
            pendingPanel = defaults.string(forKey: "NetloomPanel")
            pendingActions.append("newboard")
            newBoard(name: "", layers: 2, width: 60, height: 40)
        } else if defaults.string(forKey: "NetloomDemo") == "newproject" {
            newProject(name: "Amplifier")
        }
    }

    /// -NetloomProjectFile <name>.netloom|<name>.zip (touch tests): the PIC programmer as a project in
    /// one file in the app's Documents, made when it is not there yet, and opened. -NetloomNoBoard YES: only
    /// its schematic.
    private func openDemoProjectFile(_ name: String) {
        let url = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
            .appendingPathComponent((name as NSString).lastPathComponent)

        if let demo = UserDefaults.standard.string(forKey: "NetloomDemo") {
            pendingActions.append(demo)
        }

        if !FileManager.default.fileExists(atPath: url.path) {
            var files: [ProjectArchive.File] = [(name: "pic_programmer/pic_programmer.kicad_pro", data: Data("{}\n".utf8))]

            let noBoard = UserDefaults.standard.bool(forKey: "NetloomNoBoard")

            for (part, ext) in [("pic_programmer", "kicad_pcb"), ("pic_programmer", "kicad_sch"), ("pic_sockets", "kicad_sch")]
            where !(noBoard && ext == "kicad_pcb") {
                guard let source = Bundle.main.url(forResource: part, withExtension: ext),
                      let data = try? Data(contentsOf: source) else { return }

                files.append((name: "pic_programmer/\(part).\(ext)", data: data))
            }

            guard let packed = try? ProjectArchive.pack(files) else { return }

            try? packed.write(to: url)
        }

        open(url: url)
    }

    private func runDemo(_ demo: String) {
        guard let board else { return }

        // pick the footprint with the most pads as a stable, interesting target
        let pads = board.footprints.map { fp -> (Int, Int) in
            (fp.id, board.footprintPadCount(fp.id))
        }
        let target = pads.max { $0.1 < $1.1 }?.0 ?? 0

        switch demo {
        case "select":
            selectFootprint(target)

        case "net":
            if let busiest = board.nets.max(by: { a, b in
                board.netPadCount(a.id) < board.netPadCount(b.id)
            }) {
                selectNet(busiest.id)
            }

        case "measure":
            measureMode = true
            let b = board.bounds
            measureA = SIMD2(b.minX + b.width * 0.2, b.minY + b.height * 0.3)
            measureB = SIMD2(b.minX + b.width * 0.7, b.minY + b.height * 0.7)

        case "labels":
            if let bounds = board.bounds(of: .footprint(0), wholeNet: false) {
                focus(on: bounds, minSize: 12)
            }

        case "edit":
            // edit mode with a rotated and moved footprint: shows the edit bar, the modified
            // state, undo, and the airwires the edit left behind
            editMode = true
            selectFootprint(target)
            rotateSelection(by: 90)

        case "tune":
            // a track made longer by meanders, before it is applied
            editMode = true
            let track = PickedItem(type: ItemType.track.rawValue, index: 40)
            select(track, candidates: [], tapPoint: nil)
            startTune()
            updateTune { $0.target += 12.5 }

            if let path = tuneOverlay?.paths.first {
                let xs = path.map(\.x), ys = path.map(\.y)
                focus(on: BoardBounds(minX: (xs.min() ?? 0) - 4, minY: (ys.min() ?? 0) - 6,
                                      maxX: (xs.max() ?? 0) + 4, maxY: (ys.max() ?? 0) + 2), minSize: 10)
            }

        case "pair":
            // both tracks of the USB pair from one stroke (sample usb-pair)
            drawTool = true
            routeSettings.pair = true
            demoStroke = [SIMD2(107, 110), SIMD2(114, 110), SIMD2(118, 106), SIMD2(126.9, 106)]
            focus(on: BoardBounds(minX: 101, minY: 100, maxX: 134, maxY: 116), minSize: 20)

        case "tuneskew", "tunepair":
            // the shorter track to the length of the other one, or both to the length the rules ask for
            editMode = true
            select(PickedItem(type: ItemType.track.rawValue, index: demo == "tunepair" ? 9 : 11), candidates: [], tapPoint: nil)
            startTune(demo == "tunepair" ? .pair : .skew)

            if demo == "tunepair" {
                updateTune { $0.target = 52.5 }
            }

            if let path = tuneOverlay?.paths.first {
                let xs = path.map(\.x), ys = path.map(\.y)
                focus(on: BoardBounds(minX: (xs.min() ?? 0) - 3, minY: (ys.min() ?? 0) - 5,
                                      maxX: (xs.max() ?? 0) + 3, maxY: (ys.max() ?? 0) + 2), minSize: 8)
            }

        case "route":
            // a wobbly stroke from a pad of the busiest footprint, shown with its clean track
            drawTool = true

            if let pose = board.footprintPose(target) {
                let start = board.snap(pose.position, tolerance: 6, visible: visibilityBytes()) ?? pose.position

                func stroke(_ dx: Double, _ dy: Double) -> [SIMD2<Double>] {
                    (0...60).map { i in
                        let t = Double(i) / 60
                        return SIMD2(start.x + dx * t,
                                     start.y + (t < 0.5 ? 0 : dy * (t - 0.5) * 2) + 0.25 * sin(t * 19))
                    }
                }

                // the first direction that gives a track which can be placed
                let tries: [(Double, Double)] = [(14, 9), (-14, 9), (14, -9), (-14, -9), (10, 4), (-10, 4),
                                                 (10, -4), (-10, -4), (6, 3), (-6, 3), (6, -3), (-6, -3)]
                var chosen = stroke(14, 9)

                for (dx, dy) in tries {
                    let points = stroke(dx, dy)

                    if let preview = board.buildRoute(points: points, settings: routeSettings, tolerance: 0.3,
                                                      snapRadius: 1.0, project: projectRules,
                                                      designRules: designRulesText),
                       preview.canCommit {
                        chosen = points
                        break
                    }
                }

                demoStroke = chosen

                let xs = chosen.map(\.x), ys = chosen.map(\.y)
                let b = BoardBounds(minX: (xs.min() ?? start.x) - 6, minY: (ys.min() ?? start.y) - 6,
                                    maxX: (xs.max() ?? start.x) + 6, maxY: (ys.max() ?? start.y) + 6)
                focus(on: b, minSize: 20)
            }

        case "view3d":
            setView3D(true)

        case "multiselect":
            runMultiSelectDemo(target: target)

        case "textprops":
            runTextPropsDemo()

        case "drawshape":
            runDrawShapeDemo()

        case "boardsetup":
            runBoardSetupDemo(page: .constraints)

        case "netclasses":
            runBoardSetupDemo(page: .netClasses)

        case "crossprobe":
            selectFootprint(target)
            switchView()

        case "select3d":
            selectFootprint(target)
            setView3D(true)

        case "drc":
            runDRC()
            showDRC = true

        case "newboard":
            // a new board with an example footprint placed below its outline
            if let fp = library.source.read(FootprintID(library: FootprintLibrary.builtInName,
                                                       name: "R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal")) {
                placeFootprint(fp, reference: "R1", value: "10k", angle: 0, focus: false)
            }

        case "pcbupdate":
            planPcbUpdate()

        case "symbols", "placesymbol", "symbolfields", "schwire", "schlabel", "annotate", "erc", "schpaste",
             "schsheet", "schbus":
            // the symbol library, a placed symbol, fields, wire tool, label sheet, annotate sheet, ERC or a
            // copied and pasted symbol over a schematic in edit mode
            symbolDemo = demo
            editMode = true

        case "schedit":
            // edit mode on a schematic, a small symbol dragged down with its wires
            schematicDemo = true
            editMode = true

        case "fab":
            showFab = true
            makeFabrication()

        case "pdf", "pdfhome":
            // the PDF sheet; films for making the board at home
            pdfDemoKind = demo == "pdfhome" ? .home : nil
            showPdf = true

        case "step":
            showStep = true

        case "bom":
            showBom = true

        case "page":
            openPageSettings()

        case "sheet":
            // the first sub-sheet of a schematic
            if let child = board.sheets.first(where: { $0.parent == board.sheetIndex }) {
                openSheet(child.id)
            }

        case "gerber":
            // the board's own fabrication files, opened again as a Gerber set
            let zip = board.makeFabrication(baseName: board.name, useAuxOrigin: false).zip
            let name = board.name
            loadFabrication(name: name) { [(name: "\(name)-fab.zip", data: zip)] }

        default:
            break
        }
    }

    // MARK: - Opening

    func open(url: URL) {
        // library parts open in their own editor, above whatever is open
        if let kind = PartKind(url: url) {
            openPart(kind, url: url)
            return
        }

        if unsavedEdits {
            pendingAction = .open(url)
            return
        }

        if url.hasDirectoryPath {
            openFolderOrFiles(urls: [url])
            return
        }

        if ["netloom", "zip"].contains(url.pathExtension.lowercased()) {
            openProjectFile(url)
            return
        }

        let name = url.deletingPathExtension().lastPathComponent
        load(name: name, url: url) {
            try FileReader.read(url: url)
        }
    }

    /// A project in one file; a zip can hold a KiCad project too, or Gerber files.
    private func openProjectFile(_ url: URL) {
        guard !isLoading else { return }

        let name = url.deletingPathExtension().lastPathComponent
        let isOurs = url.pathExtension.lowercased() == ProjectContainer.fileExtension
        isLoading = true
        loadingName = name
        errorMessage = nil

        Task.detached(priority: .userInitiated) {
            let outcome = Result<ProjectContainer?, Error> {
                let data = try FileReader.read(url: url)

                do {
                    return try ProjectContainer(data, url: isOurs ? url : nil, name: name)
                } catch {
                    if isOurs {
                        throw error
                    }

                    return nil
                }
            }

            await self.projectFileOpened(outcome, url: url, name: name)
        }
    }

    private func projectFileOpened(_ outcome: Result<ProjectContainer?, Error>, url: URL, name: String) {
        isLoading = false

        switch outcome {
        case .success(let opened?):
            pendingContainer = opened
            openFolderOrFiles(urls: [opened.folder], name: name)
        case .success(.none):
            load(name: name, url: url) {
                try FileReader.read(url: url)
            }
        case .failure(let error):
            errorMessage = error.localizedDescription
        }
    }

    /// The project's files as they are now, with the edits: for one file or a folder of its own.
    func projectFiles() async throws -> [ProjectArchive.File] {
        let folder = projectFolderURL
        let name = documentName
        var snapshot = recoverySnapshot()

        // while the board is being built again its text cannot be read
        for _ in 0..<100 where snapshot == nil {
            try await Task.sleep(nanoseconds: 100_000_000)
            snapshot = recoverySnapshot()
        }

        guard let (info, texts) = snapshot else {
            throw NetloomError.message(String(localized: "The file could not be read."))
        }

        let current = zip(info.files, texts).map { (name: $0.name, modified: $0.modified, data: $1) }
        let project = folder == nil ? projectRules : nil, rules = folder == nil ? designRulesText : nil

        return try await Task.detached(priority: .userInitiated) {
            var files = try folder.map { try ProjectArchive.files(in: $0) } ?? []

            for file in current {
                if let i = files.firstIndex(where: { $0.name == file.name }) {
                    // what was not changed here is newest in the folder
                    if file.modified {
                        files[i].data = file.data
                    }
                } else {
                    files.append((name: file.name, data: file.data))
                }
            }

            guard !files.isEmpty else {
                throw NetloomError.message(String(localized: "The folder is empty."))
            }

            // KiCad opens a project by this file
            let board = files.first { $0.name.lowercased().hasSuffix(".kicad_pcb") }?.name
            let stem = ((board ?? files.first?.name ?? name) as NSString).deletingPathExtension

            if !files.contains(where: { $0.name.lowercased().hasSuffix(".kicad_pro") }) {
                files.append((name: stem + ".kicad_pro", data: project ?? Data("{}\n".utf8)))
            }

            if let rules, !files.contains(where: { $0.name.lowercased().hasSuffix(".kicad_dru") }) {
                files.append((name: stem + ".kicad_dru", data: rules))
            }

            return files
        }.value
    }

    /// The project has a file of its own now: work goes on in it.
    func projectFileSaved(_ saved: SavedFile) {
        if let url = saved.url {
            dropEdits()
            open(url: url)
        } else {
            keepAsSaved()
        }

        showToast(String(localized: "Saved: \(saved.name)"))
    }

    /// Everything open was written, but it is not known where: it stays open, and the next Save asks again.
    private func keepAsSaved() {
        document?.markSaved()
        schDocument?.markSaved()
        parkedView?.document?.markSaved()
        parkedView?.schDocument?.markSaved()
        parkedView?.docState.modified = false
        docState.modified = false
        containerPending = false
    }

    /// What was changed counts as saved or dropped; the document is replaced next.
    private func dropEdits() {
        parkedView = nil
        containerPending = false
        docState.modified = false
    }

    /// After something was written into the project folder: into the one file as well.
    private func containerWritten() throws {
        guard let container else { return }

        if container.url == nil {
            containerPending = true
        } else {
            try container.write()
        }
    }

    /// A .kicad_mod or .kicad_sym file in the footprint and symbol editor.
    private func openPart(_ kind: PartKind, url: URL) {
        Task {
            let outcome = await Task.detached(priority: .userInitiated) { Result { try FileReader.read(url: url) } }.value

            switch outcome {
            case .success(let text): partRequest = PartEditRequest(kind: kind, text: text, name: "", file: url)
            case .failure(let error): errorMessage = error.localizedDescription
            }
        }
    }

    /// An empty footprint or symbol in the editor.
    func newPart(_ kind: PartKind) {
        partRequest = PartEditRequest(kind: kind, text: nil, name: kind == .footprint ? "New_Footprint" : "New_Symbol")
    }

    /// CI screenshots: a part of the built-in library, such as "Package_DIP:DIP-8_W7.62mm".
    func openLibraryPart(_ kind: PartKind, id: String) {
        guard let id = FootprintID(id) else { return }

        let text = kind == .footprint ? LibraryPack.footprints?.read(id) : LibraryPack.symbols?.symbol(id)

        if let text {
            partRequest = PartEditRequest(kind: kind, text: text, name: kind == .footprint ? "" : id.name)
        }
    }

    /// Several files picked at once: a set of Gerber / drill files (or folders and zips of them).
    func open(urls: [URL]) {
        if urls.count == 1, let url = urls.first {
            open(url: url)
            return
        }

        guard !urls.isEmpty else { return }

        if unsavedEdits {
            pendingAction = .openFiles(urls)
            return
        }

        openFolderOrFiles(urls: urls)
    }

    /// Folders and several files: a KiCad project (board and / or schematic) when they hold
    /// one, otherwise a set of Gerber and drill files.
    private func openFolderOrFiles(urls: [URL], name given: String? = nil) {
        guard !isLoading else { return }

        let name = given ?? Self.fabricationName(urls)
        isLoading = true
        loadingName = name
        errorMessage = nil
        pendingFolderURL = urls.count == 1 && urls[0].hasDirectoryPath ? urls[0] : nil
        let folder = pendingFolderURL

        Task.detached(priority: .userInitiated) {
            let outcome: Result<(BoardDocument?, LoadedBoard), Error>
            var project: ProjectFiles?
            // the board of a project folder is saved back into the folder
            var boardURL: URL?

            do {
                if let files = try FileReader.readProject(urls: urls),
                   let found = ProjectFiles.from(files: files, name: name) {
                    project = found

                    // work on a project starts in the schematic: a board that nothing is on yet can wait
                    func startsInSchematic(_ loaded: LoadedBoard) -> Bool {
                        found.hasSchematic && loaded.isBlank
                    }

                    if let board = found.board, found.isEagle {
                        outcome = .success((nil, try LoadedBoard.load(data: board.data, name: found.name)))
                    } else if let board = found.board {
                        boardURL = folder?.appendingPathComponent(board.name)
                        let doc = try BoardDocument.create(data: board.data)
                        let loaded = try LoadedBoard.load(document: doc, name: found.name, fileSize: board.data.count)

                        if startsInSchematic(loaded) {
                            outcome = .success((nil, try LoadedBoard.loadSchematic(files: found.schematicFiles, name: found.name)))
                        } else {
                            outcome = .success((doc, loaded))
                        }
                    } else {
                        outcome = .success((nil, try LoadedBoard.loadSchematic(files: found.schematicFiles, name: found.name)))
                    }
                } else {
                    let loaded = try LoadedBoard.loadFabrication(files: try FileReader.readAll(urls: urls), name: name)
                    outcome = .success((nil, loaded))
                }
            } catch {
                outcome = .failure(error)
            }

            await self.finish(outcome, url: boardURL, project: project)
        }
    }

    private func loadFabrication(name: String, read: @escaping @Sendable () throws -> [(name: String, data: Data)]) {
        guard !isLoading else { return }

        isLoading = true
        loadingName = name
        errorMessage = nil

        Task.detached(priority: .userInitiated) {
            let outcome: Result<(BoardDocument?, LoadedBoard), Error>

            do {
                let loaded = try LoadedBoard.loadFabrication(files: try read(), name: name)
                outcome = .success((nil, loaded))
            } catch {
                outcome = .failure(error)
            }

            await self.finish(outcome, url: nil)
        }
    }

    /// "board" for board-F_Cu.gbr, board-B_Cu.gbr ...; a folder or zip gives its own name.
    nonisolated static func fabricationName(_ urls: [URL]) -> String {
        if urls.count == 1, let url = urls.first {
            return url.deletingPathExtension().lastPathComponent
        }

        let stems = urls.map { $0.deletingPathExtension().lastPathComponent }
        var prefix = stems.first ?? ""

        for stem in stems.dropFirst() {
            while !prefix.isEmpty && !stem.hasPrefix(prefix) {
                prefix.removeLast()
            }
        }

        let trimmed = prefix.trimmingCharacters(in: CharacterSet(charactersIn: "-_. "))
        return trimmed.isEmpty ? String(localized: "Gerber files") : trimmed
    }

    func openSample(_ sample: SampleBoard) {
        if unsavedEdits {
            pendingAction = .openSample(sample)
            return
        }

        guard let url = Bundle.main.url(forResource: sample.resource, withExtension: "kicad_pcb") else {
            errorMessage = String(localized: "The sample file is missing from the app.")
            return
        }

        let schematicURLs = sample.schematics.compactMap { Bundle.main.url(forResource: $0, withExtension: "kicad_sch") }

        guard schematicURLs.count == sample.schematics.count else {
            errorMessage = String(localized: "The sample file is missing from the app.")
            return
        }

        guard !sample.schematics.isEmpty else {
            pendingSampleRules = sample.hasRules && !isLoading ? url : pendingSampleRules
            load(name: sample.resource, url: nil) {
                try Data(contentsOf: url)
            }
            return
        }

        guard !isLoading else { return }

        isLoading = true
        loadingName = sample.resource
        errorMessage = nil
        let name = sample.resource
        let startWithSchematic = sample.startWithSchematic

        Task.detached(priority: .userInitiated) {
            let outcome: Result<(BoardDocument?, LoadedBoard), Error>
            var project: ProjectFiles?

            do {
                let boardData = try Data(contentsOf: url)
                let schematic = try schematicURLs.map { (name: $0.lastPathComponent, data: try Data(contentsOf: $0)) }
                project = ProjectFiles(name: name, board: (name: url.lastPathComponent, data: boardData), schematic: schematic)

                if startWithSchematic {
                    outcome = .success((nil, try LoadedBoard.loadSchematic(files: schematic, root: 0, name: name)))
                } else {
                    let doc = try BoardDocument.create(data: boardData)
                    outcome = .success((doc, try LoadedBoard.load(document: doc, name: name, fileSize: boardData.count)))
                }
            } catch {
                outcome = .failure(error)
            }

            await self.finish(outcome, url: nil, project: project)
        }
    }

    private func load(name: String, url: URL?, read: @escaping @Sendable () throws -> Data) {
        guard !isLoading else { return }

        isLoading = true
        loadingName = name
        errorMessage = nil

        Task.detached(priority: .userInitiated) {
            let outcome: Result<(BoardDocument?, LoadedBoard), Error>

            do {
                let data = try read()

                if LoadedBoard.looksLikeSchematic(data) {
                    // one schematic file: its sub-sheets come with the project folder
                    let file = url?.lastPathComponent ?? name
                    let loaded = try LoadedBoard.loadSchematic(files: [(name: file, data: data)], root: 0, name: name)
                    outcome = .success((nil, loaded))
                } else if LoadedBoard.eagleKind(data) != Int32(KP_EAGLE_NONE) {
                    // an Autodesk Eagle board: view only
                    outcome = .success((nil, try LoadedBoard.load(data: data, name: name)))
                } else if LoadedBoard.looksLikeFabrication(data) {
                    // a Gerber, drill or zip file: view only
                    let file = url?.lastPathComponent ?? name
                    let loaded = try LoadedBoard.loadFabrication(files: [(name: file, data: data)], name: name)
                    outcome = .success((nil, loaded))
                } else {
                    let doc = try BoardDocument.create(data: data)
                    let loaded = try LoadedBoard.load(document: doc, name: name, fileSize: data.count)
                    outcome = .success((doc, loaded))
                }
            } catch {
                outcome = .failure(error)
            }

            await self.finish(outcome, url: url)
        }
    }

    private func finish(_ outcome: Result<(BoardDocument?, LoadedBoard), Error>, url: URL?,
                        project: ProjectFiles? = nil) {
        isLoading = false
        let sampleRules = pendingSampleRules
        pendingSampleRules = nil

        switch outcome {
        case .success(let (doc, loaded)):
            recovery.begin()
            replaceContainer(with: project != nil ? pendingContainer : nil)
            self.project = project
            parkedView = nil
            projectFolderURL = project != nil ? pendingFolderURL : nil
            schematicFileURL = loaded.isSchematic && project == nil ? url : nil
            pendingFolderURL = nil
            present(ParkedView(board: loaded, document: doc, fileURL: doc == nil ? nil : url,
                               docState: doc.map { DocumentState($0) } ?? DocumentState()))
            flipped = pendingFlip && !loaded.isSchematic
            pendingFlip = false

            let enterFullScreen = pendingFullScreen
            pendingFullScreen = false

            if enterFullScreen {
                toggleFullScreen()
            }

            if doc != nil {
                loadSiblingRules(for: url ?? sampleRules)

                if url == nil { // a sample's own rules cannot be written
                    projectRulesURL = nil
                    designRulesURL = nil
                }
            } else if loaded.isSchematic {
                if let pro = project?.projectFile, !pro.data.isEmpty {
                    projectRules = pro.data
                    projectRulesName = (pro.name as NSString).lastPathComponent
                    designRulesText = nil
                    designRulesSourceName = nil
                    designRulesURL = nil
                } else {
                    loadSiblingRules(for: url)
                }
            } else {
                loadSiblingRules(for: nil)
            }

            if startsNewProject {
                startsNewProject = false
                containerPending = true // it has no file yet
                editMode = true
            }

            if let panel = pendingPanel {
                pendingPanel = nil
                autoPanel = panel
            }

            let actions = pendingActions
            pendingActions = []

            for action in actions {
                runDemo(action)
            }

        case .failure(let error):
            startsNewProject = false
            pendingContainer?.removeFolder()
            pendingContainer = nil
            errorMessage = error.localizedDescription
        }
    }

    private func replaceContainer(with new: ProjectContainer?) {
        if container?.work != new?.work {
            container?.removeFolder()
        }

        container = new
        pendingContainer = nil
        containerPending = false
    }

    /// Shows a board, schematic sheet or Gerber set with fresh view state.
    private func present(_ view: ParkedView, keepLayers: Bool = false) {
        abortZoneFill()
        fillZonesAfterRebuild = false
        rebuildGeneration += 1 // a rebuild of the previous document must not land here
        document = view.document
        schDocument = view.schDocument
        fileURL = view.fileURL
        docState = view.docState
        boardEditDepth = view.boardEditDepth
        zonesCleanDepths = view.zonesCleanDepths
        zonesStale = !zonesCleanDepths.contains(boardEditDepth)
        dragPreview = nil
        isRebuilding = false
        activeSheet = nil
        zoneSheetMode = nil

        let sameLayers = keepLayers && board?.slots.count == view.board.slots.count
        board = view.board

        if !sameLayers {
            visibleSlots = Set(view.board.slots.filter { $0.defaultVisible }.map { $0.id })
            hiddenKinds = []
        }

        if !keepLayers {
            view3D = false
            exitFullScreen()
        }

        flipped = false
        cursorText = nil
        selection = nil
        selectTool = false
        multiSelection = []
        selectRect = nil
        highlightWholeNet = false
        measureMode = false
        editMode = false
        routeSettings.slot = -1
        drcReport = nil
        drcFocusID = nil
        showDRC = false
        if !keepLayers {
            ercRunGeneration += 1
            schematicRevision += 1
            ercReport = nil
            ercRunning = false
            ercFocusID = nil
            showERC = false
            ercRevision = -1
            ercUsedProjectRules = false
            openErcAfterRebuild = false
        }
        fabPackage = nil
        showFab = false
        showPdf = false
        showBom = false
        showPageSettings = false
        showStep = false
        drawTool = false
        zoneDrawTool = false
        zoneOutlinePoints = []
        cancelShapeDraw()
        textSheetMode = nil
        shapeSheetState = nil
        clearSchematicTools()
        fitToken += 1
        watch(watchList())
        applyCrossProbe()
    }

    // MARK: - Unsaved work of an earlier session

    /// The open design with its edits, for the recovery copy. nil: it cannot be read just now.
    private func recoverySnapshot() -> (info: RecoveryInfo, files: [Data])? {
        // a background task reads the documents meanwhile
        guard !isRebuilding, !isLoading, let board else { return nil }

        let doc = document ?? parkedView?.document
        let sch = schDocument ?? parkedView?.schDocument
        var entries: [RecoveryInfo.Entry] = [], files: [Data] = []

        func add(_ name: String, _ role: RecoveryInfo.Role, _ modified: Bool, _ data: Data) {
            entries.append(RecoveryInfo.Entry(name: name, role: role, modified: modified))
            files.append(data)
        }

        if let doc {
            let name = project?.board?.name ?? fileURL?.lastPathComponent ?? "\(board.name).kicad_pcb"
            add(name, .board, doc.isModified, doc.text())
        } else if let known = project?.board {
            add(known.name, .board, false, known.data)
        }

        if let sch {
            for file in 0..<sch.fileCount {
                add(sch.fileName(file), .sheet, sch.isFileModified(file), sch.fileText(file))
            }
        } else {
            for file in project?.schematic ?? [] {
                add(file.name, .sheet, false, file.data)
            }
        }

        if let settings = project?.projectFile {
            add(settings.name, .project, false, settings.data)
        }

        for file in project?.drawingSheets ?? [] {
            add(file.name, .drawingSheet, false, file.data)
        }

        guard !entries.isEmpty else { return nil }

        if recoveryPlace?.id != recovery.id || recoveryPlace?.file != (fileURL ?? schematicFileURL) {
            // the working folder of a project file is known by its name, only its file needs a bookmark
            let file = container != nil ? container?.url : projectFolderURL == nil ? fileURL ?? schematicFileURL : nil
            recoveryPlace = (recovery.id, fileURL ?? schematicFileURL,
                             container == nil ? RecoveryStore.bookmark(projectFolderURL) : nil, RecoveryStore.bookmark(file))
        }

        let schematicBoard = board.isSchematic ? board : parkedView?.board
        var info = RecoveryInfo(id: recovery.id, kind: project != nil ? .project : doc != nil ? .board : .schematic,
                                name: project?.name ?? board.name, files: entries,
                                folder: recoveryPlace?.folderMark, file: recoveryPlace?.fileMark)
        info.work = container?.work
        info.onSchematic = board.isSchematic
        info.zonesStale = document != nil ? zonesStale
            : parkedView.map { !$0.zonesCleanDepths.contains($0.boardEditDepth) } ?? false
        info.sheet = schematicBoard?.isSchematic == true ? schematicBoard?.sheetIndex ?? 0 : 0

        for (url, date) in watchedFiles {
            let name = projectFolderURL.flatMap { folder in
                entries.first { folder.appendingPathComponent($0.name) == url }?.name
            } ?? url.lastPathComponent
            info.known[name] = date
        }

        return (info, files)
    }

    func lookForRecovery() {
        Task {
            let found = await Task.detached(priority: .userInitiated) { RecoveryStore.all() }.value
            recoverable = found.filter { $0.id != recovery.id }

            // nothing is open or being opened: the other working folders are of no use any more
            if board == nil, !isLoading, pendingContainer == nil {
                ProjectContainer.removeOthers(than: Set(found.compactMap { $0.work }))
            }
        }
    }

    func forgetRecovery(_ info: RecoveryInfo) {
        RecoveryStore.remove(info.id)
        recoverable.removeAll { $0.id == info.id }
    }

    /// Opens the unsaved work again: still unsaved, and "Save" writes where it would have written.
    func recover(_ info: RecoveryInfo) {
        guard !isLoading, !unsavedEdits else { return }

        isLoading = true
        loadingName = info.name
        errorMessage = nil

        Task.detached(priority: .userInitiated) {
            let outcome = Result { try RecoveredDesign(info) }
            await self.finishRecovery(info, outcome)
        }
    }

    private func finishRecovery(_ info: RecoveryInfo, _ outcome: Result<RecoveredDesign, Error>) {
        isLoading = false

        switch outcome {
        case .success(let design):
            if let part = design.part {
                recoverable.removeAll { $0.id == info.id }
                partRequest = part
                return
            }

            guard let shown = info.onSchematic ? design.schematic ?? design.board : design.board ?? design.schematic else { return }

            // the kept copy stays until this is saved
            recovery.begin(info.id)
            replaceContainer(with: design.container)
            project = design.project
            projectFolderURL = design.project != nil ? design.folder : nil
            schematicFileURL = design.project == nil && design.board == nil ? design.file : nil
            parkedView = design.board != nil && design.schematic != nil ? (info.onSchematic ? design.board : design.schematic) : nil
            present(shown)
            loadSiblingRules(for: design.board?.fileURL)

            if projectRules == nil, let settings = design.project?.projectFile, !settings.data.isEmpty {
                projectRules = settings.data
                projectRulesName = (settings.name as NSString).lastPathComponent
            }

            // the versions the edits were made on, not today's: a change made since is noticed
            watchGeneration += 1
            watchedFiles = [:]

            for url in watchList() {
                let name = design.folder.flatMap { folder in
                    info.files.first { folder.appendingPathComponent($0.name) == url }?.name
                } ?? url.lastPathComponent
                watchedFiles[url] = info.known[name]
            }

            recoverable.removeAll { $0.id == info.id }
            containerPending = design.container != nil && design.container?.url == nil
            editMode = true
            showToast(String(localized: "Your unsaved work is back. Save it to keep it."))
            checkExternalChanges()

        case .failure(let error):
            errorMessage = error.localizedDescription
        }
    }

    // MARK: - Board and schematic of a project

    /// Switches between the board and the schematic of the project; the other one is kept
    /// (with its edits) until a new file is opened.
    func switchView() {
        guard canSwitchView, let current = board, let project else { return }

        noteCrossProbe()
        clearSchematicTools()

        let parked = ParkedView(board: current, document: document, fileURL: fileURL, docState: docState,
                                schDocument: schDocument, boardEditDepth: boardEditDepth,
                                zonesCleanDepths: zonesCleanDepths)

        if let other = parkedView {
            parkedView = parked
            present(other)
            continuePcbUpdate()
            return
        }

        isLoading = true
        loadingName = project.name

        let toSchematic = !current.isSchematic
        let boardURL = projectFolderURL.flatMap { folder in project.board.map { folder.appendingPathComponent($0.name) } }

        Task.detached(priority: .userInitiated) {
            let outcome: Result<ParkedView, Error>

            do {
                if toSchematic {
                    outcome = .success(ParkedView(board: try LoadedBoard.loadSchematic(files: project.schematicFiles, name: project.name),
                                                  document: nil, fileURL: nil, docState: DocumentState()))
                } else if let boardFile = project.board, project.isEagle {
                    outcome = .success(ParkedView(board: try LoadedBoard.load(data: boardFile.data, name: project.name),
                                                  document: nil, fileURL: nil, docState: DocumentState()))
                } else if let boardFile = project.board {
                    let doc = try BoardDocument.create(data: boardFile.data)
                    let loaded = try LoadedBoard.load(document: doc, name: project.name, fileSize: boardFile.data.count)
                    outcome = .success(ParkedView(board: loaded, document: doc, fileURL: boardURL, docState: DocumentState(doc)))
                } else {
                    throw NetloomError.message(String(localized: "The file could not be opened."))
                }
            } catch {
                outcome = .failure(error)
            }

            await self.finishSwitch(outcome, parked: parked)
        }
    }

    private func finishSwitch(_ outcome: Result<ParkedView, Error>, parked: ParkedView) {
        isLoading = false

        switch outcome {
        case .success(let view):
            parkedView = parked
            present(view)
            continuePcbUpdate()
        case .failure(let error):
            updatePcbAfterSwitch = false
            dropCrossProbe()
            errorMessage = error.localizedDescription
        }
    }

    // MARK: - Schematic sheets

    /// Opens another sheet of the schematic, then optionally selects something on it.
    func openSheet(_ index: Int, then followUp: SheetFollowUp = .none) {
        guard let current = board, current.isSchematic, index >= 0, index < current.sheets.count, !isLoading else {
            return
        }

        if index == current.sheetIndex {
            runFollowUp(followUp)
            return
        }

        clearSchematicTools()
        isLoading = true
        loadingName = current.sheets[index].title

        let schDocument = self.schDocument
        let editing = editMode

        Task.detached(priority: .userInitiated) {
            let outcome: Result<LoadedBoard, Error>

            do {
                if let schDocument {
                    outcome = .success(try LoadedBoard.load(schematic: schDocument, sheet: index, name: current.name))
                } else {
                    outcome = .success(try current.openSheet(index))
                }
            } catch {
                outcome = .failure(error)
            }

            await self.finishSheet(outcome, then: followUp, schDocument: schDocument, editing: editing)
        }
    }

    private func finishSheet(_ outcome: Result<LoadedBoard, Error>, then followUp: SheetFollowUp,
                             schDocument: SchematicDocument?, editing: Bool) {
        isLoading = false

        switch outcome {
        case .success(let loaded):
            present(ParkedView(board: loaded, document: nil, fileURL: nil,
                               docState: schDocument.map { DocumentState($0) } ?? DocumentState(),
                               schDocument: schDocument), keepLayers: true)

            if editing && schDocument != nil {
                editMode = true
            }

            runFollowUp(followUp)
        case .failure(let error):
            showToast(error.localizedDescription, isError: true)
        }
    }

    private func runFollowUp(_ followUp: SheetFollowUp) {
        switch followUp {
        case .none: break
        case .selectNet(let net): selectNet(Int(net))
        case .selectSymbol(let index): selectFootprint(index)
        case .focusERC(let entry): applyERCFocus(entry)
        }
    }

    /// The sheet the selected sheet box or sheet pin leads to.
    var selectedSheetTarget: Int? {
        guard let board, board.isSchematic, let item = selection?.item else { return nil }

        switch item.itemType {
        case .schSheet: return board.childSheet(forSheetItem: Int(item.index))
        case .schSheetPin: return item.footprint >= 0 ? board.childSheet(forSheetItem: Int(item.footprint)) : nil
        default: return nil
        }
    }

    /// Other sheets on which the selected item's net appears.
    var selectedNetOtherSheets: [SheetEntry] {
        guard let board, board.isSchematic, let net = selection?.item.net, net > 0 else { return [] }

        return board.netSheets(net).filter { $0 != board.sheetIndex && $0 < board.sheets.count }.map { board.sheets[$0] }
    }

    func showNetOnSheet(_ sheet: Int) {
        guard let net = selection?.item.net, net > 0 else { return }
        openSheet(sheet, then: .selectNet(net))
    }

    /// A symbol found by search, on whichever sheet it is.
    func selectSchematicSymbol(_ entry: SchematicSymbolEntry) {
        openSheet(entry.sheet, then: .selectSymbol(entry.index))
    }

    /// A net found by search: on this sheet when it is here, else on the first sheet it is on.
    func goToNet(_ net: Int) {
        guard let board else { return }

        if board.isSchematic {
            let sheets = board.netSheets(Int32(net))

            if !sheets.contains(board.sheetIndex), let first = sheets.first {
                openSheet(first, then: .selectNet(Int32(net)))
                return
            }
        }

        selectNet(net)
    }

    /// Back to the start screen.
    func close() {
        if unsavedEdits {
            pendingAction = .close
            return
        }

        recovery.drop()
        recovery.begin()
        replaceContainer(with: nil)
        abortZoneFill()
        fillZonesAfterRebuild = false
        boardEditDepth = 0
        zonesCleanDepths = [0]
        zonesStale = false
        rebuildGeneration += 1
        project = nil
        parkedView = nil
        board = nil
        document = nil
        schDocument = nil
        projectFolderURL = nil
        schematicFileURL = nil
        fileURL = nil
        docState = DocumentState()
        cursorText = nil
        selection = nil
        view3D = false
        exitFullScreen()
        measureMode = false
        drawTool = false
        zoneDrawTool = false
        zoneOutlinePoints = []
        zoneSheetMode = nil
        cancelShapeDraw()
        textSheetMode = nil
        shapeSheetState = nil
        clearSchematicTools()
        editMode = false
        isRebuilding = false
        drcReport = nil
        ercRunGeneration += 1
        ercReport = nil
        ercRunning = false
        ercFocusID = nil
        showERC = false
        ercRevision = -1
        ercUsedProjectRules = false
        openErcAfterRebuild = false
        fabPackage = nil
        projectRules = nil
        projectRulesName = nil
        projectRulesURL = nil
        showBoardSetup = false
        boardSetupSeedPower = false
        designRulesText = nil
        designRulesURL = nil
        watch([])
        lookForRecovery()
    }

    /// The user chose to drop the unsaved edits.
    func discardAndContinue() {
        guard let action = pendingAction else { return }

        pendingAction = nil
        dropEdits() // lets the action through; the document is replaced anyway

        switch action {
        case .open(let url): open(url: url)
        case .openFiles(let urls): open(urls: urls)
        case .openSample(let sample): openSample(sample)
        case .newProject(let name): newProject(name: name)
        case .newBoard(let name, let layers, let width, let height):
            newBoard(name: name, layers: layers, width: width, height: height)
        case .close: close()
        }
    }

    /// Save, then carry on with the waiting action.
    func saveAndContinue() {
        let action = pendingAction
        save()

        // the other view of the project can have edits of its own
        if !docState.modified, parkedView?.docState.modified == true {
            switchView()
            save()
        }

        if unsavedEdits {
            pendingAction = nil
            actionAfterSaveAs = showExporter || showSchematicExporter ? action : nil
        } else {
            discardAndContinue()
        }
    }

    // MARK: - View state

    func requestFit() {
        fitToken += 1
    }

    /// Toggles full-screen viewing; entering full screen cancels active zone draw, track draw and measurement.
    func toggleFullScreen() {
        if isFullScreen {
            exitFullScreen()
            return
        }

        guard board != nil else { return }

        if zoneDrawTool {
            cancelZoneDraw()
        }

        if shapeDrawTool != nil {
            cancelShapeDraw()
        }

        if drawTool {
            drawTool = false
        }

        clearSchematicTools()

        if measureMode || measureA != nil {
            clearMeasurement()
            measureMode = false
        }

        isFullScreen = true
    }

    /// Leaves full-screen viewing mode if active.
    func exitFullScreen() {
        if isFullScreen {
            isFullScreen = false
        }
    }

    /// The board in 3D over the 2D canvas, where nothing is selected, measured or drawn.
    func setView3D(_ enabled: Bool) {
        view3D = enabled

        if enabled {
            selection = nil
            measureMode = false
            drawTool = false
            zoneDrawTool = false
            cancelShapeDraw()
            clearSchematicTools()
        }
    }

    func isVisible(_ slot: LayerSlot) -> Bool {
        visibleSlots.contains(slot.id)
    }

    func setVisible(_ slot: LayerSlot, _ visible: Bool) {
        if visible {
            visibleSlots.insert(slot.id)
        } else {
            visibleSlots.remove(slot.id)
        }
    }

    func isShown(_ category: ObjectCategory) -> Bool {
        !category.kinds.contains { hiddenKinds.contains($0) }
    }

    func setShown(_ category: ObjectCategory, _ shown: Bool) {
        for k in category.kinds {
            if shown {
                hiddenKinds.remove(k)
            } else {
                hiddenKinds.insert(k)
            }
        }
    }

    func showAllLayers() {
        guard let board else { return }
        visibleSlots = Set(board.slots.map { $0.id })
    }

    /// Only copper, board outline and holes: what you need to follow traces.
    func showCopperOnly() {
        guard let board else { return }
        visibleSlots = Set(board.slots.filter {
            $0.kind == .copper || $0.kind == .edge || $0.kind == .virtualSlot
        }.map { $0.id })
    }

    /// Only one side: its copper, silk, mask and the outline.
    func showSide(front: Bool) {
        guard let board else { return }
        let side = front ? 1 : -1
        visibleSlots = Set(board.slots.filter {
            $0.side == side || $0.kind == .edge || $0.kind == .virtualSlot
        }.map { $0.id })
        flipped = !front
    }

    func setCursor(_ point: SIMD2<Double>) {
        cursorText = String(format: "X %.3f mm   Y %.3f mm", point.x, point.y)
    }

    /// One byte per slot for the core's picking functions.
    private func visibilityBytes() -> [UInt8] {
        guard let board else { return [] }
        return board.slots.map { visibleSlots.contains($0.id) ? 1 : 0 }
    }

    private func hiddenKindMask() -> UInt32 {
        hiddenKinds.reduce(UInt32(0)) { mask, kind in
            kind >= 0 && kind < 32 ? mask | (UInt32(1) << UInt32(kind)) : mask
        }
    }

    // MARK: - Taps

    /// A tap on the board at a world position; tolerance is in millimetres.
    func handleTap(at point: SIMD2<Double>, tolerance: Double) {
        guard let board else { return }

        setCursor(point)
        lastTapPoint = point

        if selectTool && editMode {
            toggleGroupItem(at: point, tolerance: tolerance)
            return
        }

        if !multiSelection.isEmpty {
            multiSelection = []
        }

        if measureMode {
            measureTap(at: point, tolerance: tolerance)
            return
        }

        if zoneDrawTool && !isSchematicView {
            addZoneCorner(point)
            return
        }

        if shapeDrawTool != nil && !isSchematicView {
            addShapePoint(point)
            return
        }

        if let placeTool = schPlaceTool, isSchematicView {
            handleSchematicPlaceTap(at: point, tolerance: tolerance, tool: placeTool)
            return
        }

        if schWireTool && isSchematicView {
            return
        }

        // tapping the same spot again walks through the items stacked there
        if var sel = selection, let tp = sel.tapPoint, simd_distance(tp, point) <= tolerance,
           sel.candidates.count > 1 {
            sel.candidateIndex = (sel.candidateIndex + 1) % sel.candidates.count
            sel.item = sel.candidates[sel.candidateIndex]
            sel.info = board.describe(sel.item)
            sel.netInfo = sel.item.net > 0 ? board.describeNet(sel.item.net) : nil
            selection = sel
            return
        }

        var hits = board.pick(at: point, tolerance: tolerance, visible: visibilityBytes(),
                              hiddenKinds: hiddenKindMask(), flipped: flipped)

        if editMode {
            hits = isSchematicView ? schematicEditCandidates(hits) : editCandidates(hits)
        }

        guard let first = hits.first else {
            selection = nil
            return
        }

        select(first, candidates: hits, tapPoint: point)
    }

    /// In edit mode a pad or footprint text stands for its footprint: that is what can be
    /// moved, rotated or deleted.
    private func editCandidates(_ hits: [PickedItem]) -> [PickedItem] {
        var out: [PickedItem] = []

        for h in hits {
            let item = h.footprint >= 0 && h.itemType != .footprint ? PickedItem.footprint(h.footprint) : h

            if !out.contains(where: { $0.type == item.type && $0.index == item.index }) {
                out.append(item)
            }
        }

        return out
    }

    private func promoteSelectionForEditing() {
        guard editMode, !isSchematicView, let board, let sel = selection, sel.item.itemType != .footprint,
              sel.item.footprint >= 0 else { return }

        let item = PickedItem.footprint(sel.item.footprint)
        selection = Selection(item: item, info: board.describe(item), netInfo: nil,
                              candidates: editCandidates(sel.candidates), candidateIndex: 0,
                              tapPoint: sel.tapPoint)
        highlightWholeNet = false
    }

    private func select(_ item: PickedItem, candidates: [PickedItem], tapPoint: SIMD2<Double>?) {
        guard let board else { return }

        clearSchematicTools()
        selection = Selection(item: item,
                              info: board.describe(item),
                              netInfo: item.net > 0 && item.itemType != .nothing ? board.describeNet(item.net) : nil,
                              candidates: candidates,
                              candidateIndex: 0,
                              tapPoint: tapPoint)
    }

    func nextCandidate() {
        guard let board, var sel = selection, sel.candidates.count > 1 else { return }

        sel.candidateIndex = (sel.candidateIndex + 1) % sel.candidates.count
        sel.item = sel.candidates[sel.candidateIndex]
        sel.info = board.describe(sel.item)
        sel.netInfo = sel.item.net > 0 ? board.describeNet(sel.item.net) : nil
        selection = sel
    }

    func clearSelection() {
        selection = nil
        multiSelection = []
        highlightWholeNet = false
    }

    func selectFootprint(_ index: Int) {
        let item = board?.isSchematic == true ? PickedItem.symbol(Int32(index)) : PickedItem.footprint(Int32(index))
        select(item, candidates: [item], tapPoint: nil)
        highlightWholeNet = false
        focusOnSelection()
    }

    func selectNet(_ net: Int) {
        let item = PickedItem.net(Int32(net))
        select(item, candidates: [item], tapPoint: nil)
        highlightWholeNet = true
        focusOnSelection()
    }

    func focusOnSelection() {
        guard let board, let sel = selection else { return }

        let wholeNet = sel.item.itemType == .nothing || (highlightWholeNet && sel.item.net > 0)

        if let b = board.bounds(of: sel.item, wholeNet: wholeNet) {
            focus(on: b, minSize: wholeNet ? 5 : 3, reserveRight: true)
        }
    }

    private func focus(on bounds: BoardBounds, minSize: Double, reserveRight: Bool = false) {
        var b = bounds
        let grow = max(0, minSize - b.width) / 2
        let growY = max(0, minSize - b.height) / 2
        b.minX -= grow
        b.maxX += grow
        b.minY -= growY
        b.maxY += growY
        focusCounter += 1
        focusRequest = FocusRequest(bounds: b, id: focusCounter, reserveRight: reserveRight)
        view3D = false
    }

    // MARK: - Measuring

    private func measureTap(at point: SIMD2<Double>, tolerance: Double) {
        guard let board else { return }

        let snapped = board.snap(point, tolerance: tolerance, visible: visibilityBytes())
        let p = snapped ?? point

        if measureA == nil || measureB != nil {
            measureA = p
            measureSnapA = snapped != nil
            measureB = nil
            measureSnapB = false
        } else {
            measureB = p
            measureSnapB = snapped != nil
        }
    }

    func clearMeasurement() {
        measureA = nil
        measureB = nil
    }

    var measurementSummary: String? {
        guard let a = measureA, let b = measureB else { return nil }

        let d = b - a
        let dist = simd_length(d)
        // KiCad angle sense: counter-clockwise on screen (Y axis points down)
        var angle = atan2(-d.y, d.x) * 180 / .pi

        if angle < 0 {
            angle += 360
        }

        return String(format: "%.3f mm   ΔX %.3f   ΔY %.3f   %.1f°", dist, d.x, d.y, angle)
    }

    // MARK: - Editing

    /// What to select once the edited board has been rebuilt.
    private enum Reselect {
        case none
        /// Same item index (edits that keep the item order: move, rotate, fields, sizes).
        case item(PickedItem)
        /// A footprint found again by its reference (undo/redo may shift indices).
        case footprint(reference: String, index: Int)
        /// Several items at once (one stays the selection, more the group).
        case items([PickedItem])
    }

    func showErrorToast(_ text: String) {
        showToast(text, isError: true)
    }

    func showToast(_ text: String, isError: Bool = false, offersUndo: Bool = false) {
        toastCounter += 1
        let id = toastCounter
        toast = Toast(id: id, text: text, isError: isError, offersUndo: offersUndo)

        Task { [weak self] in
            try? await Task.sleep(nanoseconds: isError ? 5_000_000_000 : 3_000_000_000)

            if self?.toast?.id == id {
                self?.toast = nil
            }
        }
    }

    func dismissToast() {
        toast = nil
    }

    /// Runs one edit against the current board, then rebuilds it in the background.
    @discardableResult
    private func perform(_ reselect: Reselect, isZoneFill: Bool = false, keepsZones: Bool = false,
                         _ op: (LoadedBoard, BoardDocument) throws -> Void) -> Bool {
        guard let board, let document, !isRebuilding, !zoneFillRunning else { return false }

        do {
            try op(board, document)
        } catch {
            showToast(error.localizedDescription, isError: true)
            return false
        }

        lastEditDepthBeforeRebuild = boardEditDepth
        lastZonesCleanDepthsBeforeRebuild = zonesCleanDepths
        let zonesStayClean = keepsZones && zonesCleanDepths.contains(boardEditDepth)
        boardEditDepth += 1
        zonesCleanDepths = zonesCleanDepths.filter { $0 < boardEditDepth }

        if isZoneFill || zonesStayClean {
            zonesCleanDepths.insert(boardEditDepth)
        }

        rebuild(reselect)
        return true
    }

    private func rebuild(_ reselect: Reselect, retryAfterFailure: Bool = true) {
        guard let board, document != nil || schDocument != nil else { return }

        let document = self.document
        let schDocument = board.isSchematic ? self.schDocument : nil
        docState = schDocument.map { DocumentState($0) } ?? document.map { DocumentState($0) } ?? DocumentState()

        if schDocument == nil {
            zonesStale = !zonesCleanDepths.contains(boardEditDepth)
        }

        isRebuilding = true
        rebuildGeneration += 1

        let generation = rebuildGeneration
        let name = board.name
        let size = board.fileSize
        let sheet = board.sheetIndex

        Task.detached(priority: .userInitiated) {
            let outcome: Result<LoadedBoard, Error>

            do {
                if let schDocument {
                    outcome = .success(try LoadedBoard.load(schematic: schDocument, sheet: sheet, name: name))
                } else if let document {
                    outcome = .success(try LoadedBoard.load(document: document, name: name, fileSize: size))
                } else {
                    throw NetloomError.message(String(localized: "The board could not be built."))
                }
            } catch {
                outcome = .failure(error)
            }

            await self.finishRebuild(outcome, generation: generation, reselect: reselect,
                                     retryAfterFailure: retryAfterFailure)
        }
    }

    private func finishRebuild(_ outcome: Result<LoadedBoard, Error>, generation: Int, reselect: Reselect,
                               retryAfterFailure: Bool) {
        guard generation == rebuildGeneration else { return }

        isRebuilding = false
        dragPreview = nil
        pendingSchWire = nil
        tune = nil

        switch outcome {
        case .success(let loaded):
            let slotCount = loaded.slots.count
            board = loaded
            visibleSlots = visibleSlots.filter { $0 < slotCount }
            restoreSelection(reselect, on: loaded)

            if case .items(let list) = reselect {
                restoreGroup(list, on: loaded)
            } else {
                restoreGroup([], on: loaded)
            }

            if focusAfterRebuild {
                focusAfterRebuild = false
                focusOnSelection()
            }

            let shouldFillZones = fillZonesAfterRebuild && !loaded.isSchematic
            fillZonesAfterRebuild = false

            if updatePcbAfterRebuild {
                updatePcbAfterRebuild = false
                pcbUpdateRunning = false
                planPcbUpdate()
            } else if shouldFillZones {
                fillZones()
            } else if showFab && !loaded.isSchematic {
                makeFabrication()
            }

            if loaded.isSchematic {
                schematicRevision += 1

                if openErcAfterRebuild {
                    openErcAfterRebuild = false
                    runERC()
                    showERC = true
                }
            }

            if !pendingSchematicEdits.isEmpty {
                let next = pendingSchematicEdits.removeFirst()
                performSchematic(reselect, next)
            } else if let point = demoTapAfterEdits {
                demoTapAfterEdits = nil
                handleTap(at: point, tolerance: 0.5)
                focusOnSelection()
            }

        case .failure(let error):
            // keep the old board on screen and take the edit back
            showToast(String(localized: "The board could not be updated: \(error.localizedDescription)"), isError: true)

            pendingSchematicEdits = []
            openErcAfterRebuild = false
            fillZonesAfterRebuild = false

            if updatePcbAfterRebuild {
                updatePcbAfterRebuild = false
                pcbUpdateRunning = false
                showPcbUpdate = false
            }

            let undone = retryAfterFailure
                && (board?.isSchematic == true ? (schDocument?.undo() ?? false) : (document?.undo() ?? false))

            if undone {
                if board?.isSchematic != true {
                    boardEditDepth = lastEditDepthBeforeRebuild
                    zonesCleanDepths = lastZonesCleanDepthsBeforeRebuild
                }
                rebuild(.none, retryAfterFailure: false)
            }
        }
    }

    private func restoreSelection(_ reselect: Reselect, on loaded: LoadedBoard) {
        var item: PickedItem?

        switch reselect {
        case .none:
            break

        case .item(let it):
            item = it

        case .items(let list):
            item = list.count == 1 ? list[0] : nil

        case .footprint(let reference, let index):
            let matches = loaded.footprints.filter { $0.reference == reference }

            if matches.count == 1 {
                item = .footprint(Int32(matches[0].id))
            } else if index < loaded.footprints.count {
                item = .footprint(Int32(index))
            }
        }

        guard let item else {
            selection = nil
            return
        }

        let info = loaded.describe(item)

        guard !info.title.isEmpty || !info.rows.isEmpty else {
            selection = nil
            return
        }

        selection = Selection(item: item, info: info,
                              netInfo: item.net > 0 && item.itemType != .nothing ? loaded.describeNet(item.net) : nil,
                              candidates: [item], candidateIndex: 0, tapPoint: nil)
    }

    private var currentReselect: Reselect {
        guard let sel = selection else { return .none }
        return .item(sel.item)
    }

    func rotateSelection(by degrees: Double) {
        if isGroup && !isSchematicView {
            rotateGroup(by: degrees)
            return
        }

        if isSchematicView {
            rotateSchematicSelection()
            return
        }

        guard let fp = editFootprint else { return }

        perform(.item(.footprint(Int32(fp)))) { board, doc in
            try board.rotateFootprint(fp, degrees: degrees, in: doc)
        }
    }

    /// What "Delete" would remove, as shown on the button / confirmation.
    var deleteTarget: (item: PickedItem, title: String)? {
        guard let board, let sel = selection else { return nil }

        if let fp = editFootprint {
            let ref = fp < board.footprints.count ? board.footprints[fp].reference : ""
            return (.footprint(Int32(fp)), ref.isEmpty ? String(localized: "Footprint") : ref)
        }

        switch sel.item.itemType {
        case .track, .arc: return (sel.item, String(localized: "Track"))
        case .via: return (sel.item, String(localized: "Via"))
        case .zone: return (sel.item, String(localized: "Zone"))
        case .shape: return (sel.item, String(localized: "Graphic"))
        case .text: return (sel.item, String(localized: "Text"))
        default: return nil
        }
    }

    func deleteSelection() {
        if isGroup {
            deleteGroup()
            return
        }

        if isSchematicView {
            deleteSchematicSelection()
            return
        }

        guard let target = deleteTarget else { return }

        if perform(.none, { board, doc in try board.delete(target.item, in: doc) }) {
            selection = nil
            showToast(String(localized: "\(target.title) deleted"), offersUndo: true)
        }
    }

    func setFields(reference: String, value: String, footprint: String? = nil) {
        if isSchematicView {
            setSchematicFields(reference: reference, value: value, footprint: footprint)
            return
        }

        guard let fp = editFootprint, let board, fp < board.footprints.count else { return }

        let entry = board.footprints[fp]
        let newRef = reference != entry.reference ? reference : nil
        let newValue = value != entry.value ? value : nil

        guard newRef != nil || newValue != nil else { return }

        perform(.item(.footprint(Int32(fp)))) { board, doc in
            try board.setReferenceAndValue(fp, reference: newRef, value: newValue, in: doc)
        }
    }

    func setTrackWidth(_ width: Double) {
        guard let sel = selection, sel.item.itemType == .track || sel.item.itemType == .arc else { return }

        perform(currentReselect) { board, doc in
            try board.setTrackWidth(sel.item, width: width, in: doc)
        }
    }

    // MARK: Length tuning (TuneViews.swift)

    /// Also changes what gets longer; what is shown stays when that is not possible.
    func startTune(_ mode: TuneMode = .single) {
        guard canTune, let board, let item = selection?.item else { return }

        func name(_ net: Int) -> String { board.nets.first(where: { $0.id == net })?.name ?? "" }

        do {
            let handle = try board.makeTuner(for: item, mode: mode, project: projectRules, designRules: designRulesText)
            let options = LoadedBoard.tuneDefaults(handle)
            let plan = LoadedBoard.tunePlan(handle, options)
            tune = TuneSession(handle: handle, item: item, netName: name(plan.net), partnerName: name(plan.partner),
                               options: options, plan: plan)
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    /// Moves the board when the bar with the numbers covers the meanders.
    func revealTune(besideBar bar: CGRect) {
        guard bar.height > 0, let bounds = activeTune?.plan.overlay?.meanderBounds else { return }

        focusCounter += 1
        focusRequest = FocusRequest(bounds: bounds, id: focusCounter, reserveRight: false, besideBar: bar)
    }

    func updateTune(_ change: (inout TuneOptions) -> Void) {
        guard var t = activeTune else { return }

        change(&t.options)

        guard t.options != tune?.options else { return }

        t.plan = LoadedBoard.tunePlan(t.handle, t.options)
        tune = t
    }

    func applyTune() {
        guard let t = activeTune, t.plan.ok else { return }

        commitTune(t)
    }

    /// The plain line again in place of the pattern.
    func removeTune() {
        guard var t = activeTune else { return }

        t.plan = LoadedBoard.tunePlan(t.handle, nil)
        commitTune(t)
    }

    private func commitTune(_ session: TuneSession) {
        var t = session
        t.committed = true

        if perform(.none, { board, doc in try board.applyTune(t.handle, in: doc) }) {
            tune = t
            let length = String(format: "%.3f mm", t.plan.shownNew)
            showToast(String(localized: "New length: \(length)"), offersUndo: true)
        }
    }

    func endTune() {
        tune = nil
    }

    func netLength(_ net: Int) -> Double? {
        guard let board, net > 0 else { return nil }
        let length = board.netLength(net)
        return length > 0 ? length : nil
    }

    func setVia(size: Double, drill: Double) {
        guard let sel = selection, sel.item.itemType == .via else { return }

        perform(currentReselect) { board, doc in
            try board.setVia(Int(sel.item.index), size: size, drill: drill, in: doc)
        }
    }

    private var undoReselect: Reselect {
        guard !isSchematicView, let board, let fp = editFootprint, fp < board.footprints.count else { return .none }
        return .footprint(reference: board.footprints[fp].reference, index: fp)
    }

    func undo() {
        guard canEdit else { return }

        let label = docState.undoLabel
        let reselect = undoReselect

        guard schDocument?.undo() ?? document?.undo() ?? false else { return }

        if schDocument == nil {
            lastEditDepthBeforeRebuild = boardEditDepth
            lastZonesCleanDepthsBeforeRebuild = zonesCleanDepths
            boardEditDepth = max(0, boardEditDepth - 1)
        }

        rebuild(reselect)

        if !label.isEmpty {
            showToast(String(localized: "Undone: \(label)"))
        }
    }

    func redo() {
        guard canEdit else { return }

        let label = docState.redoLabel
        let reselect = undoReselect

        guard schDocument?.redo() ?? document?.redo() ?? false else { return }

        if schDocument == nil {
            lastEditDepthBeforeRebuild = boardEditDepth
            lastZonesCleanDepthsBeforeRebuild = zonesCleanDepths
            boardEditDepth += 1
        }

        rebuild(reselect)

        if !label.isEmpty {
            showToast(String(localized: "Redone: \(label)"))
        }
    }

    // MARK: - Dragging footprints

    func dragCanBegin(at point: SIMD2<Double>, tolerance: Double) -> Bool {
        if let group = groupDragCanBegin(at: point, tolerance: tolerance) {
            return group
        }

        if isSchematicView {
            return schematicDragCanBegin(at: point, tolerance: tolerance)
        }

        guard editMode, !drawTool, !zoneDrawTool, shapeDrawTool == nil, canEdit, let board, let fp = editFootprint else { return false }

        let hits = board.pick(at: point, tolerance: tolerance, visible: visibilityBytes(),
                              hiddenKinds: hiddenKindMask(), flipped: flipped)

        return hits.contains { Int($0.footprint) == fp || ($0.itemType == .footprint && Int($0.index) == fp) }
    }

    /// Offset that puts the footprint anchor on the grid.
    func dragSnapped(_ raw: SIMD2<Double>) -> SIMD2<Double> {
        if let group = groupDragSnapped(raw) {
            return group
        }

        if isSchematicView {
            return (raw / 1.27).rounded(.toNearestOrAwayFromZero) * 1.27 // KiCad's 50 mil schematic grid
        }

        guard gridStep > 0, let board, let fp = editFootprint, let pose = board.footprintPose(fp) else {
            return raw
        }

        let target = pose.position + raw
        let snapped = (target / gridStep).rounded(.toNearestOrAwayFromZero) * gridStep
        return snapped - pose.position
    }

    func dragEnded(_ raw: SIMD2<Double>) {
        if groupDragEnded(raw) {
            return
        }

        if isSchematicView {
            schematicDragEnded(raw)
            return
        }

        guard let fp = editFootprint else { return }

        let delta = dragSnapped(raw)

        guard simd_length(delta) > 1e-6 else { return }

        if perform(.item(.footprint(Int32(fp))), { board, doc in try board.moveFootprint(fp, by: delta, in: doc) }) {
            dragPreview = delta // keeps the footprint where it was dropped until the rebuild is done
        }
    }

    // MARK: - Drawing tracks with the pencil

    /// Copper layer slots of the current board, front first.
    var copperSlots: [LayerSlot] { board?.copperSlots ?? [] }

    var routeToolConfig: RouteToolConfig? {
        guard drawTool, let board, routeSettings.slot >= 0, routeSettings.slot < board.slots.count else { return nil }

        return RouteToolConfig(settings: routeSettings, color: board.slots[routeSettings.slot].color,
                               allowFinger: fingerDrawing)
    }

    /// Sizes for drawing a pair: those the project lists (Board setup), else common ones.
    var pairSizes: [PairSize] {
        if let known = pairSizesRead, known.project == projectRules {
            return known.sizes
        }

        var sizes: [PairSize] = []

        if let projectRules, let root = try? JSONSerialization.jsonObject(with: projectRules) as? [String: Any],
           let settings = (root["board"] as? [String: Any])?["design_settings"] as? [String: Any],
           let list = settings["diff_pair_dimensions"] as? [[String: Any]] {
            for entry in list {
                if let width = entry["diff_pair_width"] as? Double, let gap = entry["diff_pair_gap"] as? Double,
                   width > 0, gap > 0, !sizes.contains(PairSize(width: width, gap: gap)) {
                    sizes.append(PairSize(width: width, gap: gap))
                }
            }
        }

        if sizes.isEmpty {
            sizes = [(0.1, 0.1), (0.1, 0.15), (0.15, 0.15), (0.15, 0.2), (0.2, 0.15), (0.2, 0.2), (0.25, 0.25), (0.3, 0.3)]
                .map { PairSize(width: $0.0, gap: $0.1) }
        }

        pairSizesRead = (projectRules, sizes)
        return sizes
    }

    /// Draw on the side being looked at, unless a copper layer is already chosen.
    private func chooseRouteLayer() {
        let copper = copperSlots

        guard !copper.isEmpty else { return }

        if !copper.contains(where: { $0.id == routeSettings.slot }) {
            routeSettings.slot = (flipped ? copper.last : copper.first)?.id ?? -1
        }
    }

    func buildRoute(_ points: [SIMD2<Double>], tolerance: Double, snapRadius: Double) -> RoutePreview? {
        guard drawTool, let board, !isRebuilding, routeSettings.slot >= 0 else { return nil }

        let preview = board.buildRoute(points: points, settings: routeSettings, tolerance: tolerance,
                                       snapRadius: snapRadius, project: projectRules,
                                       designRules: designRulesText)
        updateRouteHint(preview)
        return preview
    }

    private func updateRouteHint(_ p: RoutePreview?) {
        var text: String?
        var problem = false

        if let p {
            if !p.message.isEmpty {
                text = p.message
                problem = p.blocked
            } else if p.tooClose {
                text = String(localized: "Too close to other copper")
                problem = true
            } else if p.ok {
                func named(_ id: Int, _ mm: Double) -> String {
                    let net = id > 0 ? board?.nets.first(where: { $0.id == id })?.name : nil
                    let length = String(format: "%.2f mm", mm)
                    return net.map { String(localized: "\($0) · \(length)") } ?? length
                }

                text = named(p.net, p.length)

                if p.partner > 0, let t = text {
                    let difference = String(format: "%.2f mm", abs(p.length - p.partnerLength))
                    text = t + " · " + named(p.partner, p.partnerLength) + " · "
                        + String(localized: "Difference: \(difference)")
                }

                if p.shovedLines > 0, let t = text {
                    text = t + " · " + String(localized: "Pushed aside: \(Int(p.shovedLines))")
                }
            }
        }

        if text != routeHint || problem != routeHintIsProblem {
            routeHint = text
            routeHintIsProblem = problem
        }
    }

    func finishRoute(_ route: RoutePreview?) {
        guard let route else {
            routeHint = nil
            return
        }

        guard route.canCommit else {
            if !route.message.isEmpty {
                showToast(route.message, isError: route.blocked)
            }

            return
        }

        let note = route.message

        if perform(.none, { board, doc in try board.commitRoute(route, in: doc) }), !note.isEmpty {
            showToast(note)
        }
    }

    /// The first Apple Pencil touch switches finger drawing off: fingers move the board.
    func pencilSeen() {
        guard !UserDefaults.standard.bool(forKey: "NetloomPencilSeen") else { return }

        UserDefaults.standard.set(true, forKey: "NetloomPencilSeen")

        if fingerDrawing {
            fingerDrawing = false
            showToast(String(localized: "Apple Pencil draws; fingers move the board"))
        }
    }

    // MARK: - Design rule check

    var drcStale: Bool {
        guard drcReport != nil, let board else { return false }
        return drcBoard != ObjectIdentifier(board)
    }

    var drcMarkers: [DRCMarker] {
        guard let report = drcReport, !drcStale else { return [] }
        return report.entries.map { DRCMarker(position: $0.position, isError: $0.isError) }
    }

    var drcFocusPosition: SIMD2<Double>? {
        guard let id = drcFocusID, let report = drcReport, !drcStale, id < report.entries.count else { return nil }
        return report.entries[id].position
    }

    func runDRC() {
        guard let board, !drcRunning else { return }

        drcRunning = true
        drcFocusID = nil
        let rules = projectRules
        let designRules = designRulesText

        Task.detached(priority: .userInitiated) {
            let report = board.runDRC(project: rules, designRules: designRules)
            await self.finishDRC(report, board: board)
        }
    }

    private func finishDRC(_ report: DRCReport, board checked: LoadedBoard) {
        drcRunning = false
        drcReport = report
        drcBoard = ObjectIdentifier(checked)
    }

    func focusDRC(_ entry: DRCEntry) {
        drcFocusID = entry.id

        let r = 2.0
        focus(on: BoardBounds(minX: entry.position.x - r, minY: entry.position.y - r,
                              maxX: entry.position.x + r, maxY: entry.position.y + r), minSize: 4)

        if let board, let item = entry.itemA {
            let info = board.describe(item)

            if !info.title.isEmpty || !info.rows.isEmpty {
                selection = Selection(item: item, info: info,
                                      netInfo: item.net > 0 ? board.describeNet(item.net) : nil,
                                      candidates: [entry.itemA, entry.itemB].compactMap { $0 }, candidateIndex: 0,
                                      tapPoint: nil)
            }
        }
    }

    func clearDRC() {
        drcReport = nil
        drcFocusID = nil
    }

    // MARK: - Electrical rules check

    var ercStale: Bool {
        guard ercReport != nil, board?.isSchematic == true else { return false }
        return ercRevision != schematicRevision
    }

    var hasErcMarkers: Bool {
        guard let report = ercReport, board?.isSchematic == true, !ercStale else { return false }
        return report.entries.contains { !$0.isExcluded }
    }

    var ercMarkers: [DRCMarker] {
        guard let board, board.isSchematic, let report = ercReport, !ercStale else { return [] }
        return report.entries.compactMap { entry in
            guard entry.sheet == board.sheetIndex, !entry.isExcluded,
                  !entry.items.isEmpty || entry.position.x != 0 || entry.position.y != 0 else {
                return nil
            }
            return DRCMarker(position: entry.position, isError: entry.isError)
        }
    }

    var ercFocusPosition: SIMD2<Double>? {
        guard let board, board.isSchematic, let id = ercFocusID, let report = ercReport, !ercStale,
              id >= 0, id < report.entries.count else {
            return nil
        }
        let entry = report.entries[id]
        guard entry.sheet == board.sheetIndex,
              !entry.items.isEmpty || entry.position.x != 0 || entry.position.y != 0 else {
            return nil
        }
        return entry.position
    }

    func runERC() {
        guard let board, board.isSchematic, !ercRunning else { return }

        ercRunGeneration += 1
        let generation = ercRunGeneration
        let checkedRevision = schematicRevision
        ercRunning = true
        ercFocusID = nil
        let rules = projectRules
        let usedProject = rules.map { !$0.isEmpty } ?? false

        Task.detached(priority: .userInitiated) {
            let report = board.runERC(project: rules)
            await self.finishERC(report, revision: checkedRevision, usedProjectRules: usedProject,
                                 generation: generation)
        }
    }

    private func finishERC(_ report: ERCReport, revision: Int, usedProjectRules: Bool, generation: Int) {
        guard generation == ercRunGeneration else { return }

        ercRunning = false
        ercReport = report
        ercRevision = revision
        ercUsedProjectRules = usedProjectRules
    }

    func focusERC(_ entry: ERCEntry) {
        guard let board, board.isSchematic else { return }

        if entry.sheet >= 0 && entry.sheet < board.sheets.count && entry.sheet != board.sheetIndex {
            openSheet(entry.sheet, then: .focusERC(entry))
            return
        }

        applyERCFocus(entry)
    }

    private func applyERCFocus(_ entry: ERCEntry) {
        ercFocusID = entry.id

        if !entry.items.isEmpty || entry.position.x != 0 || entry.position.y != 0 {
            let r = 8.0
            focus(on: BoardBounds(minX: entry.position.x - r, minY: entry.position.y - r,
                                  maxX: entry.position.x + r, maxY: entry.position.y + r), minSize: 16)
        }
    }

    func clearERC() {
        ercReport = nil
        ercFocusID = nil
    }

    /// Reads the KiCad project file next to the board, when the system lets us.
    private func loadSiblingRules(for url: URL?) {
        projectRules = nil
        projectRulesName = nil
        projectRulesURL = nil
        designRulesText = nil
        designRulesSourceName = nil
        designRulesURL = nil

        guard let url else { return }

        // the board's own project only: a folder may hold others, and Board setup writes this file
        let pro = url.deletingPathExtension().appendingPathExtension("kicad_pro")
        projectRulesURL = pro

        if let data = try? FileReader.read(url: pro), !data.isEmpty {
            projectRules = data
            projectRulesName = pro.lastPathComponent
        }

        // KiCad keeps custom rules next to the project file; it may not exist yet
        let dru = url.deletingPathExtension().appendingPathExtension("kicad_dru")
        designRulesURL = dru
        designRulesText = try? FileReader.read(url: dru)
        designRulesSourceName = designRulesText == nil ? nil : dru.lastPathComponent
    }

    // MARK: - Stackup editor (YH0)

    /// Whether the open board's stackup can be edited (a board document, not a view-only one).
    var canEditStackup: Bool {
        canEdit && !isViewOnly && board?.kind == .pcb
    }

    /// Applies stackup changes as one undo step; false (with a message) when it could not.
    @discardableResult
    func setStackup(_ changes: [StackupChange], copperFinish: String?) -> Bool {
        perform(.none) { board, doc in
            try board.setStackup(changes, copperFinish: copperFinish, in: doc)
        }
    }

    // MARK: - Net class impedance (YH0)

    /// The targets of the open board's net classes, from the project and its .kicad_dru.
    func netClassImpedance() -> NetClassImpedance? {
        guard let board, board.kind == .pcb else { return nil }
        return board.netClassImpedance(project: projectRules, designRules: designRulesText)
    }

    /// File name of the board's .kicad_dru ("board.kicad_dru"), also when it does not exist yet.
    var designRulesFileName: String {
        designRulesURL?.lastPathComponent
            ?? ((fileURL?.deletingPathExtension().lastPathComponent ?? board?.name ?? "board") + ".kicad_dru")
    }

    /// Whether the .kicad_dru can be written next to the board: only inside a project folder
    /// the app may write to; a board opened on its own gets the file to share instead.
    var canSaveDesignRules: Bool {
        designRulesURL != nil && projectFolderURL != nil
    }

    /// Writes the .kicad_dru next to the board. False (with a message) when it could not.
    @discardableResult
    func saveDesignRules(_ text: Data) -> Bool {
        guard let url = designRulesURL, let folder = projectFolderURL else { return false }

        let scoped = folder.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                folder.stopAccessingSecurityScopedResource()
            }
        }

        do {
            try FileWriter.write(text, to: url)
            try containerWritten()
            designRulesText = text
            designRulesSourceName = url.lastPathComponent
            showToast(String(localized: "Saved: \(url.lastPathComponent)"))

            // the design check applies these rules too
            if drcReport != nil {
                runDRC()
            }

            return true
        } catch {
            showToast(String(localized: "Could not save: \(error.localizedDescription)"), isError: true)
            return false
        }
    }

    // MARK: - Board setup (.kicad_pro design rules and net classes)

    /// Board setup is available for KiCad boards (not schematics, Gerber or Eagle boards).
    var canOpenBoardSetup: Bool {
        board != nil && board?.kind == .pcb && !isViewOnly && project?.isEagle != true
    }

    /// File name of the board's `.kicad_pro`, also when it does not exist yet.
    var projectRulesFileName: String {
        projectRulesURL?.lastPathComponent
            ?? projectRulesName
            ?? ((fileURL?.deletingPathExtension().lastPathComponent ?? board?.name ?? "board") + ".kicad_pro")
    }

    /// Whether `.kicad_pro` can be written next to the board (only inside an open project folder).
    var canSaveProjectRules: Bool {
        projectRulesURL != nil && projectFolderURL != nil && canOpenBoardSetup
    }

    func openBoardSetup(page: BoardSetupPage = .constraints) {
        guard canOpenBoardSetup else { return }
        boardSetupSeedPower = false
        boardSetupPage = page
        showBoardSetup = true
    }

    func projectRulesModel() -> ProjectRulesModel? {
        guard canOpenBoardSetup else { return nil }
        return ProjectRulesModel(json: projectRules, seedPower: boardSetupSeedPower)
    }

    /// Writes the edited `.kicad_pro` next to the board after verifying it did not change on disk.
    @discardableResult
    func saveProjectRules(_ text: Data, initial: Data?) -> Bool {
        guard let url = projectRulesURL, let folder = projectFolderURL else { return false }

        let scoped = folder.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                folder.stopAccessingSecurityScopedResource()
            }
        }

        let exists = FileManager.default.fileExists(atPath: url.path)
        if exists {
            guard let onDisk = try? FileReader.read(url: url) else {
                showToast(String(localized: "The project file was changed outside Netloom. Open the board again to edit it."),
                          isError: true)
                return false
            }
            let matches = initial == nil ? onDisk.isEmpty : (onDisk == initial)
            if !matches {
                showToast(String(localized: "The project file was changed outside Netloom. Open the board again to edit it."),
                          isError: true)
                return false
            }
        } else if initial != nil {
            showToast(String(localized: "The project file was changed outside Netloom. Open the board again to edit it."),
                      isError: true)
            return false
        }

        do {
            try FileWriter.write(text, to: url)
            try containerWritten()
            projectRules = text
            projectRulesName = url.lastPathComponent

            // the copy the schematic's checks use
            if let name = project?.projectFile?.name, folder.appendingPathComponent(name).path == url.path {
                project?.projectFile = (name: name, data: text)
            }

            showToast(String(localized: "Saved: \(url.lastPathComponent)"))

            if drcReport != nil {
                runDRC()
            }

            return true
        } catch {
            showToast(String(localized: "Could not save: \(error.localizedDescription)"), isError: true)
            return false
        }
    }

    func importRules(_ result: Result<[URL], Error>) {
        guard case .success(let urls) = result, let url = urls.first else { return }

        do {
            let data = try FileReader.read(url: url)

            // a .kicad_dru holds custom rules, anything else is read as the project file
            if url.pathExtension.lowercased() == "kicad_dru" {
                designRulesText = data
                designRulesSourceName = url.lastPathComponent
            } else {
                projectRules = data
                projectRulesName = url.lastPathComponent
            }

            runDRC()
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    // MARK: - Fabrication outputs

    var fabStale: Bool {
        guard fabPackage != nil, let board else { return false }
        return fabBoard != ObjectIdentifier(board)
    }

    func makeFabrication() {
        guard let board, !fabRunning else { return }

        fabRunning = true
        let name = documentName
        let aux = fabUseAuxOrigin
        let preset = fabPreset

        Task.detached(priority: .userInitiated) {
            let package = board.makeFabrication(baseName: name, useAuxOrigin: aux, preset: preset)
            await self.finishFabrication(package, board: board)
        }
    }

    /// The board has copper zones and was edited since the last fill, so the copper in the
    /// Gerbers may no longer match the tracks and parts.
    var fabZonesMayBeStale: Bool {
        guard let board, board.stats.zones > 0 else { return false }
        return zonesStale
    }

    // MARK: - Copper zones (fill, draw polygon, properties)

    /// Board zone index when the selected item is an editable board-level copper zone.
    var selectedEditableZone: Int? {
        guard let board, !isViewOnly, document != nil, let item = selection?.item else { return nil }
        guard item.itemType == .zone, item.footprint < 0 else { return nil }
        let index = Int(item.index)
        return board.zoneSettings(index) != nil ? index : nil
    }

    /// Polygon corners shown on the canvas while drawing a shape, a zone, or configuring a zone.
    var zonePreviewPoints: [SIMD2<Double>] {
        if shapeDrawTool != nil {
            return shapeDrawPoints
        }
        if zoneDrawTool {
            return zoneOutlinePoints
        }
        if activeSheet == .zoneProperties, case .add(let outline, _) = zoneSheetMode {
            return outline
        }
        return []
    }

    /// Colour of the active drawing layer (shape layer when drawing shapes, else active copper).
    var zonePreviewColor: SIMD4<Float> {
        if shapeDrawTool != nil, let board,
           let slot = board.boardLayerSlots.first(where: { $0.boardLayer == shapeDrawLayer }) {
            return slot.color
        }
        let copper = copperSlots
        if let active = copper.first(where: { $0.id == routeSettings.slot }) ?? (flipped ? copper.last : copper.first) {
            return active.color
        }
        return SIMD4<Float>(0.78, 0.2, 0.2, 1)
    }

    /// Fills all copper zones on a background task with live progress and cancellation.
    func fillZones() {
        guard let board, let document, !isViewOnly, !isRebuilding, !isLoading, !zoneFillRunning else { return }

        guard let fill = ZoneFillHandle() else {
            showToast(String(localized: "The zones could not be filled."), isError: true)
            return
        }

        zoneFillGeneration += 1
        let runGen = zoneFillGeneration
        zoneFillCancelled = false
        activeZoneFill = fill
        zoneFillRunning = true
        zoneFillProgress = 0
        zoneDrawTool = false
        cancelShapeDraw()

        let rules = projectRules
        let designRules = designRulesText

        zoneFillProgressTask?.cancel()
        zoneFillProgressTask = Task { [weak self] in
            while !Task.isCancelled {
                try? await Task.sleep(nanoseconds: 100_000_000)
                guard !Task.isCancelled, let self, self.zoneFillGeneration == runGen else { break }
                self.zoneFillProgress = min(max(fill.progress, 0), 1)
            }
        }

        Task.detached(priority: .userInitiated) {
            let ok = board.runZoneFill(fill, project: rules, designRules: designRules)
            await self.finishZoneFill(fill, ok: ok, board: board, document: document, generation: runGen)
        }
    }

    private func finishZoneFill(_ fill: ZoneFillHandle, ok: Bool, board filledBoard: LoadedBoard,
                                document filledDoc: BoardDocument, generation: Int) {
        guard generation == zoneFillGeneration else { return }

        zoneFillProgressTask?.cancel()
        zoneFillProgressTask = nil
        let wasCancelled = zoneFillCancelled

        if activeZoneFill === fill {
            activeZoneFill = nil
        }

        zoneFillRunning = false
        zoneFillProgress = 0

        guard !wasCancelled else { return }
        guard board === filledBoard, document === filledDoc else { return }

        guard ok else {
            let note = fill.note
            showToast(note.isEmpty ? String(localized: "The zones could not be filled.") : note, isError: true)
            return
        }

        let filledCount = fill.zones
        let reselect: Reselect = selection.map { .item($0.item) } ?? .none

        if perform(reselect, isZoneFill: true, { b, d in try b.applyZoneFills(fill, in: d) }) {
            showToast(String(localized: "Filled \(Int(filledCount)) zones"), offersUndo: true)
        }
    }

    /// Cancels an in-flight zone fill requested by the user.
    func cancelZoneFill() {
        guard let fill = activeZoneFill else { return }
        zoneFillCancelled = true
        fill.cancel()
    }

    private func abortZoneFill() {
        zoneFillGeneration += 1
        zoneFillCancelled = true
        zoneFillProgressTask?.cancel()
        zoneFillProgressTask = nil
        activeZoneFill?.cancel()
        activeZoneFill = nil
        zoneFillRunning = false
        zoneFillProgress = 0
    }

    private func addZoneCorner(_ rawPoint: SIMD2<Double>) {
        let snapped: SIMD2<Double>

        if gridStep > 0 {
            snapped = (rawPoint / gridStep).rounded(.toNearestOrAwayFromZero) * gridStep
        } else {
            snapped = rawPoint
        }

        if let last = zoneOutlinePoints.last, simd_distance(last, snapped) <= 1e-6 {
            return
        }

        zoneOutlinePoints.append(snapped)
    }

    func undoZoneCorner() {
        guard !zoneOutlinePoints.isEmpty else { return }
        zoneOutlinePoints.removeLast()
    }

    func cancelZoneDraw() {
        zoneDrawTool = false
    }

    /// Finishes drawing the zone outline (>= 3 points) and opens the Zone properties sheet with defaults.
    func finishZoneDraw() {
        guard let board, zoneOutlinePoints.count >= 3, !isViewOnly, canEdit else { return }

        let outline = zoneOutlinePoints
        let defaults = defaultZoneSettings(for: board)
        zoneDrawTool = false
        zoneSheetMode = .add(outline: outline, initial: defaults)
        activeSheet = .zoneProperties
    }

    private func defaultZoneSettings(for board: LoadedBoard) -> ZoneSettings {
        let defaultNet = board.nets.first(where: { $0.name == "GND" })?.id
            ?? board.nets.first?.id
            ?? 0
        let copper = board.copperSlots
        let activeSlot = copper.first(where: { $0.id == routeSettings.slot })
            ?? (flipped ? copper.last : copper.first)
        let defaultLayers: [Int]

        if let layer = activeSlot?.boardLayer, layer >= 0 {
            defaultLayers = [layer]
        } else {
            defaultLayers = [0]
        }

        return ZoneSettings(net: defaultNet,
                            layers: defaultLayers,
                            name: "",
                            priority: 0,
                            clearance: 0.5,
                            minThickness: 0.25,
                            padConnection: .thermal,
                            thermalGap: 0.5,
                            thermalWidth: 0.5)
    }

    /// Opens the Zone properties sheet for the currently selected editable copper zone.
    func openZoneProperties() {
        guard let board, let zoneIndex = selectedEditableZone,
              let current = board.zoneSettings(zoneIndex) else { return }

        zoneDrawTool = false
        zoneSheetMode = .edit(zoneIndex: zoneIndex, original: current)
        activeSheet = .zoneProperties
    }

    /// Opens edit mode and the Zone properties sheet for the first editable copper zone (CI screenshot).
    func openFirstEditableZoneProperties() {
        guard let board, !isViewOnly, document != nil else { return }

        let total = Int(board.stats.zones) + Int(board.stats.keepouts)

        for i in 0..<total {
            if let settings = board.zoneSettings(i) {
                editMode = true
                let item = PickedItem(type: ItemType.zone.rawValue, index: Int32(i), net: Int32(settings.net))
                select(item, candidates: [item], tapPoint: nil)
                zoneSheetMode = .edit(zoneIndex: i, original: settings)
                activeSheet = .zoneProperties
                return
            }
        }
    }

    /// Adds a drawn zone to the document, reloads the board, and then fills zones automatically.
    func addZone(outline: [SIMD2<Double>], settings: ZoneSettings) {
        activeSheet = nil
        zoneSheetMode = nil

        guard outline.count >= 3 else { return }

        fillZonesAfterRebuild = true
        let started = perform(.none) { board, doc in
            try board.addZone(points: outline, settings: settings, in: doc)
        }

        if !started {
            fillZonesAfterRebuild = false
        }
    }

    /// Saves changes to an existing zone, reloads the board, and fills zones automatically.
    func setZoneProperties(zoneIndex: Int, original: ZoneSettings, settings: ZoneSettings) {
        activeSheet = nil
        zoneSheetMode = nil

        if settings.sameAs(original) { return }

        fillZonesAfterRebuild = true
        let item = PickedItem(type: ItemType.zone.rawValue, index: Int32(zoneIndex), net: Int32(settings.net))
        let started = perform(.item(item)) { board, doc in
            try board.setZoneSettings(zoneIndex, settings: settings, in: doc)
        }

        if !started {
            fillZonesAfterRebuild = false
        }
    }

    // MARK: - Board texts and graphic shapes

    /// Editable properties of the currently selected text item in edit mode, if any.
    var selectedEditableTextProps: TextProps? {
        guard editMode, !isViewOnly, !isSchematicView, canEdit, !isGroup,
              let board, let document, let item = selection?.item,
              item.itemType == .text else { return nil }
        return board.textProps(of: item, in: document)
    }

    /// Editable properties of the currently selected graphic shape in edit mode, if any.
    var selectedEditableShapeProps: ShapeProps? {
        guard editMode, !isViewOnly, !isSchematicView, canEdit, !isGroup,
              let board, let document, let item = selection?.item,
              item.itemType == .shape else { return nil }
        return board.shapeProps(of: item, in: document)
    }

    private func defaultSilkLayer(for board: LoadedBoard, forText: Bool) -> Int {
        let slots = forText ? board.textLayerSlots : board.boardLayerSlots
        let targetSide = flipped ? -1 : 1
        let chosen = slots.first(where: { $0.kind == .silk && $0.side == targetSide })
            ?? slots.first(where: { $0.kind == .silk })
            ?? slots.first
        return chosen?.boardLayer ?? 0
    }

    /// Opens the Text properties sheet with defaults to add a new board text.
    func openAddText() {
        guard editMode, !isViewOnly, !isSchematicView, canEdit, let board, document != nil else { return }

        let layer = defaultSilkLayer(for: board, forText: true)
        let slot = board.textLayerSlots.first(where: { $0.boardLayer == layer })
        let defaults = TextProps(role: .board,
                                 text: "",
                                 layer: layer,
                                 width: 1.0,
                                 height: 1.0,
                                 thickness: 0.0,
                                 angle: 0.0,
                                 hAlign: 0,
                                 vAlign: 0,
                                 bold: false,
                                 italic: false,
                                 mirrored: (slot?.side ?? 1) < 0,
                                 knockout: false,
                                 visible: true)
        drawTool = false
        zoneDrawTool = false
        cancelShapeDraw()
        if selectTool { setSelectTool(false) }
        zoneSheetMode = nil
        shapeSheetState = nil
        textSheetMode = .add(initial: defaults)
        activeSheet = .textProperties
    }

    /// Opens the Text properties sheet for the currently selected text item.
    func openTextProperties() {
        guard let item = selection?.item, let props = selectedEditableTextProps else { return }

        drawTool = false
        zoneDrawTool = false
        cancelShapeDraw()
        zoneSheetMode = nil
        shapeSheetState = nil
        textSheetMode = .edit(item: item, original: props)
        activeSheet = .textProperties
    }

    /// Adds a board text at `lastTapPoint` (else the middle of the board) and selects it.
    func addText(_ props: TextProps) {
        activeSheet = nil
        textSheetMode = nil

        guard let board else { return }

        let b = board.bounds
        let at = snapGroup(lastTapPoint ?? SIMD2(b.midX, (b.minY + b.maxY) / 2))
        let nextIndex = Int32(board.drawingCount(.text))
        let target = PickedItem(type: ItemType.text.rawValue, index: nextIndex)
        _ = perform(.item(target)) { current, doc in
            try current.addText(at: at, props: props, in: doc)
        }
    }

    /// Saves changes to an existing text item, keeping it selected.
    func setTextProperties(item: PickedItem, original: TextProps, props: TextProps) {
        activeSheet = nil
        textSheetMode = nil

        if props == original { return }

        // a hidden text is no longer on the board, its number belongs to the next one
        _ = perform(props.visible ? .item(item) : .none) { board, doc in
            try board.setText(item, props: props, in: doc)
        }
    }

    /// Opens the Shape properties sheet for the currently selected graphic shape.
    func openShapeProperties() {
        guard let item = selection?.item, let props = selectedEditableShapeProps else { return }

        drawTool = false
        zoneDrawTool = false
        cancelShapeDraw()
        zoneSheetMode = nil
        textSheetMode = nil
        shapeSheetState = ShapeSheetState(item: item, original: props)
        activeSheet = .shapeProperties
    }

    /// Saves changes to an existing graphic shape, keeping it selected.
    func setShapeProperties(item: PickedItem, original: ShapeProps, props: ShapeProps) {
        activeSheet = nil
        shapeSheetState = nil

        if props == original { return }

        _ = perform(.item(item)) { board, doc in
            try board.setShape(item, props: props, in: doc)
        }
    }

    /// Starts (or switches) the interactive graphic shape drawing tool.
    func startShapeDrawTool(_ kind: ShapeKind) {
        guard kind != .curve, !isViewOnly, !isSchematicView, document != nil, canEdit, let board else { return }

        if !editMode {
            editMode = true
        }
        if drawTool {
            drawTool = false
        }
        if zoneDrawTool {
            zoneDrawTool = false
        }
        if selectTool {
            setSelectTool(false)
        }
        if measureMode {
            measureMode = false
        }

        clearSchematicTools()
        view3D = false
        selection = nil
        multiSelection = []
        highlightWholeNet = false
        activeSheet = nil
        zoneSheetMode = nil
        textSheetMode = nil
        shapeSheetState = nil

        if shapeDrawLayer < 0 || !board.boardLayerSlots.contains(where: { $0.boardLayer == shapeDrawLayer }) {
            shapeDrawLayer = defaultSilkLayer(for: board, forText: false)
        }

        shapeDrawTool = kind
        shapeDrawPoints = []
    }

    func toggleShapeDrawFilled() {
        shapeDrawFilled.toggle()
        if !shapeDrawFilled && shapeDrawWidth == 0 {
            shapeDrawWidth = 0.15
        }
    }

    private func addShapePoint(_ rawPoint: SIMD2<Double>) {
        guard let kind = shapeDrawTool else { return }

        let snapped: SIMD2<Double>
        if gridStep > 0 {
            snapped = (rawPoint / gridStep).rounded(.toNearestOrAwayFromZero) * gridStep
        } else {
            snapped = rawPoint
        }

        if let last = shapeDrawPoints.last, simd_distance(last, snapped) <= 1e-6 {
            return
        }

        let next = shapeDrawPoints + [snapped]
        if let auto = kind.autoPointCount, next.count >= auto {
            if commitShape(kind, points: next) {
                shapeDrawPoints = []
            }
        } else {
            shapeDrawPoints = next
        }
    }

    func undoShapePoint() {
        guard !shapeDrawPoints.isEmpty else { return }
        shapeDrawPoints.removeLast()
    }

    func cancelShapeDraw() {
        shapeDrawTool = nil
        shapeDrawPoints = []
    }

    /// Finishes a polygon shape (>= 3 points) and keeps the polygon tool active for the next one.
    func finishShapeDraw() {
        guard let kind = shapeDrawTool, kind == .polygon, shapeDrawPoints.count >= 3 else { return }
        if commitShape(kind, points: shapeDrawPoints) {
            shapeDrawPoints = []
        }
    }

    private func commitShape(_ kind: ShapeKind, points: [SIMD2<Double>]) -> Bool {
        let props = ShapeProps(kind: kind,
                               layer: shapeDrawLayer,
                               width: shapeDrawWidth,
                               filled: kind.isFillable && shapeDrawFilled)
        return perform(.none) { board, doc in
            try board.addShape(points: points, props: props, in: doc)
        }
    }

    private func finishFabrication(_ package: FabPackage, board made: LoadedBoard) {
        fabRunning = false
        fabPackage = package
        fabBoard = ObjectIdentifier(made)
    }

    /// Saves the zip: every file for the generic preset, only the Gerber and drill files for a
    /// board house (its PCB upload; the BOM and placement go to the assembly step on their own).
    func exportFabrication() {
        guard let package = fabPackage else { return }

        let houseZip = fabPreset != .generic && !package.boardZip.isEmpty
        let data = houseZip ? package.boardZip : package.zip

        guard !data.isEmpty else { return }

        fabExportData = data
        fabExportName = documentName + (houseZip ? "-gerbers.zip" : "-fab.zip")
        showFabExporter = true
    }

    /// Saves one BOM or placement file.
    func exportFabFile(_ file: FabFileEntry) {
        guard let data = file.data else { return }

        fabExportData = data
        fabExportName = file.name
        showFabExporter = true
    }

    /// Schematics, boards and imported designs; Gerber files have no layers to choose from.
    var canMakePdf: Bool {
        board != nil && !isFabricationView
    }

    // MARK: - Page settings

    /// KiCad boards and schematics that can be edited.
    var canSetPage: Bool {
        guard let board, !isFabricationView, !isImportedView else { return false }

        return board.isSchematic ? canEditSchematic : document != nil
    }

    /// Files of the schematic, for "every sheet"; 1 for a board.
    var pageSheetCount: Int {
        board?.isSchematic == true ? schDocument?.fileCount ?? 1 : 1
    }

    /// The border and title block of a board's pages come from its project.
    func attachProject() {
        guard let board, board.kind == .pcb else { return }

        let settings = projectRules.map { [(name: projectRulesFileName, data: $0)] } ?? []
        board.setProject(project?.pageFiles ?? settings, name: project?.board?.name ?? fileURL?.lastPathComponent ?? board.name + ".kicad_pcb")
    }

    func openPageSettings() {
        guard canSetPage, let board else { return }

        attachProject()

        if board.isSchematic, schDocument == nil {
            openPageAfterEditing = true
            editMode = true
            return
        }

        editMode = true
        showPageSettings = true
    }

    /// One undo step; false (with a message) when it could not.
    @discardableResult
    func setPage(_ page: PageSettings, everySheet: Bool) -> Bool {
        guard let board else { return false }

        if board.isSchematic {
            return performSchematic(.none) { board, doc in try board.schSetPage(page, everySheet: everySheet, in: doc) }
        }

        return perform(.none, keepsZones: true) { board, doc in try board.setPage(page, in: doc) }
    }

    /// KiCad boards and schematics; not Gerber files or designs of other programs.
    var canMakeProjectFile: Bool {
        board != nil && !isFabricationView && !isImportedView && !isLoading && !isRebuilding
    }

    var canMakeStep: Bool {
        canMakePdf && !isSchematicView
    }

    func fabExportFinished(_ result: Result<SavedFile, Error>) {
        switch result {
        case .success(let saved):
            showToast(String(localized: "Saved \(saved.name)"))
        case .failure(let error):
            if (error as NSError).code != NSUserCancelledError {
                showToast(error.localizedDescription, isError: true)
            }
        }
    }

    // MARK: - Saving

    // MARK: - Schematic editing

    /// A schematic whose files can be edited: a project, a sample or one sheet file.
    var canEditSchematic: Bool {
        isSchematicView && !isImportedView
            && (schDocument != nil || project?.hasSchematic == true || schematicFileURL != nil)
    }

    /// What schematic edits apply to: the selected item, a pin standing for its symbol.
    var schematicEditItem: PickedItem? {
        guard isSchematicView, let item = selection?.item else { return nil }

        switch item.itemType {
        case .schPin:
            return item.footprint >= 0 ? .symbol(item.footprint) : nil
        case .schSymbol, .schWire, .schJunction, .schLabel, .schSheet, .schNote, .schSheetPin:
            return item
        default:
            return nil
        }
    }

    /// Symbols and labels turn and mirror.
    var schematicCanRotate: Bool {
        guard let type = schematicEditItem?.itemType else { return false }

        return type == .schSymbol || type == .schLabel
    }

    private var schematicSaveTarget: (url: URL, isFolder: Bool)? {
        if let projectFolderURL {
            return (projectFolderURL, true)
        }

        // sheets added to a single file need a folder: "Save as" asks for one
        if let schematicFileURL, (schDocument?.fileCount ?? 1) <= 1 {
            return (schematicFileURL, false)
        }

        return nil
    }

    /// Turns the shown schematic into an editable document, staying on the same sheet.
    /// The symbol browser, as soon as the schematic can be edited.
    func addSymbol() {
        editMode = true

        if schDocument != nil {
            showSymbols = true
        } else {
            symbolsWhenEditing = editMode
        }
    }

    private func beginSchematicEditing() {
        guard schDocument == nil, let current = board, current.isSchematic, !isLoading else { return }

        let files = project?.hasSchematic == true ? project?.schematicFiles : nil
        let fileURL = schematicFileURL
        let sheet = current.sheetIndex
        let name = current.name
        isLoading = true
        loadingName = name

        Task.detached(priority: .userInitiated) {
            let outcome: Result<(SchematicDocument, LoadedBoard), Error>

            do {
                var input = files ?? []

                if input.isEmpty, let fileURL {
                    input = [(name: fileURL.lastPathComponent, data: try FileReader.read(url: fileURL))]
                }

                let doc = try SchematicDocument.create(files: input)
                outcome = .success((doc, try LoadedBoard.load(schematic: doc, sheet: sheet, name: name)))
            } catch {
                outcome = .failure(error)
            }

            await self.finishSchematicEditing(outcome)
        }
    }

    private func finishSchematicEditing(_ outcome: Result<(SchematicDocument, LoadedBoard), Error>) {
        isLoading = false

        switch outcome {
        case .success(let (doc, loaded)):
            present(ParkedView(board: loaded, document: nil, fileURL: nil, docState: DocumentState(doc),
                               schDocument: doc), keepLayers: true)
            editMode = true

            if symbolsWhenEditing {
                symbolsWhenEditing = false
                showSymbols = true
            }

            if schematicDemo {
                schematicDemo = false
                runSchematicDemo()
            }

            if let demo = symbolDemo {
                symbolDemo = nil
                runSymbolDemo(demo)
            }

            if openPageAfterEditing {
                openPageAfterEditing = false
                showPageSettings = true
            }

        case .failure(let error):
            openPageAfterEditing = false
            editMode = false
            showToast(error.localizedDescription, isError: true)
        }
    }

    private func runSchematicDemo() {
        guard let board else { return }

        let small = board.footprints.filter { board.footprintPadCount($0.id) == 2 }.first ?? board.footprints.first

        guard let symbol = small else { return }

        let item = PickedItem.symbol(Int32(symbol.id))
        select(item, candidates: [item], tapPoint: nil)
        performSchematic(.item(item)) { board, doc in try board.schMove([item], by: SIMD2(0, 5.08), in: doc) }
    }

    /// CI screenshots: the symbol library, an op-amp placed on it, fields, wire preview or label sheet.
    private func runSymbolDemo(_ demo: String) {
        if demo == "symbols" {
            showSymbols = true
            return
        }

        if demo == "symbolfields" {
            // the fields of the first symbol with a footprint, as the edit bar's text button opens them
            if let board, let symbol = (0..<board.footprints.count).first(where: {
                !board.footprints[$0].reference.hasPrefix("#") && !board.symbolField($0, name: "Footprint").isEmpty
            }) {
                selectFootprint(symbol)
                activeSheet = .fields
            }

            return
        }

        if demo == "schpaste" {
            // a symbol taken with a selection rectangle, copied, and pasted to the right of the sheet
            guard let board else { return }

            setSelectTool(true)

            guard let fp = board.footprints.first(where: { entry in
                      !entry.reference.hasPrefix("#")
                          && (board.bounds(of: .symbol(Int32(entry.id)), wholeNet: false).map { $0.width >= 5 } ?? false)
                  }),
                  let b = board.bounds(of: .symbol(Int32(fp.id)), wholeNet: false) else { return }

            let found = board.pickRect(from: SIMD2(b.minX - 5, b.minY - 5), to: SIMD2(b.maxX + 5, b.maxY + 5),
                                       inside: true, visible: visibilityBytes(), hiddenKinds: hiddenKindMask(),
                                       flipped: flipped)
            setGroup(found)

            guard copyGroup() else { return }

            let sheet = board.bounds
            lastTapPoint = SIMD2(sheet.maxX + 30, (sheet.minY + sheet.maxY) / 2)
            pasteClipboard()
            focus(on: BoardBounds(minX: sheet.minX, minY: sheet.minY, maxX: sheet.maxX + 30 + b.width, maxY: sheet.maxY),
                  minSize: 30, reserveRight: true)
            return
        }

        if demo == "schwire" {
            guard let board else { return }

            schWireTool = true

            var startPin: SIMD2<Double>?
            var endPin: SIMD2<Double>?
            var fallbackEndPin: SIMD2<Double>?

            for fp in board.footprints where !fp.reference.hasPrefix("#") {
                guard let b = board.bounds(of: .symbol(Int32(fp.id)), wholeNet: false) else { continue }

                let probes = [SIMD2(b.minX, b.midY), SIMD2(b.maxX, b.midY),
                              SIMD2(b.midX, b.minY), SIMD2(b.midX, b.maxY)]

                for probe in probes {
                    guard let snap = board.schSnap(probe, grid: 1.27, snapRadius: 6.0),
                          snap.kind == .pin else { continue }

                    if let first = startPin {
                        let dist = simd_distance(first, snap.point)

                        if dist >= 10.0 && dist <= 45.0 {
                            if abs(snap.point.x - first.x) >= 5.0 && abs(snap.point.y - first.y) >= 5.0 {
                                endPin = snap.point
                                break
                            } else if fallbackEndPin == nil {
                                fallbackEndPin = snap.point
                            }
                        }
                    } else {
                        startPin = snap.point
                    }
                }

                if endPin != nil {
                    break
                }
            }

            let a = startPin ?? SIMD2(board.bounds.midX - 12.7, board.bounds.midY - 6.35)
            let b = endPin ?? fallbackEndPin ?? SIMD2(a.x + 25.4, a.y + 12.7)
            let chosen: [SIMD2<Double>] = (0...40).map { i in
                let t = Double(i) / 40.0
                let x = a.x + (b.x - a.x) * t
                let y = a.y + (t < 0.5 ? 0 : (b.y - a.y) * (t - 0.5) * 2) + 0.6 * sin(t * 15) * sin(t * .pi)
                return SIMD2(x, y)
            }

            _ = buildSchematicWire(chosen, snapRadius: 2.0)
            demoStroke = chosen

            let xs = chosen.map(\.x), ys = chosen.map(\.y)
            let box = BoardBounds(minX: (xs.min() ?? a.x) - 12, minY: (ys.min() ?? a.y) - 12,
                                  maxX: (xs.max() ?? a.x) + 12, maxY: (ys.max() ?? a.y) + 12)
            focus(on: box, minSize: 40)
            return
        }

        if demo == "schlabel" {
            guard let board else { return }

            schPlaceTool = .label
            let b = board.bounds
            let mid = SIMD2((b.midX / 1.27).rounded() * 1.27, (b.midY / 1.27).rounded() * 1.27)
            pendingLabelPoint = board.schSnap(mid, grid: 1.27, snapRadius: 2.54)?.point ?? mid
            pendingLabelInitialText = "SDA"
            activeSheet = .schLabel
            return
        }

        if demo == "schsheet" {
            pendingSheetPoint = SIMD2(25.4, 25.4)
            focusAfterRebuild = true
            addSchematicSheet(name: "Amplifier", file: nil)
            return
        }

        if demo == "schbus" {
            let from = SIMD2(25.4, 27.94)
            let bus = PickedItem(type: ItemType.schWire.rawValue, index: 0)

            func line(_ board: LoadedBoard) -> Int32 {
                board.pick(at: from + SIMD2(1.27, 0), tolerance: 0.5, visible: visibilityBytes(), hiddenKinds: 0, flipped: false)
                    .first { $0.itemType == .schWire }?.index ?? bus.index
            }

            if performSchematic(.none, { board, doc in try board.schAddBus([from, from + SIMD2(35.56, 0)], in: doc) }) {
                pendingSchematicEdits = [
                    { board, doc in try board.schAddLabel(at: from, text: "D[0..7]", kind: .local, angle: 0, in: doc) },
                    { board, doc in
                        try board.schUnfoldBus(line(board), at: from + SIMD2(2.54, 0), nets: (0..<6).map { "D\($0)" },
                                               toLeft: false, up: false, in: doc)
                    },
                ]
                demoTapAfterEdits = from + SIMD2(33.02, 0)
            }

            return
        }

        if demo == "annotate" {
            openAnnotateSheet()
            return
        }

        if demo == "erc" {
            guard let board else { return }

            let visible = visibilityBytes()
            var targetWire: PickedItem?

            for fp in board.footprints where !fp.reference.hasPrefix("#") {
                guard let b = board.bounds(of: .symbol(Int32(fp.id)), wholeNet: false) else { continue }

                let probes = [SIMD2(b.minX, b.midY), SIMD2(b.maxX, b.midY),
                              SIMD2(b.midX, b.minY), SIMD2(b.midX, b.maxY),
                              SIMD2(b.minX, b.minY), SIMD2(b.maxX, b.maxY)]

                for probe in probes {
                    guard let snap = board.schSnap(probe, grid: 1.27, snapRadius: 6.0),
                          snap.kind == .pin else { continue }

                    let hits = board.pick(at: snap.point, tolerance: 0.5, visible: visible,
                                          hiddenKinds: 0, flipped: false)

                    if let wire = hits.first(where: { $0.itemType == .schWire }) {
                        targetWire = wire
                        break
                    }
                }

                if targetWire != nil {
                    break
                }
            }

            if let wire = targetWire,
               performSchematic(.none, { board, doc in try board.schDelete([wire], in: doc) }) {
                openErcAfterRebuild = true
            } else {
                runERC()
                showERC = true
            }

            return
        }

        let id = FootprintID(library: "Amplifier_Operational", name: "LM358")

        if let text = LibraryPack.symbols?.symbol(id) {
            placeSymbol(id, text: text, unit: 1, angle: 0)
        }
    }

    /// Places a library symbol in the middle of the sheet on KiCad's 1.27 mm grid, selected for moving.
    func placeSymbol(_ id: FootprintID, text: Data, unit: Int, angle: Int) {
        guard let board, board.isSchematic else { return }

        clearSchematicTools()
        let grid = 1.27
        let b = board.bounds
        let position = SIMD2((b.midX / grid).rounded() * grid, (b.midY / grid).rounded() * grid)
        let item = PickedItem.symbol(Int32(board.footprints.count)) // new symbols come after the others
        focusAfterRebuild = true

        let placed = performSchematic(.item(item)) { board, doc in
            try board.schAddSymbol(text, library: id.library, unit: unit, at: position, angle: angle, in: doc)
        }

        if !placed {
            focusAfterRebuild = false
        }
    }

    private func schematicEditCandidates(_ hits: [PickedItem]) -> [PickedItem] {
        var out: [PickedItem] = []

        for h in hits {
            let item = h.itemType == .schPin && h.footprint >= 0 ? PickedItem.symbol(h.footprint) : h

            if !out.contains(where: { $0.type == item.type && $0.index == item.index }) {
                out.append(item)
            }
        }

        return out
    }

    /// Runs one edit against the open sheet, then rebuilds it in the background.
    @discardableResult
    private func performSchematic(_ reselect: Reselect, _ op: (LoadedBoard, SchematicDocument) throws -> Void) -> Bool {
        guard let board, board.isSchematic, let schDocument, !isRebuilding else { return false }

        do {
            try op(board, schDocument)
        } catch {
            showToast(error.localizedDescription, isError: true)
            return false
        }

        rebuild(reselect)
        return true
    }

    func rotateSchematicSelection() {
        if isGroup {
            rotateGroup()
            return
        }

        guard schematicCanRotate, let item = schematicEditItem else { return }

        performSchematic(.item(item)) { board, doc in try board.schRotate(item, in: doc) }
    }

    func mirrorSchematicSelection(vertical: Bool) {
        if isGroup {
            mirrorGroup(vertical: vertical)
            return
        }

        guard schematicCanRotate, let item = schematicEditItem else { return }

        performSchematic(.item(item)) { board, doc in try board.schMirror(item, vertical: vertical, in: doc) }
    }

    func deleteSchematicSelection() {
        if isGroup {
            deleteGroup()
            return
        }

        guard let item = schematicEditItem else { return }

        let title = selection?.info.title ?? ""

        if performSchematic(.none, { board, doc in try board.schDelete([item], in: doc) }) {
            selection = nil
            showToast(String(localized: "\(title) deleted"), offersUndo: true)
        }
    }

    /// Reference, value and footprint of the selected symbol (one edit each, each after the
    /// rebuild of the one before).
    private func setSchematicFields(reference: String, value: String, footprint: String?) {
        guard let symbol = editFootprint, let board, symbol < board.footprints.count else { return }

        let entry = board.footprints[symbol]
        var edits: [(LoadedBoard, SchematicDocument) throws -> Void] = []

        if reference != entry.reference {
            edits.append { board, doc in try board.schSetField(symbol, name: "Reference", value: reference, in: doc) }
        }

        if value != entry.value {
            edits.append { board, doc in try board.schSetField(symbol, name: "Value", value: value, in: doc) }
        }

        if let footprint, footprint != board.symbolField(symbol, name: "Footprint") {
            edits.append { board, doc in try board.schSetField(symbol, name: "Footprint", value: footprint, in: doc) }
        }

        guard let first = edits.first else { return }

        if performSchematic(.item(.symbol(Int32(symbol))), first) {
            pendingSchematicEdits = Array(edits.dropFirst())
        }
    }

    private func schematicDragCanBegin(at point: SIMD2<Double>, tolerance: Double) -> Bool {
        guard editMode, !schWireTool, schPlaceTool == nil, canEdit, let board, let item = schematicEditItem else {
            return false
        }

        let hits = schematicEditCandidates(board.pick(at: point, tolerance: tolerance, visible: visibilityBytes(),
                                                      hiddenKinds: hiddenKindMask(), flipped: false))
        return hits.contains { $0.type == item.type && $0.index == item.index }
    }

    // MARK: - Schematic wire drawing and tap-to-place tools

    func clearSchematicTools() {
        if schWireTool {
            schWireTool = false
        }

        if schPlaceTool != nil {
            schPlaceTool = nil
        }

        schWireHint = nil
        pendingSchWire = nil
        clearPendingLabel()

        if annotateSheetShown {
            annotateSheetShown = false
        }
    }

    func openAnnotateSheet() {
        guard isSchematicView, schDocument != nil else { return }

        clearSchematicTools()
        annotateSheetShown = true
    }

    func annotateSchematic(order: Int, reset: Bool) {
        lastAnnotateOrder = order
        lastAnnotateReset = reset
        annotateSheetShown = false

        var changed = 0
        let ok = performSchematic(.none) { board, doc in
            changed = try board.schAnnotate(order: order, reset: reset, in: doc)
        }

        guard ok else { return }

        if changed == 0 {
            showToast(String(localized: "All symbols already have a number"))
        } else {
            showToast(String(localized: "References changed: \(Int(changed))"), offersUndo: true)
        }
    }

    func clearPendingLabel() {
        pendingLabelPoint = nil
        pendingLabelInitialText = ""
    }

    var schematicWireToolConfig: SchematicWireToolConfig? {
        guard schWireTool, let board, board.isSchematic, schDocument != nil else { return nil }

        let color = board.slots.first(where: { $0.name == (schDrawsBus ? "Sch.Buses" : "Sch.Wires") })?.color
            ?? SIMD4<Float>(0, 150.0 / 255.0, 0, 1)
        return SchematicWireToolConfig(color: color, allowFinger: fingerDrawing)
    }

    func buildSchematicWire(_ points: [SIMD2<Double>], snapRadius: Double) -> SchematicWirePreview? {
        guard schWireTool, let board, board.isSchematic, !isRebuilding else { return nil }

        let preview = board.schRoute(points: points, grid: 1.27, snapRadius: snapRadius)
        let hint = preview.map { "\($0.startKind.title) → \($0.endKind.title)" }

        if hint != schWireHint {
            schWireHint = hint
        }

        return preview
    }

    func finishSchematicWire(_ preview: SchematicWirePreview?) {
        schWireHint = nil

        guard schWireTool, let preview, preview.canCommit else { return }

        let bus = schDrawsBus

        if performSchematic(.none, { board, doc in
            if bus {
                try board.schAddBus(preview.points, in: doc)
            } else {
                try board.schAddWire(preview.points, in: doc)
            }
        }) {
            pendingSchWire = preview
        }
    }

    /// The wire tool for wires or for buses; asked again for the same, it goes away.
    func toggleWireTool(bus: Bool) {
        if schWireTool && schDrawsBus == bus {
            schWireTool = false
            return
        }

        schWireTool = true
        schDrawsBus = bus && schWireTool
        schWireHint = nil
    }

    // MARK: - Sub-sheets, buses and labels

    /// Files a new sheet can show again: the project's, without the root and the open sheet's own.
    var schematicSheetFiles: [String] {
        guard let schDocument, let board, board.isSchematic, let root = board.sheets.first else { return [] }

        let own = board.sheetIndex < board.sheets.count ? board.sheets[board.sheetIndex].file : root.file
        return (0..<schDocument.fileCount).map { schDocument.fileName($0) }.filter { $0 != root.file && $0 != own }.sorted()
    }

    func addSchematicSheet(name: String, file: String?) {
        guard let board, let at = pendingSheetPoint else { return }

        let index = (board.sheets.filter { $0.parent == board.sheetIndex }.map { $0.sheetItem }.max() ?? -1) + 1
        let sheet = PickedItem(type: ItemType.schSheet.rawValue, index: Int32(index))
        pendingSheetPoint = nil

        // KiCad's own box is as large as the user draws it; this one has room for seven pins on a side
        if performSchematic(.item(sheet), { board, doc in
            try board.schAddSheet(at: at, size: SIMD2(30.48, 20.32), name: name, file: file, in: doc)
        }) {
            schPlaceTool = nil
        }
    }

    /// The selected symbol goes on the board but has no footprint yet.
    var schematicNeedsFootprint: Bool {
        guard editMode, canEdit, let board, let item = schematicEditItem, item.itemType == .schSymbol,
              Int(item.index) < board.footprints.count else { return false }

        let index = Int(item.index)
        return !board.footprints[index].reference.hasPrefix("#") && board.symbolField(index, name: "Footprint").isEmpty
    }

    /// The selected sheet box or label, whose name can change.
    var schematicRenameItem: (item: PickedItem, name: String)? {
        guard editMode, canEdit, let board, let item = schematicEditItem else { return nil }

        switch item.itemType {
        case .schSheet:
            return board.childSheet(forSheetItem: Int(item.index)).map { (item, board.sheets[$0].name) }
        case .schLabel:
            return (item, board.schLabelText(item.index))
        default:
            return nil
        }
    }

    func renameSchematicItem(_ item: PickedItem, to name: String) {
        performSchematic(.item(item)) { board, doc in
            if item.itemType == .schSheet {
                try board.schSetSheetName(item.index, name: name, in: doc)
            } else {
                try board.schSetLabelText(item.index, text: name, in: doc)
            }
        }
    }

    /// The selected sheet box and how many labels inside have no pin on it.
    var schematicMissingPins: (sheet: PickedItem, count: Int)? {
        guard editMode, canEdit, let board, let item = schematicEditItem, item.itemType == .schSheet else { return nil }

        let count = board.schMissingSheetPins(item.index)
        return count > 0 ? (item, count) : nil
    }

    func importSheetPins() {
        guard let sheet = schematicMissingPins?.sheet else { return }

        var added = 0

        if performSchematic(.item(sheet), { board, doc in added = try board.schImportSheetPins(sheet.index, in: doc) }) {
            showToast(String(localized: "Pins added: \(Int(added))"), offersUndo: true)
        }
    }

    /// The selected bus with its nets, and whether it lies flat.
    var schematicBus: (item: PickedItem, nets: [String], isFlat: Bool)? {
        guard editMode, canEdit, let board, let item = schematicEditItem, item.itemType == .schWire,
              let nets = board.schBusNets(item.index), let box = board.bounds(of: item, wholeNet: false) else { return nil }

        return (item, nets, box.width >= box.height)
    }

    /// near: above or to the left of the bus.
    func takeOutOfBus(_ nets: [String], near: Bool) {
        guard let board, let bus = schematicBus, let box = board.bounds(of: bus.item, wholeNet: false) else { return }

        var at = SIMD2(box.midX, box.midY)

        if let tap = lastTapPoint, tap.x > box.minX - 3, tap.x < box.maxX + 3, tap.y > box.minY - 3, tap.y < box.maxY + 3 {
            at = tap
        }

        performSchematic(.item(bus.item)) { board, doc in
            try board.schUnfoldBus(bus.item.index, at: at, nets: nets, toLeft: !bus.isFlat && near, up: bus.isFlat && near, in: doc)
        }
    }

    /// The selected label and the direction it has; nil for local labels.
    var schematicLabelShape: (item: PickedItem, shape: SchematicLabelShape)? {
        guard editMode, canEdit, let board, let item = schematicEditItem, item.itemType == .schLabel,
              let shape = board.schLabelShape(item.index) else { return nil }

        return (item, shape)
    }

    func setSchematicLabelShape(_ shape: SchematicLabelShape) {
        guard let label = schematicLabelShape, label.shape != shape else { return }

        performSchematic(.item(label.item)) { board, doc in try board.schSetLabelShape(label.item.index, shape, in: doc) }
    }

    private func handleSchematicPlaceTap(at point: SIMD2<Double>, tolerance: Double, tool: SchematicPlaceTool) {
        guard let board, board.isSchematic, schDocument != nil, canEdit else { return }

        let snapRadius = min(max(tolerance * (16.0 / 12.0), 0.15), 3.0)

        guard let snapped = board.schSnap(point, grid: 1.27, snapRadius: snapRadius)?.point else { return }

        switch tool {
        case .noConnect:
            performSchematic(.none) { board, doc in
                try board.schAddNoConnect(at: snapped, in: doc)
            }
        case .junction:
            performSchematic(.none) { board, doc in
                try board.schAddJunction(at: snapped, in: doc)
            }
        case .label:
            pendingLabelPoint = snapped
            pendingLabelInitialText = ""
            activeSheet = .schLabel
        case .sheet:
            pendingSheetPoint = SIMD2((point.x / 1.27).rounded() * 1.27, (point.y / 1.27).rounded() * 1.27)
            activeSheet = .schSheet
        }
    }

    func addSchematicLabel(text: String, kind: SchematicLabelKind, angle: Int) {
        lastLabelKind = kind
        lastLabelAngle = angle

        guard let point = pendingLabelPoint else { return }

        let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)

        guard !trimmed.isEmpty else { return }

        clearPendingLabel()
        performSchematic(.none) { board, doc in
            try board.schAddLabel(at: point, text: trimmed, kind: kind, angle: angle, in: doc)
        }
    }

    private func schematicDragEnded(_ raw: SIMD2<Double>) {
        guard let item = schematicEditItem else { return }

        let delta = dragSnapped(raw)

        guard simd_length(delta) > 1e-6 else { return }

        performSchematic(.item(item)) { board, doc in try board.schMove([item], by: delta, in: doc) }
    }

    /// Writes the changed sheet files back: into the project folder, or over the one file opened.
    private func saveSchematic() {
        guard let schDocument, !isRebuilding else { return }

        guard let target = schematicSaveTarget else {
            saveSchematicAs()
            return
        }

        let scoped = target.url.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                target.url.stopAccessingSecurityScopedResource()
            }
        }

        do {
            let changed = (0..<schDocument.fileCount).filter { schDocument.isFileModified($0) }

            for file in changed {
                let url = target.isFolder ? target.url.appendingPathComponent(schDocument.fileName(file)) : target.url
                try FileWriter.write(schDocument.fileText(file), to: url)

                if container == nil {
                    schDocument.markSaved(file)
                }
            }

            try containerWritten()

            for file in changed {
                schDocument.markSaved(file)
            }

            docState = DocumentState(schDocument)
            watch(watchList())
            showToast(String(localized: "Saved: \((container?.url ?? target.url).lastPathComponent)"))
        } catch {
            docState = DocumentState(schDocument)
            showToast(String(localized: "Could not save: \(error.localizedDescription). Use \"Save as\" to save it somewhere else."),
                      isError: true)
        }
    }

    /// Every sheet file, into a folder the user picks.
    private func saveSchematicAs() {
        guard let schDocument, !isRebuilding else { return }

        let files = schDocument.allFiles().map { SaveFile(name: $0.name, data: $0.data) }
        // sheets find each other by name: together in a folder
        schematicExport = SaveJob(files: files, folder: files.count > 1 ? documentName : nil)
        showSchematicExporter = true
    }

    func schematicExportFinished(_ result: Result<SavedFile, Error>) {
        switch result {
        case .success(let saved):
            schDocument?.markSaved()

            if let schDocument {
                docState = DocumentState(schDocument)
            }

            showToast(String(localized: "Saved: \(saved.name)"))
            continueAfterSaveAs()

        case .failure(let error):
            actionAfterSaveAs = nil
            showToast(String(localized: "Could not save: \(error.localizedDescription)"), isError: true)
        }
    }

    // MARK: - Projects and boards from scratch, library footprints

    /// Starts a project as KiCad does, with an empty schematic and an empty board, and opens the schematic.
    func newProject(name: String) {
        if unsavedEdits {
            pendingAction = .newProject(name: name)
            return
        }

        guard !isLoading else { return }

        isLoading = true
        loadingName = name
        errorMessage = nil

        Task.detached(priority: .userInitiated) {
            let outcome = Result<ProjectContainer, Error> { try ProjectContainer(newProject: name) }
            await self.newProjectMade(outcome)
        }
    }

    private func newProjectMade(_ outcome: Result<ProjectContainer, Error>) {
        isLoading = false

        switch outcome {
        case .success(let made):
            pendingContainer = made
            startsNewProject = true
            openFolderOrFiles(urls: [made.folder], name: made.name)
        case .failure(let error):
            errorMessage = error.localizedDescription
        }
    }

    /// Starts a new KiCad 10 board with a rectangular outline in the middle of the A4 page.
    func newBoard(name typed: String, layers: Int, width: Double, height: Double) {
        if unsavedEdits {
            pendingAction = .newBoard(name: typed, layers: layers, width: width, height: height)
            return
        }

        guard !isLoading else { return }

        let trimmed = typed.trimmingCharacters(in: .whitespacesAndNewlines)
        let name = trimmed.isEmpty ? String(localized: "New board") : trimmed
        isLoading = true
        loadingName = name
        errorMessage = nil

        Task.detached(priority: .userInitiated) {
            let outcome: Result<(BoardDocument?, LoadedBoard), Error>

            do {
                let doc = try BoardDocument.createNew(copperLayers: layers)
                let empty = try LoadedBoard.load(document: doc, name: name, fileSize: 0)
                let x0 = (148.5 - width / 2).rounded(), y0 = (105 - height / 2).rounded()
                try empty.addOutline([SIMD2(x0, y0), SIMD2(x0 + width, y0 + height)], in: doc)
                outcome = .success((doc, try LoadedBoard.load(document: doc, name: name, fileSize: doc.text().count)))
            } catch {
                outcome = .failure(error)
            }

            await self.finishNewBoard(outcome)
        }
    }

    private func finishNewBoard(_ outcome: Result<(BoardDocument?, LoadedBoard), Error>) {
        finish(outcome, url: nil)

        if document != nil {
            editMode = true
        }
    }

    /// Outline rectangle to start from: around what is on the board, else 100 x 80 mm mid-page.
    var outlineSuggestion: (x: Double, y: Double, width: Double, height: Double) {
        guard let board, board.hasContent, board.bounds.width >= 1, board.bounds.height >= 1 else {
            return (98.5, 65, 100, 80)
        }

        let b = board.bounds
        let x0 = (b.minX - 2).rounded(.down), y0 = (b.minY - 2).rounded(.down)
        return (x0, y0, (b.maxX + 2).rounded(.up) - x0, (b.maxY + 2).rounded(.up) - y0)
    }

    func addOutline(x: Double, y: Double, width: Double, height: Double) {
        perform(.none) { board, doc in
            try board.addOutline([SIMD2(x, y), SIMD2(x + width, y + height)], in: doc)
        }
    }

    /// Places a library footprint below the board (as KiCad does), selected for moving.
    func placeFootprint(_ footprint: LibraryFootprint, reference: String, value: String, angle: Double,
                        back: Bool = false, focus: Bool = true) {
        guard let board else { return }

        let b = board.bounds
        let position = board.hasContent ? SIMD2(b.midX.rounded(), (b.maxY + 10).rounded()) : SIMD2(148.5, 105)
        let index = board.footprints.count
        // the new part is dragged into place next: a drawing tool would take the finger
        drawTool = false
        zoneDrawTool = false
        cancelShapeDraw()
        if selectTool { setSelectTool(false) }
        focusAfterRebuild = focus

        let placed = perform(.footprint(reference: reference, index: index)) { board, doc in
            if back {
                try board.placeFootprint(footprint, at: position, angle: angle, back: true, reference: reference,
                                         value: value, in: doc)
            } else {
                try board.addFootprint(footprint, at: position, angle: angle, reference: reference, value: value, in: doc)
            }
        }

        if !placed {
            focusAfterRebuild = false
        }
    }

    // MARK: - Update PCB from Schematic

    /// The board of a project that also has its schematic.
    var canUpdateFromSchematic: Bool {
        project?.hasSchematic == true && document != nil && board?.isSchematic == false
    }

    /// The project has its schematic, and that or the board is on screen. A board that is still missing is
    /// added by then.
    var canUpdatePcb: Bool {
        canUpdateFromSchematic
            || (isSchematicView && project?.hasSchematic == true && project?.isEagle == false && !isLoading && !isRebuilding)
    }

    /// "Update PCB from schematic" from either view. A board that nothing is on yet gets its layers and its
    /// outline first.
    func updatePcb() {
        guard canUpdatePcb, let board else { return }

        if board.isSchematic {
            if let files = project?.schematicFiles, project?.hasBoard == false {
                // it gets its file with the first save
                project?.board = ProjectArchive.newBoard(for: files)
            }

            updatePcbAfterSwitch = true
            switchView()
        } else if board.isBlank {
            pcbUpdateError = nil
            pcbNeedsStart = true
            showPcbUpdate = true
        } else {
            planPcbUpdate()
        }
    }

    private func continuePcbUpdate() {
        guard updatePcbAfterSwitch else { return }

        updatePcbAfterSwitch = false
        updatePcb()
    }

    /// The layers and the outline of a blank board, then the comparison with the schematic.
    func startBoard(layers: Int, width: Double, height: Double) {
        guard pcbNeedsStart, !isRebuilding else { return } // a second tap

        pcbNeedsStart = false
        pcbUpdateRunning = true
        updatePcbAfterRebuild = true

        if !perform(.none, { board, doc in try board.start(copperLayers: layers, width: width, height: height, in: doc) }) {
            updatePcbAfterRebuild = false
            pcbUpdateRunning = false
            showPcbUpdate = false
        }
    }

    /// Compares the project's schematic with the open board; missing footprints come from the library folder.
    func planPcbUpdate() {
        guard canUpdateFromSchematic, let project, let board, !pcbUpdateRunning, !isRebuilding else { return }

        pcbUpdateRunning = true
        pcbUpdateError = nil
        showPcbUpdate = true

        let parkedSchematic = parkedView?.board.isSchematic == true ? parkedView?.board : nil
        let source = library.source

        Task.detached(priority: .userInitiated) {
            let outcome: Result<PcbUpdatePlan, Error>

            do {
                let schematic = try parkedSchematic ?? LoadedBoard.loadSchematic(files: project.schematicFiles, name: project.name)

                guard let plan = board.planUpdate(from: schematic) else {
                    throw NetloomError.message(String(localized: "The schematic could not be compared with the board."))
                }

                for id in plan.neededFootprints {
                    if let fp = source.read(id) {
                        board.resolve(plan, with: fp)
                    }
                }

                outcome = .success(plan)
            } catch {
                outcome = .failure(error)
            }

            await self.finishPcbPlan(outcome)
        }
    }

    private func finishPcbPlan(_ outcome: Result<PcbUpdatePlan, Error>) {
        pcbUpdateRunning = false

        switch outcome {
        case .success(let plan):
            pcbPlan = plan
            pcbUpdate = PcbUpdateReport(plan)
        case .failure(let error):
            pcbPlan = nil
            pcbUpdate = nil
            pcbUpdateError = error.localizedDescription
        }
    }

    func applyPcbUpdate() {
        guard let plan = pcbPlan, let board, plan.board === board else {
            planPcbUpdate() // the board changed since the plan was made
            return
        }

        if perform(.none, { board, doc in try board.apply(plan, in: doc) }) {
            showPcbUpdate = false
            closePcbUpdate()
            editMode = true // the parts are dragged to their places next
            showToast(String(localized: "The board was updated from the schematic."), offersUndo: true)
        }
    }

    func closePcbUpdate() {
        guard !pcbUpdateRunning else { return }

        pcbPlan = nil
        pcbUpdate = nil
        pcbUpdateError = nil
        pcbNeedsStart = false
    }

    func save() {
        save(overwrite: false)
    }

    /// Saves in place; unless `overwrite`, it first asks when the files changed elsewhere.
    func save(overwrite: Bool) {
        // a zip from KiCad stays as it is: the project gets a file of its own
        if let container, container.url == nil {
            showProjectFile = true
            return
        }

        if !overwrite, saveConflict() {
            return
        }

        if schDocument != nil {
            saveSchematic()
            return
        }

        guard let document, !isRebuilding else { return }

        guard let url = fileURL else {
            saveAs()
            return
        }

        // the board of a project folder: access comes with the folder
        let folder = projectFolderURL
        let folderScoped = folder?.startAccessingSecurityScopedResource() ?? false
        defer {
            if folderScoped {
                folder?.stopAccessingSecurityScopedResource()
            }
        }

        do {
            try FileWriter.write(document.text(), to: url)
            try containerWritten()
            document.markSaved()
            docState = DocumentState(document)
            watch(watchList())
            showToast(String(localized: "Saved: \((container?.url ?? url).lastPathComponent)"))
        } catch {
            showToast(String(localized: "Could not save: \(error.localizedDescription). Use \"Save as\" to save it somewhere else."),
                      isError: true)
        }
    }

    /// "Save as" has written the file; saves the other view too if it has edits.
    private func continueAfterSaveAs() {
        guard let action = actionAfterSaveAs else { return }

        actionAfterSaveAs = nil
        pendingAction = action
        saveAndContinue()
    }

    func saveAs() {
        actionAfterSaveAs = nil

        // the board alone, saved elsewhere, would leave its project behind
        if container != nil {
            showProjectFile = true
            return
        }

        if schDocument != nil {
            saveSchematicAs()
            return
        }

        guard let document, !isRebuilding else { return }

        exportData = document.text()
        showExporter = true
    }

    func exportFinished(_ result: Result<SavedFile, Error>) {
        switch result {
        case .success(let saved):
            document?.markSaved()

            if let document {
                docState = DocumentState(document)
            }

            fileURL = saved.url // not known: the next Save asks again, and does not go over the earlier file
            watch(watchList())
            showToast(String(localized: "Saved: \(saved.name)"))
            continueAfterSaveAs()

        case .failure(let error):
            actionAfterSaveAs = nil
            showToast(String(localized: "Could not save: \(error.localizedDescription)"), isError: true)
        }
    }

    // MARK: - Changes made elsewhere

    /// The files behind what is open: the project's files in its folder, else the one file.
    private func watchList() -> [URL] {
        if let container {
            return [container.url].compactMap { $0 }
        }

        if let folder = projectFolderURL, let project {
            var names = project.schematic.map { $0.name }

            if let board = project.board {
                names.append(board.name)
            }

            // sheets added here
            if let sch = schDocument ?? parkedView?.schDocument {
                names += (0..<sch.fileCount).map { sch.fileName($0) }.filter { !names.contains($0) }
            }

            return names.map { folder.appendingPathComponent($0) }
        }

        return [fileURL, schematicFileURL].compactMap { $0 }
    }

    /// Notes the current modification dates of `urls` as the known versions.
    private func watch(_ urls: [URL]) {
        watchGeneration += 1
        watchedFiles = [:] // no check until the dates are in
        announcedChanges = [:]

        guard !urls.isEmpty else { return }

        let generation = watchGeneration
        let folder = projectFolderURL

        Task.detached(priority: .utility) {
            let dates = BoardStore.modificationDates(of: urls, in: folder)
            await self.setWatched(dates, generation: generation)
        }
    }

    private func setWatched(_ dates: [URL: Date], generation: Int) {
        guard generation == watchGeneration else { return }

        watchedFiles = dates
    }

    /// Looks whether the open files changed elsewhere (when the app comes back, and every few seconds).
    func checkExternalChanges() {
        guard !watchedFiles.isEmpty, externalChange == nil, !isLoading, !checkingChanges else { return }

        checkingChanges = true
        let known = watchedFiles
        let generation = watchGeneration
        let folder = projectFolderURL

        Task.detached(priority: .utility) {
            let now = BoardStore.modificationDates(of: Array(known.keys), in: folder)
            await self.finishChangeCheck(known: known, now: now, generation: generation)
        }
    }

    private func finishChangeCheck(known: [URL: Date], now: [URL: Date], generation: Int) {
        checkingChanges = false

        guard generation == watchGeneration, externalChange == nil else { return }

        let changed = Self.changed(known: known, now: now).filter { announcedChanges[$0] != now[$0] }

        if !changed.isEmpty {
            announce(changed, now: now, whileSaving: false)
        }
    }

    /// Before saving in place: true (and asks) when the files changed since they were read here.
    private func saveConflict() -> Bool {
        guard !watchedFiles.isEmpty else { return false }

        let now = Self.modificationDates(of: Array(watchedFiles.keys), in: projectFolderURL)
        var changed = Self.changed(known: watchedFiles, now: now)

        // a new sheet whose name another app has given to a file meanwhile
        if container == nil, let folder = projectFolderURL, let schDocument {
            let fresh = (0..<schDocument.fileCount).filter { schDocument.isFileModified($0) }
                .map { folder.appendingPathComponent(schDocument.fileName($0)) }.filter { watchedFiles[$0] == nil }
            changed += Self.modificationDates(of: fresh, in: folder).keys
        }

        // likewise a board that was added here
        if container == nil, let folder = projectFolderURL, document != nil, let fileURL, watchedFiles[fileURL] == nil,
           let board = project?.board, fileURL == folder.appendingPathComponent(board.name) {
            changed += Self.modificationDates(of: [fileURL], in: folder).keys
        }

        guard !changed.isEmpty else { return false }

        announce(changed, now: now, whileSaving: true)
        return true
    }

    private func announce(_ changed: [URL], now: [URL: Date], whileSaving: Bool) {
        for url in changed {
            announcedChanges[url] = now[url]
        }

        let names = changed.map { $0.lastPathComponent }.sorted().joined(separator: ", ")
        externalChange = ExternalChange(names: names, whileSaving: whileSaving, dates: now)
    }

    /// The dialog went away: "Keep my version" makes the other version the known one (a
    /// later save replaces it); cancelling a save leaves things as they are.
    func dismissExternalChange() {
        guard let change = externalChange else { return }

        externalChange = nil

        if !change.whileSaving {
            for (url, date) in change.dates where watchedFiles[url] != nil {
                watchedFiles[url] = date
            }
        }
    }

    /// Opens the files again as they are now; edits made here are dropped.
    func reloadExternalChange() {
        externalChange = nil

        guard let source = container?.url ?? projectFolderURL ?? fileURL ?? schematicFileURL else { return }

        dropEdits()
        open(url: source)
    }

    func overwriteExternalChange() {
        externalChange = nil
        save(overwrite: true)
    }

    func saveAsInsteadOfOverwriting() {
        externalChange = nil
        saveAs()
    }

    private static func changed(known: [URL: Date], now: [URL: Date]) -> [URL] {
        known.keys.filter { url in
            guard let before = known[url], let after = now[url] else { return false }
            return after.timeIntervalSince(before) > 0.5
        }
    }

    /// Modification dates as the storage reports them now, without downloading the files.
    nonisolated static func modificationDates(of urls: [URL], in folder: URL?) -> [URL: Date] {
        let folderScoped = folder?.startAccessingSecurityScopedResource() ?? false
        defer {
            if folderScoped {
                folder?.stopAccessingSecurityScopedResource()
            }
        }

        var dates: [URL: Date] = [:]

        for url in urls {
            let scoped = url.startAccessingSecurityScopedResource()
            defer {
                if scoped {
                    url.stopAccessingSecurityScopedResource()
                }
            }

            var coordinationError: NSError?

            NSFileCoordinator().coordinate(readingItemAt: url, options: [.immediatelyAvailableMetadataOnly],
                                           error: &coordinationError) { readURL in
                var fresh = readURL
                fresh.removeAllCachedResourceValues()

                if let date = try? fresh.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate {
                    dates[url] = date
                }
            }
        }

        return dates
    }
}

/// Reads a document the user picked, coordinating with iCloud Drive / file providers.
enum FileReader {
    static func read(url: URL) throws -> Data {
        let scoped = url.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                url.stopAccessingSecurityScopedResource()
            }
        }

        var coordinationError: NSError?
        var result: Result<Data, Error> = .failure(NetloomError.message(String(localized: "The file could not be read.")))

        NSFileCoordinator().coordinate(readingItemAt: url, options: [.withoutChanges],
                                       error: &coordinationError) { readURL in
            do {
                result = .success(try Data(contentsOf: readURL, options: [.mappedIfSafe]))
            } catch {
                result = .failure(error)
            }
        }

        if let coordinationError {
            throw coordinationError
        }

        return try result.get()
    }

    /// Calls action for the files below a folder, not for more than a few thousand entries. What
    /// cannot be listed is left out; a file that is only in the cloud gets its own name.
    static func forEachFile(below folder: URL, _ action: (URL) -> Void) {
        let scoped = folder.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                folder.stopAccessingSecurityScopedResource()
            }
        }

        guard let walker = FileManager.default.enumerator(at: folder, includingPropertiesForKeys: [.isDirectoryKey, .fileSizeKey],
                                                          options: [.skipsPackageDescendants]) else { return }
        var left = 20_000

        for case let entry as URL in walker {
            let name = entry.lastPathComponent
            left -= 1

            guard left > 0 else { return }

            if (try? entry.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true {
                if name.hasPrefix(".") || name.hasSuffix("-backups") {
                    walker.skipDescendants()
                }
            } else if !name.hasPrefix(".") {
                action(entry)
            } else if name.hasSuffix(".icloud"), name.count > 8 {
                action(entry.deletingLastPathComponent().appendingPathComponent(String(name.dropFirst().dropLast(7))))
            }
        }
    }

    /// KiCad project files (schematics, boards, project files) among the picked files and
    /// below the picked folders, named relative to their folder. nil when there is no board
    /// or schematic among them.
    static func readProject(urls: [URL]) throws -> [(name: String, data: Data)]? {
        let wanted: Set<String> = ["kicad_sch", "kicad_pcb", "kicad_pro", "kicad_wks", "brd", "sch"]
        var files: [(name: String, data: Data)] = []
        var total = 0
        let limit = 512 * 1024 * 1024

        for url in urls {
            if url.hasDirectoryPath {
                let scoped = url.startAccessingSecurityScopedResource()
                defer {
                    if scoped {
                        url.stopAccessingSecurityScopedResource()
                    }
                }

                let base = url.standardizedFileURL.path
                guard let walker = FileManager.default.enumerator(at: url, includingPropertiesForKeys: [.isDirectoryKey],
                                                                  options: [.skipsPackageDescendants]) else {
                    continue
                }

                for case var entry as URL in walker {
                    let fileName = entry.lastPathComponent
                    let isFolder = (try? entry.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true

                    // KiCad's backup folders hold old copies of the same design; hidden ones (.git ...) are skipped
                    if walker.level > 4 || fileName.hasSuffix("-backups") || (isFolder && fileName.hasPrefix(".")) {
                        walker.skipDescendants()
                        continue
                    }

                    guard !isFolder else { continue }

                    if fileName.hasPrefix(".") {
                        // iCloud Drive can keep a file that is not downloaded yet as ".name.icloud"
                        guard fileName.hasSuffix(".icloud"), fileName.count > 8 else { continue }

                        entry = entry.deletingLastPathComponent().appendingPathComponent(String(fileName.dropFirst().dropLast(7)))
                        try? FileManager.default.startDownloadingUbiquitousItem(at: entry)
                    }

                    guard wanted.contains(entry.pathExtension.lowercased()) else { continue }

                    // coordinated: a file that is only in the cloud downloads first
                    let data = try read(url: entry)
                    total += data.count
                    var name = entry.standardizedFileURL.path

                    if name.hasPrefix(base) {
                        name = String(name.dropFirst(base.count))
                    }

                    while name.hasPrefix("/") {
                        name.removeFirst()
                    }

                    files.append((name: name, data: data))

                    if total > limit {
                        throw NetloomError.message(String(localized: "The selected files are too large."))
                    }
                }
            } else if wanted.contains(url.pathExtension.lowercased()) {
                let data = try read(url: url)
                total += data.count
                files.append((name: url.lastPathComponent, data: data))
            }
        }

        let hasDesign = files.contains { ["kicad_sch", "kicad_pcb"].contains(($0.name as NSString).pathExtension.lowercased()) }
            || files.contains { LoadedBoard.eagleKind($0.data) != Int32(KP_EAGLE_NONE) }
        return hasDesign ? files : nil
    }

    /// The files behind a picked selection: files as they are, folders one level deep.
    static func readAll(urls: [URL]) throws -> [(name: String, data: Data)] {
        var files: [(name: String, data: Data)] = []
        var total = 0
        let limit = 512 * 1024 * 1024

        for url in urls {
            if url.hasDirectoryPath {
                let scoped = url.startAccessingSecurityScopedResource()
                defer {
                    if scoped {
                        url.stopAccessingSecurityScopedResource()
                    }
                }

                let entries = try FileManager.default.contentsOfDirectory(at: url, includingPropertiesForKeys: [.isRegularFileKey],
                                                                          options: [.skipsHiddenFiles])

                for entry in entries.sorted(by: { $0.lastPathComponent < $1.lastPathComponent }) {
                    guard (try? entry.resourceValues(forKeys: [.isRegularFileKey]))?.isRegularFile == true else { continue }

                    let data = try read(url: entry)
                    total += data.count
                    files.append((name: entry.lastPathComponent, data: data))
                }
            } else {
                let data = try read(url: url)
                total += data.count
                files.append((name: url.lastPathComponent, data: data))
            }

            if total > limit {
                throw NetloomError.message(String(localized: "The selected files are too large."))
            }
        }

        if files.isEmpty {
            throw NetloomError.message(String(localized: "The folder is empty."))
        }

        return files
    }
}

// MARK: - Several items at once, flipping, the clipboard, cross-probing (week plan step 3)

/// A selection rectangle in board millimetres: drawn left to right it takes only what lies inside.
struct SelectRect: Equatable {
    var start: SIMD2<Double>
    var end: SIMD2<Double>
    var inside: Bool { end.x >= start.x }
}

/// What a one-finger drag does while a group selection is possible.
private enum GroupDrag {
    case rect
    case move
}

/// The selection to find in the other view of the project after switchView.
private struct CrossSource {
    var items: [PickedItem]
    var fromSchematic: Bool
    var sheet: Int
    var explicit: Bool
}

extension BoardStore {
    /// The select tool: a drag draws a selection rectangle, a tap adds or removes an item.
    func setSelectTool(_ enabled: Bool) {
        guard enabled != selectTool else { return }

        if enabled {
            guard editMode, canEdit else { return }

            drawTool = false
            zoneDrawTool = false
            cancelShapeDraw()
            clearSchematicTools()

            if multiSelection.isEmpty, let item = groupItem {
                multiSelection = [item]
            }
        }

        selectTool = enabled
    }

    /// The one item a group starts from: the item the edit bar works on.
    private var groupItem: PickedItem? {
        if isSchematicView {
            return schematicEditItem
        }

        if let fp = editFootprint {
            return .footprint(Int32(fp))
        }

        guard let item = selection?.item else { return nil }

        switch item.itemType {
        case .track, .arc, .via, .shape, .text, .zone: return item
        default: return nil
        }
    }

    /// The items a group action works on: the group, else the one selected item.
    var groupItems: [PickedItem] {
        multiSelection.isEmpty ? (groupItem.map { [$0] } ?? []) : multiSelection
    }

    var isGroup: Bool { multiSelection.count >= 2 }

    /// Whether Copy has something to copy.
    var canCopy: Bool { editMode && !groupItems.isEmpty }

    private func sameItem(_ a: PickedItem, _ b: PickedItem) -> Bool { a.type == b.type && a.index == b.index }

    /// One item keeps the normal selection card and edit bar; several show the group card.
    func setGroup(_ items: [PickedItem]) {
        switch items.count {
        case 0:
            multiSelection = []
            selection = nil
        case 1:
            select(items[0], candidates: items, tapPoint: nil)
            multiSelection = items
        default:
            multiSelection = items
            selection = nil
        }

        highlightWholeNet = false
    }

    func clearGroup() {
        multiSelection = []
        selection = nil
        selectRect = nil
    }

    private func groupCandidates(at point: SIMD2<Double>, tolerance: Double) -> [PickedItem] {
        guard let board else { return [] }

        let hits = board.pick(at: point, tolerance: tolerance, visible: visibilityBytes(),
                              hiddenKinds: hiddenKindMask(), flipped: isSchematicView ? false : flipped)
        return isSchematicView ? schematicEditCandidates(hits) : editCandidates(hits)
    }

    /// A tap with the select tool adds the item under the finger to the group or takes it out.
    func toggleGroupItem(at point: SIMD2<Double>, tolerance: Double) {
        guard let hit = groupCandidates(at: point, tolerance: tolerance).first else { return }

        let current = groupItems
        let next = current.contains { sameItem($0, hit) } ? current.filter { !sameItem($0, hit) } : current + [hit]
        setGroup(next)
    }

    /// Called first by dragCanBegin: a drag on the group moves it, elsewhere the select tool draws a rectangle.
    func groupDragCanBegin(at point: SIMD2<Double>, tolerance: Double) -> Bool? {
        groupDrag = nil

        guard editMode, canEdit, !drawTool, !zoneDrawTool, shapeDrawTool == nil else { return nil }

        let singleMovable: PickedItem?
        if !isSchematicView && editFootprint == nil && multiSelection.isEmpty,
           let item = selection?.item, item.itemType == .text || item.itemType == .shape {
            singleMovable = item
        } else {
            singleMovable = nil
        }

        guard selectTool || isGroup || singleMovable != nil else { return nil }

        let group = singleMovable.map { [$0] } ?? multiSelection
        if isGroup || singleMovable != nil || (selectTool && !group.isEmpty) {
            let hits = groupCandidates(at: point, tolerance: tolerance)

            if hits.contains(where: { h in group.contains { sameItem($0, h) } }) {
                groupDrag = .move
                return true
            }
        }

        guard selectTool else { return nil }

        groupDrag = .rect
        groupDragStart = point
        selectRect = SelectRect(start: point, end: point)
        return true
    }

    private var groupStep: Double { isSchematicView ? 1.27 : gridStep }

    private func snapGroup(_ p: SIMD2<Double>) -> SIMD2<Double> {
        let step = groupStep

        guard step > 0 else { return p }

        return (p / step).rounded(.toNearestOrAwayFromZero) * step
    }

    /// dragSnapped while a group drag runs; nil otherwise.
    func groupDragSnapped(_ raw: SIMD2<Double>) -> SIMD2<Double>? {
        switch groupDrag {
        case .rect:
            selectRect = SelectRect(start: groupDragStart, end: groupDragStart + raw)
            return SIMD2(0, 0)
        case .move:
            return snapGroup(raw)
        case nil:
            return nil
        }
    }

    /// dragEnded while a group drag runs; false when no group drag runs.
    func groupDragEnded(_ raw: SIMD2<Double>) -> Bool {
        guard let mode = groupDrag, let board else { return false }

        groupDrag = nil

        if mode == .rect {
            let rect = SelectRect(start: groupDragStart, end: groupDragStart + raw)
            selectRect = nil
            let found = board.pickRect(from: rect.start, to: rect.end, inside: rect.inside, visible: visibilityBytes(),
                                       hiddenKinds: hiddenKindMask(), flipped: isSchematicView ? false : flipped)
            var merged = groupItems

            for item in found where !merged.contains(where: { sameItem($0, item) }) {
                merged.append(item)
            }

            setGroup(merged)
            return true
        }

        let delta = snapGroup(raw)
        let items = groupItems

        guard simd_length(delta) > 1e-6, !items.isEmpty else { return true }

        if isSchematicView {
            performSchematic(.items(items)) { board, doc in try board.schMove(items, by: delta, in: doc) }
        } else if perform(.items(items), { board, doc in try board.moveItems(items, by: delta, in: doc) }) {
            dragPreview = delta
        }

        return true
    }

    /// Rotates the group; the schematic always turns 90° counter-clockwise, as KiCad's R.
    func rotateGroup(by degrees: Double = 90) {
        let items = groupItems

        guard !items.isEmpty, let board else { return }

        if isSchematicView {
            performSchematic(.items(items)) { board, doc in try board.schRotateItems(items, in: doc) }
            return
        }

        guard let centre = board.selectionCentre(items) else { return }

        perform(.items(items)) { board, doc in try board.rotateItems(items, about: centre, degrees: degrees, in: doc) }
    }

    /// Flips the group (or the selected footprint) to the other side, as KiCad's F.
    func flipGroup() {
        let items = groupItems

        guard !isSchematicView, !items.isEmpty, let board, let centre = board.selectionCentre(items) else { return }

        let toBack = items.contains {
            $0.itemType == .footprint && Int($0.index) < board.footprints.count && !board.footprints[Int($0.index)].back
        }

        if perform(.items(items), { board, doc in try board.flipItems(items, about: centre, in: doc) }) {
            showToast(toBack ? String(localized: "Moved to the back side") : String(localized: "Moved to the front side"))
        }
    }

    /// Mirrors the schematic group: vertical = top and bottom (KiCad's X), else left and right (Y).
    func mirrorGroup(vertical: Bool) {
        let items = groupItems

        guard isSchematicView, !items.isEmpty else { return }

        performSchematic(.items(items)) { board, doc in try board.schMirrorItems(items, vertical: vertical, in: doc) }
    }

    func deleteGroup() {
        let items = groupItems

        guard !items.isEmpty else { return }

        let deleted: Bool

        if isSchematicView {
            deleted = performSchematic(.none) { board, doc in try board.schDelete(items, in: doc) }
        } else {
            deleted = perform(.none) { board, doc in try board.deleteItems(items, in: doc) }
        }

        if deleted {
            multiSelection = []
            selection = nil
            showToast(String(localized: "\(items.count) items deleted"), offersUndo: true)
        }
    }

    private func groupBounds(_ items: [PickedItem]) -> BoardBounds? {
        guard let board else { return nil }

        var out: BoardBounds?

        for item in items {
            guard let b = board.bounds(of: item, wholeNet: false) else { continue }

            if let o = out {
                out = BoardBounds(minX: min(o.minX, b.minX), minY: min(o.minY, b.minY),
                                  maxX: max(o.maxX, b.maxX), maxY: max(o.maxY, b.maxY))
            } else {
                out = b
            }
        }

        return out
    }

    func focusOnGroup() {
        if let b = groupBounds(groupItems) {
            focus(on: b, minSize: 3, reserveRight: true)
        }
    }

    /// Copies the group as KiCad clipboard text, which KiCad can paste too.
    @discardableResult
    func copyGroup() -> Bool {
        let items = groupItems

        guard !items.isEmpty, let board else { return false }

        var text: String?

        if isSchematicView, let schDocument, let b = groupBounds(items) {
            text = board.schCopy(items, reference: snapGroup(SIMD2(b.midX, (b.minY + b.maxY) / 2)), in: schDocument)
        } else if let document, let centre = board.selectionCentre(items) {
            text = board.copy(items, reference: snapGroup(centre), in: document)
        }

        guard let text, !text.isEmpty else {
            showToast(String(localized: "These items cannot be copied."), isError: true)
            return false
        }

        UIPasteboard.general.string = text
        showToast(String(localized: "\(items.count) items copied"))
        return true
    }

    func cutGroup() {
        if copyGroup() {
            deleteGroup()
        }
    }

    /// Pastes KiCad clipboard text at the last tapped point (else the middle of the board); the pasted items become the group.
    func pasteClipboard() {
        guard editMode, canEdit, let board else { return }

        let text = UIPasteboard.general.string ?? ""
        let kind = LoadedBoard.clipboardKind(text)
        let fits = isSchematicView ? kind == Int32(KP_CLIP_SCHEMATIC)
                                   : kind == Int32(KP_CLIP_BOARD) || kind == Int32(KP_CLIP_FOOTPRINT)

        guard fits else {
            showToast(isSchematicView ? String(localized: "The clipboard holds no schematic items.")
                                      : String(localized: "The clipboard holds no board items."), isError: true)
            return
        }

        let b = board.bounds
        let at = snapGroup(lastTapPoint ?? SIMD2(b.midX, (b.minY + b.maxY) / 2))
        var first = -1

        let pasted: Bool

        if isSchematicView {
            pasted = performSchematic(.none) { board, doc in first = try board.schPaste(text, at: at, in: doc) }
        } else {
            pasted = perform(.none) { board, doc in first = try board.paste(text, at: at, in: doc) }
        }

        if pasted && first >= 0 {
            pendingGroupSince = first
        }
    }

    /// The group after a rebuild: the same items, or the pasted ones.
    func restoreGroup(_ items: [PickedItem], on loaded: LoadedBoard) {
        if let since = pendingGroupSince {
            pendingGroupSince = nil
            setGroup(loaded.items(since: since))
            return
        }

        if items.count >= 2 {
            multiSelection = items
            selection = nil
        } else {
            multiSelection = []
        }
    }

    // MARK: Cross-probing: the same part in the schematic, on the board and in 3D

    private func crossSource(explicit: Bool) -> CrossSource? {
        guard let board else { return nil }

        let items = multiSelection.isEmpty ? (selection.map { [$0.item] } ?? []) : multiSelection

        guard !items.isEmpty else { return nil }

        return CrossSource(items: items, fromSchematic: board.isSchematic, sheet: board.sheetIndex, explicit: explicit)
    }

    /// Whether the selection has a part to show in the other view ("Show on board" / "Show in schematic").
    var canShowInOtherView: Bool {
        guard canSwitchView else { return false }

        let items = multiSelection.isEmpty ? (selection.map { [$0.item] } ?? []) : multiSelection
        return items.contains { item in
            item.itemType == .footprint || item.itemType == .schSymbol ||
                (item.itemType == .schPin && item.footprint >= 0) || (!isSchematicView && item.footprint >= 0)
        }
    }

    /// "Show on board" / "Show in schematic": the other view with the same part selected.
    func showInOtherView() {
        guard canShowInOtherView else { return }

        nextCrossExplicit = true
        switchView()
        nextCrossExplicit = false
    }

    /// Remembers the selection before switchView changes the view.
    func noteCrossProbe() {
        pendingCross = crossSource(explicit: nextCrossExplicit)
    }

    func dropCrossProbe() {
        pendingCross = nil
    }

    /// Selects in the view just shown what was selected in the other one.
    func applyCrossProbe() {
        guard let source = pendingCross else { return }

        pendingCross = nil

        guard let board, let other = parkedView?.board, board.isSchematic != source.fromSchematic else { return }

        if !board.isSchematic {
            var footprints: [Int] = []

            for item in source.items {
                let symbol: Int32? = item.itemType == .schSymbol ? item.index
                    : (item.itemType == .schPin && item.footprint >= 0 ? item.footprint : nil)

                if let symbol, let fp = board.crossFootprint(schematic: other, sheet: source.sheet, symbol: Int(symbol)),
                   fp < board.footprints.count, !footprints.contains(fp) {
                    footprints.append(fp)
                }
            }

            guard !footprints.isEmpty else {
                if source.explicit {
                    showToast(String(localized: "No matching part in the other view."), isError: true)
                }
                return
            }

            setGroup(footprints.map { .footprint(Int32($0)) })

            if footprints.count == 1 {
                focusOnSelection()
            } else {
                focusOnGroup()
            }
            return
        }

        var symbols: [(sheet: Int, symbol: Int)] = []

        for item in source.items {
            let fp: Int32? = item.itemType == .footprint ? item.index : (item.footprint >= 0 ? item.footprint : nil)

            guard let fp else { continue }

            for s in other.crossSymbols(schematic: board, footprint: Int(fp))
                where !symbols.contains(where: { $0.sheet == s.sheet && $0.symbol == s.symbol }) {
                symbols.append(s)
            }
        }

        guard let firstSymbol = symbols.first else {
            if source.explicit {
                showToast(String(localized: "No matching part in the other view."), isError: true)
            }
            return
        }

        let sheet = symbols.contains { $0.sheet == board.sheetIndex } ? board.sheetIndex : firstSymbol.sheet
        let here = symbols.filter { $0.sheet == sheet }.map { $0.symbol }

        if sheet == board.sheetIndex {
            setGroup(here.map { .symbol(Int32($0)) })

            if here.count == 1 {
                focusOnSelection()
            } else {
                focusOnGroup()
            }
        } else {
            openSheet(sheet, then: .selectSymbol(here[0]))
        }
    }

    /// Footprints whose 3D parts are highlighted: the selection and the group.
    var selectedFootprints: [Int32] {
        guard !isSchematicView else { return [] }

        let items = multiSelection.isEmpty ? (selection.map { [$0.item] } ?? []) : multiSelection
        var out: [Int32] = []

        for item in items {
            let fp = item.itemType == .footprint ? item.index : item.footprint

            if fp >= 0 && !out.contains(fp) {
                out.append(fp)
            }
        }

        return out
    }

    /// A tap in the 3D view: the part's footprint becomes the selection (-1 clears it).
    func pick3D(_ footprint: Int) {
        guard let board, footprint >= 0, footprint < board.footprints.count else {
            multiSelection = []
            selection = nil
            return
        }

        let item = PickedItem.footprint(Int32(footprint))
        multiSelection = []
        select(item, candidates: [item], tapPoint: nil)
        highlightWholeNet = false
    }

    /// CI screenshot: several footprints taken with a left-to-right rectangle, which stays on screen.
    func runMultiSelectDemo(target: Int) {
        guard let board else { return }

        editMode = true
        setSelectTool(true)

        guard let b = board.bounds(of: .footprint(Int32(target)), wholeNet: false) else { return }

        let rect = SelectRect(start: SIMD2(b.minX - 12, b.minY - 8), end: SIMD2(b.maxX + 12, b.maxY + 8))
        let found = board.pickRect(from: rect.start, to: rect.end, inside: true, visible: visibilityBytes(),
                                   hiddenKinds: hiddenKindMask(), flipped: flipped)
        setGroup(found)
        selectRect = rect
        focus(on: BoardBounds(minX: rect.start.x, minY: rect.start.y, maxX: rect.end.x, maxY: rect.end.y), minSize: 30,
              reserveRight: true)
    }

    /// CI screenshot: board in edit mode with a text selected and its properties sheet open.
    func runTextPropsDemo() {
        guard let board, let document else { return }

        editMode = true
        let count = board.drawingCount(.text)
        var chosen: PickedItem?
        var fallback: PickedItem?

        for i in 0..<count {
            let candidate = PickedItem(type: ItemType.text.rawValue, index: Int32(i))
            guard let props = board.textProps(of: candidate, in: document) else { continue }
            if props.role == .board {
                chosen = candidate
                break
            }
            if fallback == nil {
                fallback = candidate
            }
        }

        guard let item = chosen ?? fallback else { return }
        select(item, candidates: [item], tapPoint: nil)
        if let bounds = board.bounds(of: item, wholeNet: false) {
            focus(on: bounds, minSize: 18, reserveRight: true)
        }
        openTextProperties()
    }

    /// CI screenshot: polygon shape drawing tool active with three points set.
    func runDrawShapeDemo() {
        guard let board else { return }

        editMode = true
        startShapeDrawTool(.polygon)
        let b = board.bounds
        let cx = b.midX
        let cy = (b.minY + b.maxY) / 2
        let pts = [
            SIMD2<Double>(cx - 10, cy - 6),
            SIMD2<Double>(cx + 10, cy - 6),
            SIMD2<Double>(cx + 4, cy + 8),
        ]
        for p in pts {
            addShapePoint(p)
        }
        focus(on: BoardBounds(minX: cx - 18, minY: cy - 14, maxX: cx + 18, maxY: cy + 16), minSize: 30)
    }

    /// CI screenshot: Board setup sheet on constraints or net classes page (seeds "Power" if no .kicad_pro).
    func runBoardSetupDemo(page: BoardSetupPage) {
        guard canOpenBoardSetup else { return }
        boardSetupSeedPower = (projectRules == nil)
        boardSetupPage = page
        showBoardSetup = true
    }
}
