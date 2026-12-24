// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Small calculators (KiCad's PCB calculator and a few more). The tools, their fields and results come
// from the core (core/src/calc_tools.cpp); here is only the form around them.

import SwiftUI

struct CalculatorTool: Decodable, Identifiable {
    struct Field: Decodable {
        enum Kind: String, Decodable {
            case number, value, text, choice
        }

        let key: String
        let label: String
        let unit: String
        let value: String
        let kind: Kind
        let choices: [String]
    }

    let id: String
    let name: String
    let note: String
    let fields: [Field]

    /// SF Symbol of the tool.
    var icon: String {
        switch id {
        case "track": return "arrow.left.and.right"
        case "via": return "smallcircle.filled.circle"
        case "spacing": return "arrow.left.and.line.vertical.and.arrow.right"
        case "regulator": return "powerplug"
        case "divider": return "divide"
        case "led": return "lightbulb"
        case "rc": return "waveform.path"
        case "combine": return "plus.forwardslash.minus"
        case "sum": return "sum"
        case "eseries": return "list.number"
        case "colors": return "paintpalette"
        case "attenuator": return "arrow.down.right"
        case "wavelength": return "wave.3.right"
        case "cable": return "cable.connector"
        case "fusing": return "flame"
        case "classes": return "checkmark.seal"
        case "galvanic": return "drop"
        default: return "function"
        }
    }

    /// In the language of the app.
    static func all() -> [CalculatorTool] {
        guard let json = kp_calc_tools_json() else { return [] }

        return (try? JSONDecoder().decode([CalculatorTool].self, from: Data(String(cString: json).utf8))) ?? []
    }
}

struct CalculatorResult: Decodable {
    struct Row: Decodable {
        enum Kind: String, Decodable {
            case result, heading, note
        }

        let kind: Kind
        let label: String
        let value: String
        let color: Int
    }

    var error = ""
    /// Fields that count with the chosen options.
    var used: [Bool] = []
    var rows: [Row] = []

    static func of(tool index: Int, values: [String]) -> CalculatorResult {
        let texts = values.map { strdup($0) }

        defer { texts.forEach { free($0) } }

        let pointers = texts.map { UnsafePointer<CChar>($0) }
        let json = pointers.withUnsafeBufferPointer { kp_calc_tool_run_json(Int32(index), $0.baseAddress, Int32($0.count)) }

        guard let json else { return CalculatorResult() }

        return (try? JSONDecoder().decode(CalculatorResult.self, from: Data(String(cString: json).utf8))) ?? CalculatorResult()
    }
}

/// What was typed stays until the app is closed.
final class CalculatorModel: ObservableObject {
    static let shared = CalculatorModel()

    @Published var values: [String: [String]] = [:]

    func values(of tool: CalculatorTool) -> [String] {
        values[tool.id] ?? tool.fields.map(\.value)
    }
}

struct CalculatorsSheet: View {
    @Environment(\.dismiss) private var dismiss
    @State private var tools: [CalculatorTool] = []
    @State private var path: [String] = []

    var body: some View {
        NavigationStack(path: $path) {
            List(tools) { tool in
                NavigationLink(value: tool.id) {
                    Label(tool.name, systemImage: tool.icon)
                }
            }
            .navigationTitle("Calculators")
            .navigationBarTitleDisplayMode(.inline)
            .navigationDestination(for: String.self) { id in
                if let index = tools.firstIndex(where: { $0.id == id }) {
                    CalculatorForm(index: index, tool: tools[index])
                }
            }
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
        }
        .onAppear {
            guard tools.isEmpty else { return }

            tools = CalculatorTool.all()

            // -NetloomCalculator track (CI screenshot): this one is open
            if let id = UserDefaults.standard.string(forKey: "NetloomCalculator"), tools.contains(where: { $0.id == id }) {
                path = [id]
            }
        }
    }
}

private struct CalculatorForm: View {
    let index: Int
    let tool: CalculatorTool

    @ObservedObject private var model = CalculatorModel.shared

