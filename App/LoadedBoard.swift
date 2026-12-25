// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Swift wrapper around the C core: loads a board, copies its mesh into Metal buffers and keeps
// the metadata the UI needs. Picking, descriptions and highlight ranges are forwarded to the
// core (call those from the main thread only).

import Foundation
import Metal
import simd

enum NetloomError: LocalizedError {
    case message(String)

    var errorDescription: String? {
        switch self {
        case .message(let text): return text
        }
    }
}

/// Item kinds, matching KP_KIND_* in kpcore.h.
enum ItemKind: Int, CaseIterable {
    case pad = 0, via, track, graphic, text, zone, wallPTH, wallNPTH, wallVia, hole
    case label0, label1, label2, label3, label4
}

/// Item types, matching KP_ITEM_* in kpcore.h.
enum ItemType: Int32 {
    case nothing = 0, pad, via, track, arc, footprint, zone, shape, text
    case schSymbol = 9, schPin, schWire, schJunction, schLabel, schSheet, schNote, schSheetPin
}

/// What a LoadedBoard shows (KP_KIND_* in kpcore.h).
enum BoardKind {
    case pcb, gerber, schematic
}

/// One sheet of a schematic hierarchy.
struct SheetEntry: Identifiable, Equatable {
    let id: Int          // index in the hierarchy (0 = root)
    let parent: Int      // -1 for the root
    let sheetItem: Int   // the sheet box in the parent sheet
    let depth: Int
    let name: String
    let page: String
    let file: String

    var title: String { name.isEmpty ? String(localized: "Root sheet") : name }
}

/// A symbol somewhere in a schematic hierarchy (for search).
struct SchematicSymbolEntry: Identifiable {
    let id: Int
    let sheet: Int
    let index: Int
    let reference: String
    let value: String
}

/// Object categories the user can toggle.
enum ObjectCategory: String, CaseIterable, Identifiable {
    case tracks, vias, pads, zones, graphics, texts, holes, labels, ratsnest

    var id: String { rawValue }

    /// Pseudo item kind for the airwires (not a mesh kind, ignored by picking).
    static let ratsnestKind = 100

    var title: String {
        switch self {
        case .tracks: return String(localized: "Tracks")
        case .vias: return String(localized: "Vias")
        case .pads: return String(localized: "Pads")
        case .zones: return String(localized: "Copper zones")
        case .graphics: return String(localized: "Graphics")
        case .texts: return String(localized: "Texts")
        case .holes: return String(localized: "Holes")
        case .labels: return String(localized: "Pad numbers and net names")
        case .ratsnest: return String(localized: "Unconnected (ratsnest)")
        }
    }

    var systemImage: String {
        switch self {
        case .tracks: return "point.topleft.down.curvedto.point.bottomright.up"
        case .vias: return "circle.circle"
        case .pads: return "square.fill"
        case .zones: return "square.fill.on.square.fill"
        case .graphics: return "pencil.and.outline"
        case .texts: return "textformat"
        case .holes: return "smallcircle.filled.circle"
        case .labels: return "number.square"
        case .ratsnest: return "line.diagonal"
        }
    }

    var kinds: [Int] {
        switch self {
        case .tracks: return [ItemKind.track.rawValue]
        case .vias: return [ItemKind.via.rawValue]
        case .pads: return [ItemKind.pad.rawValue]
        case .zones: return [ItemKind.zone.rawValue]
        case .graphics: return [ItemKind.graphic.rawValue]
        case .texts: return [ItemKind.text.rawValue]
        case .holes: return [ItemKind.wallPTH.rawValue, ItemKind.wallNPTH.rawValue,
                             ItemKind.wallVia.rawValue, ItemKind.hole.rawValue]
        case .labels: return [ItemKind.label0.rawValue, ItemKind.label1.rawValue, ItemKind.label2.rawValue,
                              ItemKind.label3.rawValue, ItemKind.label4.rawValue]
        case .ratsnest: return [ObjectCategory.ratsnestKind]
        }
    }
}

/// Layer slot kinds, matching KP_LAYER_* in kpcore.h.
enum LayerKind: Int {
    case copper = 0, silk, mask, paste, adhesive, fab, courtyard, edge, margin, user, virtualSlot
}

struct LayerSlot: Identifiable {
    let id: Int
    let name: String
    let display: String
    let kind: LayerKind
    let side: Int
    let sortFront: Int
    let sortBack: Int
    let color: SIMD4<Float>
    let defaultVisible: Bool
    let indexCount: UInt32
    /// Label slots: shown only together with this layer slot.
    let parentSlot: Int
    /// +1 = only in the top view, -1 = only in the bottom view, 0 = always.
    let viewSide: Int
    /// Board layer index (kp_board_slot_layer), or -1 for virtual / non-PCB slots.
    let boardLayer: Int

    var hasContent: Bool { indexCount > 0 }

    /// Name shown in the layer list: user name, plus the canonical one when different.
    var title: String { display.isEmpty ? name : display }
    var subtitle: String? { (display.isEmpty || display == name || name.hasPrefix("Sch.")) ? nil : name }
}

struct DrawGroup {
    let slot: Int
    let kind: Int
    let color: SIMD4<Float>
    let indexStart: UInt32
    let indexCount: UInt32
    let minZoom: Float
}

struct BoardBounds: Equatable {
    var minX: Double
    var minY: Double
    var maxX: Double
    var maxY: Double

    var width: Double { maxX - minX }
    var height: Double { maxY - minY }
    var midX: Double { (minX + maxX) / 2 }
    var midY: Double { (minY + maxY) / 2 }
}

/// A selectable thing on the board (mirrors kp_item).
struct PickedItem: Equatable, Hashable {
    var type: Int32
    var index: Int32
    var footprint: Int32
    var net: Int32
    var layer: Int32

    init(type: Int32, index: Int32, footprint: Int32 = -1, net: Int32 = 0, layer: Int32 = -1) {
        self.type = type
        self.index = index
        self.footprint = footprint
        self.net = net
        self.layer = layer
    }

    init(_ c: kp_item) {
        self.init(type: c.type, index: c.index, footprint: c.footprint, net: c.net, layer: c.layer)
    }

    /// A whole net, without a particular item.
    static func net(_ net: Int32) -> PickedItem {
        PickedItem(type: ItemType.nothing.rawValue, index: -1, net: net)
    }

    static func footprint(_ index: Int32) -> PickedItem {
        PickedItem(type: ItemType.footprint.rawValue, index: index, footprint: index)
    }

    /// A placed symbol of a schematic sheet.
    static func symbol(_ index: Int32) -> PickedItem {
        PickedItem(type: ItemType.schSymbol.rawValue, index: index)
    }

    var itemType: ItemType { ItemType(rawValue: type) ?? .nothing }

    var cItem: kp_item {
        kp_item(type: type, index: index, footprint: footprint, net: net, layer: layer)
    }
}

struct InfoRow: Identifiable, Equatable {
    let id: Int
    let key: String
    let value: String
}

/// Description produced by the core: a title and key/value rows.
struct ItemDescription: Equatable {
    let title: String
    let rows: [InfoRow]

    static let empty = ItemDescription(title: "", rows: [])

    init(title: String, rows: [InfoRow]) {
        self.title = title
        self.rows = rows
    }

    /// Parses "Title\nKey\tValue\n...".
    init(parsing text: String) {
        var lines = text.components(separatedBy: "\n")
        title = lines.isEmpty ? "" : lines.removeFirst()
        rows = lines.enumerated().compactMap { offset, line in
            let parts = line.components(separatedBy: "\t")
            guard parts.count >= 2 else { return nil }
            return InfoRow(id: offset, key: parts[0], value: parts.dropFirst().joined(separator: "\t"))
        }
    }

    func value(for key: String) -> String? {
        rows.first { $0.key == key }?.value
    }
}

struct FootprintEntry: Identifiable {
    let id: Int
    let reference: String
    let value: String
    let back: Bool
}

struct NetEntry: Identifiable {
    let id: Int
    let name: String
}

final class MetalContext: @unchecked Sendable {
    static let shared = MetalContext()

    let device: MTLDevice?

    private init() {
        device = MTLCreateSystemDefaultDevice()
    }
}

final class LoadedBoard: @unchecked Sendable {
    let name: String
    let fileSize: Int
    let stats: kp_stats
    let generator: String
    let generatorVersion: String
    let title: String
    let revision: String
    let company: String
    let date: String
    let slots: [LayerSlot]
    let groups: [DrawGroup]
    let bounds: BoardBounds
    /// false for an empty board (bounds are then the A4 page).
    let hasContent: Bool
    let warnings: [String]
    let footprints: [FootprintEntry]
    let nets: [NetEntry]
    let vertexBuffer: MTLBuffer?
    let indexBuffer: MTLBuffer?
    /// Airwires (ratsnest) as start/end points in millimetres.
    let airwires: [SIMD4<Float>]
    /// The project the core takes the sizes of a drawn pair from (buildRoute)
    private var routeRules: Data?
    private var routeCustom: Data?
    private var routeRulesSet = false
    /// Boards rebuilt from the same document share this (0 = not editable).
    let lineage: Int
    /// Built from Gerber / drill files: for viewing only.
    let isFabrication: Bool
    let kind: BoardKind
    /// Canvas colour (dark for boards, KiCad's paper colour for schematics).
    let background: SIMD4<Float>
    /// Drawn on a light sheet, as schematics and symbols are.
    var hasLightBackground: Bool { background.x + background.y + background.z > 1.5 }
    /// Schematics: the open sheet and the whole hierarchy.
    let sheetIndex: Int
    let sheets: [SheetEntry]
    let missingSheetFiles: [String]

    var isSchematic: Bool { kind == .schematic }
    /// Read from another program's files (Autodesk Eagle): for viewing only.
    var isImported: Bool { generator == "eagle" }
    var currentSheet: SheetEntry? { sheetIndex < sheets.count ? sheets[sheetIndex] : nil }

    private let handle: OpaquePointer

    private init(name: String, fileSize: Int, handle: OpaquePointer, device: MTLDevice, lineage: Int) throws {
        self.name = name
        self.fileSize = fileSize
        self.handle = handle
        self.lineage = lineage
        isFabrication = kp_board_is_fab(handle) != 0

        switch kp_board_kind(handle) {
        case Int32(KP_KIND_SCHEMATIC): kind = .schematic
        case Int32(KP_KIND_GERBER): kind = .gerber
        default: kind = .pcb
        }

        var rgba = [Float](repeating: 0, count: 4)
        kp_board_background(handle, &rgba)
        background = SIMD4<Float>(rgba[0], rgba[1], rgba[2], 1)

        var sheetList: [SheetEntry] = []
        var missing: [String] = []

        if kind == .schematic {
            for i in 0..<Int(kp_sch_sheet_count(handle)) {
                var info = kp_sheet_info()
                kp_sch_sheet_info(handle, Int32(i), &info)
                sheetList.append(SheetEntry(id: i,
                                            parent: Int(info.parent),
                                            sheetItem: Int(info.sheet_item),
                                            depth: Int(info.depth),
                                            name: kp_sch_sheet_name(handle, Int32(i)).map { String(cString: $0) } ?? "",
                                            page: kp_sch_sheet_page(handle, Int32(i)).map { String(cString: $0) } ?? "",
                                            file: kp_sch_sheet_file(handle, Int32(i)).map { String(cString: $0) } ?? ""))
            }

            for i in 0..<Int(kp_sch_missing_count(handle)) {
                missing.append(kp_sch_missing_file(handle, Int32(i)).map { String(cString: $0) } ?? "")
            }
        }

        sheets = sheetList
        missingSheetFiles = missing
        sheetIndex = kind == .schematic ? Int(kp_sch_current_sheet(handle)) : 0

        var s = kp_stats()
        kp_board_stats(handle, &s)
        stats = s

        func str(_ key: Int) -> String {
            guard let p = kp_board_string(handle, Int32(key)) else { return "" }
            return String(cString: p)
        }

        generator = str(Int(KP_STR_GENERATOR))
        generatorVersion = str(Int(KP_STR_GENERATOR_VERSION))
        title = str(Int(KP_STR_TITLE))
        revision = str(Int(KP_STR_REVISION))
        company = str(Int(KP_STR_COMPANY))
        date = str(Int(KP_STR_DATE))

        var slotList: [LayerSlot] = []
        let slotCount = Int(kp_board_slot_count(handle))

        for i in 0..<slotCount {
            var info = kp_slot_info()
            kp_board_slot_info(handle, Int32(i), &info)
            let slotName = kp_board_slot_name(handle, Int32(i)).map { String(cString: $0) } ?? ""
            let display = kp_board_slot_display(handle, Int32(i)).map { String(cString: $0) } ?? ""
            slotList.append(LayerSlot(id: i,
                                      name: slotName,
                                      display: display,
                                      kind: LayerKind(rawValue: Int(info.kind)) ?? .user,
                                      side: Int(info.side),
                                      sortFront: Int(info.sort_front),
                                      sortBack: Int(info.sort_back),
                                      color: SIMD4<Float>(info.r, info.g, info.b, info.a),
                                      defaultVisible: info.default_visible != 0,
                                      indexCount: info.index_count,
                                      parentSlot: Int(info.parent_slot),
                                      viewSide: Int(info.view_side),
                                      boardLayer: Int(kp_board_slot_layer(handle, Int32(i)))))
        }

        slots = slotList

        var groupList: [DrawGroup] = []
        let groupCount = Int(kp_board_group_count(handle))
        groupList.reserveCapacity(groupCount)

        for i in 0..<groupCount {
            var g = kp_group()
            kp_board_group(handle, Int32(i), &g)
            groupList.append(DrawGroup(slot: Int(g.slot),
                                       kind: Int(g.kind),
                                       color: SIMD4<Float>(g.r, g.g, g.b, g.a),
                                       indexStart: g.index_start,
                                       indexCount: g.index_count,
                                       minZoom: g.min_zoom))
        }

        groups = groupList

        var x0 = 0.0, y0 = 0.0, x1 = 100.0, y1 = 100.0
        kp_board_bounds(handle, &x0, &y0, &x1, &y1)
        hasContent = x0 <= x1 && y0 <= y1
        bounds = hasContent ? BoardBounds(minX: x0, minY: y0, maxX: x1, maxY: y1)
                            : BoardBounds(minX: 0, minY: 0, maxX: 297, maxY: 210)

        var warn: [String] = []

        for i in 0..<Int(s.warning_count) {
            if let p = kp_board_warning(handle, Int32(i)) {
                warn.append(String(cString: p))
            }
        }

        warnings = warn

        var fpList: [FootprintEntry] = []
        let fpCount = Int(kp_board_footprint_count(handle))
        fpList.reserveCapacity(fpCount)

        for i in 0..<fpCount {
            let ref = kp_board_footprint_ref(handle, Int32(i)).map { String(cString: $0) } ?? ""
            let value = kp_board_footprint_value(handle, Int32(i)).map { String(cString: $0) } ?? ""
            fpList.append(FootprintEntry(id: i, reference: ref, value: value,
                                         back: kp_board_footprint_back(handle, Int32(i)) != 0))
        }

        footprints = fpList

        var netList: [NetEntry] = []
        let netCount = Int(kp_board_net_count(handle))

        for i in 1..<max(netCount, 1) {
            let n = kp_board_net_name(handle, Int32(i)).map { String(cString: $0) } ?? ""

            if !n.isEmpty {
                netList.append(NetEntry(id: i, name: n))
            }
        }

        nets = netList

        var wireFloats = 0
        var wires: [SIMD4<Float>] = []

        if let wp = kp_board_airwires(handle, &wireFloats), wireFloats >= 4 {
            wires.reserveCapacity(wireFloats / 4)

            for i in stride(from: 0, to: wireFloats - 3, by: 4) {
                wires.append(SIMD4(wp[i], wp[i + 1], wp[i + 2], wp[i + 3]))
            }
        }

        airwires = wires

        // Upload the mesh to the GPU, then free the CPU copy. All throwing happens before the
        // last stored properties are set, so deinit (which frees the handle) never runs for a
        // half-built object; the caller frees the handle in that case.
        var vertexFloats = 0
        var indexCount = 0
        let vptr = kp_board_vertices(handle, &vertexFloats)
        let iptr = kp_board_indices(handle, &indexCount)
        var vb: MTLBuffer?
        var ib: MTLBuffer?

        if let vptr, let iptr, vertexFloats > 0, indexCount > 0 {
            let vBytes = vertexFloats * MemoryLayout<Float>.stride
            let iBytes = indexCount * MemoryLayout<UInt32>.stride

            if vBytes > device.maxBufferLength || iBytes > device.maxBufferLength {
                throw NetloomError.message(String(localized:
                    "The board is too large for this device's graphics memory (\(vBytes / 1_048_576) MB vertices, \(iBytes / 1_048_576) MB indices)."))
            }

            vb = device.makeBuffer(bytes: vptr, length: vBytes, options: .storageModeShared)
            ib = device.makeBuffer(bytes: iptr, length: iBytes, options: .storageModeShared)

            if vb == nil || ib == nil {
                throw NetloomError.message(String(localized: "Could not allocate graphics memory (the board may be too large)."))
            }
        }

        vertexBuffer = vb
        indexBuffer = ib
        kp_board_release_mesh(handle)
    }

