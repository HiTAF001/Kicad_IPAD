import SwiftUI

/// YH0: line impedance calculator and the board's layer stack.
/// The models live in the C++ core (kp_calc_* closed forms, kp_field_* field solver); a copper
/// layer of the open board fills in the dielectric from its stackup (kp_board_trace_geometry).
struct ImpedanceSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss

    enum Structure: String, CaseIterable, Identifiable {
        case microstrip, coatedMicrostrip, groundedCoplanar, coplanar, stripline, diffMicrostrip, diffStripline

        var id: String { rawValue }
        var isPair: Bool { self == .diffMicrostrip || self == .diffStripline }
        var isStripline: Bool { self == .stripline || self == .diffStripline }
        var isCoplanar: Bool { self == .coplanar || self == .groundedCoplanar }
        /// No usable closed form: solved with the 2-D field solver, off the main thread.
        var usesFieldSolver: Bool { self == .coatedMicrostrip || isCoplanar }

        var title: LocalizedStringKey {
            switch self {
            case .microstrip: return LocalizedStringKey("Microstrip")
            case .coatedMicrostrip: return LocalizedStringKey("Coated microstrip")
            case .groundedCoplanar: return LocalizedStringKey("Grounded coplanar waveguide")
            case .coplanar: return LocalizedStringKey("Coplanar waveguide")
            case .stripline: return LocalizedStringKey("Stripline")
            case .diffMicrostrip: return LocalizedStringKey("Differential microstrip")
            case .diffStripline: return LocalizedStringKey("Differential stripline")
            }
        }
    }

    enum Goal: String, CaseIterable, Identifiable {
        case impedance, width

        var id: String { rawValue }
    }

    @State private var structure: Structure = .microstrip
    @State private var goal: Goal = .impedance
    @State private var layerName = ""          // "" = own values
    @State private var er = "4.5"
    @State private var height = "0.2"
    @State private var thickness = "0.035"
    @State private var gapAbove = ""           // stripline only; "" = centred
    @State private var width = "0.35"
    @State private var gap = "0.15"
    @State private var target = "50"
    @State private var frequency = "1"
    @State private var coverThickness = "0.01"   // coated microstrip: over the trace top
    @State private var coverEr = "3.3"
    @State private var fieldResult: Result?
    @State private var solving = false
    @State private var loaded = false
    @State private var showClasses = false
    @State private var showStackupEditor = false

    private var board: LoadedBoard? {
        guard let b = store.board, !b.isSchematic, !b.isFabrication else { return nil }
        return b
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    Picker("Line", selection: $structure) {
                        ForEach(Structure.allCases) { s in
                            Text(s.title).tag(s)
                        }
                    }

                    Picker("Calculate", selection: $goal) {
                        Text("Impedance").tag(Goal.impedance)
                        Text("Width").tag(Goal.width)
                    }
                    .pickerStyle(.segmented)
                }

                if let board {
                    layerSection(board)
                }

                Section {
                    numberRow("Relative permittivity (εr)", $er, unit: nil)
                    numberRow(heightTitle, $height, unit: "mm")
                    numberRow("Copper thickness", $thickness, unit: "mm")

                    if structure.isStripline {
                        numberRow("Gap above the trace", $gapAbove, unit: "mm", placeholder: "centred")
                    }

                    if structure == .coatedMicrostrip {
                        numberRow("Cover over the trace", $coverThickness, unit: "mm")
                        numberRow("Cover εr", $coverEr, unit: nil)
                    }
                } header: {
                    Text("Dielectric")
                } footer: {
                    if structure.isStripline {
                        Text("Plane spacing is from plane to plane, the trace's copper included. Leave the gap empty for a trace centred between the planes.")
                    } else if structure == .coatedMicrostrip {
                        Text("A flat cover over the substrate that also fills the space beside the trace: solder mask, or the next dielectric with its εr for an embedded microstrip.")
                    } else if structure == .coplanar {
                        Text("No plane under the substrate: air below it.")
                    }
                }

                Section {
                    if goal == .impedance {
                        numberRow("Width", $width, unit: "mm")
                    } else {
                        numberRow(structure.isPair ? "Target differential impedance" : "Target impedance", $target,
                                  unit: "Ω")
                    }

                    if structure.isPair {
                        numberRow("Gap between the traces", $gap, unit: "mm")
                    } else if structure.isCoplanar {
                        numberRow("Gap to the ground copper", $gap, unit: "mm")
                    }

                    if !structure.usesFieldSolver {
                        numberRow("Frequency", $frequency, unit: "GHz")
                    }
                } header: {
                    Text("Trace")
                } footer: {
                    if structure.isCoplanar {
                        Text("The ground copper on both sides of the trace reaches far out (a pour or wide tracks).")
                    }
                }

                resultSection

                if let board {
                    stackupSection(board)

                    Section {
                        NavigationLink {
                            NetClassImpedanceView()
                        } label: {
                            Label("Net class impedance", systemImage: "list.bullet.rectangle")
                        }
                    } footer: {
                        Text("Target impedance per net class, kept as width rules that KiCad's design rule check uses.")
                    }
                }
            }
            .navigationTitle("Impedance")
            .navigationDestination(isPresented: $showClasses) {
                NetClassImpedanceView()
            }
            .navigationDestination(isPresented: $showStackupEditor) {
                StackupEditorView()
            }
            .navigationBarTitleDisplayMode(.inline)
            .task(id: fieldInput) {
                // field solutions take a moment: wait for the typing to settle, solve off the main thread
                guard let input = fieldInput else {
                    fieldResult = nil
                    solving = false
                    return
                }

                solving = true
                try? await Task.sleep(nanoseconds: 300_000_000)

                guard !Task.isCancelled else { return }

                let out = await Task.detached(priority: .userInitiated) { FieldLineSolver.solve(input) }.value

                guard !Task.isCancelled else { return }

                var r = Result()
                r.width = out.width
                r.z0 = out.z0
                r.epsEven = out.epsEff
                r.delayEven = out.delayPsPerCm
                fieldResult = out.width > 0 && !(out.z0 > 0) ? nil : r
                solving = false
            }
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
            .onAppear {
                guard !loaded else { return }
                loaded = true

                if let line = UserDefaults.standard.string(forKey: "NetloomImpedanceLine"),   // CI screenshots
                   let s = Structure(rawValue: line) {
                    structure = s
                }

                // -NetloomImpedanceTarget "z0 zdiff gap" (CI screenshot): the net class screen
                if board != nil, UserDefaults.standard.string(forKey: "NetloomImpedanceTarget") != nil {
                    showClasses = true
                }

                // -NetloomStackupEditor YES (CI screenshot): the stackup editor
                if board != nil, UserDefaults.standard.bool(forKey: "NetloomStackupEditor") {
                    showStackupEditor = true
                }

                // Start from the first copper layer of the open board.
                if let first = board?.stackup.layers.first(where: { $0.isCopper }) {
                    apply(layer: first.name)
                }
            }
        }
    }

    // MARK: - Sections

    private var heightTitle: LocalizedStringKey {
        if structure.isStripline {
            return LocalizedStringKey("Plane spacing")
        }

        return structure == .coplanar ? LocalizedStringKey("Substrate thickness")
            : LocalizedStringKey("Dielectric height")
    }

    @ViewBuilder
    private func layerSection(_ board: LoadedBoard) -> some View {
        let stack = board.stackup
        let copper = stack.layers.filter { $0.isCopper }
        let selected = selectedLayer(board)

        Section {
            Picker("Board layer", selection: Binding(get: { selected }, set: { apply(layer: $0) })) {
                Text("Own values").tag("")

                ForEach(copper) { l in
                    Text(verbatim: l.name).tag(l.name)
                }
            }
        } footer: {
            if !selected.isEmpty {
                let g = board.traceGeometry(layer: selected)

                switch g.kind {
                case .microstrip:
                    Text("Outer layer over the next copper layer as its plane.")
                case .stripline:
                    Text("Inner layer between the copper layers above and below as planes; εr is the average of the dielectrics on both sides.")
                case .none:
                    Text("This layer has no copper layer next to it to use as a plane.")
                }
            } else if !stack.fromFile {
                Text("The board file has no stackup; KiCad's default stack is used.")
            }
        }
    }

    private var resultSection: some View {
        Section {
            if structure.usesFieldSolver && solving {
                HStack(spacing: 10) {
                    ProgressView()
                    Text("Solving the field…")
                        .foregroundStyle(.secondary)
                }
            } else if let r = structure.usesFieldSolver ? (fieldInput == nil ? nil : fieldResult) : result {
                if goal == .width {
                    if r.width > 0 {
                        resultRow("Width", millimetres(r.width), emphasised: true)
                    } else {
                        Text("No width in range gives this impedance.")
                            .foregroundStyle(.secondary)
                    }
                }

                if r.width > 0 {
                    if structure.isPair {
                        resultRow("Differential impedance", ohms(r.zDiff), emphasised: goal == .impedance)
                        resultRow("Odd-mode impedance", ohms(r.zOdd))
                        resultRow("Even-mode impedance", ohms(r.zEven))
                        resultRow("Common-mode impedance", ohms(r.zEven / 2))
                        resultRow("Effective εr (odd / even)",
                                  String(format: "%.3f / %.3f", r.epsOdd, r.epsEven))
                        resultRow("Delay (odd mode)", delay(r.delayOdd))
                    } else {
                        resultRow("Impedance", ohms(r.z0), emphasised: goal == .impedance)
                        resultRow("Effective εr", String(format: "%.3f", r.epsEven))
                        resultRow("Delay", delay(r.delayEven))
                    }
                }
            } else {
                Text("Enter positive values.")
                    .foregroundStyle(.secondary)
            }
        } header: {
            Text("Result")
        } footer: {
            if structure.usesFieldSolver {
                Text("2-D field solution: static values, without dispersion.")
            }
        }
    }

    @ViewBuilder
    private func stackupSection(_ board: LoadedBoard) -> some View {
        let stack = board.stackup

        Section {
            ForEach(stack.layers.filter { $0.thickness > 0 }) { l in
                HStack(alignment: .firstTextBaseline) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(verbatim: l.name)
                            .font(l.isCopper ? .body.weight(.semibold) : .body)

                        if !l.isCopper {
                            Text(verbatim: layerDetails(l))
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                    }

                    Spacer()
                    Text(verbatim: millimetres(l.thickness))
                        .monospacedDigit()
                        .foregroundStyle(.secondary)
                }
                .foregroundStyle(l.isCopper ? Color.orange : Color.primary)
            }

            resultRow("Total thickness", millimetres(stack.layers.reduce(0) { $0 + $1.thickness }))

            if store.canEditStackup {
                NavigationLink {
                    StackupEditorView()
                } label: {
                    Label("Edit stackup", systemImage: "square.3.layers.3d")
                }
            }
        } header: {
            Text("Stackup")
        } footer: {
            if !stack.fromFile {
                Text("KiCad's default stack for this board (no stackup in the file).")
            }
        }
    }

    // MARK: - Calculation

    private struct Result {
        var width = 0.0
        var z0 = 0.0, zDiff = 0.0, zOdd = 0.0, zEven = 0.0
        var epsEven = 0.0, epsOdd = 0.0
        var delayEven = 0.0, delayOdd = 0.0
    }

    /// Closed-form structures; the field-solver ones come from `fieldResult`.
    private var result: Result? {
        guard !structure.usesFieldSolver, let er = number(er), er >= 1, let h = number(height), let t = nonNegative(thickness),
              let f = number(frequency) else { return nil }

        let freq = f * 1e9
        let a = structure.isStripline ? nonNegative(gapAbove) : nil
        let centredA = (h - t) / 2
        let striplineA = a ?? centredA

        if structure.isStripline, striplineA + t >= h {
            return nil
        }

        var r = Result()

        switch structure {
        case .microstrip, .stripline:
            if goal == .impedance {
                guard let w = number(width) else { return nil }
                r.width = w
            } else {
                guard let z = number(target) else { return nil }
                r.width = structure == .microstrip
                    ? kp_calc_microstrip_width(er, h, t, z, freq)
                    : kp_calc_stripline_width(er, h, t, z, striplineA, freq)
            }

            guard r.width > 0 else { return r }

            let line = structure == .microstrip
                ? kp_calc_microstrip(er, h, t, r.width, freq)
                : kp_calc_stripline(er, h, t, r.width, striplineA, freq)
            r.z0 = line.z0
            r.epsEven = line.eps_eff
            r.delayEven = line.delay_ps_per_cm

        case .diffMicrostrip, .diffStripline:
            guard let s = number(gap) else { return nil }

            // a < 0 asks the core for a centred pair
            let pairA = a ?? -1

            if goal == .impedance {
                guard let w = number(width) else { return nil }
                r.width = w
            } else {
                guard let z = number(target) else { return nil }
                r.width = structure == .diffMicrostrip
                    ? kp_calc_coupled_microstrip_width(er, h, t, z, s, freq)
                    : kp_calc_coupled_stripline_width(er, h, t, z, s, pairA, freq)
            }

            guard r.width > 0 else { return r }

            let pair = structure == .diffMicrostrip
                ? kp_calc_coupled_microstrip(er, h, t, r.width, s, freq)
                : kp_calc_coupled_stripline(er, h, t, r.width, s, pairA, freq)
            r.zDiff = pair.z_diff
            r.zOdd = pair.z0_odd
            r.zEven = pair.z0_even
            r.epsOdd = pair.eps_eff_odd
            r.epsEven = pair.eps_eff_even
            r.delayOdd = pair.delay_odd_ps_per_cm
            r.delayEven = pair.delay_even_ps_per_cm

        case .coatedMicrostrip, .groundedCoplanar, .coplanar:
            return nil
        }

        return r.z0.isFinite && r.zDiff.isFinite ? r : nil
    }

    /// What the field solver needs, nil while a value is missing (also the solve's task id).
    private var fieldInput: FieldLineInput? {
        guard structure.usesFieldSolver, let er = number(er), er >= 1, let h = number(height),
              let t = nonNegative(thickness) else { return nil }

        var input = FieldLineInput(kind: .coated, er: er, height: h, thickness: t)

        if goal == .impedance {
            guard let w = number(width) else { return nil }
            input.width = w
        } else {
            guard let z = number(target) else { return nil }
            input.target = z
        }

        switch structure {
        case .coatedMicrostrip:
            guard let d = nonNegative(coverThickness), let e = number(coverEr), e >= 1 else { return nil }
            input.cover = d
            input.coverEr = e
        case .groundedCoplanar, .coplanar:
            guard let s = number(gap) else { return nil }
            input.kind = structure == .coplanar ? .coplanar : .groundedCoplanar
            input.gap = s
        default:
            return nil
        }

        return input
    }

    /// The board layer whose values are in the fields; "" once they were changed by hand.
    private func selectedLayer(_ board: LoadedBoard) -> String {
        guard !layerName.isEmpty else { return "" }

        let g = board.traceGeometry(layer: layerName)
        let centred = abs(g.gapAbove - (g.height - g.thickness) / 2) < 1e-6
        let same = er == formatNumber(g.epsilonR) && height == formatMillimetres(g.height)
            && thickness == formatMillimetres(g.thickness)
            && (g.kind != .stripline || gapAbove == (centred ? "" : formatMillimetres(g.gapAbove)))
        return same ? layerName : ""
    }

    /// Fills the dielectric from a copper layer of the board ("" = keep own values).
    private func apply(layer: String) {
        layerName = layer

        guard !layer.isEmpty, let board else { return }

        let g = board.traceGeometry(layer: layer)

        guard g.kind != .none else { return }

        er = formatNumber(g.epsilonR)
        height = formatMillimetres(g.height)
        thickness = formatMillimetres(g.thickness)

        let pair = structure.isPair

        if g.kind == .stripline {
            structure = pair ? .diffStripline : .stripline
            let centred = abs(g.gapAbove - (g.height - g.thickness) / 2) < 1e-6
            gapAbove = centred ? "" : formatMillimetres(g.gapAbove)
        } else {
            // outer layer: keep a coated or coplanar line, the mask is its cover
            if !(structure == .coatedMicrostrip || structure.isCoplanar) {
                structure = pair ? .diffMicrostrip : .microstrip
            }

            gapAbove = ""

            if let mask = solderMask(board, over: layer) {
                coverThickness = formatMillimetres(mask.thickness)
                coverEr = formatNumber(mask.epsilonR)
            }
        }
    }

    /// The solder mask on an outer copper layer, from the stackup (the layer next to it).
    private func solderMask(_ board: LoadedBoard, over copper: String) -> StackupLayer? {
        let layers = board.stackup.layers

        guard let i = layers.firstIndex(where: { $0.name == copper }) else { return nil }

        return [i - 1, i + 1]
            .filter { layers.indices.contains($0) }
            .map { layers[$0] }
            .first { $0.type.contains("Solder Mask") && $0.thickness > 0 }
    }

    // MARK: - Rows and formatting

    private func numberRow(_ title: LocalizedStringKey, _ text: Binding<String>, unit: String?,
                           placeholder: LocalizedStringKey? = nil) -> some View {
        HStack {
            Text(title)
            Spacer()
            TextField(placeholder ?? "", text: text)
                .keyboardType(.decimalPad)
                .multilineTextAlignment(.trailing)
                .frame(maxWidth: 120)

            if let unit {
                Text(verbatim: unit)
                    .foregroundStyle(.secondary)
                    .frame(minWidth: 32, alignment: .leading)
            }
        }
    }

    private func resultRow(_ title: LocalizedStringKey, _ value: String, emphasised: Bool = false) -> some View {
        HStack {
            Text(title)
            Spacer()
            Text(verbatim: value)
                .monospacedDigit()
                .font(emphasised ? .title3.weight(.semibold) : .body)
        }
    }

    private func layerDetails(_ l: StackupLayer) -> String {
        var parts: [String] = []

        if !l.material.isEmpty {
            parts.append(l.material)
        }

        parts.append("εr " + formatNumber(l.epsilonR))

        if l.isDielectric {
            parts.append("tan δ " + formatNumber(l.lossTangent))
        }

        if l.sublayers > 1 {
            parts.append("×\(l.sublayers)")
        }

        return parts.joined(separator: " · ")
    }

    private func number(_ text: String) -> Double? {
        parseMillimetres(text)
    }

    private func nonNegative(_ text: String) -> Double? {
        let t = text.trimmingCharacters(in: .whitespaces).replacingOccurrences(of: ",", with: ".")
        guard let v = Double(t), v.isFinite, v >= 0 else { return nil }
        return v
    }

    private func formatNumber(_ v: Double) -> String {
        String(format: "%g", (v * 10_000).rounded() / 10_000)
    }

    private func millimetres(_ v: Double) -> String {
        String(format: "%.4g mm", v)
    }

    private func ohms(_ v: Double) -> String {
        String(format: "%.2f Ω", v)
    }

    private func delay(_ psPerCm: Double) -> String {
        String(format: "%.2f ps/cm · %.1f ps/in", psPerCm, psPerCm * 2.54)
    }
}


