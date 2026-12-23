// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Footprint and symbol editor: the part on a grid with drawing tools, and its fields, items and check
// beside it. PartEditor.swift holds the state. Matches ui/PartEditorViews.kt on Android.

import SwiftUI
import UniformTypeIdentifiers

/// A .kicad_mod or .kicad_sym file for the save panel.
struct LibraryTextFile: FileDocument {
    static var readableContentTypes: [UTType] { [.kicadFootprint, .kicadSymbols] }
    static var writableContentTypes: [UTType] { [.kicadFootprint, .kicadSymbols] }

    var data: Data

    init(data: Data) {
        self.data = data
    }

    init(configuration: ReadConfiguration) throws {
        data = configuration.file.regularFileContents ?? Data()
    }

    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        FileWrapper(regularFileWithContents: data)
    }
}

/// What the side of the editor shows.
private enum PartPage: String, CaseIterable, Identifiable {
    case properties, items, check

    var id: String { rawValue }
}

@MainActor
struct PartEditorView: View {
    @StateObject private var model: PartEditorModel
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @Environment(\.scenePhase) private var scenePhase
    @State private var page = PartPage.properties
    @State private var showDiscard = false
    @State private var showExporter = false
    @State private var exportFile = LibraryTextFile(data: Data())
    @State private var showLibraryName = false
    @State private var showFolderPicker = false
    @State private var libraryName = "Netloom"
    @State private var showCopies = false
    @State private var showSymbols = false
    @State private var installed: [String]?
    @State private var installError: String?
    @State private var started = false
    /// Called after the part was placed on the open board or schematic.
    private let onPlaced: (() -> Void)?

    init(request: PartEditRequest, onPlaced: (() -> Void)? = nil) {
        _model = StateObject(wrappedValue: PartEditorModel(request))
        self.onPlaced = onPlaced
    }

    var body: some View {
        NavigationStack {
            Group {
                if let error = model.openError {
                    Label(error, systemImage: "exclamationmark.triangle.fill")
                        .foregroundStyle(.orange)
                        .padding()
                } else {
                    editor
                }
            }
            .navigationTitle(Text(verbatim: model.modified ? "\(model.name) •" : model.name))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { toolbarContent }
            .fileImporter(isPresented: $showFolderPicker, allowedContentTypes: [.folder]) { result in
                if case .success(let url) = result {
                    install(into: url)
                }
            }
            .fileExporter(isPresented: $showExporter, document: exportFile, contentType: model.kind.contentType,
                          defaultFilename: model.fileName + "." + model.kind.fileExtension) { result in
                model.exportFinished(result)
            }
        }
        .interactiveDismissDisabled()
        .onChange(of: scenePhase) { phase in
            if phase != .active {
                model.recovery.keepNow()
            }
        }
        // closed by the user: saved, or dropped knowingly
        .onDisappear { model.recovery.drop() }
        .confirmationDialog("You have unsaved changes", isPresented: $showDiscard, titleVisibility: .visible) {
            if model.fileURL != nil {
                Button("Save") {
                    if model.save() {
                        dismiss()
                    }
                }
            }

            Button("Continue without saving", role: .destructive) { dismiss() }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("\(model.name) has unsaved edits.")
        }
        .alert("Add to project", isPresented: $showLibraryName) {
            TextField("Library name", text: $libraryName)
                .autocorrectionDisabled()
            Button("Choose project folder") { showFolderPicker = true }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("The part goes into this library of the project; the library table gets a row for it.")
        }
        .alert("Part added", isPresented: Binding(get: { installed != nil }, set: { if !$0 { installed = nil } })) {
            Button("OK", role: .cancel) {}
        } message: {
            Text(verbatim: (installed ?? []).joined(separator: "\n"))
        }
        .alert("The part could not be added", isPresented: Binding(get: { installError != nil },
                                                                 set: { if !$0 { installError = nil } })) {
            Button("OK", role: .cancel) {}
        } message: {
            Text(verbatim: installError ?? "")
        }
        .sheet(isPresented: $showCopies) {
            PartCopiesSheet(spacing: model.kind == .footprint ? 2.54 : 5.08) { columns, rows, dx, dy in
                model.duplicate(columns: columns, rows: rows, dx: dx, dy: dy)
            }
            .presentationDetents([.medium])
        }
        .sheet(isPresented: $showSymbols) {
            PartSymbolList(names: model.symbolNames, current: model.name) { model.openSymbol($0) }
        }
        .task(id: model.message?.id) {
            guard let message = model.message else { return }

            try? await Task.sleep(nanoseconds: message.isError ? 6_000_000_000 : 2_500_000_000)

            if !Task.isCancelled {
                model.clearMessage(message.id)
            }
        }
        .onAppear {
            guard !started else { return }

            started = true
            showDemo()
        }
    }

