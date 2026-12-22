import SwiftUI
import UniformTypeIdentifiers

enum BoardSetupPage: Int, CaseIterable, Identifiable {
    case constraints
    case netClasses
    case sizes

    var id: Int { rawValue }
}

struct ProjectRulesError: LocalizedError {
    let message: String
    var errorDescription: String? { message }
}

/// Editing model over a `kp_rules` handle for the board's `.kicad_pro` file.
final class ProjectRulesModel: ObservableObject {
    struct PatternEntry: Identifiable, Equatable {
        let id: Int
        let pattern: String
        let netClass: String
    }

    struct ViaSize: Identifiable, Equatable {
        let id: Int
        var diameter: Double
        var drill: Double
    }

    struct DiffPairSize: Identifiable, Equatable {
        let id: Int
        var width: Double
        var gap: Double
        var viaGap: Double
    }

    private let handle: OpaquePointer
    let initialData: Data?
    @Published private(set) var revision = 0
    @Published private(set) var changed = false

    init?(json: Data?, seedPower: Bool = false) {
        let ptr: OpaquePointer?
        if let json, !json.isEmpty {
            ptr = json.withUnsafeBytes { buf in
                kp_rules_open(buf.baseAddress?.assumingMemoryBound(to: CChar.self), buf.count)
            }
        } else {
            ptr = kp_rules_open(nil, 0)
        }
        guard let ptr else { return nil }
        self.handle = ptr
        self.initialData = (json?.isEmpty == false) ? json : nil
        if seedPower && self.initialData == nil {
            var err = [CChar](repeating: 0, count: 512)
            _ = kp_rules_class_add(ptr, "Power", &err, err.count)
        }
    }

    deinit {
        kp_rules_free(handle)
    }

    private func callEdit(_ body: (UnsafeMutablePointer<CChar>, Int) -> Int32) throws {
        var buf = [CChar](repeating: 0, count: 512)
        if body(&buf, buf.count) == 0 {
            let msg = String(cString: buf)
            throw ProjectRulesError(message: msg.isEmpty ? String(localized: "The edit could not be made.") : msg)
        }
    }

    func text() -> Data {
        var length = 0
        guard let p = kp_rules_text(handle, &length) else { return Data() }
        return Data(bytes: p, count: length)
    }

    func rule(_ key: String) -> Double {
        kp_rules_get(handle, key)
    }

    func setRule(_ key: String, value: Double) throws {
        try callEdit { err, size in
            kp_rules_set(handle, key, value, err, size)
        }
        changed = true
        revision += 1
    }

    func classNames() -> [String] {
        let count = Int(kp_rules_class_count(handle))
        return (0..<count).map { i in
            kp_rules_class_name(handle, Int32(i)).map { String(cString: $0) } ?? ""
        }
    }

    func classValue(_ cls: Int, key: String) -> Double {
        kp_rules_class_get(handle, Int32(cls), key)
    }

    func setClassValue(_ cls: Int, key: String, value: Double) throws {
        try callEdit { err, size in
            kp_rules_class_set(handle, Int32(cls), key, value, err, size)
        }
        changed = true
        revision += 1
    }

    /// Updates both diameter and drill while keeping every step valid: if the new diameter is larger
    /// than the old drill set diameter first, else set drill first.
    func setClassDiameterAndDrill(_ cls: Int, diaKey: String, drillKey: String,
                                  diameter: Double, drill: Double) throws {
        let oldDia = kp_rules_class_get(handle, Int32(cls), diaKey)
        let oldDrill = kp_rules_class_get(handle, Int32(cls), drillKey)
        let diaFirst: Bool
        if diameter.isNaN {
            diaFirst = true
        } else if drill.isNaN {
            diaFirst = false
        } else if oldDrill.isNaN {
            diaFirst = true
        } else {
            diaFirst = diameter > oldDrill
        }

        if diaFirst {
            try callEdit { err, size in kp_rules_class_set(handle, Int32(cls), diaKey, diameter, err, size) }
            do {
                try callEdit { err, size in kp_rules_class_set(handle, Int32(cls), drillKey, drill, err, size) }
            } catch {
                var ignore = [CChar](repeating: 0, count: 64)
                _ = kp_rules_class_set(handle, Int32(cls), diaKey, oldDia, &ignore, ignore.count)
                throw error
            }
        } else {
            try callEdit { err, size in kp_rules_class_set(handle, Int32(cls), drillKey, drill, err, size) }
            do {
                try callEdit { err, size in kp_rules_class_set(handle, Int32(cls), diaKey, diameter, err, size) }
            } catch {
                var ignore = [CChar](repeating: 0, count: 64)
                _ = kp_rules_class_set(handle, Int32(cls), drillKey, oldDrill, &ignore, ignore.count)
                throw error
            }
        }
        changed = true
        revision += 1
    }

    func addClass(_ name: String) throws {
        try callEdit { err, size in kp_rules_class_add(handle, name, err, size) }
        changed = true
        revision += 1
    }

    func renameClass(_ cls: Int, to newName: String) throws {
        try callEdit { err, size in kp_rules_class_rename(handle, Int32(cls), newName, err, size) }
        changed = true
        revision += 1
    }

    func removeClass(_ cls: Int) throws {
        try callEdit { err, size in kp_rules_class_remove(handle, Int32(cls), err, size) }
        changed = true
        revision += 1
    }

    func patterns() -> [PatternEntry] {
        let count = Int(kp_rules_pattern_count(handle))
        var out: [PatternEntry] = []
        out.reserveCapacity(count)
        for i in 0..<count {
            var pat: UnsafePointer<CChar>?
            var cls: UnsafePointer<CChar>?
            if kp_rules_pattern_get(handle, Int32(i), &pat, &cls) != 0 {
                out.append(PatternEntry(
                    id: i,
                    pattern: pat.map { String(cString: $0) } ?? "",
                    netClass: cls.map { String(cString: $0) } ?? ""
                ))
            }
        }
        return out
    }

    func addPattern(_ pattern: String, netClass: String) throws {
        try callEdit { err, size in kp_rules_pattern_add(handle, pattern, netClass, err, size) }
        changed = true
        revision += 1
    }

