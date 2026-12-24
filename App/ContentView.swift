// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import SwiftUI
import UniformTypeIdentifiers

private struct CanvasFrameKey: PreferenceKey {
    static let defaultValue: CGRect = .zero
    static func reduce(value: inout CGRect, nextValue: () -> CGRect) {
        let next = nextValue()
        if next != .zero {
            value = next
        }
    }
}

private struct TopBarMaxYKey: PreferenceKey {
    static let defaultValue: CGFloat = 0
    static func reduce(value: inout CGFloat, nextValue: () -> CGFloat) {
        value = max(value, nextValue())
    }
}

private struct HintPillMinYKey: PreferenceKey {
    static let defaultValue: CGFloat = 0
    static func reduce(value: inout CGFloat, nextValue: () -> CGFloat) {
        let next = nextValue()
        if next > 0 {
            value = value > 0 ? min(value, next) : next
        }
    }
}

struct ContentView: View {
    @EnvironmentObject private var store: BoardStore
    @EnvironmentObject private var licence: LicenseStore
    @EnvironmentObject private var locations: LocationStore
    @Environment(\.scenePhase) private var scenePhase
    @State private var showImporter = false
    @State private var showLocations = false
    @State private var showLayers = false
    @State private var showInfo = false
    @State private var showHelp = false
    @State private var showCalculators = false
    @State private var showSearch = false
    @State private var showImpedance = false
    @State private var showLengthRules = false
    @State private var showAntenna = false
    /// Keeps the antenna and its result while its sheet is closed.
    @StateObject private var antenna = AntennaModel()
    @State private var antennaFootprint: Data?
    @State private var showPicture = false
    /// Keeps the voltage drop on the board while its sheet is closed.
    @StateObject private var flow = FlowModel()
    @State private var showFlow = false
    @State private var pictureFootprint: Data?
    @State private var showPro = false
    @State private var showPartMaker = false
    @State private var canvasFrame: CGRect = .zero
    @State private var topBarMaxY: CGFloat = 0
    @Environment(\.horizontalSizeClass) private var widthClass
    @Environment(\.colorScheme) private var colorScheme

    /// An iPhone upright: the top bar has room for seven buttons, the others are in the More menu only.
    private var isNarrow: Bool { widthClass == .compact }
    @State private var hintPillMinY: CGFloat = 0

    private var fitTopInset: CGFloat {
        guard !store.isFullScreen, topBarMaxY > 0, canvasFrame.height > 0 else { return 0 }
        return max(0, topBarMaxY - canvasFrame.minY)
    }

    private var fitBottomInset: CGFloat {
        guard !store.isFullScreen, !store.show3D, hintPillMinY > 0, canvasFrame.height > 0 else { return 0 }
        return max(0, canvasFrame.maxY - hintPillMinY)
    }

