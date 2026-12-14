// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Phase 9 (Netloom Pro): a datasheet PDF fills the new-part form. PDFKit gives the page texts;
// the pages that look like a pin table or a package drawing are offered first. On devices with
// Apple Intelligence (iOS 26, Foundation Models) the on-device model reads the pin table and the
// package dimensions; elsewhere a simple reader takes "number name type" lines from the page
// text. Nothing leaves the device, and the result is only a suggestion the user checks in the
// table before the part is made.

import PDFKit
import SwiftUI
import UniformTypeIdentifiers
#if canImport(FoundationModels)
import FoundationModels
#endif

// MARK: - Page texts

/// One page of the datasheet with how much it looks like a pin table or a package drawing.
struct DatasheetPage: Identifiable, Sendable {
    let id: Int
    let text: String
    let pinScore: Int
    let packageScore: Int
}

enum DatasheetText {
    static let pinWords = ["pin configuration", "pin functions", "pin function", "pin description",
                           "pin descriptions", "terminal functions", "pin assignment", "pin assignments",
                           "pinout", "pin out", "signal description"]
    static let packageWords = ["package outline", "mechanical data", "package dimensions", "package information",
                               "mechanical drawing", "land pattern", "recommended footprint", "package drawing",
                               "dimensions"]

    /// The pages of a document with their scores.
    static func pages(of document: PDFDocument) -> [DatasheetPage] {
        (0..<document.pageCount).compactMap { index -> DatasheetPage? in
            guard let page = document.page(at: index) else { return nil }

            let text = page.string ?? ""
            let lower = text.lowercased()
            let pin = pinWords.reduce(0) { $0 + (lower.contains($1) ? 3 : 0) } + min(5, pinLines(lower))
            let package = packageWords.reduce(0) { $0 + (lower.contains($1) ? 3 : 0) }
                + (lower.contains("jedec") ? 2 : 0) + (lower.contains("millimeters") ? 1 : 0)
            return DatasheetPage(id: index, text: text, pinScore: pin, packageScore: package)
        }
    }

    /// Lines that start like a pin table row ("12 SRCLK I ...").
    private static func pinLines(_ text: String) -> Int {
        text.split(whereSeparator: \.isNewline).filter { line in
            line.range(of: #"^\s*\d{1,3}\s+[a-z~/][a-z0-9_~/#+\-\[\]\.]{0,15}\s"#, options: .regularExpression) != nil
        }.count / 4
    }

    /// Rows read from "number name [type] ..." lines; the first row of each number wins.
    static func pinRows(from text: String, pinCount: Int?) -> [PinRow] {
        var rows: [PinRow] = []
        var seen = Set<String>()
        let pattern = #"^\s*(\d{1,3}|[A-Z]{1,2}\d{1,2})[\s,]+([A-Za-z~/][A-Za-z0-9_~/#+\-\[\]\.]{0,23})(.*)$"#
        guard let regex = try? NSRegularExpression(pattern: pattern) else { return [] }

        for line in text.components(separatedBy: .newlines) {
            let range = NSRange(line.startIndex..., in: line)

            guard let m = regex.firstMatch(in: line, range: range),
                  let numberRange = Range(m.range(at: 1), in: line),
                  let nameRange = Range(m.range(at: 2), in: line),
                  let restRange = Range(m.range(at: 3), in: line) else { continue }

            let number = String(line[numberRange])
            let name = String(line[nameRange])

            if let pinCount, let n = Int(number), n < 1 || n > pinCount {
                continue
            }

            guard seen.insert(number).inserted else { continue }

            rows.append(PinRow(number: number, name: name, type: guessType(name: name, rest: String(line[restRange]))))
        }

        return rows
    }

    /// The type from the table's type column, else from the name.
    static func guessType(name: String, rest: String) -> PinElectricalType {
        let words = rest.lowercased().split(whereSeparator: { !$0.isLetter && $0 != "/" }).map(String.init)

        if let first = words.first {
            let type = PinElectricalType(loose: first)

            if type != .unspecified {
                return type
            }
        }

        let n = name.uppercased()
        let power = ["VCC", "VDD", "VSS", "GND", "AGND", "DGND", "PGND", "VEE", "VIN", "AVDD", "DVDD", "VBAT", "V+", "V-"]

        if power.contains(where: { n == $0 || n.hasPrefix($0 + "_") || (n.hasPrefix($0) && n.dropFirst($0.count).allSatisfy(\.isNumber)) }) {
            return .powerIn
        }

        if n == "NC" || n == "N.C." || n == "DNC" {
            return .noConnect
        }

        return .unspecified
    }

    /// Pieces of at most `size` characters, cut at line ends.
    static func chunks(_ text: String, size: Int) -> [String] {
        var out: [String] = []
        var current = ""

        for line in text.components(separatedBy: .newlines) {
            if current.count + line.count + 1 > size, !current.isEmpty {
                out.append(current)
                current = ""
            }

            current += String(line.prefix(size)) + "\n"
        }

        if !current.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
            out.append(current)
        }

        return out
    }
}

