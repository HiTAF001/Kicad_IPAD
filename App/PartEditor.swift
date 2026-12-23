// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Footprint and symbol editor (kp_part_* in kpcore.h): the part being edited, its selection and tools.
// PartEditorViews.swift draws it. Matches core/PartEditor.kt on Android.

import SwiftUI
import UniformTypeIdentifiers
import simd

extension UTType {
    static let kicadFootprint = UTType(importedAs: "org.kicad.footprint")
    static let kicadSymbols = UTType(importedAs: "org.kicad.symbol-library")
}

/// KP_PART_* in kpcore.h.
enum PartKind: Int32, Sendable {
    case footprint = 0
    case symbol = 1

    var fileExtension: String { self == .footprint ? "kicad_mod" : "kicad_sym" }
    var contentType: UTType { self == .footprint ? .kicadFootprint : .kicadSymbols }

    /// The kind of a library file, nil for other files.
    init?(url: URL) {
        switch url.pathExtension.lowercased() {
        case "kicad_mod": self = .footprint
        case "kicad_sym": self = .symbol
        default: return nil
        }
    }
}

/// What the editor opens.
struct PartEditRequest: Identifiable {
    let id = UUID()
    let kind: PartKind
    /// nil: a new part.
    let text: Data?
    /// The symbol to open ("" = the first one), or the name of a new part.
    let name: String
    /// The file "Save" writes to; nil: a new part, or a copy from a library.
    var file: URL?
    /// Unsaved work of an earlier session: its copy (Recovery.swift).
    var recovered: UUID?
}

/// One item of a part: a pad, a pin, a text, a shape (kp_part_entries_json).
struct PartEntry: Decodable, Identifiable, Equatable {
    let type: Int32
    let index: Int32
    let title: String
    let detail: String

    var id: String { "\(type):\(index)" }
    var item: PickedItem { PickedItem(type: type, index: index) }
}

/// A field of the selection or of the part itself (kp_part_fields_json).
struct PartField: Decodable, Identifiable, Equatable {
    struct Choice: Decodable, Equatable {
        let value: String
        let label: String
    }

    let key: String
    let label: String
    let group: String
    /// text, long_text, number, choice, flag or action
    let type: String
    let value: String
    let unit: String
    /// The selected items have different values.
    let mixed: Bool
    let choices: [Choice]

    var id: String { key }
}

/// Something KiCad or a manufacturer would stumble over (kp_part_check_json).
struct PartProblem: Decodable, Equatable {
    struct Item: Decodable, Equatable {
        let type: Int32
        let index: Int32
    }

    let text: String
    let items: [Item]

    var picked: [PickedItem] { items.map { PickedItem(type: $0.type, index: $0.index) } }
}

/// Drawing tools; the raw value is kp_part_add's "what".
enum PartTool: String, CaseIterable, Identifiable {
    case pad, pin, line, rect, circle, arc, poly, text

    var id: String { rawValue }

    static func all(for kind: PartKind) -> [PartTool] {
        allCases.filter { $0 != (kind == .footprint ? .pin : .pad) }
    }

    /// Points that finish it; nil: as many as the user likes.
    var points: Int? {
        switch self {
        case .pad, .pin, .text: return 1
        case .line, .rect, .circle: return 2
        case .arc: return 3
        case .poly: return nil
        }
    }

    /// Takes the layer chosen in the tool bar (footprints).
    var isShape: Bool {
        switch self {
        case .pad, .pin, .text: return false
        default: return true
        }
    }

    var name: String {
        switch self {
        case .pad: return String(localized: "Pad")
        case .pin: return String(localized: "Pin")
        case .line: return String(localized: "Line")
        case .rect: return String(localized: "Rectangle")
        case .circle: return String(localized: "Circle")
        case .arc: return String(localized: "Arc")
        case .poly: return String(localized: "Polygon")
        case .text: return String(localized: "Text")
        }
    }

