// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Shape drawing bar and text / graphic shape properties sheets.

import SwiftUI
import UIKit
import simd

private let shapeWidthPresets: [Double] = [0.05, 0.1, 0.12, 0.15, 0.2, 0.25, 0.5, 1.0]

private func drawingSwiftColor(_ c: SIMD4<Float>) -> Color {
    Color(red: Double(c.x), green: Double(c.y), blue: Double(c.z))
}

private func parseDrawingNonNegative(_ text: String) -> Double? {
    let t = text.trimmingCharacters(in: .whitespaces).replacingOccurrences(of: ",", with: ".")
    guard let v = Double(t), v.isFinite, v >= 0 else { return nil }
    return v
}

private func parseDrawingFinite(_ text: String) -> Double? {
    let t = text.trimmingCharacters(in: .whitespaces).replacingOccurrences(of: ",", with: ".")
    guard let v = Double(t), v.isFinite else { return nil }
    return v
}

func shapeKindTitle(_ kind: ShapeKind) -> String {
    switch kind {
    case .line: return String(localized: "Straight line")
    case .rect: return String(localized: "Rectangle")
    case .circle: return String(localized: "Circle")
    case .arc: return String(localized: "Arc")
    case .polygon: return String(localized: "Polygon")
    case .curve: return String(localized: "Graphic")
    }
}

// MARK: - Shape drawing bar

/// Second bar below EditBar while drawing a board graphic shape: layer, line width,
/// filled toggle, undo last point, Cancel and (for polygons) Done.
struct ShapeDrawBar: View {
    @EnvironmentObject private var store: BoardStore

    private var layers: [LayerSlot] { store.board?.boardLayerSlots ?? [] }

    private var currentSlot: LayerSlot? {
        layers.first(where: { $0.boardLayer == store.shapeDrawLayer }) ?? layers.first
    }

    var body: some View {
        if let kind = store.shapeDrawTool {
            let count = store.shapeDrawPoints.count
            let filled = kind.isFillable && store.shapeDrawFilled
            let widthChoices = filled ? [0.0] + shapeWidthPresets : shapeWidthPresets
            let statusText: String = {
                if let auto = kind.autoPointCount {
                    return "\(shapeKindTitle(kind)) (\(count)/\(auto))"
                }
                return count == 0 ? shapeKindTitle(kind) : "\(shapeKindTitle(kind)) (\(count))"
            }()

            ToolRow(spacing: 10) {
                Image(systemName: "square.on.circle")
                    .foregroundStyle(Color.accentColor)

                Text(statusText)
                    .font(.subheadline.weight(.medium))
                    .lineLimit(1)

                Menu {
                    ForEach(layers) { slot in
                        Button {
                            store.shapeDrawLayer = slot.boardLayer
                        } label: {
                            HStack {
                                Text(slot.title)
                                if slot.boardLayer == store.shapeDrawLayer {
                                    Image(systemName: "checkmark")
                                }
                            }
                        }
                    }
                } label: {
                    HStack(spacing: 5) {
                        Circle()
                            .fill(currentSlot.map { drawingSwiftColor($0.color) } ?? Color.gray)
                            .frame(width: 10, height: 10)
                        Text(currentSlot?.title ?? "—")
                            .font(.subheadline.weight(.medium))
                            .lineLimit(1)
                    }
                    .foregroundStyle(Color.primary)
                }

                Menu {
                    ForEach(widthChoices, id: \.self) { w in
                        Button {
                            store.shapeDrawWidth = w
                        } label: {
                            HStack {
                                Text(verbatim: "\(formatMillimetres(w)) mm")
                                if w == store.shapeDrawWidth {
                                    Image(systemName: "checkmark")
                                }
                            }
                        }
                    }
                } label: {
                    Text(verbatim: "\(formatMillimetres(store.shapeDrawWidth)) mm")
                        .font(.subheadline.monospacedDigit())
                        .foregroundStyle(Color.primary)
                }

                if kind.isFillable {
                    Button {
                        store.toggleShapeDrawFilled()
                    } label: {
                        Text("Filled")
                            .font(.subheadline)
                            .padding(.horizontal, 8)
                            .padding(.vertical, 3)
                            .background(filled ? Color.accentColor.opacity(0.2) : Color.secondary.opacity(0.12),
                                        in: Capsule())
                            .foregroundStyle(filled ? Color.accentColor : Color.primary)
                    }
                    .buttonStyle(.plain)
                }
            } fixed: {
                Button {
                    store.undoShapePoint()
                } label: {
                    Label("Undo", systemImage: "arrow.uturn.left")
                        .labelStyle(.iconOnly)
                        .font(.subheadline)
                }
                .disabled(store.shapeDrawPoints.isEmpty)

                Button("Cancel") {
                    store.cancelShapeDraw()
                }
                .font(.subheadline)

                if kind == .polygon {
                    Button("Done") {
                        store.finishShapeDraw()
                    }
                    .font(.subheadline.weight(.semibold))
                    .disabled(count < 3 || !store.canEdit)
                }
            }
            .padding(.horizontal, 14)
            .padding(.vertical, 8)
            .floatingBarSurface()
            .padding(.horizontal, 8)
        }
    }
}