// MARK: - On-device model

/// What the model read; nil fields were not found.
struct DatasheetExtraction: Sendable {
    var pins: [PinRow] = []
    var family: PartFamily?
    var pinCount: Int?
    var pitch: Double?
    var bodyX: RangeText?
    var bodyY: RangeText?
    var span: RangeText?
    var leadLength: RangeText?
    var leadWidth: RangeText?
    var exposedPad: (Double, Double)?
    var problems: [String] = []
}

enum DatasheetAI {
    enum State {
        case ready
        case deviceNotEligible
        case notEnabled
        case notReady
        case unsupported
    }

    /// Whether Apple's on-device model can be used here.
    static var state: State {
        #if canImport(FoundationModels)
        if #available(iOS 26.0, *) {
            switch SystemLanguageModel.default.availability {
            case .available:
                return .ready
            case .unavailable(let reason):
                switch reason {
                case .deviceNotEligible: return .deviceNotEligible
                case .appleIntelligenceNotEnabled: return .notEnabled
                case .modelNotReady: return .notReady
                @unknown default: return .unsupported
                }
            @unknown default:
                return .unsupported
            }
        }
        #endif
        return .unsupported
    }

    /// Reads the pin table from the pin pages and the package from the package pages.
    static func extract(pinPages: [String], packagePages: [String]) async -> DatasheetExtraction {
        #if canImport(FoundationModels)
        if #available(iOS 26.0, *) {
            return await AppleModelExtractor.extract(pinPages: pinPages, packagePages: packagePages)
        }
        #endif
        return DatasheetExtraction(problems: [String(localized: "Apple Intelligence is not available on this device.")])
    }
}

#if canImport(FoundationModels)
@available(iOS 26.0, *)
@Generable
struct ModelPin {
    @Guide(description: "The pin number exactly as printed in the pin table, for example 1, 16 or A3")
    var number: String
    @Guide(description: "The pin name as printed, for example VCC, GND, SDA or OE. Write an active-low (overbar) name with a leading ~, for example ~OE")
    var name: String
    @Guide(description: "The electrical type of the pin", .anyOf(["input", "output", "bidirectional", "tri_state", "passive", "power_in", "power_out", "open_collector", "open_emitter", "no_connect", "unspecified"]))
    var type: String
}

@available(iOS 26.0, *)
@Generable
struct ModelPinTable {
    @Guide(description: "Every pin in the pin table of this text, one entry per pin number; empty when the text has no pin table")
    var pins: [ModelPin]
}

