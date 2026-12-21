// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Copper zone drawing bar, fill progress indicator and zone properties sheet.

import SwiftUI
import UIKit
import simd

private func zoneSwiftColor(_ c: SIMD4<Float>) -> Color {
    Color(red: Double(c.x), green: Double(c.y), blue: Double(c.z))
}

private func parseNonNegative(_ text: String) -> Double? {
    let t = text.trimmingCharacters(in: .whitespaces).replacingOccurrences(of: ",", with: ".")
    guard let v = Double(t), v.isFinite, v >= 0 else { return nil }
    return v
}

private func parseFiniteDouble(_ text: String) -> Double? {
    let t = text.trimmingCharacters(in: .whitespaces).replacingOccurrences(of: ",", with: ".")
    guard let v = Double(t), v.isFinite else { return nil }
    return v
}

private func parsePriority(_ text: String) -> Int? {
    guard let v = Int(text.trimmingCharacters(in: .whitespaces)), (0...1000).contains(v) else { return nil }
    return v
}

// MARK: - Zone drawing bar

/// Second bar below EditBar while drawing a copper zone outline: corner count, undo last point,
/// Cancel and Done (enabled once at least 3 corners are placed).
struct ZoneDrawBar: View {
    @EnvironmentObject private var store: BoardStore

    private var statusText: String {
        let count = store.zoneOutlinePoints.count
        if count == 0 {
            return String(localized: "Tap corners of the zone")
        } else if count < 3 {
            return String(localized: "\(Int(count)) corners (at least 3)")
        } else {
            return String(localized: "\(Int(count)) corners")
        }
    }

    var body: some View {
        HStack(spacing: 12) {
            Image(systemName: "pentagon")
                .foregroundStyle(Color.accentColor)

            Text(statusText)
                .font(.subheadline)
                .lineLimit(1)

            Button {
                store.undoZoneCorner()
            } label: {
                Label("Undo", systemImage: "arrow.uturn.left")
                    .font(.subheadline)
            }
            .disabled(store.zoneOutlinePoints.isEmpty)

            Button("Cancel") {
                store.cancelZoneDraw()
            }
            .font(.subheadline)

            Button("Done") {
                store.finishZoneDraw()
            }
            .font(.subheadline.weight(.semibold))
            .disabled(store.zoneOutlinePoints.count < 3)
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 8)
        .background(Color(uiColor: .systemBackground).opacity(0.94), in: Capsule())
        .overlay(Capsule().stroke(Color.accentColor.opacity(0.45)))
        .shadow(color: .black.opacity(0.2), radius: 6, y: 2)
    }
}

// MARK: - Zone fill progress

/// Compact progress bar with percentage and Cancel button, shared by the floating card and FabView.
struct ZoneFillInlineProgress: View {
    @EnvironmentObject private var store: BoardStore

    var body: some View {
        let progress = min(max(store.zoneFillProgress, 0), 1)
        let pct = Int((progress * 100).rounded())

        VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 8) {
                Text("Filling zones…")
                    .font(.subheadline.weight(.medium))

                Spacer()

                if pct > 0 {
                    Text(verbatim: "\(pct)%")
                        .font(.caption.monospacedDigit())
                        .foregroundStyle(.secondary)
                }

                Button("Cancel") {
                    store.cancelZoneFill()
                }
                .font(.subheadline)
            }

            ProgressView(value: progress)
        }
    }
}

/// Floating progress card shown over the board while copper zones are filling.
struct ZoneFillProgressBar: View {
    var body: some View {
        ZoneFillInlineProgress()
            .padding(.horizontal, 16)
            .padding(.vertical, 10)
            .frame(maxWidth: 380)
            .background(Color(uiColor: .systemBackground).opacity(0.96),
                        in: RoundedRectangle(cornerRadius: 16))
            .overlay(RoundedRectangle(cornerRadius: 16).stroke(Color.accentColor.opacity(0.45)))
            .shadow(color: .black.opacity(0.25), radius: 8, y: 3)
    }
}

// MARK: - Zone properties sheet