    func removePattern(at index: Int) throws {
        try callEdit { err, size in kp_rules_pattern_remove(handle, Int32(index), err, size) }
        changed = true
        revision += 1
    }

    func trackWidths() -> [Double] {
        let count = Int(kp_rules_track_widths_get(handle, nil, 0))
        guard count > 0 else { return [] }
        var out = [Double](repeating: 0, count: count)
        _ = out.withUnsafeMutableBufferPointer { buf in
            kp_rules_track_widths_get(handle, buf.baseAddress, Int32(count))
        }
        return out
    }

    func setTrackWidths(_ widths: [Double]) throws {
        try callEdit { err, size in
            widths.withUnsafeBufferPointer { buf in
                kp_rules_track_widths_set(handle, buf.baseAddress, Int32(buf.count), err, size)
            }
        }
        changed = true
        revision += 1
    }

    func viaSizes() -> [ViaSize] {
        let count = Int(kp_rules_via_sizes_get(handle, nil, nil, 0))
        guard count > 0 else { return [] }
        var dias = [Double](repeating: 0, count: count)
        var drills = [Double](repeating: 0, count: count)
        _ = dias.withUnsafeMutableBufferPointer { dBuf in
            drills.withUnsafeMutableBufferPointer { hBuf in
                kp_rules_via_sizes_get(handle, dBuf.baseAddress, hBuf.baseAddress, Int32(count))
            }
        }
        return (0..<count).map { ViaSize(id: $0, diameter: dias[$0], drill: drills[$0]) }
    }

    func setViaSizes(_ sizes: [ViaSize]) throws {
        let dias = sizes.map(\.diameter)
        let drills = sizes.map(\.drill)
        try callEdit { err, size in
            dias.withUnsafeBufferPointer { dBuf in
                drills.withUnsafeBufferPointer { hBuf in
                    kp_rules_via_sizes_set(handle, dBuf.baseAddress, hBuf.baseAddress, Int32(sizes.count), err, size)
                }
            }
        }
        changed = true
        revision += 1
    }

    func diffPairSizes() -> [DiffPairSize] {
        let count = Int(kp_rules_diff_pair_sizes_get(handle, nil, nil, nil, 0))
        guard count > 0 else { return [] }
        var widths = [Double](repeating: 0, count: count)
        var gaps = [Double](repeating: 0, count: count)
        var viaGaps = [Double](repeating: 0, count: count)
        _ = widths.withUnsafeMutableBufferPointer { wBuf in
            gaps.withUnsafeMutableBufferPointer { gBuf in
                viaGaps.withUnsafeMutableBufferPointer { vBuf in
                    kp_rules_diff_pair_sizes_get(handle, wBuf.baseAddress, gBuf.baseAddress, vBuf.baseAddress, Int32(count))
                }
            }
        }
        return (0..<count).map { DiffPairSize(id: $0, width: widths[$0], gap: gaps[$0], viaGap: viaGaps[$0]) }
    }

    func setDiffPairSizes(_ sizes: [DiffPairSize]) throws {
        let widths = sizes.map(\.width)
        let gaps = sizes.map(\.gap)
        let viaGaps = sizes.map(\.viaGap)
        try callEdit { err, size in
            widths.withUnsafeBufferPointer { wBuf in
                gaps.withUnsafeBufferPointer { gBuf in
                    viaGaps.withUnsafeBufferPointer { vBuf in
                        kp_rules_diff_pair_sizes_set(handle, wBuf.baseAddress, gBuf.baseAddress, vBuf.baseAddress,
                                                     Int32(sizes.count), err, size)
                    }
                }
            }
        }
        changed = true
        revision += 1
    }

    func markSaved() {
        changed = false
    }
}

/// A `.kicad_pro` document for the file exporter when the board was opened without its folder.
struct ProjectRulesFile: FileDocument {
    static let fileType = UTType(filenameExtension: "kicad_pro", conformingTo: .json) ?? .plainText
    static var readableContentTypes: [UTType] { [fileType] }
    static var writableContentTypes: [UTType] { [fileType] }

    var data: Data

    init(data: Data) {
        self.data = data
    }

    init(configuration: ReadConfiguration) throws {
        data = configuration.file.regularFileContents ?? Data()
    }

    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        FileWrapper(regularFileWithContents: data)
    }
}

private struct ConstraintFieldSpec: Identifiable {
    let key: String
    let label: String
    let isInt: Bool

    var id: String { key }

    init(_ key: String, _ label: String, isInt: Bool = false) {
        self.key = key
        self.label = label
        self.isInt = isInt
    }
}

private struct ConstraintGroupSpec: Identifiable {
    let title: String
    let fields: [ConstraintFieldSpec]

    var id: String { fields.first?.key ?? "" }
}

private let constraintGroups: [ConstraintGroupSpec] = [
    ConstraintGroupSpec(title: String(localized: "Copper"), fields: [
        ConstraintFieldSpec("min_clearance", String(localized: "Min clearance")),
        ConstraintFieldSpec("min_track_width", String(localized: "Min track width")),
        ConstraintFieldSpec("min_connection", String(localized: "Min connection width")),
        ConstraintFieldSpec("min_copper_edge_clearance", String(localized: "Copper to edge")),
    ]),
    ConstraintGroupSpec(title: String(localized: "Holes"), fields: [
        ConstraintFieldSpec("min_through_hole_diameter", String(localized: "Min through hole")),
        ConstraintFieldSpec("min_hole_clearance", String(localized: "Hole clearance")),
        ConstraintFieldSpec("min_hole_to_hole", String(localized: "Hole to hole")),
    ]),
    ConstraintGroupSpec(title: String(localized: "Vias"), fields: [
        ConstraintFieldSpec("min_via_diameter", String(localized: "Min via diameter")),
        ConstraintFieldSpec("min_via_annular_width", String(localized: "Min annular width")),
        ConstraintFieldSpec("min_microvia_diameter", String(localized: "Min microvia diameter")),
        ConstraintFieldSpec("min_microvia_drill", String(localized: "Min microvia drill")),
    ]),
    ConstraintGroupSpec(title: String(localized: "Silkscreen"), fields: [
        ConstraintFieldSpec("min_silk_clearance", String(localized: "Silkscreen clearance")),
        ConstraintFieldSpec("min_text_height", String(localized: "Min text height")),
        ConstraintFieldSpec("min_text_thickness", String(localized: "Min text thickness")),
    ]),
    ConstraintGroupSpec(title: String(localized: "Other"), fields: [
        ConstraintFieldSpec("min_resolved_spokes", String(localized: "Min spokes"), isInt: true),
        ConstraintFieldSpec("min_groove_width", String(localized: "Min groove width")),
        ConstraintFieldSpec("solder_mask_to_copper_clearance", String(localized: "Solder mask to copper")),
    ]),
]