    var body: some View {
        NavigationStack {
            ZStack(alignment: .bottomLeading) {
                if store.board != nil {
                    BoardCanvas(board: store.board,
                                visibleSlots: store.visibleSlots,
                                hiddenKinds: store.hiddenKinds,
                                flipped: store.flipped,
                                fitToken: store.fitToken,
                                highlight: store.highlight,
                                measureA: store.measureA,
                                measureB: store.measureB,
                                focus: store.focusRequest,
                                dragPreview: store.dragPreview,
                                onTap: { point, tolerance in
                                    store.handleTap(at: point, tolerance: tolerance)
                                },
                                onDragBegin: { point, tolerance in
                                    store.dragCanBegin(at: point, tolerance: tolerance)
                                },
                                onDragSnap: { raw in
                                    store.dragSnapped(raw)
                                },
                                onDragEnd: { raw in
                                    store.dragEnded(raw)
                                },
                                route: store.routeToolConfig,
                                routeBuilder: { points, tolerance, snap in
                                    store.buildRoute(points, tolerance: tolerance, snapRadius: snap)
                                },
                                onRouteFinished: { route in
                                    store.finishRoute(route)
                                },
                                onPencil: {
                                    store.pencilSeen()
                                },
                                drcMarkers: store.isSchematicView ? store.ercMarkers : store.drcMarkers,
                                drcFocus: store.isSchematicView ? store.ercFocusPosition : store.drcFocusPosition,
                                demoStroke: store.demoStroke,
                                zonePolygon: store.zonePreviewPoints,
                                zoneColor: store.zonePreviewColor,
                                tune: store.tuneOverlay,
                                flow: flow.isShown(on: store.board) ? flow.overlay : nil,
                                fitTopInset: fitTopInset,
                                fitBottomInset: fitBottomInset,
                                schematicWire: store.schematicWireToolConfig,
                                schematicWireBuilder: { points, snap in
                                    store.buildSchematicWire(points, snapRadius: snap)
                                },
                                onSchematicWireFinished: { preview in
                                    store.finishSchematicWire(preview)
                                },
                                pendingSchematicWire: store.pendingSchWire,
                                selectRect: store.selectRect)
                        .ignoresSafeArea()
                        .overlay(
                            GeometryReader { proxy in
                                Color.clear.preference(key: CanvasFrameKey.self,
                                                       value: proxy.frame(in: .global))
                            }
                            .ignoresSafeArea()
                            .allowsHitTesting(false)
                        )

                    if store.show3D, let board = store.board {
                        Board3DScreen(board: board)
                    } else if !store.isFullScreen {
                        statusBar
                    }

                    // on an iPhone the card and the bar of the tuner would cover the meanders between them
                    if let selection = store.selection, !store.measureMode, !isNarrow || store.activeTune == nil,
                       !store.show3D || selection.item.itemType == .footprint {
                        SelectionCard(selection: selection)
                            .padding(12)
                            .frame(maxWidth: .infinity, maxHeight: .infinity,
                                   alignment: store.show3D ? .topTrailing : .bottomTrailing)
                            .padding(.top, store.show3D ? 64 : 0)
                            .transition(.move(edge: .trailing).combined(with: .opacity))
                    }

                    if let board = store.board, !board.isFabrication, board.isBlank, !store.isLoading {
                        BlankHint()
                            .frame(maxWidth: .infinity, maxHeight: .infinity)
                    }

                    if store.isGroup, !store.measureMode, !store.show3D {
                        GroupCard()
                            .padding(12)
                            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottomTrailing)
                            .transition(.move(edge: .trailing).combined(with: .opacity))
                    }

                    if let toast = store.toast {
                        ToastView(toast: toast)
                            .padding(.bottom, 56)
                            .padding(.horizontal, 16)
                            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottom)
                            .transition(.move(edge: .bottom).combined(with: .opacity))
                    }

                    if !store.isFullScreen {
                        VStack(spacing: 8) {
                            floatingTopBar
                                .background(
                                    GeometryReader { proxy in
                                        Color.clear.preference(key: TopBarMaxYKey.self,
                                                               value: proxy.frame(in: .global).maxY)
                                    }
                                )
                                .zIndex(4)

                            flowBar

                            if store.measureMode && !store.show3D {
                                MeasureBar()
                                    .zIndex(3)
                            }

                            if store.editMode && !store.show3D {
                                VStack(spacing: 6) {
                                    if store.isSchematicView {
                                        SchematicEditBar()
                                            .zIndex(3)
                                    } else {
                                        EditBar()
                                            .zIndex(3)
                                    }

                                    if store.drawTool {
                                        RouteToolBar()
                                            .zIndex(2)
                                            .transition(.move(edge: .top).combined(with: .opacity))
                                    }

                                    if let tune = store.activeTune {
                                        TuneBar(session: tune)
                                            .id(tune.item)
                                            .zIndex(2)
                                            .transition(.move(edge: .top).combined(with: .opacity))
                                    }

                                    if store.zoneDrawTool {
                                        ZoneDrawBar()
                                            .zIndex(1)
                                            .transition(.move(edge: .top).combined(with: .opacity))
                                    }

                                    if store.shapeDrawTool != nil {
                                        ShapeDrawBar()
                                            .zIndex(1)
                                            .transition(.move(edge: .top).combined(with: .opacity))
                                    }

                                    if store.zoneFillRunning {
                                        ZoneFillProgressBar()
                                            .transition(.move(edge: .top).combined(with: .opacity))
                                    }
                                }
                                .erased()
                                .zIndex(3)
                                .transition(.move(edge: .top).combined(with: .opacity))
                            } else if store.zoneFillRunning && !store.show3D {
                                ZoneFillProgressBar()
                                    .zIndex(2)
                                    .transition(.move(edge: .top).combined(with: .opacity))
                            }
                        }
                        .padding(.top, 12)
                        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
                        .erased()
                        .zIndex(5)
                    } else {
                        NamedIconButton(String(localized: "Exit full screen"),
                                        systemImage: "arrow.down.right.and.arrow.up.left",
                                        bubbleAlignment: .trailing) {
                            store.exitFullScreen()
                        }
                        .font(.body)
                        .imageScale(.large)
                        .floatingBarSurface(in: Circle())
                        .padding(12)
                        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topTrailing)
                        .zIndex(5)
                    }
                } else {
                    WelcomeView(openFile: { showImporter = true }, newProject: { store.showNewProject = true },
                                openLocations: { showLocations = true }, openCalculators: { showCalculators = true })
                }