/// Sheet used both after drawing a new zone outline ("Add") and when editing a selected copper
/// zone ("Apply").
struct ZonePropertiesSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss

    @State private var loaded = false
    @State private var net = 0
    @State private var selectedLayers: Set<Int> = []
    @State private var name = ""
    @State private var priorityText = "0"
    @State private var clearanceText = "0.5"
    @State private var minWidthText = "0.25"
    @State private var padConnection: ZonePadConnection = .thermal
    @State private var thermalGapText = "0.5"
    @State private var spokeWidthText = "0.5"
    @State private var islands: ZoneIslandRemoval = .always
    @State private var islandAreaText = "10"
    @State private var hatch = false
    @State private var hatchWidthText = "1"
    @State private var hatchGapText = "1.5"
    @State private var hatchAngleText = "45"
    @State private var smoothing: ZoneSmoothing = .none
    @State private var smoothingRadiusText = "1"

    private var initialSettings: ZoneSettings? {
        switch store.zoneSheetMode {
        case .add(_, let initial): return initial
        case .edit(_, let original): return original
        case nil: return nil
        }
    }

    private var isAddMode: Bool {
        if case .add = store.zoneSheetMode { return true }
        return false
    }

    private var showThermalFields: Bool {
        padConnection == .thermal || padConnection == .thtThermal
    }

    private var orderedLayers: [Int] {
        if let initial = initialSettings, selectedLayers == Set(initial.layers) {
            return initial.layers
        }
        guard let board = store.board else { return [] }
        return board.copperSlots.map(\.boardLayer).filter { selectedLayers.contains($0) }
    }

    private var parsedPriority: Int? { parsePriority(priorityText) }

    private var parsedClearance: Double? {
        parseMillimetres(clearanceText).flatMap { $0 <= 100.0 ? $0 : nil }
    }

    private var parsedMinWidth: Double? {
        parseMillimetres(minWidthText).flatMap { $0 <= 100.0 ? $0 : nil }
    }

    private var parsedThermalGap: Double? {
        if showThermalFields {
            return parseMillimetres(thermalGapText).flatMap { $0 <= 100.0 ? $0 : nil }
        }
        if let v = initialSettings?.thermalGap, v > 0, v <= 100.0 {
            return v
        }
        return 0.5
    }

    private var parsedSpokeWidth: Double? {
        if showThermalFields {
            return parseMillimetres(spokeWidthText).flatMap { $0 <= 100.0 ? $0 : nil }
        }
        if let v = initialSettings?.thermalWidth, v > 0, v <= 100.0 {
            return v
        }
        return 0.5
    }

    private var parsedIslandArea: Double? {
        if islands == .belowArea {
            return parseNonNegative(islandAreaText)
        }
        if let v = initialSettings?.islandAreaMin, v.isFinite, v >= 0 {
            return v
        }
        return 10.0
    }

    private var parsedHatchWidth: Double? {
        if hatch {
            return parseMillimetres(hatchWidthText).flatMap { $0 <= 100.0 ? $0 : nil }
        }
        if let v = initialSettings?.hatchThickness, v > 0, v <= 100.0 {
            return v
        }
        return 1.0
    }

    private var parsedHatchGap: Double? {
        if hatch {
            return parseMillimetres(hatchGapText).flatMap { $0 <= 100.0 ? $0 : nil }
        }
        if let v = initialSettings?.hatchGap, v > 0, v <= 100.0 {
            return v
        }
        return 1.5
    }

    private var parsedHatchAngle: Double? {
        if hatch {
            return parseFiniteDouble(hatchAngleText)
        }
        if let v = initialSettings?.hatchAngle, v.isFinite {
            return v
        }
        return 45.0
    }

    private var parsedSmoothingRadius: Double? {
        if smoothing != .none {
            return parseNonNegative(smoothingRadiusText).flatMap { $0 <= 100.0 ? $0 : nil }
        }
        if let v = initialSettings?.smoothingRadius, v.isFinite, v >= 0, v <= 100.0 {
            return v
        }
        return 0.0
    }

    private var valid: Bool {
        !orderedLayers.isEmpty
            && parsedPriority != nil
            && parsedClearance != nil
            && parsedMinWidth != nil
            && parsedThermalGap != nil
            && parsedSpokeWidth != nil
            && parsedIslandArea != nil
            && parsedHatchWidth != nil
            && parsedHatchGap != nil
            && parsedHatchAngle != nil
            && parsedSmoothingRadius != nil
    }

    private var netName: String {
        guard net > 0, let board = store.board else {
            return String(localized: "No net")
        }
        return board.nets.first(where: { $0.id == net })?.name ?? String(localized: "No net")
    }

    var body: some View {
        NavigationStack {
            Form {
                if let board = store.board {
                    Section {
                        NavigationLink {
                            ZoneNetPickerView(nets: board.nets, selectedNet: $net)
                        } label: {
                            HStack {
                                Text("Net")
                                Spacer()
                                Text(netName)
                                    .foregroundStyle(.secondary)
                                    .lineLimit(1)
                            }
                        }
                    }

                    Section {
                        ForEach(board.copperSlots) { slot in
                            let layerId = slot.boardLayer
                            let isSelected = selectedLayers.contains(layerId)

                            Button {
                                if isSelected {
                                    selectedLayers.remove(layerId)
                                } else {
                                    selectedLayers.insert(layerId)
                                }
                            } label: {
                                HStack(spacing: 10) {
                                    Circle()
                                        .fill(zoneSwiftColor(slot.color))
                                        .frame(width: 12, height: 12)
                                    Text(slot.title)
                                        .foregroundStyle(Color.primary)
                                    Spacer()
                                    if isSelected {
                                        Image(systemName: "checkmark")
                                            .foregroundStyle(Color.accentColor)
                                    }
                                }
                            }
                        }

                        if orderedLayers.isEmpty {
                            Text("Select at least one copper layer.")
                                .font(.footnote)
                                .foregroundStyle(.red)
                        }
                    } header: {
                        Text("Copper layers")
                    }

                    Section {
                        HStack {
                            Text("Name")
                            TextField("", text: $name)
                                .multilineTextAlignment(.trailing)
                                .autocorrectionDisabled()
                        }

                        numberRow("Priority", value: $priorityText, suffix: "",
                                  isError: parsedPriority == nil, keyboard: .numberPad)

                        numberRow("Clearance", value: $clearanceText, suffix: "mm",
                                  isError: parsedClearance == nil)

                        numberRow("Minimum width", value: $minWidthText, suffix: "mm",
                                  isError: parsedMinWidth == nil)
                    }

                    Section {
                        Picker("Pad connection", selection: $padConnection) {
                            Text("Thermal relief").tag(ZonePadConnection.thermal)
                            Text("Solid").tag(ZonePadConnection.solid)
                            Text("None").tag(ZonePadConnection.none)
                            Text("Thermal for through-hole only").tag(ZonePadConnection.thtThermal)
                        }

                        if showThermalFields {
                            numberRow("Thermal gap", value: $thermalGapText, suffix: "mm",
                                      isError: parsedThermalGap == nil)

                            numberRow("Spoke width", value: $spokeWidthText, suffix: "mm",
                                      isError: parsedSpokeWidth == nil)
                        }
                    }

                    Section {
                        Picker("Island removal", selection: $islands) {
                            Text("Always").tag(ZoneIslandRemoval.always)
                            Text("Never").tag(ZoneIslandRemoval.never)
                            Text("Below area").tag(ZoneIslandRemoval.belowArea)
                        }

                        if islands == .belowArea {
                            numberRow("Minimum island area", value: $islandAreaText, suffix: "mm²",
                                      isError: parsedIslandArea == nil)
                        }
                    }

                    Section {
                        Toggle("Hatched", isOn: $hatch)

                        if hatch {
                            numberRow("Hatch line width", value: $hatchWidthText, suffix: "mm",
                                      isError: parsedHatchWidth == nil)

                            numberRow("Hatch gap", value: $hatchGapText, suffix: "mm",
                                      isError: parsedHatchGap == nil)

                            numberRow("Hatch angle", value: $hatchAngleText, suffix: "°",
                                      isError: parsedHatchAngle == nil, keyboard: .numbersAndPunctuation)
                        }
                    }

                    Section {
                        Picker("Corner smoothing", selection: $smoothing) {
                            Text("None").tag(ZoneSmoothing.none)
                            Text("Chamfer").tag(ZoneSmoothing.chamfer)
                            Text("Fillet").tag(ZoneSmoothing.fillet)
                        }

                        if smoothing != .none {
                            numberRow("Corner radius", value: $smoothingRadiusText, suffix: "mm",
                                      isError: parsedSmoothingRadius == nil)
                        }
                    }
                }
            }
            .navigationTitle("Zone properties")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }

                ToolbarItem(placement: .confirmationAction) {
                    Button(isAddMode ? "Add" as LocalizedStringKey : "Apply") {
                        apply()
                    }
                    .disabled(!valid || !store.canEdit)
                }
            }
            .onAppear {
                loadInitial()
            }
        }
    }

    private func numberRow(_ label: LocalizedStringKey, value: Binding<String>, suffix: String,
                           isError: Bool, keyboard: UIKeyboardType = .decimalPad) -> some View {
        HStack {
            Text(label)
            TextField("", text: value)
                .keyboardType(keyboard)
                .multilineTextAlignment(.trailing)
                .foregroundStyle(isError ? Color.red : Color.primary)
            if !suffix.isEmpty {
                Text(verbatim: suffix)
                    .foregroundStyle(.secondary)
            }
        }
    }

    private func loadInitial() {
        guard !loaded, let initial = initialSettings else { return }

        loaded = true
        net = initial.net
        selectedLayers = Set(initial.layers)
        name = initial.name
        priorityText = String(initial.priority)
        clearanceText = formatMillimetres(initial.clearance)
        minWidthText = formatMillimetres(initial.minThickness)
        padConnection = initial.padConnection
        thermalGapText = formatMillimetres(initial.thermalGap)
        spokeWidthText = formatMillimetres(initial.thermalWidth)
        islands = initial.islands
        islandAreaText = formatMillimetres(initial.islandAreaMin)
        hatch = initial.hatch
        hatchWidthText = formatMillimetres(initial.hatchThickness)
        hatchGapText = formatMillimetres(initial.hatchGap)
        hatchAngleText = formatMillimetres(initial.hatchAngle)
        smoothing = initial.smoothing
        smoothingRadiusText = formatMillimetres(initial.smoothingRadius)
    }

    private func apply() {
        guard valid, let mode = store.zoneSheetMode,
              let priority = parsedPriority,
              let clearance = parsedClearance,
              let minWidth = parsedMinWidth,
              let thermalGap = parsedThermalGap,
              let spokeWidth = parsedSpokeWidth,
              let islandArea = parsedIslandArea,
              let hatchWidth = parsedHatchWidth,
              let hatchGap = parsedHatchGap,
              let hatchAngle = parsedHatchAngle,
              let smoothingRadius = parsedSmoothingRadius else { return }

        let built = ZoneSettings(net: net,
                                 layers: orderedLayers,
                                 name: name.trimmingCharacters(in: .whitespaces),
                                 priority: priority,
                                 clearance: clearance,
                                 minThickness: minWidth,
                                 padConnection: padConnection,
                                 thermalGap: thermalGap,
                                 thermalWidth: spokeWidth,
                                 islands: islands,
                                 islandAreaMin: islandArea,
                                 hatch: hatch,
                                 hatchThickness: hatchWidth,
                                 hatchGap: hatchGap,
                                 hatchAngle: hatchAngle,
                                 smoothing: smoothing,
                                 smoothingRadius: smoothingRadius)

        switch mode {
        case .add(let outline, _):
            store.addZone(outline: outline, settings: built)
        case .edit(let zoneIndex, let original):
            store.setZoneProperties(zoneIndex: zoneIndex, original: original, settings: built)
        }

        dismiss()
    }
}

