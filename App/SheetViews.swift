// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Sub-sheets and buses on a schematic: the new sheet's name and file, new names for sheets and labels,
// taking nets out of a bus, and the buttons for all of it on the selection card.

import SwiftUI

/// Name of a new sub-sheet, and which file it shows.
struct NewSheetSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @State private var name = ""
    @State private var file = "" // empty: a new one
    @FocusState private var focused: Bool

    private var trimmed: String { name.trimmingCharacters(in: .whitespacesAndNewlines) }

    var body: some View {
        let files = store.schematicSheetFiles

        NavigationStack {
            Form {
                Section {
                    TextField("Sheet name", text: $name)
                        .focused($focused)
                        .autocorrectionDisabled()
                        .submitLabel(.done)
                        .onSubmit { submit() }
                }

                if !files.isEmpty {
                    Section {
                        Picker("File", selection: $file) {
                            Text("New file").tag("")

                            ForEach(files, id: \.self) { name in
                                Text(verbatim: name).tag(name)
                            }
                        }
                    } footer: {
                        Text("A file can be on several sheets: a change in it shows on all of them.")
                    }
                }
            }
            .navigationTitle("Add sheet")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Add") { submit() }
                        .disabled(trimmed.isEmpty || !store.canEdit)
                }
            }
            .onAppear { focused = true }
        }
    }

    private func submit() {
        guard !trimmed.isEmpty, store.canEdit else { return }

        store.addSchematicSheet(name: trimmed, file: file.isEmpty ? nil : file)
        dismiss()
    }
}

/// Another name for the selected sheet or label.
struct RenameSchematicItemSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @State private var item: PickedItem?
    @State private var before = ""
    @State private var name = ""
    @FocusState private var focused: Bool

    private var trimmed: String { name.trimmingCharacters(in: .whitespacesAndNewlines) }

    var body: some View {
        NavigationStack {
            Form {
                TextField("Name", text: $name)
                    .focused($focused)
                    .autocorrectionDisabled()
                    .textInputAutocapitalization(.never)
                    .submitLabel(.done)
                    .onSubmit { submit() }
            }
            .navigationTitle("Rename")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Save") { submit() }
                        .disabled(trimmed.isEmpty || trimmed == before || !store.canEdit)
                }
            }
            .onAppear {
                guard item == nil, let target = store.schematicRenameItem else { return }

                item = target.item
                before = target.name
                name = target.name
                focused = true
            }
        }
    }

    private func submit() {
        guard let item, !trimmed.isEmpty, trimmed != before, store.canEdit else { return }

        store.renameSchematicItem(item, to: trimmed)
        dismiss()
    }
}

/// The nets of the selected bus: the chosen ones leave it side by side, each with its label.
struct BusNetsSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @State private var nets: [String] = []
    @State private var isFlat = true
    @State private var chosen: Set<String> = []
    @State private var near = false

    var body: some View {
        NavigationStack {
            Form {
                if nets.isEmpty {
                    Text("The bus has no name yet. Put a label such as D[0..7] on it first.")
                        .foregroundStyle(.secondary)
                } else {
                    Section {
                        Picker("Side", selection: $near) {
                            Text(isFlat ? "Above" as LocalizedStringKey : "Left").tag(true)
                            Text(isFlat ? "Below" as LocalizedStringKey : "Right").tag(false)
                        }
                        .pickerStyle(.segmented)
                    }

                    Section {
                        ForEach(nets, id: \.self) { net in
                            Button {
                                if chosen.contains(net) {
                                    chosen.remove(net)
                                } else {
                                    chosen.insert(net)
                                }
                            } label: {
                                HStack {
                                    Text(verbatim: net)
                                        .foregroundStyle(Color.primary)
                                    Spacer()

                                    if chosen.contains(net) {
                                        Image(systemName: "checkmark")
                                    }
                                }
                                .contentShape(Rectangle())
                            }
                            .accessibilityAddTraits(chosen.contains(net) ? .isSelected : [])
                        }
                    } header: {
                        HStack {
                            Text("Nets")
                            Spacer()
                            Button("Select all") { chosen = Set(nets) }
                                .font(.footnote)
                                .textCase(nil)
                        }
                    }
                }
            }
            .navigationTitle("Take nets out")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Add") {
                        store.takeOutOfBus(nets.filter { chosen.contains($0) }, near: near)
                        dismiss()
                    }
                    .disabled(chosen.isEmpty || !store.canEdit)
                }
            }
            .onAppear {
                guard nets.isEmpty, let bus = store.schematicBus else { return }

                nets = bus.nets
                isFlat = bus.isFlat
            }
        }
    }
}

/// What the selection card offers for a sheet, a label or a bus while editing.
struct SchematicItemButtons: View {
    @EnvironmentObject private var store: BoardStore

    var body: some View {
        FlowLayout {
            if store.schematicNeedsFootprint {
                Button {
                    store.activeSheet = .fields
                } label: {
                    Label("Choose footprint", systemImage: "square.grid.3x3")
                        .font(.callout)
                }
                .buttonStyle(.borderedProminent)
            }

            if store.schematicRenameItem != nil {
                Button {
                    store.activeSheet = .schRename
                } label: {
                    Label("Rename", systemImage: "pencil")
                        .font(.callout)
                }
                .buttonStyle(.bordered)
            }

            if let pins = store.schematicMissingPins {
                Button {
                    store.importSheetPins()
                } label: {
                    Label("Import pins (\(Int(pins.count)))", systemImage: "arrow.down.to.line")
                        .font(.callout)
                }
                .buttonStyle(.bordered)
            }

            if store.schematicBus != nil {
                Button {
                    store.activeSheet = .schBusNets
                } label: {
                    Label("Take nets out", systemImage: "arrow.triangle.branch")
                        .font(.callout)
                }
                .buttonStyle(.bordered)
            }

            if let label = store.schematicLabelShape {
                Menu {
                    ForEach(SchematicLabelShape.allCases) { shape in
                        Button {
                            store.setSchematicLabelShape(shape)
                        } label: {
                            if shape == label.shape {
                                Label(shape.title, systemImage: "checkmark")
                            } else {
                                Text(verbatim: shape.title)
                            }
                        }
                    }
                } label: {
                    Label(label.shape.title, systemImage: "arrow.left.arrow.right")
                        .font(.callout)
                }
                .buttonStyle(.bordered)
                .accessibilityLabel("Direction")
            }
        }
    }
}