private let allConstraintSpecs: [ConstraintFieldSpec] = constraintGroups.flatMap(\.fields)

private struct ClassFieldSpec: Identifiable {
    let key: String
    let label: String

    var id: String { key }

    init(_ key: String, _ label: String) {
        self.key = key
        self.label = label
    }
}

private let classFieldSpecs: [ClassFieldSpec] = [
    ClassFieldSpec("clearance", String(localized: "Clearance")),
    ClassFieldSpec("track_width", String(localized: "Track width")),
    ClassFieldSpec("via_diameter", String(localized: "Via diameter")),
    ClassFieldSpec("via_drill", String(localized: "Via drill")),
    ClassFieldSpec("microvia_diameter", String(localized: "Microvia diameter")),
    ClassFieldSpec("microvia_drill", String(localized: "Microvia drill")),
    ClassFieldSpec("diff_pair_width", String(localized: "Pair width")),
    ClassFieldSpec("diff_pair_gap", String(localized: "Pair gap")),
    ClassFieldSpec("diff_pair_via_gap", String(localized: "Pair via gap")),
]

private func formatRuleValue(_ v: Double, isInt: Bool = false) -> String {
    guard v.isFinite else { return "" }
    return isInt ? String(Int(v.rounded())) : formatMillimetres(v)
}

private func parseRuleNumber(_ text: String, isInt: Bool = false) -> Double? {
    let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
    guard !trimmed.isEmpty else { return nil }
    if isInt {
        guard let n = Int(trimmed) else { return nil }
        return Double(n)
    }
    guard let v = Double(trimmed.replacingOccurrences(of: ",", with: ".")), v.isFinite else { return nil }
    return v
}

/// Sheet for editing the board's `.kicad_pro` design rules, net classes and pre-defined sizes.
struct BoardSetupSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @State private var model: ProjectRulesModel?

    var body: some View {
        NavigationStack {
            Group {
                if let model {
                    BoardSetupContent(model: model, initialPage: store.boardSetupPage, onDismiss: { dismiss() })
                } else {
                    Text("The project file could not be opened.")
                        .foregroundStyle(.secondary)
                        .padding()
                        .navigationTitle("Board setup")
                        .toolbar {
                            ToolbarItem(placement: .cancellationAction) {
                                Button("Close") { dismiss() }
                            }
                        }
                }
            }
        }
        .onAppear {
            if model == nil {
                model = store.projectRulesModel()
            }
        }
    }
}

private struct BoardSetupContent: View {
    @EnvironmentObject private var store: BoardStore
    @ObservedObject var model: ProjectRulesModel
    let onDismiss: () -> Void

    @State private var page: BoardSetupPage
    @State private var constraintTexts: [String: String] = [:]
    @State private var constraintLoaded: [String: String] = [:]
    @State private var constraintErrors: [String: String] = [:]
    @State private var constraintsReady = false
    @State private var showDiscardAlert = false
    @State private var exportFile: ProjectRulesFile?
    @State private var showExporter = false
    @FocusState private var focusedConstraint: String?

    init(model: ProjectRulesModel, initialPage: BoardSetupPage, onDismiss: @escaping () -> Void) {
        self.model = model
        self.onDismiss = onDismiss
        _page = State(initialValue: initialPage)
    }

    private var hasPendingConstraints: Bool {
        allConstraintSpecs.contains { (constraintTexts[$0.key] ?? "") != (constraintLoaded[$0.key] ?? "") }
    }

    private var hasChanges: Bool {
        model.changed || hasPendingConstraints
    }

    var body: some View {
        VStack(spacing: 0) {
            Picker("", selection: $page) {
                Text("Constraints").tag(BoardSetupPage.constraints)
                Text("Net classes").tag(BoardSetupPage.netClasses)
                Text("Sizes").tag(BoardSetupPage.sizes)
            }
            .pickerStyle(.segmented)
            .padding(.horizontal)
            .padding(.vertical, 8)

            switch page {
            case .constraints:
                constraintsForm
            case .netClasses:
                NetClassesPageView(model: model, onExport: triggerExport)
            case .sizes:
                PredefinedSizesPageView(model: model, onExport: triggerExport)
            }
        }
        .navigationTitle("Board setup")
        .navigationBarTitleDisplayMode(.inline)
        .interactiveDismissDisabled(hasChanges)
        .toolbar {
            ToolbarItem(placement: .cancellationAction) {
                Button("Cancel") {
                    if hasChanges {
                        showDiscardAlert = true
                    } else {
                        onDismiss()
                    }
                }
            }

            ToolbarItem(placement: .confirmationAction) {
                if store.canSaveProjectRules {
                    Button("Save") {
                        saveNow()
                    }
                    .disabled(!hasChanges)
                } else {
                    Button("Export") {
                        triggerExport()
                    }
                }
            }
        }
        .alert("You have unsaved changes", isPresented: $showDiscardAlert) {
            Button("Discard", role: .destructive) {
                onDismiss()
            }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("Discard your changes to board setup?")
        }
        .fileExporter(isPresented: $showExporter, document: exportFile,
                      contentType: ProjectRulesFile.fileType,
                      defaultFilename: store.projectRulesFileName) { result in
            if case .success = result {
                model.markSaved()
            }
        }
        .onAppear {
            loadConstraintsIfNeeded()
        }
        .onChange(of: focusedConstraint) { _ in
            _ = commitDirtyConstraints(excluding: focusedConstraint)
        }
        .onChange(of: page) { newPage in
            if newPage != .constraints {
                focusedConstraint = nil
                _ = commitAllConstraints()
            }
        }
    }

