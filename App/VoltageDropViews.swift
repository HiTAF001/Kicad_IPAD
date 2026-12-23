// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Voltage drop: direct current in the copper of one net. The pads where it comes from and where it goes to
// are chosen in a sheet, the core works out the rest (core/src/copper_flow.cpp), and the board shows the
// copper by colour. Matches ui/VoltageDropViews.kt of the Android app.

import SwiftUI
import simd

struct FlowNet: Decodable, Identifiable, Sendable {
    let net: Int
    let name: String
    let pads: Int

    var id: Int { net }
}

struct FlowPad: Decodable, Sendable {
    let pad: Int
    /// "J1.2"; a pin made of several pads has the same name on each of them.
    let name: String
}

/// A pin that takes current; the amps as they were typed.
struct FlowLoad: Identifiable, Equatable {
    let name: String
    var text: String

    var id: String { name }

    var amps: Double? {
        Double(text.replacingOccurrences(of: ",", with: ".").trimmingCharacters(in: .whitespaces)).flatMap { $0 > 0 && $0 <= 1000 ? $0 : nil }
    }
}

struct FlowResult: Decodable, Sendable {
    struct Load: Decodable, Sendable {
        let name: String
        let amps: Double
        /// V below the source.
        let drop: Double
        let connected: Bool
    }

    struct Layer: Decodable, Sendable {
        let layer: Int
        let name: String
        /// mm2 of copper.
        let area: Double
    }

    let loads: [Load]
    let amps: Double
    let watts: Double
    let maxDrop: Double
    /// A/mm2 that all but 0.5 % of the copper stays below.
    let usualDensity: Double
    let holes: Int
    let holeAmps: Double
    let layers: [Layer]

    /// One entry for each pin, with the pad that loses most.
    var pins: [Load] {
        var order: [String] = []
        var worst: [String: Load] = [:]

        for load in loads {
            guard let known = worst[load.name] else {
                order.append(load.name)
                worst[load.name] = load
                continue
            }

            worst[load.name] = Load(name: load.name, amps: known.amps + load.amps, drop: max(known.drop, load.drop),
                                    connected: known.connected && load.connected)
        }

        return order.compactMap { worst[$0] }
    }
}

/// Triangles over the board, a colour for each step; the steps are drawn over each other.
struct FlowOverlay: Equatable, Sendable {
    struct Step: Sendable {
        let first: Int
        let count: Int
        let color: SIMD4<Float>
    }

    let id: UUID
    /// x, y in mm.
    let points: [Float]
    let steps: [Step]

    static func == (a: FlowOverlay, b: FlowOverlay) -> Bool { a.id == b.id }

    static let colors: [SIMD4<Float>] = (0 ..< KP_FLOW_STEPS).map { step in
        var rgb: [Float] = [0, 0, 0]
        kp_flow_color(step, &rgb)
        return SIMD4(rgb[0], rgb[1], rgb[2], 1)
    }
}

/// Owns a kp_flow; only FlowSolver uses it, except to stop a calculation.
final class FlowHandle: @unchecked Sendable {
    let pointer: OpaquePointer

    init() {
        pointer = kp_flow_create()
    }

    deinit {
        kp_flow_free(pointer)
    }
}

/// Works away from the main thread, one job after the other.
actor FlowSolver {
    private nonisolated let handle = FlowHandle()

    nonisolated func stop() {
        kp_flow_stop(handle.pointer)
    }

    /// The result, or why there is none (empty after stop).
    func solve(_ board: LoadedBoard, net: Int, sources: [Int], loads: [(pad: Int, amps: Double)],
               celsius: Double) -> (result: FlowResult?, error: String) {
        if let error = board.solveFlow(handle, net: net, sources: sources, loads: loads, celsius: celsius) {
            return (nil, error)
        }

        guard let json = kp_flow_result_json(handle.pointer),
              let result = try? JSONDecoder().decode(FlowResult.self, from: Data(String(cString: json).utf8)) else { return (nil, "") }

        return (result, "")
    }

    func overlay(layer: Int, shown: FlowModel.Shown) -> FlowOverlay {
        var points: [Float] = []
        var steps: [FlowOverlay.Step] = []

        for step in 0 ..< KP_FLOW_STEPS {
            var count: Int32 = 0

            guard let xy = kp_flow_map(handle.pointer, Int32(layer), shown.rawValue, step, &count), count > 0 else { continue }

            steps.append(FlowOverlay.Step(first: points.count / 2, count: Int(count), color: FlowOverlay.colors[Int(step)]))
            points.append(contentsOf: UnsafeBufferPointer(start: xy, count: 2 * Int(count)))
        }

        return FlowOverlay(id: UUID(), points: points, steps: steps)
    }
}