    /// CI screenshots: -NetloomPartDemo select | draw | check
    private func showDemo() {
        switch UserDefaults.standard.string(forKey: "NetloomPartDemo") {
        case "select":
            if let first = model.entries.first {
                model.select([first.item])
            }
        case "draw":
            model.setTool(.poly)

            for p in [SIMD2(-1.5, -2.5), SIMD2(1.5, -2.5), SIMD2(1.5, 1.0), SIMD2(0.0, 2.5)] {
                model.tap(at: p, tolerance: 0.2)
            }
        case "check":
            if model.entries.count > 1 {
                model.select([model.entries[1].item])
                model.set("number", "1")
                model.set("hole.x", "9")
            }

            page = .check
        default:
            break
        }
    }

    // MARK: Top bar

    @ToolbarContentBuilder
    private var toolbarContent: some ToolbarContent {
        ToolbarItemGroup(placement: .navigationBarLeading) {
            Button("Close") {
                model.commitDraft()

                if model.modified {
                    showDiscard = true
                } else {
                    dismiss()
                }
            }

            if model.symbolNames.count > 1 {
                Button {
                    showSymbols = true
                } label: {
                    Label("Symbols of the file", systemImage: "list.bullet.rectangle")
                }
            }
        }

        ToolbarItemGroup(placement: .navigationBarTrailing) {
            Button {
                model.undo()
            } label: {
                Label("Undo", systemImage: "arrow.uturn.backward")
            }
            .disabled(!model.canUndo)

            Button {
                model.redo()
            } label: {
                Label("Redo", systemImage: "arrow.uturn.forward")
            }
            .disabled(!model.canRedo)

            Button {
                model.fit()
            } label: {
                Label("Fit", systemImage: "arrow.up.left.and.down.right.magnifyingglass")
            }

            if model.kind == .footprint {
                layerMenu
            }

            gridMenu
            saveMenu
        }
    }

    private var layerMenu: some View {
        Menu {
            ForEach(model.layerSlots) { slot in
                Toggle(isOn: Binding(get: { model.isVisible(slot) }, set: { model.setVisible(slot, $0) })) {
                    Text(verbatim: slot.title)
                }
            }
        } label: {
            Label("Layers", systemImage: "square.3.layers.3d")
        }
    }

    private var gridMenu: some View {
        Menu {
            Picker("Grid", selection: Binding(get: { model.grid }, set: { model.setGrid($0) })) {
                ForEach(model.grids, id: \.self) { step in
                    Text(verbatim: "\(step.formatted()) mm").tag(step)
                }
            }
        } label: {
            Label("Grid", systemImage: "grid")
        }
    }

    private var saveMenu: some View {
        Menu {
            if model.fileURL != nil {
                Button {
                    model.save()
                } label: {
                    Label("Save", systemImage: "square.and.arrow.down")
                }
            }

            if canPlace {
                Button {
                    place()
                } label: {
                    Label(model.kind == .footprint ? String(localized: "Place on the board") : String(localized: "Place on the schematic"),
                          systemImage: "plus.viewfinder")
                }
            }

            Button {
                model.commitDraft()
                showLibraryName = true
            } label: {
                Label("Add to project…", systemImage: "folder.badge.plus")
            }

            Button {
                model.commitDraft()
                exportFile = LibraryTextFile(data: model.text())
                showExporter = true
            } label: {
                Label("Save as…", systemImage: "square.and.arrow.up")
            }
        } label: {
            Label("Save", systemImage: "square.and.arrow.down")
        }
        .disabled(model.openError != nil)
    }