    private var constraintsForm: some View {
        Form {
            ForEach(constraintGroups) { group in
                Section(group.title) {
                    ForEach(group.fields) { spec in
                        VStack(alignment: .leading, spacing: 4) {
                            HStack {
                                Text(spec.label)
                                TextField("", text: constraintBinding(for: spec.key),
                                          prompt: Text(verbatim: formatRuleValue(kp_rules_default(spec.key), isInt: spec.isInt)))
                                    .keyboardType(spec.isInt ? .numberPad : .decimalPad)
                                    .multilineTextAlignment(.trailing)
                                    .foregroundStyle(constraintErrors[spec.key] != nil ? Color.red : Color.primary)
                                    .focused($focusedConstraint, equals: spec.key)
                                    .onSubmit {
                                        _ = commitConstraint(spec)
                                    }
                                if !spec.isInt {
                                    Text(verbatim: "mm")
                                        .foregroundStyle(.secondary)
                                }
                            }
                            if let err = constraintErrors[spec.key] {
                                Text(err)
                                    .font(.caption)
                                    .foregroundStyle(.red)
                            }
                        }
                    }
                }
            }

            if !store.canSaveProjectRules {
                exportOnlySection(fileName: store.projectRulesFileName, onExport: triggerExport)
            }
        }
    }

    private func constraintBinding(for key: String) -> Binding<String> {
        Binding(
            get: { constraintTexts[key] ?? "" },
            set: { newVal in
                constraintTexts[key] = newVal
                constraintErrors[key] = nil
            }
        )
    }

    private func loadConstraintsIfNeeded() {
        guard !constraintsReady else { return }
        constraintsReady = true
        for spec in allConstraintSpecs {
            let formatted = formatRuleValue(model.rule(spec.key), isInt: spec.isInt)
            constraintTexts[spec.key] = formatted
            constraintLoaded[spec.key] = formatted
        }
    }

    @discardableResult
    private func commitConstraint(_ spec: ConstraintFieldSpec) -> Bool {
        let current = constraintTexts[spec.key] ?? ""
        let loaded = constraintLoaded[spec.key] ?? ""
        if current == loaded {
            constraintErrors[spec.key] = nil
            return true
        }
        guard let parsed = parseRuleNumber(current, isInt: spec.isInt) else {
            let oldText = formatRuleValue(model.rule(spec.key), isInt: spec.isInt)
            constraintTexts[spec.key] = oldText
            constraintLoaded[spec.key] = oldText
            constraintErrors[spec.key] = String(localized: "Enter a valid number")
            return false
        }
        do {
            try model.setRule(spec.key, value: parsed)
            let saved = formatRuleValue(model.rule(spec.key), isInt: spec.isInt)
            constraintTexts[spec.key] = saved
            constraintLoaded[spec.key] = saved
            constraintErrors[spec.key] = nil
            return true
        } catch {
            let oldText = formatRuleValue(model.rule(spec.key), isInt: spec.isInt)
            constraintTexts[spec.key] = oldText
            constraintLoaded[spec.key] = oldText
            constraintErrors[spec.key] = error.localizedDescription
            return false
        }
    }

    private func commitDirtyConstraints(excluding key: String?) -> Bool {
        var ok = true
        for spec in allConstraintSpecs where spec.key != key {
            if !commitConstraint(spec) {
                ok = false
            }
        }
        return ok
    }

    private func commitAllConstraints() -> Bool {
        commitDirtyConstraints(excluding: nil)
    }

    private func saveNow() {
        focusedConstraint = nil
        guard commitAllConstraints() else { return }
        if store.saveProjectRules(model.text(), initial: model.initialData) {
            model.markSaved()
            onDismiss()
        }
    }

    private func triggerExport() {
        focusedConstraint = nil
        guard commitAllConstraints() else { return }
        exportFile = ProjectRulesFile(data: model.text())
        showExporter = true
    }
}

private struct NetClassesPageView: View {
    @EnvironmentObject private var store: BoardStore
    @ObservedObject var model: ProjectRulesModel
    let onExport: () -> Void

    @State private var showAddSheet = false
    @State private var renameTarget: (index: Int, name: String)?
    @State private var deleteTarget: (index: Int, name: String)?

    private var classes: [String] {
        _ = model.revision
        return model.classNames()
    }

    private var orderedIndices: [Int] {
        let names = classes
        return names.indices.sorted { a, b in
            let ka = names[a] == "Default" ? 0 : 1
            let kb = names[b] == "Default" ? 0 : 1
            return ka != kb ? ka < kb : a < b
        }
    }

    var body: some View {
        let names = classes
        let patterns = model.patterns()

        Form {
            Section {
                ForEach(orderedIndices, id: \.self) { idx in
                    let name = names[idx]
                    let isDefault = name == "Default"
                    NavigationLink {
                        NetClassDetailView(model: model, classIndex: idx)
                    } label: {
                        HStack {
                            Text(verbatim: name)
                            Spacer()
                            Text(verbatim: classSummary(idx: idx, name: name, patterns: patterns))
                                .font(.callout)
                                .foregroundStyle(.secondary)
                                .monospacedDigit()
                        }
                    }
                    .swipeActions(edge: .trailing, allowsFullSwipe: false) {
                        if !isDefault {
                            Button(role: .destructive) {
                                deleteTarget = (idx, name)
                            } label: {
                                Label("Delete", systemImage: "trash")
                            }

                            Button {
                                renameTarget = (idx, name)
                            } label: {
                                Label("Rename", systemImage: "pencil")
                            }
                            .tint(.blue)
                        }
                    }
                }

                Button {
                    showAddSheet = true
                } label: {
                    Label("Add net class", systemImage: "plus")
                }
            } header: {
                Text("Net classes")
            }

            if !store.canSaveProjectRules {
                exportOnlySection(fileName: store.projectRulesFileName, onExport: onExport)
            }
        }
        .sheet(isPresented: $showAddSheet) {
            ClassNameSheet(title: "Add net class", initialName: "", confirmTitle: "Add") { newName in
                try model.addClass(newName)
            }
        }
        .sheet(isPresented: Binding(get: { renameTarget != nil }, set: { if !$0 { renameTarget = nil } })) {
            if let target = renameTarget {
                ClassNameSheet(title: "Rename net class", initialName: target.name, confirmTitle: "Rename") { newName in
                    try model.renameClass(target.index, to: newName)
                }
            }
        }
        .alert("Delete: \(deleteTarget?.name ?? "")",
               isPresented: Binding(get: { deleteTarget != nil }, set: { if !$0 { deleteTarget = nil } })) {
            Button("Delete", role: .destructive) {
                if let target = deleteTarget {
                    do {
                        try model.removeClass(target.index)
                    } catch {
                        store.showErrorToast(error.localizedDescription)
                    }
                }
                deleteTarget = nil
            }
            Button("Cancel", role: .cancel) {
                deleteTarget = nil
            }
        } message: {
            Text("Delete this net class and its net patterns?")
        }
    }

