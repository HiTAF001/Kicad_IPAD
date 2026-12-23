// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import Foundation
import SwiftUI

/// A folder the user linked from any storage the Files app shows (iCloud Drive, OneDrive,
/// Google Drive, Dropbox, a server, a USB drive ...). It is kept as a bookmark, so the app can
/// list and open its projects again without the file picker. Netloom itself never talks to the
/// storage service: the service's own app moves the files.
struct ProjectLocation: Identifiable, Codable, Equatable {
    var id: UUID
    var name: String
    var bookmark: Data
    var added: Date
}

/// A project or file opened recently: inside a linked location (by its path there) or picked
/// with the file picker (by a bookmark).
struct RecentItem: Identifiable, Codable, Equatable {
    var id: UUID
    var name: String
    var isFolder: Bool
    var locationID: UUID?
    var relativePath: String?
    var bookmark: Data?
    /// Where a picked item was when it was opened; tells two items of the same name apart.
    var path: String?
    var opened: Date
}

/// A KiCad project found in a location: a folder with a project, board or schematic file.
struct ProjectEntry: Identifiable, Equatable {
    var id: String { relativePath }
    let name: String
    /// The project folder relative to the location ("" = the location folder itself).
    let relativePath: String
    let hasBoard: Bool
    let hasSchematic: Bool
    let modified: Date?
    /// Some of its files are only in the cloud so far; they download when the project opens.
    let inCloud: Bool
}

/// The linked folders, the projects found in them and the recently opened items.
@MainActor
final class LocationStore: ObservableObject {
    @Published private(set) var locations: [ProjectLocation] = []
    @Published private(set) var recents: [RecentItem] = []
    @Published private(set) var projects: [UUID: [ProjectEntry]] = [:]
    @Published private(set) var scanning: Set<UUID> = []
    @Published private(set) var problems: [UUID: String] = [:]
    @Published var lastProblem: String?

    private static let locationsKey = "NetloomLocations"
    private static let recentsKey = "NetloomRecents"
    private static let maxRecents = 12

    /// Resolved location folders. Access stays open while the app runs, because the projects
    /// opened from them are read and saved later.
    private var roots: [UUID: URL] = [:]
    private var scopedRoots: Set<UUID> = []

    init() {
        let defaults = UserDefaults.standard
        let decoder = JSONDecoder()

        if let data = defaults.data(forKey: Self.locationsKey),
           let saved = try? decoder.decode([ProjectLocation].self, from: data) {
            locations = saved
        }

        if let data = defaults.data(forKey: Self.recentsKey),
           let saved = try? decoder.decode([RecentItem].self, from: data) {
            recents = saved
        }

        if defaults.bool(forKey: "NetloomDemoLocation") {
            addDemoLocation()
        }
    }

    // MARK: - Locations

