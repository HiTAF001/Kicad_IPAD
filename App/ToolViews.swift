// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Track drawing bar, design check panel and fabrication files sheet.

import SwiftUI
import UniformTypeIdentifiers

private func swiftColor(_ c: SIMD4<Float>) -> Color {
    Color(red: Double(c.x), green: Double(c.y), blue: Double(c.z))
}

// MARK: - Drawing bar

/// Second bar under the edit bar while tracks are drawn: layer, width, via, finger drawing.
struct RouteToolBar: View {
    @EnvironmentObject private var store: BoardStore

    private let widths: [Double] = [0.15, 0.2, 0.25, 0.3, 0.4, 0.5, 0.8, 1.0, 1.5, 2.0]
    private let vias: [RouteVia] = [RouteVia(size: 0.45, drill: 0.2), RouteVia(size: 0.6, drill: 0.3),
                                    RouteVia(size: 0.8, drill: 0.4), RouteVia(size: 1.0, drill: 0.5),
                                    RouteVia(size: 1.2, drill: 0.6)]

    private var currentSlot: LayerSlot? {
        store.copperSlots.first { $0.id == store.routeSettings.slot }
    }

    var body: some View {
        // beside the tools, or below them on a telephone
        ViewThatFits(in: .horizontal) {
            HStack(spacing: 10) {
                tools
                hint(maxWidth: 320)
            }

            VStack(alignment: .leading, spacing: 0) {
                ToolRow(spacing: 10) { tools }

                if store.routeHint != nil {
                    hint(maxWidth: .infinity)
                        .padding(.bottom, 8)
                }
            }
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 2)
        .floatingBarSurface(in: RoundedRectangle(cornerRadius: 24))
        .padding(.horizontal, 8)
    }

    /// The lengths of a pair take two lines: the difference stands at their end.
    @ViewBuilder
    private func hint(maxWidth: CGFloat) -> some View {
        if let hint = store.routeHint {
            Text(hint)
                .font(.footnote)
                .foregroundStyle(store.routeHintIsProblem ? Color.red : Color.secondary)
                .lineLimit(2)
                .frame(maxWidth: maxWidth, alignment: .leading)
        }
    }

    /// Width and gap of the pair; those of its net class unless others are chosen.
    private var pairSizeMenu: some View {
        let size = store.routeSettings.pairSize

        return Menu {
            Picker("Pair width and gap", selection: $store.routeSettings.pairSize) {
                Text("From the net class").tag(PairSize.ofNetClass)

                ForEach(store.pairSizes, id: \.self) { s in
                    Text(String(format: "%g / %g mm", s.width, s.gap)).tag(s)
                }
            }
        } label: {
            Label(size == .ofNetClass ? String(localized: "Net class") : String(format: "%g/%g", size.width, size.gap),
                  systemImage: "line.diagonal")
                .font(.subheadline.monospacedDigit())
                .foregroundStyle(Color.primary)
                .frame(minHeight: 44)
                .contentShape(Rectangle())
        }
        .hoverEffect()
        .help(String(localized: "Pair width and gap"))
        .accessibilityLabel("Pair width and gap")
    }

    private var via: RouteVia { store.routeSettings.via }

