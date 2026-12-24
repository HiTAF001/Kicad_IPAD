import SwiftUI
import UniformTypeIdentifiers

/// Net class impedance targets, kept as per-layer width rules in the project's .kicad_dru, and length limits,
/// kept as length rules (kp_zrules, core/src/impedance_rules.h and length_rules.h; LengthRulesViews.swift).
/// KiCad's DRC and router use the same rules.
final class NetClassImpedance: ObservableObject {
    struct Target: Equatable {
        var z0 = 0.0          // ohm, 0 = none
        var zDiff = 0.0       // ohm, 0 = none
        var gap = 0.0         // mm
        var tolerance = 5.0   // percent of the impedance

        var isSet: Bool { z0 > 0 || (zDiff > 0 && gap > 0) }
    }

    struct Width: Identifiable {
        let id: Int
        let layer: String
        let kind: TraceGeometry.Kind
        let width, widthMin, widthMax: Double
        let pairWidth, pairMin, pairMax: Double
    }

    /// Limits for the length of each net, mm; 0 = none
    struct Limits: Equatable {
        var shortest = 0.0
        var longest = 0.0
        var difference = 0.0
        /// The difference counts between the two nets of a pair only, else to the longest net of the class
        var inPairs = true
        /// -1 = none
        var vias = -1

        var isSet: Bool { shortest > 0 || longest > 0 || difference > 0 || vias >= 0 }
    }

    struct NetLength: Identifiable {
        let id: Int
        let name: String
        let length: Double
    }

    private let handle: OpaquePointer
    private let board: LoadedBoard
    let classes: [String]
    @Published private(set) var targets: [Target]
    @Published private(set) var limits: [Limits]
    @Published private(set) var changed = false

    init(_ handle: OpaquePointer, board: LoadedBoard) {
        self.handle = handle
        self.board = board
        let count = Int(kp_zrules_class_count(handle))
        classes = (0..<count).map { String(cString: kp_zrules_class_name(handle, Int32($0))) }
        targets = (0..<count).map { i -> Target in
            let t = kp_zrules_target(handle, Int32(i))
            return Target(z0: t.z0, zDiff: t.z_diff, gap: t.gap, tolerance: t.tolerance)
        }
        limits = (0..<count).map { i -> Limits in
            let l = kp_zrules_limits(handle, Int32(i))
            return Limits(shortest: l.min, longest: l.max, difference: l.skew, inPairs: l.skew_in_pairs != 0,
                          vias: Int(l.max_vias))
        }
    }

    deinit {
        kp_zrules_free(handle)
    }

    func set(_ target: Target, for cls: Int) {
        guard targets.indices.contains(cls), targets[cls] != target else { return }

        targets[cls] = target
        changed = true
        kp_zrules_set_target(handle, Int32(cls),
                             kp_ztarget(z0: target.z0, z_diff: target.zDiff, gap: target.gap,
                                        tolerance: target.tolerance))
    }

    func setLimits(_ l: Limits, for cls: Int) {
        guard limits.indices.contains(cls), limits[cls] != l else { return }

        limits[cls] = l
        changed = true
        kp_zrules_set_limits(handle, Int32(cls),
                             kp_length_limits(min: l.shortest, max: l.longest, skew: l.difference,
                                              skew_in_pairs: l.inPairs ? 1 : 0, max_vias: Int32(l.vias)))
    }

    /// The class's nets with tracks, the shortest first.
    func lengths(for cls: Int) -> [NetLength] {
        let names = Dictionary(board.nets.map { ($0.id, $0.name) }, uniquingKeysWith: { a, _ in a })

        return board.classLengths(handle, cls).map { NetLength(id: $0.net, name: names[$0.net] ?? "", length: $0.length) }
    }

    /// How many there are, and the shortest and the longest length.
    func range(for cls: Int) -> (nets: Int, shortest: Double, longest: Double) {
        board.classRange(handle, cls)
    }

    /// Widths of a class on every copper layer, top to bottom.
    func widths(for cls: Int) -> [Width] {
        (0..<Int(kp_zrules_layer_count(handle))).map { l -> Width in
            let w = kp_zrules_width(handle, Int32(cls), Int32(l))
            let kind: TraceGeometry.Kind = w.kind == Int32(KP_TRACE_MICROSTRIP) ? .microstrip
                : w.kind == Int32(KP_TRACE_STRIPLINE) ? .stripline : .none
            return Width(id: l, layer: w.layer.map { String(cString: $0) } ?? "", kind: kind,
                         width: w.width, widthMin: w.width_min, widthMax: w.width_max,
                         pairWidth: w.pair_width, pairMin: w.pair_min, pairMax: w.pair_max)
        }
    }

