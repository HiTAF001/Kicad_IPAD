// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// PDF output: schematic sheets, board layers, an assembly drawing, or films for making a board at
// home. The core writes the file (kp_sch_pdf, kp_board_pdf); this is its sheet with a preview.

import PDFKit
import SwiftUI

// MARK: - Settings and output

/// What the pages of a board PDF show.
enum PdfKind: String, CaseIterable, Identifiable {
    case layers     // one page per layer
    case assembly   // pads, silkscreen and outline, front and back
    case home       // copper films in true size: toner transfer, UV film, dry film

    var id: String { rawValue }
}

enum PdfHoles: Int, CaseIterable, Identifiable {
    case none = 0
    case marks = 1
    case real = 2

    var id: Int { rawValue }
}

/// Paper of the pages without a border (core names).
enum PdfPaper: String, CaseIterable, Identifiable {
    case a4 = "A4"
    case a3 = "A3"
    case a5 = "A5"
    case letter = "USLetter"

    var id: String { rawValue }
    var title: String { self == .letter ? "US Letter" : rawValue }
}

struct PdfSettings: Equatable, Sendable {
    var kind = PdfKind.layers
    /// Board layer indices, in the order of the layer list.
    var layers: [Int] = []
    var color = true
    var frame = true
    var trueSize = true
    var holes = PdfHoles.real
    var paper = PdfPaper.a4
    /// Layer pages: the back layers as seen from below.
    var mirrorBack = false
    /// Films: the printed side lies on the copper, so the front is the mirrored one.
    var printOnCopper = true
    var negative = false
    /// Schematics: only the sheet that is shown.
    var currentSheetOnly = false
}

struct PdfOutput: Sendable {
    let data: Data
    let notes: [String]
}

// MARK: - Preview

/// Shows whole pages. PDFKit scales a row of pages to the height of the view, and a telephone cut off
/// their right side.
private final class WholePagesView: PDFView {
    private var fitted = CGSize.zero

    override func layoutSubviews() {
        super.layoutSubviews()

        if bounds.size != fitted {
            fit()
        }
    }

    func fit() {
        guard let document, bounds.width > 0, bounds.height > 0 else { return }

        var page = CGSize.zero

        for k in 0..<document.pageCount {
            let size = document.page(at: k)?.bounds(for: displayBox).size ?? .zero
            page = CGSize(width: max(page.width, size.width), height: max(page.height, size.height))
        }

        guard page.width > 0, page.height > 0 else { return }

        let margins = pageBreakMargins
        let scale = min(bounds.width / (page.width + margins.left + margins.right),
                        bounds.height / (page.height + margins.top + margins.bottom))
        autoScales = false
        maxScaleFactor = scale * 10
        minScaleFactor = scale
        scaleFactor = scale
        fitted = bounds.size
    }
}

/// The finished file, as any other app will show it.
private struct PdfPreview: UIViewRepresentable {
    let data: Data

    final class Coordinator {
        var shown: Data?
    }

    func makeCoordinator() -> Coordinator { Coordinator() }

    func makeUIView(context: Context) -> WholePagesView {
        let view = WholePagesView()
        view.displayMode = .singlePageContinuous
        view.displayDirection = .horizontal
        view.backgroundColor = .secondarySystemBackground
        return view
    }

    func updateUIView(_ view: WholePagesView, context: Context) {
        guard context.coordinator.shown != data else { return }

        context.coordinator.shown = data
        view.document = PDFDocument(data: data)
        view.fit()
    }
}

// MARK: - Sheet