// MARK: - Text properties sheet

/// Sheet used both for adding a new board text ("Add") and for editing an existing text ("Apply").
struct TextPropertiesSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss

    @State private var loaded = false
    @State private var text = ""
    @State private var layer = 0
    @State private var heightText = "1"
    @State private var widthText = "1"
    @State private var automaticThickness = true
    @State private var thicknessText = "0.15"
    @State private var angleText = "0"
    @State private var hAlign = 0
    @State private var vAlign = 0
    @State private var bold = false
    @State private var italic = false
    @State private var mirrored = false
    @State private var mirroredTouched = false
    @State private var knockout = false
    @State private var visible = true

    private var initialProps: TextProps? {
        switch store.textSheetMode {
        case .add(let initial): return initial
        case .edit(_, let original): return original
        case nil: return nil
        }
    }

    private var isAddMode: Bool {
        if case .add = store.textSheetMode { return true }
        return false
    }

    private var layers: [LayerSlot] { store.board?.textLayerSlots ?? [] }

    private var parsedHeight: Double? {
        parseMillimetres(heightText).flatMap { ($0 >= 0.001 && $0 <= 250.0) ? $0 : nil }
    }

    private var parsedWidth: Double? {
        parseMillimetres(widthText).flatMap { ($0 >= 0.001 && $0 <= 250.0) ? $0 : nil }
    }

    private var parsedThickness: Double? {
        if automaticThickness { return 0.0 }
        return parseMillimetres(thicknessText).flatMap { ($0 >= 0.001 && $0 <= 250.0) ? $0 : nil }
    }

    private var parsedAngle: Double? { parseDrawingFinite(angleText) }

    private var needsText: Bool {
        guard let role = initialProps?.role else { return true }
        return role == .board || role == .reference || role == .footprint
    }

    private var textValid: Bool {
        !needsText || !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }

    private var valid: Bool {
        textValid
            && parsedHeight != nil
            && parsedWidth != nil
            && parsedThickness != nil
            && parsedAngle != nil
            && layers.contains(where: { $0.boardLayer == layer })
    }

    var body: some View {
        NavigationStack {
            Form {
                Section("Text") {
                    TextEditor(text: $text)
                        .frame(minHeight: 72)
                }

                Section {
                    Picker("Layer", selection: $layer) {
                        ForEach(layers) { slot in
                            HStack(spacing: 8) {
                                Circle()
                                    .fill(drawingSwiftColor(slot.color))
                                    .frame(width: 10, height: 10)
                                Text(slot.title)
                            }
                            .tag(slot.boardLayer)
                        }
                    }
                    .onChange(of: layer) { newLayer in
                        if !mirroredTouched,
                           let slot = layers.first(where: { $0.boardLayer == newLayer }) {
                            mirrored = slot.side < 0
                        }
                    }
                }

                Section {
                    numberRow("Height", value: $heightText, suffix: "mm", isError: parsedHeight == nil)
                    numberRow("Width", value: $widthText, suffix: "mm", isError: parsedWidth == nil)
                    Toggle("Automatic thickness", isOn: $automaticThickness)
                    if !automaticThickness {
                        numberRow("Thickness", value: $thicknessText, suffix: "mm", isError: parsedThickness == nil)
                    }
                    numberRow("Angle", value: $angleText, suffix: "°", isError: parsedAngle == nil)
                }

                Section {
                    VStack(alignment: .leading, spacing: 6) {
                        Text("Horizontal alignment")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                        Picker("Horizontal alignment", selection: $hAlign) {
                            Text("Left").tag(-1)
                            Text("Center").tag(0)
                            Text("Right").tag(1)
                        }
                        .pickerStyle(.segmented)
                    }
                    .padding(.vertical, 2)

                    VStack(alignment: .leading, spacing: 6) {
                        Text("Vertical alignment")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                        Picker("Vertical alignment", selection: $vAlign) {
                            Text("Top").tag(-1)
                            Text("Center").tag(0)
                            Text("Bottom").tag(1)
                        }
                        .pickerStyle(.segmented)
                    }
                    .padding(.vertical, 2)
                }

                Section {
                    Toggle("Bold", isOn: $bold)
                    Toggle("Italic", isOn: $italic)
                    Toggle("Mirrored", isOn: Binding(get: { mirrored }, set: {
                        mirroredTouched = true
                        mirrored = $0
                    }))
                    Toggle("Knockout", isOn: $knockout)
                    if initialProps?.role.isFootprintText == true {
                        Toggle("Visible", isOn: $visible)
                    }
                }
            }
            .navigationTitle(isAddMode ? "Add text" as LocalizedStringKey : "Text properties")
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
                           isError: Bool) -> some View {
        HStack {
            Text(label)
            TextField("", text: value)
                .keyboardType(suffix == "°" ? .numbersAndPunctuation : .decimalPad)
                .multilineTextAlignment(.trailing)
                .foregroundStyle(isError ? Color.red : Color.primary)
            if !suffix.isEmpty {
                Text(verbatim: suffix)
                    .foregroundStyle(.secondary)
            }
        }
    }

    private func loadInitial() {
        guard !loaded, let initial = initialProps else { return }

        loaded = true
        text = initial.text
        layer = initial.layer
        heightText = formatMillimetres(initial.height)
        widthText = formatMillimetres(initial.width)
        automaticThickness = initial.thickness <= 0.0
        thicknessText = formatMillimetres(initial.thickness > 0.0 ? initial.thickness : 0.15)
        angleText = formatMillimetres(initial.angle)
        hAlign = initial.hAlign
        vAlign = initial.vAlign
        bold = initial.bold
        italic = initial.italic
        mirrored = initial.mirrored
        mirroredTouched = !isAddMode
        knockout = initial.knockout
        visible = initial.visible
    }

    private func apply() {
        guard valid, let mode = store.textSheetMode,
              let height = parsedHeight,
              let width = parsedWidth,
              let thickness = parsedThickness,
              let angle = parsedAngle else { return }

        let role = initialProps?.role ?? .board

        // a field shows six digits: one that was not touched keeps the file's exact number
        func exact(_ value: Double, _ field: String, _ old: Double?) -> Double {
            guard let old, field == formatMillimetres(old) else { return value }
            return old
        }

        let built = TextProps(role: role,
                              text: text,
                              layer: layer,
                              width: exact(width, widthText, initialProps?.width),
                              height: exact(height, heightText, initialProps?.height),
                              thickness: automaticThickness ? 0 : exact(thickness, thicknessText, initialProps?.thickness),
                              angle: exact(angle, angleText, initialProps?.angle),
                              hAlign: hAlign,
                              vAlign: vAlign,
                              bold: bold,
                              italic: italic,
                              mirrored: mirrored,
                              knockout: knockout,
                              visible: role.isFootprintText ? visible : true)

        switch mode {
        case .add:
            store.addText(built)
        case .edit(let item, let original):
            store.setTextProperties(item: item, original: original, props: built)
        }
        dismiss()
    }
}