    /// A folder picked in the file picker becomes a location (the same folder again only
    /// refreshes its link).
    func add(_ url: URL) {
        let scoped = url.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                url.stopAccessingSecurityScopedResource()
            }
        }

        guard let bookmark = try? url.bookmarkData(options: [], includingResourceValuesForKeys: nil, relativeTo: nil) else {
            lastProblem = String(localized: "The folder could not be linked.")
            return
        }

        let path = url.standardizedFileURL.path

        if let index = locations.firstIndex(where: { self.url(of: $0)?.standardizedFileURL.path == path }) {
            forgetRoot(locations[index].id)
            locations[index].bookmark = bookmark
            saveLocations()
            refresh(locations[index])
            return
        }

        let location = ProjectLocation(id: UUID(), name: url.lastPathComponent, bookmark: bookmark, added: Date())
        locations.append(location)
        saveLocations()
        refresh(location)
    }

    /// Removes the link only; the files stay where they are.
    func removeLocations(at offsets: IndexSet) {
        let removed = offsets.map { locations[$0] }

        for location in removed {
            forgetRoot(location.id)
            projects[location.id] = nil
            problems[location.id] = nil
            recents.removeAll { $0.locationID == location.id }
        }

        locations.remove(atOffsets: offsets)
        saveLocations()
        saveRecents()
    }

    /// The folder of a location, with access started; nil when it cannot be reached.
    func url(of location: ProjectLocation) -> URL? {
        if let url = roots[location.id] {
            return url
        }

        var stale = false

        guard let url = try? URL(resolvingBookmarkData: location.bookmark, options: [], relativeTo: nil,
                                 bookmarkDataIsStale: &stale) else {
            return nil
        }

        if url.startAccessingSecurityScopedResource() {
            scopedRoots.insert(location.id)
        }

        roots[location.id] = url

        if stale, let fresh = try? url.bookmarkData(options: [], includingResourceValuesForKeys: nil, relativeTo: nil),
           let index = locations.firstIndex(where: { $0.id == location.id }) {
            locations[index].bookmark = fresh
            saveLocations()
        }

        return url
    }

    /// Looks for projects in a location again.
    func refresh(_ location: ProjectLocation) {
        guard !scanning.contains(location.id) else { return }

        guard let root = url(of: location) else {
            problems[location.id] = String(localized: "The folder cannot be reached. It may have been moved, renamed or deleted, or its storage app may be signed out.")
            return
        }

        scanning.insert(location.id)
        problems[location.id] = nil
        let id = location.id

        Task.detached(priority: .userInitiated) {
            let result = Result(catching: { try LocationScanner.projects(in: root) })
            await self.finishScan(id, result)
        }
    }

    private func finishScan(_ id: UUID, _ result: Result<[ProjectEntry], Error>) {
        scanning.remove(id)

        // removed while it was being read
        guard locations.contains(where: { $0.id == id }) else { return }

        switch result {
        case .success(let found):
            projects[id] = found
        case .failure(let error):
            problems[id] = error.localizedDescription
        }
    }

    /// The folder of a project in a location.
    func folder(of entry: ProjectEntry, in location: ProjectLocation) -> URL? {
        guard let root = url(of: location) else { return nil }

        return Self.folder(root, entry.relativePath)
    }

    private static func folder(_ root: URL, _ relativePath: String) -> URL {
        relativePath.isEmpty
            ? URL(fileURLWithPath: root.path, isDirectory: true)
            : root.appendingPathComponent(relativePath, isDirectory: true)
    }

    private func forgetRoot(_ id: UUID) {
        if let url = roots.removeValue(forKey: id), scopedRoots.remove(id) != nil {
            url.stopAccessingSecurityScopedResource()
        }
    }

    // MARK: - Recent items

    /// Remembers what was opened with the file picker (one file or folder).
    func notePicked(_ urls: [URL]) {
        guard urls.count == 1, let url = urls.first else { return }

        let scoped = url.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                url.stopAccessingSecurityScopedResource()
            }
        }

        guard let bookmark = try? url.bookmarkData(options: [], includingResourceValuesForKeys: nil, relativeTo: nil) else {
            return
        }

        let isFolder = url.hasDirectoryPath
        let name = isFolder ? url.lastPathComponent : url.deletingPathExtension().lastPathComponent
        let path = url.standardizedFileURL.path

        remember(RecentItem(id: UUID(), name: name, isFolder: isFolder, locationID: nil, relativePath: nil,
                            bookmark: bookmark, path: path, opened: Date())) { $0.path == path }
    }

    /// Remembers a project opened from a location.
    func noteOpened(_ entry: ProjectEntry, in location: ProjectLocation) {
        remember(RecentItem(id: UUID(), name: entry.name, isFolder: true, locationID: location.id,
                            relativePath: entry.relativePath, bookmark: nil, path: nil, opened: Date())) {
            $0.locationID == location.id && $0.relativePath == entry.relativePath
        }
    }

    func removeRecents(at offsets: IndexSet) {
        recents.remove(atOffsets: offsets)
        saveRecents()
    }

    /// Where a recent item is now; nil when it cannot be reached any more.
    func url(of item: RecentItem) -> URL? {
        if let locationID = item.locationID, let relativePath = item.relativePath {
            guard let location = locations.first(where: { $0.id == locationID }), let root = url(of: location) else {
                return nil
            }

            let url = Self.folder(root, relativePath)
            return FileManager.default.fileExists(atPath: url.path) ? url : nil
        }

        guard let bookmark = item.bookmark else { return nil }

        var stale = false

        guard let url = try? URL(resolvingBookmarkData: bookmark, options: [], relativeTo: nil,
                                 bookmarkDataIsStale: &stale) else {
            return nil
        }

        if stale, let index = recents.firstIndex(where: { $0.id == item.id }) {
            let scoped = url.startAccessingSecurityScopedResource()

            if let fresh = try? url.bookmarkData(options: [], includingResourceValuesForKeys: nil, relativeTo: nil) {
                recents[index].bookmark = fresh
                saveRecents()
            }

            if scoped {
                url.stopAccessingSecurityScopedResource()
            }
        }

        return url
    }

    /// Opens a recent item; returns the problem to show when it cannot be reached.
    func open(_ item: RecentItem, in store: BoardStore) -> String? {
        guard let url = url(of: item) else {
            return String(localized: "“\(item.name)” cannot be reached any more. It may have been moved, renamed or deleted.")
        }

        var again = item
        again.opened = Date()
        remember(again) { $0.id == item.id }
        store.open(url: url)
        return nil
    }

    /// The location (and folder in it) of a recent item, or how it was opened.
    func placeName(of item: RecentItem) -> String {
        if let locationID = item.locationID, let location = locations.first(where: { $0.id == locationID }) {
            guard let path = item.relativePath, !path.isEmpty else { return location.name }
            return location.name + " › " + path
        }

        return String(localized: "Opened from the Files app")
    }

    private func remember(_ item: RecentItem, replacing same: (RecentItem) -> Bool) {
        recents.removeAll(where: same)
        recents.insert(item, at: 0)

        if recents.count > Self.maxRecents {
            recents.removeLast(recents.count - Self.maxRecents)
        }

        saveRecents()
    }

    // MARK: - Storage

    private func saveLocations() {
        if let data = try? JSONEncoder().encode(locations) {
            UserDefaults.standard.set(data, forKey: Self.locationsKey)
        }
    }

    private func saveRecents() {
        if let data = try? JSONEncoder().encode(recents) {
            UserDefaults.standard.set(data, forKey: Self.recentsKey)
        }
    }

    /// -NetloomDemoLocation YES (CI screenshots): the samples copied into a folder of the app's
    /// own Documents and linked as a location, with one recent project.
    private func addDemoLocation() {
        let fm = FileManager.default

        guard let documents = fm.urls(for: .documentDirectory, in: .userDomainMask).first else { return }

        let root = documents.appendingPathComponent("Netloom samples", isDirectory: true)
        let copies: [(folder: String, file: String, ext: String)] = [
            ("PIC programmer", "pic_programmer", "kicad_pcb"),
            ("PIC programmer", "pic_programmer", "kicad_sch"),
            ("PIC programmer", "pic_sockets", "kicad_sch"),
            ("PIC programmer", "adjustable_rx2v4", "wrl"),
            ("PIC programmer", "textool_40", "wrl"),
            ("ECC83 amplifier", "ecc83-pp", "kicad_pcb"),
            ("ECC83 amplifier", "ecc83", "wrl")
        ]

        for copy in copies {
            guard let source = Bundle.main.url(forResource: copy.file, withExtension: copy.ext) else { continue }

            let folder = root.appendingPathComponent(copy.folder, isDirectory: true)
            let target = folder.appendingPathComponent(copy.file + "." + copy.ext)
            try? fm.createDirectory(at: folder, withIntermediateDirectories: true)

            if !fm.fileExists(atPath: target.path) {
                try? fm.copyItem(at: source, to: target)
            }
        }

        guard !locations.contains(where: { $0.name == root.lastPathComponent }),
              let bookmark = try? root.bookmarkData(options: [], includingResourceValuesForKeys: nil, relativeTo: nil) else {
            return
        }

        let location = ProjectLocation(id: UUID(), name: root.lastPathComponent, bookmark: bookmark, added: Date())
        locations.append(location)
        recents.insert(RecentItem(id: UUID(), name: "pic_programmer", isFolder: true, locationID: location.id,
                                  relativePath: "PIC programmer", bookmark: nil, path: nil, opened: Date()), at: 0)
        saveLocations()
        saveRecents()
    }
}