struct PdfSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss

    @State private var settings = PdfSettings()
    @State private var ready = false
    @State private var output: PdfOutput?
    @State private var errorText: String?
    @State private var running = false
    @State private var showExporter = false
    @State private var shareURL: URL?

    private var isSchematic: Bool { store.isSchematicView }
    private var sheetCount: Int { store.board?.sheets.count ?? 0 }

    private var fileName: String {
        let suffix: String

        if isSchematic {
            suffix = "-schematic"
        } else {
            switch settings.kind {
            case .layers: suffix = "-layers"
            case .assembly: suffix = "-assembly"
            case .home: suffix = "-film"
            }
        }

        return store.documentName.replacingOccurrences(of: "/", with: "_") + suffix + ".pdf"
    }

    var body: some View {
        NavigationStack {
            VStack(spacing: 0) {
                preview
                    .frame(maxWidth: .infinity)
                    .frame(height: 300)
                    .background(Color(uiColor: .secondarySystemBackground))

                Divider()

                Form {
                    if let output, !output.notes.isEmpty {
                        Section {
                            ForEach(output.notes, id: \.self) { note in
                                Label(note, systemImage: "info.circle")
                                    .font(.callout)
                            }
                        }
                    }

                    if isSchematic {
                        schematicOptions
                    } else {
                        boardOptions
                    }
                }
            }
            .navigationTitle("PDF output")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Done") { dismiss() }
                }

                ToolbarItem(placement: .primaryAction) {
                    if let shareURL, !running {
                        ShareLink(item: shareURL)
                    }
                }

                ToolbarItem(placement: .confirmationAction) {
                    Button("Save") { showExporter = true }
                        .disabled(output == nil || running)
                }
            }
            .fileSaver(isPresented: $showExporter, name: { fileName }, data: { output?.data ?? Data() }) { result in
                store.fabExportFinished(result)
            }
            .onAppear(perform: prepare)
            .task(id: ready ? settings : nil) { await make() }
        }
        .presentationDetents([.large])
    }

    @ViewBuilder
    private var preview: some View {
        ZStack {
            if let output {
                PdfPreview(data: output.data)
                    .opacity(running ? 0.4 : 1)
            } else if let errorText {
                Label(errorText, systemImage: "exclamationmark.triangle.fill")
                    .foregroundStyle(.orange)
                    .padding()
            }

            if running {
                ProgressView()
            }
        }
    }

    @ViewBuilder
    private var schematicOptions: some View {
        Section {
            if sheetCount > 1 {
                Picker("Sheets", selection: $settings.currentSheetOnly) {
                    Text("All sheets").tag(false)
                    Text("This sheet").tag(true)
                }
                .pickerStyle(.segmented)
            }

            Toggle("In color", isOn: $settings.color)
            Toggle("Border and title block", isOn: $settings.frame)
        }
    }

    @ViewBuilder
    private var boardOptions: some View {
        Section {
            Picker("Contents", selection: $settings.kind) {
                Text("One page per layer").tag(PdfKind.layers)
                Text("Assembly drawing").tag(PdfKind.assembly)
                Text("Film for making the board at home").tag(PdfKind.home)
            }
            .onChange(of: settings.kind) { kind in
                applyDefaults(kind)
            }
        } footer: {
            switch settings.kind {
            case .layers:
                EmptyView()
            case .assembly:
                Text("Pads, silkscreen and board outline. The back is drawn as seen from below.")
            case .home:
                Text("Black, in true size. Print without “fit to page” and check one length with a ruler.")
            }
        }

        Section {
            switch settings.kind {
            case .layers:
                Toggle("In color", isOn: $settings.color)
                Toggle("Border and title block", isOn: $settings.frame)
                scalePicker
                holesPicker
                Toggle("Mirror the back layers", isOn: $settings.mirrorBack)
            case .assembly:
                Toggle("In color", isOn: $settings.color)
                Toggle("Border and title block", isOn: $settings.frame)
                scalePicker
            case .home:
                Toggle("Printed side lies on the copper", isOn: $settings.printOnCopper)
                Toggle("Negative (for dry film)", isOn: $settings.negative)
                holesPicker
            }

            if settings.kind == .home || !settings.frame {
                Picker("Paper", selection: $settings.paper) {
                    ForEach(PdfPaper.allCases) { paper in
                        Text(verbatim: paper.title).tag(paper)
                    }
                }
            }
        }

        if settings.kind != .assembly, let board = store.board {
            Section("Layers") {
                ForEach(selectable(board)) { slot in
                    Button {
                        toggle(slot.boardLayer)
                    } label: {
                        HStack {
                            Text(verbatim: slot.title)
                                .foregroundStyle(Color.primary)
                            Spacer()

                            if settings.layers.contains(slot.boardLayer) {
                                Image(systemName: "checkmark")
                                    .foregroundStyle(Color.accentColor)
                            }
                        }
                        .contentShape(Rectangle())
                    }
                    .accessibilityAddTraits(settings.layers.contains(slot.boardLayer) ? .isSelected : [])
                }
            }
        }
    }

    private var scalePicker: some View {
        Picker("Scale", selection: $settings.trueSize) {
            Text("True size (1:1)").tag(true)
            Text("Fit the page").tag(false)
        }
    }

    private var holesPicker: some View {
        Picker("Holes", selection: $settings.holes) {
            Text("None").tag(PdfHoles.none)
            Text("Drill marks").tag(PdfHoles.marks)
            Text("Real size").tag(PdfHoles.real)
        }
    }

    // MARK: Actions

    /// Films hold copper and solder mask only.
    private func selectable(_ board: LoadedBoard) -> [LayerSlot] {
        board.pdfLayerSlots.filter { settings.kind != .home || $0.kind == .copper || $0.kind == .mask }
    }

    private func toggle(_ layer: Int) {
        if let i = settings.layers.firstIndex(of: layer) {
            settings.layers.remove(at: i)
        } else {
            settings.layers.append(layer)
        }
    }

    private func prepare() {
        guard !ready else { return }

        if !isSchematic {
            settings.kind = store.pdfDemoKind ?? .layers
            applyDefaults(settings.kind)
        }

        ready = true
    }

    private func applyDefaults(_ kind: PdfKind) {
        guard let board = store.board else { return }

        settings.holes = kind == .home ? .marks : .real
        settings.trueSize = kind != .assembly

        // a single sided board needs one film
        let copper = board.copperSlots
        let used = copper.filter(\.hasContent)
        settings.layers = (used.isEmpty ? copper : used).map(\.boardLayer)

        if kind == .layers {
            settings.layers += board.pdfLayerSlots.filter { $0.kind == .silk && $0.hasContent }.map(\.boardLayer)
        }
    }

    private func make() async {
        guard ready, let board = store.board else { return }

        if !isSchematic, board.pdfPages(settings).isEmpty {
            output = nil
            shareURL = nil
            errorText = String(localized: "Choose at least one layer.")
            return
        }

        // a moment, so that quick taps make one file
        try? await Task.sleep(nanoseconds: 150_000_000)
        guard !Task.isCancelled else { return }

        running = true
        let wanted = settings
        let name = store.documentName
        store.attachProject()
        let result = await Task.detached(priority: .userInitiated) {
            Result { try board.makePdf(baseName: name, settings: wanted) }
        }.value

        guard !Task.isCancelled else { return }

        running = false

        switch result {
        case .success(let made):
            output = made
            errorText = nil
            shareURL = writeForSharing(made.data)
        case .failure(let error):
            output = nil
            shareURL = nil
            errorText = error.localizedDescription
        }
    }

    private func writeForSharing(_ data: Data) -> URL? {
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent("pdf", isDirectory: true)
        let url = folder.appendingPathComponent(fileName)

        do {
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            try data.write(to: url, options: .atomic)
            return url
        } catch {
            return nil
        }
    }
}
