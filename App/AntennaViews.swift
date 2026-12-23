// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Antennas made of the board's own copper (kp_antenna_* in kpcore.h): sizes, a field calculation of the
// whole board, tuning, and the footprint. Matches core/Antenna.kt and ui/AntennaViews.kt on Android.

import SwiftUI

/// KP_ANTENNA_* in kpcore.h.
enum AntennaKind: Int32, CaseIterable, Identifiable, Sendable {
    case patch = 0, invertedF, monopole

    var id: Int32 { rawValue }

    var name: String {
        switch self {
        case .patch: return String(localized: "Patch")
        case .invertedF: return String(localized: "Inverted F")
        case .monopole: return String(localized: "Monopole")
        }
    }
}

/// What the antenna sits on (mm).
struct AntennaBase: Equatable {
    var er = 4.4
    var lossTangent = 0.02
    var height = 1.6
    var copper = 0.035
}

/// kp_antenna_shape_json: rectangles as x0, y0, x1, y1 in mm, y up.
struct AntennaShape: Decodable {
    let board: [Double]
    let front: [[Double]]
    let back: [[Double]]
    let vias: [[Double]]
    let feed: [Double]
}

/// kp_antenna_result_json.
struct AntennaResult: Decodable {
    let valid: Bool
    var frequency: Double?
    var best: Double?
    var bestDb: Double?
    var lower: Double?
    var upper: Double?
    var atDb: Double?
    var atR: Double?
    var atX: Double?
    var efficiency: Double?
    var gain: Double?
    var mhz: [Double]?
    var s11: [Double]?
    /// dB under the strongest direction, every 5 degrees from straight up.
    var cutX: [Double]?
    var cutY: [Double]?
    /// false: the limit of steps came before the fields had died away.
    var settled: Bool?
}

/// Owns a kp_antenna. The core locks it: progress and cancel are for other threads while it runs.
final class AntennaHandle: @unchecked Sendable {
    let pointer: OpaquePointer

    init?(kind: AntennaKind, mhz: Double, base: AntennaBase) {
        guard let p = kp_antenna_create(kind.rawValue, mhz, base.er, base.lossTangent, base.height, base.copper) else { return nil }

        pointer = p
    }

    deinit {
        kp_antenna_free(pointer)
    }
}

@MainActor
final class AntennaModel: ObservableObject {
    @Published private(set) var kind = AntennaKind.invertedF
    @Published private(set) var fields: [PartField] = []
    @Published private(set) var shape: AntennaShape?
    @Published private(set) var result: AntennaResult?
    /// 0...1 while it calculates.
    @Published private(set) var progress: Double?
    /// Counts the calculations that came to their end.
    @Published private(set) var finished = 0
    @Published private(set) var error: String?
    /// Grows with every change: text fields start again from the stored values.
    @Published private(set) var revision = 0

    private var handle: AntennaHandle?
    private var base = AntennaBase()
    private var boardName: String?
    private var mhz = 2450.0

    /// Starts from the dielectric of the open board; an antenna of the same board stays as it was.
    func start(board: LoadedBoard?) {
        let pcb = board.flatMap { $0.isSchematic || $0.isFabrication ? nil : $0 }

        guard handle == nil || (pcb != nil && pcb?.name != boardName) else { return }

        boardName = pcb?.name
        base = pcb?.antennaBase ?? AntennaBase()
        create()
    }

    private func create() {
        cancel()
        handle = AntennaHandle(kind: kind, mhz: mhz, base: base)
        error = nil
        refresh()
    }

    func setKind(_ next: AntennaKind) {
        guard next != kind else { return }

        // the board and the frequency go along to the other antenna
        mhz = value("frequency") ?? mhz
        base.er = value("er") ?? base.er
        base.lossTangent = value("tan_d") ?? base.lossTangent
        base.height = value("thickness") ?? base.height
        base.copper = value("copper").map { $0 / 1000 } ?? base.copper
        kind = next
        create()
    }