    private var canPlace: Bool {
        store.canEdit && store.isSchematicView == (model.kind == .symbol)
    }

    private func place() {
        model.commitDraft()

        if model.kind == .footprint {
            store.editMode = true
            store.placeFootprint(LibraryFootprint(id: "\(library):\(model.name)", text: model.text()), reference: "", value: "", angle: 0)
        } else {
            store.placeSymbol(FootprintID(library: library, name: model.name), text: model.ownText(), unit: model.unit, angle: 0)
        }

        dismiss()
        onPlaced?()
    }

    /// The library name as a file name.
    private var library: String {
        var draft = PartDraft()
        draft.libraryName = libraryName
        return draft.safeLibraryName
    }

    private func install(into folder: URL) {
        do {
            installed = try model.install(library: library, folder: folder)
        } catch {
            installError = error.localizedDescription
        }
    }

    // MARK: Canvas

    private var editor: some View {
        GeometryReader { geo in
            if geo.size.width >= 700 {
                HStack(spacing: 0) {
                    canvas
                    Divider()
                    panel
                        .frame(width: 340)
                }
            } else {
                VStack(spacing: 0) {
                    canvas
                        .frame(height: geo.size.height * 0.52)
                    Divider()
                    panel
                }
            }
        }
    }

    private var canvas: some View {
        BoardCanvas(board: model.board,
                    visibleSlots: model.visibleSlots,
                    hiddenKinds: [],
                    flipped: false,
                    fitToken: model.fitToken,
                    highlight: model.highlight,
                    measureA: nil,
                    measureB: nil,
                    focus: model.focus,
                    dragPreview: nil,
                    onTap: { point, tolerance in model.tap(at: point, tolerance: tolerance) },
                    onDragBegin: { point, tolerance in model.dragBegin(at: point, tolerance: tolerance) },
                    onDragSnap: { model.dragSnap($0) },
                    onDragEnd: { model.dragEnd($0) },
                    zonePolygon: model.toolPoints,
                    zoneColor: SIMD4<Float>(0.95, 0.55, 0.1, 1),
                    fitTopInset: 8,
                    fitBottomInset: 64,
                    selectRect: model.selectRect)
            .overlay(alignment: .top) { hintPill }
            .overlay(alignment: .bottom) { bars }
            .ignoresSafeArea(.keyboard, edges: .bottom)
    }

    @ViewBuilder
    private var hintPill: some View {
        if let message = model.message {
            pill(message.text, color: message.isError ? .orange : .primary)
        } else if let tool = model.tool {
            pill(tool.hint(points: model.toolPoints.count), color: .primary)
        } else if model.selectSeveral {
            pill(String(localized: "Tap items to add or remove them, or drag a rectangle"), color: .primary)
        }
    }

    private func pill(_ text: String, color: Color) -> some View {
        Text(verbatim: text)
            .font(.callout)
            .foregroundStyle(color)
            .multilineTextAlignment(.center)
            .padding(.horizontal, 14)
            .padding(.vertical, 8)
            .floatingBarSurface()
            .padding(.top, 10)
            .padding(.horizontal, 12)
            .allowsHitTesting(false)
    }

    private var bars: some View {
        VStack(spacing: 8) {
            if !model.selection.isEmpty, model.tool == nil {
                bar { selectionButtons }
            }

            bar { toolButtons }
        }
        .padding(.bottom, 10)
        .padding(.horizontal, 8)
    }

    /// A floating bar; it scrolls when the screen is too narrow for it.
    private func bar<Content: View>(@ViewBuilder _ content: () -> Content) -> some View {
        let row = HStack(spacing: 0) { content() }
            .padding(.horizontal, 6)

        return ViewThatFits(in: .horizontal) {
            row
            ScrollView(.horizontal, showsIndicators: false) { row }
        }
        .floatingBarSurface()
    }

