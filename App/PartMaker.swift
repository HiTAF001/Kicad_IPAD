// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Phase 9: new library parts (docs/faz9-datasheet-kutuphane.md). A package described by its
// datasheet dimensions becomes a KiCad footprint and a pin table becomes a symbol (core/src/fpgen,
// core/src/symgen); both are previewed and added to a project folder's libraries:
// <Library>.pretty/<footprint>.kicad_mod, <Library>.kicad_sym, and a row in fp-lib-table and
// sym-lib-table. The datasheet import (DatasheetImport.swift, Netloom Pro) fills the same draft.

import SwiftUI
import UniformTypeIdentifiers

// MARK: - Core calls

/// A footprint, symbol library or library table the core made, with its notes for the user.
struct GeneratedLibraryText: Sendable {
    let name: String
    let text: Data
    let warnings: [String]
}

/// The kp_libgen_* calls of kpcore.h.
enum LibGen {
    /// Footprint (.kicad_mod) from a package description (JSON).
    static func footprint(_ json: Data) throws -> GeneratedLibraryText {
        let result = json.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> OpaquePointer? in
            kp_libgen_footprint(raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count)
        }
        return try take(result)
    }

    /// Symbol library (.kicad_sym) holding one symbol made from a pin list (JSON).
    static func symbol(_ json: Data) throws -> GeneratedLibraryText {
        let result = json.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> OpaquePointer? in
            kp_libgen_symbol(raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count)
        }
        return try take(result)
    }

    /// A symbol library (nil = new) with the symbols of `symbols` added or replaced.
    static func putSymbols(library: Data?, symbols: Data) throws -> Data {
        let old = library ?? Data()
        let result = old.withUnsafeBytes { (lib: UnsafeRawBufferPointer) -> OpaquePointer? in
            symbols.withUnsafeBytes { (sym: UnsafeRawBufferPointer) -> OpaquePointer? in
                kp_libgen_put_symbols(lib.baseAddress?.assumingMemoryBound(to: CChar.self), lib.count,
                                      sym.baseAddress?.assumingMemoryBound(to: CChar.self), sym.count)
            }
        }
        return try take(result).text
    }

    /// An fp-lib-table or sym-lib-table (nil = new) with a row name -> uri; a row of that name is replaced.
    static func putTableRow(table: Data?, symbols: Bool, name: String, uri: String, descr: String) throws -> Data {
        let old = table ?? Data()
        let result = old.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> OpaquePointer? in
            kp_libgen_put_table_row(raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count,
                                    symbols ? 1 : 0, name, uri, descr)
        }
        return try take(result).text
    }

    private static func take(_ result: OpaquePointer?) throws -> GeneratedLibraryText {
        guard let result else {
            throw NetloomError.message(String(localized: "Out of memory."))
        }

        defer { kp_libgen_free(result) }

        guard kp_libgen_ok(result) != 0 else {
            throw NetloomError.message(String(cString: kp_libgen_error(result)))
        }

        var length = 0
        let bytes: UnsafePointer<CChar>? = kp_libgen_text(result, &length)
        let text = bytes.map { Data(bytes: $0, count: length) } ?? Data()
        let count = kp_libgen_warning_count(result)
        var warnings: [String] = []

        for index in 0..<count {
            warnings.append(String(cString: kp_libgen_warning(result, index)))
        }

        return GeneratedLibraryText(name: String(cString: kp_libgen_name(result)), text: text, warnings: warnings)
    }
}

// MARK: - The draft

/// KiCad's electrical pin types.
enum PinElectricalType: String, CaseIterable, Identifiable, Sendable {
    case input
    case output
    case bidirectional
    case triState = "tri_state"
    case passive
    case powerIn = "power_in"
    case powerOut = "power_out"
    case openCollector = "open_collector"
    case openEmitter = "open_emitter"
    case noConnect = "no_connect"
    case unspecified
    case free

    var id: String { rawValue }

    var title: String {
        switch self {
        case .input: return String(localized: "Input")
        case .output: return String(localized: "Output")
        case .bidirectional: return String(localized: "Bidirectional")
        case .triState: return String(localized: "Tri-state")
        case .passive: return String(localized: "Passive")
        case .powerIn: return String(localized: "Power input")
        case .powerOut: return String(localized: "Power output")
        case .openCollector: return String(localized: "Open collector")
        case .openEmitter: return String(localized: "Open emitter")
        case .noConnect: return String(localized: "Not connected")
        case .unspecified: return String(localized: "Unspecified")
        case .free: return String(localized: "Free pin")
        }
    }

    /// A type written the way datasheets and the language model write it.
    init(loose text: String) {
        let t = text.lowercased().trimmingCharacters(in: .whitespaces)
            .replacingOccurrences(of: " ", with: "_").replacingOccurrences(of: "-", with: "_")

        switch t {
        case "i", "in", "input", "di": self = .input
        case "o", "out", "output", "do": self = .output
        case "io", "i/o", "bidir", "bidirectional", "inout": self = .bidirectional
        case "tri_state", "tristate", "3_state", "three_state", "oz", "o/z": self = .triState
        case "passive", "analog", "a", "ai", "ao": self = .passive
        case "p", "pwr", "power", "power_in", "supply", "ground", "gnd", "g": self = .powerIn
        case "power_out", "po": self = .powerOut
        case "open_collector", "open_drain", "od", "oc": self = .openCollector
        case "open_emitter", "open_source": self = .openEmitter
        case "nc", "no_connect", "not_connected", "n/c": self = .noConnect
        case "free": self = .free
        default: self = .unspecified
        }
    }
}

