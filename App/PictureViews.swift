// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import ImageIO
import PhotosUI
import SwiftUI
import UniformTypeIdentifiers

// A picture (logo, drawing) as polygons of a footprint, KiCad's Image Converter. The core follows the edges
// (core/src/picture.cpp); matches ui/PictureViews.kt of the Android app.

/// The board layers the picture goes on.
enum PictureLayer: String, CaseIterable, Identifiable {
    case silkscreen = "F.SilkS"
    case copper = "F.Cu"
    case bareCopper = "F.Cu,F.Mask"
    case mask = "F.Mask"

    var id: String { rawValue }

    var title: LocalizedStringKey {
        switch self {
        case .silkscreen: return LocalizedStringKey("Silkscreen")
        case .copper: return LocalizedStringKey("Copper")
        case .bareCopper: return LocalizedStringKey("Bare copper")
        case .mask: return LocalizedStringKey("Opening in the solder mask")
        }
    }

    /// As it looks on a green board.
    var color: Color {
        switch self {
        case .silkscreen: return Color(red: 0.95, green: 0.95, blue: 0.93)
        case .copper: return Color(red: 0.16, green: 0.50, blue: 0.29)
        case .bareCopper: return Color(red: 0.85, green: 0.66, blue: 0.32)
        case .mask: return Color(red: 0.78, green: 0.72, blue: 0.52)
        }
    }
}

struct PictureSettings: Equatable, Sendable {
    /// Darker pixels are drawn, 1 ... 255.
    var threshold = 128.0
    var inverted = false
    /// mm, of what is drawn.
    var width = 20.0
    /// mm2: smaller pieces and holes are left out.
    var speck = 0.01
}

/// What is left of the picture on the board, in mm around its middle, y down.
struct TracedPicture: Sendable {
    let width: Double
    let height: Double
    let points: Int
    /// Share of the area in lines under 0.15 mm.
    let thin: Double
    /// Outlines and holes, to be filled even-odd.
    let lines: [[CGPoint]]
}

/// Red, green, blue (multiplied by alpha) and alpha, rows from the top.
struct PicturePixels: Sendable {
    let width: Int
    let height: Int
    let rgba: [UInt8]

    /// Upright, and at most 2048 pixels a side: more than a board can show.
    init?(data: Data) {
        let options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceThumbnailMaxPixelSize: 2048,
        ]

        guard let source = CGImageSourceCreateWithData(data as CFData, nil),
              let image = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary),
              let space = CGColorSpace(name: CGColorSpace.sRGB) else { return nil }

        let columns = image.width
        let rows = image.height
        var bytes = [UInt8](repeating: 0, count: 4 * columns * rows)

        let drawn = bytes.withUnsafeMutableBytes { raw -> Bool in
            guard let context = CGContext(data: raw.baseAddress, width: columns, height: rows, bitsPerComponent: 8, bytesPerRow: 4 * columns,
                                          space: space, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return false }

            context.draw(image, in: CGRect(x: 0, y: 0, width: columns, height: rows))
            return true
        }

        guard drawn else { return nil }

        width = columns
        height = rows
        rgba = bytes
    }
}

/// Owns a kp_picture; only PictureTracer uses it.
private final class PictureHandle: @unchecked Sendable {
    let pointer: OpaquePointer

    init?(_ picture: PicturePixels) {
        guard let p = kp_picture_create_rgba(picture.rgba, Int32(picture.width), Int32(picture.height)) else { return nil }

        pointer = p
    }

    deinit {
        kp_picture_free(pointer)
    }
}

/// Follows the edges away from the main thread, one job after the other.
actor PictureTracer {
    private let handle: PictureHandle
    /// Parts dark and light best.
    nonisolated let threshold: Int
    /// A light drawing on a dark background.
    nonisolated let lightOnDark: Bool

    init?(_ picture: PicturePixels) {
        guard let handle = PictureHandle(picture) else { return nil }

        self.handle = handle
        threshold = Int(kp_picture_threshold(handle.pointer))
        lightOnDark = kp_picture_light_on_dark(handle.pointer) != 0
    }

    /// The picture, or why there is none.
    func trace(_ settings: PictureSettings) -> (picture: TracedPicture?, error: String?) {
        var info = kp_picture_info()

        if let error = run(settings, &info) {
            return (nil, error)
        }

        var lines: [[CGPoint]] = []

        for index in 0..<kp_picture_line_count(handle.pointer) {
            var count: Int32 = 0

            guard let p = kp_picture_line(handle.pointer, index, &count) else { continue }

            lines.append((0..<Int(count)).map { CGPoint(x: p[2 * $0], y: p[2 * $0 + 1]) })
        }

        return (TracedPicture(width: info.width_mm, height: info.height_mm, points: Int(info.points), thin: info.thin, lines: lines), nil)
    }

    func footprint(_ settings: PictureSettings, name: String, layer: PictureLayer) -> Data? {
        var info = kp_picture_info()
        var length = 0

        guard run(settings, &info) == nil,
              let text = kp_picture_footprint(handle.pointer, name, layer.rawValue, &length) else { return nil }

        return Data(bytes: text, count: length)
    }

    private func run(_ settings: PictureSettings, _ info: inout kp_picture_info) -> String? {
        var s = kp_picture_settings()
        s.threshold = Int32(settings.threshold)
        s.inverted = settings.inverted ? 1 : 0
        s.width_mm = settings.width
        s.speck_mm2 = settings.speck
        var error = [CChar](repeating: 0, count: 256)

        return kp_picture_trace(handle.pointer, &s, &info, &error, error.count) == 1 ? nil : String(cString: error)
    }
}

