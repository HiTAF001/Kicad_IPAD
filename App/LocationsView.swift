// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import SwiftUI
import UniformTypeIdentifiers

/// Recent projects and the folders linked from any storage in the Files app, with the KiCad
/// projects found in them.
struct LocationsSheet: View {
    @EnvironmentObject private var locations: LocationStore
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss
    @State private var showPicker = false
    @State private var path: [UUID] = []
    @State private var problem: String?

    var body: some View {
        NavigationStack(path: $path) {
            List {
                if !locations.recents.isEmpty {
                    Section("Recent") {
                        ForEach(locations.recents) { item in
                            Button {
                                open(item)
                            } label: {
                                RecentRow(item: item)
                            }
                        }
                        .onDelete { offsets in
                            locations.removeRecents(at: offsets)
                        }
                    }
                }

                Section {
                    ForEach(locations.locations) { location in
                        NavigationLink(value: location.id) {
                            LocationRow(location: location)
                        }
                    }
                    .onDelete { offsets in
                        locations.removeLocations(at: offsets)
                    }

                    Button {
                        showPicker = true
                    } label: {
                        Label("Link a folder", systemImage: "plus.circle")
                    }
                } header: {
                    Text("Locations")
                } footer: {
                    Text("Link a folder from any storage the Files app shows: iCloud Drive, OneDrive, Google Drive, Dropbox, a server or a USB drive. Netloom opens and saves the files right there and does not upload them anywhere itself. Removing a location removes only the link, not your files.")
                }
            }
            .navigationTitle("Projects and locations")
            .navigationBarTitleDisplayMode(.inline)
            .navigationDestination(for: UUID.self) { id in
                if let location = locations.locations.first(where: { $0.id == id }) {
                    LocationProjectsView(location: location) { entry in
                        open(entry, in: location)
                    }
                }
            }
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") {
                        dismiss()
                    }
                }
            }
            .fileImporter(isPresented: $showPicker, allowedContentTypes: [.folder]) { result in
                switch result {
                case .success(let url):
                    locations.add(url)
                case .failure(let error):
                    problem = error.localizedDescription
                }
            }
            .alert("The item cannot be opened",
                   isPresented: Binding(get: { problem != nil || locations.lastProblem != nil },
                                        set: { if !$0 { problem = nil; locations.lastProblem = nil } })) {
                Button("OK", role: .cancel) {}
            } message: {
                Text(problem ?? locations.lastProblem ?? "")
            }
            .onAppear {
                // -NetloomPanel location (CI screenshot): the projects of the first location
                if UserDefaults.standard.string(forKey: "NetloomPanel") == "location", path.isEmpty,
                   let first = locations.locations.first {
                    path = [first.id]
                }
            }
        }
    }

    private func open(_ item: RecentItem) {
        guard locations.url(of: item) != nil else {
            problem = String(localized: "“\(item.name)” cannot be reached any more. It may have been moved, renamed or deleted.")
            return
        }

        dismiss()

        // let the sheet go away first: opening may ask about unsaved edits
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.4) {
            if let message = locations.open(item, in: store) {
                store.errorMessage = message
            }
        }
    }

    private func open(_ entry: ProjectEntry, in location: ProjectLocation) {
        guard let url = locations.folder(of: entry, in: location) else {
            problem = String(localized: "The folder cannot be reached. It may have been moved, renamed or deleted, or its storage app may be signed out.")
            return
        }

        locations.noteOpened(entry, in: location)
        dismiss()

        DispatchQueue.main.asyncAfter(deadline: .now() + 0.4) {
            store.open(url: url)
        }
    }
}

/// The KiCad projects found in one location.
private struct LocationProjectsView: View {
    @EnvironmentObject private var locations: LocationStore
    let location: ProjectLocation
    let openProject: (ProjectEntry) -> Void

    private var entries: [ProjectEntry] { locations.projects[location.id] ?? [] }
    private var isScanning: Bool { locations.scanning.contains(location.id) }