/// Where a pin goes on the symbol; automatic = from its type.
enum PinSide: String, CaseIterable, Identifiable, Sendable {
    case automatic = ""
    case left
    case right
    case top
    case bottom

    var id: String { rawValue }

    var title: String {
        switch self {
        case .automatic: return String(localized: "Automatic")
        case .left: return String(localized: "Left")
        case .right: return String(localized: "Right")
        case .top: return String(localized: "Top")
        case .bottom: return String(localized: "Bottom")
        }
    }
}

/// One row of the pin table.
struct PinRow: Identifiable, Equatable, Sendable {
    var id = UUID()
    var number = ""
    var name = ""
    var type: PinElectricalType = .unspecified
    var side: PinSide = .automatic
}

/// How the leads of a family sit (decides which dimensions the form asks for).
enum PackageKind {
    case gullwingDual, gullwingQuad, noLeadDual, noLeadQuad, dip
    /// two-terminal chips (R, C, L)
    case chip
    /// SOT-223: gull-wing leads on one side, the tab opposite
    case gullwingTab
    /// TO-252 style: the datasheet's land pattern for the leads and the tab
    case tabSmd
}

/// The package families the form offers (the core knows a few more names, see fpgen.cpp).
enum PartFamily: String, CaseIterable, Identifiable, Sendable {
    case soic = "SOIC"
    case ssop = "SSOP"
    case tssop = "TSSOP"
    case msop = "MSOP"
    case sot23 = "SOT-23"
    case qfp = "QFP"
    case lqfp = "LQFP"
    case tqfp = "TQFP"
    case qfn = "QFN"
    case dfn = "DFN"
    case son = "SON"
    case dip = "DIP"
    case sot223 = "SOT-223"
    case to252 = "TO-252"
    case to263 = "TO-263"
    case to268 = "TO-268"
    case resistor = "R"
    case capacitor = "C"
    case inductor = "L"

    var id: String { rawValue }

    var kind: PackageKind {
        switch self {
        case .soic, .ssop, .tssop, .msop, .sot23: return .gullwingDual
        case .qfp, .lqfp, .tqfp: return .gullwingQuad
        case .qfn: return .noLeadQuad
        case .dfn, .son: return .noLeadDual
        case .dip: return .dip
        case .sot223: return .gullwingTab
        case .to252, .to263, .to268: return .tabSmd
        case .resistor, .capacitor, .inductor: return .chip
        }
    }

    /// The name in the package picker.
    var title: String {
        switch self {
        case .resistor: return String(localized: "Chip resistor")
        case .capacitor: return String(localized: "Chip capacitor")
        case .inductor: return String(localized: "Chip inductor")
        case .to252: return "TO-252 (DPAK)"
        case .to263: return "TO-263 (D²PAK)"
        case .to268: return "TO-268 (D³PAK)"
        default: return rawValue
        }
    }

    /// The chip sizes the core knows for this family (imperial, metric), as the KiCad library has them.
    var chipSizes: [ChipSizeOption] {
        sizePairs.map { ChipSizeOption(code: $0.0, metric: $0.1) }
    }

    private var sizePairs: [(String, String)] {
        switch self {
        case .resistor:
            return [("01005", "0402"), ("0201", "0603"), ("0402", "1005"), ("0603", "1608"), ("0805", "2012"),
                    ("1206", "3216"), ("1210", "3225"), ("1812", "4532"), ("2010", "5025"), ("2512", "6332"),
                    ("2816", "7142"), ("4020", "10251")]
        case .capacitor:
            return [("01005", "0402"), ("0201", "0603"), ("0402", "1005"), ("0504", "1310"), ("0603", "1608"),
                    ("0805", "2012"), ("1206", "3216"), ("1210", "3225"), ("1808", "4520"), ("1812", "4532"),
                    ("1825", "4564"), ("2220", "5750"), ("2225", "5664"), ("3640", "9110")]
        case .inductor:
            return [("01005", "0402"), ("0201", "0603"), ("0402", "1005"), ("0603", "1608"), ("0805", "2012"),
                    ("1008", "2520"), ("1206", "3216"), ("1210", "3225"), ("1806", "4516"), ("1812", "4532"),
                    ("2010", "5025"), ("2512", "6332")]
        default:
            return []
        }
    }

    /// A family name from a datasheet or the language model ("LQFP-48" -> .lqfp).
    init?(loose text: String) {
        let t = text.uppercased().trimmingCharacters(in: .whitespaces)

        if let exact = PartFamily(rawValue: t) {
            self = exact
            return
        }

        // chips (R, C, L) only by their exact name: a one-letter prefix would match "LQFP"
        let order: [PartFamily] = [.tssop, .ssop, .msop, .soic, .sot223, .sot23, .lqfp, .tqfp, .qfp, .qfn, .dfn,
                                   .son, .dip, .to252, .to263, .to268]
        let synonyms: [String: PartFamily] = ["SO": .soic, "SOP": .soic, "VSSOP": .msop, "HTSSOP": .tssop,
                                              "SOT23": .sot23, "TSOT": .sot23, "VQFN": .qfn, "WQFN": .qfn,
                                              "UQFN": .qfn, "LFCSP": .qfn, "MLF": .qfn, "WSON": .son,
                                              "VSON": .son, "PDIP": .dip, "SOT223": .sot223, "DPAK": .to252,
                                              "TO252": .to252, "D2PAK": .to263, "DDPAK": .to263, "TO263": .to263,
                                              "D3PAK": .to268, "TO268": .to268]

        for (key, family) in synonyms where t.hasPrefix(key + "-") || t == key {
            self = family
            return
        }

        guard let found = order.first(where: { t.hasPrefix($0.rawValue) }) else { return nil }

        self = found
    }
}