/// What was chosen, and the last result. Kept while the app runs.
@MainActor
final class FlowModel: ObservableObject {
    enum Shown: Int32, CaseIterable, Identifiable, Sendable {
        case drop = 0
        case density = 1

        var id: Int32 { rawValue }
    }

    @Published private(set) var nets: [FlowNet] = []
    /// The pins of the net in order, each once.
    @Published private(set) var pins: [String] = []
    @Published private(set) var net = 0
    @Published var sources: [String] = []
    @Published var loads: [FlowLoad] = []
    @Published var celsius = "20"
    @Published private(set) var running = false
    @Published private(set) var error = ""
    @Published private(set) var result: FlowResult?
    @Published private(set) var overlay: FlowOverlay?
    @Published private(set) var shown = Shown.drop
    /// Index in the layers of the result.
    @Published private(set) var layer = 0

    private weak var board: LoadedBoard?
    private var pads: [FlowPad] = []
    private let solver = FlowSolver()
    private var job = 0

    var netName: String { nets.first(where: { $0.net == net })?.name ?? "" }

    private var temperature: Double? {
        Double(celsius.replacingOccurrences(of: ",", with: ".").trimmingCharacters(in: .whitespaces)).flatMap { (-60 ... 250).contains($0) ? $0 : nil }
    }

    var temperatureIsValid: Bool { temperature != nil }

    var canCalculate: Bool {
        !running && !sources.isEmpty && !loads.isEmpty && loads.allSatisfy { $0.amps != nil } && temperature != nil
    }

    /// The map belongs to one board; an edited one is another.
    func isShown(on other: LoadedBoard?) -> Bool {
        result != nil && board != nil && board === other
    }

    /// Before the sheet opens. The choices stay as far as this board has them.
    func prepare(_ next: LoadedBoard, selection: PickedItem?) {
        if board !== next {
            let before = netName
            clear()
            board = next
            nets = next.flowNets()
            net = nets.first(where: { $0.name == before })?.net ?? 0
            readPads()
        }

        if let selection, sources.isEmpty, loads.isEmpty, nets.contains(where: { $0.net == Int(selection.net) }) {
            choose(net: Int(selection.net))

            if selection.itemType == .pad, let pad = pads.first(where: { $0.pad == Int(selection.index) }) {
                sources = [pad.name]
            }
        } else if net == 0, let first = nets.first {
            choose(net: first.net)
        }
    }

    func choose(net next: Int) {
        guard next != net else { return }

        net = next
        sources = []
        loads = []
        readPads()
    }

    private func readPads() {
        pads = net > 0 ? board?.flowPads(net: net) ?? [] : []
        var seen: Set<String> = []
        pins = pads.map(\.name).filter { seen.insert($0).inserted }
        sources = sources.filter(seen.contains)
        loads = loads.filter { seen.contains($0.name) }
    }

    /// Pins without a part in this calculation yet.
    var freePins: [String] {
        let used = Set(sources + loads.map(\.name))
        return pins.filter { !used.contains($0) }
    }