    /// The .kicad_dru text with Netloom's block for the current targets, and the classes whose
    /// names a rule cannot hold.
    func designRules() -> (text: Data, skipped: String) {
        var length = 0
        var skipped: UnsafePointer<CChar>?

        guard let p = kp_zrules_dru(handle, &length, &skipped) else { return (Data(), "") }

        return (Data(bytes: p, count: length), skipped.map { String(cString: $0) } ?? "")
    }

    func markSaved() {
        changed = false
    }
}

/// The net classes of the open board's project with their impedance targets.
struct NetClassImpedanceView: View {
    @EnvironmentObject private var store: BoardStore
    @State private var model: NetClassImpedance?

    var body: some View {
        Group {
            if let model {
                NetClassImpedanceList(model: model)
            } else {
                Text("Open a board to set impedance targets for its net classes.")
                    .foregroundStyle(.secondary)
                    .padding()
            }
        }
        .navigationTitle("Net class impedance")
        .onAppear {
            if model == nil {
                model = store.netClassImpedance()
            }
        }
    }
}


private struct NetClassImpedanceList: View {
    @EnvironmentObject private var store: BoardStore
    @ObservedObject var model: NetClassImpedance
    @State private var demoClass = false

    var body: some View {
        Form {
            Section {
                ForEach(model.classes.indices, id: \.self) { i in
                    NavigationLink {
                        NetClassTargetView(model: model, index: i)
                    } label: {
                        HStack {
                            Text(verbatim: model.classes[i])
                            Spacer()
                            summary(model.targets[i])
                                .foregroundStyle(.secondary)
                                .monospacedDigit()
                        }
                    }
                }
            } header: {
                Text("Net classes")
            } footer: {
                if store.projectRulesName == nil {
                    Text("No project file next to the board: only the Default class is known.")
                }
            }

            DesignRulesSection(model: model) {
                Text("Each target becomes a width rule per copper layer in the project's custom rules (.kicad_dru), with the tolerance as its minimum and maximum width. KiCad's design rule check and router use these rules; other rules in the file stay as they are.")
            }
        }
        .navigationDestination(isPresented: $demoClass) {
            NetClassTargetView(model: model, index: 0)
        }
        .onAppear {
            // -NetloomImpedanceTarget "z0 zdiff gap" (CI screenshot): set on the first class and open it
            guard !demoClass, let demo = UserDefaults.standard.string(forKey: "NetloomImpedanceTarget"),
                  !model.classes.isEmpty else { return }

            let v = demo.split(separator: " ").compactMap { Double($0) }
            var t = NetClassImpedance.Target()
            t.z0 = v.count > 0 ? v[0] : 0
            t.zDiff = v.count > 1 ? v[1] : 0
            t.gap = v.count > 2 ? v[2] : 0
            model.set(t, for: 0)
            demoClass = true
        }
    }

    @ViewBuilder
    private func summary(_ t: NetClassImpedance.Target) -> some View {
        let z0 = String(format: "%g", t.z0)
        let zDiff = String(format: "%g", t.zDiff)

        if !t.isSet {
            Text("No target")
        } else if t.z0 > 0 && t.zDiff > 0 && t.gap > 0 {
            Text("\(z0) Ω · \(zDiff) Ω pair")
        } else if t.z0 > 0 {
            Text(verbatim: "\(z0) Ω")
        } else {
            Text("\(zDiff) Ω pair")
        }
    }
}


/// Writes the rules next to the board, or gives them as a file; note: what they do.
struct DesignRulesSection<Note: View>: View {
    @EnvironmentObject private var store: BoardStore
    @ObservedObject var model: NetClassImpedance
    @ViewBuilder let note: () -> Note

    @State private var exportData = Data()
    @State private var showExporter = false
    @State private var skippedNote = ""

    var body: some View {
        Section {
            if store.canSaveDesignRules {
                Button {
                    let rules = model.designRules()

                    if store.saveDesignRules(rules.text) {
                        model.markSaved()
                    }

                    skippedNote = rules.skipped
                } label: {
                    Label("Save to \(store.designRulesFileName)", systemImage: "square.and.arrow.down")
                }
                .disabled(!model.changed)
            } else {
                Button {
                    let rules = model.designRules()
                    exportData = rules.text
                    skippedNote = rules.skipped
                    showExporter = true
                } label: {
                    Label("Export \(store.designRulesFileName)", systemImage: "square.and.arrow.up")
                }
                .fileSaver(isPresented: $showExporter, name: { store.designRulesFileName }, data: { exportData }) { result in
                    if case .success = result {
                        model.markSaved()
                    }
                }
            }
        } footer: {
            VStack(alignment: .leading, spacing: 6) {
                note()

                if !store.canSaveDesignRules {
                    Text("The board was opened on its own: export the file and put it next to the board, or open the project folder.")
                }

                if !skippedNote.isEmpty {
                    Text("Left out, its name cannot be written in a rule: \(skippedNote)")
                        .foregroundStyle(.orange)
                }
            }
        }
    }
}