                if store.isLoading {
                    loadingOverlay
                }
            }
            // every .erased() here keeps the app from ending at its start on an iPhone (ErasedView.swift)
            .erased()
            .environment(\.canvasScheme, canvasScheme)
            .onPreferenceChange(CanvasFrameKey.self) { frame in
                if abs(frame.minY - canvasFrame.minY) > 0.5 || abs(frame.maxY - canvasFrame.maxY) > 0.5 {
                    canvasFrame = frame
                }
            }
            .onPreferenceChange(TopBarMaxYKey.self) { value in
                if abs(value - topBarMaxY) > 0.5 {
                    topBarMaxY = value
                }
            }
            .onPreferenceChange(HintPillMinYKey.self) { value in
                if abs(value - hintPillMinY) > 0.5 {
                    hintPillMinY = value
                }
            }
            .animation(.easeOut(duration: 0.2), value: store.selection?.item)
            .animation(.easeOut(duration: 0.2), value: store.editMode)
            .animation(.easeOut(duration: 0.2), value: store.drawTool)
            .animation(.easeOut(duration: 0.2), value: store.schWireTool)
            .animation(.easeOut(duration: 0.2), value: store.schPlaceTool)
            .animation(.easeOut(duration: 0.2), value: store.zoneDrawTool)
            .animation(.easeOut(duration: 0.2), value: store.activeTune != nil)
            .animation(.easeOut(duration: 0.2), value: store.zoneFillRunning)
            .animation(.easeOut(duration: 0.2), value: store.toast)
            .animation(.easeOut(duration: 0.2), value: store.isFullScreen)
            .erased()
            .navigationTitle(title)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar(store.board != nil ? .hidden : .visible, for: .navigationBar)
            .toolbar { toolbarContent }
            .statusBarHidden(store.isFullScreen)
            .persistentSystemOverlays(store.isFullScreen ? .hidden : .automatic)
            .erased()
            .fileImporter(isPresented: $showImporter,
                          allowedContentTypes: [.netloomProject, .kicadPCB, .kicadSchematic, .eagleBoard, .eagleSchematic, .zip, .folder, .data],
                          allowsMultipleSelection: true) { result in
                switch result {
                case .success(let urls):
                    locations.notePicked(urls)
                    store.open(urls: urls)
                case .failure(let error):
                    store.errorMessage = error.localizedDescription
                }
            }
            .sheet(isPresented: $showLocations) {
                LocationsSheet()
                    .environmentObject(store)
                    .environmentObject(locations)
            }
            .sheet(isPresented: $showInfo) {
                if let board = store.board {
                    BoardInfoView(board: board)
                }
            }
            .sheet(isPresented: $showHelp) {
                HelpView()
            }
            .sheet(isPresented: $showCalculators) {
                CalculatorsSheet()
            }
            .sheet(isPresented: $showPro) {
                ProSheet()
                    .environmentObject(licence)
            }
            .erased()
            .sheet(isPresented: $showSearch) {
                SearchView()
                    .environmentObject(store)
            }
            .sheet(isPresented: $showImpedance) {
                ImpedanceSheet()
                    .environmentObject(store)
            }
            .sheet(isPresented: $showAntenna, onDismiss: {
                // the editor can only come up when the sheet has gone
                if let text = antennaFootprint {
                    antennaFootprint = nil
                    store.partRequest = PartEditRequest(kind: .footprint, text: text, name: "")
                }
            }) {
                AntennaSheet(model: antenna) { antennaFootprint = $0 }
                    .environmentObject(store)
            }
            .sheet(isPresented: $showPicture, onDismiss: {
                if let text = pictureFootprint {
                    pictureFootprint = nil
                    store.partRequest = PartEditRequest(kind: .footprint, text: text, name: "")
                }
            }) {
                PictureSheet { pictureFootprint = $0 }
                    .environmentObject(store)
            }
            .erased()
            .sheet(isPresented: $showLengthRules) {
                LengthRulesSheet()
                    .environmentObject(store)
            }
            .sheet(isPresented: $showFlow) {
                FlowSheet(model: flow)
                    .environmentObject(store)
            }
            .sheet(isPresented: $store.showBoardSetup) {
                BoardSetupSheet()
                    .environmentObject(store)
            }
            .sheet(isPresented: $store.showDRC) {
                DRCView()
                    .environmentObject(store)
            }
            .sheet(isPresented: $store.showERC) {
                ERCView()
                    .environmentObject(store)
            }
            .sheet(isPresented: $store.showFab) {
                FabView()
                    .environmentObject(store)
            }
            .sheet(isPresented: $store.showPdf) {
                PdfSheet()
                    .environmentObject(store)
            }
            .erased()
            .sheet(isPresented: $store.showBom) {
                BomSheet()
                    .environmentObject(store)
            }
            .sheet(isPresented: $store.showPageSettings) {
                PageSettingsSheet()
                    .environmentObject(store)
            }
            .sheet(isPresented: $store.showProjectFile) {
                ProjectFileSheet()
                    .environmentObject(store)
                    .environmentObject(locations)
            }
            .sheet(isPresented: $store.showStep) {
                StepSheet()
                    .environmentObject(store)
            }
            .sheet(isPresented: $store.showNewProject) {
                NewProjectSheet()
                    .environmentObject(store)
            }
            .erased()
            .fullScreenCover(item: $store.partRequest) { request in
                PartEditorView(request: request)
                    .environmentObject(store)
            }
            .sheet(isPresented: $showPartMaker) {
                PartMakerSheet()
                    .environmentObject(licence)
            }
            .sheet(isPresented: $store.showOutline) {
                OutlineSheet()
                    .environmentObject(store)
                    .presentationDetents([.medium, .large])
                    .opaquePresentation()
            }
            .sheet(isPresented: $store.showLibrary) {
                FootprintBrowserSheet()
                    .environmentObject(store)
            }
            .erased()
            .sheet(isPresented: $store.showSymbols) {
                SymbolBrowserSheet()
                    .environmentObject(store)
            }
            .sheet(isPresented: $store.annotateSheetShown) {
                AnnotateSchematicSheet()
                    .environmentObject(store)
                    .presentationDetents([.medium])
                    .opaquePresentation()
            }
            .sheet(isPresented: $store.showPcbUpdate) {
                PcbUpdateSheet()
                    .environmentObject(store)
            }
            .sheet(item: $store.activeSheet, onDismiss: {
                store.zoneSheetMode = nil
                store.textSheetMode = nil
                store.shapeSheetState = nil
                store.clearPendingLabel()
            }) { sheet in
                Group {
                    switch sheet {
                    case .fields:
                        FieldEditSheet()
                            .presentationDetents([.medium, .large])
                            .opaquePresentation()
                    case .trackWidth:
                        TrackWidthSheet()
                            .presentationDetents([.medium, .large])
                            .opaquePresentation()
                    case .via:
                        ViaSheet()
                            .presentationDetents([.medium, .large])
                            .opaquePresentation()
                    case .zoneProperties:
                        ZonePropertiesSheet()
                    case .textProperties:
                        TextPropertiesSheet()
                    case .shapeProperties:
                        ShapePropertiesSheet()
                            .presentationDetents([.medium, .large])
                            .opaquePresentation()
                    case .schLabel:
                        SchematicLabelSheet()
                            .presentationDetents([.medium])
                            .opaquePresentation()
                    case .schSheet:
                        NewSheetSheet()
                            .presentationDetents([.medium])
                            .opaquePresentation()
                    case .schRename:
                        RenameSchematicItemSheet()
                            .presentationDetents([.medium])
                            .opaquePresentation()
                    case .schBusNets:
                        BusNetsSheet()
                            .presentationDetents([.medium, .large])
                            .opaquePresentation()
                    }
                }
                .environmentObject(store)
            }
            .erased()
            .fileSaver(isPresented: $store.showExporter, name: { store.documentName + ".kicad_pcb" },
                       data: { store.exportData }) { result in
                if case .success(let saved) = result, let url = saved.url {
                    locations.notePicked([url])
                }

                store.exportFinished(result)
            }
            // here and not at the edit bar: leaving a schematic asks for it too, when that bar is gone
            .fileSaver(isPresented: $store.showSchematicExporter, job: { store.schematicExport }) { result in
                store.schematicExportFinished(result)
            }
            .confirmationDialog("You have unsaved changes",
                                isPresented: Binding(get: { store.pendingAction != nil },
                                                     set: { if !$0 { store.pendingAction = nil } }),
                                titleVisibility: .visible) {
                Button("Save") { store.saveAndContinue() } // without a file to write to, it asks for one first
                Button("Continue without saving", role: .destructive) { store.discardAndContinue() }
                Button("Cancel", role: .cancel) { store.pendingAction = nil }
            } message: {
                Text("\(store.documentName) has unsaved edits.")
            }
            .confirmationDialog("Changed outside Netloom",
                                isPresented: Binding(get: { store.externalChange != nil },
                                                     set: { if !$0 { store.dismissExternalChange() } }),
                                titleVisibility: .visible,
                                presenting: store.externalChange) { change in
                if change.whileSaving {
                    Button("Replace the other version", role: .destructive) { store.overwriteExternalChange() }
                    Button("Save as…") { store.saveAsInsteadOfOverwriting() }
                    Button("Cancel", role: .cancel) {}
                } else {
                    if store.unsavedEdits {
                        Button("Reload and drop my edits", role: .destructive) { store.reloadExternalChange() }
                    } else {
                        Button("Reload") { store.reloadExternalChange() }
                    }

                    Button("Keep my version", role: .cancel) {}
                }
            } message: { change in
                if change.whileSaving {
                    Text("\(change.names) was changed in another app or on another device after you opened it. Saving here would replace that version.")
                } else {
                    Text("\(change.names) was changed in another app or on another device, for example through iCloud Drive or OneDrive.")
                }
            }
            .erased()
            .onChange(of: scenePhase) { phase in
                if phase == .active {
                    store.checkExternalChanges()
                } else {
                    store.recovery.keepNow()
                }
            }
            .task {
                store.lookForRecovery()
                store.handleLaunchArguments()
                licence.start()

                // -NetloomPanel pro (CI screenshot): the Pro sheet over the welcome screen
                if licence.featureEnabled, UserDefaults.standard.string(forKey: "NetloomPanel") == "pro" {
                    try? await Task.sleep(nanoseconds: 1_000_000_000)
                    showPro = true
                }

                // -NetloomFootprint | -NetloomSymbol "Library:Name" (CI screenshots, with -NetloomPartDemo)
                for (key, kind) in [("NetloomFootprint", PartKind.footprint), ("NetloomSymbol", PartKind.symbol)] {
                    if let id = UserDefaults.standard.string(forKey: key) {
                        try? await Task.sleep(nanoseconds: 1_000_000_000)
                        store.openLibraryPart(kind, id: id)
                    }
                }

                // -NetloomPanel locations | location (CI screenshots, with -NetloomDemoLocation YES)
                if let panel = UserDefaults.standard.string(forKey: "NetloomPanel"), panel == "locations" || panel == "location" {
                    try? await Task.sleep(nanoseconds: 1_000_000_000)
                    showLocations = true
                }

                // -NetloomPanel calculators (CI screenshots, with -NetloomCalculator track)
                if UserDefaults.standard.string(forKey: "NetloomPanel") == "calculators" {
                    try? await Task.sleep(nanoseconds: 1_000_000_000)
                    showCalculators = true
                }
            }
            .onChange(of: store.autoPanel) { panel in
                guard let panel else { return }
                store.autoPanel = nil

                // let the first frame render before presenting
                DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) {
                    if panel == "info" {
                        showInfo = true
                    } else if panel == "layers" {
                        showLayers = true
                    } else if panel == "search" {
                        showSearch = true
                    } else if panel == "fields" {
                        store.activeSheet = .fields
                    } else if panel == "help" {
                        showHelp = true
                    } else if panel == "library" {
                        store.showLibrary = true
                    } else if panel == "newpart" {
                        showPartMaker = true
                    } else if panel == "impedance" {
                        showImpedance = true
                    } else if panel == "lengthrules" {
                        showLengthRules = true
                    } else if panel == "antenna" {
                        showAntenna = true
                    } else if panel == "picture" {
                        showPicture = true
                    } else if panel == "voltagedrop" {
                        showFlow = true
                    } else if panel == "boardsetup" {
                        store.openBoardSetup()
                    } else if panel == "zoneproperties" {
                        store.openFirstEditableZoneProperties()
                    }
                }
            }
            .alert("The file could not be opened",
                   isPresented: Binding(get: { store.errorMessage != nil },
                                        set: { if !$0 { store.errorMessage = nil } })) {
                Button("OK", role: .cancel) {}
            } message: {
                Text(store.errorMessage ?? "")
            }
        }
    }

    private var title: String {
        guard let board = store.board else { return "Netloom" }

        if board.isSchematic, let sheet = board.currentSheet, sheet.id != 0 {
            return "\(board.name) › \(sheet.title)"
        }

        return store.docState.modified ? "\(board.name) •" : board.name
    }

    // MARK: - Toolbar

    /// Single buttons on the start screen, a menu once a board is open.
    @ViewBuilder
    private var fileButtons: some View {
        Button {
            showImporter = true
        } label: {
            Label("Open", systemImage: "folder")
        }

        Button {
            showLocations = true
        } label: {
            Label("Projects and locations", systemImage: "externaldrive.badge.icloud")
        }

        Menu {
            ForEach(store.samples) { sample in
                Button(sample.title) { store.openSample(sample) }
            }
        } label: {
            Label("Samples", systemImage: "square.grid.2x2")
        }

        Button {
            store.showNewProject = true
        } label: {
            Label("New project", systemImage: "doc.badge.plus")
        }

        if store.canMakeProjectFile {
            Button {
                store.showProjectFile = true
            } label: {
                Label("Project in one file", systemImage: "doc.zipper")
            }
        }

        Menu {
            Button {
                showPartMaker = true
            } label: {
                Label("From package dimensions", systemImage: "cpu")
            }

            Button {
                store.newPart(.footprint)
            } label: {
                Label("Empty footprint", systemImage: "smallcircle.filled.circle")
            }

            Button {
                store.newPart(.symbol)
            } label: {
                Label("Empty symbol", systemImage: "square.and.pencil")
            }

            Button {
                showAntenna = true
            } label: {
                Label("Antenna", systemImage: "antenna.radiowaves.left.and.right")
            }

            Button {
                showPicture = true
            } label: {
                Label("Picture", systemImage: "photo")
            }
        } label: {
            Label("New part", systemImage: "cpu")
        }
    }

    /// System navigation toolbar shown on the start screen (hidden once a board is open).
    @ToolbarContentBuilder
    private var toolbarContent: some ToolbarContent {
        ToolbarItemGroup(placement: .navigationBarLeading) {
            if store.board == nil {
                fileButtons
            }
        }

        ToolbarItemGroup(placement: .navigationBarTrailing) {
            if store.board == nil {
                if licence.featureEnabled {
                    Button {
                        showPro = true
                    } label: {
                        Label("Netloom Pro", systemImage: "star.circle")
                    }
                }

                Button {
                    showHelp = true
                } label: {
                    Label("Help", systemImage: "questionmark.circle")
                }
            }
        }
    }

    /// The colours of the voltage drop, while its map is on the board.
    @ViewBuilder
    private var flowBar: some View {
        if let result = flow.result, flow.isShown(on: store.board), !store.show3D {
            FlowBar(model: flow, result: result) { showFlow = true }
                .background(
                    // a new map: the board makes room for its bar
                    GeometryReader { proxy in
                        Color.clear.preference(key: TopBarMaxYKey.self, value: proxy.frame(in: .global).maxY)
                    }
                )
                .zIndex(2)
                .transition(.move(edge: .top).combined(with: .opacity))
        }
    }

    /// Floating capsule bar shown over the board or schematic when not in full screen.
    private var floatingTopBar: some View {
        HStack(spacing: 2) {
            NamedIconButton(String(localized: "Start screen"),
                            systemImage: "chevron.backward",
                            bubbleAlignment: .leading) {
                store.close()
            }
            .disabled(store.isLoading)

            Text(title)
                .font(.headline)
                .lineLimit(1)
                .truncationMode(.tail)
                .padding(.horizontal, 4)
                .layoutPriority(1) // before the empty space behind it, which a telephone has little of

            if store.project?.hasBoard == true && store.project?.hasSchematic == true {
                NamedIconButton(store.isSchematicView ? String(localized: "Board") : String(localized: "Schematic"),
                                systemImage: store.isSchematicView ? "cpu" : "flowchart") {
                    store.switchView()
                }
                .disabled(!store.canSwitchView)
            }

            if let board = store.board, board.isSchematic, board.sheets.count > 1 {
                sheetMenu(board)
            }

            Spacer(minLength: 8)

            if store.canUpdatePcb, !isNarrow {
                NamedIconButton(String(localized: "Update PCB from schematic"),
                                systemImage: "arrow.triangle.2.circlepath") {
                    store.updatePcb()
                }
                .disabled(!store.isSchematicView && !store.canEdit)
            }

            if !store.isViewOnly || store.canEditSchematic {
                NamedIconButton(store.editMode ? String(localized: "Finish editing") : String(localized: "Edit"),
                                systemImage: store.editMode ? "pencil.circle.fill" : "pencil.circle",
                                isActive: store.editMode) {
                    store.editMode.toggle()
                }
            }

            NamedIconButton(String(localized: "Layers"),
                            systemImage: "square.3.layers.3d") {
                showLayers = true
            }
            .popover(isPresented: $showLayers) {
                LayerPanel()
                    .environmentObject(store)
                    .frame(minWidth: 340, idealWidth: 360, minHeight: 520, idealHeight: 700)
                    .environment(\.colorScheme, colorScheme) // not the one of the bar
                    .opaquePresentation()
            }

            NamedIconButton(String(localized: "Search"),
                            systemImage: "magnifyingglass") {
                showSearch = true
            }

            if !isNarrow {
                NamedIconButton(String(localized: "Full screen"),
                                systemImage: "arrow.up.left.and.arrow.down.right") {
                    store.toggleFullScreen()
                }
            }

            moreMenu
        }
        .font(.body)
        .imageScale(.large)
        .padding(.horizontal, 8)
        .padding(.vertical, 4)
        .floatingBarSurface()
        .padding(.horizontal, isNarrow ? 8 : 12)
    }

    /// Overflow menu grouping file, view, tools, Pro and help actions.
    private var moreMenu: some View {
        Menu {
            Section("File") {
                fileButtons
            }

            Section("View") {
                if !store.isSchematicView {
                    if store.canShow3D {
                        Button {
                            store.setView3D(!store.show3D)
                        } label: {
                            Label("3D view", systemImage: store.show3D ? "cube.fill" : "cube")
                        }
                    }

                    Button {
                        store.flipped.toggle()
                    } label: {
                        Label(store.flipped ? "View from top" as LocalizedStringKey : "View from bottom",
                              systemImage: store.flipped ? "arrow.up.square" : "arrow.down.square")
                    }
                }

                Button {
                    store.requestFit()
                } label: {
                    Label("Fit", systemImage: "viewfinder")
                }

                Button {
                    showInfo = true
                } label: {
                    Label("Info", systemImage: "info.circle")
                }

                Button {
                    store.toggleFullScreen()
                } label: {
                    Label("Full screen", systemImage: "arrow.up.left.and.arrow.down.right")
                }
            }

            Section("Tools") {
                if store.canUpdatePcb, isNarrow {
                    Button {
                        store.updatePcb()
                    } label: {
                        Label("Update PCB from schematic", systemImage: "arrow.triangle.2.circlepath")
                    }
                    .disabled(!store.isSchematicView && !store.canEdit)
                }

                if !store.isViewOnly {
                    Button {
                        store.showDRC = true
                    } label: {
                        Label("Design check", systemImage: store.drcMarkers.isEmpty ? "checkmark.shield" : "exclamationmark.shield")
                    }

                    Button {
                        store.showFab = true
                    } label: {
                        Label("Fabrication files", systemImage: "shippingbox")
                    }
                }

                if store.canMakePdf {
                    Button {
                        store.showPdf = true
                    } label: {
                        Label("PDF output", systemImage: "doc.richtext")
                    }
                }

                if store.canMakeStep {
                    Button {
                        store.showStep = true
                    } label: {
                        Label("3D model (STEP)", systemImage: "cube.transparent")
                    }
                }

                if store.isSchematicView {
                    Button {
                        store.showERC = true
                    } label: {
                        Label("Electrical Rules Check", systemImage: store.hasErcMarkers ? "exclamationmark.shield" : "checkmark.shield")
                    }

                    Button {
                        store.showBom = true
                    } label: {
                        Label("Bill of materials", systemImage: "list.number")
                    }
                }

                if store.canSetPage {
                    Button {
                        store.openPageSettings()
                    } label: {
                        Label("Page settings", systemImage: "doc.badge.gearshape")
                    }
                    .disabled(store.isRebuilding || store.isLoading)
                }

                if store.board?.isSchematic == false {
                    Button {
                        showImpedance = true
                    } label: {
                        Label("Impedance", systemImage: "waveform.path")
                    }

                    Button {
                        showLengthRules = true
                    } label: {
                        Label("Length limits", systemImage: "scribble")
                    }

                    Button {
                        showFlow = true
                    } label: {
                        Label("Voltage drop", systemImage: "bolt")
                    }

                    Button {
                        showAntenna = true
                    } label: {
                        Label("Antenna", systemImage: "antenna.radiowaves.left.and.right")
                    }

                    Button {
                        showPicture = true
                    } label: {
                        Label("Picture", systemImage: "photo")
                    }
                }

                Button {
                    showCalculators = true
                } label: {
                    Label("Calculators", systemImage: "function")
                }

                if store.canOpenBoardSetup {
                    Button {
                        store.openBoardSetup()
                    } label: {
                        Label("Board setup", systemImage: "list.bullet.rectangle")
                    }
                }

                Button {
                    store.measureMode.toggle()
                } label: {
                    Label("Measure", systemImage: store.measureMode ? "ruler.fill" : "ruler")
                }
            }

            Section {
                if licence.featureEnabled {
                    Button {
                        showPro = true
                    } label: {
                        Label("Netloom Pro", systemImage: "star.circle")
                    }
                }

                Button {
                    showHelp = true
                } label: {
                    Label("Help", systemImage: "questionmark.circle")
                }
            }
        } label: {
            Image(systemName: "ellipsis.circle")
                .foregroundStyle(Color.primary)
                .frame(width: 44, height: 44)
                .contentShape(Rectangle())
        }
        .hoverEffect()
        .help(String(localized: "More"))
        .accessibilityLabel(String(localized: "More"))
    }

    /// Sheets of the schematic, indented by depth, and a way up to the parent sheet.
    @ViewBuilder
    private func sheetMenu(_ board: LoadedBoard) -> some View {
        if let current = board.currentSheet, current.parent >= 0, !isNarrow {
            NamedIconButton(String(localized: "Parent sheet"),
                            systemImage: "arrow.turn.left.up") {
                store.openSheet(current.parent)
            }
        }

        Menu {
            ForEach(board.sheets) { sheet in
                Button {
                    store.openSheet(sheet.id)
                } label: {
                    let indent = String(repeating: "    ", count: max(0, sheet.depth))
                    let page = sheet.page.isEmpty ? "" : "  (\(sheet.page))"

                    if sheet.id == board.sheetIndex {
                        Label(indent + sheet.title + page, systemImage: "checkmark")
                    } else {
                        Text(indent + sheet.title + page)
                    }
                }
            }
        } label: {
            Image(systemName: "rectangle.stack")
                .foregroundStyle(Color.primary)
                .frame(width: 44, height: 44)
                .contentShape(Rectangle())
        }
        .hoverEffect()
        .help(String(localized: "Sheets"))
        .accessibilityLabel(String(localized: "Sheets"))
    }

    // MARK: - Overlays

    private var statusBar: some View {
        HStack(spacing: 12) {
            if store.zoneDrawTool {
                Image(systemName: "pentagon")
                Text("Tap corners of the zone")
            } else if store.drawTool {
                Image(systemName: "pencil.tip")
                Text(store.fingerDrawing
                     ? "Draw from a pad, via or track end · Two fingers move the board" as LocalizedStringKey
                     : "Draw with Apple Pencil from a pad, via or track end · Fingers move the board")
            } else if store.schWireTool {
                Image(systemName: "pencil.line")
                if let hint = store.schWireHint {
                    Text(verbatim: hint)
                } else if store.schDrawsBus {
                    Text("Draw where the bus goes")
                } else {
                    Text("Draw from a pin or wire end")
                }

                // the bar has no button of its own that ends the bus
                if store.schDrawsBus {
                    closeToolButton { store.schWireTool = false }
                }
            } else if let placeTool = store.schPlaceTool {
                Image(systemName: placeTool.systemImage)
                Text(placeTool.hint)
                closeToolButton { store.schPlaceTool = nil }
            } else if store.editMode && store.shapeDrawTool != nil {
                Image(systemName: "square.on.circle")
                Text("Tap to set the points of the shape")
            } else if store.editMode && store.isSchematicView {
                Image(systemName: "hand.draw")
                Text(store.schematicEditItem != nil
                     ? "Drag it to move it on the 1.27 mm grid; connected wires follow" as LocalizedStringKey
                     : "Editing: select a symbol, label or wire")
            } else if store.editMode && store.editFootprint != nil {
                Image(systemName: "hand.draw")
                Text("Drag the footprint to move it · \(gridTitle(store.gridStep))")
            } else if store.editMode {
                Image(systemName: "pencil")
                Text("Editing: select a footprint, track, via, zone or text")
            } else if let board = store.board, board.isSchematic, !board.missingSheetFiles.isEmpty, store.cursorText == nil {
                Image(systemName: "exclamationmark.triangle")
                    .foregroundStyle(.orange)
                Text("Some sub-sheet files are missing: open the project folder to see every sheet")
            } else if let text = store.cursorText {
                Image(systemName: "scope")
                Text(text)
                    .monospacedDigit()
            } else {
                Text("Tap: select · Tap again: item underneath · Double tap: zoom · Two fingers: fit")
            }

            if store.flipped {
                Text("BOTTOM VIEW")
                    .fontWeight(.semibold)
                    .foregroundStyle(.orange)
            }
        }
        .font(.footnote)
        .padding(.leading, 12)
        .padding(.trailing, store.schPlaceTool != nil || store.schDrawsBus ? 4 : 12)
        .padding(.vertical, store.schPlaceTool != nil || store.schDrawsBus ? 0 : 6)
        .floatingBarSurface()
        .background(
            GeometryReader { proxy in
                Color.clear.preference(key: HintPillMinYKey.self,
                                       value: proxy.frame(in: .global).minY)
            }
        )
        .padding(12)
    }

    private var canvasScheme: ColorScheme? {
        guard let board = store.board else { return nil }

        return !store.show3D && board.hasLightBackground ? .light : .dark
    }

    private func closeToolButton(_ action: @escaping () -> Void) -> some View {
        NamedIconButton(String(localized: "Close"),
                        systemImage: "xmark.circle.fill",
                        tint: Color(uiColor: .tertiaryLabel),
                        bubbleAlignment: .trailing,
                        bubbleEdge: .top,
                        action: action)
            .font(.body)
    }

    private var loadingOverlay: some View {
        VStack(spacing: 12) {
            ProgressView()
                .controlSize(.large)
            Text("Loading \(store.loadingName)…")
                .font(.headline)
        }
        .padding(24)
        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 16))
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