    var systemImage: String {
        switch self {
        case .pad: return "smallcircle.filled.circle"
        case .pin: return "arrow.right.to.line"
        case .line: return "line.diagonal"
        case .rect: return "rectangle"
        case .circle: return "circle"
        case .arc: return "point.topleft.down.curvedto.point.bottomright.up"
        case .poly: return "pentagon"
        case .text: return "textformat"
        }
    }

    /// What the next tap does.
    func hint(points: Int) -> String {
        switch self {
        case .pad: return String(localized: "Tap where the pad goes; numbers count on")
        case .pin: return String(localized: "Tap where a wire meets the pin; numbers count on")
        case .text: return String(localized: "Tap where the text goes")
        case .line:
            return points == 0 ? String(localized: "Tap the start of the line")
                : String(localized: "Tap the next point; tap the last one again to finish")
        case .rect:
            return points == 0 ? String(localized: "Tap a corner of the rectangle")
                : String(localized: "Tap the opposite corner")
        case .circle:
            return points == 0 ? String(localized: "Tap the centre of the circle")
                : String(localized: "Tap a point on the circle")
        case .arc:
            switch points {
            case 0: return String(localized: "Tap the start of the arc")
            case 1: return String(localized: "Tap a point in the middle of the arc")
            default: return String(localized: "Tap the end of the arc")
            }
        case .poly:
            return points < 3 ? String(localized: "Tap the corners of the polygon")
                : String(localized: "Tap the next corner, or the first one to finish")
        }
    }
}

/// Owns a kp_part.
final class PartHandle {
    let pointer: OpaquePointer

    init(_ request: PartEditRequest) throws {
        var error = [CChar](repeating: 0, count: 512)
        let handle = error.withUnsafeMutableBufferPointer { e -> OpaquePointer? in
            guard let text = request.text else {
                return kp_part_new(request.kind.rawValue, request.name, e.baseAddress, e.count)
            }

            return text.withUnsafeBytes { raw in
                kp_part_open(request.kind.rawValue, raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count,
                             request.name, e.baseAddress, e.count)
            }
        }

        guard let handle else {
            let message = error.withUnsafeBufferPointer { $0.baseAddress.map { String(cString: $0) } ?? "" }
            throw NetloomError.message(message.isEmpty ? String(localized: "The file could not be opened.") : message)
        }

        pointer = handle
    }

    deinit {
        kp_part_free(pointer)
    }
}

/// A note at the bottom of the canvas.
struct PartMessage: Equatable {
    let id: Int
    let text: String
    let isError: Bool
}

@MainActor
final class PartEditorModel: ObservableObject {
    let kind: PartKind
    let fileURL: URL?

    @Published private(set) var board: LoadedBoard?
    @Published private(set) var name = ""
    @Published private(set) var entries: [PartEntry] = []
    @Published private(set) var fields: [PartField] = []
    @Published private(set) var problems: [PartProblem] = []
    @Published private(set) var selection: [PickedItem] = []
    @Published private(set) var openError: String?
    @Published private(set) var modified = false {
        didSet { recovery.changed() }
    }
    /// Keeps a copy of unsaved work for the case that the app is ended.
    let recovery = RecoveryKeeper()
    private var recoveryMark: Data?
    @Published private(set) var undoLabel: String?
    @Published private(set) var redoLabel: String?
    @Published private(set) var unit = 1
    @Published private(set) var unitCount = 1
    @Published private(set) var bodyStyle = 1
    @Published private(set) var bodyStyleCount = 1
    /// The symbols of the file; empty for footprints.
    @Published private(set) var symbolNames: [String] = []
    /// Grows with every change: text fields start again from the stored values.
    @Published private(set) var revision = 0
    @Published private(set) var fitToken = 0
    @Published private(set) var focus: FocusRequest?
    @Published private(set) var selectRect: SelectRect?
    @Published private(set) var toolPoints: [SIMD2<Double>] = []
    @Published private(set) var message: PartMessage?
    @Published private(set) var tool: PartTool?
    /// Taps add items to the selection, and a drag draws a rectangle.
    @Published private(set) var selectSeveral = false
    /// The layer new shapes of a footprint go to.
    @Published var layer = "F.SilkS"
    @Published private var layerChoice: [String: Bool] = [:]
    @Published private(set) var grid: Double