/// Finds KiCad projects below a folder by their file names, without downloading anything.
enum LocationScanner {
    static let designExtensions: Set<String> = ["kicad_pro", "kicad_pcb", "kicad_sch"]

    private struct Folder {
        var hasProject = false
        var hasBoard = false
        var hasSchematic = false
        var inCloud = false
        var modified: Date?
        var projectName: String?
        var boardName: String?
    }

    /// The projects below `root`, newest first. A folder of sub-sheets inside a project is part
    /// of that project, not a project of its own.
    static func projects(in root: URL) throws -> [ProjectEntry] {
        let scoped = root.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                root.stopAccessingSecurityScopedResource()
            }
        }

        var coordinationError: NSError?
        var result: Result<[ProjectEntry], Error> = .success([])

        // metadata only: listing a folder must not download every file in it
        NSFileCoordinator().coordinate(readingItemAt: root, options: [.immediatelyAvailableMetadataOnly],
                                       error: &coordinationError) { url in
            result = Result(catching: { try walk(url) })
        }

        if let coordinationError {
            throw coordinationError
        }

        return try result.get()
    }

    private static func walk(_ base: URL) throws -> [ProjectEntry] {
        let keys: [URLResourceKey] = [.isDirectoryKey, .contentModificationDateKey, .ubiquitousItemDownloadingStatusKey]

        guard let walker = FileManager.default.enumerator(at: base, includingPropertiesForKeys: keys,
                                                          options: [.skipsPackageDescendants]) else {
            throw NetloomError.message(String(localized: "The folder could not be read."))
        }

        let basePath = base.standardizedFileURL.path
        var folders: [String: Folder] = [:]
        var seen = 0

        for case let entry as URL in walker {
            seen += 1

            if seen > 50_000 {
                break
            }

            var name = entry.lastPathComponent
            let values = try? entry.resourceValues(forKeys: Set(keys))

            if values?.isDirectory == true {
                // hidden folders (.git ...), KiCad's backups and very deep trees are skipped
                if name.hasPrefix(".") || name.hasSuffix("-backups") || walker.level > 5 {
                    walker.skipDescendants()
                }

                continue
            }

            var inCloud = false

            if name.hasPrefix(".") {
                // iCloud Drive can keep a file that is not downloaded as ".name.icloud"
                guard name.hasSuffix(".icloud"), name.count > 8 else { continue }

                name = String(name.dropFirst().dropLast(7))
                inCloud = true
            }

            let ext = (name as NSString).pathExtension.lowercased()

            guard designExtensions.contains(ext) else { continue }

            if values?.ubiquitousItemDownloadingStatus == .notDownloaded {
                inCloud = true
            }

            let parent = relative(entry.deletingLastPathComponent(), to: basePath)
            let stem = (name as NSString).deletingPathExtension
            var folder = folders[parent] ?? Folder()

            switch ext {
            case "kicad_pro":
                folder.hasProject = true
                folder.projectName = stem
            case "kicad_pcb":
                folder.hasBoard = true
                folder.boardName = folder.boardName ?? stem
            default:
                folder.hasSchematic = true
            }

            folder.inCloud = folder.inCloud || inCloud

            if let date = values?.contentModificationDate, date > (folder.modified ?? .distantPast) {
                folder.modified = date
            }

            folders[parent] = folder
        }

        // top-down: a folder with only schematics inside a listed one holds its sub-sheets
        var listed = Set<String>()

        for path in folders.keys.sorted(by: { depth($0) < depth($1) }) {
            guard let folder = folders[path] else { continue }

            if folder.hasProject || folder.hasBoard || !hasListedAncestor(path, listed) {
                listed.insert(path)
            }
        }

        var entries: [ProjectEntry] = []

        for path in listed {
            guard let folder = folders[path] else { continue }

            let folderName = path.isEmpty ? base.lastPathComponent : (path as NSString).lastPathComponent
            entries.append(ProjectEntry(name: folder.projectName ?? folder.boardName ?? folderName,
                                        relativePath: path, hasBoard: folder.hasBoard,
                                        hasSchematic: folder.hasSchematic, modified: folder.modified,
                                        inCloud: folder.inCloud))
        }

        entries.sort { a, b in
            let da = a.modified ?? .distantPast, db = b.modified ?? .distantPast
            return da != db ? da > db : a.name.localizedStandardCompare(b.name) == .orderedAscending
        }

        return entries
    }

    private static func relative(_ url: URL, to basePath: String) -> String {
        var path = url.standardizedFileURL.path

        if path.hasPrefix(basePath) {
            path = String(path.dropFirst(basePath.count))
        }

        while path.hasPrefix("/") {
            path.removeFirst()
        }

        while path.hasSuffix("/") {
            path.removeLast()
        }

        return path
    }

    private static func depth(_ path: String) -> Int {
        path.isEmpty ? 0 : path.filter { $0 == "/" }.count + 1
    }

    private static func hasListedAncestor(_ path: String, _ listed: Set<String>) -> Bool {
        guard !path.isEmpty else { return false }

        var current = path

        while let cut = current.lastIndex(of: "/") {
            current = String(current[..<cut])

            if listed.contains(current) {
                return true
            }
        }

        return listed.contains("")
    }
}