    private func value(_ key: String) -> Double? {
        fields.first { $0.key == key }.flatMap { Double($0.value) }
    }

    private func refresh() {
        guard let p = handle?.pointer else { return }

        let decoder = JSONDecoder()
        fields = (try? decoder.decode([PartField].self, from: Self.data(kp_antenna_fields_json(p)))) ?? []
        shape = try? decoder.decode(AntennaShape.self, from: Self.data(kp_antenna_shape_json(p)))
        result = (try? decoder.decode(AntennaResult.self, from: Self.data(kp_antenna_result_json(p)))).flatMap { $0.valid ? $0 : nil }
        revision += 1
    }

    private static func data(_ text: UnsafePointer<CChar>?) -> Data {
        text.map { Data(String(cString: $0).utf8) } ?? Data()
    }

    func set(_ key: String, _ value: String) {
        guard progress == nil, let p = handle?.pointer else { return }

        var message = [CChar](repeating: 0, count: 512)
        let done = message.withUnsafeMutableBufferPointer { kp_antenna_set(p, key, value, $0.baseAddress, $0.count) }
        error = done != 0 ? nil : String(cString: message)
        refresh()
    }

    /// The sizes from the formulas again.
    func design() {
        guard progress == nil, let p = handle?.pointer else { return }

        kp_antenna_design(p)
        error = nil
        refresh()
    }

    func run(tune: Bool) async {
        guard progress == nil, let handle else { return }

        error = nil
        progress = 0
        let threads = Int32(max(1, ProcessInfo.processInfo.activeProcessorCount - 1))
        let poll = Task {
            while !Task.isCancelled {
                try? await Task.sleep(nanoseconds: 200_000_000)

                if !Task.isCancelled {
                    progress = kp_antenna_progress(handle.pointer)
                }
            }
        }
        let (done, message) = await Task.detached(priority: .userInitiated) { () -> (Bool, String?) in
            var text = [CChar](repeating: 0, count: 512)
            let done = text.withUnsafeMutableBufferPointer {
                kp_antenna_run(handle.pointer, tune ? 1 : 0, 1, threads, $0.baseAddress, $0.count)
            }
            return (done == 1, done < 0 ? String(cString: text) : nil)
        }.value
        poll.cancel()

        // another antenna may have been started meanwhile
        guard handle === self.handle else { return }

        progress = nil
        error = message
        refresh()

        if done {
            finished += 1
        }
    }

    func cancel() {
        if progress != nil, let handle {
            kp_antenna_cancel(handle.pointer)
        }

        progress = nil
    }

    func footprint() -> Data? {
        guard let p = handle?.pointer else { return nil }

        var length = 0

        guard let text = kp_antenna_footprint(p, nil, &length) else { return nil }

        return Data(bytes: text, count: length)
    }
}

extension LoadedBoard {
    /// The dielectric from the front copper to the back copper, as one layer.
    var antennaBase: AntennaBase? {
        let layers = stackup.layers

        guard let first = layers.firstIndex(where: { $0.isCopper }), let last = layers.lastIndex(where: { $0.isCopper }),
              first < last else { return nil }

        let between = layers[first...last].filter { $0.isDielectric && $0.thickness > 0 && $0.epsilonR >= 1 }
        let height = between.reduce(0) { $0 + $1.thickness }

        guard height > 0 else { return nil }

        return AntennaBase(er: height / between.reduce(0) { $0 + $1.thickness / $1.epsilonR },
                           lossTangent: between.reduce(0) { $0 + $1.thickness * $1.lossTangent } / height,
                           height: height, copper: layers[first].thickness)
    }
}

// MARK: - Screen

@MainActor
struct AntennaSheet: View {
    @ObservedObject var model: AntennaModel
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    /// The footprint for the editor; the sheet closes itself.
    let onFootprint: (Data) -> Void