    /// The runs of the index buffer that show what of a draw group is on the screen: pairs of first index
    /// and number of indices in `scratch`. Returns how many there are.
    func visibleRuns(group: Int, in shown: BoardBounds, zoom: Double, scratch: inout [UInt32]) -> Int {
        while true {
            let room = scratch.count / 2
            let runs = Int(kp_board_group_runs(handle, Int32(group), shown.minX, shown.minY, shown.maxX, shown.maxY,
                                               zoom, &scratch, Int32(room)))

            if runs <= room {
                return runs
            }

            scratch = [UInt32](repeating: 0, count: 2 * runs)
        }
    }

    deinit {
        kp_board_free(handle)
    }

    static func load(data: Data, name: String) throws -> LoadedBoard {
        guard let device = MetalContext.shared.device else {
            throw NetloomError.message(String(localized: "This device does not support Metal graphics."))
        }

        let errorSize = 1024
        var errorBuffer = [CChar](repeating: 0, count: errorSize)

        let handle: OpaquePointer? = data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> OpaquePointer? in
            guard let base = raw.baseAddress, raw.count > 0 else { return nil }
            return errorBuffer.withUnsafeMutableBufferPointer { errPtr -> OpaquePointer? in
                kp_board_load(base.assumingMemoryBound(to: CChar.self), raw.count,
                              errPtr.baseAddress, errorSize)
            }
        }

        guard let handle else {
            let message = errorBuffer.withUnsafeBufferPointer { ptr -> String in
                guard let base = ptr.baseAddress else { return "" }
                return String(cString: base)
            }
            throw NetloomError.message(message.isEmpty ? String(localized: "The file could not be opened.") : message)
        }