    private func classSummary(idx: Int, name: String, patterns: [ProjectRulesModel.PatternEntry]) -> String {
        var parts: [String] = []
        let cl = model.classValue(idx, key: "clearance")
        let tw = model.classValue(idx, key: "track_width")
        if cl.isFinite { parts.append("\(formatMillimetres(cl)) mm") }
        if tw.isFinite { parts.append("\(formatMillimetres(tw)) mm") }
        let patCount = patterns.filter { $0.netClass == name }.count
        if patCount > 0 { parts.append(String(patCount)) }
        return parts.joined(separator: " · ")
    }
}

private struct NetClassDetailView: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @ObservedObject var model: ProjectRulesModel
    let classIndex: Int

    @State private var texts: [String: String] = [:]
    @State private var loaded: [String: String] = [:]
    @State private var errors: [String: String] = [:]
    @State private var initialized = false
    @State private var newPattern = ""
    @State private var patternError: String?
    @State private var showRename = false
    @State private var showDelete = false
    @FocusState private var focusedKey: String?

    private var className: String {
        _ = model.revision
        let names = model.classNames()
        return names.indices.contains(classIndex) ? names[classIndex] : ""
    }

    private var isDefault: Bool { className == "Default" }

    private var hasDirtyFields: Bool {
        classFieldSpecs.contains { (texts[$0.key] ?? "") != (loaded[$0.key] ?? "") }
    }

    var body: some View {
        let name = className
        let classPatterns = model.patterns().filter { $0.netClass == name }

        Form {
            Section {
                ForEach(classFieldSpecs) { spec in
                    VStack(alignment: .leading, spacing: 4) {
                        HStack {
                            Text(spec.label)
                            TextField("", text: fieldBinding(for: spec.key))
                                .keyboardType(.decimalPad)
                                .multilineTextAlignment(.trailing)
                                .foregroundStyle(errors[spec.key] != nil ? Color.red : Color.primary)
                                .focused($focusedKey, equals: spec.key)
                                .onSubmit {
                                    commitFieldOrPair(spec.key)
                                }
                            Text(verbatim: "mm")
                                .foregroundStyle(.secondary)
                        }
                        if let err = errors[spec.key] {
                            Text(err)
                                .font(.caption)
                                .foregroundStyle(.red)
                        }
                    }
                }
            } footer: {
                if !isDefault {
                    Text("Leave a field empty to use the value from Default.")
                }
            }

            Section("Net patterns") {
                ForEach(classPatterns) { pat in
                    HStack {
                        Text(verbatim: pat.pattern)
                        Spacer()
                        Button(role: .destructive) {
                            do {
                                try model.removePattern(at: pat.id)
                                patternError = nil
                            } catch {
                                store.showErrorToast(error.localizedDescription)
                            }
                        } label: {
                            Image(systemName: "trash")
                        }
                        .buttonStyle(.borderless)
                    }
                }

                VStack(alignment: .leading, spacing: 4) {
                    HStack {
                        TextField("", text: $newPattern, prompt: Text(verbatim: "/VCC*"))
                            .autocorrectionDisabled()
                            .textInputAutocapitalization(.never)
                            .onSubmit { addPattern() }
                        Button("Add") { addPattern() }
                            .disabled(newPattern.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
                    }
                    if let patternError {
                        Text(patternError)
                            .font(.caption)
                            .foregroundStyle(.red)
                    }
                }
            }

            if !isDefault {
                Section {
                    Button("Rename net class") {
                        showRename = true
                    }
                    Button("Delete", role: .destructive) {
                        showDelete = true
                    }
                }
            }
        }
        .navigationTitle(name)
        .navigationBarTitleDisplayMode(.inline)
        .toolbar {
            if hasDirtyFields {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Apply") {
                        focusedKey = nil
                        _ = commitAllFields(toastOnError: false)
                    }
                }
            }
        }
        .onAppear {
            loadIfNeeded()
        }
        .onChange(of: focusedKey) { newFocus in
            // Commit unpaired fields when focus leaves them; leave via/microvia pairs for submit/apply/disappear.
            for key in ["clearance", "track_width", "diff_pair_width", "diff_pair_gap", "diff_pair_via_gap"]
                where key != newFocus {
                _ = commitSingleField(key)
            }
        }
        .onDisappear {
            _ = commitAllFields(toastOnError: true)
        }
        .sheet(isPresented: $showRename) {
            ClassNameSheet(title: "Rename net class", initialName: name, confirmTitle: "Rename") { renamed in
                try model.renameClass(classIndex, to: renamed)
            }
        }
        .alert("Delete: \(name)", isPresented: $showDelete) {
            Button("Delete", role: .destructive) {
                do {
                    try model.removeClass(classIndex)
                    dismiss()
                } catch {
                    store.showErrorToast(error.localizedDescription)
                }
            }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("Delete this net class and its net patterns?")
        }
    }

    private func fieldBinding(for key: String) -> Binding<String> {
        Binding(
            get: { texts[key] ?? "" },
            set: { newVal in
                texts[key] = newVal
                errors[key] = nil
            }
        )
    }

    private func loadIfNeeded() {
        guard !initialized else { return }
        initialized = true
        for spec in classFieldSpecs {
            let formatted = formatRuleValue(model.classValue(classIndex, key: spec.key))
            texts[spec.key] = formatted
            loaded[spec.key] = formatted
        }
    }

    private func commitFieldOrPair(_ key: String) {
        switch key {
        case "via_diameter", "via_drill":
            _ = commitPair(diaKey: "via_diameter", drillKey: "via_drill", toastOnError: false)
        case "microvia_diameter", "microvia_drill":
            _ = commitPair(diaKey: "microvia_diameter", drillKey: "microvia_drill", toastOnError: false)
        default:
            _ = commitSingleField(key)
        }
    }

    @discardableResult
    private func commitSingleField(_ key: String, toastOnError: Bool = false) -> Bool {
        let current = texts[key] ?? ""
        let initial = loaded[key] ?? ""
        if current == initial {
            errors[key] = nil
            return true
        }
        let trimmed = current.trimmingCharacters(in: .whitespacesAndNewlines)
        let value: Double
        if trimmed.isEmpty {
            value = .nan
        } else if let parsed = parseRuleNumber(trimmed) {
            value = parsed
        } else {
            let oldText = formatRuleValue(model.classValue(classIndex, key: key))
            texts[key] = oldText
            loaded[key] = oldText
            let msg = String(localized: "Enter a valid number")
            errors[key] = msg
            if toastOnError { store.showErrorToast(msg) }
            return false
        }

        do {
            try model.setClassValue(classIndex, key: key, value: value)
            let saved = formatRuleValue(model.classValue(classIndex, key: key))
            texts[key] = saved
            loaded[key] = saved
            errors[key] = nil
            return true
        } catch {
            let oldText = formatRuleValue(model.classValue(classIndex, key: key))
            texts[key] = oldText
            loaded[key] = oldText
            errors[key] = error.localizedDescription
            if toastOnError { store.showErrorToast(error.localizedDescription) }
            return false
        }
    }

    @discardableResult
    private func commitPair(diaKey: String, drillKey: String, toastOnError: Bool) -> Bool {
        let diaDirty = (texts[diaKey] ?? "") != (loaded[diaKey] ?? "")
        let drillDirty = (texts[drillKey] ?? "") != (loaded[drillKey] ?? "")
        if !diaDirty && !drillDirty {
            errors[diaKey] = nil
            errors[drillKey] = nil
            return true
        }
        if diaDirty && !drillDirty {
            return commitSingleField(diaKey, toastOnError: toastOnError)
        }
        if !diaDirty && drillDirty {
            return commitSingleField(drillKey, toastOnError: toastOnError)
        }

        let diaTrimmed = (texts[diaKey] ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        let drillTrimmed = (texts[drillKey] ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        let newDia: Double? = diaTrimmed.isEmpty ? .nan : parseRuleNumber(diaTrimmed)
        let newDrill: Double? = drillTrimmed.isEmpty ? .nan : parseRuleNumber(drillTrimmed)

        guard let newDia, let newDrill else {
            let oldDia = formatRuleValue(model.classValue(classIndex, key: diaKey))
            let oldDrill = formatRuleValue(model.classValue(classIndex, key: drillKey))
            texts[diaKey] = oldDia
            loaded[diaKey] = oldDia
            texts[drillKey] = oldDrill
            loaded[drillKey] = oldDrill
            let msg = String(localized: "Enter a valid number")
            if newDia == nil { errors[diaKey] = msg }
            if newDrill == nil { errors[drillKey] = msg }
            if toastOnError { store.showErrorToast(msg) }
            return false
        }

        do {
            try model.setClassDiameterAndDrill(classIndex, diaKey: diaKey, drillKey: drillKey,
                                               diameter: newDia, drill: newDrill)
            let savedDia = formatRuleValue(model.classValue(classIndex, key: diaKey))
            let savedDrill = formatRuleValue(model.classValue(classIndex, key: drillKey))
            texts[diaKey] = savedDia
            loaded[diaKey] = savedDia
            texts[drillKey] = savedDrill
            loaded[drillKey] = savedDrill
            errors[diaKey] = nil
            errors[drillKey] = nil
            return true
        } catch {
            let oldDia = formatRuleValue(model.classValue(classIndex, key: diaKey))
            let oldDrill = formatRuleValue(model.classValue(classIndex, key: drillKey))
            texts[diaKey] = oldDia
            loaded[diaKey] = oldDia
            texts[drillKey] = oldDrill
            loaded[drillKey] = oldDrill
            errors[drillKey] = error.localizedDescription
            if toastOnError { store.showErrorToast(error.localizedDescription) }
            return false
        }
    }

    @discardableResult
    private func commitAllFields(toastOnError: Bool) -> Bool {
        guard model.classNames().indices.contains(classIndex) else { return true }
        var ok = true
        for key in ["clearance", "track_width", "diff_pair_width", "diff_pair_gap", "diff_pair_via_gap"] {
            if !commitSingleField(key, toastOnError: toastOnError) { ok = false }
        }
        if !commitPair(diaKey: "via_diameter", drillKey: "via_drill", toastOnError: toastOnError) { ok = false }
        if !commitPair(diaKey: "microvia_diameter", drillKey: "microvia_drill", toastOnError: toastOnError) { ok = false }
        return ok
    }

    private func addPattern() {
        let trimmed = newPattern.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        do {
            try model.addPattern(trimmed, netClass: className)
            newPattern = ""
            patternError = nil
        } catch {
            patternError = error.localizedDescription
        }
    }
}

private struct PredefinedSizesPageView: View {
    @EnvironmentObject private var store: BoardStore
    @ObservedObject var model: ProjectRulesModel
    let onExport: () -> Void

    private enum EditTarget: Identifiable {
        case track(index: Int?)
        case via(index: Int?)
        case diffPair(index: Int?)

        var id: String {
            switch self {
            case .track(let i): return "t_\(i ?? -1)"
            case .via(let i): return "v_\(i ?? -1)"
            case .diffPair(let i): return "p_\(i ?? -1)"
            }
        }
    }

    @State private var editTarget: EditTarget?

    var body: some View {
        let _ = model.revision
        let tracks = model.trackWidths()
        let vias = model.viaSizes()
        let pairs = model.diffPairSizes()

        Form {
            Section("Track widths") {
                ForEach(Array(tracks.enumerated()), id: \.offset) { idx, width in
                    HStack {
                        Button {
                            editTarget = .track(index: idx)
                        } label: {
                            Text(verbatim: "\(formatMillimetres(width)) mm")
                                .foregroundStyle(.primary)
                                .monospacedDigit()
                                .frame(maxWidth: .infinity, alignment: .leading)
                                .contentShape(Rectangle())
                        }
                        .buttonStyle(.plain)

                        Button(role: .destructive) {
                            var next = tracks
                            next.remove(at: idx)
                            do {
                                try model.setTrackWidths(next)
                            } catch {
                                store.showErrorToast(error.localizedDescription)
                            }
                        } label: {
                            Image(systemName: "trash")
                        }
                        .buttonStyle(.borderless)
                    }
                }

                Button {
                    editTarget = .track(index: nil)
                } label: {
                    Label("Add track width", systemImage: "plus")
                }
            }

            Section("Via sizes") {
                ForEach(vias) { via in
                    HStack {
                        Button {
                            editTarget = .via(index: via.id)
                        } label: {
                            Text(verbatim: "\(formatMillimetres(via.diameter)) / \(formatMillimetres(via.drill)) mm")
                                .foregroundStyle(.primary)
                                .monospacedDigit()
                                .frame(maxWidth: .infinity, alignment: .leading)
                                .contentShape(Rectangle())
                        }
                        .buttonStyle(.plain)

                        Button(role: .destructive) {
                            var next = vias
                            next.remove(at: via.id)
                            do {
                                try model.setViaSizes(next)
                            } catch {
                                store.showErrorToast(error.localizedDescription)
                            }
                        } label: {
                            Image(systemName: "trash")
                        }
                        .buttonStyle(.borderless)
                    }
                }

                Button {
                    editTarget = .via(index: nil)
                } label: {
                    Label("Add via size", systemImage: "plus")
                }
            }

            Section("Differential pair sizes") {
                ForEach(pairs) { pair in
                    HStack {
                        Button {
                            editTarget = .diffPair(index: pair.id)
                        } label: {
                            Text(verbatim: "\(formatMillimetres(pair.width)) / \(formatMillimetres(pair.gap)) / \(formatMillimetres(pair.viaGap)) mm")
                                .foregroundStyle(.primary)
                                .monospacedDigit()
                                .frame(maxWidth: .infinity, alignment: .leading)
                                .contentShape(Rectangle())
                        }
                        .buttonStyle(.plain)

                        Button(role: .destructive) {
                            var next = pairs
                            next.remove(at: pair.id)
                            do {
                                try model.setDiffPairSizes(next)
                            } catch {
                                store.showErrorToast(error.localizedDescription)
                            }
                        } label: {
                            Image(systemName: "trash")
                        }
                        .buttonStyle(.borderless)
                    }
                }

                Button {
                    editTarget = .diffPair(index: nil)
                } label: {
                    Label("Add differential pair size", systemImage: "plus")
                }
            }

            if !store.canSaveProjectRules {
                exportOnlySection(fileName: store.projectRulesFileName, onExport: onExport)
            }
        }
        .sheet(item: $editTarget) { target in
            switch target {
            case .track(let idx):
                TrackWidthEditSheet(
                    title: idx == nil ? "Add track width" : "Track width",
                    initial: idx.flatMap { tracks.indices.contains($0) ? tracks[$0] : nil }
                ) { width in
                    var next = tracks
                    if let idx, next.indices.contains(idx) {
                        next[idx] = width
                    } else {
                        next.append(width)
                    }
                    try model.setTrackWidths(next)
                }

            case .via(let idx):
                ViaSizeEditSheet(
                    title: idx == nil ? "Add via size" : "Via size",
                    initial: idx.flatMap { vias.indices.contains($0) ? vias[$0] : nil }
                ) { dia, drill in
                    var next = vias
                    let entry = ProjectRulesModel.ViaSize(id: idx ?? next.count, diameter: dia, drill: drill)
                    if let idx, next.indices.contains(idx) {
                        next[idx] = entry
                    } else {
                        next.append(entry)
                    }
                    try model.setViaSizes(next)
                }

            case .diffPair(let idx):
                DiffPairSizeEditSheet(
                    title: idx == nil ? "Add differential pair size" : "Differential pair size",
                    initial: idx.flatMap { pairs.indices.contains($0) ? pairs[$0] : nil }
                ) { w, g, vg in
                    var next = pairs
                    let entry = ProjectRulesModel.DiffPairSize(id: idx ?? next.count, width: w, gap: g, viaGap: vg)
                    if let idx, next.indices.contains(idx) {
                        next[idx] = entry
                    } else {
                        next.append(entry)
                    }
                    try model.setDiffPairSizes(next)
                }
            }
        }
    }
}

private struct ClassNameSheet: View {
    @Environment(\.dismiss) private var dismiss
    let title: LocalizedStringKey
    let confirmTitle: LocalizedStringKey
    let onCommit: (String) throws -> Void

    @State private var name: String
    @State private var errorMessage: String?

    init(title: LocalizedStringKey, initialName: String, confirmTitle: LocalizedStringKey,
         onCommit: @escaping (String) throws -> Void) {
        self.title = title
        self.confirmTitle = confirmTitle
        self.onCommit = onCommit
        _name = State(initialValue: initialName)
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    TextField("Name", text: $name)
                        .autocorrectionDisabled()
                        .onChange(of: name) { _ in errorMessage = nil }
                    if let errorMessage {
                        Text(errorMessage)
                            .font(.caption)
                            .foregroundStyle(.red)
                    }
                }
            }
            .navigationTitle(title)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button(confirmTitle) {
                        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
                        do {
                            try onCommit(trimmed)
                            dismiss()
                        } catch {
                            errorMessage = error.localizedDescription
                        }
                    }
                    .disabled(name.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
                }
            }
        }
        .presentationDetents([.medium])
    }
}