    var body: some View {
        NavigationStack {
            ScrollViewReader { scroll in
                Form {
                    Section {
                        Picker("Antenna", selection: Binding(get: { model.kind }, set: { model.setKind($0) })) {
                            ForEach(AntennaKind.allCases) { kind in
                                Text(verbatim: kind.name).tag(kind)
                            }
                        }
                        .pickerStyle(.segmented)
                        .labelsHidden()

                        if let shape = model.shape {
                            AntennaDrawing(shape: shape)
                                .frame(height: 230)
                        }
                    } footer: {
                        Text("The first sizes come from formulas. The calculation shows how the antenna works on this board; tuning changes the sizes until it works at the frequency.")
                    }

                    actions

                    if let result = model.result {
                        AntennaResultSections(result: result)
                    }

                    ForEach(groups, id: \.self) { group in
                        Section {
                            ForEach(model.fields.filter { $0.group == group }) { field in
                                AntennaFieldRow(model: model, field: field)
                            }
                        } header: {
                            if !group.isEmpty {
                                Text(verbatim: group)
                            }
                        }
                    }
                    .disabled(model.progress != nil)

                    Section {
                        Button("Sizes from the formulas") { model.design() }
                            .disabled(model.progress != nil)
                    }
                }
                // (the new rows need a moment to be there)
                .onChange(of: model.finished) { _ in
                    Task {
                        try? await Task.sleep(nanoseconds: 150_000_000)
                        withAnimation { scroll.scrollTo(AntennaResultSections.top, anchor: .top) }
                    }
                }
            }
            .navigationTitle("Antenna")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
        }
        .onAppear {
            model.start(board: store.board)

            // CI screenshots: -NetloomAntennaDemo run | tune
            if let demo = UserDefaults.standard.string(forKey: "NetloomAntennaDemo"), model.result == nil {
                Task { await model.run(tune: demo == "tune") }
            }
        }
        // minutes on a small device: a dark screen would stop the calculation
        .onChange(of: model.progress != nil) { UIApplication.shared.isIdleTimerDisabled = $0 }
        .onDisappear {
            UIApplication.shared.isIdleTimerDisabled = false
            model.cancel()
        }
    }

    private var groups: [String] {
        model.fields.reduce(into: []) { out, field in
            if !out.contains(field.group) {
                out.append(field.group)
            }
        }
    }

    @ViewBuilder
    private var actions: some View {
        Section {
            if let progress = model.progress {
                HStack(spacing: 12) {
                    ProgressView(value: min(max(progress, 0), 1))
                    Text(verbatim: "\(Int(progress * 100)) %")
                        .monospacedDigit()
                        .foregroundStyle(.secondary)
                    Button("Cancel") { model.cancel() }
                        .buttonStyle(.borderless)
                }
            } else {
                Button {
                    Task { await model.run(tune: true) }
                } label: {
                    Label("Tune to the frequency", systemImage: "tuningfork")
                }

                Button {
                    Task { await model.run(tune: false) }
                } label: {
                    Label("Calculate the fields", systemImage: "dot.radiowaves.left.and.right")
                }
            }

            if let error = model.error, !error.isEmpty {
                Label {
                    Text(verbatim: error)
                } icon: {
                    Image(systemName: "exclamationmark.triangle.fill")
                }
                .foregroundStyle(.orange)
            }

            Button {
                if let text = model.footprint() {
                    onFootprint(text)
                    dismiss()
                }
            } label: {
                Label("Make the footprint", systemImage: "smallcircle.filled.circle")
            }
            .disabled(model.progress != nil)
        } footer: {
            Text("Pad 1 is the feed, pad 2 the ground. The outline on User.Drawings is the ground plane the sizes were made for.")
        }
    }
}

private struct AntennaFieldRow: View {
    @ObservedObject var model: AntennaModel
    let field: PartField
    @State private var text = ""
    @FocusState private var focused: Bool

    private var stored: String { model.fields.first { $0.key == field.key }?.value ?? "" }

