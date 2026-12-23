// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import SwiftUI

/// Floating card describing the selected item, with net highlight and focus actions.
struct SelectionCard: View {
    @EnvironmentObject private var store: BoardStore
    let selection: Selection

    private var hasNet: Bool { selection.item.net > 0 }
    private var isNetOnly: Bool { selection.item.itemType == .nothing }

    private var showsNetSection: Bool {
        store.highlightWholeNet && !isNetOnly && selection.netInfo != nil
    }

    private var rowCount: Int {
        selection.info.rows.count + (showsNetSection ? (selection.netInfo?.rows.count ?? 0) + 2 : 0)
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            header

            Divider()

            // short descriptions size to their content; long ones scroll in a fixed area
            // (a bare ScrollView would stretch the card to the full screen height)
            if rowCount <= 13 {
                rows
            } else {
                ScrollView { rows }
                    .frame(height: 380)
            }

            Divider()

            actions
        }
        .frame(maxWidth: 380)
        .background(Color(uiColor: .systemBackground).opacity(0.97),
                    in: RoundedRectangle(cornerRadius: 16))
        .overlay(RoundedRectangle(cornerRadius: 16).stroke(Color(uiColor: .separator)))
        .shadow(color: .black.opacity(0.3), radius: 12, y: 4)
    }

    private var rows: some View {
        VStack(alignment: .leading, spacing: 6) {
            ForEach(selection.info.rows) { row in
                InfoRowView(row: row)
            }

            if store.highlightWholeNet, !isNetOnly, let netInfo = selection.netInfo {
                Divider().padding(.vertical, 4)

                Text("Net: \(netInfo.title)")
                    .font(.subheadline.weight(.semibold))

                ForEach(netInfo.rows) { row in
                    InfoRowView(row: row)
                }
            }
        }
        .padding(14)
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    private var header: some View {
        HStack(alignment: .firstTextBaseline, spacing: 10) {
            Image(systemName: icon)
                .foregroundStyle(.tint)

            VStack(alignment: .leading, spacing: 2) {
                Text(selection.info.title.isEmpty ? String(localized: "Selection") : selection.info.title)
                    .font(.headline)
                    .lineLimit(2)

                Text(kindName)
                    .font(.caption)
                    .foregroundStyle(Color(uiColor: .secondaryLabel))
            }

            Spacer()

            Button {
                store.clearSelection()
            } label: {
                Image(systemName: "xmark.circle.fill")
                    .font(.title3)
                    .foregroundStyle(Color(uiColor: .tertiaryLabel))
            }
            .buttonStyle(.plain)
            .accessibilityLabel("Close")
        }
        .padding(14)
    }

    private var actions: some View {
        VStack(alignment: .leading, spacing: 8) {
            FlowLayout {
                if hasNet && !isNetOnly {
                    Button {
                        store.highlightWholeNet.toggle()
                    } label: {
                        Label(store.highlightWholeNet ? "Highlight item" : "Highlight net",
                              systemImage: store.highlightWholeNet ? "scope" : "point.3.connected.trianglepath.dotted")
                            .font(.callout)
                    }
                    .buttonStyle(.bordered)
                }

                Button {
                    store.focusOnSelection()
                } label: {
                    Label("Focus", systemImage: "viewfinder")
                        .font(.callout)
                }
                .buttonStyle(.bordered)

                if let sheet = store.selectedSheetTarget {
                    Button {
                        store.openSheet(sheet)
                    } label: {
                        Label("Open sheet", systemImage: "arrow.down.right.square")
                            .font(.callout)
                    }
                    .buttonStyle(.borderedProminent)
                }

                let others = store.selectedNetOtherSheets

                if !others.isEmpty {
                    Menu {
                        ForEach(others) { sheet in
                            Button(sheet.page.isEmpty ? sheet.title : "\(sheet.title) (\(sheet.page))") {
                                store.showNetOnSheet(sheet.id)
                            }
                        }
                    } label: {
                        Label("Other sheets", systemImage: "rectangle.stack")
                            .font(.callout)
                    }
                    .buttonStyle(.bordered)
                }

                if selection.candidates.count > 1 {
                    Button {
                        store.nextCandidate()
                    } label: {
                        Label("\(selection.candidateIndex + 1)/\(selection.candidates.count)",
                              systemImage: "square.3.layers.3d.down.right")
                            .font(.callout)
                    }
                    .buttonStyle(.bordered)
                    .accessibilityLabel("Item underneath")
                }
            }

            if store.canShowInOtherView {
                ShowInOtherViewButton()
            }

            if store.schematicRenameItem != nil || store.schematicBus != nil || store.schematicNeedsFootprint {
                SchematicItemButtons()
            }

            if store.selectedEditableZone != nil && store.canEdit {
                Button {
                    store.openZoneProperties()
                } label: {
                    Label("Zone properties", systemImage: "slider.horizontal.3")
                        .font(.callout)
                }
                .buttonStyle(.bordered)
            }

            if store.selectedEditableTextProps != nil {
                Button {
                    store.openTextProperties()
                } label: {
                    Label("Text properties", systemImage: "slider.horizontal.3")
                        .font(.callout)
                }
                .buttonStyle(.bordered)
            }

            if store.selectedEditableShapeProps != nil {
                Button {
                    store.openShapeProperties()
                } label: {
                    Label("Shape properties", systemImage: "slider.horizontal.3")
                        .font(.callout)
                }
                .buttonStyle(.bordered)
            }
        }
        .padding(12)
    }

    private var kindName: String { itemKindName(selection.item.itemType) }
}