    func calculate(whenDone: @escaping () -> Void) {
        guard let board, canCalculate, let temperature else { return }

        let byName = Dictionary(grouping: pads, by: \.name).mapValues { $0.map(\.pad) }
        var wanted: [(pad: Int, amps: Double)] = []

        for load in loads {
            let same = byName[load.name] ?? []
            wanted += same.map { ($0, (load.amps ?? 0) / Double(same.count)) }
        }

        let from = sources.flatMap { byName[$0] ?? [] }
        let chosenNet = net
        let amounts = wanted
        clear()
        running = true
        job += 1
        let this = job

        Task {
            let answer = await solver.solve(board, net: chosenNet, sources: from, loads: amounts, celsius: temperature)

            guard this == job else { return }

            if let layers = answer.result?.layers {
                let largest = layers.indices.max(by: { layers[$0].area < layers[$1].area }) ?? 0
                let map = await solver.overlay(layer: largest, shown: shown)

                guard this == job else { return }

                layer = largest
                overlay = map
            }

            running = false
            error = answer.error
            result = answer.result

            if answer.result != nil {
                whenDone()
            }
        }
    }

    func show(_ next: Shown) {
        shown = next
        draw()
    }

    func show(layer next: Int) {
        layer = next
        draw()
    }

    private func draw() {
        let this = job
        let wantedLayer = layer
        let wantedKind = shown

        Task {
            let next = await solver.overlay(layer: wantedLayer, shown: wantedKind)

            if this == job, wantedLayer == layer, wantedKind == shown, result != nil {
                overlay = next
            }
        }
    }

    /// Takes the map off the board and ends a calculation; the choices stay.
    func clear() {
        solver.stop()
        job += 1
        running = false
        error = ""
        result = nil
        overlay = nil
    }

    /// Automatic pictures: a connector supplies three other parts.
    func chooseExample() {
        guard let source = pins.first(where: { $0.hasPrefix("P") || $0.hasPrefix("J") }) ?? pins.first else { return }

        let part = source.prefix(while: { $0 != "." })
        let others = pins.filter { !$0.hasPrefix(part + ".") }

        sources = [source]
        loads = Set([others.count / 4, others.count / 2, others.count - 1]).sorted().filter { others.indices.contains($0) }
            .map { FlowLoad(name: others[$0], text: "0.5") }
    }
}

private func volts(_ v: Double) -> String { v < 1 ? String(format: "%.2f mV", v * 1000) : String(format: "%.3f V", v) }
private func ohms(_ r: Double) -> String { r < 1 ? String(format: "%.2f mΩ", r * 1000) : String(format: "%.3f Ω", r) }
private func watts(_ p: Double) -> String { p < 1 ? String(format: "%.2f mW", p * 1000) : String(format: "%.3f W", p) }
private func density(_ j: Double) -> String { threeDigits(j) + " A/mm²" }

/// Three digits that count, without an exponent.
private func threeDigits(_ v: Double) -> String { String(format: v >= 100 ? "%.0f" : v >= 10 ? "%.1f" : "%.2f", v) }