private struct TrackWidthEditSheet: View {
    @Environment(\.dismiss) private var dismiss
    let title: LocalizedStringKey
    let onCommit: (Double) throws -> Void

    @State private var text: String
    @State private var errorMessage: String?

    init(title: LocalizedStringKey, initial: Double?, onCommit: @escaping (Double) throws -> Void) {
        self.title = title
        self.onCommit = onCommit
        _text = State(initialValue: initial.map { formatMillimetres($0) } ?? "")
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    HStack {
                        Text("Width")
                        TextField("", text: $text)
                            .keyboardType(.decimalPad)
                            .multilineTextAlignment(.trailing)
                            .onChange(of: text) { _ in errorMessage = nil }
                        Text(verbatim: "mm")
                            .foregroundStyle(.secondary)
                    }
                    if let errorMessage {
                        Text(errorMessage)
                            .font(.caption)
                            .foregroundStyle(.red)
                    }
                }
            }
            .navigationTitle(title)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("OK") {
                        guard let v = parseRuleNumber(text) else {
                            errorMessage = String(localized: "Enter a valid number")
                            return
                        }
                        do {
                            try onCommit(v)
                            dismiss()
                        } catch {
                            errorMessage = error.localizedDescription
                        }
                    }
                }
            }
        }
        .presentationDetents([.medium])
    }
}