    @ViewBuilder
    private var selectionButtons: some View {
        NamedIconButton(String(localized: "Rotate 90° left"), systemImage: "rotate.left", bubbleEdge: .top) { model.rotate() }
        NamedIconButton(String(localized: "Mirror left to right"), systemImage: "arrow.left.and.right.righttriangle.left.righttriangle.right",
                        bubbleEdge: .top) { model.mirror(leftRight: true) }
        NamedIconButton(String(localized: "Mirror top to bottom"), systemImage: "arrow.up.and.down.righttriangle.up.righttriangle.down",
                        bubbleEdge: .top) { model.mirror(leftRight: false) }
        NamedIconButton(String(localized: "Copies in rows"), systemImage: "square.grid.3x3", bubbleEdge: .top) {
            model.commitDraft()
            showCopies = true
        }
        NamedIconButton(String(localized: "Delete"), systemImage: "trash", role: .destructive, bubbleEdge: .top) { model.delete() }
    }

    @ViewBuilder
    private var toolButtons: some View {
        NamedIconButton(String(localized: "Select several items"), systemImage: "checklist", isActive: model.selectSeveral,
                        bubbleEdge: .top) { model.setSelectSeveral(!model.selectSeveral) }

        ForEach(PartTool.all(for: model.kind)) { tool in
            NamedIconButton(tool.name, systemImage: tool.systemImage, isActive: model.tool == tool, bubbleEdge: .top) {
                model.setTool(tool)
            }
        }

        if model.kind == .footprint, model.tool?.isShape == true {
            Menu {
                Picker("Layer", selection: $model.layer) {
                    ForEach(PartEditorModel.shapeLayers, id: \.id) { layer in
                        Text(verbatim: layer.name).tag(layer.id)
                    }
                }
            } label: {
                Text(verbatim: PartEditorModel.shapeLayers.first { $0.id == model.layer }?.name ?? model.layer)
                    .font(.callout)
                    .lineLimit(1)
                    .fixedSize()
                    .padding(.horizontal, 8)
                    .frame(height: 44)
            }
        }

        if model.canFinishPolygon {
            Button("Done") { model.finishPolygon() }
                .padding(.horizontal, 8)
                .frame(height: 44)
        }
    }

    // MARK: Side panel

    private var panel: some View {
        VStack(spacing: 0) {
            Picker("Page", selection: $page) {
                Text("Properties").tag(PartPage.properties)
                Text("Items").tag(PartPage.items)
                Text(verbatim: model.problems.isEmpty ? String(localized: "Check")
                     : String(localized: "Check") + " (\(model.problems.count))").tag(PartPage.check)
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .padding(10)

            switch page {
            case .properties: PartFieldsForm(model: model)
            case .items: itemList
            case .check: checkList
            }
        }
        .background(Color(uiColor: .systemGroupedBackground))
    }

    private var itemList: some View {
        ScrollViewReader { reader in
            List(model.entries) { entry in
                Button {
                    model.tapEntry(entry.item)
                } label: {
                    HStack(alignment: .firstTextBaseline) {
                        Text(verbatim: entry.title.wrappingName)
                            .foregroundStyle(Color.primary)
                            .lineLimit(2)
                        Spacer()
                        Text(verbatim: entry.detail)
                            .font(.caption)
                            .foregroundStyle(Color.secondary)
                            .multilineTextAlignment(.trailing)
                    }
                }
                .listRowBackground(model.isSelected(entry.item) ? Color.accentColor.opacity(0.18) : nil)
                .id(entry.id)
            }
            .onAppear {
                if let first = model.selection.first {
                    reader.scrollTo("\(first.type):\(first.index)", anchor: .center)
                }
            }
        }
    }

    private var checkList: some View {
        List {
            Section {
                if model.problems.isEmpty {
                    Label("Nothing to correct was found.", systemImage: "checkmark.circle")
                        .foregroundStyle(.green)
                }

                ForEach(Array(model.problems.enumerated()), id: \.offset) { _, problem in
                    Button {
                        model.select(problem.picked, showing: true)
                    } label: {
                        Label {
                            Text(verbatim: problem.text)
                                .foregroundStyle(Color.primary)
                        } icon: {
                            Image(systemName: "exclamationmark.triangle")
                                .foregroundStyle(.orange)
                        }
                    }
                    .disabled(problem.items.isEmpty)
                }
            } footer: {
                Text("Checked after every change, with KiCad's rules for library parts.")
            }
        }
    }
}

// MARK: - Fields

private struct PartFieldGroup: Identifiable {
    let name: String
    var fields: [PartField]

