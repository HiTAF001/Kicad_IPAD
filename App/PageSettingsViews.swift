// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Page settings (KiCad's File > Page Settings): paper size and title block of the board or the open
// sheet, and the drawing sheet the project uses.

import SwiftUI

/// Paper and title block of a board or a sheet.
struct PageSettings: Equatable {
    /// KiCad's name; `custom` = its own width and height.
    var paper = "A4"
    /// mm, as the page lies.
    var width = 297.0
    var height = 210.0
    var title = ""
    var date = ""
    var revision = ""
    var company = ""
    var comments = [String](repeating: "", count: 9)

    static let custom = "User"
}

struct PageSettingsSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss

    @State private var before: PageSettings?
    @State private var page = PageSettings()
    @State private var portrait = false
    @State private var widthText = ""
    @State private var heightText = ""
    @State private var shownComments = 4
    @State private var everySheet = false

    private var isCustom: Bool { page.paper == PageSettings.custom }

    /// What the form says; nil while a size of one's own is not a number.
    private var edited: PageSettings? {
        var result = page

        if isCustom {
            guard let w = number(widthText), let h = number(heightText) else { return nil }

            // what is shown is rounded: a size nobody touched stays as it is
            result.width = before.map { widthText == formatMillimetres($0.width) ? $0.width : w } ?? w
            result.height = before.map { heightText == formatMillimetres($0.height) ? $0.height : h } ?? h
        } else if let size = LoadedBoard.paperSize(page.paper) {
            result.width = portrait ? size.height : size.width
            result.height = portrait ? size.width : size.height
        }

        return result
    }

    var body: some View {
        NavigationStack {
            Form {
                paperSection
                titleSection
                commentSection

                if store.pageSheetCount > 1 {
                    Section {
                        Toggle("Change on every sheet", isOn: $everySheet)
                    } footer: {
                        Text("Only what you change here is changed on the other sheets.")
                    }
                }

                drawingSheetSection
            }
            .navigationTitle("Page settings")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Apply") { apply() }
                        .disabled(edited == nil || edited == before || !store.canEdit)
                }
            }
            .onAppear { load() }
        }
        .presentationDetents([.large])
    }

    private var paperSection: some View {
        Section {
            Picker("Paper", selection: $page.paper) {
                ForEach(LoadedBoard.paperNames, id: \.self) { name in
                    if name == PageSettings.custom {
                        Text("Custom size").tag(name)
                    } else {
                        Text(verbatim: name).tag(name)
                    }
                }
            }
            .onChange(of: page.paper) { name in
                // a size of one's own starts from the page as it is
                guard name == PageSettings.custom, widthText.isEmpty || heightText.isEmpty else { return }

                widthText = formatMillimetres(page.width)
                heightText = formatMillimetres(page.height)
            }

            if isCustom {
                numberRow("Width", $widthText)
                numberRow("Height", $heightText)
            } else {
                Toggle("Portrait", isOn: $portrait)

                if let edited {
                    HStack {
                        Text("Size")
                        Spacer()
                        Text(verbatim: "\(formatMillimetres(edited.width)) × \(formatMillimetres(edited.height)) mm")
                            .foregroundStyle(.secondary)
                    }
                }
            }
        } header: {
            Text("Paper")
        }
    }

    private var titleSection: some View {
        Section {
            row("Title", $page.title)

            HStack {
                Text("Date")
                TextField("", text: $page.date)
                    .multilineTextAlignment(.trailing)
                    .accessibilityLabel("Date")
                Button("Today") { page.date = Self.today }
                    .buttonStyle(.borderless)
            }

            row("Revision", $page.revision)
            row("Company", $page.company)
        } header: {
            Text("Title block")
        }
    }

    private var commentSection: some View {
        Section {
            ForEach(0..<shownComments, id: \.self) { k in
                TextField("Comment \(Int(k + 1))", text: $page.comments[k])
            }

            if shownComments < page.comments.count {
                Button("More comments") { shownComments = page.comments.count }
            }
        } header: {
            Text("Comments")
        }
    }

    private var drawingSheetSection: some View {
        Section {
            HStack {
                Text("Drawing sheet")
                Spacer()

                if let name = store.board?.drawingSheetName, !name.isEmpty {
                    Text(verbatim: name)
                        .foregroundStyle(.secondary)
                } else {
                    Text("KiCad's own")
                        .foregroundStyle(.secondary)
                }
            }

            if let note = store.board?.drawingSheetNote, !note.isEmpty {
                Label {
                    Text(verbatim: note)
                } icon: {
                    Image(systemName: "exclamationmark.triangle.fill")
                }
                .foregroundStyle(.orange)
                .font(.callout)
            }
        } footer: {
            if store.isSchematicView {
                Text("The border and title block around the page. The project file says which one.")
            } else {
                Text("The border and title block of the board show in its PDF.")
            }
        }
    }

    private func row(_ label: LocalizedStringKey, _ value: Binding<String>) -> some View {
        HStack {
            Text(label)
            TextField("", text: value)
                .multilineTextAlignment(.trailing)
                .accessibilityLabel(Text(label))
        }
    }

    private func numberRow(_ label: LocalizedStringKey, _ value: Binding<String>) -> some View {
        HStack {
            Text(label)
            TextField("", text: value)
                .keyboardType(.decimalPad)
                .multilineTextAlignment(.trailing)
                .foregroundStyle(number(value.wrappedValue) == nil ? Color.red : Color.primary)
                .accessibilityLabel(Text(label))
            Text(verbatim: "mm")
                .foregroundStyle(.secondary)
        }
    }

    private func number(_ text: String) -> Double? {
        guard let v = Double(text.trimmingCharacters(in: .whitespaces).replacingOccurrences(of: ",", with: ".")),
              v.isFinite, v > 0 else { return nil }

        return v
    }

    /// As KiCad's own button writes it.
    private static var today: String {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.dateFormat = "yyyy-MM-dd"
        return formatter.string(from: Date())
    }

    private func load() {
        guard before == nil, let now = store.board?.pageSettings else { return }

        before = now
        page = now
        portrait = now.paper != PageSettings.custom && now.height > now.width

        if now.paper == PageSettings.custom {
            widthText = formatMillimetres(now.width)
            heightText = formatMillimetres(now.height)
        }

        shownComments = now.comments.dropFirst(4).contains { !$0.isEmpty } ? now.comments.count : 4
    }

    private func apply() {
        guard let edited, edited != before, store.canEdit else { return }

        // a size KiCad does not take keeps the form open, with the reason
        if store.setPage(edited, everySheet: everySheet) {
            dismiss()
        }
    }
}