    @ViewBuilder
    private var tools: some View {
        Menu {
            Picker("Layer", selection: $store.routeSettings.slot) {
                ForEach(store.copperSlots) { slot in
                    Text(slot.title).tag(slot.id)
                }
            }
        } label: {
            HStack(spacing: 6) {
                Circle()
                    .fill(currentSlot.map { swiftColor($0.color) } ?? Color.gray)
                    .frame(width: 12, height: 12)
                Text(currentSlot?.title ?? "—")
                    .font(.subheadline.weight(.semibold))
            }
            .foregroundStyle(Color.primary)
            .frame(minHeight: 44)
            .contentShape(Rectangle())
        }
        .hoverEffect()
        .help(String(localized: "Copper layer"))
        .accessibilityLabel("Copper layer")

        if store.routeSettings.pair {
            pairSizeMenu
        } else {
            Menu {
                Picker("Track width", selection: $store.routeSettings.width) {
                    Text("From the net class").tag(0.0)

                    ForEach(widths, id: \.self) { w in
                        Text(String(format: "%g mm", w)).tag(w)
                    }
                }
            } label: {
                Label(store.routeSettings.width > 0 ? String(format: "%g mm", store.routeSettings.width)
                        : String(localized: "Net class"),
                      systemImage: "line.diagonal")
                    .font(.subheadline.monospacedDigit())
                    .foregroundStyle(Color.primary)
                    .frame(minHeight: 44)
                    .contentShape(Rectangle())
            }
            .hoverEffect()
            .help(String(localized: "Track width"))
            .accessibilityLabel("Track width")
        }

        Menu {
            Picker("Via diameter and hole", selection: $store.routeSettings.via) {
                Text("From the net class").tag(RouteVia.ofNetClass)

                ForEach(vias, id: \.self) { v in
                    Text(String(format: "%g / %g mm", v.size, v.drill)).tag(v)
                }
            }
        } label: {
            Label(via == .ofNetClass ? String(localized: "Net class") : String(format: "%g/%g", via.size, via.drill),
                  systemImage: "circle.circle")
                .font(.subheadline.monospacedDigit())
                .foregroundStyle(Color.primary)
                .frame(minHeight: 44)
                .contentShape(Rectangle())
        }
        .hoverEffect()
        .help(String(localized: "Via diameter and hole"))
        .accessibilityLabel("Via diameter and hole")

        NamedIconButton(String(localized: "Draw both tracks of a pair"),
                        systemImage: "equal",
                        isActive: store.routeSettings.pair) {
            store.routeSettings.pair.toggle()
        }

        NamedIconButton(String(localized: "Push other tracks aside"),
                        systemImage: "arrow.left.and.right",
                        isActive: store.routeSettings.shove) {
            store.routeSettings.shove.toggle()
        }

        NamedIconButton(String(localized: "Draw with a finger too"),
                        systemImage: "hand.point.up.left",
                        isActive: store.fingerDrawing) {
            store.fingerDrawing.toggle()
        }
    }
}

// MARK: - Design check

private struct DRCGroup: Identifiable {
    let id: Int
    let title: String
    let isError: Bool
    let entries: [DRCEntry]
}

/// Lets the board behind a half-height sheet stay usable (iOS 16.4+).
private struct BoardStaysInteractive: ViewModifier {
    func body(content: Content) -> some View {
        if #available(iOS 16.4, *) {
            content.presentationBackgroundInteraction(.enabled(upThrough: .medium))
        } else {
            content
        }
    }
}