/// A chip size in the picker: "0603" and its metric name "1608".
struct ChipSizeOption: Identifiable, Hashable, Sendable {
    let code: String
    let metric: String

    var id: String { code }
}

/// A datasheet dimension as typed: minimum and maximum (one of them alone = exact).
struct RangeText: Equatable, Sendable {
    var min = ""
    var max = ""

    init(min: String = "", max: String = "") {
        self.min = min
        self.max = max
    }

    init(_ low: Double, _ high: Double) {
        min = low > 0 ? formatMillimetres(low) : ""
        max = high > 0 ? formatMillimetres(high) : ""
    }

    var isEmpty: Bool {
        min.trimmingCharacters(in: .whitespaces).isEmpty && max.trimmingCharacters(in: .whitespaces).isEmpty
    }

    /// The JSON value the core reads: [min, max], one number, or nil.
    var json: Any? {
        let a = parseMillimetres(min)
        let b = parseMillimetres(max)

        switch (a, b) {
        case let (a?, b?): return [Swift.min(a, b), Swift.max(a, b)]
        case let (a?, nil): return a
        case let (nil, b?): return b
        default: return nil
        }
    }
}

/// Everything the new-part form holds.
struct PartDraft: Equatable, Sendable {
    var name = ""
    var datasheet = ""
    var family: PartFamily = .soic
    var pinCount = "8"
    var pitch = "1.27"
    var bodyX = RangeText()
    var bodyY = RangeText()
    var span = RangeText()
    var leadLength = RangeText()
    var leadWidth = RangeText()
    var exposedPad = false
    var epX = ""
    var epY = ""
    var rowSpacing = "7.62"
    var drill = "0.8"
    /// longer pads outwards (SMD): KiCad's _HandSolder footprints
    var handSolder = false
    /// chips: a size from the table ("0603"), empty = the body and terminal typed in
    var chipSize = "0603"
    /// SOT-223: tab width (the tab is as long as a lead's foot)
    var tabWidth = RangeText()
    /// SOT-223 / TO-252: the tab's pad number, empty = the core's default
    var tabPin = ""
    /// TO-252: the centre lead is cut off, the tab takes its number
    var cutCentre = false
    /// TO-252: the recommended land pattern (empty = the KiCad library's for the lead count and pitch)
    var leadPadX = ""
    var leadPadY = ""
    var tabPadX = ""
    var tabPadY = ""
    var landLength = ""
    var pins: [PinRow] = []
    var libraryName = "Netloom"
    /// set when the datasheet import filled the form: the table is a suggestion to check
    var fromDatasheet = false

    var packagePinCount: Int? {
        family.kind == .chip ? 2 : Int(pinCount.trimmingCharacters(in: .whitespaces))
    }

    /// The pad numbers the footprint gets, so the pins the symbol should have (as fpgen.cpp
    /// padNumbers counts them: a tab may share a lead's number); the exposed pad is not counted.
    var footprintPinCount: Int? {
        guard let n = packagePinCount else { return nil }

        let tab = Int(tabPin.trimmingCharacters(in: .whitespaces)) ?? 0

        switch family.kind {
        case .gullwingTab:
            return tab > 0 && tab <= n ? n : n + 1
        case .tabSmd:
            let centre = 1 + n / 2
            let cut = cutCentre && n % 2 == 1
            let tabNumber = tab > 0 ? tab : (cut ? centre : n + 1)
            let shared = tabNumber <= n && !(cut && tabNumber == centre)
            return n - (cut ? 1 : 0) + (shared ? 0 : 1)
        default:
            return n
        }
    }

    /// The family the picker chose; leaving or entering a chip or tab package resets the pin
    /// count and pitch to that kind's usual values (the datasheet import sets the family directly).
    mutating func selectFamily(_ new: PartFamily) {
        guard new != family else { return }

        let oldKind = family.kind
        family = new

        guard new.kind != oldKind else { return }

        switch new.kind {
        case .gullwingTab:
            pinCount = "3"
            pitch = "2.3"
        case .tabSmd:
            // empty pitch and body: the series' land pattern and outline for this lead count
            // (a body typed for another kind is measured the other way round)
            pinCount = "3"
            pitch = ""
            bodyX = RangeText()
            bodyY = RangeText()
        case .chip:
            pinCount = "2"
        case .dip:
            if [.chip, .gullwingTab, .tabSmd].contains(oldKind) {
                pinCount = "8"
                pitch = "2.54"
            }
        case .gullwingDual, .gullwingQuad, .noLeadDual, .noLeadQuad:
            if [.chip, .gullwingTab, .tabSmd].contains(oldKind) {
                pinCount = "8"
                pitch = "1.27"
            }
        }

        if new.kind == .chip, !chipSize.isEmpty, !new.chipSizes.contains(where: { $0.code == chipSize }) {
            chipSize = "0603"
        }
    }