    private var part: PartHandle?
    /// Another symbol of the file was changed before this one was opened.
    private var othersModified = false
    /// Text typed into a field but not applied yet.
    private var draft: (key: String, value: String)?
    private var dragging = false
    private var rectStart = SIMD2<Double>(0, 0)
    private var counter = 0

    static let footprintGrids: [Double] = [2.54, 1.27, 1.0, 0.635, 0.5, 0.25, 0.1, 0.05, 0.01]
    static let symbolGrids: [Double] = [2.54, 1.27, 0.635, 0.254]
    /// Layers new shapes can go to; others can be chosen in the properties afterwards.
    static let shapeLayers: [(id: String, name: String)] = [
        ("F.SilkS", "F.Silkscreen"), ("F.Fab", "F.Fab"), ("F.CrtYd", "F.Courtyard"), ("F.Cu", "F.Cu"), ("F.Mask", "F.Mask"),
        ("B.SilkS", "B.Silkscreen"), ("B.Fab", "B.Fab"), ("B.CrtYd", "B.Courtyard"), ("B.Cu", "B.Cu"), ("B.Mask", "B.Mask"),
        ("Edge.Cuts", "Edge.Cuts"), ("Dwgs.User", "User.Drawings"),
    ]

    var grids: [Double] { kind == .footprint ? Self.footprintGrids : Self.symbolGrids }
    var canUndo: Bool { undoLabel != nil }
    var canRedo: Bool { redoLabel != nil }

    init(_ request: PartEditRequest) {
        kind = request.kind
        fileURL = request.file
        grid = request.kind == .footprint ? 0.5 : 1.27

        do {
            part = try PartHandle(request)
        } catch {
            openError = error.localizedDescription
            return
        }

        if kind == .symbol {
            symbolNames = Self.names(in: text())
        }

        recoveryMark = RecoveryStore.bookmark(fileURL)
        recovery.isUnsaved = { [weak self] in self?.modified == true }
        recovery.snapshot = { [weak self] in self?.recoverySnapshot() }

        if let recovered = request.recovered, let part {
            kp_part_mark_unsaved(part.pointer)
            recovery.begin(recovered)
        }

        refresh()
        fitToken += 1
    }

    private func recoverySnapshot() -> (info: RecoveryInfo, files: [Data])? {
        guard part != nil else { return nil }

        let title = fileURL?.lastPathComponent ?? name
        let info = RecoveryInfo(id: recovery.id, kind: kind == .footprint ? .footprint : .symbol, name: name,
                                files: [RecoveryInfo.Entry(name: title, role: .part, modified: true)], file: recoveryMark)
        return (info, [text()])
    }

    // MARK: Reading the part

    /// The file: a footprint, or the symbol's whole library.
    func text() -> Data {
        guard let part else { return Data() }

        var length = 0

        guard let p = kp_part_text(part.pointer, &length) else { return Data() }

        return Data(bytes: p, count: length)
    }

    private static func names(in library: Data) -> [String] {
        library.withUnsafeBytes { raw -> [String] in
            guard let lib = kp_symlib_open(raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count, nil, 0) else { return [] }

            defer { kp_symlib_free(lib) }
            return (0..<kp_symlib_count(lib)).map { String(cString: kp_symlib_name(lib, $0)) }
        }
    }

    private static func decode<T: Decodable>(_ json: UnsafePointer<CChar>?) -> [T] {
        guard let json else { return [] }

        return (try? JSONDecoder().decode([T].self, from: Data(String(cString: json).utf8))) ?? []
    }