        do {
            return try LoadedBoard(name: name, fileSize: data.count, handle: handle, device: device, lineage: 0)
        } catch {
            // init threw before taking ownership through deinit
            kp_board_free(handle)
            throw error
        }
    }

    /// A board holding one library footprint (.kicad_mod text) at (0, 0), for the library preview.
    static func loadFootprintPreview(_ text: Data, name: String) throws -> LoadedBoard {
        guard let device = MetalContext.shared.device else {
            throw NetloomError.message(String(localized: "This device does not support Metal graphics."))
        }

        let errorSize = 1024
        var errorBuffer = [CChar](repeating: 0, count: errorSize)

        let handle: OpaquePointer? = text.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> OpaquePointer? in
            guard let base = raw.baseAddress, raw.count > 0 else { return nil }
            return errorBuffer.withUnsafeMutableBufferPointer { errPtr -> OpaquePointer? in
                kp_footprint_preview(base.assumingMemoryBound(to: CChar.self), raw.count, errPtr.baseAddress, errorSize)
            }
        }

        guard let handle else {
            let message = errorBuffer.withUnsafeBufferPointer { ptr -> String in
                guard let base = ptr.baseAddress else { return "" }
                return String(cString: base)
            }
            throw NetloomError.message(message.isEmpty ? String(localized: "The file could not be opened.") : message)
        }

        do {
            return try LoadedBoard(name: name, fileSize: text.count, handle: handle, device: device, lineage: 0)
        } catch {
            kp_board_free(handle)
            throw error
        }
    }

    /// A schematic view holding the first symbol of a symbol library (.kicad_sym text), for previews.
    static func loadSymbolPreview(_ text: Data, name: String) throws -> LoadedBoard {
        guard let device = MetalContext.shared.device else {
            throw NetloomError.message(String(localized: "This device does not support Metal graphics."))
        }

        let errorSize = 1024
        var errorBuffer = [CChar](repeating: 0, count: errorSize)

        let handle: OpaquePointer? = text.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> OpaquePointer? in
            guard let base = raw.baseAddress, raw.count > 0 else { return nil }
            return errorBuffer.withUnsafeMutableBufferPointer { errPtr -> OpaquePointer? in
                kp_symbol_preview(base.assumingMemoryBound(to: CChar.self), raw.count, errPtr.baseAddress, errorSize)
            }
        }

        guard let handle else {
            let message = errorBuffer.withUnsafeBufferPointer { ptr -> String in
                guard let base = ptr.baseAddress else { return "" }
                return String(cString: base)
            }
            throw NetloomError.message(message.isEmpty ? String(localized: "The file could not be opened.") : message)
        }

        do {
            return try LoadedBoard(name: name, fileSize: text.count, handle: handle, device: device, lineage: 0)
        } catch {
            kp_board_free(handle)
            throw error
        }
    }

    /// The part open in the footprint and symbol editor (kp_part), with grid dots every grid mm.
    static func load(part: OpaquePointer, grid: Double) throws -> LoadedBoard {
        guard let device = MetalContext.shared.device else {
            throw NetloomError.message(String(localized: "This device does not support Metal graphics."))
        }

        var error = [CChar](repeating: 0, count: 1024)
        let handle = error.withUnsafeMutableBufferPointer { kp_part_board(part, grid, $0.baseAddress, $0.count) }

        guard let handle else {
            let message = error.withUnsafeBufferPointer { $0.baseAddress.map { String(cString: $0) } ?? "" }
            throw NetloomError.message(message.isEmpty ? String(localized: "The file could not be opened.") : message)
        }

        do {
            // always the same lineage: the camera stays when the part changes
            return try LoadedBoard(name: "", fileSize: 0, handle: handle, device: device, lineage: 1)
        } catch {
            kp_board_free(handle)
            throw error
        }
    }

    /// Is this a KiCad schematic (.kicad_sch)?
    static func looksLikeSchematic(_ data: Data) -> Bool {
        data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> Bool in
            guard let base = raw.baseAddress, raw.count > 0 else { return false }
            return kp_data_is_schematic(base.assumingMemoryBound(to: CChar.self), raw.count) != 0
        }
    }

    /// KP_EAGLE_* kind of an Autodesk Eagle file (KP_EAGLE_NONE for anything else).
    static func eagleKind(_ data: Data) -> Int32 {
        data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> Int32 in
            guard let base = raw.baseAddress, raw.count > 0 else { return Int32(KP_EAGLE_NONE) }
            return kp_data_eagle_kind(base.assumingMemoryBound(to: CChar.self), raw.count)
        }
    }

    /// Builds the root sheet of a schematic from its files (names relative to the project
    /// folder); the root is guessed when not given (background task).
    static func loadSchematic(files: [(name: String, data: Data)], root: Int? = nil, name: String) throws -> LoadedBoard {
        guard let device = MetalContext.shared.device else {
            throw NetloomError.message(String(localized: "This device does not support Metal graphics."))
        }

        guard let input = kp_fab_input_new() else {
            throw NetloomError.message(String(localized: "Out of memory."))
        }

        defer { kp_fab_input_free(input) }

        var total = 0

        for file in files {
            total += file.data.count
            file.data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) in
                guard let base = raw.baseAddress, raw.count > 0 else { return }
                kp_fab_input_add(input, file.name, base.assumingMemoryBound(to: CChar.self), raw.count)
            }
        }

        let rootIndex = root ?? Int(kp_sch_guess_root(input))

        guard rootIndex >= 0 else {
            throw NetloomError.message(String(localized: "No schematic file was found."))
        }

        let errorSize = 1024
        var errorBuffer = [CChar](repeating: 0, count: errorSize)
        let handle = errorBuffer.withUnsafeMutableBufferPointer { errPtr -> OpaquePointer? in
            kp_board_load_sch(input, Int32(rootIndex), 0, errPtr.baseAddress, errorSize)
        }

        guard let handle else {
            let message = errorBuffer.withUnsafeBufferPointer { ptr -> String in
                guard let base = ptr.baseAddress else { return "" }
                return String(cString: base)
            }
            throw NetloomError.message(message.isEmpty ? String(localized: "The file could not be opened.") : message)
        }

        do {
            return try LoadedBoard(name: name, fileSize: total, handle: handle, device: device, lineage: 0)
        } catch {
            kp_board_free(handle)
            throw error
        }
    }

    /// One sheet of an editable schematic, built from the document's current state (background task).
    static func load(schematic document: SchematicDocument, sheet: Int, name: String) throws -> LoadedBoard {
        guard let device = MetalContext.shared.device else {
            throw NetloomError.message(String(localized: "This device does not support Metal graphics."))
        }

        let errorSize = 1024
        var errorBuffer = [CChar](repeating: 0, count: errorSize)
        let handle = errorBuffer.withUnsafeMutableBufferPointer { errPtr -> OpaquePointer? in
            kp_sch_doc_board(document.handle, Int32(sheet), errPtr.baseAddress, errorSize)
        }

        guard let handle else {
            let message = errorBuffer.withUnsafeBufferPointer { ptr -> String in
                guard let base = ptr.baseAddress else { return "" }
                return String(cString: base)
            }
            throw NetloomError.message(message.isEmpty ? String(localized: "The sheet could not be opened.") : message)
        }

        do {
            return try LoadedBoard(name: name, fileSize: 0, handle: handle, device: device, lineage: document.lineage)
        } catch {
            kp_board_free(handle)
            throw error
        }
    }

    /// Another sheet of the same schematic (no parsing; background task).
    func openSheet(_ index: Int) throws -> LoadedBoard {
        guard let device = MetalContext.shared.device else {
            throw NetloomError.message(String(localized: "This device does not support Metal graphics."))
        }

        let errorSize = 512
        var errorBuffer = [CChar](repeating: 0, count: errorSize)
        let newHandle = errorBuffer.withUnsafeMutableBufferPointer { errPtr -> OpaquePointer? in
            kp_board_sch_open_sheet(handle, Int32(index), errPtr.baseAddress, errorSize)
        }

        guard let newHandle else {
            let message = errorBuffer.withUnsafeBufferPointer { ptr -> String in
                guard let base = ptr.baseAddress else { return "" }
                return String(cString: base)
            }
            throw NetloomError.message(message.isEmpty ? String(localized: "The sheet could not be opened.") : message)
        }

        do {
            return try LoadedBoard(name: name, fileSize: fileSize, handle: newHandle, device: device, lineage: 0)
        } catch {
            kp_board_free(newHandle)
            throw error
        }
    }

    /// Is this a Gerber, Excellon drill or zip file rather than a KiCad board?
    static func looksLikeFabrication(_ data: Data) -> Bool {
        data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> Bool in
            guard let base = raw.baseAddress, raw.count > 0 else { return false }
            return kp_data_is_fab(base.assumingMemoryBound(to: CChar.self), raw.count) != 0
        }
    }

    /// Builds a view-only board from Gerber, drill and zip files (background task).
    static func loadFabrication(files: [(name: String, data: Data)], name: String) throws -> LoadedBoard {
        guard let device = MetalContext.shared.device else {
            throw NetloomError.message(String(localized: "This device does not support Metal graphics."))
        }

        guard let input = kp_fab_input_new() else {
            throw NetloomError.message(String(localized: "Out of memory."))
        }

        defer { kp_fab_input_free(input) }

        var total = 0

        for file in files {
            total += file.data.count
            file.data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) in
                guard let base = raw.baseAddress, raw.count > 0 else { return }
                kp_fab_input_add(input, file.name, base.assumingMemoryBound(to: CChar.self), raw.count)
            }
        }

        let errorSize = 1024
        var errorBuffer = [CChar](repeating: 0, count: errorSize)
        let handle = errorBuffer.withUnsafeMutableBufferPointer { errPtr -> OpaquePointer? in
            kp_board_load_fab(input, errPtr.baseAddress, errorSize)
        }

        guard let handle else {
            let message = errorBuffer.withUnsafeBufferPointer { ptr -> String in
                guard let base = ptr.baseAddress else { return "" }
                return String(cString: base)
            }
            throw NetloomError.message(message.isEmpty ? String(localized: "The files could not be opened.") : message)
        }

        do {
            return try LoadedBoard(name: name, fileSize: total, handle: handle, device: device, lineage: 0)
        } catch {
            kp_board_free(handle)
            throw error
        }
    }

    /// Builds a board from the current state of an editable document (background task).
    static func load(document: BoardDocument, name: String, fileSize: Int) throws -> LoadedBoard {
        guard let device = MetalContext.shared.device else {
            throw NetloomError.message(String(localized: "This device does not support Metal graphics."))
        }

        let errorSize = 1024
        var errorBuffer = [CChar](repeating: 0, count: errorSize)
        let handle = errorBuffer.withUnsafeMutableBufferPointer { errPtr -> OpaquePointer? in
            kp_board_load_doc(document.handle, errPtr.baseAddress, errorSize)
        }

        guard let handle else {
            let message = errorBuffer.withUnsafeBufferPointer { ptr -> String in
                guard let base = ptr.baseAddress else { return "" }
                return String(cString: base)
            }
            throw NetloomError.message(message.isEmpty ? String(localized: "The board could not be built.") : message)
        }

        do {
            return try LoadedBoard(name: name, fileSize: fileSize, handle: handle, device: device,
                                   lineage: document.lineage)
        } catch {
            kp_board_free(handle)
            throw error
        }
    }

    // MARK: - Queries (main thread)

    /// The sheet a sheet box of the open sheet leads to.
    func childSheet(forSheetItem item: Int) -> Int? {
        let child = Int(kp_sch_sheet_for_item(handle, Int32(item)))
        return child >= 0 ? child : nil
    }

    /// Sheets on which a net appears.
    func netSheets(_ net: Int32) -> [Int] {
        let count = Int(kp_sch_net_sheets(handle, net, nil, 0))

        guard count > 0 else { return [] }

        var out = [Int32](repeating: 0, count: count)
        _ = out.withUnsafeMutableBufferPointer { o in
            kp_sch_net_sheets(handle, net, o.baseAddress, Int32(count))
        }
        return out.map { Int($0) }
    }

    /// Every symbol of the hierarchy (power symbols left out).
    private(set) lazy var schematicSymbols: [SchematicSymbolEntry] = {
        var list: [SchematicSymbolEntry] = []

        for i in 0..<Int(kp_sch_symbol_count(handle)) {
            var sheet: Int32 = 0
            var index: Int32 = 0
            var ref: UnsafePointer<CChar>?
            var value: UnsafePointer<CChar>?

            guard kp_sch_symbol_entry(handle, Int32(i), &sheet, &index, &ref, &value) != 0 else { continue }

            let reference = ref.map { String(cString: $0) } ?? ""

            if reference.hasPrefix("#") {
                continue
            }

            list.append(SchematicSymbolEntry(id: i, sheet: Int(sheet), index: Int(index), reference: reference,
                                             value: value.map { String(cString: $0) } ?? ""))
        }

        return list
    }()

    func pick(at point: SIMD2<Double>, tolerance: Double, visible: [UInt8], hiddenKinds: UInt32,
              flipped: Bool) -> [PickedItem] {
        var out = [kp_item](repeating: kp_item(), count: 16)
        let capacity = Int32(out.count)

        let n = visible.withUnsafeBufferPointer { vis -> Int32 in
            out.withUnsafeMutableBufferPointer { o -> Int32 in
                kp_board_pick(handle, point.x, point.y, tolerance, vis.baseAddress, Int32(vis.count),
                              hiddenKinds, flipped ? 1 : 0, o.baseAddress, capacity)
            }
        }

        return out.prefix(Int(max(n, 0))).map { PickedItem($0) }
    }

    /// Items in a rectangle; inside: only those entirely inside (KiCad's left-to-right drag).
    func pickRect(from a: SIMD2<Double>, to b: SIMD2<Double>, inside: Bool, visible: [UInt8], hiddenKinds: UInt32,
                  flipped: Bool) -> [PickedItem] {
        var out = [kp_item](repeating: kp_item(), count: 4096)
        let capacity = Int32(out.count)

        let n = visible.withUnsafeBufferPointer { vis -> Int32 in
            out.withUnsafeMutableBufferPointer { o -> Int32 in
                kp_board_pick_rect(handle, a.x, a.y, b.x, b.y, inside ? 1 : 0, vis.baseAddress, Int32(vis.count),
                                   hiddenKinds, flipped ? 1 : 0, o.baseAddress, capacity)
            }
        }

        return out.prefix(Int(min(max(n, 0), capacity))).map { PickedItem($0) }
    }

    /// Where KiCad rotates and flips these items.
    func selectionCentre(_ items: [PickedItem]) -> SIMD2<Double>? {
        let c = items.map { $0.cItem }
        var x = 0.0
        var y = 0.0
        let ok = c.withUnsafeBufferPointer { kp_board_selection_centre(handle, $0.baseAddress, Int32(c.count), &x, &y) }
        return ok != 0 ? SIMD2(x, y) : nil
    }

    /// Board items made from document items at or after first (the pasted ones).
    func items(since first: Int) -> [PickedItem] {
        var out = [kp_item](repeating: kp_item(), count: 4096)
        let capacity = Int32(out.count)
        let n = out.withUnsafeMutableBufferPointer { kp_board_items_since(handle, Int32(first), $0.baseAddress, capacity) }
        return out.prefix(Int(min(max(n, 0), capacity))).map { PickedItem($0) }
    }

    /// The footprint of a symbol (sheet, index) of the schematic, on this board.
    func crossFootprint(schematic: LoadedBoard, sheet: Int, symbol: Int) -> Int? {
        let fp = kp_cross_footprint(handle, schematic.handle, Int32(sheet), Int32(symbol))
        return fp >= 0 ? Int(fp) : nil
    }

    /// The symbols (sheet, index) of a footprint of this board in the schematic.
    func crossSymbols(schematic: LoadedBoard, footprint: Int) -> [(sheet: Int, symbol: Int)] {
        var sheets = [Int32](repeating: 0, count: 64)
        var symbols = [Int32](repeating: 0, count: 64)
        let n = sheets.withUnsafeMutableBufferPointer { sh in
            symbols.withUnsafeMutableBufferPointer { sy in
                kp_cross_symbols(handle, schematic.handle, Int32(footprint), sh.baseAddress, sy.baseAddress, 64)
            }
        }
        return (0..<Int(min(max(n, 0), 64))).map { (Int(sheets[$0]), Int(symbols[$0])) }
    }

    /// What clipboard text holds: KP_CLIP_NONE, _BOARD, _FOOTPRINT or _SCHEMATIC.
    static func clipboardKind(_ text: String) -> Int32 {
        var utf8 = Array(text.utf8)
        return utf8.withUnsafeMutableBytes { raw in
            kp_clipboard_kind(raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count)
        }
    }

    func snap(_ point: SIMD2<Double>, tolerance: Double, visible: [UInt8]) -> SIMD2<Double>? {
        var x = 0.0
        var y = 0.0

        let found = visible.withUnsafeBufferPointer { vis -> Int32 in
            kp_board_snap(handle, point.x, point.y, tolerance, vis.baseAddress, Int32(vis.count), &x, &y)
        }

        return found != 0 ? SIMD2(x, y) : nil
    }

    func describe(_ item: PickedItem) -> ItemDescription {
        if item.itemType == .nothing {
            return describeNet(item.net)
        }

        var c = item.cItem
        guard let p = kp_board_item_info(handle, &c) else { return .empty }
        return ItemDescription(parsing: String(cString: p))
    }

    func describeNet(_ net: Int32) -> ItemDescription {
        guard net > 0, let p = kp_board_net_info(handle, net) else { return .empty }
        return ItemDescription(parsing: String(cString: p))
    }

    func bounds(of item: PickedItem, wholeNet: Bool) -> BoardBounds? {
        var c = item.cItem
        var x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0

        guard kp_board_item_bounds(handle, &c, wholeNet ? 1 : 0, &x0, &y0, &x1, &y1) != 0 else {
            return nil
        }

        return BoardBounds(minX: x0, minY: y0, maxX: x1, maxY: y1)
    }

    func ranges(of item: PickedItem, wholeNet: Bool) -> [kp_range] {
        var c = item.cItem
        let total = Int(kp_board_item_ranges(handle, &c, wholeNet ? 1 : 0, nil, 0))

        guard total > 0 else { return [] }

        var out = [kp_range](repeating: kp_range(), count: total)
        out.withUnsafeMutableBufferPointer { o in
            _ = kp_board_item_ranges(handle, &c, wholeNet ? 1 : 0, o.baseAddress, Int32(total))
        }
        return out
    }

    /// Anchor position (mm) and orientation (degrees) of a footprint.
    func footprintPose(_ index: Int) -> (position: SIMD2<Double>, angle: Double)? {
        var x = 0.0, y = 0.0, a = 0.0

        guard kp_board_footprint_pose(handle, Int32(index), &x, &y, &a) != 0 else { return nil }

        return (SIMD2(x, y), a)
    }

    func footprintPadCount(_ index: Int) -> Int {
        Int(kp_board_footprint_pad_count(handle, Int32(index)))
    }

    func netPadCount(_ net: Int) -> Int {
        Int(kp_board_net_pad_count(handle, Int32(net)))
    }

    func trackWidth(_ item: PickedItem) -> Double {
        var c = item.cItem
        return kp_board_track_width(handle, &c)
    }

    func viaGeometry(_ index: Int) -> (size: Double, drill: Double)? {
        var size = 0.0, drill = 0.0

        guard kp_board_via_geometry(handle, Int32(index), &size, &drill) != 0 else { return nil }

        return (size, drill)
    }

    // MARK: - Edits (main thread; the document must not be in use elsewhere)

    func isCurrent(for document: BoardDocument) -> Bool {
        kp_doc_board_current(document.handle, handle) != 0
    }

    /// Runs one core edit; throws its message on failure.
    private func edit(_ document: BoardDocument,
                      _ body: (OpaquePointer, OpaquePointer, UnsafeMutablePointer<CChar>?, Int) -> Int32) throws {
        let errorSize = 512
        var errorBuffer = [CChar](repeating: 0, count: errorSize)
        let ok = errorBuffer.withUnsafeMutableBufferPointer { errPtr -> Int32 in
            body(document.handle, handle, errPtr.baseAddress, errorSize)
        }

        if ok == 0 {
            let message = errorBuffer.withUnsafeBufferPointer { ptr -> String in
                guard let base = ptr.baseAddress else { return "" }
                return String(cString: base)
            }
            throw NetloomError.message(message.isEmpty ? String(localized: "The edit could not be made.") : message)
        }
    }

    func moveFootprint(_ index: Int, by delta: SIMD2<Double>, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            kp_edit_move_footprint(doc, board, Int32(index), delta.x, delta.y, err, size)
        }
    }

    func rotateFootprint(_ index: Int, degrees: Double, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            kp_edit_rotate_footprint(doc, board, Int32(index), degrees, err, size)
        }
    }

    func delete(_ item: PickedItem, in document: BoardDocument) throws {
        var c = item.cItem
        try edit(document) { doc, board, err, size in
            kp_edit_delete(doc, board, &c, err, size)
        }
    }

    func setReferenceAndValue(_ index: Int, reference: String?, value: String?, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            switch (reference, value) {
            case let (r?, v?):
                return r.withCString { rp in v.withCString { vp in
                    kp_edit_set_ref_value(doc, board, Int32(index), rp, vp, err, size)
                } }
            case let (r?, nil):
                return r.withCString { rp in kp_edit_set_ref_value(doc, board, Int32(index), rp, nil, err, size) }
            case let (nil, v?):
                return v.withCString { vp in kp_edit_set_ref_value(doc, board, Int32(index), nil, vp, err, size) }
            case (nil, nil):
                return 0
            }
        }
    }

    // MARK: Length tuning (TuneViews.swift)

    /// A tuner for the line of a track; throws the reason when it cannot be tuned.
    func makeTuner(for item: PickedItem, mode: TuneMode, project: Data?, designRules: Data?) throws -> TuneHandle {
        let projectBytes = project ?? Data()
        let ruleBytes = designRules ?? Data()
        let errorSize = 512
        var error = [CChar](repeating: 0, count: errorSize)
        let pointer: OpaquePointer? = projectBytes.withUnsafeBytes { pro -> OpaquePointer? in
            ruleBytes.withUnsafeBytes { dru -> OpaquePointer? in
                kp_tuner_create(handle, item.type, item.index, mode.rawValue,
                                pro.count > 0 ? pro.baseAddress?.assumingMemoryBound(to: CChar.self) : nil, pro.count,
                                dru.count > 0 ? dru.baseAddress?.assumingMemoryBound(to: CChar.self) : nil, dru.count,
                                &error, errorSize)
            }
        }

        guard let pointer else { throw NetloomError.message(String(cString: error)) }

        return TuneHandle(pointer, board: self)
    }

    static func tuneDefaults(_ tuner: TuneHandle) -> TuneOptions {
        var o = kp_tune_options()
        kp_tuner_defaults(tuner.pointer, &o)
        return TuneOptions(target: o.target, minAmplitude: o.min_amplitude, maxAmplitude: o.max_amplitude,
                           spacing: o.spacing, cornerPercent: Int(o.corner_percent), side: Int(o.side))
    }

    /// Plans meanders, or the plain line without them (options nil). The plan stays in the tuner.
    static func tunePlan(_ tuner: TuneHandle, _ options: TuneOptions?) -> TunePlan {
        var info = kp_tune_info()

        if let options {
            var o = kp_tune_options(target: options.target, min_amplitude: options.minAmplitude,
                                    max_amplitude: options.maxAmplitude, spacing: options.spacing,
                                    corner_percent: Int32(options.cornerPercent), side: Int32(options.side))
            kp_tuner_plan(tuner.pointer, &o, &info)
        } else {
            kp_tuner_straighten(tuner.pointer, &info)
        }

        func points(_ xy: [Float]) -> [SIMD2<Double>] {
            stride(from: 0, to: xy.count - 1, by: 2).map { SIMD2(Double(xy[$0]), Double(xy[$0 + 1])) }
        }

        var plan = TunePlan(ok: info.ok != 0, reached: info.reached != 0, hasPattern: info.has_pattern != 0,
                            mode: TuneMode(rawValue: info.mode) ?? .single, net: Int(info.net),
                            lengthNow: info.length_now, lengthStraight: info.length_straight,
                            lengthNew: info.length_new, partner: Int(info.partner), partnerNow: info.partner_now,
                            partnerNew: info.partner_new, message: String(cString: kp_tuner_message(tuner.pointer)))

        if plan.ok {
            var overlay = TuneOverlay(width: kp_tuner_width(tuner.pointer))

            for second in Int32(0)...1 {
                var pathCount = 0, lineCount = 0
                let path = kp_tuner_path(tuner.pointer, second, &pathCount)
                let line = kp_tuner_line(tuner.pointer, second, &lineCount)
                overlay.paths.append(points(floats(path, pathCount)))
                overlay.lines.append(points(floats(line, lineCount)))
            }

            plan.overlay = overlay
        }

        return plan
    }

    func applyTune(_ tuner: TuneHandle, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            kp_edit_apply_tune(doc, board, tuner.pointer, err, size)
        }
    }

    /// Length of a net as KiCad's length rules count it (tracks, vias, pad to die), mm.
    func netLength(_ net: Int) -> Double { kp_board_net_length(handle, Int32(net), nil) }

    func setTrackWidth(_ item: PickedItem, width: Double, in document: BoardDocument) throws {
        var c = item.cItem
        try edit(document) { doc, board, err, size in
            kp_edit_set_track_width(doc, board, &c, width, err, size)
        }
    }

    func setVia(_ index: Int, size viaSize: Double, drill: Double, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            kp_edit_set_via(doc, board, Int32(index), viaSize, drill, err, size)
        }
    }

    /// Board outline on Edge.Cuts: two corners = rectangle, three or more points = polygon.
    /// Nothing is on the board, or on any sheet of the schematic, yet.
    var isBlank: Bool { kp_board_is_blank(handle) != 0 }

    /// Copper layers and a rectangular outline for a board that is still blank; one undo step.
    func start(copperLayers: Int, width: Double, height: Double, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            kp_edit_start_board(doc, board, Int32(copperLayers), width, height, err, size)
        }
    }

    func addOutline(_ points: [SIMD2<Double>], in document: BoardDocument) throws {
        let xy = points.flatMap { [$0.x, $0.y] }

        try edit(document) { doc, board, err, size in
            xy.withUnsafeBufferPointer { p in
                kp_edit_add_outline(doc, board, p.baseAddress, Int32(points.count), err, size)
            }
        }
    }

    /// Places a library footprint on the front side; an empty reference or value keeps the library's.
    func addFootprint(_ footprint: LibraryFootprint, at position: SIMD2<Double>, angle: Double,
                      reference: String, value: String, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            footprint.text.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> Int32 in
                footprint.id.withCString { f in
                    reference.withCString { r in
                        value.withCString { v in
                            kp_edit_add_footprint(doc, board, raw.baseAddress?.assumingMemoryBound(to: CChar.self),
                                                  raw.count, f, position.x, position.y, angle, r, v, err, size)
                        }
                    }
                }
            }
        }
    }

    /// Places a library footprint on the front or, with back, the back side.
    func placeFootprint(_ footprint: LibraryFootprint, at position: SIMD2<Double>, angle: Double, back: Bool,
                        reference: String, value: String, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            footprint.text.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> Int32 in
                footprint.id.withCString { f in
                    reference.withCString { r in
                        value.withCString { v in
                            kp_edit_place_footprint(doc, board, raw.baseAddress?.assumingMemoryBound(to: CChar.self),
                                                    raw.count, f, position.x, position.y, angle, back ? 1 : 0, r, v,
                                                    err, size)
                        }
                    }
                }
            }
        }
    }

    func moveItems(_ items: [PickedItem], by delta: SIMD2<Double>, in document: BoardDocument) throws {
        let c = items.map { $0.cItem }
        try edit(document) { doc, board, err, size in
            c.withUnsafeBufferPointer { kp_edit_move_items(doc, board, $0.baseAddress, Int32(c.count), delta.x, delta.y, err, size) }
        }
    }

    func rotateItems(_ items: [PickedItem], about centre: SIMD2<Double>, degrees: Double, in document: BoardDocument) throws {
        let c = items.map { $0.cItem }
        try edit(document) { doc, board, err, size in
            c.withUnsafeBufferPointer {
                kp_edit_rotate_items(doc, board, $0.baseAddress, Int32(c.count), centre.x, centre.y, degrees, err, size)
            }
        }
    }

    /// To the other side about centre, left / right as KiCad 10 does by default.
    func flipItems(_ items: [PickedItem], about centre: SIMD2<Double>, in document: BoardDocument) throws {
        let c = items.map { $0.cItem }
        try edit(document) { doc, board, err, size in
            c.withUnsafeBufferPointer {
                kp_edit_flip_items(doc, board, $0.baseAddress, Int32(c.count), centre.x, centre.y,
                                   Int32(KP_FLIP_LEFT_RIGHT), err, size)
            }
        }
    }

    func deleteItems(_ items: [PickedItem], in document: BoardDocument) throws {
        let c = items.map { $0.cItem }
        try edit(document) { doc, board, err, size in
            c.withUnsafeBufferPointer { kp_edit_delete_items(doc, board, $0.baseAddress, Int32(c.count), err, size) }
        }
    }

    /// KiCad clipboard text of items relative to reference, or nil.
    func copy(_ items: [PickedItem], reference: SIMD2<Double>, in document: BoardDocument) -> String? {
        let c = items.map { $0.cItem }
        var length = 0
        let text = c.withUnsafeBufferPointer {
            kp_doc_copy(document.handle, handle, $0.baseAddress, Int32(c.count), reference.x, reference.y, &length)
        }
        guard let text, length > 0 else { return nil }
        return String(decoding: UnsafeRawBufferPointer(start: text, count: length), as: UTF8.self)
    }

    /// Pastes clipboard text at a point; returns the document position of the first pasted item.
    func paste(_ text: String, at point: SIMD2<Double>, in document: BoardDocument) throws -> Int {
        var first: Int32 = -1
        var utf8 = Array(text.utf8)
        try edit(document) { doc, board, err, size in
            utf8.withUnsafeMutableBytes { raw in
                kp_edit_paste(doc, board, raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count,
                              point.x, point.y, &first, err, size) > 0 ? 1 : 0
            }
        }
        return Int(first)
    }

    // MARK: - Schematic edits (main thread; items as picked on this sheet)

    private func schEdit(_ document: SchematicDocument,
                         _ body: (OpaquePointer, OpaquePointer, UnsafeMutablePointer<CChar>?, Int) -> Int32) throws {
        let errorSize = 512
        var errorBuffer = [CChar](repeating: 0, count: errorSize)
        let ok = errorBuffer.withUnsafeMutableBufferPointer { errPtr -> Int32 in
            body(document.handle, handle, errPtr.baseAddress, errorSize)
        }

        if ok == 0 {
            let message = errorBuffer.withUnsafeBufferPointer { ptr -> String in
                guard let base = ptr.baseAddress else { return "" }
                return String(cString: base)
            }
            throw NetloomError.message(message.isEmpty ? String(localized: "The edit could not be made.") : message)
        }
    }

    // MARK: Page settings

    /// KiCad's paper sizes, the size of one's own last.
    static let paperNames: [String] = {
        var names: [String] = []

        while let name = kp_paper_name(Int32(names.count)) {
            names.append(String(cString: name))
        }

        return names
    }()

    /// mm, on its long side; nil for a size of one's own.
    static func paperSize(_ name: String) -> (width: Double, height: Double)? {
        var w = 0.0, h = 0.0
        return kp_paper_size(name, &w, &h) != 0 ? (w, h) : nil
    }

    /// Paper and title block of the board or the open sheet.
    var pageSettings: PageSettings {
        func text(_ k: Int) -> String { kp_board_page_text(handle, Int32(k)).map { String(cString: $0) } ?? "" }

        var page = PageSettings()
        page.paper = text(Int(KP_PAGE_PAPER))
        kp_board_page_size(handle, &page.width, &page.height)
        page.title = text(Int(KP_PAGE_TITLE))
        page.date = text(Int(KP_PAGE_DATE))
        page.revision = text(Int(KP_PAGE_REVISION))
        page.company = text(Int(KP_PAGE_COMPANY))
        page.comments = page.comments.indices.map { text(Int(KP_PAGE_COMMENT1) + $0) }
        return page
    }

    /// The project file and drawing sheets of a board, for the border and title block of its pages.
    func setProject(_ files: [(name: String, data: Data)], name: String) {
        guard let input = kp_fab_input_new() else { return }

        defer { kp_fab_input_free(input) }

        for file in files {
            file.data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) in
                guard let base = raw.baseAddress, raw.count > 0 else { return }
                kp_fab_input_add(input, file.name, base.assumingMemoryBound(to: CChar.self), raw.count)
            }
        }

        kp_board_set_project(handle, input, name)
    }

    /// The drawing sheet file of the project ("": KiCad's own), and why it is not used.
    var drawingSheetName: String { kp_board_drawing_sheet(handle).map { String(cString: $0) } ?? "" }
    var drawingSheetNote: String { kp_board_drawing_sheet_note(handle).map { String(cString: $0) } ?? "" }

    private func withPageTexts<T>(_ page: PageSettings, _ body: (UnsafePointer<UnsafePointer<CChar>?>?) throws -> T) rethrows -> T {
        // C strings live until the edit returns, in the order of KP_PAGE_*
        let texts = ([page.paper, page.title, page.date, page.revision, page.company] + page.comments).map { strdup($0) }
        defer { texts.forEach { free($0) } }
        return try texts.map { UnsafePointer<CChar>($0) }.withUnsafeBufferPointer { try body($0.baseAddress) }
    }

    func setPage(_ page: PageSettings, in document: BoardDocument) throws {
        try withPageTexts(page) { texts in
            try edit(document) { doc, board, err, size in
                kp_edit_set_page(doc, board, texts, page.width, page.height, err, size)
            }
        }
    }

    /// everySheet: what is changed on the open sheet is changed on the others too.
    func schSetPage(_ page: PageSettings, everySheet: Bool, in document: SchematicDocument) throws {
        try withPageTexts(page) { texts in
            try schEdit(document) { doc, board, err, size in
                kp_sch_edit_set_page(doc, board, texts, page.width, page.height, everySheet ? 1 : 0, err, size)
            }
        }
    }

    /// Moves items; wires on their connection points follow.
    func schMove(_ items: [PickedItem], by delta: SIMD2<Double>, in document: SchematicDocument) throws {
        let c = items.map { $0.cItem }

        try schEdit(document) { doc, board, err, size in
            c.withUnsafeBufferPointer { p in
                kp_sch_edit_move(doc, board, p.baseAddress, Int32(c.count), delta.x, delta.y, 1, err, size)
            }
        }
    }

    /// 90 degrees counter-clockwise (KiCad's R).
    func schRotate(_ item: PickedItem, in document: SchematicDocument) throws {
        var c = item.cItem
        try schEdit(document) { doc, board, err, size in
            kp_sch_edit_rotate(doc, board, &c, err, size)
        }
    }

    /// vertical: top and bottom swap (KiCad's X), else left and right (Y).
    func schMirror(_ item: PickedItem, vertical: Bool, in document: SchematicDocument) throws {
        var c = item.cItem
        try schEdit(document) { doc, board, err, size in
            kp_sch_edit_mirror(doc, board, &c, vertical ? 1 : 0, err, size)
        }
    }

    /// Items together, 90 degrees counter-clockwise about the half-grid point nearest their centre.
    func schRotateItems(_ items: [PickedItem], in document: SchematicDocument) throws {
        let c = items.map { $0.cItem }
        try schEdit(document) { doc, board, err, size in
            c.withUnsafeBufferPointer { kp_sch_edit_rotate_items(doc, board, $0.baseAddress, Int32(c.count), err, size) }
        }
    }

    func schMirrorItems(_ items: [PickedItem], vertical: Bool, in document: SchematicDocument) throws {
        let c = items.map { $0.cItem }
        try schEdit(document) { doc, board, err, size in
            c.withUnsafeBufferPointer {
                kp_sch_edit_mirror_items(doc, board, $0.baseAddress, Int32(c.count), vertical ? 1 : 0, err, size)
            }
        }
    }

    /// KiCad clipboard text of items of the open sheet relative to reference, or nil.
    func schCopy(_ items: [PickedItem], reference: SIMD2<Double>, in document: SchematicDocument) -> String? {
        let c = items.map { $0.cItem }
        var length = 0
        let text = c.withUnsafeBufferPointer {
            kp_sch_doc_copy(document.handle, handle, $0.baseAddress, Int32(c.count), reference.x, reference.y, &length)
        }
        guard let text, length > 0 else { return nil }
        return String(decoding: UnsafeRawBufferPointer(start: text, count: length), as: UTF8.self)
    }

    /// Pastes into the open sheet; returns the document position of the first pasted item.
    func schPaste(_ text: String, at point: SIMD2<Double>, in document: SchematicDocument) throws -> Int {
        var first: Int32 = -1
        var utf8 = Array(text.utf8)
        try schEdit(document) { doc, board, err, size in
            utf8.withUnsafeMutableBytes { raw in
                kp_sch_edit_paste(doc, board, raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count,
                                  point.x, point.y, &first, err, size) > 0 ? 1 : 0
            }
        }
        return Int(first)
    }

    func schDelete(_ items: [PickedItem], in document: SchematicDocument) throws {
        let c = items.map { $0.cItem }

        try schEdit(document) { doc, board, err, size in
            c.withUnsafeBufferPointer { p in
                kp_sch_edit_delete(doc, board, p.baseAddress, Int32(c.count), err, size)
            }
        }
    }

    /// Adds an orthogonal wire polyline (splitting wires its ends land on and adding junctions).
    func schAddWire(_ points: [SIMD2<Double>], in document: SchematicDocument) throws {
        let xy = points.flatMap { [$0.x, $0.y] }

        try schEdit(document) { doc, board, err, size in
            xy.withUnsafeBufferPointer { p in
                kp_sch_edit_add_wire(doc, board, p.baseAddress, Int32(points.count), err, size)
            }
        }
    }

    /// Adds a local (0), global (1) or hierarchical (2) label; angle is 0, 90, 180 or 270.
    func schAddLabel(at position: SIMD2<Double>, text: String, kind: SchematicLabelKind, angle: Int,
                     in document: SchematicDocument) throws {
        try schEdit(document) { doc, board, err, size in
            text.withCString { t in
                kp_sch_edit_add_label(doc, board, position.x, position.y, t, Int32(kind.rawValue),
                                      Int32(angle), err, size)
            }
        }
    }

    func schAddNoConnect(at position: SIMD2<Double>, in document: SchematicDocument) throws {
        try schEdit(document) { doc, board, err, size in
            kp_sch_edit_add_no_connect(doc, board, position.x, position.y, err, size)
        }
    }

    func schAddJunction(at position: SIMD2<Double>, in document: SchematicDocument) throws {
        try schEdit(document) { doc, board, err, size in
            kp_sch_edit_add_junction(doc, board, position.x, position.y, err, size)
        }
    }

    func schAddBus(_ points: [SIMD2<Double>], in document: SchematicDocument) throws {
        let xy = points.flatMap { [$0.x, $0.y] }

        try schEdit(document) { doc, board, err, size in
            xy.withUnsafeBufferPointer { p in
                kp_sch_edit_add_bus(doc, board, p.baseAddress, Int32(points.count), err, size)
            }
        }
    }

    /// The nets a bus carries (empty: it has no name on this sheet); nil when the line is no bus.
    func schBusNets(_ line: Int32) -> [String]? {
        let count = kp_sch_bus_net_count(handle, line)

        guard count >= 0 else { return nil }

        return (0..<count).map { kp_sch_bus_net(handle, line, $0).map { String(cString: $0) } ?? "" }
    }

    /// Takes nets out of a bus near `position`; toLeft and up: the side the entries go to.
    func schUnfoldBus(_ line: Int32, at position: SIMD2<Double>, nets: [String], toLeft: Bool, up: Bool,
                      in document: SchematicDocument) throws {
        try schEdit(document) { doc, board, err, size in
            nets.joined(separator: "\n").withCString { n in
                kp_sch_edit_unfold_bus(doc, board, line, position.x, position.y, n, toLeft ? -1 : 1, up ? -1 : 1, err, size)
            }
        }
    }

    /// Adds a sub-sheet with its corner at `position`; file: one of the project's, nil for a new one.
    func schAddSheet(at position: SIMD2<Double>, size box: SIMD2<Double>, name: String, file: String?,
                     in document: SchematicDocument) throws {
        try schEdit(document) { doc, board, err, size in
            name.withCString { n in
                (file ?? "").withCString { f in
                    kp_sch_edit_add_sheet(doc, board, position.x, position.y, box.x, box.y, n, f, err, size)
                }
            }
        }
    }

    func schSetSheetName(_ sheet: Int32, name: String, in document: SchematicDocument) throws {
        try schEdit(document) { doc, board, err, size in
            name.withCString { kp_sch_edit_set_sheet_name(doc, board, sheet, $0, err, size) }
        }
    }

    /// Hierarchical labels inside a sub-sheet that have no pin on its box yet.
    func schMissingSheetPins(_ sheet: Int32) -> Int { Int(kp_sch_sheet_missing_pins(handle, sheet)) }

    /// Gives each of them a pin; returns how many.
    func schImportSheetPins(_ sheet: Int32, in document: SchematicDocument) throws -> Int {
        var added: Int32 = 0
        try schEdit(document) { doc, board, err, size in
            kp_sch_edit_import_sheet_pins(doc, board, sheet, &added, err, size)
        }
        return Int(added)
    }

    func schLabelText(_ label: Int32) -> String { kp_sch_label_text(handle, label).map { String(cString: $0) } ?? "" }

    func schSetLabelText(_ label: Int32, text: String, in document: SchematicDocument) throws {
        try schEdit(document) { doc, board, err, size in
            text.withCString { kp_sch_edit_set_label_text(doc, board, label, $0, err, size) }
        }
    }

    /// Direction of a global or hierarchical label; nil: it has none.
    func schLabelShape(_ label: Int32) -> SchematicLabelShape? {
        SchematicLabelShape(rawValue: Int(kp_sch_label_shape(handle, label)))
    }

    func schSetLabelShape(_ label: Int32, _ shape: SchematicLabelShape, in document: SchematicDocument) throws {
        try schEdit(document) { doc, board, err, size in
            kp_sch_edit_set_label_shape(doc, board, label, Int32(shape.rawValue), err, size)
        }
    }

    /// Numbers symbols across all sheets (order: 0 = by X, 1 = by Y). Returns how many references changed.
    func schAnnotate(order: Int, reset: Bool, in document: SchematicDocument) throws -> Int {
        var changed: Int32 = 0
        try schEdit(document) { doc, board, err, size in
            kp_sch_edit_annotate(doc, board, Int32(order), reset ? 1 : 0, &changed, err, size)
        }
        return Int(changed)
    }

    /// Pencil preview on a schematic sheet (no change): orthogonal wire with at most 2 bends.
    func schRoute(points: [SIMD2<Double>], grid: Double = 1.27, snapRadius: Double) -> SchematicWirePreview? {
        guard points.count >= 2 else { return nil }

        let xy = points.flatMap { [$0.x, $0.y] }
        let maxOut = 4
        var outXY = [Double](repeating: 0, count: maxOut * 2)
        var startKind: Int32 = Int32(KP_SCH_ANCHOR_NONE)
        var endKind: Int32 = Int32(KP_SCH_ANCHOR_NONE)

        let count = xy.withUnsafeBufferPointer { input -> Int32 in
            outXY.withUnsafeMutableBufferPointer { output -> Int32 in
                kp_sch_edit_route(handle, input.baseAddress, Int32(points.count), grid, snapRadius,
                                  output.baseAddress, Int32(maxOut), &startKind, &endKind)
            }
        }

        let n = min(Int(count), maxOut)

        guard n >= 2 else { return nil }

        var result: [SIMD2<Double>] = []
        result.reserveCapacity(n)

        for i in 0..<n {
            result.append(SIMD2(outXY[2 * i], outXY[2 * i + 1]))
        }

        return SchematicWirePreview(points: result,
                                    startKind: SchematicAnchorKind(rawValue: startKind) ?? .none,
                                    endKind: SchematicAnchorKind(rawValue: endKind) ?? .none)
    }

    /// Where a tap lands for a label, no-connect flag or junction; nil if not a schematic sheet.
    func schSnap(_ point: SIMD2<Double>, grid: Double = 1.27,
                 snapRadius: Double) -> (point: SIMD2<Double>, kind: SchematicAnchorKind)? {
        var x = 0.0
        var y = 0.0
        let kind = kp_sch_snap(handle, point.x, point.y, grid, snapRadius, &x, &y)

        guard kind >= 0 else { return nil }

        return (SIMD2(x, y), SchematicAnchorKind(rawValue: kind) ?? .none)
    }

    /// Places a library symbol (text from LibraryPack.symbol) of a library ("Device"); angle 0, 90, 180 or 270.
    /// Returns the reference it got.
    @discardableResult
    func schAddSymbol(_ symbol: Data, library: String, unit: Int, at position: SIMD2<Double>, angle: Int,
                      in document: SchematicDocument) throws -> String {
        var placed = [CChar](repeating: 0, count: 128)

        try schEdit(document) { doc, board, err, size in
            symbol.withUnsafeBytes { raw in
                library.withCString { lib in
                    placed.withUnsafeMutableBufferPointer { out in
                        kp_sch_edit_add_symbol(doc, board, lib, raw.baseAddress?.assumingMemoryBound(to: CChar.self),
                                               raw.count, Int32(unit), position.x, position.y, 1, Int32(angle), nil,
                                               out.baseAddress, out.count, err, size)
                    }
                }
            }
        }

        return placed.withUnsafeBufferPointer { p in p.baseAddress.map { String(cString: $0) } ?? "" }
    }

    /// A field of a symbol on this sheet as KiCad shows it ("" if the symbol has none).
    func symbolField(_ symbol: Int, name: String) -> String {
        name.withCString { n in
            kp_board_symbol_field(handle, Int32(symbol), n).map { String(cString: $0) } ?? ""
        }
    }

    func schSetField(_ symbol: Int, name: String, value: String, in document: SchematicDocument) throws {
        try schEdit(document) { doc, board, err, size in
            name.withCString { n in
                value.withCString { v in
                    kp_sch_edit_set_field(doc, board, Int32(symbol), n, v, err, size)
                }
            }
        }
    }

    // MARK: - Update PCB from Schematic (any thread; the boards are not changed)

    /// Compares this board with a schematic of the same project; nil if either is the wrong kind.
    func planUpdate(from schematic: LoadedBoard) -> PcbUpdatePlan? {
        guard let plan = kp_sch_pcb_plan(schematic.handle, handle) else { return nil }

        return PcbUpdatePlan(handle: plan, board: self, schematic: schematic)
    }

    /// Hands the plan a library footprint it asked for; its line becomes an "Add" action.
    func resolve(_ plan: PcbUpdatePlan, with footprint: LibraryFootprint) {
        footprint.text.withUnsafeBytes { (raw: UnsafeRawBufferPointer) in
            footprint.id.withCString { f in
                kp_pcb_update_set_footprint(plan.handle, handle, f, raw.baseAddress?.assumingMemoryBound(to: CChar.self),
                                            raw.count)
            }
        }
    }

    /// Applies a plan made for this board view, in one undo step.
    func apply(_ plan: PcbUpdatePlan, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            kp_edit_apply_pcb_update(doc, board, plan.handle, err, size)
        }
    }
}