    /// Library names become file names: letters, digits, "_", "-" and ".".
    var safeLibraryName: String {
        let allowed = CharacterSet.alphanumerics.union(CharacterSet(charactersIn: "_-."))
        let cleaned = String(libraryName.trimmingCharacters(in: .whitespaces).unicodeScalars
            .map { allowed.contains($0) ? Character($0) : "_" })
        return cleaned.isEmpty ? "Netloom" : cleaned
    }

    /// The package description for kp_libgen_footprint.
    func packageJSON() -> Data? {
        var spec: [String: Any] = ["family": family.rawValue]

        if let n = packagePinCount, family.kind != .chip {
            spec["pins"] = n
        }

        if handSolder, family.kind != .dip {
            spec["hand_solder"] = true
        }

        if let t = Int(tabPin.trimmingCharacters(in: .whitespaces)), t > 0,
           family.kind == .gullwingTab || family.kind == .tabSmd {
            spec["tab_pin"] = t
        }

        switch family.kind {
        case .chip:
            if chipSize.isEmpty {
                // a size the table does not have: body length and width, terminal length
                spec["body_x"] = bodyX.json
                spec["body_y"] = bodyY.json
                spec["lead_length"] = leadLength.json
            } else {
                spec["size"] = chipSize
            }

        case .gullwingTab:
            if let p = parseMillimetres(pitch) {
                spec["pitch"] = p
            }

            spec["body_x"] = bodyX.json
            spec["body_y"] = bodyY.json
            spec["lead_span_x"] = span.json
            spec["lead_length"] = leadLength.json
            spec["lead_width"] = leadWidth.json
            spec["tab_width"] = tabWidth.json

        case .tabSmd:
            // all optional: what is left empty comes from the series' land pattern
            if let p = parseMillimetres(pitch) {
                spec["pitch"] = p
            }

            if cutCentre {
                spec["cut_centre"] = true
            }

            if let x = parseMillimetres(leadPadX), let y = parseMillimetres(leadPadY) {
                spec["lead_pad"] = [x, y]
            }

            if let x = parseMillimetres(tabPadX), let y = parseMillimetres(tabPadY) {
                spec["tab_pad"] = [x, y]
            }

            if let l = parseMillimetres(landLength) {
                spec["land_length"] = l
            }

            spec["body_x"] = bodyX.json
            spec["body_y"] = bodyY.json

        case .dip:
            if let p = parseMillimetres(pitch) {
                spec["pitch"] = p
            }

            if let r = parseMillimetres(rowSpacing) {
                spec["row_spacing"] = r
            }

            if let d = parseMillimetres(drill) {
                spec["drill"] = d
            }

            if let x = bodyX.json {
                spec["body_x"] = x
            }

            if let y = bodyY.json {
                spec["body_y"] = y
            }

        case .gullwingDual, .gullwingQuad, .noLeadDual, .noLeadQuad:
            if let p = parseMillimetres(pitch) {
                spec["pitch"] = p
            }

            spec["body_x"] = bodyX.json
            spec["body_y"] = bodyY.json
            spec["lead_length"] = leadLength.json
            spec["lead_width"] = leadWidth.json

            if family.kind == .gullwingDual || family.kind == .gullwingQuad {
                spec["lead_span_x"] = span.json
            }

            if family.kind == .gullwingQuad {
                spec["lead_span_y"] = span.json
            }

            if exposedPad, let x = parseMillimetres(epX) {
                spec["ep_x"] = x
                spec["ep_y"] = parseMillimetres(epY) ?? x
            }
        }

        return try? JSONSerialization.data(withJSONObject: spec, options: [.sortedKeys])
    }

    /// The pin list for kp_libgen_symbol; the footprint field points at the generated footprint.
    func symbolJSON(footprint: String) -> Data? {
        let rows = pins.filter { !$0.number.trimmingCharacters(in: .whitespaces).isEmpty }
        let partName = name.trimmingCharacters(in: .whitespaces)
        var spec: [String: Any] = [
            "name": partName,
            "value": partName,
            "pins": rows.map { row -> [String: Any] in
                var pin: [String: Any] = ["number": row.number.trimmingCharacters(in: .whitespaces),
                                          "name": row.name.trimmingCharacters(in: .whitespaces),
                                          "type": row.type.rawValue]

                if row.side != .automatic {
                    pin["side"] = row.side.rawValue
                }

                return pin
            },
        ]

        if !footprint.isEmpty {
            spec["footprint"] = footprint
        }

        let link = datasheet.trimmingCharacters(in: .whitespaces)

        if !link.isEmpty {
            spec["datasheet"] = link
        }

        return try? JSONSerialization.data(withJSONObject: spec, options: [.sortedKeys])
    }