    private func refresh() {
        guard let part else { return }

        let p = part.pointer

        do {
            board = try LoadedBoard.load(part: p, grid: grid)
        } catch {
            show(error.localizedDescription, isError: true)
        }

        name = kp_part_name(p).map { String(cString: $0) } ?? ""
        modified = kp_part_modified(p) != 0 || othersModified
        undoLabel = kp_part_undo_label(p).map { String(cString: $0) }
        redoLabel = kp_part_redo_label(p).map { String(cString: $0) }
        unit = Int(kp_part_unit(p))
        unitCount = Int(kp_part_unit_count(p))
        bodyStyle = Int(kp_part_body_style(p))
        bodyStyleCount = Int(kp_part_body_style_count(p))
        entries = Self.decode(kp_part_entries_json(p))
        problems = Self.decode(kp_part_check_json(p))
        selection = selection.filter { kp_part_has(p, $0.type, $0.index) != 0 }
        readFields()
    }

    private func readFields() {
        draft = nil
        revision += 1

        guard let part else { return }

        let items = selection.map { $0.cItem }
        fields = items.withUnsafeBufferPointer { Self.decode(kp_part_fields_json(part.pointer, $0.baseAddress, Int32($0.count))) }
    }

    func title(of item: PickedItem) -> String {
        entries.first { $0.type == item.type && $0.index == item.index }?.title ?? ""
    }

    // MARK: Layers

    func isVisible(_ slot: LayerSlot) -> Bool { layerChoice[slot.name] ?? slot.defaultVisible }

    func setVisible(_ slot: LayerSlot, _ visible: Bool) { layerChoice[slot.name] = visible }

    var visibleSlots: Set<Int> {
        Set((board?.slots ?? []).filter { isVisible($0) }.map { $0.id })
    }

    /// Slots that can be switched on and off.
    var layerSlots: [LayerSlot] {
        (board?.slots ?? []).filter { $0.hasContent }
    }

    private var visibility: [UInt8] {
        (board?.slots ?? []).map { isVisible($0) ? 1 : 0 }
    }

    // MARK: Editing

    func show(_ text: String, isError: Bool = false) {
        counter += 1
        message = PartMessage(id: counter, text: text, isError: isError)
    }

    func clearMessage(_ id: Int) {
        if message?.id == id {
            message = nil
        }
    }

    /// Runs one edit on the selection and shows the part again; false when it was refused.
    @discardableResult
    private func edit(_ action: (OpaquePointer, UnsafePointer<kp_item>?, Int32, UnsafeMutablePointer<CChar>?, Int) -> Int32) -> Int32 {
        guard let part else { return 0 }

        let items = selection.map { $0.cItem }
        var error = [CChar](repeating: 0, count: 512)
        let result = items.withUnsafeBufferPointer { p in
            error.withUnsafeMutableBufferPointer { e in
                action(part.pointer, p.baseAddress, Int32(p.count), e.baseAddress, e.count)
            }
        }

        if result == 0 {
            let text = error.withUnsafeBufferPointer { $0.baseAddress.map { String(cString: $0) } ?? "" }

            if !text.isEmpty {
                show(text, isError: true)
            }
        } else {
            message = nil
        }

        return result
    }

    /// Remembers what is being typed, so that it is not lost when something else is tapped.
    func typing(_ key: String, _ value: String?) {
        if let value {
            draft = (key, value)
        } else if draft?.key == key {
            draft = nil
        }
    }

    /// Applies what was typed.
    func commitDraft() {
        guard let (key, value) = draft else { return }

        draft = nil
        set(key, value)
    }

    func set(_ key: String, _ value: String) {
        draft = nil
        let before = unitCount
        let result = edit { part, items, count, error, size in kp_part_set(part, items, count, key, value, error, size) }

        if result == 2 {
            selection = []
        }

        refresh()

        // a new unit is empty: go there to draw it
        if unitCount > before {
            setView(unit: unitCount, bodyStyle: bodyStyle)
        }

        if kind == .symbol, result != 0, key == "name" {
            symbolNames = Self.names(in: text())
        }
    }

    func undo() {
        commitDraft()

        guard let part, let label = undoLabel, kp_part_undo(part.pointer) != 0 else { return }

        afterHistory()
        show(String(localized: "Undone: \(label)"))
    }

    func redo() {
        commitDraft()

        guard let part, let label = redoLabel, kp_part_redo(part.pointer) != 0 else { return }

        afterHistory()
        show(String(localized: "Redone: \(label)"))
    }