struct DRCView: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @State private var showBoardSetup = false

    private var groups: [DRCGroup] {
        guard let report = store.drcReport else { return [] }

        var order: [Int] = []
        var byCode: [Int: [DRCEntry]] = [:]

        for e in report.entries {
            if byCode[e.code] == nil {
                order.append(e.code)
            }

            byCode[e.code, default: []].append(e)
        }

        return order.compactMap { code in
            guard let list = byCode[code], let first = list.first else { return nil }
            return DRCGroup(id: code, title: first.title, isError: first.isError, entries: list)
        }
    }

    private var rulesText: String {
        guard let report = store.drcReport else { return "" }

        switch report.rulesSource {
        case 2:
            return store.projectRulesName.map { String(localized: "Rules: \($0)") } ?? String(localized: "Rules: project file")
        case 1:
            return String(localized: "Rules: from the board file (KiCad 5)")
        default:
            return String(localized: "Rules: KiCad defaults")
        }
    }

    var body: some View {
        NavigationStack {
            List {
                Section {
                    if store.drcRunning {
                        HStack(spacing: 10) {
                            ProgressView()
                            Text("Checking…")
                        }
                    } else if let report = store.drcReport {
                        HStack(spacing: 16) {
                            Label {
                                Text(verbatim: "\(report.errors)")
                            } icon: {
                                Image(systemName: "xmark.octagon.fill")
                            }
                            .foregroundStyle(report.errors > 0 ? Color.red : Color.secondary)
                            .accessibilityLabel("Errors: \(String(report.errors))")

                            Label {
                                Text(verbatim: "\(report.warnings)")
                            } icon: {
                                Image(systemName: "exclamationmark.triangle.fill")
                            }
                            .foregroundStyle(report.warnings > 0 ? Color.orange : Color.secondary)
                            .accessibilityLabel("Warnings: \(String(report.warnings))")
                            Spacer()
                            Text(String(format: "%.0f ms", report.milliseconds))
                                .font(.caption.monospacedDigit())
                                .foregroundStyle(.secondary)
                        }
                        .font(.headline)

                        if store.drcStale {
                            Label("The board changed since this check", systemImage: "clock.arrow.circlepath")
                                .foregroundStyle(.orange)
                        }

                        Text(rulesText)
                            .font(.footnote)
                            .foregroundStyle(.secondary)

                        if let name = store.designRulesSourceName {
                            Text("Custom rules: \(name)")
                                .font(.footnote)
                                .foregroundStyle(.secondary)
                        }

                        if !report.note.isEmpty {
                            Text(report.note)
                                .font(.footnote)
                                .foregroundStyle(.orange)
                        }
                    } else {
                        Text("Checks clearances, shorts, holes, the board edge, courtyards and missing connections.")
                            .font(.callout)
                            .foregroundStyle(.secondary)
                    }

                    if store.canOpenBoardSetup {
                        Button {
                            store.boardSetupSeedPower = false
                            store.boardSetupPage = .constraints
                            showBoardSetup = true
                        } label: {
                            Label("Edit rules", systemImage: "slider.horizontal.3")
                        }
                    }

                    Button {
                        store.showRulesImporter = true
                    } label: {
                        Label(store.projectRulesName == nil ? "Use rules from a KiCad project file…" as LocalizedStringKey
                                                            : "Choose another project file…",
                              systemImage: "doc.badge.gearshape")
                    }

                    Button {
                        store.showRulesImporter = true
                    } label: {
                        Label("Use custom rules (.kicad_dru)…", systemImage: "list.bullet.rectangle")
                    }
                }

                if let report = store.drcReport, report.entries.isEmpty, !store.drcRunning {
                    Section {
                        Label("No problems found", systemImage: "checkmark.seal.fill")
                            .foregroundStyle(.green)
                            .font(.headline)
                    }
                }

                ForEach(groups) { group in
                    Section {
                        ForEach(group.entries.prefix(300)) { entry in
                            Button {
                                store.focusDRC(entry)
                            } label: {
                                HStack(alignment: .firstTextBaseline, spacing: 10) {
                                    Image(systemName: entry.isError ? "xmark.octagon.fill" : "exclamationmark.triangle.fill")
                                        .foregroundStyle(entry.isError ? Color.red : Color.orange)
                                    Text(entry.message)
                                        .font(.callout)
                                        .foregroundStyle(Color.primary)
                                        .multilineTextAlignment(.leading)
                                    Spacer(minLength: 0)

                                    if store.drcFocusID == entry.id {
                                        Image(systemName: "scope")
                                            .foregroundStyle(Color.accentColor)
                                    }
                                }
                            }
                        }

                        if group.entries.count > 300 {
                            Text("… and \(String(group.entries.count - 300)) more")
                                .foregroundStyle(.secondary)
                        }
                    } header: {
                        Text(verbatim: "\(group.title) (\(group.entries.count))")
                    }
                }
            }
            .navigationTitle("Design check")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button {
                        store.runDRC()
                    } label: {
                        Label("Run again", systemImage: "arrow.clockwise")
                    }
                    .disabled(store.drcRunning || store.board == nil)
                }

                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
            .fileImporter(isPresented: $store.showRulesImporter, allowedContentTypes: [.data],
                          allowsMultipleSelection: false) { result in
                store.importRules(result)
            }
            .onAppear {
                if store.drcReport == nil || store.drcStale {
                    store.runDRC()
                }
            }
            .sheet(isPresented: $showBoardSetup) {
                BoardSetupSheet()
                    .environmentObject(store)
            }
        }
        .presentationDetents([.medium, .large])
        .opaquePresentation()
        .modifier(BoardStaysInteractive())
    }
}