    var body: some View {
        HStack {
            Text(verbatim: field.label)
            TextField("", text: $text)
                .multilineTextAlignment(.trailing)
                .keyboardType(.numbersAndPunctuation)
                .focused($focused)
                .onSubmit { commit() }

            if !field.unit.isEmpty {
                Text(verbatim: field.unit)
                    .foregroundStyle(.secondary)
            }
        }
        .onAppear { text = stored }
        .onChange(of: model.revision) { _ in text = stored }
        .onChange(of: focused) { now in
            if !now {
                commit()
            }
        }
    }

    private func commit() {
        let typed = text.replacingOccurrences(of: ",", with: ".").trimmingCharacters(in: .whitespaces)

        if typed != stored {
            model.set(field.key, typed)
        }
    }
}

// MARK: - Drawings

/// The antenna on its board, front copper over back copper.
private struct AntennaDrawing: View {
    let shape: AntennaShape

    var body: some View {
        Canvas { context, size in
            guard shape.board.count == 2, shape.board[0] > 0, shape.board[1] > 0 else { return }

            let scale = min((size.width - 24) / shape.board[0], (size.height - 40) / shape.board[1])
            let left = (size.width - shape.board[0] * scale) / 2
            let bottom = size.height - 28

            func rect(_ r: [Double]) -> CGRect {
                guard r.count == 4 else { return .zero }

                return CGRect(x: left + r[0] * scale, y: bottom - r[3] * scale, width: (r[2] - r[0]) * scale, height: (r[3] - r[1]) * scale)
            }

            func fill(_ rects: [[Double]], _ color: Color) {
                var path = Path()
                rects.forEach { path.addRect(rect($0)) }
                context.fill(path, with: .color(color))
            }

            context.fill(Path(rect([0, 0] + shape.board)), with: .color(Color(red: 0.10, green: 0.20, blue: 0.17)))
            fill(shape.back, Color(red: 0.30, green: 0.50, blue: 0.77).opacity(0.75))
            fill(shape.front, Color(red: 0.78, green: 0.20, blue: 0.20).opacity(0.9))

            for via in shape.vias {
                let r = rect(via)
                context.fill(Path(ellipseIn: r.insetBy(dx: min(0, r.width / 2 - 1.5), dy: min(0, r.height / 2 - 1.5))), with: .color(.white))
            }

            let feed = rect(shape.feed)
            let mark = feed.insetBy(dx: min(0, feed.width / 2 - 4), dy: min(0, feed.height / 2 - 4))
            context.fill(Path(ellipseIn: mark), with: .color(.yellow))
            context.draw(Text(verbatim: String(format: "%.1f × %.1f mm", shape.board[0], shape.board[1])).font(.caption)
                .foregroundColor(Color(white: 0.8)), at: CGPoint(x: size.width / 2, y: size.height - 12))
        }
        .background(Color(red: 0.0, green: 0.06, blue: 0.14), in: RoundedRectangle(cornerRadius: 10))
        .accessibilityHidden(true)
    }
}

private struct AntennaResultSections: View {
    /// The first row, for scrolling to the result.
    static let top = "antenna-result"

    let result: AntennaResult

    private func mhz(_ v: Double) -> String { String(format: v < 1000 ? "%.1f" : "%.0f", v) }

