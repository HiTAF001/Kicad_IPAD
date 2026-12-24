// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Length limits per net class (shortest, longest, greatest difference, vias), kept as rules in the project's
// .kicad_dru (core/src/length_rules.h). The design rule checks of KiCad and Netloom use them, and the length
// tool (TuneViews.swift) takes its target from them.

import SwiftUI

struct LengthRulesSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @State private var model: NetClassImpedance?

    var body: some View {
        NavigationStack {
            Group {
                if let model {
                    LengthRulesList(model: model)
                } else {
                    Text("Open a board to set length limits for its net classes.")
                        .foregroundStyle(.secondary)
                        .padding()
                }
            }
            .navigationTitle("Length limits")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
        }
        .onAppear {
            if model == nil {
                model = store.netClassImpedance()
            }
        }
    }
}

private func millimetres(_ v: Double) -> String { String(format: "%.3f mm", v) }

/// As the rule has it: up to four decimals.
private func number(_ v: Double) -> String {
    var s = String(format: "%.4f", v)

    while s.hasSuffix("0") {
        s.removeLast()
    }

    return s.hasSuffix(".") ? String(s.dropLast()) : s
}

private struct LengthRulesList: View {
    @EnvironmentObject private var store: BoardStore
    @ObservedObject var model: NetClassImpedance
    @State private var demoClass = false

    /// -NetloomLengthClass YES (CI screenshot): the class with limits is opened
    private var demoIndex: Int { model.limits.firstIndex(where: \.isSet) ?? 0 }

    var body: some View {
        Form {
            Section {
                ForEach(model.classes.indices, id: \.self) { i in
                    NavigationLink {
                        LengthLimitsView(model: model, index: i)
                    } label: {
                        VStack(alignment: .leading, spacing: 2) {
                            HStack {
                                Text(verbatim: model.classes[i])
                                Spacer()
                                Text(verbatim: summary(model.limits[i]))
                                    .foregroundStyle(.secondary)
                                    .monospacedDigit()
                            }

                            now(model.range(for: i))
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                    }
                }
            } header: {
                Text("Net classes")
            } footer: {
                if store.projectRulesName == nil {
                    Text("No project file next to the board: only the Default class is known.")
                }
            }

            DesignRulesSection(model: model) {
                Text("Each class with limits becomes a rule in the project's custom rules (.kicad_dru). The design rule checks of KiCad and Netloom use it, and the length tool takes its target from it; other rules in the file stay as they are.")
            }
        }
        .navigationDestination(isPresented: $demoClass) {
            LengthLimitsView(model: model, index: demoIndex)
        }
        .onAppear {
            if !demoClass, UserDefaults.standard.bool(forKey: "NetloomLengthClass") {
                demoClass = true
            }
        }
    }

    @ViewBuilder
    private func now(_ r: (nets: Int, shortest: Double, longest: Double)) -> some View {
        if r.nets == 0 {
            Text("No tracks yet")
        } else {
            let shortest = millimetres(r.shortest), longest = millimetres(r.longest)
            Text("\(Int(r.nets)) nets, \(shortest) to \(longest)")
        }
    }

    private func summary(_ l: NetClassImpedance.Limits) -> String {
        var parts: [String] = []

        switch (l.shortest > 0, l.longest > 0) {
        case (true, true): parts.append("\(number(l.shortest)) – \(number(l.longest)) mm")
        case (true, false): parts.append("≥ \(number(l.shortest)) mm")
        case (false, true): parts.append("≤ \(number(l.longest)) mm")
        case (false, false): break
        }

        if l.difference > 0 {
            parts.append("Δ ≤ \(number(l.difference)) mm")
        }

        if l.vias >= 0 {
            parts.append(String(localized: "Vias: \(Int(l.vias))"))
        }

        return parts.isEmpty ? String(localized: "No limits") : parts.joined(separator: " · ")
    }
}

/// The limits of one net class, and how long its nets are now.
private struct LengthLimitsView: View {
    @ObservedObject var model: NetClassImpedance
    let index: Int

    @State private var shortest = ""
    @State private var longest = ""
    @State private var difference = ""
    @State private var vias = ""
    @State private var inPairs = true
    @State private var loaded = false
    @State private var lengths: [NetClassImpedance.NetLength] = []

    var body: some View {
        Form {
            Section {
                field(LocalizedStringKey("Shortest"), $shortest, unit: "mm")
                field(LocalizedStringKey("Longest"), $longest, unit: "mm")
                field(LocalizedStringKey("Largest difference"), $difference, unit: "mm")
                Toggle("Only between the two tracks of a pair", isOn: $inPairs)
                field(LocalizedStringKey("Most vias"), $vias, unit: "")
            } header: {
                Text("Limits")
            } footer: {
                Text("Leave a field empty for no limit. Without the switch, each net is compared with the longest one of the class.")
            }

            if !lengths.isEmpty {
                Section {
                    ForEach(lengths) { net in
                        HStack {
                            Text(verbatim: net.name)
                                .lineLimit(1)
                                .truncationMode(.middle)
                            Spacer()
                            Text(verbatim: millimetres(net.length))
                                .monospacedDigit()
                                .foregroundStyle(isOutside(net.length) ? Color.red : Color.secondary)
                        }
                    }
                } header: {
                    Text("Lengths now")
                }
            }
        }
        .navigationTitle(Text(verbatim: model.classes[index]))
        .onAppear {
            guard !loaded else { return }

            loaded = true
            let l = model.limits[index]
            shortest = l.shortest > 0 ? number(l.shortest) : ""
            longest = l.longest > 0 ? number(l.longest) : ""
            difference = l.difference > 0 ? number(l.difference) : ""
            vias = l.vias >= 0 ? String(l.vias) : ""
            inPairs = l.inPairs
            lengths = model.lengths(for: index)
        }
        .onChange(of: [shortest, longest, difference, vias, inPairs ? "1" : "0"]) { _ in
            var l = NetClassImpedance.Limits()
            l.shortest = parseMillimetres(shortest) ?? 0
            l.longest = parseMillimetres(longest) ?? 0
            l.difference = parseMillimetres(difference) ?? 0
            l.inPairs = inPairs
            l.vias = Int(vias.trimmingCharacters(in: .whitespaces)).map { min(max($0, 0), 100_000) } ?? -1
            model.setLimits(l, for: index)
        }
    }

    private func isOutside(_ length: Double) -> Bool {
        let l = model.limits[index]
        return length < l.shortest - 1e-4 || (l.longest > 0 && length > l.longest + 1e-4)
    }

    private func field(_ title: LocalizedStringKey, _ text: Binding<String>, unit: String) -> some View {
        HStack {
            Text(title)
            Spacer()
            TextField(title, text: text, prompt: Text(verbatim: "–"))
                .numberKeyboard()
                .multilineTextAlignment(.trailing)
                .frame(maxWidth: 110)
            Text(verbatim: unit)
                .foregroundStyle(.secondary)
                .frame(minWidth: 28, alignment: .leading)
        }
    }
}