@available(iOS 26.0, *)
@Generable
struct ModelPackage {
    @Guide(description: "The package family", .anyOf(["SOIC", "SSOP", "TSSOP", "MSOP", "SOT-23", "SOT-223", "QFP", "LQFP", "TQFP", "QFN", "DFN", "SON", "DIP", "TO-252", "TO-263", "unknown"]))
    var family: String
    @Guide(description: "The number of pins, not counting an exposed pad or a heat-sink tab; 0 when not given")
    var pins: Int
    @Guide(description: "The pin pitch in millimetres; 0 when not given")
    var pitch: Double
    @Guide(description: "The minimum body width across the pin rows (dimension E1) in millimetres; 0 when not given")
    var bodyWidthMin: Double
    @Guide(description: "The maximum body width across the pin rows (dimension E1) in millimetres; 0 when not given")
    var bodyWidthMax: Double
    @Guide(description: "The minimum body length along the pin rows (dimension D) in millimetres; 0 when not given")
    var bodyLengthMin: Double
    @Guide(description: "The maximum body length along the pin rows (dimension D) in millimetres; 0 when not given")
    var bodyLengthMax: Double
    @Guide(description: "The minimum overall width from lead tip to lead tip (dimension E) in millimetres; 0 for packages without leads or when not given")
    var leadSpanMin: Double
    @Guide(description: "The maximum overall width from lead tip to lead tip (dimension E) in millimetres; 0 for packages without leads or when not given")
    var leadSpanMax: Double
    @Guide(description: "The minimum foot or terminal length (dimension L) in millimetres; 0 when not given")
    var leadLengthMin: Double
    @Guide(description: "The maximum foot or terminal length (dimension L) in millimetres; 0 when not given")
    var leadLengthMax: Double
    @Guide(description: "The minimum lead or terminal width (dimension b) in millimetres; 0 when not given")
    var leadWidthMin: Double
    @Guide(description: "The maximum lead or terminal width (dimension b) in millimetres; 0 when not given")
    var leadWidthMax: Double
    @Guide(description: "The nominal exposed (thermal) pad width in millimetres; 0 when the package has none")
    var exposedPadWidth: Double
    @Guide(description: "The nominal exposed (thermal) pad length in millimetres; 0 when the package has none")
    var exposedPadLength: Double
}

/// Foundation Models calls. The model's context is small (about 4000 tokens), so every page is
/// asked about in pieces, each in a fresh session.
@available(iOS 26.0, *)
enum AppleModelExtractor {
    static let pinInstructions = """
        You read pin tables in electronic component datasheets. Answer only from the given text. \
        List each pin of the device once with its number, name and electrical type. \
        Power supply and ground pins are power_in. Pins marked I are input, O output, I/O bidirectional. \
        Ignore ordering information, register tables and timing tables.
        """
    static let packageInstructions = """
        You read package drawings and dimension tables in electronic component datasheets. Answer only \
        from the given text, in millimetres (convert from inches or mils when only those are given). \
        Use 0 for every value the text does not give.
        """

    static func extract(pinPages: [String], packagePages: [String]) async -> DatasheetExtraction {
        var result = DatasheetExtraction()
        var seen = Set<String>()

        for page in pinPages.prefix(3) {
            for chunk in DatasheetText.chunks(page, size: 4000) {
                do {
                    let session = LanguageModelSession(instructions: pinInstructions)
                    let reply = try await session.respond(to: "Datasheet text:\n" + chunk, generating: ModelPinTable.self)

                    for pin in reply.content.pins {
                        let number = pin.number.trimmingCharacters(in: .whitespaces)

                        guard !number.isEmpty, seen.insert(number).inserted else { continue }

                        result.pins.append(PinRow(number: number, name: pin.name.trimmingCharacters(in: .whitespaces),
                                                  type: PinElectricalType(loose: pin.type)))
                    }
                } catch {
                    result.problems.append(error.localizedDescription)
                }
            }
        }

        for page in packagePages.prefix(2) where result.family == nil {
            guard let chunk = DatasheetText.chunks(page, size: 4000).first else { continue }

            do {
                let session = LanguageModelSession(instructions: packageInstructions)
                let reply = try await session.respond(to: "Datasheet text:\n" + chunk, generating: ModelPackage.self)
                apply(reply.content, to: &result)
            } catch {
                result.problems.append(error.localizedDescription)
            }
        }

        return result
    }