    private func afterHistory() {
        toolPoints = []
        selection = []
        refresh()

        if kind == .symbol {
            symbolNames = Self.names(in: text())
        }
    }

    /// Counter-clockwise by 90 degrees.
    func rotate() {
        commitDraft()
        let c = centre()
        edit { part, items, count, error, size in kp_part_rotate(part, items, count, c.x, c.y, 90, error, size) }
        refresh()
    }

    func mirror(leftRight: Bool) {
        commitDraft()
        let c = centre()
        edit { part, items, count, error, size in kp_part_mirror(part, items, count, c.x, c.y, leftRight ? 1 : 0, error, size) }
        refresh()
    }

    func delete() {
        draft = nil
        let removed = selection

        if edit({ part, items, n, error, size in kp_part_delete(part, items, n, error, size) }) != 0 {
            selection = []
            refresh()
            show(String(localized: "\(removed.count) items deleted"))
        } else {
            refresh()
        }
    }

    /// Copies in columns and rows; the copies become the selection.
    func duplicate(columns: Int, rows: Int, dx: Double, dy: Double) {
        commitDraft()
        var made = [kp_item](repeating: kp_item(), count: 4096)
        let n = made.withUnsafeMutableBufferPointer { out in
            edit { part, items, count, error, size in
                kp_part_duplicate(part, items, count, Int32(columns), Int32(rows), dx, dy, out.baseAddress, Int32(out.count), error, size)
            }
        }

        if n > 0 {
            selection = made.prefix(Int(n)).map { PickedItem($0) }
        }

        refresh()
    }

    private func centre() -> SIMD2<Double> {
        guard let part else { return SIMD2(0, 0) }

        var x = 0.0
        var y = 0.0
        selection.map { $0.cItem }.withUnsafeBufferPointer {
            kp_part_centre(part.pointer, $0.baseAddress, Int32($0.count), grid, &x, &y)
        }
        return SIMD2(x, y)
    }

    // MARK: Selecting

    func select(_ items: [PickedItem], showing: Bool = false) {
        commitDraft()
        tool = nil
        toolPoints = []
        selection = items.filter { part != nil && kp_part_has(part!.pointer, $0.type, $0.index) != 0 }
        readFields()

        if showing {
            bringIntoView(selection)
        }
    }

    /// A tap in the list: adds or removes with "Select several items", otherwise selects.
    func tapEntry(_ item: PickedItem) {
        if selectSeveral {
            toggle(item)
        } else {
            select([item], showing: true)
        }
    }

    func isSelected(_ item: PickedItem) -> Bool {
        selection.contains { $0.type == item.type && $0.index == item.index }
    }

    private func toggle(_ item: PickedItem) {
        select(isSelected(item) ? selection.filter { $0.type != item.type || $0.index != item.index } : selection + [item])
    }

    func setSelectSeveral(_ on: Bool) {
        commitDraft()
        tool = nil
        toolPoints = []
        selectSeveral = on

        if !on, selection.count > 1 {
            selection = []
            readFields()
        }
    }

    func selectAll() {
        select(entries.map { $0.item })
    }

    private func bringIntoView(_ items: [PickedItem]) {
        var box: BoardBounds?

        for item in items {
            guard let b = board?.bounds(of: item, wholeNet: false) else { continue }

            box = box.map { BoardBounds(minX: min($0.minX, b.minX), minY: min($0.minY, b.minY),
                                        maxX: max($0.maxX, b.maxX), maxY: max($0.maxY, b.maxY)) } ?? b
        }

        if let box {
            counter += 1
            focus = FocusRequest(bounds: box, id: counter, reserveRight: false)
        }
    }

    var highlight: HighlightSpec? {
        selection.first.map { HighlightSpec(item: $0, wholeNet: false, others: Array(selection.dropFirst())) }
    }

    func fit() { fitToken += 1 }

    func setGrid(_ value: Double) {
        commitDraft()
        grid = value
        refresh()
    }