    var body: some View {
        let values = model.values(of: tool)
        let result = CalculatorResult.of(tool: index, values: values)

        Form {
            Section {
                ForEach(Array(tool.fields.enumerated()), id: \.element.key) { k, field in
                    if k >= result.used.count || result.used[k] {
                        row(of: field, text: binding(k))
                    }
                }
            } footer: {
                Text(verbatim: tool.note)
            }

            if result.error.isEmpty {
                ForEach(Array(groups(of: result.rows).enumerated()), id: \.offset) { _, group in
                    Section {
                        ForEach(Array(group.rows.enumerated()), id: \.offset) { _, row in
                            resultLine(row)
                        }
                    } header: {
                        Text(verbatim: group.title)
                    }
                }
            } else {
                Section {
                    Label(result.error, systemImage: "exclamationmark.triangle")
                        .foregroundStyle(.orange)
                }
            }

            Section {
                Button("Start values") { model.values[tool.id] = nil }
                    .disabled(model.values[tool.id] == nil)
            }
        }
        .scrollClosesKeyboard()
        .navigationTitle(tool.name)
        .navigationBarTitleDisplayMode(.inline)
    }

    private func binding(_ k: Int) -> Binding<String> {
        Binding(get: { model.values(of: tool)[k] },
                set: { text in
                    var values = model.values(of: tool)

                    if values[k] != text {
                        values[k] = text
                        model.values[tool.id] = values
                    }
                })
    }

    /// A heading opens a group.
    private func groups(of rows: [CalculatorResult.Row]) -> [(title: String, rows: [CalculatorResult.Row])] {
        var result: [(title: String, rows: [CalculatorResult.Row])] = []

        for row in rows {
            if row.kind == .heading {
                result.append((row.label, []))
            } else if result.isEmpty {
                result.append(("", [row]))
            } else {
                result[result.count - 1].rows.append(row)
            }
        }

        return result
    }

    @ViewBuilder
    private func row(of field: CalculatorTool.Field, text: Binding<String>) -> some View {
        if field.kind == .choice {
            Picker(selection: text) {
                ForEach(Array(field.choices.enumerated()), id: \.offset) { k, choice in
                    Text(verbatim: choice).tag(String(k))
                }
            } label: {
                Text(verbatim: field.label)
            }
        } else {
            HStack {
                Text(verbatim: field.label)
                Spacer(minLength: 12)
                TextField("", text: text)
                    .keyboardType(field.kind == .number && field.unit != "°C" ? .decimalPad : .numbersAndPunctuation)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                    .multilineTextAlignment(.trailing)
                    .monospacedDigit()
                    .frame(minWidth: 80, maxWidth: field.kind == .text ? .infinity : 130)
                    .accessibilityLabel(Text(verbatim: field.label))

                if !field.unit.isEmpty {
                    Text(verbatim: field.unit)
                        .foregroundStyle(.secondary)
                        .frame(minWidth: 32, alignment: .leading)
                }
            }
        }
    }

    @ViewBuilder
    private func resultLine(_ row: CalculatorResult.Row) -> some View {
        if row.kind == .note {
            Text(verbatim: row.value)
                .font(.footnote)
                .foregroundStyle(.secondary)
        } else {
            HStack(alignment: .firstTextBaseline) {
                Text(verbatim: row.label)
                Spacer(minLength: 12)

                if row.color >= 0 {
                    RoundedRectangle(cornerRadius: 3)
                        .fill(Color(red: Double(row.color >> 16 & 255) / 255, green: Double(row.color >> 8 & 255) / 255,
                                    blue: Double(row.color & 255) / 255))
                        .overlay(RoundedRectangle(cornerRadius: 3).stroke(Color.secondary.opacity(0.5), lineWidth: 0.5))
                        .frame(width: 28, height: 14)
                        .accessibilityHidden(true)
                }

                Text(verbatim: row.value)
                    .monospacedDigit()
                    .multilineTextAlignment(.trailing)
                    .textSelection(.enabled)
            }
            .accessibilityElement(children: .combine)
        }
    }
}

extension View {
    /// The number pad of a telephone has no key that closes it: scrolling does. The keyboard of an iPad has one,
    /// and there the first touch on a button of the sheet closed it, the sheet moved and the touch was lost.
    @ViewBuilder
    func scrollClosesKeyboard() -> some View {
        if UIDevice.current.userInterfaceIdiom == .pad {
            self
        } else {
            scrollDismissesKeyboard(.interactively)
        }
    }
}