    private static func apply(_ p: ModelPackage, to result: inout DatasheetExtraction) {
        result.family = PartFamily(loose: p.family)
        result.pinCount = p.pins > 0 ? p.pins : nil
        result.pitch = p.pitch > 0 ? p.pitch : nil

        func range(_ low: Double, _ high: Double) -> RangeText? {
            low > 0 || high > 0 ? RangeText(low, high) : nil
        }

        result.bodyX = range(p.bodyWidthMin, p.bodyWidthMax)
        result.bodyY = range(p.bodyLengthMin, p.bodyLengthMax)
        result.span = range(p.leadSpanMin, p.leadSpanMax)
        result.leadLength = range(p.leadLengthMin, p.leadLengthMax)
        result.leadWidth = range(p.leadWidthMin, p.leadWidthMax)

        if p.exposedPadWidth > 0 {
            result.exposedPad = (p.exposedPadWidth, p.exposedPadLength > 0 ? p.exposedPadLength : p.exposedPadWidth)
        }
    }
}
#endif

// MARK: - The sheet

/// Opens a datasheet, shows its likely pin and package pages and fills the draft from them.
struct DatasheetSheet: View {
    @EnvironmentObject private var licence: LicenseStore
    @Environment(\.dismiss) private var dismiss
    @Binding var draft: PartDraft
    @State private var document: PDFDocument?
    @State private var fileName = ""
    @State private var pages: [DatasheetPage] = []
    @State private var selected = 0
    @State private var showImporter = false
    @State private var working = false
    @State private var message: String?

    private var ordered: [DatasheetPage] {
        pages.sorted { max($0.pinScore, $0.packageScore) > max($1.pinScore, $1.packageScore) }
    }