/// Where the current comes from and goes to.
struct FlowSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @ObservedObject var model: FlowModel

    var body: some View {
        NavigationStack {
            Form {
                if model.nets.isEmpty {
                    Text("No net on this board has copper between two pads.")
                } else {
                    netSection
                    sourceSection
                    loadSection
                    conditions

                    if let result = model.result {
                        resultSection(result)
                    }
                }
            }
            .navigationTitle("Voltage drop")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Close") { dismiss() }
                }

                ToolbarItem(placement: .confirmationAction) {
                    if model.running {
                        ProgressView()
                    } else {
                        Button("Calculate") { model.calculate { dismiss() } }
                            .disabled(!model.canCalculate)
                    }
                }
            }
        }
        .opaquePresentation()
        .onAppear(perform: prepare)
        .onDisappear {
            if model.running {
                model.clear()
            }
        }
    }

    private func prepare() {
        guard let board = store.board, !board.isSchematic else { return }

        model.prepare(board, selection: store.selection?.item)

        // -NetloomFlowDemo sheet | map (CI screenshots)
        if let demo = UserDefaults.standard.string(forKey: "NetloomFlowDemo"), model.sources.isEmpty {
            model.chooseExample()

            if demo == "map" {
                model.calculate { dismiss() }
            }
        }
    }

    private var netSection: some View {
        Section {
            NavigationLink {
                ZoneNetPickerView(nets: model.nets.map { NetEntry(id: $0.net, name: $0.name) },
                                  selectedNet: Binding(get: { model.net }, set: { model.choose(net: $0) }), allowsNoNet: false)
            } label: {
                HStack {
                    Text("Net")
                    Spacer()
                    Text(verbatim: model.netName)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                        .truncationMode(.middle)
                }
            }
        }
    }

    private var sourceSection: some View {
        Section("Current comes from") {
            ForEach(model.sources, id: \.self) { name in
                HStack {
                    Text(verbatim: name)
                    Spacer()
                    removeButton { model.sources.removeAll { $0 == name } }
                }
            }

            addPad { model.sources.append($0) }
        }
    }

    private var loadSection: some View {
        Section("Current goes to") {
            ForEach(model.loads) { load in
                HStack {
                    Text(verbatim: load.name)
                    TextField("", text: amps(of: load.name))
                        .multilineTextAlignment(.trailing)
                        .keyboardType(.decimalPad)
                        .foregroundStyle(load.amps == nil ? Color.red : Color.primary)
                        .accessibilityLabel(Text(verbatim: load.name))
                    Text(verbatim: "A")
                        .foregroundStyle(.secondary)
                    removeButton { model.loads.removeAll { $0.name == load.name } }
                }
            }

            addPad { model.loads.append(FlowLoad(name: $0, text: "1")) }
        }
    }

    /// By name: a field that ends its work after its row was taken out finds nothing to change.
    private func amps(of name: String) -> Binding<String> {
        Binding {
            model.loads.first(where: { $0.name == name })?.text ?? ""
        } set: { text in
            if let index = model.loads.firstIndex(where: { $0.name == name }) {
                model.loads[index].text = text
            }
        }
    }

    private func addPad(_ add: @escaping (String) -> Void) -> some View {
        NavigationLink {
            FlowPinPicker(pins: model.freePins, pick: add)
        } label: {
            Label("Add pad", systemImage: "plus.circle.fill")
                .foregroundStyle(Color.accentColor)
        }
        .disabled(model.freePins.isEmpty)
    }

    private func removeButton(_ action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: "minus.circle.fill")
                .foregroundStyle(.red)
        }
        .buttonStyle(.borderless)
        .accessibilityLabel("Delete")
    }

    private var conditions: some View {
        Section {
            HStack {
                Text("Temperature of the copper")
                TextField("", text: $model.celsius)
                    .multilineTextAlignment(.trailing)
                    .keyboardType(.numbersAndPunctuation)
                    .foregroundStyle(model.temperatureIsValid ? Color.primary : Color.red)
                    .accessibilityLabel("Temperature of the copper")
                Text(verbatim: "°C")
                    .foregroundStyle(.secondary)
            }

            if !model.error.isEmpty {
                Label {
                    Text(verbatim: model.error)
                } icon: {
                    Image(systemName: "exclamationmark.triangle.fill")
                }
                .foregroundStyle(.orange)
            }
        } footer: {
            Text("Direct current in the copper of this one net, with its layers and plated holes. The way back through another net, and parts in between such as fuses or coils, are not in it.")
        }
    }

    private func resultSection(_ result: FlowResult) -> some View {
        Section("Result") {
            ForEach(result.pins, id: \.name) { pin in
                HStack {
                    Text(verbatim: pin.name)
                    Spacer()

                    if pin.connected {
                        VStack(alignment: .trailing) {
                            Text(verbatim: volts(pin.drop))
                            Text(verbatim: ohms(pin.drop / max(pin.amps, 1e-12)))
                                .font(.caption)
                        }
                        .foregroundStyle(.secondary)
                    } else {
                        Text("Not connected")
                            .foregroundStyle(.orange)
                    }
                }
            }

            resultRow("Power lost in the copper", watts(result.watts))
            resultRow("Largest current density, without sharp corners", density(result.usualDensity))

            if result.holes > 0 {
                resultRow("Largest current through one plated hole", threeDigits(result.holeAmps) + " A")
            }

            Button("Show on the board") { dismiss() }
        }
    }

    private func resultRow(_ title: LocalizedStringKey, _ value: String) -> some View {
        HStack {
            Text(title)
            Spacer()
            Text(verbatim: value)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.trailing)
        }
    }
}