    /// A filled form for the CI screenshot (-NetloomPanel newpart): 74HC595 in SOIC-16 (JEDEC MS-012AC).
    static var demo: PartDraft {
        var d = PartDraft()
        d.name = "74HC595"
        d.family = .soic
        d.pinCount = "16"
        d.bodyX = RangeText(min: "3.8", max: "4.0")
        d.bodyY = RangeText(min: "9.8", max: "10.0")
        d.span = RangeText(min: "5.8", max: "6.2")
        d.leadLength = RangeText(min: "0.4", max: "1.27")
        d.leadWidth = RangeText(min: "0.31", max: "0.51")

        let pins: [(String, PinElectricalType)] = [
            ("QB", .triState), ("QC", .triState), ("QD", .triState), ("QE", .triState), ("QF", .triState),
            ("QG", .triState), ("QH", .triState), ("GND", .powerIn), ("QH'", .output), ("~SRCLR", .input),
            ("SRCLK", .input), ("RCLK", .input), ("~OE", .input), ("SER", .input), ("QA", .triState),
            ("VCC", .powerIn),
        ]
        d.pins = pins.enumerated().map { PinRow(number: "\($0.offset + 1)", name: $0.element.0, type: $0.element.1) }
        return d
    }

    /// Rows 1...n (keeping what is typed in the rows that stay).
    mutating func numberPins(_ count: Int) {
        var rows = Array(pins.prefix(count))

        for i in 0..<rows.count where rows[i].number.trimmingCharacters(in: .whitespaces).isEmpty {
            rows[i].number = "\(i + 1)"
        }

        while rows.count < count {
            rows.append(PinRow(number: "\(rows.count + 1)"))
        }

        pins = rows
    }
}

// MARK: - Writing into a project

/// Adds a generated part to the libraries of a KiCad project folder.
enum PartInstaller {
    /// Writes the footprint, merges the symbol (nil: there is none) and adds the table rows; returns
    /// the files written.
    static func install(footprint: GeneratedLibraryText?, symbol: GeneratedLibraryText?, library: String,
                        folder: URL) throws -> [String] {
        let scoped = folder.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                folder.stopAccessingSecurityScopedResource()
            }
        }

        // refuse before writing anything when a table already uses the name for another library
        let fpURI = "${KIPRJMOD}/\(library).pretty"
        let symURI = "${KIPRJMOD}/\(library).kicad_sym"
        let fpTable = footprint == nil ? nil : try tableText(folder, "fp-lib-table", library: library, uri: fpURI)
        let symTable = symbol == nil ? nil : try tableText(folder, "sym-lib-table", library: library, uri: symURI)
        var written: [String] = []

        if let footprint {
            let pretty = folder.appendingPathComponent(library + ".pretty", isDirectory: true)
            try FileManager.default.createDirectory(at: pretty, withIntermediateDirectories: true)
            try footprint.text.write(to: pretty.appendingPathComponent(footprint.name + ".kicad_mod"), options: .atomic)
            written.append("\(library).pretty/\(footprint.name).kicad_mod")
        }

        if let symbol {
            let symFile = folder.appendingPathComponent(library + ".kicad_sym")
            let merged = try LibGen.putSymbols(library: try? Data(contentsOf: symFile), symbols: symbol.text)
            try merged.write(to: symFile, options: .atomic)
            written.append("\(library).kicad_sym")
        }

        if let fpTable {
            let table = try LibGen.putTableRow(table: fpTable.data, symbols: false, name: library, uri: fpURI,
                                               descr: "Parts made by Netloom")
            try table.write(to: fpTable.url, options: .atomic)
            written.append("fp-lib-table")
        }

        if let symTable {
            let table = try LibGen.putTableRow(table: symTable.data, symbols: true, name: library, uri: symURI,
                                               descr: "Parts made by Netloom")
            try table.write(to: symTable.url, options: .atomic)
            written.append("sym-lib-table")
        }

        return written
    }

    /// The table to update (nil when it already has the row); throws when the name points elsewhere.
    private static func tableText(_ folder: URL, _ file: String, library: String,
                                  uri: String) throws -> (url: URL, data: Data?)? {
        let url = folder.appendingPathComponent(file)
        let data = try? Data(contentsOf: url)

        if let data, let text = String(data: data, encoding: .utf8) {
            for line in text.components(separatedBy: .newlines) where line.contains("(name \"\(library)\")") {
                if line.contains("(uri \"\(uri)\")") {
                    return nil
                }

                throw NetloomError.message(String(localized: "The project already has a library named \(library) that points elsewhere. Choose another library name."))
            }
        }

        return (url, data)
    }
}

// MARK: - The sheet

/// Package dimensions and a pin table in, a footprint and a symbol out, added to a project.
struct PartMakerSheet: View {
    @EnvironmentObject private var licence: LicenseStore
    @Environment(\.dismiss) private var dismiss
    @State private var draft = PartDraft()
    @State private var footprint: GeneratedLibraryText?
    @State private var symbol: GeneratedLibraryText?
    @State private var footprintPreview: LoadedBoard?
    @State private var symbolPreview: LoadedBoard?
    @State private var footprintBounds: BoardBounds?
    @State private var symbolBounds: BoardBounds?
    @State private var footprintError: String?
    @State private var symbolError: String?
    @State private var fitToken = 0
    @State private var showFolderPicker = false
    @State private var showDatasheet = false
    @State private var installed: [String]?
    @State private var installError: String?

    private var pinMismatch: Bool {
        guard let n = draft.footprintPinCount, !draft.pins.isEmpty else { return false }

        let extra = draft.exposedPad && hasExposedPadOption ? 1 : 0
        return draft.pins.count != n && draft.pins.count != n + extra
    }

    /// Families that can have an exposed (thermal) pad under the body.
    private var hasExposedPadOption: Bool {
        [.gullwingDual, .gullwingQuad, .noLeadDual, .noLeadQuad].contains(draft.family.kind)
    }