    var body: some View {
        let atDb = result.atDb ?? 0
        let good = atDb <= -10

        Section {
            if result.settled == false {
                Label {
                    Text("The calculation ended before the fields had died away. Take these numbers as rough.")
                } icon: {
                    Image(systemName: "exclamationmark.triangle.fill")
                        .foregroundStyle(.orange)
                }
                .font(.subheadline)
            }

            if let x = result.mhz, let y = result.s11, x.count == y.count, x.count > 1 {
                ReflectionChart(mhz: x, db: y, wanted: result.frequency ?? 0)
                    .frame(height: 210)
                    .id(Self.top)
            }

            row(Text(verbatim: "\(mhz(result.frequency ?? 0)) MHz")) {
                Label {
                    Text(verbatim: String(format: "%.1f dB", atDb))
                } icon: {
                    Image(systemName: good ? "checkmark.circle.fill" : "exclamationmark.triangle.fill")
                        .foregroundStyle(good ? .green : .orange)
                }
            }
            row(Text("Least reflection")) {
                Text(verbatim: String(format: "%.1f dB · ", result.bestDb ?? 0) + mhz(result.best ?? 0) + " MHz")
            }
            row(Text("Band under −10 dB")) {
                if let lower = result.lower, let upper = result.upper, upper > lower {
                    Text(verbatim: "\(mhz(lower))–\(mhz(upper)) MHz")
                } else {
                    Text("none")
                }
            }
            row(Text("Impedance")) {
                let x = result.atX ?? 0
                Text(verbatim: String(format: "%.1f %@ j%.1f Ω", result.atR ?? 0, x < 0 ? "−" : "+", abs(x)))
            }
        } header: {
            Text("Reflection (S11)")
        }

        Section {
            HStack(spacing: 12) {
                if let cut = result.cutX, cut.count > 2 {
                    PatternChart(cut: cut, title: Text("Across the board"))
                }

                if let cut = result.cutY, cut.count > 2 {
                    PatternChart(cut: cut, title: Text("Along the board"))
                }
            }
            row(Text("Gain")) { Text(verbatim: String(format: "%.1f dBi", result.gain ?? 0)) }
            row(Text("Efficiency")) { Text(verbatim: String(format: "%.0f %%", (result.efficiency ?? 0) * 100)) }
        } header: {
            Text("Radiation pattern")
        } footer: {
            Text("The calculation is for the bare board. A case, a battery or a hand nearby moves the frequency, so measure the finished device.")
        }
    }

    private func row<Value: View>(_ title: Text, @ViewBuilder _ value: () -> Value) -> some View {
        HStack {
            title
            Spacer()
            value()
                .monospacedDigit()
                .multilineTextAlignment(.trailing)
        }
    }
}

/// S11 over the frequency; a tap reads the curve there.
private struct ReflectionChart: View {
    let mhz: [Double]
    let db: [Double]
    let wanted: Double
    @State private var picked: Int?

    var body: some View {
        GeometryReader { geo in
            let plot = CGRect(x: 34, y: 22, width: max(geo.size.width - 46, 1), height: max(geo.size.height - 44, 1))
            let low = mhz[0]
            let high = mhz[mhz.count - 1]
            let floor = min((((db.min() ?? 0) - 2) / 10).rounded(.down) * 10, -20)

            Canvas { context, _ in
                func x(_ f: Double) -> CGFloat { plot.minX + (f - low) / (high - low) * plot.width }
                func y(_ d: Double) -> CGFloat { plot.minY + min(max(d / floor, 0), 1) * plot.height }
                func label(_ text: String, _ at: CGPoint, _ anchor: UnitPoint) {
                    context.draw(Text(verbatim: text).font(.caption2).foregroundColor(.secondary), at: at, anchor: anchor)
                }

                let step = floor < -40 ? 20.0 : 10.0

                for d in stride(from: 0.0, through: floor, by: -step) {
                    var line = Path()
                    line.move(to: CGPoint(x: plot.minX, y: y(d)))
                    line.addLine(to: CGPoint(x: plot.maxX, y: y(d)))
                    context.stroke(line, with: .color(.secondary.opacity(d == -10 ? 0.8 : 0.25)),
                                   style: StrokeStyle(lineWidth: 1, dash: d == -10 ? [4, 3] : []))
                    label(String(format: "%.0f", d), CGPoint(x: plot.minX - 5, y: y(d)), .trailing)
                }

                for i in 0...4 {
                    let f = low + (high - low) * Double(i) / 4
                    label(String(format: high < 1000 ? "%.1f" : "%.0f", f), CGPoint(x: x(f), y: plot.maxY + 5),
                          i == 0 ? .topLeading : i == 4 ? .topTrailing : .top)
                }

                label("dB", CGPoint(x: plot.minX - 5, y: 2), .topTrailing)
                label("MHz", CGPoint(x: plot.maxX, y: plot.maxY - 2), .bottomTrailing)

                if wanted > low, wanted < high {
                    var line = Path()
                    line.move(to: CGPoint(x: x(wanted), y: plot.minY))
                    line.addLine(to: CGPoint(x: x(wanted), y: plot.maxY))
                    context.stroke(line, with: .color(.secondary.opacity(0.8)), lineWidth: 1)
                }

                var curve = Path()

                for i in mhz.indices {
                    let p = CGPoint(x: x(mhz[i]), y: y(db[i]))

                    if i == 0 {
                        curve.move(to: p)
                    } else {
                        curve.addLine(to: p)
                    }
                }

                context.stroke(curve, with: .color(.accentColor), style: StrokeStyle(lineWidth: 2, lineJoin: .round))

                if let i = picked, mhz.indices.contains(i) {
                    let p = CGPoint(x: x(mhz[i]), y: y(db[i]))
                    context.fill(Path(ellipseIn: CGRect(x: p.x - 5, y: p.y - 5, width: 10, height: 10)), with: .color(.accentColor))
                    context.draw(Text(verbatim: String(format: "%.0f MHz · %.1f dB", mhz[i], db[i])).font(.caption.weight(.semibold))
                        .foregroundColor(.primary), at: CGPoint(x: min(max(p.x, plot.minX + 60), plot.maxX - 60), y: 2), anchor: .top)
                }
            }
            .contentShape(Rectangle())
            .gesture(SpatialTapGesture().onEnded { tap in
                let f = low + (tap.location.x - plot.minX) / plot.width * (high - low)
                picked = mhz.indices.min { abs(mhz[$0] - f) < abs(mhz[$1] - f) }
            })
        }
    }
}