    var body: some View {
        NavigationStack {
            Group {
                if !licence.isPro {
                    locked
                } else if let document {
                    HStack(spacing: 0) {
                        pageList
                            .frame(width: 240)
                        Divider()
                        PDFPageView(document: document, pageIndex: selected)
                    }
                } else {
                    VStack(spacing: 16) {
                        Image(systemName: "doc.text.magnifyingglass")
                            .font(.system(size: 48))
                            .foregroundStyle(.secondary)
                        Text("Open the datasheet of the part (PDF).")
                        Button("Choose PDF") { showImporter = true }
                            .buttonStyle(.borderedProminent)
                        aiNote
                    }
                    .padding()
                }
            }
            .navigationTitle(fileName.isEmpty ? String(localized: "Datasheet") : fileName)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }

                ToolbarItemGroup(placement: .primaryAction) {
                    if licence.isPro && document != nil {
                        Button("Choose PDF") { showImporter = true }

                        Button("Read this page") { readPage() }
                            .disabled(working)

                        if DatasheetAI.state == .ready {
                            Button {
                                extractWithModel()
                            } label: {
                                Label("Read with Apple Intelligence", systemImage: "sparkles")
                            }
                            .disabled(working)
                        }
                    }
                }
            }
            .fileImporter(isPresented: $showImporter, allowedContentTypes: [.pdf]) { result in
                if case .success(let url) = result {
                    open(url)
                }
            }
            .overlay {
                if working {
                    ProgressView {
                        Text("Reading the datasheet…")
                    }
                    .padding()
                    .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 12))
                }
            }
            .alert("Datasheet", isPresented: Binding(get: { message != nil }, set: { if !$0 { message = nil } })) {
                Button("OK", role: .cancel) {}
            } message: {
                Text(message ?? "")
            }
        }
    }

    private var locked: some View {
        VStack(spacing: 12) {
            Image(systemName: "lock.fill")
                .font(.system(size: 40))
                .foregroundStyle(.secondary)
            Text("Reading datasheets is part of Netloom Pro.")
                .font(.headline)
            Text("You can still fill in the package and the pin table by hand; that stays free.")
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
        }
        .padding(32)
    }

    @ViewBuilder
    private var aiNote: some View {
        switch DatasheetAI.state {
        case .ready:
            Text("Apple Intelligence reads the pin table and the package on this device; nothing is sent anywhere.")
                .font(.footnote)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
        case .notEnabled:
            Text("Turn on Apple Intelligence in Settings to let it read the datasheet. Until then, pin tables are read line by line.")
                .font(.footnote)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
        case .notReady:
            Text("The Apple Intelligence model is still downloading. Until then, pin tables are read line by line.")
                .font(.footnote)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
        case .deviceNotEligible, .unsupported:
            Text("This iPad has no Apple Intelligence: pin tables are read line by line, the package dimensions are typed by hand.")
                .font(.footnote)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
        }
    }

    private var pageList: some View {
        List(ordered) { page in
            Button {
                selected = page.id
            } label: {
                VStack(alignment: .leading, spacing: 2) {
                    Text("Page \(Int(page.id + 1))")
                        .foregroundStyle(Color.primary)

                    if page.pinScore >= 3 {
                        Text("Pin table")
                            .font(.caption)
                            .foregroundStyle(Color.accentColor)
                    }

                    if page.packageScore >= 3 {
                        Text("Package drawing")
                            .font(.caption)
                            .foregroundStyle(Color.accentColor)
                    }
                }
            }
            .listRowBackground(selected == page.id ? Color.accentColor.opacity(0.18) : Color.clear)
        }
        .listStyle(.plain)
    }

    private func open(_ url: URL) {
        let scoped = url.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                url.stopAccessingSecurityScopedResource()
            }
        }

        guard let data = try? Data(contentsOf: url), let doc = PDFDocument(data: data) else {
            message = String(localized: "The file could not be opened.")
            return
        }

        document = doc
        fileName = url.deletingPathExtension().lastPathComponent
        pages = DatasheetText.pages(of: doc)
        selected = ordered.first?.id ?? 0

        if draft.datasheet.isEmpty {
            draft.datasheet = url.lastPathComponent
        }
    }

    /// The line reader on the page on screen.
    private func readPage() {
        guard let page = pages.first(where: { $0.id == selected }) else { return }

        let rows = DatasheetText.pinRows(from: page.text, pinCount: draft.packagePinCount)

        guard !rows.isEmpty else {
            message = String(localized: "No pin table lines were found on this page.")
            return
        }

        draft.pins = rows
        draft.fromDatasheet = true
        dismiss()
    }

    /// The on-device model on the best pin pages and package pages.
    private func extractWithModel() {
        let pinPages = pages.filter { $0.pinScore > 0 }.sorted { $0.pinScore > $1.pinScore }.map(\.text)
        let packagePages = pages.filter { $0.packageScore > 0 }.sorted { $0.packageScore > $1.packageScore }.map(\.text)
        let current = pages.first(where: { $0.id == selected })?.text
        working = true

        Task {
            let found = await DatasheetAI.extract(pinPages: pinPages.isEmpty ? [current ?? ""] : pinPages,
                                                  packagePages: packagePages)
            working = false
            apply(found)
        }
    }

    private func apply(_ found: DatasheetExtraction) {
        guard !found.pins.isEmpty || found.family != nil else {
            message = found.problems.first ?? String(localized: "Nothing could be read from this datasheet.")
            return
        }

        if !found.pins.isEmpty {
            draft.pins = found.pins
        }

        if let family = found.family {
            draft.family = family
        }

        if let n = found.pinCount {
            draft.pinCount = "\(n)"
        }

        if let p = found.pitch {
            draft.pitch = formatMillimetres(p)
        }

        // a TO-252 style package is made from its land pattern; the body is measured the other
        // way round there, so the series' outline is kept
        if draft.family.kind != .tabSmd {
            if let v = found.bodyX { draft.bodyX = v }
            if let v = found.bodyY { draft.bodyY = v }
            if let v = found.span { draft.span = v }
            if let v = found.leadLength { draft.leadLength = v }
            if let v = found.leadWidth { draft.leadWidth = v }
        }

        if let pad = found.exposedPad {
            draft.exposedPad = true
            draft.epX = formatMillimetres(pad.0)
            draft.epY = formatMillimetres(pad.1)
        }

        draft.fromDatasheet = true
        dismiss()
    }
}

/// One page of a PDF (PDFKit), scaled to fit.
struct PDFPageView: UIViewRepresentable {
    let document: PDFDocument
    let pageIndex: Int

    func makeUIView(context: Context) -> PDFView {
        let view = PDFView()
        view.autoScales = true
        view.displayMode = .singlePageContinuous
        view.document = document
        return view
    }

    func updateUIView(_ view: PDFView, context: Context) {
        if view.document !== document {
            view.document = document
        }

        if let page = document.page(at: pageIndex), view.currentPage !== page {
            view.go(to: page)
        }
    }
}