private struct ViaSizeEditSheet: View {
    @Environment(\.dismiss) private var dismiss
    let title: LocalizedStringKey
    let onCommit: (Double, Double) throws -> Void

    @State private var diaText: String
    @State private var drillText: String
    @State private var errorMessage: String?

    init(title: LocalizedStringKey, initial: ProjectRulesModel.ViaSize?,
         onCommit: @escaping (Double, Double) throws -> Void) {
        self.title = title
        self.onCommit = onCommit
        _diaText = State(initialValue: initial.map { formatMillimetres($0.diameter) } ?? "")
        _drillText = State(initialValue: initial.map { formatMillimetres($0.drill) } ?? "")
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    HStack {
                        Text("Diameter")
                        TextField("", text: $diaText)
                            .keyboardType(.decimalPad)
                            .multilineTextAlignment(.trailing)
                            .onChange(of: diaText) { _ in errorMessage = nil }
                        Text(verbatim: "mm")
                            .foregroundStyle(.secondary)
                    }
                    HStack {
                        Text("Hole")
                        TextField("", text: $drillText)
                            .keyboardType(.decimalPad)
                            .multilineTextAlignment(.trailing)
                            .onChange(of: drillText) { _ in errorMessage = nil }
                        Text(verbatim: "mm")
                            .foregroundStyle(.secondary)
                    }
                    if let errorMessage {
                        Text(errorMessage)
                            .font(.caption)
                            .foregroundStyle(.red)
                    }
                }
            }
            .navigationTitle(title)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("OK") {
                        guard let dia = parseRuleNumber(diaText), let drill = parseRuleNumber(drillText) else {
                            errorMessage = String(localized: "Enter a valid number")
                            return
                        }
                        do {
                            try onCommit(dia, drill)
                            dismiss()
                        } catch {
                            errorMessage = error.localizedDescription
                        }
                    }
                }
            }
        }
        .presentationDetents([.medium])
    }
}