/// The name of a kind of item, as the cards show it.
func itemKindName(_ type: ItemType) -> String {
    switch type {
    case .pad: return String(localized: "Pad")
    case .via: return String(localized: "Via")
    case .track: return String(localized: "Track")
    case .arc: return String(localized: "Arc track")
    case .footprint: return String(localized: "Footprint")
    case .zone: return String(localized: "Copper zone")
    case .shape: return String(localized: "Graphic")
    case .text: return String(localized: "Text")
    case .nothing: return String(localized: "Net")
    case .schSymbol: return String(localized: "Symbol")
    case .schPin: return String(localized: "Pin")
    case .schWire: return String(localized: "Wire")
    case .schJunction: return String(localized: "Junction")
    case .schLabel: return String(localized: "Label")
    case .schSheet: return String(localized: "Sheet")
    case .schNote: return String(localized: "Note")
    case .schSheetPin: return String(localized: "Sheet pin")
    }
}

extension SelectionCard {
    private var icon: String {
        switch selection.item.itemType {
        case .pad: return "square.fill"
        case .via: return "circle.circle"
        case .track, .arc: return "point.topleft.down.curvedto.point.bottomright.up"
        case .footprint: return "cpu"
        case .zone: return "square.fill.on.square.fill"
        case .shape: return "pencil.and.outline"
        case .text: return "textformat"
        case .nothing: return "point.3.connected.trianglepath.dotted"
        case .schSymbol: return "cpu"
        case .schPin: return "line.diagonal"
        case .schWire: return "point.topleft.down.curvedto.point.bottomright.up"
        case .schJunction: return "circle.fill"
        case .schLabel: return "tag"
        case .schSheet: return "square.on.square"
        case .schNote: return "text.alignleft"
        case .schSheetPin: return "arrowtriangle.right"
        }
    }
}

/// Rows of views at their own width; a view that does not fit starts the next row, so that the
/// words of a button never break.
struct FlowLayout: Layout {
    var spacing: CGFloat = 8

    private func arrange(_ subviews: Subviews, width: CGFloat) -> (frames: [CGRect], size: CGSize) {
        var frames: [CGRect] = []
        var x: CGFloat = 0, y: CGFloat = 0, rowHeight: CGFloat = 0, widest: CGFloat = 0

        for view in subviews {
            var size = view.sizeThatFits(.unspecified)

            if size.width > width {
                size = view.sizeThatFits(ProposedViewSize(width: width, height: nil))
            }

            if x > 0 && x + size.width > width {
                x = 0
                y += rowHeight + spacing
                rowHeight = 0
            }

            frames.append(CGRect(origin: CGPoint(x: x, y: y), size: size))
            x += size.width + spacing
            widest = max(widest, x - spacing)
            rowHeight = max(rowHeight, size.height)
        }

        return (frames, CGSize(width: widest, height: y + rowHeight))
    }

    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        let width = proposal.width ?? .infinity
        let size = arrange(subviews, width: width).size
        return CGSize(width: width.isFinite ? width : size.width, height: size.height)
    }

    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        let frames = arrange(subviews, width: bounds.width).frames

        for (view, frame) in zip(subviews, frames) {
            view.place(at: CGPoint(x: bounds.minX + frame.minX, y: bounds.minY + frame.minY),
                       proposal: ProposedViewSize(frame.size))
        }
    }
}

/// "Show on board" / "Show in schematic": the same part in the other view of the project.
struct ShowInOtherViewButton: View {
    @EnvironmentObject private var store: BoardStore