/// Targets of one net class and the widths they give on each copper layer.
private struct NetClassTargetView: View {
    @ObservedObject var model: NetClassImpedance
    let index: Int

    @State private var z0 = ""
    @State private var zDiff = ""
    @State private var gap = ""
    @State private var tolerance = ""
    @State private var loaded = false

    var body: some View {
        Form {
            Section {
                field("Single-ended impedance", $z0, unit: "Ω")
                field("Differential impedance", $zDiff, unit: "Ω")
                field("Gap between the traces", $gap, unit: "mm")
                field("Tolerance", $tolerance, unit: "%")
            } header: {
                Text("Target")
            } footer: {
                Text("Leave an impedance empty for no rule. A differential target needs the gap; its rule applies to the class's differential pairs.")
            }

            let target = model.targets[index]

            if target.isSet {
                Section {
                    ForEach(model.widths(for: index)) { w in
                        widthRow(w, target: target)
                    }
                } header: {
                    Text("Width per layer")
                } footer: {
                    Text("From the board's stackup: microstrip on outer layers (without solder mask, like KiCad's calculator), stripline on inner layers, at 1 GHz.")
                }
            }
        }
        .navigationTitle(Text(verbatim: model.classes[index]))
        .onAppear {
            guard !loaded else { return }

            loaded = true
            let t = model.targets[index]
            z0 = t.z0 > 0 ? format(t.z0) : ""
            zDiff = t.zDiff > 0 ? format(t.zDiff) : ""
            gap = t.gap > 0 ? format(t.gap) : ""
            tolerance = format(t.tolerance)
        }
        .onChange(of: [z0, zDiff, gap, tolerance]) { _ in
            apply()
        }
    }

    private func apply() {
        var t = NetClassImpedance.Target()
        t.z0 = number(z0) ?? 0
        t.zDiff = number(zDiff) ?? 0
        t.gap = number(gap) ?? 0
        t.tolerance = number(tolerance) ?? 5
        model.set(t, for: index)
    }

    @ViewBuilder
    private func widthRow(_ w: NetClassImpedance.Width, target: NetClassImpedance.Target) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack {
                Text(verbatim: w.layer)
                    .font(.body.weight(.semibold))
                Spacer()

                switch w.kind {
                case .microstrip:
                    Text("Microstrip").foregroundStyle(.secondary)
                case .stripline:
                    Text("Stripline").foregroundStyle(.secondary)
                case .none:
                    Text("No reference plane").foregroundStyle(.secondary)
                }
            }

            if w.kind != .none {
                if target.z0 > 0 {
                    rangeRow("Width", w.width, w.widthMin, w.widthMax)
                }

                if target.zDiff > 0 && target.gap > 0 {
                    rangeRow("Pair width", w.pairWidth, w.pairMin, w.pairMax)
                }
            }
        }
    }

    private func rangeRow(_ title: LocalizedStringKey, _ v: Double, _ lo: Double, _ hi: Double) -> some View {
        HStack {
            Text(title)
            Spacer()

            if v > 0 {
                Text(verbatim: lo > 0 && hi > 0
                     ? String(format: "%.3f mm (%.3f – %.3f)", v, lo, hi)
                     : String(format: "%.3f mm", v))
                    .monospacedDigit()
            } else {
                Text("Out of range")
                    .foregroundStyle(.orange)
            }
        }
        .font(.callout)
    }

    private func field(_ title: LocalizedStringKey, _ text: Binding<String>, unit: String) -> some View {
        HStack {
            Text(title)
            Spacer()
            TextField("", text: text)
                .numberKeyboard()
                .multilineTextAlignment(.trailing)
                .frame(maxWidth: 110)
            Text(verbatim: unit)
                .foregroundStyle(.secondary)
                .frame(minWidth: 28, alignment: .leading)
        }
    }

    private func number(_ text: String) -> Double? {
        let t = text.trimmingCharacters(in: .whitespaces).replacingOccurrences(of: ",", with: ".")
        guard let v = Double(t), v.isFinite, v >= 0 else { return nil }
        return v
    }

    private func format(_ v: Double) -> String {
        String(format: "%g", (v * 10_000).rounded() / 10_000)
    }
}