private struct DiffPairSizeEditSheet: View {
    @Environment(\.dismiss) private var dismiss
    let title: LocalizedStringKey
    let onCommit: (Double, Double, Double) throws -> Void

    @State private var widthText: String
    @State private var gapText: String
    @State private var viaGapText: String
    @State private var errorMessage: String?

    init(title: LocalizedStringKey, initial: ProjectRulesModel.DiffPairSize?,
         onCommit: @escaping (Double, Double, Double) throws -> Void) {
        self.title = title
        self.onCommit = onCommit
        _widthText = State(initialValue: initial.map { formatMillimetres($0.width) } ?? "")
        _gapText = State(initialValue: initial.map { formatMillimetres($0.gap) } ?? "")
        _viaGapText = State(initialValue: initial.map { formatMillimetres($0.viaGap) } ?? "")
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    HStack {
                        Text("Pair width")
                        TextField("", text: $widthText)
                            .keyboardType(.decimalPad)
                            .multilineTextAlignment(.trailing)
                            .onChange(of: widthText) { _ in errorMessage = nil }
                        Text(verbatim: "mm")
                            .foregroundStyle(.secondary)
                    }
                    HStack {
                        Text("Pair gap")
                        TextField("", text: $gapText)
                            .keyboardType(.decimalPad)
                            .multilineTextAlignment(.trailing)
                            .onChange(of: gapText) { _ in errorMessage = nil }
                        Text(verbatim: "mm")
                            .foregroundStyle(.secondary)
                    }
                    HStack {
                        Text("Pair via gap")
                        TextField("", text: $viaGapText)
                            .keyboardType(.decimalPad)
                            .multilineTextAlignment(.trailing)
                            .onChange(of: viaGapText) { _ in errorMessage = nil }
                        Text(verbatim: "mm")
                            .foregroundStyle(.secondary)
                    }
                    if let errorMessage {
                        Text(errorMessage)
                            .font(.caption)
                            .foregroundStyle(.red)
                    }
                }
            }
            .navigationTitle(title)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("OK") {
                        let vgTrim = viaGapText.trimmingCharacters(in: .whitespacesAndNewlines)
                        let vg: Double? = vgTrim.isEmpty ? 0.0 : parseRuleNumber(vgTrim)
                        guard let w = parseRuleNumber(widthText), let g = parseRuleNumber(gapText), let vg else {
                            errorMessage = String(localized: "Enter a valid number")
                            return
                        }
                        do {
                            try onCommit(w, g, vg)
                            dismiss()
                        } catch {
                            errorMessage = error.localizedDescription
                        }
                    }
                }
            }
        }
        .presentationDetents([.medium])
    }
}

@ViewBuilder
private func exportOnlySection(fileName: String, onExport: @escaping () -> Void) -> some View {
    Section {
        Button {
            onExport()
        } label: {
            Label("Export \(fileName)", systemImage: "square.and.arrow.up")
        }
    } footer: {
        Text("The board was opened on its own: export the file and put it next to the board, or open the project folder.")
    }
}