    var body: some View {
        List {
            if let problem = locations.problems[location.id] {
                Section {
                    Label(problem, systemImage: "exclamationmark.triangle")
                        .foregroundStyle(.orange)
                }
            }

            if entries.isEmpty && !isScanning && locations.problems[location.id] == nil {
                Section {
                    Text("No KiCad projects were found in this folder.")
                        .foregroundStyle(.secondary)
                }
            }

            if !entries.isEmpty {
                Section {
                    ForEach(entries) { entry in
                        Button {
                            openProject(entry)
                        } label: {
                            ProjectRow(entry: entry)
                        }
                    }
                } footer: {
                    Text("Files that are only in the cloud download when you open the project.")
                }
            }
        }
        .overlay {
            if isScanning && entries.isEmpty {
                ProgressView {
                    Text("Looking for projects…")
                }
            }
        }
        .navigationTitle(location.name)
        .navigationBarTitleDisplayMode(.inline)
        .toolbar {
            ToolbarItem(placement: .primaryAction) {
                Button {
                    locations.refresh(location)
                } label: {
                    Label("Refresh", systemImage: "arrow.clockwise")
                }
                .disabled(isScanning)
            }
        }
        .onAppear {
            locations.refresh(location)
        }
    }
}

private struct LocationRow: View {
    @EnvironmentObject private var locations: LocationStore
    let location: ProjectLocation

    var body: some View {
        HStack(spacing: 12) {
            Image(systemName: "folder")
                .font(.title3)
                .foregroundStyle(.tint)
                .frame(width: 28)

            VStack(alignment: .leading, spacing: 2) {
                Text(location.name)

                if let found = locations.projects[location.id] {
                    Text("Projects: \(found.count)")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
        }
    }
}

private struct ProjectRow: View {
    let entry: ProjectEntry

    var body: some View {
        HStack(spacing: 12) {
            Image(systemName: entry.hasBoard ? "cpu" : "flowchart")
                .font(.title3)
                .foregroundStyle(.tint)
                .frame(width: 28)

            // Concrete colours: inside a List button the hierarchical .primary /
            // .secondary styles resolve to the tint, which made every row red.
            VStack(alignment: .leading, spacing: 2) {
                Text(entry.name)
                    .foregroundStyle(Color.primary)

                Text(verbatim: summary)
                    .font(.caption)
                    .foregroundStyle(Color.secondary)
                    .lineLimit(1)
                    .truncationMode(.middle)
            }

            Spacer(minLength: 8)

            if entry.inCloud {
                Image(systemName: "icloud.and.arrow.down")
                    .foregroundStyle(Color.secondary)
                    .accessibilityLabel("Not downloaded yet")
            }

            if let modified = entry.modified {
                Text(modified.formatted(date: .abbreviated, time: .shortened))
                    .font(.caption)
                    .foregroundStyle(Color.secondary)
            }
        }
    }

    /// "Board · Schematic · folder/path" on one line.
    private var summary: String {
        var parts: [String] = []

        if entry.hasBoard {
            parts.append(String(localized: "Board"))
        }

        if entry.hasSchematic {
            parts.append(String(localized: "Schematic"))
        }

        if !entry.relativePath.isEmpty {
            parts.append(entry.relativePath)
        }

        return parts.joined(separator: " · ")
    }
}

private struct RecentRow: View {
    @EnvironmentObject private var locations: LocationStore
    let item: RecentItem

    var body: some View {
        HStack(spacing: 12) {
            Image(systemName: item.isFolder ? "folder" : "doc")
                .font(.title3)
                .foregroundStyle(.tint)
                .frame(width: 28)

            VStack(alignment: .leading, spacing: 2) {
                Text(item.name)
                    .foregroundStyle(Color.primary)

                Text(locations.placeName(of: item))
                    .font(.caption)
                    .foregroundStyle(Color.secondary)
                    .lineLimit(1)
            }

            Spacer(minLength: 8)

            Text(item.opened.formatted(date: .abbreviated, time: .omitted))
                .font(.caption)
                .foregroundStyle(Color.secondary)
        }
    }
}
