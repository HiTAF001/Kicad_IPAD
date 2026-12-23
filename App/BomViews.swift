// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// The bill of materials of the open schematic: what to buy, over all its sheets. The core counts
// (kp_sch_bom, KiCad's rules); this shows the list, finds its parts and saves it as CSV.

import SwiftUI

struct BomPart: Identifiable {
    let id: Int
    let reference: String
    let sheet: Int
    let symbol: Int
}

struct BomLine: Identifiable {
    let id: Int
    /// As shown: "R1-R7,R9".
    let references: String
    let value: String
    let footprint: String
    let notFitted: Bool
    /// The user's own fields that are filled in, "MPN: RC0603".
    let details: [String]
    let parts: [BomPart]
}

struct Bom {
    let lines: [BomLine]
    let partCount: Int
    let unnumberedCount: Int
    let csv: Data
}

struct BomSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss

    @State private var grouped = true
    @State private var fittedOnly = false
    @State private var bom: Bom?
    @State private var shareURL: URL?
    @State private var showExporter = false

    private var fileName: String {
        store.documentName.replacingOccurrences(of: "/", with: "_") + "-bom.csv"
    }

    var body: some View {
        NavigationStack {
            List {
                Section {
                    Toggle("Equal parts on one line", isOn: $grouped)
                    Toggle("Leave out parts that are not fitted (DNP)", isOn: $fittedOnly)
                }

                if let bom {
                    if bom.unnumberedCount > 0 {
                        Label("\(bom.unnumberedCount) parts have no number yet. Annotate the schematic first.",
                              systemImage: "exclamationmark.triangle.fill")
                            .foregroundStyle(.orange)
                            .font(.callout)
                    }

                    if bom.lines.isEmpty {
                        Text("There are no parts to list.")
                            .foregroundStyle(.secondary)
                    } else {
                        Section {
                            ForEach(bom.lines) { line in
                                row(line)
                            }
                        } header: {
                            Text("\(bom.partCount) parts, \(bom.lines.count) lines")
                        } footer: {
                            Text("Tap a line to find its parts on the schematic.")
                        }
                    }
                } else {
                    ProgressView()
                        .frame(maxWidth: .infinity)
                }
            }
            .navigationTitle("Bill of materials")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Done") { dismiss() }
                }

                ToolbarItem(placement: .primaryAction) {
                    if let shareURL {
                        ShareLink(item: shareURL)
                    }
                }

                ToolbarItem(placement: .confirmationAction) {
                    Button("Save") { showExporter = true }
                        .disabled(bom?.lines.isEmpty != false)
                }
            }
            .fileSaver(isPresented: $showExporter, name: { fileName }, data: { bom?.csv ?? Data() }) { result in
                store.fabExportFinished(result)
            }
            .task(id: [grouped, fittedOnly]) { await make() }
        }
        .presentationDetents([.large])
    }

    /// One part is found at once; of several the user picks one.
    @ViewBuilder
    private func row(_ line: BomLine) -> some View {
        if line.parts.count == 1, let part = line.parts.first {
            Button {
                show(part)
            } label: {
                rowLabel(line)
            }
            .foregroundStyle(Color.primary)
        } else {
            Menu {
                ForEach(line.parts) { part in
                    Button {
                        show(part)
                    } label: {
                        Text(verbatim: part.reference)
                    }
                }
            } label: {
                rowLabel(line)
            }
            .foregroundStyle(Color.primary)
        }
    }

    private func rowLabel(_ line: BomLine) -> some View {
        HStack(alignment: .top, spacing: 12) {
            Text(verbatim: "\(line.parts.count)×")
                .font(.body.monospacedDigit().weight(.semibold))
                .frame(minWidth: 40, alignment: .trailing)

            VStack(alignment: .leading, spacing: 3) {
                Text(verbatim: line.value.isEmpty ? "–" : line.value)
                    .font(.body.weight(.medium))
                Text(verbatim: line.references.replacingOccurrences(of: ",", with: ", "))
                    .font(.callout)

                if !line.footprint.isEmpty {
                    Text(verbatim: line.footprint.split(separator: ":").last.map(String.init) ?? line.footprint)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }

                ForEach(line.details, id: \.self) { detail in
                    Text(verbatim: detail)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }

                if line.notFitted {
                    Text("Not fitted (DNP)")
                        .font(.caption.weight(.semibold))
                        .foregroundStyle(.red)
                }
            }
            .multilineTextAlignment(.leading)

            Spacer(minLength: 0)
        }
        .contentShape(Rectangle())
    }

    private func show(_ part: BomPart) {
        store.openSheet(part.sheet, then: .selectSymbol(part.symbol))
        dismiss()
    }

    private func make() async {
        guard let board = store.board, board.isSchematic else { return }

        let grouped = self.grouped, fittedOnly = self.fittedOnly
        let made = await Task.detached(priority: .userInitiated) {
            board.makeBom(grouped: grouped, fittedOnly: fittedOnly)
        }.value

        guard !Task.isCancelled else { return }

        bom = made
        shareURL = made.lines.isEmpty ? nil : writeForSharing(made.csv)
    }

    private func writeForSharing(_ data: Data) -> URL? {
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent("bom", isDirectory: true)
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