@MainActor
final class PictureModel: ObservableObject {
    @Published var settings = PictureSettings()
    @Published private(set) var traced: TracedPicture?
    @Published private(set) var error: String?
    @Published private(set) var loading = false
    @Published private(set) var tracer: PictureTracer?
    private var name = ""

    /// A new picture keeps the width; the threshold and the side that is drawn are its own.
    func load(name: String, data: Data?) async {
        loading = true
        error = nil

        let next = await Task.detached(priority: .userInitiated) {
            data.flatMap { PicturePixels(data: $0) }.flatMap { PictureTracer($0) }
        }.value

        loading = false

        guard let next else {
            error = String(localized: "The picture could not be read.")
            return
        }

        self.name = name
        tracer = next
        settings.threshold = Double(next.threshold)
        settings.inverted = next.lightOnDark
        await trace()
    }

    func trace() async {
        guard let tracer else { return }

        let wanted = settings
        let result = await tracer.trace(wanted)

        // the settings went on meanwhile: another one is on its way
        guard wanted == settings, tracer === self.tracer else { return }

        traced = result.picture
        error = result.error
    }

    func automaticThreshold() {
        settings.threshold = Double(tracer?.threshold ?? 128)
    }

    func footprint(_ layer: PictureLayer) async -> Data? {
        await tracer?.footprint(settings, name: name, layer: layer)
    }
}

