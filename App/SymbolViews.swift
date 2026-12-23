// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Adding symbols to a schematic from KiCad's symbol library in the app.

import SwiftUI

/// A symbol read from the pack, ready to place.
private struct LoadedSymbol: Sendable {
    let id: FootprintID
    let text: Data
    let units: Int
}

/// Pick a symbol from KiCad's library, preview it, choose its unit and rotation, and place it in the
/// middle of the sheet. Matches `SymbolBrowserDialog` on Android.
struct SymbolBrowserSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    /// nil = all libraries.
    @State private var libraryName: String?
    @State private var search = ""
    @State private var matches = FootprintMatches()
    @State private var selected: FootprintID?
    @State private var symbol: LoadedSymbol?
    @State private var preview: LoadedBoard?
    @State private var previewToken = 0
    @State private var previewBounds: BoardBounds?
    @State private var previewError: String?
    @State private var unit = 1
    @State private var angle = 0
    @State private var started = false
    /// A copy of the symbol, open in the editor.
    @State private var editing: PartEditRequest?
    @FocusState private var searching: Bool

    private let pack = LibraryPack.symbols
    private static let maxListed = 500

    /// Searches the open library (or all of them) and shows the best match.
    private func refresh() {
        let found = pack?.search(search, library: libraryName, limit: Self.maxListed + 1) ?? []
        matches = FootprintMatches(items: Array(found.prefix(Self.maxListed)), more: found.count > Self.maxListed)
        selected = matches.items.first
    }

    var body: some View {
        NavigationStack {
            ListAndDetail(width: 260...360, share: searching ? 0.8 : 0.42) {
                listColumn
            } detail: { below in
                detailColumn(canvasHeight: below ? 150 : 300)
            }
            .navigationTitle("Add symbol")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Place") {
                        if let symbol {
                            store.placeSymbol(symbol.id, text: symbol.text, unit: min(unit, symbol.units), angle: angle)
                        }
                        dismiss()
                    }
                    .disabled(symbol == nil || !store.canEdit)
                }
            }
        }
        .onAppear {
            guard !started else { return }

            started = true
            // CI screenshots: -NetloomLibrarySearch "op amp"
            search = UserDefaults.standard.string(forKey: "NetloomLibrarySearch") ?? ""
            refresh()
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
            Picker("Library", selection: Binding(get: { libraryName ?? "" }, set: { name in
                libraryName = name.isEmpty ? nil : name
                search = ""
                refresh()
            })) {
                Text("All libraries").tag("")

                ForEach(pack?.libraries ?? [], id: \.self) { name in
                    Text(verbatim: name).tag(name)
                }
            }
            .pickerStyle(.menu)

            if let pack {
                Text("Built-in library: \(pack.title)")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else {
                Text("KiCad's symbol library is not in this build.")
                    .font(.caption)
                    .foregroundStyle(.orange)
            }

            TextField("Search symbols", text: $search)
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

                            if libraryName == nil {
                                Text(verbatim: item.library.wrappingName)
                                    .font(.caption)
                                    .foregroundStyle(Color.secondary)
                            }
                        }
                    }
                    .listRowBackground(selected == item ? Color.accentColor.opacity(0.18) : Color.clear)
                }

                if matches.more {
                    Text("The first \(matches.items.count) symbols are listed; search to find others.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
            .listStyle(.plain)
            .id((libraryName ?? "") + "\n" + search) // a new search starts at the top
        }
        .padding([.horizontal, .top], 12)
    }

    @ViewBuilder
    private func detailColumn(canvasHeight: CGFloat) -> some View {
        if let preview, let symbol {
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
                        Text(verbatim: symbol.id.id.wrappingName)
                            .font(.callout.monospaced())
                            .foregroundStyle(.secondary)

                        if symbol.units > 1 {
                            Picker("Unit", selection: $unit) {
                                ForEach(1...symbol.units, id: \.self) { u in
                                    Text(verbatim: Self.unitName(u)).tag(u)
                                }
                            }
                        }

                        Picker("Rotation", selection: $angle) {
                            ForEach([0, 90, 180, 270], id: \.self) { a in
                                Text(verbatim: "\(a)°").tag(a)
                            }
                        }
                        .pickerStyle(.segmented)
                    } footer: {
                        Text("Placed in a free spot near the middle of the sheet; drag it into place.")
                    }

                    Section {
                        Button {
                            editing = PartEditRequest(kind: .symbol, text: symbol.text, name: symbol.id.name)
                        } label: {
                            Label("Edit a copy", systemImage: "pencil.and.outline")
                        }
                    }
                }
                .frame(maxHeight: 320)
            }
        } else if let previewError {
            Text(previewError)
                .foregroundStyle(.orange)
                .padding()
        } else {
            Text("Pick a symbol from the list.")
                .foregroundStyle(.secondary)
                .padding()
        }
    }

    /// KiCad's unit names: A ... Z, then AA, AB ...
    static func unitName(_ unit: Int) -> String {
        var n = unit
        var out = ""

        while n > 0 {
            out.insert(Character(UnicodeScalar(UInt8(65 + (n - 1) % 26))), at: out.startIndex)
            n = (n - 1) / 26
        }

        return out
    }

    private func loadSelected() {
        guard let wanted = selected, let pack else {
            symbol = nil
            preview = nil
            return
        }

        previewError = nil

        Task {
            let outcome = await Task.detached(priority: .userInitiated) { () -> Result<(LoadedSymbol, LoadedBoard), Error> in
                guard let text = pack.symbol(wanted) else {
                    return .failure(NetloomError.message(String(localized: "The file could not be opened.")))
                }

                do {
                    let board = try LoadedBoard.loadSymbolPreview(text, name: wanted.name)
                    return .success((LoadedSymbol(id: wanted, text: text, units: LibraryPack.unitCount(of: text)), board))
                } catch {
                    return .failure(error)
                }
            }.value

            guard selected == wanted else { return }

            switch outcome {
            case .success(let (loaded, board)):
                symbol = loaded
                unit = 1
                preview = board
                previewBounds = board.bounds(of: .symbol(0), wholeNet: false).map {
                    BoardBounds(minX: $0.minX - 2.54, minY: $0.minY - 2.54, maxX: $0.maxX + 2.54, maxY: $0.maxY + 2.54)
                } ?? board.bounds
                previewToken += 1
            case .failure(let error):
                symbol = nil
                preview = nil
                previewError = error.localizedDescription
            }
        }
    }
}