    /// The family picker: a choice by hand also resets the pin count and pitch when the kind changes.
    private var familyBinding: Binding<PartFamily> {
        Binding(get: { draft.family }, set: { draft.selectFamily($0) })
    }

    var body: some View {
        NavigationStack {
            HStack(spacing: 0) {
                form
                    .frame(minWidth: 340, idealWidth: 420, maxWidth: 480)
                Divider()
                previews
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
            }
            .navigationTitle("New part")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }

                ToolbarItemGroup(placement: .primaryAction) {
                    if licence.featureEnabled {
                        Button {
                            showDatasheet = true
                        } label: {
                            Label("From datasheet", systemImage: "doc.text.magnifyingglass")
                        }
                    }
                }

                ToolbarItem(placement: .confirmationAction) {
                    Button("Add to project") {
                        showFolderPicker = true
                    }
                    .disabled(footprint == nil || symbol == nil)
                }
            }
            .fileImporter(isPresented: $showFolderPicker, allowedContentTypes: [.folder]) { result in
                if case .success(let url) = result {
                    install(into: url)
                }
            }
            .sheet(isPresented: $showDatasheet) {
                DatasheetSheet(draft: $draft)
                    .environmentObject(licence)
            }
            .alert("Part added", isPresented: Binding(get: { installed != nil }, set: { if !$0 { installed = nil } })) {
                Button("OK", role: .cancel) {}
            } message: {
                Text((installed ?? []).joined(separator: "\n"))
            }
            .alert("The part could not be added", isPresented: Binding(get: { installError != nil },
                                                                     set: { if !$0 { installError = nil } })) {
                Button("OK", role: .cancel) {}
            } message: {
                Text(installError ?? "")
            }
        }
        .onAppear {
            // CI screenshot: open with a filled form
            if UserDefaults.standard.string(forKey: "NetloomPanel") == "newpart", draft.pins.isEmpty {
                draft = .demo
            }
        }
        .task(id: draft) {
            // regenerate a moment after the last change
            try? await Task.sleep(nanoseconds: 300_000_000)

            if !Task.isCancelled {
                await regenerate()
            }
        }
    }

    // MARK: Form

    private var form: some View {
        Form {
            if draft.fromDatasheet {
                Section {
                    Label("Read from the datasheet. Check every row against it before adding the part.",
                          systemImage: "exclamationmark.triangle")
                        .foregroundStyle(.orange)
                }
            }

            Section {
                TextField("Part name (e.g. 74HC595)", text: $draft.name)
                    .autocorrectionDisabled()
                    .textInputAutocapitalization(.characters)
                TextField("Datasheet link", text: $draft.datasheet)
                    .keyboardType(.URL)
                    .autocorrectionDisabled()
                    .textInputAutocapitalization(.never)
            } header: {
                Text("Part")
            }

            packageSection
            pinSection

            Section {
                TextField("Library name", text: $draft.libraryName)
                    .autocorrectionDisabled()
                    .textInputAutocapitalization(.never)
            } header: {
                Text("Library")
            } footer: {
                Text("In the project folder you choose, the footprint goes into \(draft.safeLibraryName).pretty and the symbol into \(draft.safeLibraryName).kicad_sym; the library tables get a row for each.")
            }
        }
    }

    private var packageSection: some View {
        Section {
            Picker("Package", selection: familyBinding) {
                ForEach(PartFamily.allCases) { family in
                    Text(verbatim: family.title).tag(family)
                }
            }

            switch draft.family.kind {
            case .chip:
                chipFields
            case .gullwingTab:
                leadCountFields
                gullwingFields
                rangeRow(Text("Tab width (mm)"), $draft.tabWidth)
                tabPinField
            case .tabSmd:
                tabSmdFields
            case .dip, .gullwingDual, .gullwingQuad, .noLeadDual, .noLeadQuad:
                leadCountFields
                classicFields
            }

            if draft.family.kind != .dip {
                Toggle("Hand soldering (longer pads)", isOn: $draft.handSolder)
            }
        } header: {
            Text("Package")
        } footer: {
            switch draft.family.kind {
            case .chip:
                Text("Sizes from the KiCad library's tables; another size takes the body and terminal length. Pads follow IPC-7351B (nominal density).")
            case .tabSmd:
                Text("Pads as the datasheet's recommended land pattern: pad length along the leads, then width. Left empty, the land pattern the KiCad library uses for this lead count and pitch.")
            default:
                Text("Type the minimum and maximum from the datasheet; one value alone is taken as exact. Pads follow IPC-7351B (nominal density), drawings the KiCad library conventions.")
            }
        }
    }

    private var leadCountFields: some View {
        Group {
            TextField(draft.family.kind == .gullwingTab ? "Leads (without the tab)" as LocalizedStringKey : "Pins",
                      text: $draft.pinCount)
                .keyboardType(.numberPad)
            TextField("Pitch (mm)", text: $draft.pitch)
                .keyboardType(.decimalPad)
        }
    }

    private var gullwingFields: some View {
        Group {
            rangeRow(Text("Body width (mm)"), $draft.bodyX)
            rangeRow(Text("Body length (mm)"), $draft.bodyY)
            rangeRow(Text("Lead span, tip to tip (mm)"), $draft.span)
            rangeRow(Text("Lead length (mm)"), $draft.leadLength)
            rangeRow(Text("Lead width (mm)"), $draft.leadWidth)
        }
    }

    private var tabPinField: some View {
        HStack {
            Text("Tab pin number")
            Spacer()
            TextField("Automatic", text: $draft.tabPin)
                .keyboardType(.numberPad)
                .multilineTextAlignment(.trailing)
                .frame(width: 110)
        }
    }

    @ViewBuilder
    private var chipFields: some View {
        Picker("Size", selection: $draft.chipSize) {
            ForEach(draft.family.chipSizes) { size in
                Text(verbatim: "\(size.code) (\(size.metric) Metric)").tag(size.code)
            }

            Text("Custom size").tag("")
        }

        if draft.chipSize.isEmpty {
            rangeRow(Text("Body length (mm)"), $draft.bodyX)
            rangeRow(Text("Body width (mm)"), $draft.bodyY)
            rangeRow(Text("Terminal length (mm)"), $draft.leadLength)
        }
    }

    @ViewBuilder
    private var tabSmdFields: some View {
        TextField("Leads (without the tab)", text: $draft.pinCount)
            .keyboardType(.numberPad)
        HStack {
            Text("Pitch (mm)")
            Spacer()
            TextField("Automatic", text: $draft.pitch)
                .keyboardType(.decimalPad)
                .multilineTextAlignment(.trailing)
                .frame(width: 110)
        }
        Toggle("Centre lead cut (the tab takes its number)", isOn: $draft.cutCentre)
        tabPinField
        sizeRow(Text("Lead pad (mm)"), $draft.leadPadX, $draft.leadPadY)
        sizeRow(Text("Tab pad (mm)"), $draft.tabPadX, $draft.tabPadY)
        HStack {
            Text("Land pattern length (mm)")
            Spacer()
            TextField("Automatic", text: $draft.landLength)
                .keyboardType(.decimalPad)
                .multilineTextAlignment(.trailing)
                .frame(width: 110)
        }
        rangeRow(Text("Body along the leads (mm)"), $draft.bodyX)
        rangeRow(Text("Body across the leads (mm)"), $draft.bodyY)
    }

    /// A pad size: length along the leads, then width.
    private func sizeRow(_ title: Text, _ length: Binding<String>, _ width: Binding<String>) -> some View {
        HStack {
            title
            Spacer()
            TextField("length", text: length)
                .keyboardType(.decimalPad)
                .multilineTextAlignment(.trailing)
                .frame(width: 70)
            Text(verbatim: "×")
                .foregroundStyle(.secondary)
            TextField("width", text: width)
                .keyboardType(.decimalPad)
                .multilineTextAlignment(.trailing)
                .frame(width: 70)
        }
    }

    /// DIP, the gull-wing and the no-lead families.
    @ViewBuilder
    private var classicFields: some View {
        if draft.family.kind == .dip {
            TextField("Row spacing (mm)", text: $draft.rowSpacing)
                .keyboardType(.decimalPad)
            TextField("Hole (mm)", text: $draft.drill)
                .keyboardType(.decimalPad)
        } else {
            if draft.family.kind == .gullwingDual || draft.family.kind == .gullwingQuad {
                gullwingFields
            } else {
                rangeRow(Text("Body width (mm)"), $draft.bodyX)
                rangeRow(Text("Body length (mm)"), $draft.bodyY)
                rangeRow(Text("Terminal length (mm)"), $draft.leadLength)
                rangeRow(Text("Terminal width (mm)"), $draft.leadWidth)
            }

            Toggle("Exposed pad", isOn: $draft.exposedPad)

            if draft.exposedPad {
                TextField("Exposed pad width (mm)", text: $draft.epX)
                    .keyboardType(.decimalPad)
                TextField("Exposed pad length (mm)", text: $draft.epY)
                    .keyboardType(.decimalPad)
            }
        }
    }

    private func rangeRow(_ title: Text, _ value: Binding<RangeText>) -> some View {
        HStack {
            title
            Spacer()
            TextField("min", text: value.min)
                .keyboardType(.decimalPad)
                .multilineTextAlignment(.trailing)
                .frame(width: 70)
            Text(verbatim: "–")
                .foregroundStyle(.secondary)
            TextField("max", text: value.max)
                .keyboardType(.decimalPad)
                .multilineTextAlignment(.trailing)
                .frame(width: 70)
        }
    }

    private var pinSection: some View {
        Section {
            ForEach($draft.pins) { $row in
                HStack(spacing: 8) {
                    TextField("No.", text: $row.number)
                        .frame(width: 48)
                        .autocorrectionDisabled()
                        .textInputAutocapitalization(.characters)
                    TextField("Name", text: $row.name)
                        .autocorrectionDisabled()
                        .textInputAutocapitalization(.characters)
                    Picker("Type", selection: $row.type) {
                        ForEach(PinElectricalType.allCases) { type in
                            Text(type.title).tag(type)
                        }
                    }
                    .labelsHidden()
                    .pickerStyle(.menu)
                    Picker("Side", selection: $row.side) {
                        ForEach(PinSide.allCases) { side in
                            Text(side.title).tag(side)
                        }
                    }
                    .labelsHidden()
                    .pickerStyle(.menu)
                }
            }
            .onDelete { draft.pins.remove(atOffsets: $0) }

            HStack {
                Button {
                    draft.pins.append(PinRow(number: "\(draft.pins.count + 1)"))
                } label: {
                    Label("Add pin", systemImage: "plus")
                }

                Spacer()

                if let n = draft.footprintPinCount, n > 0, n <= 1024, draft.pins.count != n {
                    Button("Make \(Int(n)) rows") {
                        draft.numberPins(n)
                    }
                }
            }
            .buttonStyle(.borderless)
        } header: {
            Text("Pins")
        } footer: {
            if pinMismatch {
                Text("The table has \(draft.pins.count) pins, the package \(Int(draft.footprintPinCount ?? 0)).")
                    .foregroundStyle(.orange)
            } else {
                Text("Names like ~OE or /RESET get an overbar. Same-named power pins (GND, VCC) are stacked.")
            }
        }
    }

    // MARK: Previews

    private var previews: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 12) {
                previewBox(title: footprint?.name, board: footprintPreview, bounds: footprintBounds,
                           error: footprintError, placeholder: Text("Enter the package dimensions."))
                previewBox(title: symbol?.name, board: symbolPreview, bounds: symbolBounds,
                           error: symbolError, placeholder: Text("Enter a name and the pins."))

                let notes = (footprint?.warnings ?? []) + (symbol?.warnings ?? [])

                ForEach(notes, id: \.self) { note in
                    Label(note, systemImage: "exclamationmark.triangle")
                        .font(.callout)
                        .foregroundStyle(.orange)
                }
            }
            .padding(12)
        }
    }

    @ViewBuilder
    private func previewBox(title: String?, board: LoadedBoard?, bounds: BoardBounds?, error: String?,
                            placeholder: Text) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            if let title {
                Text(verbatim: title)
                    .font(.callout.monospaced())
                    .foregroundStyle(.secondary)
            }

            ZStack {
                RoundedRectangle(cornerRadius: 8)
                    .fill(Color(uiColor: .secondarySystemBackground))

                if let error {
                    Text(error)
                        .foregroundStyle(.orange)
                        .padding()
                } else if let board {
                    BoardCanvas(board: board,
                                visibleSlots: Set(board.slots.filter { $0.defaultVisible }.map { $0.id }),
                                hiddenKinds: [],
                                flipped: false,
                                fitToken: fitToken,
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
                                fitBounds: bounds)
                        .clipShape(RoundedRectangle(cornerRadius: 8))
                } else {
                    placeholder
                        .foregroundStyle(.secondary)
                        .padding()
                }
            }
            .frame(height: 280)
        }
    }

    /// Builds both files and their previews off the main thread.
    @MainActor
    private func regenerate() async {
        let draft = self.draft
        let library = draft.safeLibraryName

        let outcome = await Task.detached(priority: .userInitiated) { () -> PartBuild in
            var build = PartBuild()

            if let json = draft.packageJSON() {
                do {
                    let fp = try LibGen.footprint(json)
                    build.footprint = fp
                    build.footprintBoard = try LoadedBoard.loadFootprintPreview(fp.text, name: fp.name)
                } catch {
                    build.footprintError = error.localizedDescription
                }
            }

            let fpName = build.footprint.map { "\(library):\($0.name)" } ?? ""

            if !draft.name.trimmingCharacters(in: .whitespaces).isEmpty, !draft.pins.isEmpty,
               let json = draft.symbolJSON(footprint: fpName) {
                do {
                    let sym = try LibGen.symbol(json)
                    build.symbol = sym
                    build.symbolBoard = try LoadedBoard.loadSymbolPreview(sym.text, name: sym.name)
                } catch {
                    build.symbolError = error.localizedDescription
                }
            }

            return build
        }.value

        guard draft == self.draft else { return }

        footprint = outcome.footprint
        footprintPreview = outcome.footprintBoard
        footprintError = outcome.footprintError
        footprintBounds = outcome.footprintBoard.map { Self.fitBox($0, item: .footprint(0)) }
        symbol = outcome.symbol
        symbolPreview = outcome.symbolBoard
        symbolError = outcome.symbolError
        symbolBounds = outcome.symbolBoard.map { Self.fitBox($0, item: .symbol(0)) }
        fitToken += 1
    }

    /// The part and its texts (the board bounds leave out the texts).
    private static func fitBox(_ board: LoadedBoard, item: PickedItem) -> BoardBounds {
        let b = board.bounds

        guard let f = board.bounds(of: item, wholeNet: false) else { return b }

        if board.isSchematic {
            let margin = 2.54
            return BoardBounds(minX: f.minX - margin, minY: f.minY - margin, maxX: f.maxX + margin, maxY: f.maxY + margin)
        }

        return BoardBounds(minX: min(b.minX, f.minX), minY: min(b.minY, f.minY),
                           maxX: max(b.maxX, f.maxX), maxY: max(b.maxY, f.maxY))
    }

    private func install(into folder: URL) {
        guard let footprint, let symbol else { return }

        do {
            installed = try PartInstaller.install(footprint: footprint, symbol: symbol,
                                                  library: draft.safeLibraryName, folder: folder)
        } catch {
            installError = error.localizedDescription
        }
    }
}

/// What a background regeneration produced.
private struct PartBuild {
    var footprint: GeneratedLibraryText?
    var footprintBoard: LoadedBoard?
    var footprintError: String?
    var symbol: GeneratedLibraryText?
    var symbolBoard: LoadedBoard?
    var symbolError: String?
}
