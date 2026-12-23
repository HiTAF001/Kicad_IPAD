// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// From scratch: a new project or board, its outline, footprints placed from a library, and
// "Update PCB from Schematic" for a project that has both files.

import SwiftUI
import UniformTypeIdentifiers

/// Copper layers and outline of a board that is about to begin.
struct BoardStart {
    var layers = 2
    var width = "100"
    var height = "80"

    /// In mm; nil while a number is missing or out of range.
    var size: (width: Double, height: Double)? {
        guard let w = parseMillimetres(width), let h = parseMillimetres(height),
              w >= 1, h >= 1, w <= 1000, h <= 1000 else { return nil }

        return (w, h)
    }
}

/// The form sections for a `BoardStart`.
struct BoardStartFields: View {
    @Binding var start: BoardStart

    var body: some View {
        Section {
            Picker("Copper layers", selection: $start.layers) {
                ForEach([2, 4, 6], id: \.self) { n in
                    Text(verbatim: "\(n)").tag(n)
                }
            }
            .pickerStyle(.segmented)
        } header: {
            Text("Copper layers")
        }

        Section {
            TextField("Width (mm)", text: $start.width)
                .keyboardType(.decimalPad)
            TextField("Height (mm)", text: $start.height)
                .keyboardType(.decimalPad)
        } header: {
            Text("Board outline")
        } footer: {
            Text("A rectangle on Edge.Cuts, in the middle of the page.")
        }
    }
}

/// A project from scratch: its name is enough. The schematic is drawn first, the board follows from it.
struct NewProjectSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @State private var name = ""
    @State private var boardOnly = false
    @State private var start = BoardStart()
    @FocusState private var naming: Bool

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    TextField("Project name", text: $name)
                        .focused($naming)
                        .submitLabel(.done)
                } footer: {
                    if !boardOnly {
                        Text("Begins with an empty schematic: place the parts and wire them. Update PCB from schematic then puts them on the board, and asks for its size and layers.")
                    }
                }

                Section {
                    Toggle("Board only, without a schematic", isOn: $boardOnly)
                }

                if boardOnly {
                    BoardStartFields(start: $start)
                }
            }
            .navigationTitle("New project")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Create") {
                        if !boardOnly {
                            store.newProject(name: name)
                        } else if let size = start.size {
                            store.newBoard(name: name, layers: start.layers, width: size.width, height: size.height)
                        }
                        dismiss()
                    }
                    .disabled(boardOnly && start.size == nil)
                }
            }
            .onAppear { naming = true }
        }
    }
}

/// What comes next while nothing is on the sheet or on the board yet.
struct BlankHint: View {
    @EnvironmentObject private var store: BoardStore

    private var toolIsOut: Bool {
        store.schWireTool || store.schPlaceTool != nil || store.drawTool || store.zoneDrawTool || store.shapeDrawTool != nil
            || store.measureMode
    }

    var body: some View {
        if store.isSchematicView {
            if store.canEditSchematic, !toolIsOut {
                card(Text("The schematic is empty"), Text("Place the parts, then join their pins with wires.")) {
                    Button {
                        store.addSymbol()
                    } label: {
                        Label("Add symbol", systemImage: "plus.square.on.square")
                    }
                }
            }
        } else if store.canUpdatePcb, !toolIsOut {
            card(Text("The board is empty"), Text("The parts come from the schematic.")) {
                Button {
                    store.updatePcb()
                } label: {
                    Label("Update PCB from schematic", systemImage: "arrow.triangle.2.circlepath")
                }
            }
        }
    }

    private func card(_ title: Text, _ text: Text, @ViewBuilder button: () -> some View) -> some View {
        VStack(spacing: 10) {
            title
                .font(.headline)
            text
                .font(.subheadline)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
            button()
                .buttonStyle(.borderedProminent)
        }
        .padding(18)
        .frame(maxWidth: 320)
        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 18))
        .padding(24)
    }
}