// MARK: - Welcome

struct WelcomeView: View {
    @EnvironmentObject private var store: BoardStore
    @EnvironmentObject private var locations: LocationStore
    let openFile: () -> Void
    let newProject: () -> Void
    let openLocations: () -> Void
    let openCalculators: () -> Void

    var body: some View {
        ScrollView {
            VStack(spacing: 24) {
                Spacer(minLength: 40)

                Image(systemName: "cpu")
                    .font(.system(size: 72, weight: .light))
                    .foregroundStyle(Color(red: 200 / 255, green: 52 / 255, blue: 52 / 255))

                VStack(spacing: 6) {
                    Text("Netloom")
                        .font(.largeTitle.bold())
                    Text("PCB viewer and editor for KiCad files")
                        .font(.title3)
                        .foregroundStyle(.secondary)
                }

                if !store.recoverable.isEmpty {
                    RecoveryCard()
                }

                Button(action: openFile) {
                    Label("Open a KiCad file or project folder", systemImage: "folder")
                        .frame(maxWidth: 360)
                }
                .buttonStyle(.borderedProminent)
                .controlSize(.large)

                Button(action: newProject) {
                    Label("New project", systemImage: "doc.badge.plus")
                        .frame(maxWidth: 360)
                }
                .buttonStyle(.bordered)
                .controlSize(.large)

                Button(action: openLocations) {
                    Label("Projects and locations", systemImage: "externaldrive.badge.icloud")
                        .frame(maxWidth: 360)
                }
                .buttonStyle(.bordered)
                .controlSize(.large)

                Button(action: openCalculators) {
                    Label("Calculators", systemImage: "function")
                        .frame(maxWidth: 360)
                }
                .buttonStyle(.bordered)
                .controlSize(.large)

                if !locations.recents.isEmpty {
                    VStack(alignment: .leading, spacing: 10) {
                        Text("Recent")
                            .font(.headline)

                        ForEach(Array(locations.recents.prefix(5))) { item in
                            Button {
                                if let message = locations.open(item, in: store) {
                                    store.errorMessage = message
                                }
                            } label: {
                                Label(item.name, systemImage: item.isFolder ? "folder" : "doc")
                            }
                        }
                    }
                    .frame(maxWidth: 360, alignment: .leading)
                    .padding()
                    .background(.thinMaterial, in: RoundedRectangle(cornerRadius: 14))
                }

                Text("Boards (.kicad_pcb) and schematics (.kicad_sch) open directly; pick the project folder to get every sheet and switch between board and schematic. Gerber and drill files can be opened too: pick them all at once, their folder or their ZIP.")
                    .font(.footnote)
                    .foregroundStyle(.secondary)
                    .multilineTextAlignment(.center)
                    .frame(maxWidth: 420)

                VStack(alignment: .leading, spacing: 10) {
                    Text("Samples")
                        .font(.headline)

                    ForEach(store.samples) { sample in
                        Button {
                            store.openSample(sample)
                        } label: {
                            Label(sample.title, systemImage: "square.grid.2x2")
                        }
                    }
                }
                .frame(maxWidth: 360, alignment: .leading)
                .padding()
                .background(.thinMaterial, in: RoundedRectangle(cornerRadius: 14))

                Text("Opens KiCad 4 – 10 board files and KiCad 6 – 10 schematics. Pick a file from the Files app, iCloud Drive or AirDrop.")
                    .font(.footnote)
                    .foregroundStyle(.secondary)
                    .multilineTextAlignment(.center)
                    .frame(maxWidth: 420)

                HStack(spacing: 8) {
                    Image("NetloomMark")
                        .resizable()
                        .scaledToFit()
                        .frame(width: 28, height: 28)
                    Text(verbatim: "Netloom")
                        .font(.footnote.weight(.medium))
                        .foregroundStyle(.secondary)
                }
                .accessibilityElement(children: .combine)

                Spacer(minLength: 40)
            }
            .frame(maxWidth: .infinity)
            .padding()
        }
    }
}