/// A line for the field solver (kp_field_*), sendable to a background task.
struct FieldLineInput: Equatable, Sendable {
    enum Kind: Equatable, Sendable { case coated, groundedCoplanar, coplanar }

    var kind: Kind
    var er: Double
    var height: Double
    var thickness: Double
    var width: Double?          // nil: solve the width for `target`
    var target = 0.0
    var gap = 0.0               // coplanar: to the ground copper
    var cover = 0.0             // coated: over the trace top
    var coverEr = 1.0
}

struct FieldLineOutput: Sendable {
    var width = 0.0             // 0: no width in range reaches the target
    var z0 = 0.0
    var epsEff = 0.0
    var delayPsPerCm = 0.0
}

/// Runs the core's 2-D field solver: a fraction of a second per line, a few solves for a width.
enum FieldLineSolver {
    static func solve(_ i: FieldLineInput) -> FieldLineOutput {
        let grounded: Int32 = i.kind == .coplanar ? 0 : 1
        var out = FieldLineOutput()

        if let w = i.width {
            out.width = w
        } else if i.kind == .coated {
            out.width = kp_field_covered_microstrip_width(i.er, i.height, i.thickness, i.target, i.cover, i.coverEr)
        } else {
            out.width = kp_field_coplanar_width(i.er, i.height, i.thickness, i.target, i.gap, grounded)
        }

        guard out.width > 0 else { return out }

        let z = i.kind == .coated
            ? kp_field_covered_microstrip(i.er, i.height, i.thickness, out.width, i.cover, i.coverEr)
            : kp_field_coplanar(i.er, i.height, i.thickness, out.width, i.gap, grounded)
        out.z0 = z.z0
        out.epsEff = z.eps_eff
        out.delayPsPerCm = z.delay_ps_per_cm
        return out
    }
}