/// A planned "Update PCB from Schematic" (kp_pcb_update), applied to the board view it was made for.
final class PcbUpdatePlan: @unchecked Sendable {
    fileprivate let handle: OpaquePointer
    let board: LoadedBoard
    let schematic: LoadedBoard

    fileprivate init(handle: OpaquePointer, board: LoadedBoard, schematic: LoadedBoard) {
        self.handle = handle
        self.board = board
        self.schematic = schematic
    }

    deinit {
        kp_pcb_update_free(handle)
    }

    var counts: kp_pcb_update_counts {
        var c = kp_pcb_update_counts()
        kp_pcb_update_get_counts(handle, &c)
        return c
    }

    /// Library footprints the plan still needs ("Library:Name").
    var neededFootprints: [String] {
        (0..<Int(kp_pcb_update_library_count(handle))).compactMap { i in
            kp_pcb_update_library_id(handle, Int32(i)).map { String(cString: $0) }
        }
    }

    var lines: [PcbUpdateLine] {
        (0..<Int(kp_pcb_update_count(handle))).map { i in
            var line = kp_pcb_update_line()
            kp_pcb_update_get(handle, Int32(i), &line)
            let text = kp_pcb_update_text(handle, Int32(i)).map { String(cString: $0) } ?? ""
            return PcbUpdateLine(id: i, kind: Int(line.kind), severity: Int(line.severity), text: text)
        }
    }
}