struct PictureSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @StateObject private var model = PictureModel()
    @State private var photo: PhotosPickerItem?
    @State private var showFiles = false
    @State private var layer = PictureLayer.silkscreen
    @State private var back = false
    /// The footprint for the editor; the sheet closes itself.
    let onFootprint: (Data) -> Void

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    if let traced = model.traced {
                        PictureDrawing(picture: traced, color: layer.color)
                            .frame(height: 220)
                            .listRowInsets(EdgeInsets())
                    }

                    PhotosPicker(selection: $photo, matching: .images) {
                        Label("Choose from Photos", systemImage: "photo.on.rectangle")
                    }

                    Button {
                        showFiles = true
                    } label: {
                        Label("Choose from Files", systemImage: "folder")
                    }

                    if model.loading {
                        ProgressView()
                    }

                    if let error = model.error, !error.isEmpty {
                        Label {
                            Text(verbatim: error)
                        } icon: {
                            Image(systemName: "exclamationmark.triangle.fill")
                        }
                        .foregroundStyle(.orange)
                    }
                } footer: {
                    Text("The picture becomes shapes on the board. Logos and drawings with clear edges come out best.")
                }

                if model.tracer != nil {
                    settings
                    result
                    actions
                }
            }
            .scrollDismissesKeyboard(.interactively)
            .navigationTitle("Picture on the board")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
            }
            .fileImporter(isPresented: $showFiles, allowedContentTypes: [.image]) { result in
                if case .success(let url) = result {
                    Task { await load(url) }
                }
            }
        }
        .onChange(of: photo) { item in
            guard let item else { return }

            Task { await model.load(name: "Picture", data: try? await item.loadTransferable(type: Data.self)) }
        }
        // a moment, so that a moving slider does not start a job for every step
        .task(id: model.settings) {
            try? await Task.sleep(nanoseconds: 60_000_000)

            if !Task.isCancelled {
                await model.trace()
            }
        }
        .task {
            // CI screenshots and touch tests: -NetloomPictureDemo YES
            if UserDefaults.standard.bool(forKey: "NetloomPictureDemo"), model.tracer == nil {
                await model.load(name: "Netloom", data: Self.demo())
            }
        }
    }

    private var settings: some View {
        Section {
            Picker("Layer", selection: $layer) {
                ForEach(PictureLayer.allCases) { layer in
                    Text(layer.title).tag(layer)
                }
            }

            PictureNumberRow(title: LocalizedStringKey("Width"), unit: "mm", range: 0.1...1000, value: $model.settings.width)

            VStack(alignment: .leading, spacing: 4) {
                HStack {
                    Text("Threshold")
                    Spacer()
                    Button("Automatic") { model.automaticThreshold() }
                        .buttonStyle(.borderless)
                }

                Slider(value: $model.settings.threshold, in: 1...255, step: 1)
                    .accessibilityLabel("Threshold")
            }

            Toggle("Light parts instead of the dark ones", isOn: $model.settings.inverted)
            PictureNumberRow(title: LocalizedStringKey("Leave out specks under"), unit: "mm²", range: 0...100, value: $model.settings.speck)
        }
    }

    @ViewBuilder
    private var result: some View {
        if let traced = model.traced {
            Section {
                row("Size", String(format: "%.2f × %.2f mm", traced.width, traced.height))
                row("Points", "\(traced.points)")

                if traced.thin > 0.02 {
                    Label("Some lines are thinner than 0.15 mm: a manufacturer may leave them out. Make the picture wider.",
                          systemImage: "exclamationmark.triangle.fill")
                        .font(.footnote)
                        .foregroundStyle(.orange)
                }
            }
        }
    }

    @ViewBuilder
    private var actions: some View {
        Section {
            if canPlace {
                Toggle("Back side", isOn: $back)

                Button {
                    Task { await place() }
                } label: {
                    Label("Place on the board", systemImage: "square.and.arrow.down.on.square")
                }
            }

            Button {
                Task {
                    if let text = await model.footprint(layer) {
                        onFootprint(text)
                        dismiss()
                    }
                }
            } label: {
                Label("Open as a footprint", systemImage: "smallcircle.filled.circle")
            }
        }
        .disabled(model.traced == nil)
    }

    private var canPlace: Bool {
        store.canEdit && store.board != nil && !store.isSchematicView
    }

    private func place() async {
        guard let text = await model.footprint(layer) else { return }

        store.editMode = true
        // no library: the name in the file
        store.placeFootprint(LibraryFootprint(id: "", text: text), reference: "", value: "", angle: 0, back: back)
        dismiss()
    }

    private func load(_ url: URL) async {
        let data = await Task.detached(priority: .userInitiated) { () -> Data? in
            let scoped = url.startAccessingSecurityScopedResource()

            defer {
                if scoped {
                    url.stopAccessingSecurityScopedResource()
                }
            }

            return try? Data(contentsOf: url)
        }.value

        await model.load(name: url.deletingPathExtension().lastPathComponent, data: data)
    }

    private func row(_ title: LocalizedStringKey, _ value: String) -> some View {
        HStack {
            Text(title)
            Spacer()
            Text(verbatim: value)
                .foregroundStyle(.secondary)
                .monospacedDigit()
        }
        .accessibilityElement(children: .combine)
    }

    /// A logo of letters, a ring and a dot.
    private static func demo() -> Data? {
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        let size = CGSize(width: 1200, height: 360)

        return UIGraphicsImageRenderer(size: size, format: format).pngData { context in
            UIColor.white.setFill()
            context.fill(CGRect(origin: .zero, size: size))
            UIColor.black.setFill()
            UIColor.black.setStroke()
            let ring = UIBezierPath(ovalIn: CGRect(x: 50, y: 60, width: 240, height: 240))
            ring.lineWidth = 40
            ring.stroke()
            UIBezierPath(ovalIn: CGRect(x: 135, y: 145, width: 70, height: 70)).fill()
            ("Netloom" as NSString).draw(at: CGPoint(x: 350, y: 70),
                                         withAttributes: [.font: UIFont.systemFont(ofSize: 180, weight: .heavy), .foregroundColor: UIColor.black])
        }
    }
}

/// A length or area that counts as soon as it can be read.
private struct PictureNumberRow: View {
    let title: LocalizedStringKey
    let unit: String
    let range: ClosedRange<Double>
    @Binding var value: Double
    @State private var text = ""

    private var typed: Double? {
        Double(text.replacingOccurrences(of: ",", with: ".").trimmingCharacters(in: .whitespaces)).flatMap { range.contains($0) ? $0 : nil }
    }

    var body: some View {
        HStack {
            Text(title)
            TextField("", text: $text)
                .multilineTextAlignment(.trailing)
                .keyboardType(.decimalPad)
                .foregroundStyle(typed == nil ? Color.red : Color.primary)
                .accessibilityLabel(Text(title))
            Text(verbatim: unit)
                .foregroundStyle(.secondary)
        }
        .onAppear { text = String(format: "%g", value) }
        .onChange(of: text) { _ in
            if let typed, typed != value {
                value = typed
            }
        }
    }
}

/// The shapes on a piece of green board.
private struct PictureDrawing: View {
    let picture: TracedPicture
    let color: Color

    var body: some View {
        Canvas { context, size in
            guard picture.width > 0, picture.height > 0 else { return }

            let scale = min((size.width - 32) / picture.width, (size.height - 32) / picture.height)
            var path = Path()

            for line in picture.lines {
                path.addLines(line.map { CGPoint(x: size.width / 2 + $0.x * scale, y: size.height / 2 + $0.y * scale) })
                path.closeSubpath()
            }

            context.fill(path, with: .color(color), style: FillStyle(eoFill: true))
        }
        .background(Color(red: 0.06, green: 0.31, blue: 0.17))
        .accessibilityElement()
        .accessibilityLabel("Picture on the board")
    }
}