private struct FlowPinPicker: View {
    @Environment(\.dismiss) private var dismiss
    let pins: [String]
    let pick: (String) -> Void
    @State private var query = ""

    private var filtered: [String] {
        let needle = query.trimmingCharacters(in: .whitespaces)
        return needle.isEmpty ? pins : pins.filter { $0.localizedCaseInsensitiveContains(needle) }
    }

    var body: some View {
        List(filtered, id: \.self) { name in
            Button {
                pick(name)
                dismiss()
            } label: {
                Text(verbatim: name)
                    .foregroundStyle(Color.primary)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .contentShape(Rectangle())
            }
        }
        .searchable(text: $query, placement: .navigationBarDrawer(displayMode: .always), prompt: Text(verbatim: "U1, J2.1…"))
        .autocorrectionDisabled()
        .textInputAutocapitalization(.never)
        .navigationTitle("Add pad")
        .navigationBarTitleDisplayMode(.inline)
    }
}

/// What the colours on the board mean, above it like the drawing bars.
struct FlowBar: View {
    @ObservedObject var model: FlowModel
    let result: FlowResult
    let openValues: () -> Void

    private var worst: String {
        guard let pin = result.pins.filter(\.connected).max(by: { $0.drop < $1.drop }) else { return "" }
        return "\(volts(pin.drop)) (\(pin.name))"
    }

    private var top: String {
        model.shown == .drop ? volts(result.maxDrop) : "≥ " + density(result.usualDensity)
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 8) {
                Image(systemName: "bolt")
                    .foregroundStyle(Color.accentColor)
                    .accessibilityHidden(true)

                VStack(alignment: .leading, spacing: 1) {
                    Text(verbatim: model.netName)
                        .font(.subheadline.weight(.semibold))
                        .lineLimit(1)
                        .truncationMode(.middle)
                    Text("Largest drop: \(worst)")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }

                Spacer(minLength: 0)

                NamedIconButton(String(localized: "Change values"), systemImage: "slider.horizontal.3") { openValues() }
                NamedIconButton(String(localized: "Close"), systemImage: "xmark", bubbleAlignment: .trailing) { model.clear() }
            }

            Picker("Voltage drop", selection: Binding(get: { model.shown }, set: { model.show($0) })) {
                Text("Voltage drop").tag(FlowModel.Shown.drop)
                Text("Current density").tag(FlowModel.Shown.density)
            }
            .pickerStyle(.segmented)

            HStack(spacing: 8) {
                Text(verbatim: "0")
                LinearGradient(colors: FlowOverlay.colors.map { Color(red: Double($0.x), green: Double($0.y), blue: Double($0.z)) },
                               startPoint: .leading, endPoint: .trailing)
                    .frame(height: 10)
                    .clipShape(Capsule())
                    .accessibilityHidden(true)
                Text(verbatim: top)

                if result.layers.count > 1 {
                    Picker("Layer", selection: Binding(get: { model.layer }, set: { model.show(layer: $0) })) {
                        ForEach(result.layers.indices, id: \.self) { index in
                            Text(verbatim: result.layers[index].name).tag(index)
                        }
                    }
                    .pickerStyle(.menu)
                    .fixedSize()
                }
            }
            .font(.caption.monospacedDigit())
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 8)
        .frame(maxWidth: 420)
        .floatingBarSurface(in: RoundedRectangle(cornerRadius: 22, style: .continuous))
        .padding(.horizontal, 8)
    }
}
