// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Footprint libraries for placing parts and for "Update PCB from Schematic": a folder the user
// picked (a KiCad footprints folder with <Library>.pretty folders, or one .pretty folder) and
// the example footprints that ship with the app.

import Foundation

/// A footprint read from its library file.
struct LibraryFootprint: Sendable {
    /// "Library:Name", as KiCad writes it on the board.
    let id: String
    let text: Data
}

/// One .pretty library (url nil = the examples built into the app).
struct FootprintLibraryEntry: Identifiable, Hashable, Sendable {
    let name: String
    let url: URL?

    var id: String { name }
}

/// The .kicad_mod files bundled with the app.
enum BuiltInFootprints {
    static let files: [URL] = {
        guard let root = Bundle.main.resourceURL,
              let walker = FileManager.default.enumerator(at: root, includingPropertiesForKeys: nil) else { return [] }

        var out: [URL] = []

        for case let url as URL in walker where url.pathExtension.lowercased() == "kicad_mod" {
            out.append(url)
        }

        return out.sorted { $0.lastPathComponent < $1.lastPathComponent }
    }()
}

/// What a background task needs to read footprints (a snapshot of FootprintLibrary).
struct FootprintSource: Sendable {
    let root: URL?
    let libraries: [FootprintLibraryEntry]

    /// Reads "Library:Name"; nil when the library or the file is not there.
    func read(_ id: String) -> LibraryFootprint? {
        let parts = id.split(separator: ":", maxSplits: 1).map(String.init)

        guard parts.count == 2 else { return nil }

        return read(library: parts[0], name: parts[1])
    }

    func read(library: String, name: String) -> LibraryFootprint? {
        guard let entry = libraries.first(where: { $0.name == library }) else { return nil }

        let file: URL

        if let url = entry.url {
            file = url.appendingPathComponent(name + ".kicad_mod")
        } else if let bundled = BuiltInFootprints.files.first(where: { $0.deletingPathExtension().lastPathComponent == name }) {
            file = bundled
        } else {
            return nil
        }

        let scoped = entry.url != nil && (root?.startAccessingSecurityScopedResource() ?? false)
        defer {
            if scoped {
                root?.stopAccessingSecurityScopedResource()
            }
        }

        guard let data = try? Data(contentsOf: file), !data.isEmpty else { return nil }

        return LibraryFootprint(id: "\(library):\(name)", text: data)
    }
}

/// The footprint folder the user picked (kept across launches) and its libraries.
@MainActor
final class FootprintLibrary: ObservableObject {
    @Published private(set) var folderName: String?
    @Published private(set) var libraries: [FootprintLibraryEntry] = []
    @Published private(set) var problem: String?

    private var root: URL?
    private var footprintCache: [String: [String]] = [:]

    static let builtInName = "Netloom"
    private static let bookmarkKey = "NetloomFootprintFolder"

    init() {
        if let data = UserDefaults.standard.data(forKey: Self.bookmarkKey) {
            var stale = false

            if let url = try? URL(resolvingBookmarkData: data, options: [], relativeTo: nil, bookmarkDataIsStale: &stale) {
                root = url

                if stale {
                    saveBookmark(url)
                }
            }
        }

        scan()
    }

    var source: FootprintSource { FootprintSource(root: root, libraries: libraries) }

    /// The first library from the picked folder (else the examples).
    var firstLibraryName: String { libraries.first { $0.url != nil }?.name ?? Self.builtInName }

    /// A folder picked in the file browser.
    func choose(_ url: URL) {
        root = url
        saveBookmark(url)
        footprintCache = [:]
        scan()
    }

    /// Footprint names of a library, sorted.
    func footprints(in library: FootprintLibraryEntry) -> [String] {
        if let cached = footprintCache[library.name] {
            return cached
        }

        var names: [String] = []

        if let url = library.url {
            let scoped = root?.startAccessingSecurityScopedResource() ?? false
            defer {
                if scoped {
                    root?.stopAccessingSecurityScopedResource()
                }
            }

            let files = (try? FileManager.default.contentsOfDirectory(at: url, includingPropertiesForKeys: nil,
                                                                      options: [.skipsHiddenFiles])) ?? []
            names = files.filter { $0.pathExtension.lowercased() == "kicad_mod" }
                .map { $0.deletingPathExtension().lastPathComponent }
        } else {
            names = BuiltInFootprints.files.map { $0.deletingPathExtension().lastPathComponent }
        }

        names.sort { $0.localizedStandardCompare($1) == .orderedAscending }
        footprintCache[library.name] = names
        return names
    }

    private func saveBookmark(_ url: URL) {
        let scoped = url.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                url.stopAccessingSecurityScopedResource()
            }
        }

        if let data = try? url.bookmarkData(options: [], includingResourceValuesForKeys: nil, relativeTo: nil) {
            UserDefaults.standard.set(data, forKey: Self.bookmarkKey)
        }
    }

    private func scan() {
        var found = [FootprintLibraryEntry(name: Self.builtInName, url: nil)]
        problem = nil
        folderName = root?.lastPathComponent

        if let root {
            let libs = Self.prettyFolders(in: root)

            if libs.isEmpty {
                problem = String(localized: "No footprint libraries (.pretty folders) were found in this folder.")
            }

            found += libs.filter { $0.name != Self.builtInName }
        }

        libraries = found
    }

    /// .pretty folders: the picked folder itself, its sub-folders or theirs.
    private static func prettyFolders(in root: URL) -> [FootprintLibraryEntry] {
        let scoped = root.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                root.stopAccessingSecurityScopedResource()
            }
        }

        func isPretty(_ url: URL) -> Bool { url.pathExtension.lowercased() == "pretty" }
        func entry(_ url: URL) -> FootprintLibraryEntry {
            FootprintLibraryEntry(name: url.deletingPathExtension().lastPathComponent, url: url)
        }
        func children(_ url: URL) -> [URL] {
            (try? FileManager.default.contentsOfDirectory(at: url, includingPropertiesForKeys: [.isDirectoryKey],
                                                          options: [.skipsHiddenFiles])) ?? []
        }
        func isFolder(_ url: URL) -> Bool {
            (try? url.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true
        }

        if isPretty(root) {
            return [entry(root)]
        }

        var out: [FootprintLibraryEntry] = []

        for child in children(root) {
            if isPretty(child) {
                out.append(entry(child))
            } else if isFolder(child) {
                out += children(child).filter(isPretty).map(entry)
            }
        }

        var seen = Set<String>()
        return out.filter { seen.insert($0.name).inserted }
            .sorted { $0.name.localizedStandardCompare($1.name) == .orderedAscending }
    }
}