    func setView(unit: Int, bodyStyle: Int) {
        guard let part else { return }

        commitDraft()
        kp_part_set_view(part.pointer, Int32(unit), Int32(bodyStyle))
        selection = []
        toolPoints = []
        refresh()
    }

    /// Opens another symbol of the same file; what was changed so far stays in the file.
    func openSymbol(_ other: String) {
        commitDraft()

        guard kind == .symbol, other != name, let part else { return }

        let changed = othersModified || kp_part_modified(part.pointer) != 0

        do {
            let next = try PartHandle(PartEditRequest(kind: .symbol, text: text(), name: other))
            othersModified = changed
            self.part = next
            selection = []
            toolPoints = []
            tool = nil
            refresh()
            fitToken += 1
        } catch {
            show(error.localizedDescription, isError: true)
        }
    }

    // MARK: Drawing

    func setTool(_ next: PartTool?) {
        commitDraft()
        tool = next == tool ? nil : next
        toolPoints = []
        selectSeveral = false

        if tool != nil, !selection.isEmpty {
            selection = []
            readFields()
        }
    }

    private func onGrid(_ p: SIMD2<Double>) -> SIMD2<Double> {
        grid > 0 ? (p / grid).rounded(.toNearestOrAwayFromZero) * grid : p
    }

    var canFinishPolygon: Bool { tool == .poly && toolPoints.count >= 3 }

    func finishPolygon() {
        guard canFinishPolygon else { return }

        let points = toolPoints
        toolPoints = []
        add(.poly, points)
    }

    private func add(_ tool: PartTool, _ points: [SIMD2<Double>]) {
        guard let part else { return }

        let xy = points.flatMap { [$0.x, $0.y] }
        let text: String?

        switch tool {
        case .pad, .pin: text = nil
        case .text: text = String(localized: "Text")
        default: text = kind == .footprint ? layer : nil
        }

        var item = kp_item()
        var error = [CChar](repeating: 0, count: 512)
        let done = error.withUnsafeMutableBufferPointer { e in
            kp_part_add(part.pointer, tool.rawValue, xy, Int32(points.count), text, &item, e.baseAddress, e.count)
        }

        if done != 0 {
            selection = [PickedItem(item)]
            message = nil
        } else {
            show(error.withUnsafeBufferPointer { $0.baseAddress.map { String(cString: $0) } ?? "" }, isError: true)
        }

        refresh()
    }

    private func draw(_ tool: PartTool, at raw: SIMD2<Double>, tolerance: Double) {
        let p = onGrid(raw)
        let near = max(tolerance, grid * 0.5)

        if let last = toolPoints.last {
            // the same point again ends a chain of lines; the first corner closes a polygon
            if tool == .poly, toolPoints.count >= 3, simd_distance(raw, toolPoints[0]) <= near {
                finishPolygon()
                return
            }

            if simd_distance(p, last) < 1e-9 {
                if tool == .line {
                    toolPoints = []
                }

                return
            }
        }

        toolPoints.append(p)

        guard let needed = tool.points, toolPoints.count >= needed else { return }

        let points = toolPoints
        toolPoints = tool == .line ? [p] : []
        add(tool, points)
    }

    // MARK: Fingers

    private func hits(at point: SIMD2<Double>, tolerance: Double) -> [PickedItem] {
        guard let board, let part else { return [] }

        return board.pick(at: point, tolerance: tolerance, visible: visibility, hiddenKinds: 0, flipped: false)
            .filter { kp_part_has(part.pointer, $0.type, $0.index) != 0 }
    }

    func tap(at point: SIMD2<Double>, tolerance: Double) {
        commitDraft()

        if let tool {
            draw(tool, at: point, tolerance: tolerance)
            return
        }

        let found = hits(at: point, tolerance: tolerance)

        if selectSeveral {
            if let first = found.first {
                toggle(first)
            }

            return
        }

        // tapping the same place again goes to the item below
        if selection.count == 1, let at = found.firstIndex(where: { isSelected($0) }), found.count > 1 {
            select([found[(at + 1) % found.count]])
        } else {
            select(found.first.map { [$0] } ?? [])
        }
    }