    var id: String { name }
}

/// The fields the selected items have in common, or those of the part.
private struct PartFieldsForm: View {
    @ObservedObject var model: PartEditorModel

    /// Fields in the order of the core, group by group.
    private var groups: [PartFieldGroup] {
        var out: [PartFieldGroup] = []

        for field in model.fields {
            if let at = out.firstIndex(where: { $0.name == field.group }) {
                out[at].fields.append(field)
            } else {
                out.append(PartFieldGroup(name: field.group, fields: [field]))
            }
        }

        return out
    }

    private var heading: String {
        switch model.selection.count {
        case 0: return model.kind == .footprint ? String(localized: "Footprint") : String(localized: "Symbol")
        case 1: return model.title(of: model.selection[0])
        default: return String(localized: "\(model.selection.count) items")
        }
    }

    var body: some View {
        Form {
            if model.selection.isEmpty, model.unitCount > 1 || model.bodyStyleCount > 1 {
                viewSection
            }

            ForEach(groups) { group in
                Section {
                    ForEach(group.fields) { field in
                        PartFieldRow(model: model, field: field)
                    }
                } header: {
                    Text(verbatim: group.name.isEmpty ? heading : group.name)
                }
            }
        }
    }

    private var viewSection: some View {
        Section {
            if model.unitCount > 1 {
                Picker("Unit", selection: Binding(get: { model.unit }, set: { model.setView(unit: $0, bodyStyle: model.bodyStyle) })) {
                    ForEach(1...model.unitCount, id: \.self) { u in
                        Text(verbatim: SymbolBrowserSheet.unitName(u)).tag(u)
                    }
                }
            }

            if model.bodyStyleCount > 1 {
                Picker("Body style", selection: Binding(get: { model.bodyStyle }, set: { model.setView(unit: model.unit, bodyStyle: $0) })) {
                    ForEach(1...model.bodyStyleCount, id: \.self) { style in
                        Text(verbatim: "\(style)").tag(style)
                    }
                }
            }
        } header: {
            Text("Shown")
        }
    }
}

private struct PartFieldRow: View {
    @ObservedObject var model: PartEditorModel
    let field: PartField
    @State private var text = ""
    @FocusState private var focused: Bool

    /// Stands for different values of the selected items.
    private static let mixedTag = "\u{1}"

    /// The field as the model has it now (closures of onChange may hold an older one).
    private var stored: String {
        guard let now = model.fields.first(where: { $0.key == field.key }), !now.mixed else { return "" }

        return now.value
    }

    var body: some View {
        content
            .onAppear { text = stored }
            .onChange(of: model.revision) { _ in text = stored }
            .onChange(of: text) { typed in
                model.typing(field.key, typed == stored ? nil : clean(typed))
            }
            .onChange(of: focused) { now in
                if !now {
                    model.commitDraft()
                }
            }
    }

    /// Numbers may be typed with a decimal comma.
    private func clean(_ typed: String) -> String {
        field.type == "number" ? typed.replacingOccurrences(of: ",", with: ".").trimmingCharacters(in: .whitespaces) : typed
    }

    private var hint: String { field.mixed ? "…" : "" }