/// One line of the update report.
struct PcbUpdateLine: Identifiable, Equatable {
    let id: Int
    let kind: Int
    let severity: Int
    let text: String

    var isAction: Bool { severity == Int(KP_UPDATE_ACTION) }
    var isWarning: Bool { severity == Int(KP_UPDATE_WARNING) }
}

/// What the update sheet shows (read on the main actor).
struct PcbUpdateReport: Equatable {
    let symbols: Int
    let footprints: Int
    let changes: Int
    let missingFootprints: Int
    let footprintsAdded: Int
    let incomplete: Bool
    let lines: [PcbUpdateLine]

    init(_ plan: PcbUpdatePlan) {
        let c = plan.counts
        symbols = Int(c.symbols)
        footprints = Int(c.footprints)
        changes = Int(c.changes)
        missingFootprints = Int(c.missing_footprints)
        footprintsAdded = Int(c.footprints_added)
        incomplete = c.incomplete != 0
        lines = plan.lines
    }
}

// MARK: - Schematic wiring and labels

/// What a schematic wire end or tap attaches to (KP_SCH_ANCHOR_* in kpcore.h).
enum SchematicAnchorKind: Int32, Equatable {
    case none = 0
    case pin = 1
    case wireEnd = 2
    case wire = 3
    case label = 4
    case junction = 5
    case sheetPin = 6
    case busEntry = 7

    var title: String {
        switch self {
        case .none: return String(localized: "Grid point")
        case .pin: return String(localized: "Pin")
        case .wireEnd: return String(localized: "Wire end")
        case .wire: return String(localized: "Wire")
        case .label: return String(localized: "Label")
        case .junction: return String(localized: "Junction")
        case .sheetPin: return String(localized: "Sheet pin")
        case .busEntry: return String(localized: "Bus entry")
        }
    }
}

/// Label kinds for kp_sch_edit_add_label (KP_SCH_LABEL_* in kpcore.h).
enum SchematicLabelKind: Int, Equatable {
    case local = 0
    case global = 1
    case hierarchical = 2
}

/// Directions of global and hierarchical labels (kp_sch_label_shape).
enum SchematicLabelShape: Int, CaseIterable, Identifiable {
    case input = 0, output, bidirectional, triState, passive

    var id: Int { rawValue }

    var title: String {
        switch self {
        case .input: return String(localized: "Input")
        case .output: return String(localized: "Output")
        case .bidirectional: return String(localized: "Bidirectional")
        case .triState: return String(localized: "Tri-state")
        case .passive: return String(localized: "Passive")
        }
    }
}

/// Orthogonal wire built from a pencil stroke on a schematic sheet, ready to show and to commit.
struct SchematicWirePreview: Equatable {
    let points: [SIMD2<Double>]
    let startKind: SchematicAnchorKind
    let endKind: SchematicAnchorKind

    var canCommit: Bool { points.count >= 2 }
}

// MARK: - Pencil routing

/// Owns a core route (kp_route) and frees it.
final class RouteHandle {
    let pointer: OpaquePointer

    init(_ pointer: OpaquePointer) {
        self.pointer = pointer
    }

    deinit {
        kp_route_free(pointer)
    }
}

/// Where and how tracks are drawn with the pencil.
struct RouteSettings: Equatable {
    var slot = -1
    /// Millimetres; 0 = that of the track's net class
    var width = 0.0
    var via = RouteVia.ofNetClass
    /// Push other nets' tracks in the way aside (instead of only marking them).
    var shove: Bool = true
    /// Draw both tracks of a differential pair together, this wide and this far apart.
    var pair: Bool = false
    var pairSize = PairSize.ofNetClass
}

/// Diameter and hole of a via, mm.
struct RouteVia: Hashable {
    var size: Double
    var drill: Double

    static let ofNetClass = RouteVia(size: 0, drill: 0)
}

/// Track width and gap of a differential pair, mm.
struct PairSize: Hashable {
    var width: Double
    var gap: Double

    /// Those of the pair's net class
    static let ofNetClass = PairSize(width: 0, gap: 0)
}

/// A clean track built from a pencil stroke, ready to show and to commit.
struct RoutePreview {
    let handle: RouteHandle
    let ok: Bool
    let blocked: Bool
    let shorts: Bool
    let tooClose: Bool
    let startAnchored: Bool
    let endAnchored: Bool
    let net: Int
    let length: Double
    /// The other net of a pair drawn together (0 = one track), and the length of its new tracks
    let partner: Int
    let partnerLength: Double
    let message: String
    /// x1, y1, x2, y2 per track (mm)
    let tracks: [SIMD4<Float>]
    /// x, y, diameter per via
    let vias: [SIMD3<Float>]
    /// x, y, 1 = short / 0 = too close
    let conflicts: [SIMD3<Float>]
    /// Start and end of each of the tracks
    let anchors: [SIMD2<Float>]
    let width: Double
    /// Other nets' tracks pushed aside, at their new place: x1, y1, x2, y2 per segment
    let shoved: [SIMD4<Float>]
    let shovedWidths: [Float]
    /// How many runs of other nets' tracks are pushed aside
    let shovedLines: Int

    var canCommit: Bool { ok && !blocked && !tracks.isEmpty }
}

// MARK: - Design rule check

struct DRCEntry: Identifiable {
    let id: Int
    let code: Int
    let key: String
    let title: String
    let isError: Bool
    let position: SIMD2<Double>
    let message: String
    let itemA: PickedItem?
    let itemB: PickedItem?
}

struct DRCReport {
    let entries: [DRCEntry]
    let errors: Int
    let warnings: Int
    /// 0 = KiCad defaults, 1 = board file, 2 = project file
    let rulesSource: Int
    let note: String
    let milliseconds: Double
}

// MARK: - Electrical rules check

/// Severity of an ERC violation, matching KP_ERC_SEVERITY_* in kpcore.h.
enum ERCSeverity: Int, Equatable {
    case error = 0
    case warning = 1
    case exclusion = 2
}

/// One schematic item involved in an ERC violation (kp_erc_item_info).
struct ERCItem: Identifiable, Equatable {
    let id: Int
    let position: SIMD2<Double>
    let description: String
    let uuid: String
}

struct ERCEntry: Identifiable {
    let id: Int
    let code: Int
    let key: String
    let title: String
    let severity: ERCSeverity
    let sheet: Int
    let position: SIMD2<Double>
    let message: String
    let items: [ERCItem]

    var isError: Bool { severity == .error }
    var isWarning: Bool { severity == .warning }
    var isExcluded: Bool { severity == .exclusion }
}

struct ERCReport {
    let entries: [ERCEntry]
    let errors: Int
    let warnings: Int
    let excluded: Int
    let milliseconds: Double
}