// MARK: - Electrical rules check

private struct ERCGroup: Identifiable {
    let id: Int
    let title: String
    let severity: ERCSeverity
    let entries: [ERCEntry]
}

struct ERCView: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss

    private var groups: [ERCGroup] {
        guard let report = store.ercReport else { return [] }

        var order: [Int] = []
        var byCode: [Int: [ERCEntry]] = [:]

        for e in report.entries {
            if byCode[e.code] == nil {
                order.append(e.code)
            }

            byCode[e.code, default: []].append(e)
        }

        return order.compactMap { code in
            guard let list = byCode[code], let first = list.first else { return nil }
            let severity: ERCSeverity = list.contains(where: { $0.isError }) ? .error
                : list.contains(where: { $0.isWarning }) ? .warning : .exclusion
            return ERCGroup(id: code, title: first.title, severity: severity, entries: list)
        }
    }

    private var rulesText: String {
        if store.ercUsedProjectRules {
            return store.projectRulesName.map { String(localized: "Rules: \($0)") } ?? String(localized: "Rules: project file")
        }

        return String(localized: "Rules: KiCad defaults")
    }

    private func iconName(for severity: ERCSeverity) -> String {
        switch severity {
        case .error: return "xmark.octagon.fill"
        case .warning: return "exclamationmark.triangle.fill"
        case .exclusion: return "minus.circle.fill"
        }
    }

    private func iconColor(for severity: ERCSeverity) -> Color {
        switch severity {
        case .error: return .red
        case .warning: return .orange
        case .exclusion: return .secondary
        }
    }

    private func sheetPath(for index: Int, in sheets: [SheetEntry]) -> String {
        guard index >= 0, index < sheets.count else { return "" }

        if index == 0 {
            return sheets[0].title
        }

        var parts: [String] = []
        var cur = index
        var guardCount = sheets.count

        while cur > 0 && cur < sheets.count && guardCount > 0 {
            parts.append(sheets[cur].title)
            cur = sheets[cur].parent
            guardCount -= 1
        }

        return parts.reversed().joined(separator: " › ")
    }

    var body: some View {
        NavigationStack {
            List {
                Section {
                    Text("Checks pins, wires, labels, sheets, power pins and references on all sheets.")
                        .font(.callout)
                        .foregroundStyle(.secondary)

                    if store.ercRunning {
                        HStack(spacing: 10) {
                            ProgressView()
                            Text("Checking…")
                        }
                    } else if let report = store.ercReport {
                        HStack(spacing: 16) {
                            Label {
                                Text(verbatim: "\(report.errors)")
                            } icon: {
                                Image(systemName: "xmark.octagon.fill")
                            }
                            .foregroundStyle(report.errors > 0 ? Color.red : Color.secondary)
                            .accessibilityLabel("Errors: \(String(report.errors))")

                            Label {
                                Text(verbatim: "\(report.warnings)")
                            } icon: {
                                Image(systemName: "exclamationmark.triangle.fill")
                            }
                            .foregroundStyle(report.warnings > 0 ? Color.orange : Color.secondary)
                            .accessibilityLabel("Warnings: \(String(report.warnings))")

                            Label {
                                Text(verbatim: "\(report.excluded)")
                            } icon: {
                                Image(systemName: "minus.circle.fill")
                            }
                            .foregroundStyle(Color.secondary)
                            .accessibilityLabel("Excluded: \(String(report.excluded))")

                            Spacer()
                            Text(String(format: "%.0f ms", report.milliseconds))
                                .font(.caption.monospacedDigit())
                                .foregroundStyle(.secondary)
                        }
                        .font(.headline)

                        if store.ercStale {
                            Label("The schematic changed since this check", systemImage: "clock.arrow.circlepath")
                                .foregroundStyle(.orange)
                        }

                        Text(rulesText)
                            .font(.footnote)
                            .foregroundStyle(.secondary)
                    }
                }

                if let report = store.ercReport, report.entries.isEmpty, !store.ercRunning {
                    Section {
                        Label("No problems found", systemImage: "checkmark.seal.fill")
                            .foregroundStyle(.green)
                            .font(.headline)
                    }
                }

                ForEach(groups) { group in
                    Section {
                        ForEach(group.entries.prefix(300)) { entry in
                            Button {
                                store.focusERC(entry)
                            } label: {
                                HStack(alignment: .firstTextBaseline, spacing: 10) {
                                    Image(systemName: iconName(for: entry.severity))
                                        .foregroundStyle(iconColor(for: entry.severity))

                                    VStack(alignment: .leading, spacing: 2) {
                                        // the message repeats the group title for most checks; the
                                        // items (pin, wire, label) say which one it is
                                        if entry.message != entry.title || entry.items.isEmpty {
                                            Text(verbatim: entry.message)
                                                .font(.callout)
                                                .foregroundStyle(entry.isExcluded ? Color.secondary : Color.primary)
                                                .multilineTextAlignment(.leading)
                                        }

                                        ForEach(entry.items.prefix(3)) { item in
                                            Text(verbatim: item.description)
                                                .font(.callout)
                                                .foregroundStyle(entry.isExcluded ? Color.secondary : Color.primary)
                                                .multilineTextAlignment(.leading)
                                                .lineLimit(2)
                                        }

                                        if let board = store.board, board.sheets.count > 1 {
                                            let path = sheetPath(for: entry.sheet, in: board.sheets)

                                            if !path.isEmpty {
                                                Text(verbatim: path)
                                                    .font(.caption)
                                                    .foregroundStyle(.secondary)
                                                    .lineLimit(1)
                                            }
                                        }
                                    }

                                    Spacer(minLength: 0)

                                    if store.ercFocusID == entry.id {
                                        Image(systemName: "scope")
                                            .foregroundStyle(Color.accentColor)
                                    }
                                }
                            }
                        }

                        if group.entries.count > 300 {
                            Text("… and \(String(group.entries.count - 300)) more")
                                .foregroundStyle(.secondary)
                        }
                    } header: {
                        Text(verbatim: "\(group.title) (\(group.entries.count))")
                    }
                }
            }
            .navigationTitle("Electrical Rules Check")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button {
                        store.runERC()
                    } label: {
                        Label("Run again", systemImage: "arrow.clockwise")
                    }
                    .disabled(store.ercRunning || !store.isSchematicView)
                }

                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
            .onAppear {
                if store.ercReport == nil || store.ercStale {
                    store.runERC()
                }
            }
        }
        .presentationDetents([.medium, .large])
        .opaquePresentation()
        .modifier(BoardStaysInteractive())
    }
}