// MARK: - Help

struct HelpView: View {
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            List {
                Section("Gestures") {
                    helpRow("hand.draw", "Drag with one or two fingers", "Pans the board")
                    helpRow("arrow.up.left.and.arrow.down.right", "Pinch", "Zooms in and out")
                    helpRow("hand.tap", "Double tap", "Zooms in 2× where you tap")
                    helpRow("hand.tap.fill", "Two-finger tap", "Fits the board to the screen")
                    helpRow("hand.point.up.left", "Tap", "Selects an item (pad, via, track, footprint, zone…) and shows its details")
                    helpRow("square.3.layers.3d.down.right", "Tap the same spot again", "Steps through overlapping items")
                    Text("Touch and hold a button to see its name")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }

                Section("Tools") {
                    helpRow("point.3.connected.trianglepath.dotted", "Highlight net", "Brightens everything on the selected item's net and dims the rest")
                    helpRow("magnifyingglass", "Search", "Finds a footprint (R12, U3, 10k) or net (GND, SDA) and goes there")
                    helpRow("ruler", "Measure", "Tap two points: distance, ΔX, ΔY and angle. Snaps to pad/via centres")
                    helpRow("number.square", "Pad and net names", "Pad numbers and net names appear as you zoom in")
                    helpRow("cube", "3D view", "Shows the board with its parts in 3D")
                    helpRow("rotate.3d", "Gestures in the 3D view", "One finger turns the board, two fingers move and zoom it")
                }

                Section("Editing") {
                    helpRow("pencil.circle", "Edit", "Opens the edit bar. Tapping a pad selects its footprint")
                    helpRow("hand.draw", "Drag the selected footprint", "Moves it and snaps it to the grid; dragging elsewhere pans the board")
                    helpRow("rotate.left", "Rotate", "Rotates the footprint by 90°")
                    helpRow("trash", "Delete", "Deletes a footprint, track, via, zone, graphic or text")
                    helpRow("character.cursor.ibeam", "Reference / value, track width, via", "Appear in the bar depending on the selection")
                    helpRow("arrow.uturn.left", "Undo / Redo", "Every edit can be undone")
                    helpRow("square.and.arrow.down", "Save", "Writes the file back; only changed items are rewritten, the rest stays byte for byte the same")
                    helpRow("line.diagonal", "Ratsnest", "Thin lines between unconnected pads; can be hidden in the Layers panel")
                    Text("Copper zone fills are not recalculated automatically. After edits, use Fill zones in the edit bar.")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }

                Section("Tracks, design check and fabrication") {
                    helpRow("pencil.tip.crop.circle", "Draw tracks", "In the edit bar. Draw with Apple Pencil from a pad, via or track end: the line becomes a clean 45° track that locks onto the copper")
                    helpRow("square.3.layers.3d", "Layer, width and via", "Chosen in the drawing bar. Starting or ending on a track of another layer adds a via")
                    helpRow("hand.raised", "Shorts are refused", "A track that would touch another net is not added; red rings show where")
                    helpRow("checkmark.shield", "Design check", "Clearances, shorts, holes, board edge, courtyards and missing connections, with the rules of the KiCad project file when available")
                    helpRow("shippingbox", "Fabrication files", "Gerber, drill, bill of materials and placement files in one ZIP for any board house")
                    helpRow("doc.viewfinder", "Viewing Gerber files", "Open the Gerber and drill files of any CAD program (several at once, their folder or a ZIP) to look at them layer by layer before ordering")
                    helpRow("doc.viewfinder", "Eagle files", "Autodesk Eagle boards (.brd) and schematics (.sch, Eagle 6 and later) open for viewing; open their folder to switch between board and schematic")
                }

                Section("Schematics") {
                    helpRow("folder", "Open the project folder", "Brings every sheet of a schematic; a single .kicad_sch file shows only its own sheet")
                    helpRow("rectangle.stack", "Sheets", "Lists the sheets of the hierarchy; \"Parent sheet\" goes one level up")
                    helpRow("square.on.square", "Tap a sheet box", "\"Open sheet\" in its card goes into that sheet")
                    helpRow("point.3.connected.trianglepath.dotted", "Highlight net", "Shows the net on this sheet; \"Other sheets\" jumps to where it continues")
                    helpRow("magnifyingglass", "Search", "Finds symbols and nets on every sheet")
                    helpRow("flowchart", "Board / Schematic", "Switches between the board and the schematic of a project; board edits are kept")
                }

                Section("Keyboard / trackpad") {
                    helpRow("rectangle.and.hand.point.up.left", "Scroll on the trackpad", "Pans the board")
                    helpRow("plus.magnifyingglass", "Pinch on the trackpad", "Zooms in")
                }

                Section("Layers") {
                    Text("In the Layers panel you can turn layers and object types (tracks, vias, pads, zones, texts, holes) on and off. \"View from bottom\" shows the board from the back.")
                }

                Section("About") {
                    HStack(spacing: 14) {
                        Image("NetloomMark")
                            .resizable()
                            .scaledToFit()
                            .frame(width: 64, height: 64)
                            .accessibilityHidden(true)
                        VStack(alignment: .leading, spacing: 2) {
                            Text(verbatim: "Netloom")
                                .font(.headline)
                            Text(verbatim: "Fatih Yenigün")
                                .font(.subheadline)
                                .foregroundStyle(.secondary)
                        }
                    }
                    .padding(.vertical, 4)
                    Text("Netloom opens and edits KiCad .kicad_pcb files and shows .kicad_sch schematics. It is an independent app, not affiliated with the KiCad project. The public source code is licensed under GPL-3.0.")

                    if ModelPack.shared != nil {
                        Text("The footprints and 3D models are from the KiCad libraries, licensed under CC-BY-SA 4.0. The 3D models were converted to triangles for this app.")
                    }

                    Text("Core version \(String(cString: kp_core_version()))")
                        .foregroundStyle(.secondary)
                }
            }
            .navigationTitle("Help")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Close") { dismiss() }
                }
            }
        }
    }

    private func helpRow(_ icon: String, _ title: LocalizedStringKey, _ detail: LocalizedStringKey) -> some View {
        HStack(spacing: 14) {
            Image(systemName: icon)
                .frame(width: 28)
                .foregroundStyle(.tint)
            VStack(alignment: .leading, spacing: 2) {
                Text(title)
                Text(detail)
                    .font(.footnote)
                    .foregroundStyle(.secondary)
            }
        }
    }
}