// MARK: - Fabrication

struct FabFileEntry: Identifiable {
    let id: Int
    let name: String
    let kind: String
    let size: Int
    /// Contents of the BOM and placement files (saved on their own for an assembly order).
    let data: Data?
}

/// Board house whose file names and BOM / placement columns the outputs follow (kp_board_fab_preset).
enum FabPreset: Int, CaseIterable, Identifiable {
    case generic = 0
    case jlcpcb = 1
    case pcbway = 2

    var id: Int { rawValue }
}

struct FabPackage {
    let files: [FabFileEntry]
    let zip: Data
    /// Gerber and drill files only: what a board house's PCB upload takes (empty for generic).
    let boardZip: Data
    let warnings: [String]
    let ok: Bool
}

extension LoadedBoard {
    /// Copper layer slots, front first.
    var copperSlots: [LayerSlot] {
        slots.filter { $0.kind == .copper && $0.parentSlot < 0 && $0.boardLayer >= 0 }
    }

    /// All real board layers (copper, silk, mask, fab, edge, margin, user, etc.).
    var boardLayerSlots: [LayerSlot] {
        var seen = Set<Int>()
        return slots.filter { $0.parentSlot < 0 && $0.boardLayer >= 0 && seen.insert($0.boardLayer).inserted }
    }

    /// Board layers that can hold text (everything except Edge.Cuts and Margin).
    var textLayerSlots: [LayerSlot] {
        boardLayerSlots.filter { $0.kind != .edge && $0.kind != .margin }
    }

    private static func floats(_ pointer: UnsafePointer<Float>?, _ count: Int) -> [Float] {
        guard let pointer, count > 0 else { return [] }
        return Array(UnsafeBufferPointer(start: pointer, count: count))
    }

    /// Builds the clean track for a stroke (board millimetres), or both tracks of a pair. Clearances, and the
    /// sizes the settings leave open, are those of the project's net classes and custom rules. Main thread only.
    func buildRoute(points: [SIMD2<Double>], settings: RouteSettings, tolerance: Double, snapRadius: Double,
                    project: Data?, designRules: Data?) -> RoutePreview? {
        guard points.count >= 2 else { return nil }

        if !routeRulesSet || routeRules != project || routeCustom != designRules {
            routeRulesSet = true
            routeRules = project
            routeCustom = designRules
            (project ?? Data()).withUnsafeBytes { pro in
                (designRules ?? Data()).withUnsafeBytes { dru in
                    kp_board_set_rules(handle, pro.baseAddress?.assumingMemoryBound(to: CChar.self), pro.count,
                                       dru.baseAddress?.assumingMemoryBound(to: CChar.self), dru.count)
                }
            }
        }

        var xy: [Float] = []
        xy.reserveCapacity(points.count * 2)

        for p in points {
            xy.append(Float(p.x))
            xy.append(Float(p.y))
        }

        let pointer = xy.withUnsafeBufferPointer { buf -> OpaquePointer? in
            if settings.pair {
                return kp_route_build_pair(handle, buf.baseAddress, Int32(points.count), Int32(settings.slot),
                                           settings.pairSize.width, settings.pairSize.gap, tolerance, snapRadius,
                                           settings.via.size, settings.via.drill, -1, settings.shove ? 1 : 0)
            }

            return kp_route_build(handle, buf.baseAddress, Int32(points.count), Int32(settings.slot), settings.width,
                                  tolerance, snapRadius, settings.via.size, settings.via.drill, -1,
                                  settings.shove ? 1 : 0)
        }

        guard let pointer else { return nil }

        let owner = RouteHandle(pointer)
        var info = kp_route_info()
        kp_route_get_info(pointer, &info)

        var tc = 0, vc = 0, cc = 0, ac = 0
        let tp = kp_route_tracks(pointer, &tc)
        let vp = kp_route_vias(pointer, &vc)
        let cp = kp_route_conflicts(pointer, &cc)
        let ap = kp_route_anchors(pointer, &ac)
        let t = LoadedBoard.floats(tp, tc)
        let v = LoadedBoard.floats(vp, vc)
        let c = LoadedBoard.floats(cp, cc)
        let a = LoadedBoard.floats(ap, ac)

        var tracks: [SIMD4<Float>] = []
        var vias: [SIMD3<Float>] = []
        var conflicts: [SIMD3<Float>] = []
        var anchors: [SIMD2<Float>] = []

        for i in stride(from: 0, to: t.count - 3, by: 4) {
            tracks.append(SIMD4(t[i], t[i + 1], t[i + 2], t[i + 3]))
        }

        for i in stride(from: 0, to: v.count - 2, by: 3) {
            vias.append(SIMD3(v[i], v[i + 1], v[i + 2]))
        }

        for i in stride(from: 0, to: c.count - 2, by: 3) {
            conflicts.append(SIMD3(c[i], c[i + 1], c[i + 2]))
        }

        for i in stride(from: 0, to: a.count - 1, by: 2) {
            anchors.append(SIMD2(a[i], a[i + 1]))
        }

        var sc = 0
        let s = LoadedBoard.floats(kp_route_shoved(pointer, &sc), sc)
        var shoved: [SIMD4<Float>] = []
        var shovedWidths: [Float] = []

        for i in stride(from: 0, to: s.count - 4, by: 5) {
            shoved.append(SIMD4(s[i], s[i + 1], s[i + 2], s[i + 3]))
            shovedWidths.append(s[i + 4])
        }

        return RoutePreview(handle: owner,
                            ok: info.ok != 0,
                            blocked: info.blocked != 0,
                            shorts: info.shorts != 0,
                            tooClose: info.too_close != 0,
                            startAnchored: info.start_kind != 0,
                            endAnchored: info.end_kind != 0,
                            net: Int(info.net),
                            length: info.length,
                            partner: Int(info.partner),
                            partnerLength: info.partner_length,
                            message: String(cString: kp_route_message(pointer)),
                            tracks: tracks,
                            vias: vias,
                            conflicts: conflicts,
                            anchors: anchors,
                            width: info.width,
                            shoved: shoved,
                            shovedWidths: shovedWidths,
                            shovedLines: Int(info.shoved_lines))
    }

    func commitRoute(_ route: RoutePreview, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            kp_edit_add_route(doc, board, route.handle.pointer, err, size)
        }
    }

    /// The board in 3D (any thread; may take a while), to be freed with kp_scene3d_free; BoardScene
    /// wraps it. models: an open pack of 3D models, nil = parts are boxes; own: those from elsewhere.
    func makeScene3D(models: OpaquePointer?, own: PartModels) -> OpaquePointer? {
        let wanted = Int(kp_part_models_update(own.handle, handle, models))

        if wanted > 0 {
            own.searchProject(wanted: wanted)
        }

        return kp_scene3d_build(handle, models, own.handle)
    }

    // MARK: Voltage drop (VoltageDropViews.swift)

    func flowNets() -> [FlowNet] {
        guard let json = kp_flow_nets_json(handle) else { return [] }
        return (try? JSONDecoder().decode([FlowNet].self, from: Data(String(cString: json).utf8))) ?? []
    }

    func flowPads(net: Int) -> [FlowPad] {
        guard let json = kp_flow_pads_json(handle, Int32(net)) else { return [] }
        return (try? JSONDecoder().decode([FlowPad].self, from: Data(String(cString: json).utf8))) ?? []
    }

    /// nil = done, otherwise what is wrong (empty when it was stopped). Any thread.
    func solveFlow(_ flow: FlowHandle, net: Int, sources: [Int], loads: [(pad: Int, amps: Double)], celsius: Double) -> String? {
        var error = [CChar](repeating: 0, count: 256)
        let done = kp_flow_solve(flow.pointer, handle, Int32(net), sources.map { Int32($0) }, Int32(sources.count),
                                 loads.map { Int32($0.pad) }, loads.map(\.amps), Int32(loads.count), celsius, &error, error.count)
        return done != 0 ? nil : String(cString: error)
    }

    /// Runs the design rule check (any thread; the board must stay alive meanwhile). designRules:
    /// the project's .kicad_dru, whose track width, via and hole size rules are applied.
    func runDRC(project: Data?, designRules: Data? = nil) -> DRCReport {
        let projectBytes = project ?? Data()
        let ruleBytes = designRules ?? Data()
        let drc: OpaquePointer? = projectBytes.withUnsafeBytes { pro -> OpaquePointer? in
            ruleBytes.withUnsafeBytes { dru -> OpaquePointer? in
                kp_board_drc_rules(handle,
                                   pro.count > 0 ? pro.baseAddress?.assumingMemoryBound(to: CChar.self) : nil,
                                   pro.count,
                                   dru.count > 0 ? dru.baseAddress?.assumingMemoryBound(to: CChar.self) : nil,
                                   dru.count,
                                   0)
            }
        }

        guard let drc else {
            return DRCReport(entries: [], errors: 0, warnings: 0, rulesSource: 0, note: "", milliseconds: 0)
        }

        defer { kp_drc_free(drc) }

        var entries: [DRCEntry] = []
        let count = Int(kp_drc_count(drc))
        entries.reserveCapacity(count)

        for i in 0..<count {
            var it = kp_drc_item()
            kp_drc_get(drc, Int32(i), &it)
            let a = it.a.type != 0 ? PickedItem(it.a) : nil
            let b = it.b.type != 0 ? PickedItem(it.b) : nil
            entries.append(DRCEntry(id: i,
                                    code: Int(it.code),
                                    key: String(cString: kp_drc_key(it.code)),
                                    title: String(cString: kp_drc_title(it.code)),
                                    isError: it.severity == 0,
                                    position: SIMD2(it.x, it.y),
                                    message: String(cString: kp_drc_message(drc, Int32(i))),
                                    itemA: a,
                                    itemB: b))
        }

        return DRCReport(entries: entries,
                         errors: Int(kp_drc_error_count(drc)),
                         warnings: Int(kp_drc_warning_count(drc)),
                         rulesSource: Int(kp_drc_rules_source(drc)),
                         note: String(cString: kp_drc_note(drc)),
                         milliseconds: kp_drc_ms(drc))
    }

    /// Runs the schematic electrical rules check across all sheets (any thread; the board must
    /// stay alive meanwhile). project: the .kicad_pro text next to the root schematic, or nil.
    func runERC(project: Data?) -> ERCReport {
        let projectBytes = project ?? Data()
        let erc: OpaquePointer? = projectBytes.withUnsafeBytes { pro -> OpaquePointer? in
            kp_sch_erc(handle,
                       pro.count > 0 ? pro.baseAddress?.assumingMemoryBound(to: CChar.self) : nil,
                       pro.count)
        }

        guard let erc else {
            return ERCReport(entries: [], errors: 0, warnings: 0, excluded: 0, milliseconds: 0)
        }

        defer { kp_erc_free(erc) }

        var entries: [ERCEntry] = []
        let count = Int(kp_erc_count(erc))
        entries.reserveCapacity(count)

        for i in 0..<count {
            var v = kp_erc_violation()
            kp_erc_get(erc, Int32(i), &v)

            var items: [ERCItem] = []
            let itemCount = max(0, Int(v.item_count))
            items.reserveCapacity(itemCount)

            for j in 0..<itemCount {
                var itemInfo = kp_erc_item_info()
                kp_erc_item(erc, Int32(i), Int32(j), &itemInfo)
                items.append(ERCItem(id: j,
                                     position: SIMD2(itemInfo.x, itemInfo.y),
                                     description: itemInfo.description.map { String(cString: $0) } ?? "",
                                     uuid: itemInfo.uuid.map { String(cString: $0) } ?? ""))
            }

            let key = kp_erc_key(v.code).map { String(cString: $0) } ?? ""
            let rawTitle = kp_erc_title(v.code).map { String(cString: $0) } ?? ""
            let message = kp_erc_message(erc, Int32(i)).map { String(cString: $0) } ?? ""

            entries.append(ERCEntry(id: i,
                                    code: Int(v.code),
                                    key: key,
                                    title: rawTitle.isEmpty ? key : rawTitle,
                                    severity: ERCSeverity(rawValue: Int(v.severity)) ?? .warning,
                                    sheet: Int(v.sheet),
                                    position: SIMD2(v.x, v.y),
                                    message: message,
                                    items: items))
        }

        return ERCReport(entries: entries,
                         errors: Int(kp_erc_error_count(erc)),
                         warnings: Int(kp_erc_warning_count(erc)),
                         excluded: Int(kp_erc_exclusion_count(erc)),
                         milliseconds: kp_erc_ms(erc))
    }

    /// Gerbers, drill files, BOM and placement, plus a zip of them (any thread).
    func makeFabrication(baseName: String, useAuxOrigin: Bool, preset: FabPreset = .generic) -> FabPackage {
        let formatter = ISO8601DateFormatter()
        formatter.timeZone = TimeZone.current
        formatter.formatOptions = [.withInternetDateTime]
        let date = formatter.string(from: Date())

        let fab = baseName.withCString { b in
            date.withCString { d in
                kp_board_fab_preset(handle, b, d, useAuxOrigin ? 1 : 0, Int32(preset.rawValue))
            }
        }

        guard let fab else {
            return FabPackage(files: [], zip: Data(), boardZip: Data(), warnings: [], ok: false)
        }

        defer { kp_fab_free(fab) }

        var files: [FabFileEntry] = []

        for i in 0..<Int(kp_fab_file_count(fab)) {
            var length = 0
            let p = kp_fab_file_data(fab, Int32(i), &length)
            let kind = String(cString: kp_fab_file_kind(fab, Int32(i)))
            let keep = (kind == "bom" || kind == "positions") && length > 0
            files.append(FabFileEntry(id: i,
                                      name: String(cString: kp_fab_file_name(fab, Int32(i))),
                                      kind: kind,
                                      size: length,
                                      data: keep ? p.map { Data(bytes: $0, count: length) } : nil))
        }

        var warnings: [String] = []

        for i in 0..<Int(kp_fab_warning_count(fab)) {
            warnings.append(String(cString: kp_fab_warning(fab, Int32(i))))
        }

        var zipLength = 0
        var zip = Data()

        if let z = kp_fab_zip(fab, &zipLength), zipLength > 0 {
            zip = Data(bytes: z, count: zipLength)
        }

        var boardZip = Data()

        if preset != .generic, let z = kp_fab_zip_board(fab, &zipLength), zipLength > 0 {
            boardZip = Data(bytes: z, count: zipLength)
        }

        return FabPackage(files: files, zip: zip, boardZip: boardZip, warnings: warnings, ok: kp_fab_ok(fab) != 0)
    }
}


// MARK: - PDF output

extension LoadedBoard {
    /// Layers that can get a page of their own, in the order of the layer list.
    var pdfLayerSlots: [LayerSlot] {
        boardLayerSlots.filter { $0.hasContent || $0.kind == .copper || $0.kind == .edge }
    }