    @ViewBuilder
    private var content: some View {
        switch field.type {
        case "flag":
            Toggle(isOn: Binding(get: { !field.mixed && field.value == "1" }, set: { model.set(field.key, $0 ? "1" : "0") })) {
                Text(verbatim: field.label)
            }
        case "choice":
            Picker(selection: Binding(get: { field.mixed ? Self.mixedTag : field.value }, set: { value in
                if value != Self.mixedTag {
                    model.set(field.key, value)
                }
            })) {
                if field.mixed {
                    Text(verbatim: "…").tag(Self.mixedTag)
                } else if !field.choices.contains(where: { $0.value == field.value }) {
                    Text(verbatim: field.value).tag(field.value)
                }

                ForEach(field.choices, id: \.value) { choice in
                    Text(verbatim: choice.label).tag(choice.value)
                }
            } label: {
                Text(verbatim: field.label)
            }
        case "action":
            Button(role: field.key.hasSuffix("remove") ? .destructive : nil) {
                model.set(field.key, "1")
            } label: {
                Text(verbatim: field.label)
            }
        case "long_text":
            VStack(alignment: .leading, spacing: 4) {
                Text(verbatim: field.label)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                TextField(hint, text: $text, axis: .vertical)
                    .lineLimit(1...5)
                    .focused($focused)
            }
        default:
            HStack {
                Text(verbatim: field.label)
                TextField(hint, text: $text)
                    .multilineTextAlignment(.trailing)
                    .autocorrectionDisabled()
                    .textInputAutocapitalization(.never)
                    .keyboardType(field.type == "number" ? .numbersAndPunctuation : .default)
                    .focused($focused)
                    .onSubmit { model.commitDraft() }

                if !field.unit.isEmpty {
                    Text(verbatim: field.unit)
                        .foregroundStyle(.secondary)
                }
            }
        }
    }
}

// MARK: - Sheets

/// How many copies, and how far apart.
private struct PartCopiesSheet: View {
    @Environment(\.dismiss) private var dismiss
    @State private var columns = 1
    @State private var rows = 2
    @State private var dx: String
    @State private var dy: String
    let make: (Int, Int, Double, Double) -> Void

    init(spacing: Double, make: @escaping (Int, Int, Double, Double) -> Void) {
        _dx = State(initialValue: "\(spacing)")
        _dy = State(initialValue: "\(spacing)")
        self.make = make
    }

    private func number(_ text: String) -> Double? {
        Double(text.replacingOccurrences(of: ",", with: ".").trimmingCharacters(in: .whitespaces))
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    Stepper(value: $columns, in: 1...100) { Text("Columns: \(Int(columns))") }
                    distance(Text("Column spacing"), $dx)
                } footer: {
                    Text("To the right; a negative spacing goes to the left.")
                }

                Section {
                    Stepper(value: $rows, in: 1...100) { Text("Rows: \(Int(rows))") }
                    distance(Text("Row spacing"), $dy)
                } footer: {
                    Text("Downwards; a negative spacing goes up. The selected items are the first place, and the numbers of pads and pins count on.")
                }
            }
            .navigationTitle("Copies in rows")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }

                ToolbarItem(placement: .confirmationAction) {
                    Button("Make") {
                        if let x = number(dx), let y = number(dy) {
                            make(columns, rows, x, y)
                            dismiss()
                        }
                    }
                    .disabled(columns * rows < 2 || number(dx) == nil || number(dy) == nil)
                }
            }
        }
    }

    private func distance(_ title: Text, _ value: Binding<String>) -> some View {
        HStack {
            title
            TextField("", text: value)
                .keyboardType(.numbersAndPunctuation)
                .multilineTextAlignment(.trailing)
            Text(verbatim: "mm")
                .foregroundStyle(.secondary)
        }
    }
}

/// The symbols of a library file.
private struct PartSymbolList: View {
    @Environment(\.dismiss) private var dismiss
    @State private var search = ""
    let names: [String]
    let current: String
    let open: (String) -> Void

    private var found: [String] {
        search.isEmpty ? names : names.filter { $0.localizedCaseInsensitiveContains(search) }
    }

    var body: some View {
        NavigationStack {
            List(found, id: \.self) { name in
                Button {
                    open(name)
                    dismiss()
                } label: {
                    HStack {
                        Text(verbatim: name.wrappingName)
                            .foregroundStyle(Color.primary)
                        Spacer()

                        if name == current {
                            Image(systemName: "checkmark")
                        }
                    }
                }
            }
            .searchable(text: $search, prompt: Text("Search symbols"))
            .navigationTitle("Symbols of the file")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
            }
        }
    }
}