    var body: some View {
        Button {
            store.showInOtherView()
        } label: {
            Label(store.isSchematicView ? String(localized: "Show on board") : String(localized: "Show in schematic"),
                  systemImage: store.isSchematicView ? "cpu" : "doc.plaintext")
                .font(.callout)
        }
        .buttonStyle(.bordered)
    }
}

/// The card of several selected items: how many, and what can be done with them together.
struct GroupCard: View {
    @EnvironmentObject private var store: BoardStore

    private var summary: String {
        var counts: [ItemType: Int] = [:]

        for item in store.multiSelection {
            counts[item.itemType, default: 0] += 1
        }

        return counts.sorted { $0.value > $1.value }
            .map { "\(itemKindName($0.key)) × \($0.value)" }
            .joined(separator: ", ")
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack(alignment: .firstTextBaseline, spacing: 10) {
                Image(systemName: "rectangle.dashed")
                    .foregroundStyle(.tint)

                VStack(alignment: .leading, spacing: 2) {
                    Text("\(store.multiSelection.count) items selected")
                        .font(.headline)

                    Text(summary)
                        .font(.caption)
                        .foregroundStyle(Color(uiColor: .secondaryLabel))
                        .lineLimit(2)
                }

                Spacer()

                Button {
                    store.clearGroup()
                } label: {
                    Image(systemName: "xmark.circle.fill")
                        .font(.title3)
                        .foregroundStyle(Color(uiColor: .tertiaryLabel))
                }
                .buttonStyle(.plain)
                .accessibilityLabel("Select none")
            }
            .padding(14)

            Divider()

            FlowLayout {
                Button {
                    store.focusOnGroup()
                } label: {
                    Label("Focus", systemImage: "viewfinder")
                        .font(.callout)
                }
                .buttonStyle(.bordered)

                if store.editMode && store.canEdit {
                    Button {
                        store.copyGroup()
                    } label: {
                        Label("Copy", systemImage: "doc.on.doc")
                            .font(.callout)
                    }
                    .buttonStyle(.bordered)

                    Button {
                        store.cutGroup()
                    } label: {
                        Label("Cut", systemImage: "scissors")
                            .font(.callout)
                    }
                    .buttonStyle(.bordered)
                }

                if store.canShowInOtherView {
                    ShowInOtherViewButton()
                }
            }
            .padding(12)
        }
        .frame(maxWidth: 380)
        .background(Color(uiColor: .systemBackground).opacity(0.97),
                    in: RoundedRectangle(cornerRadius: 16))
        .overlay(RoundedRectangle(cornerRadius: 16).stroke(Color(uiColor: .separator)))
        .shadow(color: .black.opacity(0.3), radius: 12, y: 4)
    }
}

private struct InfoRowView: View {
    let row: InfoRow

    var body: some View {
        HStack(alignment: .firstTextBaseline, spacing: 12) {
            Text(row.key)
                .font(.subheadline)
                .foregroundStyle(Color(uiColor: .secondaryLabel))
                .frame(width: 118, alignment: .leading)

            Text(row.value.wrappingName)
                .font(.subheadline)
                .foregroundStyle(Color(uiColor: .label))
                .frame(maxWidth: .infinity, alignment: .leading)
        }
    }
}

/// Bar shown while measuring.
struct MeasureBar: View {
    @EnvironmentObject private var store: BoardStore

    var body: some View {
        HStack(spacing: 12) {
            Image(systemName: "ruler")
                .foregroundStyle(.yellow)

            if let summary = store.measurementSummary {
                Text(summary)
                    .monospacedDigit()
                    .fontWeight(.semibold)

                if store.measureSnapA || store.measureSnapB {
                    Text("snapped to pad/via centre")
                        .font(.caption)
                        .foregroundStyle(Color(uiColor: .secondaryLabel))
                }
            } else if store.measureA != nil {
                Text("Tap the second point")
            } else {
                Text("Tap the first point to measure (snaps to pad and via centres)")
            }

            NamedIconButton(String(localized: "Reset measurement"),
                            systemImage: "arrow.counterclockwise") {
                store.clearMeasurement()
            }
            .disabled(store.measureA == nil)

            NamedIconButton(String(localized: "Close measurement"),
                            systemImage: "xmark.circle.fill",
                            tint: Color(uiColor: .tertiaryLabel)) {
                store.measureMode = false
            }
        }
        .font(.callout)
        .padding(.horizontal, 12)
        .padding(.vertical, 4)
        .floatingBarSurface()
    }
}