    /// "B.Cu,Edge.Cuts;~F.Cu,Edge.Cuts": a page per ';', '~' mirrors it (kp_board_pdf).
    func pdfPages(_ settings: PdfSettings) -> String {
        let all = boardLayerSlots
        let edge = all.filter { $0.kind == .edge }.map(\.name)

        switch settings.kind {
        case .layers:
            return pdfLayerSlots.filter { settings.layers.contains($0.boardLayer) }.map { slot in
                (settings.mirrorBack && slot.side < 0 ? "~" : "")
                    + (slot.kind == .edge ? [slot.name] : [slot.name] + edge).joined(separator: ",")
            }.joined(separator: ";")

        case .assembly:
            return [1, -1].compactMap { side -> String? in
                let names = [LayerKind.mask, .silk].flatMap { kind in
                    all.filter { $0.kind == kind && $0.side == side }.map(\.name)
                }
                return names.isEmpty ? nil : (side < 0 ? "~" : "") + (names + edge).joined(separator: ",")
            }.joined(separator: ";")

        case .home:
            return pdfLayerSlots.filter { settings.layers.contains($0.boardLayer) }.map { slot in
                ((slot.side >= 0) == settings.printOnCopper ? "~" : "") + ([slot.name] + edge).joined(separator: ",")
            }.joined(separator: ";")
        }
    }

    /// Writes the PDF (any thread; the board must stay alive meanwhile).
    func makePdf(baseName: String, settings: PdfSettings) throws -> PdfOutput {
        let formatter = ISO8601DateFormatter()
        formatter.timeZone = TimeZone.current
        formatter.formatOptions = [.withInternetDateTime]
        let date = formatter.string(from: Date())
        let home = !isSchematic && settings.kind == .home
        let errorSize = 1024
        var errorBuffer = [CChar](repeating: 0, count: errorSize)

        let pdf: OpaquePointer? = date.withCString { d in
            settings.paper.rawValue.withCString { p in
                var options = kp_pdf_options()
                options.color = settings.color && !home ? 1 : 0
                options.frame = settings.frame && !home ? 1 : 0
                options.holes = Int32(settings.holes.rawValue)
                options.negative = home && settings.negative ? 1 : 0
                options.scale = home || settings.trueSize ? 1 : 0
                options.paper = p
                options.date = d

                return errorBuffer.withUnsafeMutableBufferPointer { error -> OpaquePointer? in
                    if isSchematic {
                        return kp_sch_pdf(handle, settings.currentSheetOnly ? Int32(sheetIndex) : -1, &options,
                                          error.baseAddress, errorSize)
                    }

                    return kp_board_pdf(handle, baseName, pdfPages(settings), &options, error.baseAddress, errorSize)
                }
            }
        }

        guard let pdf else {
            let message = String(cString: errorBuffer)
            throw NetloomError.message(message.isEmpty ? String(localized: "The PDF could not be made.") : message)
        }

        defer { kp_pdf_free(pdf) }

        var length = 0
        let bytes = kp_pdf_data(pdf, &length)
        let notes = (0..<kp_pdf_note_count(pdf)).map { String(cString: kp_pdf_note(pdf, $0)) }
        return PdfOutput(data: bytes.map { Data(bytes: $0, count: length) } ?? Data(), notes: notes)
    }

    /// The bill of materials of a schematic, over all its sheets (any thread).
    func makeBom(grouped: Bool, fittedOnly: Bool) -> Bom {
        guard let bom = kp_sch_bom(handle, grouped ? 1 : 0, fittedOnly ? 1 : 0, 1) else {
            return Bom(lines: [], partCount: 0, unnumberedCount: 0, csv: Data())
        }

        defer { kp_bom_free(bom) }

        let names = (0..<kp_bom_field_count(bom)).map { String(cString: kp_bom_field_name(bom, $0)) }

        let lines = (0..<kp_bom_line_count(bom)).map { line -> BomLine in
            let parts = (0..<kp_bom_line_quantity(bom, line)).map { index -> BomPart in
                var sheet: Int32 = 0
                var symbol: Int32 = 0
                let reference = String(cString: kp_bom_line_part(bom, line, index, &sheet, &symbol))
                return BomPart(id: Int(index), reference: reference, sheet: Int(sheet), symbol: Int(symbol))
            }

            let details = names.enumerated().compactMap { field, name -> String? in
                let text = String(cString: kp_bom_line_field(bom, line, Int32(field)))
                return text.isEmpty ? nil : "\(name): \(text)"
            }

            return BomLine(id: Int(line),
                           references: String(cString: kp_bom_line_references(bom, line)),
                           value: String(cString: kp_bom_line_value(bom, line)),
                           footprint: String(cString: kp_bom_line_footprint(bom, line)),
                           notFitted: kp_bom_line_dnp(bom, line) != 0,
                           details: details,
                           parts: parts)
        }

        var length = 0
        let bytes = kp_bom_csv(bom, &length)
        return Bom(lines: lines, partCount: Int(kp_bom_part_count(bom)), unnumberedCount: Int(kp_bom_unannotated_count(bom)),
                   csv: bytes.map { Data(bytes: $0, count: length) } ?? Data())
    }

    /// The board as a STEP file (any thread). scene: this board in 3D for its parts, nil = none.
    func makeStep(baseName: String, settings: StepSettings, scene: StepScene?) throws -> StepOutput {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.dateFormat = "yyyy-MM-dd'T'HH:mm:ss"
        let errorSize = 1024
        var errorBuffer = [CChar](repeating: 0, count: errorSize)

        let step: OpaquePointer? = formatter.string(from: Date()).withCString { date in
            var options = kp_step_options()
            options.parts = Int32(settings.parts.rawValue)
            options.origin = Int32(settings.origin.rawValue)
            options.via_holes = settings.viaHoles ? 1 : 0
            options.date = date

            return errorBuffer.withUnsafeMutableBufferPointer { error in
                kp_board_step(handle, settings.parts == .none ? nil : scene?.handle, baseName, &options,
                              error.baseAddress, errorSize)
            }
        }

        guard let step else {
            let message = String(cString: errorBuffer)
            throw NetloomError.message(message.isEmpty ? String(localized: "The STEP file could not be made.") : message)
        }

        defer { kp_step_free(step) }

        var length = 0
        let bytes = kp_step_data(step, &length)
        let notes = (0..<kp_step_note_count(step)).map { String(cString: kp_step_note(step, $0)) }
        return StepOutput(data: bytes.map { Data(bytes: $0, count: length) } ?? Data(), notes: notes)
    }
}

// MARK: - YH0 stackup

/// One layer of the board stack, top to bottom (kp_board_stackup_layer).
struct StackupLayer: Identifiable {
    let id: Int
    let name: String
    let type: String
    let material: String
    let thickness: Double
    let epsilonR: Double
    let lossTangent: Double
    let sublayers: Int

    var isCopper: Bool { type == "copper" }
    var isDielectric: Bool { type == "core" || type == "prepreg" }
}

/// One sublayer of a stack layer (dielectrics can have several).
struct StackupSublayer: Equatable {
    var thickness: Double
    var material: String
    var epsilonR: Double
    var lossTangent: Double
}

/// A change to one (sub)layer for the stackup editor; nil leaves a value as it is.
struct StackupChange {
    var layer: Int
    var sub: Int
    var thickness: Double?
    var material: String?
    var epsilonR: Double?
    var lossTangent: Double?
}

/// A dielectric material as its maker publishes it (kp_material_at).
struct StackupMaterial: Identifiable {
    let id: Int
    let name: String
    let isMask: Bool
    let epsilonR: Double
    let lossTangent: Double?     // nil: not published
    let frequencyGHz: Double     // 0: not stated
    let source: String

    static let all: [StackupMaterial] = (0..<Int(kp_material_count())).map { i -> StackupMaterial in
        let m = kp_material_at(Int32(i))
        return StackupMaterial(id: i, name: m.name.map { String(cString: $0) } ?? "", isMask: m.mask != 0,
                               epsilonR: m.epsilon_r, lossTangent: m.loss_tangent >= 0 ? m.loss_tangent : nil,
                               frequencyGHz: m.frequency_ghz, source: m.source.map { String(cString: $0) } ?? "")
    }
}

/// Where a trace on one copper layer sits (kp_board_trace_geometry).
struct TraceGeometry {
    enum Kind { case none, microstrip, stripline }

    let kind: Kind
    let thickness: Double
    /// Microstrip: dielectric height; stripline: plane-to-plane spacing.
    let height: Double
    /// Stripline: gap between the upper plane and the top of the trace.
    let gapAbove: Double
    let epsilonR: Double
    let lossTangent: Double
}

extension LoadedBoard {
    /// The layer stack; fromFile is false when it is KiCad's default for this board.
    var stackup: (layers: [StackupLayer], fromFile: Bool) {
        guard !isSchematic else { return ([], false) }

        var fromFile: Int32 = 0
        let count = Int(kp_board_stackup_count(handle, &fromFile))
        var layers: [StackupLayer] = []

        for i in 0..<count {
            let l = kp_board_stackup_layer(handle, Int32(i))
            layers.append(StackupLayer(id: i,
                                       name: l.name.map { String(cString: $0) } ?? "",
                                       type: l.type.map { String(cString: $0) } ?? "",
                                       material: l.material.map { String(cString: $0) } ?? "",
                                       thickness: l.thickness, epsilonR: l.epsilon_r,
                                       lossTangent: l.loss_tangent, sublayers: Int(l.sublayers)))
        }

        return (layers, fromFile != 0)
    }

    func traceGeometry(layer: String) -> TraceGeometry {
        let g = kp_board_trace_geometry(handle, layer)
        let kind: TraceGeometry.Kind = g.kind == Int32(KP_TRACE_MICROSTRIP) ? .microstrip
            : g.kind == Int32(KP_TRACE_STRIPLINE) ? .stripline : .none
        return TraceGeometry(kind: kind, thickness: g.t, height: g.h, gapAbove: g.a, epsilonR: g.epsilon_r,
                             lossTangent: g.loss_tangent)
    }

    func stackupSub(layer: Int, sub: Int) -> StackupSublayer {
        let s = kp_board_stackup_sub(handle, Int32(layer), Int32(sub))
        return StackupSublayer(thickness: s.thickness, material: s.material.map { String(cString: $0) } ?? "",
                               epsilonR: s.epsilon_r, lossTangent: s.loss_tangent)
    }

    /// "None", "ENIG", ... ("" if the file says nothing).
    var copperFinish: String {
        kp_board_copper_finish(handle).map { String(cString: $0) } ?? ""
    }

    /// YH0 stackup editor: all changes in one undo step (kp_edit_set_stackup).
    func setStackup(_ changes: [StackupChange], copperFinish: String?, in document: BoardDocument) throws {
        // C strings live until the edit returns
        let materials = changes.map { c -> UnsafeMutablePointer<CChar>? in c.material.flatMap { strdup($0) } }
        let finish: UnsafeMutablePointer<CChar>? = copperFinish.flatMap { strdup($0) }
        defer {
            materials.forEach { free($0) }
            free(finish)
        }

        let list = changes.enumerated().map { i, c in
            kp_stackup_change(layer: Int32(c.layer), sub: Int32(c.sub), thickness: c.thickness ?? -1,
                              material: UnsafePointer(materials[i]), epsilon_r: c.epsilonR ?? -1,
                              loss_tangent: c.lossTangent ?? -1)
        }

        try edit(document) { doc, board, err, size in
            list.withUnsafeBufferPointer { buf in
                kp_edit_set_stackup(doc, board, buf.baseAddress, Int32(buf.count), UnsafePointer(finish), err, size)
            }
        }
    }

    /// Net class impedance targets and length limits: the classes of `project` (the .kicad_pro), what is
    /// kept in `designRules` (the .kicad_dru), widths from this board's stackup.
    func netClassImpedance(project: Data?, designRules: Data?) -> NetClassImpedance? {
        let pro = project ?? Data()
        let dru = designRules ?? Data()
        let rules: OpaquePointer? = pro.withUnsafeBytes { p in
            dru.withUnsafeBytes { d in
                kp_zrules_open(handle, p.baseAddress?.assumingMemoryBound(to: CChar.self), p.count,
                               d.baseAddress?.assumingMemoryBound(to: CChar.self), d.count)
            }
        }

        return rules.map { NetClassImpedance($0, board: self) }
    }

    /// The routed nets of a class of those rules (NetClassImpedance), the shortest first.
    func classLengths(_ rules: OpaquePointer, _ cls: Int) -> [(net: Int, length: Double)] {
        (0..<kp_zrules_lengths(rules, handle, Int32(cls)).nets).map { i in
            var net: Int32 = 0
            let length = kp_zrules_net_length(rules, handle, Int32(cls), i, &net)
            return (Int(net), length)
        }
    }

    func classRange(_ rules: OpaquePointer, _ cls: Int) -> (nets: Int, shortest: Double, longest: Double) {
        let l = kp_zrules_lengths(rules, handle, Int32(cls))
        return (Int(l.nets), l.shortest, l.longest)
    }
}

// MARK: - Copper zones

/// How a copper zone connects to same-net pads (kp_zone_settings.pad_connection).
enum ZonePadConnection: Int, CaseIterable, Identifiable, Equatable {
    case none = 0
    case thermal = 1
    case solid = 2
    case thtThermal = 3

    var id: Int { rawValue }
}

/// When isolated copper islands inside a zone are removed (kp_zone_settings.islands).
enum ZoneIslandRemoval: Int, CaseIterable, Identifiable, Equatable {
    case always = 0
    case never = 1
    case belowArea = 2

    var id: Int { rawValue }
}

/// Corner smoothing applied to a zone's outline (kp_zone_settings.smoothing).
enum ZoneSmoothing: Int, CaseIterable, Identifiable, Equatable {
    case none = 0
    case chamfer = 1
    case fillet = 2

    var id: Int { rawValue }
}

/// Editable settings of a copper zone, matching kp_zone_settings in kpcore.h.
struct ZoneSettings: Equatable {
    var net: Int = 0
    var layers: [Int] = []
    var name: String = ""
    var priority: Int = 0
    var clearance: Double = 0.5
    var minThickness: Double = 0.25
    var padConnection: ZonePadConnection = .thermal
    var thermalGap: Double = 0.5
    var thermalWidth: Double = 0.5
    var islands: ZoneIslandRemoval = .always
    var islandAreaMin: Double = 10.0
    var hatch: Bool = false
    var hatchThickness: Double = 1.0
    var hatchGap: Double = 1.5
    var hatchAngle: Double = 45.0
    var smoothing: ZoneSmoothing = .none
    var smoothingRadius: Double = 1.0