/// Searchable net list for the Zone properties sheet.
private struct ZoneNetPickerView: View {
    @Environment(\.dismiss) private var dismiss
    let nets: [NetEntry]
    @Binding var selectedNet: Int
    @State private var query = ""

    private static let limit = 400

    private var filtered: [NetEntry] {
        let needle = query.trimmingCharacters(in: .whitespaces).lowercased()
        if needle.isEmpty {
            return Array(nets.prefix(Self.limit))
        }
        return Array(nets.filter { $0.name.lowercased().contains(needle) }.prefix(Self.limit))
    }

    private var showNoNet: Bool {
        let needle = query.trimmingCharacters(in: .whitespaces).lowercased()
        if needle.isEmpty { return true }
        return String(localized: "No net").lowercased().contains(needle)
    }

    var body: some View {
        List {
            if showNoNet {
                netRow(title: String(localized: "No net"), isSelected: selectedNet == 0) {
                    selectedNet = 0
                    dismiss()
                }
            }

            ForEach(filtered) { entry in
                netRow(title: entry.name, isSelected: selectedNet == entry.id) {
                    selectedNet = entry.id
                    dismiss()
                }
            }
        }
        .searchable(text: $query, placement: .navigationBarDrawer(displayMode: .always),
                    prompt: Text(verbatim: "GND, VCC, SDA…"))
        .autocorrectionDisabled()
        .textInputAutocapitalization(.never)
        .navigationTitle("Net")
        .navigationBarTitleDisplayMode(.inline)
    }

    private func netRow(title: String, isSelected: Bool, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack {
                Text(title)
                    .foregroundStyle(isSelected ? Color.accentColor : Color.primary)
                    .fontWeight(isSelected ? .semibold : .regular)
                    .lineLimit(1)
                Spacer()
                if isSelected {
                    Image(systemName: "checkmark")
                        .foregroundStyle(Color.accentColor)
                }
            }
        }
    }
}
