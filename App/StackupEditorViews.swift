import SwiftUI

/// YH0 stackup editor: thickness of copper, dielectric and solder mask layers, material, relative
/// permittivity and loss tangent of dielectrics (per sublayer) and masks, and the copper finish.
/// Applied as one undo step (kp_edit_set_stackup); the board thickness follows the stack total.
struct StackupEditorView: View {
    @EnvironmentObject private var store: BoardStore

    /// Text fields of one (sub)layer.
    fileprivate struct Draft: Equatable {
        var thickness = ""
        var material = ""
        var epsilonR = ""
        var lossTangent = ""
    }

    fileprivate struct Row: Identifiable {
        let id: String           // "layer/sub"
        let layer: Int
        let sub: Int
        let name: String
        let type: String
        let subCount: Int
        let original: StackupSublayer

        var isCopper: Bool { type == "copper" }
        var isDielectric: Bool { type == "core" || type == "prepreg" }
        var isMask: Bool { type.contains("Solder Mask") }
    }

    private struct Preset: Hashable {
        let label: String
        let mm: Double
    }

    /// Copper weights: 1 oz/ft² = 35 um.
    private static let copperPresets = [Preset(label: "½ oz", mm: 0.0175), Preset(label: "1 oz", mm: 0.035),
                                        Preset(label: "2 oz", mm: 0.07)]

    static let finishes = ["None", "HAL SnPb", "HAL lead-free", "ENIG", "ENEPIG", "Hard gold", "Immersion tin",
                           "Immersion nickel", "Immersion gold", "Immersion silver", "HT_OSP", "OSP", "User defined"]

    @State private var rows: [Row] = []
    @State private var drafts: [String: Draft] = [:]
    @State private var finish = ""
    @State private var originalFinish = ""
    @State private var fromFile = true

    var body: some View {
        Form {
            if rows.isEmpty {
                Text("Open a board to edit its stackup.")
                    .foregroundStyle(.secondary)
            }

            ForEach(rows) { row in
                Section {
                    if row.subCount > 1 {
                        Text("Sublayer \(Int(row.sub + 1)) of \(Int(row.subCount))")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }

                    rowFields(row)
                } header: {
                    if row.sub == 0 {
                        Text(verbatim: "\(row.name) · \(row.type)")
                    }
                }
            }

            if !rows.isEmpty {
                Section {
                    Picker("Copper finish", selection: $finish) {
                        ForEach(finishChoices, id: \.self) { f in
                            Text(verbatim: f).tag(f)
                        }
                    }

                    HStack {
                        Text("Total thickness")
                        Spacer()
                        Text(verbatim: String(format: "%.4f mm", total))
                            .monospacedDigit()
                            .foregroundStyle(.secondary)
                    }
                } footer: {
                    VStack(alignment: .leading, spacing: 6) {
                        Text("The board thickness follows the stack total, as in KiCad's stackup dialog. Only the stackup in the file changes; Undo takes the whole change back.")

                        if !fromFile {
                            Text("The file has no stackup yet: KiCad's default stack is written with your changes.")
                        }
                    }
                }
            }
        }
        .navigationTitle("Edit stackup")
        .toolbar {
            ToolbarItem(placement: .primaryAction) {
                Button("Apply") { apply() }
                    .disabled(changes.isEmpty && finish == originalFinish || hasInvalidField || !store.canEditStackup)
            }
        }
        .onAppear { load() }
        .onChange(of: store.board.map { ObjectIdentifier($0) }) { _ in
            // the board was rebuilt (this edit, undo, a reload): show what the file holds now
            load()
        }
    }

    // MARK: - Rows

    @ViewBuilder
    private func rowFields(_ row: Row) -> some View {
        field("Thickness", binding(row.id, \.thickness), unit: "mm")

        if row.isCopper {
            HStack {
                ForEach(Self.copperPresets, id: \.self) { p in
                    Button {
                        drafts[row.id]?.thickness = format(p.mm)
                    } label: {
                        Text(verbatim: p.label)
                    }
                    .buttonStyle(.bordered)
                }
            }
        }

        if row.isDielectric || row.isMask {
            HStack {
                Text("Material")
                Spacer()
                TextField("", text: binding(row.id, \.material))
                    .multilineTextAlignment(.trailing)
                    .autocorrectionDisabled()
                    .frame(maxWidth: 160)

                Menu {
                    ForEach(StackupMaterial.all.filter { $0.isMask == row.isMask }) { m in
                        Button {
                            pick(m, for: row.id)
                        } label: {
                            Text(verbatim: materialLabel(m))
                        }
                    }
                } label: {
                    Image(systemName: "list.bullet")
                }
                .accessibilityLabel(Text("Material library"))
            }

            field("Relative permittivity", binding(row.id, \.epsilonR), unit: "εr")
            field("Loss tangent", binding(row.id, \.lossTangent), unit: "tan δ")
        }
    }