/// A rectangular board outline added to the open board.
struct OutlineSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @State private var x = ""
    @State private var y = ""
    @State private var width = ""
    @State private var height = ""
    @State private var loaded = false

    private var rect: (x: Double, y: Double, width: Double, height: Double)? {
        guard let x0 = parseMillimetres(x), let y0 = parseMillimetres(y),
              let w = parseMillimetres(width), let h = parseMillimetres(height), w >= 1, h >= 1 else { return nil }

        return (x0, y0, w, h)
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    TextField("Left edge X (mm)", text: $x)
                        .keyboardType(.numbersAndPunctuation)
                    TextField("Top edge Y (mm)", text: $y)
                        .keyboardType(.numbersAndPunctuation)
                    TextField("Width (mm)", text: $width)
                        .keyboardType(.decimalPad)
                    TextField("Height (mm)", text: $height)
                        .keyboardType(.decimalPad)
                } footer: {
                    Text("Adds a rectangle on Edge.Cuts. To replace the old outline, select it and delete it first.")
                }
            }
            .navigationTitle("Board outline")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Apply") {
                        if let rect {
                            store.addOutline(x: rect.x, y: rect.y, width: rect.width, height: rect.height)
                        }
                        dismiss()
                    }
                    .disabled(rect == nil)
                }
            }
            .onAppear {
                guard !loaded else { return }
                loaded = true
                let r = store.outlineSuggestion
                x = formatMillimetres(r.x)
                y = formatMillimetres(r.y)
                width = formatMillimetres(r.width)
                height = formatMillimetres(r.height)
            }
        }
    }
}

// MARK: - Footprint library

/// Pick a footprint from a library, preview it and place it on the board.
struct FootprintBrowserSheet: View {
    @EnvironmentObject private var store: BoardStore
    /// set: the sheet only picks a footprint (a symbol's Footprint field) instead of placing it
    var onPick: ((FootprintID) -> Void)?

    var body: some View {
        FootprintBrowser(library: store.library, onPick: onPick)
    }
}

private struct FootprintBrowser: View {
    @EnvironmentObject private var store: BoardStore
    @ObservedObject var library: FootprintLibrary
    @Environment(\.dismiss) private var dismiss
    @State private var libraryName = ""
    @State private var search = ""
    @State private var matches = FootprintMatches()
    @State private var selected: FootprintID?
    @State private var footprint: LibraryFootprint?
    @State private var preview: LoadedBoard?
    @State private var previewToken = 0
    @State private var previewBounds: BoardBounds?
    @State private var previewError: String?
    @State private var reference = ""
    @State private var value = ""
    @State private var angle = 0.0
    @State private var back = false
    @State private var showFolderPicker = false
    /// A copy of the footprint, open in the editor.
    @State private var editing: PartEditRequest?
    @FocusState private var searching: Bool
    let onPick: ((FootprintID) -> Void)?

    init(library: FootprintLibrary, onPick: ((FootprintID) -> Void)? = nil) {
        _library = ObservedObject(wrappedValue: library)
        self.onPick = onPick
    }

    /// The open library; the first one until the sheet has appeared.
    private var openName: String { libraryName.isEmpty ? library.firstLibraryName : libraryName }

    private var entry: FootprintLibraryEntry? { library.libraries.first { $0.name == openName } }

    private static let maxListed = 500

    /// Searches the open library and shows the best match.
    private func refresh() {
        matches = entry.map { library.search(search, in: $0, limit: Self.maxListed) } ?? FootprintMatches()
        selected = matches.items.first
    }

    var body: some View {
        NavigationStack {
            ListAndDetail(width: 260...360, share: searching ? 0.8 : 0.42) {
                listColumn
            } detail: { below in
                detailColumn(canvasHeight: below ? 150 : 260)
            }
            .navigationTitle(onPick == nil ? Text("Add footprint") : Text("Choose footprint"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    if let onPick {
                        Button("Choose") {
                            if let selected {
                                onPick(selected)
                            }
                            dismiss()
                        }
                        .disabled(selected == nil)
                    } else {
                        Button("Place") {
                            if let footprint {
                                store.placeFootprint(footprint, reference: trimmed(reference), value: trimmed(value),
                                                     angle: angle, back: back)
                            }
                            dismiss()
                        }
                        .disabled(footprint == nil || !store.canEdit)
                    }
                }
            }
            .fileImporter(isPresented: $showFolderPicker, allowedContentTypes: [.folder]) { result in
                if case .success(let url) = result {
                    library.choose(url)
                    libraryName = library.firstLibraryName
                    search = ""
                    refresh()
                }
            }
        }
        .onAppear {
            if libraryName.isEmpty {
                libraryName = library.firstLibraryName
                // CI screenshots: -NetloomLibrarySearch "usb c receptacle"
                search = UserDefaults.standard.string(forKey: "NetloomLibrarySearch") ?? ""
            }

            if selected == nil {
                refresh()
            }
        }
        .onChange(of: selected) { _ in
            loadSelected()
        }
        .onChange(of: search) { _ in
            refresh()
        }
        .fullScreenCover(item: $editing) { request in
            PartEditorView(request: request) { dismiss() }
                .environmentObject(store)
        }
    }