    func dragBegin(at point: SIMD2<Double>, tolerance: Double) -> Bool {
        guard tool == nil else { return false }

        commitDraft()

        if hits(at: point, tolerance: tolerance).contains(where: { isSelected($0) }) {
            dragging = true
            return true
        }

        guard selectSeveral else { return false }

        dragging = false
        rectStart = point
        selectRect = SelectRect(start: point, end: point)
        return true
    }

    private func snapped(_ raw: SIMD2<Double>) -> SIMD2<Double> {
        guard let part else { return raw }

        var dx = raw.x
        var dy = raw.y
        selection.map { $0.cItem }.withUnsafeBufferPointer {
            kp_part_snap(part.pointer, $0.baseAddress, Int32($0.count), grid, &dx, &dy)
        }
        return SIMD2(dx, dy)
    }

    func dragSnap(_ raw: SIMD2<Double>) -> SIMD2<Double> {
        if dragging {
            return snapped(raw)
        }

        selectRect = SelectRect(start: rectStart, end: rectStart + raw)
        return SIMD2(0, 0)
    }

    func dragEnd(_ raw: SIMD2<Double>) {
        if dragging {
            dragging = false
            let d = snapped(raw)

            if simd_length(d) > 1e-9 {
                edit { part, items, count, error, size in kp_part_move(part, items, count, d.x, d.y, error, size) }
            }

            refresh()
            return
        }

        let rect = SelectRect(start: rectStart, end: rectStart + raw)
        selectRect = nil

        guard let board else { return }

        let found = board.pickRect(from: rect.start, to: rect.end, inside: rect.inside, visible: visibility, hiddenKinds: 0,
                                   flipped: false)
        select(selection + found.filter { !isSelected($0) })
    }

    // MARK: Saving

    /// A name that can be a file name.
    var fileName: String {
        name.replacingOccurrences(of: "/", with: "_").replacingOccurrences(of: ":", with: "_")
    }

    private func markSaved() {
        guard let part else { return }

        kp_part_mark_saved(part.pointer)
        othersModified = false
        modified = false
    }

    /// Writes over the file the part came from.
    @discardableResult
    func save() -> Bool {
        commitDraft()

        guard let fileURL else { return false }

        do {
            try FileWriter.write(text(), to: fileURL)
            markSaved()
            show(String(localized: "Saved: \(fileURL.lastPathComponent)"))
            return true
        } catch {
            show(String(localized: "Could not save: \(error.localizedDescription). Use \"Save as\" to save it somewhere else."), isError: true)
            return false
        }
    }

    func exportFinished(_ result: Result<URL, Error>) {
        switch result {
        case .success(let url):
            markSaved()
            show(String(localized: "Saved: \(url.lastPathComponent)"))
        case .failure(let error):
            show(error.localizedDescription, isError: true)
        }
    }

    /// The symbol alone, with everything it inherits; the footprint as it is.
    func ownText() -> Data {
        let all = text()

        guard kind == .symbol else { return all }

        return all.withUnsafeBytes { raw -> Data in
            guard let lib = kp_symlib_open(raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count, nil, 0) else { return all }

            defer { kp_symlib_free(lib) }

            for i in 0..<kp_symlib_count(lib) where String(cString: kp_symlib_name(lib, i)) == name {
                var length = 0

                guard let one = kp_symlib_symbol(lib, i, &length, nil, 0) else { return all }

                defer { kp_libpack_text_free(one) }
                return Data(bytes: one, count: length)
            }

            return all
        }
    }

    /// Adds the part to the project's own library; returns the files written.
    func install(library: String, folder: URL) throws -> [String] {
        commitDraft()
        let part = GeneratedLibraryText(name: fileName, text: ownText(), warnings: [])
        let written = try PartInstaller.install(footprint: kind == .footprint ? part : nil, symbol: kind == .symbol ? part : nil,
                                                library: library, folder: folder)

        // the copy in the project is the saved one, unless the part has a file of its own
        if fileURL == nil {
            markSaved()
        }

        return written
    }
}