    private func materialLabel(_ m: StackupMaterial) -> String {
        var s = m.name + String(format: " · εr %g", m.epsilonR)

        if let tan = m.lossTangent {
            s += String(format: " · tan δ %g", tan)
        }

        if m.frequencyGHz > 0 {
            s += String(format: " @ %g GHz", m.frequencyGHz)
        }

        return s
    }

    private func pick(_ m: StackupMaterial, for id: String) {
        drafts[id]?.material = m.name
        drafts[id]?.epsilonR = format(m.epsilonR)

        if let tan = m.lossTangent {
            drafts[id]?.lossTangent = format(tan)
        }
    }

    private var finishChoices: [String] {
        Self.finishes.contains(finish) || finish.isEmpty ? Self.finishes : [finish] + Self.finishes
    }

    // MARK: - State

    private func load() {
        guard let board = store.board, board.kind == .pcb else {
            rows = []
            return
        }

        let stack = board.stackup
        var newRows: [Row] = []
        var newDrafts: [String: Draft] = [:]

        for l in stack.layers where l.isCopper || l.isDielectric || l.type.contains("Solder Mask") {
            for sub in 0..<max(1, l.sublayers) {
                let s = board.stackupSub(layer: l.id, sub: sub)
                let row = Row(id: "\(l.id)/\(sub)", layer: l.id, sub: sub, name: l.name, type: l.type,
                              subCount: max(1, l.sublayers), original: s)
                newRows.append(row)
                newDrafts[row.id] = Draft(thickness: format(s.thickness), material: s.material,
                                          epsilonR: row.isCopper ? "" : format(s.epsilonR),
                                          lossTangent: row.isCopper ? "" : format(s.lossTangent))
            }
        }

        rows = newRows
        drafts = newDrafts
        fromFile = stack.fromFile
        originalFinish = board.copperFinish.isEmpty ? "None" : board.copperFinish
        finish = originalFinish
    }

    /// The fields that differ from the board, as changes.
    private var changes: [StackupChange] {
        rows.compactMap { row -> StackupChange? in
            guard let d = drafts[row.id] else { return nil }

            var c = StackupChange(layer: row.layer, sub: row.sub)
            let o = row.original

            if let t = number(d.thickness), abs(t - o.thickness) > 1e-9 {
                c.thickness = t
            }

            if !row.isCopper {
                let m = d.material.trimmingCharacters(in: .whitespaces)

                if m != o.material, !m.isEmpty {
                    c.material = m
                }

                if let e = number(d.epsilonR), abs(e - o.epsilonR) > 1e-9 {
                    c.epsilonR = e
                }

                if let tan = number(d.lossTangent), abs(tan - o.lossTangent) > 1e-9 {
                    c.lossTangent = tan
                }
            }

            let changed = c.thickness != nil || c.material != nil || c.epsilonR != nil || c.lossTangent != nil
            return changed ? c : nil
        }
    }

    private var hasInvalidField: Bool {
        rows.contains { row in
            guard let d = drafts[row.id] else { return false }

            if number(d.thickness) == nil {
                return true
            }

            return !row.isCopper && (number(d.epsilonR) == nil || number(d.lossTangent) == nil)
        }
    }

    private var total: Double {
        rows.reduce(0) { sum, row in sum + (number(drafts[row.id]?.thickness ?? "") ?? row.original.thickness) }
    }

    private func apply() {
        store.setStackup(changes, copperFinish: finish != originalFinish ? finish : nil)
    }

    // MARK: - Fields

    private func binding(_ id: String, _ key: WritableKeyPath<Draft, String>) -> Binding<String> {
        Binding(get: { drafts[id]?[keyPath: key] ?? "" },
                set: { drafts[id]?[keyPath: key] = $0 })
    }

    private func field(_ title: LocalizedStringKey, _ text: Binding<String>, unit: String) -> some View {
        HStack {
            Text(title)
            Spacer()
            TextField("", text: text)
                .keyboardType(.decimalPad)
                .multilineTextAlignment(.trailing)
                .frame(maxWidth: 110)
            Text(verbatim: unit)
                .foregroundStyle(.secondary)
                .frame(minWidth: 40, alignment: .leading)
        }
    }

    private func number(_ text: String) -> Double? {
        let t = text.trimmingCharacters(in: .whitespaces).replacingOccurrences(of: ",", with: ".")
        guard let v = Double(t), v.isFinite, v >= 0 else { return nil }
        return v
    }

    private func format(_ v: Double) -> String {
        String(format: "%g", (v * 1_000_000).rounded() / 1_000_000)
    }
}