/// One cut through the pattern, the board lying across the middle; rings every 10 dB.
private struct PatternChart: View {
    let cut: [Double]
    let title: Text

    private static let depth = 30.0

    var body: some View {
        VStack(spacing: 4) {
            Canvas { context, size in
                let centre = CGPoint(x: size.width / 2, y: size.height / 2)
                let radius = min(size.width, size.height) / 2 - 8

                for ring in 1...3 {
                    let r = radius * Double(ring) / 3
                    context.stroke(Path(ellipseIn: CGRect(x: centre.x - r, y: centre.y - r, width: 2 * r, height: 2 * r)),
                                   with: .color(.secondary.opacity(0.25)), lineWidth: 1)
                    context.draw(Text(verbatim: ring == 3 ? "0 dB" : "\((ring - 3) * 10)").font(.caption2).foregroundColor(.secondary),
                                 at: CGPoint(x: centre.x + 3, y: centre.y - r), anchor: .topLeading)
                }

                var board = Path()
                board.move(to: CGPoint(x: centre.x - radius * 0.3, y: centre.y))
                board.addLine(to: CGPoint(x: centre.x + radius * 0.3, y: centre.y))
                context.stroke(board, with: .color(.secondary), style: StrokeStyle(lineWidth: 4, lineCap: .round))

                var line = Path()

                for (i, d) in cut.enumerated() {
                    let r = radius * max(0, 1 + d / Self.depth)
                    let angle = Double(i) / Double(cut.count - 1) * 2 * Double.pi
                    let p = CGPoint(x: centre.x + r * sin(angle), y: centre.y - r * cos(angle))

                    if i == 0 {
                        line.move(to: p)
                    } else {
                        line.addLine(to: p)
                    }
                }

                line.closeSubpath()
                context.fill(line, with: .color(.accentColor.opacity(0.12)))
                context.stroke(line, with: .color(.accentColor), style: StrokeStyle(lineWidth: 2, lineJoin: .round))
            }
            .frame(height: 170)

            title
                .font(.caption)
                .foregroundStyle(.secondary)
        }
        .frame(maxWidth: .infinity)
        .accessibilityHidden(true)
    }
}