    private var listColumn: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Picker("Library", selection: Binding(get: { openName }, set: { name in
                    libraryName = name
                    search = ""
                    refresh()
                })) {
                    ForEach(library.libraries) { lib in
                        Text(verbatim: lib.title).tag(lib.name)
                    }
                }
                .pickerStyle(.menu)
                .layoutPriority(1) // before the spacer, which would leave it half of the row

                Spacer()

                Button {
                    showFolderPicker = true
                } label: {
                    Label("Choose library folder", systemImage: "folder.badge.plus")
                        .labelStyle(.iconOnly)
                }
                .accessibilityLabel("Choose library folder")
            }

            if let folder = library.folderName {
                Text("Folder: \(folder)")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }

            if let problem = library.problem {
                Text(problem)
                    .font(.caption)
                    .foregroundStyle(.orange)
            }

            if let pack = library.packTitle {
                Text("Built-in library: \(pack)")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }

            TextField("Search footprints", text: $search)
                .focused($searching)
                .textFieldStyle(.roundedBorder)
                .autocorrectionDisabled()
                .textInputAutocapitalization(.never)

            List {
                ForEach(matches.items) { item in
                    Button {
                        selected = item
                    } label: {
                        VStack(alignment: .leading, spacing: 2) {
                            Text(verbatim: item.name.wrappingName)
                                .font(.callout)
                                .foregroundStyle(Color.primary)
                                .lineLimit(2)

                            if entry?.origin == .all {
                                Text(verbatim: item.library.wrappingName)
                                    .font(.caption)
                                    .foregroundStyle(Color.secondary)
                            }
                        }
                    }
                    .listRowBackground(selected == item ? Color.accentColor.opacity(0.18) : Color.clear)
                }

                if matches.more {
                    Text("The first \(matches.items.count) footprints are listed; search to find others.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
            .listStyle(.plain)
            .id(libraryName + "\n" + search) // a new search starts at the top
        }
        .padding([.horizontal, .top], 12)
    }

    @ViewBuilder
    private func detailColumn(canvasHeight: CGFloat) -> some View {
        if let preview {
            VStack(spacing: 0) {
                BoardCanvas(board: preview,
                            visibleSlots: Set(preview.slots.filter { $0.defaultVisible }.map { $0.id }),
                            hiddenKinds: [],
                            flipped: false,
                            fitToken: previewToken,
                            highlight: nil,
                            measureA: nil,
                            measureB: nil,
                            focus: nil,
                            dragPreview: nil,
                            onTap: { _, _ in },
                            onDragBegin: { _, _ in false },
                            onDragSnap: { $0 },
                            onDragEnd: { _ in },
                            keepFitted: true,
                            fitBounds: previewBounds)
                    .frame(height: canvasHeight)

                Form {
                    Section {
                        if let footprint {
                            Text(verbatim: footprint.id.wrappingName)
                                .font(.callout.monospaced())
                                .foregroundStyle(.secondary)
                        }

                        if onPick == nil {
                            TextField("Reference (e.g. R12)", text: $reference)
                                .textInputAutocapitalization(.characters)
                                .autocorrectionDisabled()
                            TextField("Value (e.g. 10k)", text: $value)
                                .autocorrectionDisabled()
                            Picker("Rotation", selection: $angle) {
                                ForEach([0.0, 90.0, 180.0, 270.0], id: \.self) { a in
                                    Text(verbatim: "\(Int(a))°").tag(a)
                                }
                            }
                            .pickerStyle(.segmented)

                            Toggle("Back side", isOn: $back)
                        }
                    } footer: {
                        if onPick == nil {
                            if back {
                                Text("Placed on the back side below the board outline; drag it into place.")
                            } else {
                                Text("Placed on the front side below the board outline; drag it into place.")
                            }
                        }
                    }

                    if onPick == nil, let footprint {
                        Section {
                            Button {
                                editing = PartEditRequest(kind: .footprint, text: footprint.text, name: "")
                            } label: {
                                Label("Edit a copy", systemImage: "pencil.and.outline")
                            }
                        }
                    }
                }
                .frame(maxHeight: 340)
            }
        } else if let previewError {
            Text(previewError)
                .foregroundStyle(.orange)
                .padding()
        } else {
            Text("Pick a footprint from the list.")
                .foregroundStyle(.secondary)
                .padding()
        }
    }

    /// The board bounds miss the footprint's texts; fit both.
    private static func fitBox(_ board: LoadedBoard) -> BoardBounds {
        let b = board.bounds

        guard let f = board.bounds(of: .footprint(0), wholeNet: false) else { return b }

        return BoardBounds(minX: min(b.minX, f.minX), minY: min(b.minY, f.minY),
                           maxX: max(b.maxX, f.maxX), maxY: max(b.maxY, f.maxY))
    }

    private func trimmed(_ s: String) -> String {
        s.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    private func loadSelected() {
        guard let wanted = selected else {
            footprint = nil
            preview = nil
            return
        }

        let source = library.source
        previewError = nil

        Task {
            let outcome = await Task.detached(priority: .userInitiated) { () -> Result<(LibraryFootprint, LoadedBoard), Error> in
                guard let fp = source.read(wanted) else {
                    return .failure(NetloomError.message(String(localized: "The file could not be opened.")))
                }

                do {
                    return .success((fp, try LoadedBoard.loadFootprintPreview(fp.text, name: wanted.name)))
                } catch {
                    return .failure(error)
                }
            }.value

            guard selected == wanted else { return }

            switch outcome {
            case .success(let (fp, board)):
                footprint = fp
                preview = board
                previewBounds = Self.fitBox(board)
                previewToken += 1
            case .failure(let error):
                footprint = nil
                preview = nil
                previewError = error.localizedDescription
            }
        }
    }
}

// MARK: - Update PCB from Schematic

/// The changes the schematic asks for, and the button that makes them.
struct PcbUpdateSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @State private var showFolderPicker = false
    @State private var start = BoardStart()

    var body: some View {
        NavigationStack {
            Group {
                if store.pcbNeedsStart {
                    Form {
                        BoardStartFields(start: $start)
                    }
                } else if store.pcbUpdateRunning {
                    VStack(spacing: 12) {
                        ProgressView()
                        Text("Comparing the schematic with the board…")
                            .foregroundStyle(.secondary)
                    }
                } else if let report = store.pcbUpdate {
                    reportList(report)
                } else if let error = store.pcbUpdateError {
                    Text(error)
                        .foregroundStyle(.orange)
                        .padding()
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .navigationTitle("Update PCB from schematic")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Close") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    if store.pcbNeedsStart {
                        Button("Continue") {
                            if let size = start.size {
                                store.startBoard(layers: start.layers, width: size.width, height: size.height)
                            }
                        }
                        .disabled(start.size == nil || !store.canEdit)
                    } else {
                        Button("Update PCB") {
                            store.applyPcbUpdate()
                        }
                        .disabled(!(store.pcbUpdate.map { $0.changes > 0 && !$0.incomplete } ?? false) || !store.canEdit)
                    }
                }
            }
            .fileImporter(isPresented: $showFolderPicker, allowedContentTypes: [.folder]) { result in
                if case .success(let url) = result {
                    store.library.choose(url)
                    store.planPcbUpdate()
                }
            }
        }
        .onDisappear {
            store.closePcbUpdate()
        }
    }

    private func reportList(_ r: PcbUpdateReport) -> some View {
        List {
            Section {
                if r.incomplete {
                    Label("Some sub-sheet files are missing; open the whole project folder to update the board.",
                          systemImage: "exclamationmark.triangle")
                        .foregroundStyle(.orange)
                } else if r.changes == 0, r.missingFootprints > 0 {
                    Label("Symbols without a footprint: \(Int(r.missingFootprints))", systemImage: "exclamationmark.triangle")
                        .foregroundStyle(.orange)
                } else if r.changes == 0 {
                    Label("The board is up to date with the schematic.", systemImage: "checkmark.circle")
                        .foregroundStyle(.green)
                } else {
                    Text("Changes to make: \(Int(r.changes))")
                        .font(.headline)
                }

                Text("Symbols: \(Int(r.symbols))")
                Text("Footprints on the board: \(Int(r.footprints))")
            }

            if r.missingFootprints > 0 || r.footprintsAdded > 0 {
                Section {
                    if let folder = store.library.folderName {
                        Text("Folder: \(folder)")
                    } else if store.library.packTitle == nil {
                        Text("No library folder chosen.")
                    }

                    if let pack = store.library.packTitle {
                        Text("Built-in library: \(pack)")
                    }

                    Button {
                        showFolderPicker = true
                    } label: {
                        Label("Choose library folder", systemImage: "folder.badge.plus")
                    }
                } header: {
                    Text("Footprint libraries")
                } footer: {
                    Text("Missing footprints are added from a KiCad footprints folder that holds Library.pretty folders.")
                }
            }

            Section {
                ForEach(r.lines) { line in
                    Label {
                        Text(verbatim: line.text)
                            .font(.callout)
                    } icon: {
                        Image(systemName: line.isWarning ? "exclamationmark.triangle"
                                                         : line.isAction ? "arrow.right.circle" : "info.circle")
                            .foregroundStyle(line.isWarning ? Color.orange : line.isAction ? Color.accentColor : Color.secondary)
                    }
                }
            } header: {
                Text("Changes and messages")
            }
        }
    }
}