// MARK: - Shape properties sheet

/// Sheet for editing an existing graphic shape's layer, line width and fill.
struct ShapePropertiesSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss

    @State private var loaded = false
    @State private var layer = 0
    @State private var widthText = "0.15"
    @State private var filled = false

    private var sheetState: ShapeSheetState? { store.shapeSheetState }
    private var layers: [LayerSlot] { store.board?.boardLayerSlots ?? [] }
    private var fillable: Bool { sheetState?.original.kind.isFillable == true }
    private var effectiveFilled: Bool { fillable && filled }

    private var parsedWidth: Double? {
        guard let v = parseDrawingNonNegative(widthText), v <= 100.0 else { return nil }
        return (v > 0.0 || effectiveFilled) ? v : nil
    }

    private var valid: Bool {
        parsedWidth != nil && layers.contains(where: { $0.boardLayer == layer })
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    Picker("Layer", selection: $layer) {
                        ForEach(layers) { slot in
                            HStack(spacing: 8) {
                                Circle()
                                    .fill(drawingSwiftColor(slot.color))
                                    .frame(width: 10, height: 10)
                                Text(slot.title)
                            }
                            .tag(slot.boardLayer)
                        }
                    }

                    HStack {
                        Text("Line width")
                        TextField("", text: $widthText)
                            .keyboardType(.decimalPad)
                            .multilineTextAlignment(.trailing)
                            .foregroundStyle(parsedWidth == nil ? Color.red : Color.primary)
                        Text(verbatim: "mm")
                            .foregroundStyle(.secondary)
                    }

                    if fillable {
                        Toggle("Filled", isOn: Binding(get: { filled }, set: { next in
                            filled = next
                            if !next && parseDrawingNonNegative(widthText) == 0.0 {
                                widthText = formatMillimetres(0.15)
                            }
                        }))
                    }
                }
            }
            .navigationTitle("Shape properties")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }

                ToolbarItem(placement: .confirmationAction) {
                    Button("Apply") {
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

    private func loadInitial() {
        guard !loaded, let original = sheetState?.original else { return }

        loaded = true
        layer = original.layer
        widthText = formatMillimetres(original.width)
        filled = original.filled
    }

    private func apply() {
        guard valid, let sheet = sheetState, let width = parsedWidth else { return }

        let built = ShapeProps(kind: sheet.original.kind,
                               layer: layer,
                               width: width,
                               filled: effectiveFilled)
        store.setShapeProperties(item: sheet.item, original: sheet.original, props: built)
        dismiss()
    }
}