// MARK: - Fabrication files

struct FabView: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss

    private func icon(_ kind: String) -> String {
        switch kind {
        case "gerber": return "square.3.layers.3d"
        case "drill": return "circle.grid.cross"
        case "bom": return "list.bullet.rectangle"
        case "positions": return "scope"
        default: return "doc"
        }
    }

    var body: some View {
        NavigationStack {
            List {
                Section {
                    Text("Gerber (RS-274X X2) for every copper, solder mask, paste and silkscreen layer and the board outline, Excellon drill files, a bill of materials and a placement file. Standard files every board house accepts.")
                        .font(.callout)
                        .foregroundStyle(.secondary)

                    Picker("Board house", selection: $store.fabPreset) {
                        Text("Any board house").tag(FabPreset.generic)
                        Text(verbatim: "JLCPCB").tag(FabPreset.jlcpcb)
                        Text(verbatim: "PCBWay").tag(FabPreset.pcbway)
                    }

                    if store.fabPreset != .generic {
                        Text("Upload the Gerber ZIP as the board files. For assembly, upload the BOM and the placement (CPL) file on their own.")
                            .font(.callout)
                            .foregroundStyle(.secondary)
                    }

                    Toggle("Coordinates from the drill/place origin", isOn: $store.fabUseAuxOrigin)
                }

                if store.fabZonesMayBeStale || store.zoneFillRunning {
                    Section {
                        Label("This board has copper zones and was edited here. Use Fill zones before ordering, or the copper may be wrong.",
                              systemImage: "exclamationmark.triangle.fill")
                            .foregroundStyle(.orange)

                        if store.zoneFillRunning {
                            ZoneFillInlineProgress()
                        } else if store.canEdit {
                            Button {
                                store.fillZones()
                            } label: {
                                Label("Fill zones", systemImage: "square.grid.3x3.fill")
                            }
                        }
                    }
                }

                Section {
                    if store.drcRunning {
                        HStack(spacing: 10) {
                            ProgressView()
                            Text("Checking…")
                        }
                    } else if let report = store.drcReport, !store.drcStale {
                        Label(report.errors == 0 ? "Design check: no errors" as LocalizedStringKey
                                                 : "Design check: \(String(report.errors)) errors",
                              systemImage: report.errors == 0 ? "checkmark.seal.fill" : "xmark.octagon.fill")
                            .foregroundStyle(report.errors == 0 ? Color.green : Color.red)
                    } else {
                        Button {
                            store.runDRC()
                        } label: {
                            Label("Run the design check first", systemImage: "checkmark.shield")
                        }
                    }
                }

                if store.fabRunning {
                    Section {
                        HStack(spacing: 10) {
                            ProgressView()
                            Text("Making the files…")
                        }
                    }
                }

                if let package = store.fabPackage, !store.fabRunning {
                    if !package.warnings.isEmpty {
                        Section {
                            ForEach(package.warnings, id: \.self) { w in
                                Label(w, systemImage: "exclamationmark.triangle.fill")
                                    .foregroundStyle(.orange)
                            }
                        }
                    }

                    Section {
                        ForEach(package.files) { f in
                            HStack(spacing: 10) {
                                Image(systemName: icon(f.kind))
                                    .foregroundStyle(Color.accentColor)
                                    .frame(width: 24)
                                Text(f.name)
                                    .font(.callout.monospaced())
                                    .lineLimit(1)
                                    .truncationMode(.middle)
                                Spacer()
                                Text(ByteCountFormatter.string(fromByteCount: Int64(f.size), countStyle: .file))
                                    .font(.caption.monospacedDigit())
                                    .foregroundStyle(.secondary)

                                if store.fabPreset != .generic && f.data != nil {
                                    Button {
                                        store.exportFabFile(f)
                                    } label: {
                                        Image(systemName: "square.and.arrow.up")
                                    }
                                    .buttonStyle(.borderless)
                                    .accessibilityLabel("Save \(f.name)")
                                }
                            }
                        }
                    } header: {
                        Text("Files")
                    }
                }
            }
            .navigationTitle("Fabrication files")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Done") { dismiss() }
                }

                ToolbarItem(placement: .confirmationAction) {
                    Button {
                        store.exportFabrication()
                    } label: {
                        Label(store.fabPreset == .generic ? "Save ZIP…" as LocalizedStringKey : "Save Gerber ZIP…",
                              systemImage: "square.and.arrow.up")
                    }
                    .disabled(store.fabPackage?.zip.isEmpty ?? true || store.fabRunning || store.zoneFillRunning)
                }
            }
            .fileSaver(isPresented: $store.showFabExporter, name: { store.fabExportName },
                       data: { store.fabExportData }) { result in
                store.fabExportFinished(result)
            }
            .onChange(of: store.fabPreset) { _ in
                store.makeFabrication()
            }
            .onAppear {
                if store.fabPackage == nil || store.fabStale {
                    store.makeFabrication()
                }
            }
            .onChange(of: store.fabUseAuxOrigin) { _ in
                store.makeFabrication()
            }
        }
        .presentationDetents([.medium, .large])
        .opaquePresentation()
    }
}