    init(net: Int = 0, layers: [Int] = [], name: String = "", priority: Int = 0,
         clearance: Double = 0.5, minThickness: Double = 0.25,
         padConnection: ZonePadConnection = .thermal, thermalGap: Double = 0.5,
         thermalWidth: Double = 0.5, islands: ZoneIslandRemoval = .always,
         islandAreaMin: Double = 10.0, hatch: Bool = false, hatchThickness: Double = 1.0,
         hatchGap: Double = 1.5, hatchAngle: Double = 45.0,
         smoothing: ZoneSmoothing = .none, smoothingRadius: Double = 1.0) {
        self.net = net
        self.layers = layers
        self.name = name
        self.priority = priority
        self.clearance = clearance
        self.minThickness = minThickness
        self.padConnection = padConnection
        self.thermalGap = thermalGap
        self.thermalWidth = thermalWidth
        self.islands = islands
        self.islandAreaMin = islandAreaMin
        self.hatch = hatch
        self.hatchThickness = hatchThickness
        self.hatchGap = hatchGap
        self.hatchAngle = hatchAngle
        self.smoothing = smoothing
        self.smoothingRadius = smoothingRadius
    }

    init(c: kp_zone_settings) {
        var copy = c
        let count = min(max(Int(copy.layer_count), 0), 32)
        let parsedLayers: [Int] = withUnsafeBytes(of: &copy.layers) { raw in
            let buf = raw.bindMemory(to: Int32.self)
            return (0..<count).map { Int(buf[$0]) }
        }
        let parsedName: String = withUnsafeBytes(of: &copy.name) { raw in
            let bytes = raw.prefix(while: { $0 != 0 })
            return String(decoding: bytes, as: UTF8.self)
        }

        net = Int(copy.net)
        layers = parsedLayers
        name = parsedName
        priority = Int(copy.priority)
        clearance = copy.clearance
        minThickness = copy.min_thickness
        padConnection = ZonePadConnection(rawValue: Int(copy.pad_connection)) ?? .thermal
        thermalGap = copy.thermal_gap
        thermalWidth = copy.thermal_width
        islands = ZoneIslandRemoval(rawValue: Int(copy.islands)) ?? .always
        islandAreaMin = copy.island_area_min
        hatch = copy.hatch != 0
        hatchThickness = copy.hatch_thickness
        hatchGap = copy.hatch_gap
        hatchAngle = copy.hatch_angle
        smoothing = ZoneSmoothing(rawValue: Int(copy.smoothing)) ?? .none
        smoothingRadius = copy.smoothing_radius
    }

    func toC() -> kp_zone_settings {
        var c = kp_zone_settings()
        c.net = Int32(net)
        let count = min(layers.count, 32)
        c.layer_count = Int32(count)
        withUnsafeMutableBytes(of: &c.layers) { raw in
            let buf = raw.bindMemory(to: Int32.self)
            for i in 0..<count {
                buf[i] = Int32(layers[i])
            }
        }
        let utf8 = Array(name.utf8)
        withUnsafeMutableBytes(of: &c.name) { raw in
            let limit = min(utf8.count, raw.count - 1)
            for i in 0..<limit {
                raw[i] = utf8[i]
            }
            if limit < raw.count {
                raw[limit] = 0
            }
        }
        c.priority = Int32(priority)
        c.clearance = clearance
        c.min_thickness = minThickness
        c.pad_connection = Int32(padConnection.rawValue)
        c.thermal_gap = thermalGap
        c.thermal_width = thermalWidth
        c.islands = Int32(islands.rawValue)
        c.island_area_min = islandAreaMin
        c.hatch = hatch ? 1 : 0
        c.hatch_thickness = hatchThickness
        c.hatch_gap = hatchGap
        c.hatch_angle = hatchAngle
        c.smoothing = Int32(smoothing.rawValue)
        c.smoothing_radius = smoothingRadius
        return c
    }

    /// Matches SetZoneSettings in the core so unchanged sheets close without triggering
    /// "Nothing to change" or an unnecessary refill.
    func sameAs(_ other: ZoneSettings) -> Bool {
        func sameD(_ a: Double, _ b: Double) -> Bool { abs(a - b) <= 1e-9 }

        if net != other.net { return false }
        if layers != other.layers { return false }
        if name != other.name { return false }
        if priority != other.priority { return false }
        if !sameD(clearance, other.clearance) { return false }
        if !sameD(minThickness, other.minThickness) { return false }
        if padConnection != other.padConnection { return false }
        if !sameD(thermalGap, other.thermalGap) { return false }
        if !sameD(thermalWidth, other.thermalWidth) { return false }
        if islands != other.islands { return false }
        if islands == .belowArea && !sameD(islandAreaMin, other.islandAreaMin) { return false }
        if hatch != other.hatch { return false }
        if hatch && (!sameD(hatchThickness, other.hatchThickness)
                     || !sameD(hatchGap, other.hatchGap)
                     || !sameD(hatchAngle, other.hatchAngle)) {
            return false
        }
        if smoothing != other.smoothing { return false }
        if smoothing != .none && !sameD(smoothingRadius, other.smoothingRadius) { return false }
        return true
    }
}

/// Owns a kp_zone_fill handle; cancel() and progress are safe from any thread while run() works.
final class ZoneFillHandle: @unchecked Sendable {
    fileprivate let handle: OpaquePointer

    init?() {
        guard let h = kp_zone_fill_create() else { return nil }
        handle = h
    }

    deinit {
        kp_zone_fill_free(handle)
    }

    func cancel() {
        kp_zone_fill_cancel(handle)
    }

    var progress: Double { kp_zone_fill_progress(handle) }
    var zones: Int { Int(kp_zone_fill_zones(handle)) }
    var removedIslands: Int { Int(kp_zone_fill_removed_islands(handle)) }
    var milliseconds: Double { kp_zone_fill_ms(handle) }
    var note: String { kp_zone_fill_note(handle).map { String(cString: $0) } ?? "" }
}

extension LoadedBoard {
    /// Editable settings of a copper zone, or nil when it cannot be edited (footprint zone,
    /// rule area, teardrop, or invalid index).
    func zoneSettings(_ zone: Int) -> ZoneSettings? {
        guard !isSchematic, zone >= 0 else { return nil }

        var out = kp_zone_settings()

        guard kp_board_zone_settings(handle, Int32(zone), &out) != 0 else { return nil }

        return ZoneSettings(c: out)
    }

    /// Computes all copper zone fills off the main thread; returns true on completion.
    func runZoneFill(_ fill: ZoneFillHandle, project: Data?, designRules: Data? = nil,
                     threads: Int32 = 0) -> Bool {
        let projectBytes = project ?? Data()
        let ruleBytes = designRules ?? Data()
        return projectBytes.withUnsafeBytes { pro -> Bool in
            ruleBytes.withUnsafeBytes { dru -> Bool in
                kp_zone_fill_run(fill.handle,
                                 handle,
                                 pro.count > 0 ? pro.baseAddress?.assumingMemoryBound(to: CChar.self) : nil,
                                 pro.count,
                                 dru.count > 0 ? dru.baseAddress?.assumingMemoryBound(to: CChar.self) : nil,
                                 dru.count,
                                 threads) != 0
            }
        }
    }

    /// Applies computed zone fills to the document in one undo step.
    func applyZoneFills(_ fill: ZoneFillHandle, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            kp_edit_zone_fills(doc, board, fill.handle, err, size)
        }
    }

    /// Appends a new copper zone with polygon points (mm) and settings in one undo step.
    func addZone(points: [SIMD2<Double>], settings: ZoneSettings, in document: BoardDocument) throws {
        let xy = points.flatMap { [$0.x, $0.y] }
        var c = settings.toC()
        try edit(document) { doc, board, err, size in
            xy.withUnsafeBufferPointer { p in
                kp_edit_add_zone(doc, board, p.baseAddress, Int32(points.count), &c, err, size)
            }
        }
    }

    /// Patches an existing copper zone's settings in place in one undo step.
    func setZoneSettings(_ zone: Int, settings: ZoneSettings, in document: BoardDocument) throws {
        var c = settings.toC()
        try edit(document) { doc, board, err, size in
            kp_edit_set_zone(doc, board, Int32(zone), &c, err, size)
        }
    }

    /// Replaces the outer outline of an existing copper zone in one undo step.
    func setZoneOutline(_ zone: Int, points: [SIMD2<Double>], in document: BoardDocument) throws {
        let xy = points.flatMap { [$0.x, $0.y] }
        try edit(document) { doc, board, err, size in
            xy.withUnsafeBufferPointer { p in
                kp_edit_set_zone_outline(doc, board, Int32(zone), p.baseAddress, Int32(points.count), err, size)
            }
        }
    }
}

// MARK: - Texts and graphic shapes

/// Role of a board or footprint text (`KP_TEXT_*`).
enum TextRole: Int32, Equatable {
    case board = 0
    case reference = 1
    case value = 2
    case field = 3
    case footprint = 4

    var isFootprintText: Bool { self != .board }
}

/// Editable properties of a board or footprint text (`kp_text_props`).
struct TextProps: Equatable {
    var role: TextRole = .board
    var text: String = ""
    var layer: Int = 0
    var width: Double = 1.0
    var height: Double = 1.0
    var thickness: Double = 0.0
    var angle: Double = 0.0
    var hAlign: Int = 0
    var vAlign: Int = 0
    var bold: Bool = false
    var italic: Bool = false
    var mirrored: Bool = false
    var knockout: Bool = false
    var visible: Bool = true

    init(role: TextRole = .board, text: String = "", layer: Int = 0, width: Double = 1.0, height: Double = 1.0,
         thickness: Double = 0.0, angle: Double = 0.0, hAlign: Int = 0, vAlign: Int = 0, bold: Bool = false,
         italic: Bool = false, mirrored: Bool = false, knockout: Bool = false, visible: Bool = true) {
        self.role = role
        self.text = text
        self.layer = layer
        self.width = width
        self.height = height
        self.thickness = thickness
        self.angle = angle
        self.hAlign = hAlign
        self.vAlign = vAlign
        self.bold = bold
        self.italic = italic
        self.mirrored = mirrored
        self.knockout = knockout
        self.visible = visible
    }

    init(c: kp_text_props) {
        role = TextRole(rawValue: c.role) ?? .board
        text = c.text.map { String(cString: $0) } ?? ""
        layer = Int(c.layer)
        width = c.width
        height = c.height
        thickness = c.thickness
        angle = c.angle
        hAlign = min(max(Int(c.h_align), -1), 1)
        vAlign = min(max(Int(c.v_align), -1), 1)
        bold = c.bold != 0
        italic = c.italic != 0
        mirrored = c.mirrored > 0
        knockout = c.knockout != 0
        visible = c.visible != 0
    }

    func toC(cText: UnsafePointer<CChar>) -> kp_text_props {
        kp_text_props(role: role.rawValue,
                      text: cText,
                      layer: Int32(layer),
                      width: width,
                      height: height,
                      thickness: thickness,
                      angle: angle,
                      h_align: Int32(hAlign),
                      v_align: Int32(vAlign),
                      bold: bold ? 1 : 0,
                      italic: italic ? 1 : 0,
                      mirrored: mirrored ? 1 : 0,
                      knockout: knockout ? 1 : 0,
                      visible: visible ? 1 : 0)
    }
}

/// Kind of a board or footprint graphic shape (`KP_SHAPE_*`).
enum ShapeKind: Int32, Equatable, CaseIterable, Identifiable {
    case line = 0
    case rect = 1
    case circle = 2
    case arc = 3
    case polygon = 4
    case curve = 5

    var id: Int32 { rawValue }

    var isFillable: Bool { self == .rect || self == .circle || self == .polygon }

    /// Number of tapped points that auto-finish this shape, or nil for Polygon (uses Done).
    var autoPointCount: Int? {
        switch self {
        case .line, .rect, .circle: return 2
        case .arc: return 3
        case .polygon, .curve: return nil
        }
    }

    /// Kinds the user can draw with the shape tool.
    static let drawable: [ShapeKind] = [.line, .rect, .circle, .arc, .polygon]
}

/// Editable properties of a graphic shape (`kp_shape_props`).
struct ShapeProps: Equatable {
    var kind: ShapeKind = .line
    var layer: Int = 0
    var width: Double = 0.15
    var filled: Bool = false

    init(kind: ShapeKind = .line, layer: Int = 0, width: Double = 0.15, filled: Bool = false) {
        self.kind = kind
        self.layer = layer
        self.width = width
        self.filled = filled
    }

    init(c: kp_shape_props) {
        kind = ShapeKind(rawValue: c.kind) ?? .line
        layer = Int(c.layer)
        width = c.width
        filled = c.filled != 0
    }

    func toC() -> kp_shape_props {
        kp_shape_props(kind: kind.rawValue,
                       layer: Int32(layer),
                       width: width,
                       filled: filled ? 1 : 0)
    }
}

extension LoadedBoard {
    /// How many `ItemType.text` or `ItemType.shape` items this board has.
    func drawingCount(_ type: ItemType) -> Int {
        guard !isSchematic else { return 0 }
        return Int(kp_board_drawing_count(handle, type.rawValue))
    }

    /// Editable properties of a text item, or nil for text boxes, tables and dimension texts.
    func textProps(of item: PickedItem, in document: BoardDocument) -> TextProps? {
        guard !isSchematic, item.itemType == .text else { return nil }
        var cItem = item.cItem
        var out = kp_text_props()
        guard kp_doc_text_props(document.handle, handle, &cItem, &out) != 0 else { return nil }
        return TextProps(c: out)
    }

    /// Adds a board text at a point (mm) in one undo step.
    func addText(at point: SIMD2<Double>, props: TextProps, in document: BoardDocument) throws {
        try edit(document) { doc, board, err, size in
            props.text.withCString { cText in
                var c = props.toC(cText: cText)
                return kp_edit_add_text(doc, board, point.x, point.y, &c, err, size)
            }
        }
    }

    /// Updates an existing text item's properties in one undo step.
    func setText(_ item: PickedItem, props: TextProps, in document: BoardDocument) throws {
        var cItem = item.cItem
        try edit(document) { doc, board, err, size in
            props.text.withCString { cText in
                var c = props.toC(cText: cText)
                return kp_edit_set_text(doc, board, &cItem, &c, err, size)
            }
        }
    }

    /// Editable properties of a graphic shape, or nil for dimension and text-box lines.
    func shapeProps(of item: PickedItem, in document: BoardDocument) -> ShapeProps? {
        guard !isSchematic, item.itemType == .shape else { return nil }
        var cItem = item.cItem
        var out = kp_shape_props()
        guard kp_doc_shape_props(document.handle, handle, &cItem, &out) != 0 else { return nil }
        return ShapeProps(c: out)
    }

    /// Adds a graphic shape in one undo step.
    func addShape(points: [SIMD2<Double>], props: ShapeProps, in document: BoardDocument) throws {
        let xy = points.flatMap { [$0.x, $0.y] }
        var c = props.toC()
        try edit(document) { doc, board, err, size in
            xy.withUnsafeBufferPointer { p in
                kp_edit_add_shape(doc, board, p.baseAddress, Int32(points.count), &c, err, size)
            }
        }
    }

    /// Updates an existing graphic shape's layer, stroke width or fill in one undo step.
    func setShape(_ item: PickedItem, props: ShapeProps, in document: BoardDocument) throws {
        var cItem = item.cItem
        var c = props.toC()
        try edit(document) { doc, board, err, size in
            kp_edit_set_shape(doc, board, &cItem, &c, err, size)
        }
    }
}
