// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Footprint libraries for placing parts and for "Update PCB from Schematic": KiCad's own library,
// packed into the app (tools/library), a folder the user picked (a KiCad footprints folder with
// <Library>.pretty folders, or one .pretty folder), whose libraries go before KiCad's of the same
// name, and the example footprints of the app.

import Foundation

/// A footprint read from its library file.
struct LibraryFootprint: Sendable {
    /// "Library:Name", as KiCad writes it on the board.
    let id: String
    let text: Data
}

/// Where the footprints of a library entry come from.
enum FootprintOrigin: Hashable, Sendable {
    /// Every library at hand, to search them together.
    case all
    /// A .pretty folder inside the folder the user picked.
    case folder(URL)
    /// KiCad's library, packed into the app.
    case pack
    /// The example footprints of the app.
    case examples
}

/// One library of the browser's list.
struct FootprintLibraryEntry: Identifiable, Hashable, Sendable {
    let name: String
    let origin: FootprintOrigin

    var id: String { name }

    var isFolder: Bool {
        if case .folder = origin { return true }
        return false
    }

    /// The name to show.
    var title: String {
        switch origin {
        case .all: return String(localized: "All libraries")
        case .examples: return String(localized: "Examples")
        case .folder, .pack: return name
        }
    }
}

/// A footprint as KiCad names it on the board: "Library:Name".
struct FootprintID: Identifiable, Hashable, Sendable {
    let library: String
    let name: String

    var id: String { "\(library):\(name)" }

    init(library: String, name: String) {
        self.library = library
        self.name = name
    }

    init?(_ text: String) {
        guard let colon = text.firstIndex(of: ":"), colon != text.startIndex else { return nil }

        library = String(text[..<colon])
        name = String(text[text.index(after: colon)...])
    }
}

extension String {
    /// For showing part and library names: the name may wrap after its underscores and colons. Without
    /// such places iOS hyphenates a long name, and its hyphen looks like a part of the name.
    var wrappingName: String {
        replacingOccurrences(of: "_", with: "_\u{200B}").replacingOccurrences(of: ":", with: ":\u{200B}")
    }
}

/// What a search found: the best matches, and whether there were more than asked for.
struct FootprintMatches: Sendable {
    var items: [FootprintID] = []
    var more = false
}

/// One of KiCad's libraries (footprints or symbols) as a read-only file in the app, searched and read
/// by the C++ core. The file is mapped, so only the parts in use take memory.
final class LibraryPack: @unchecked Sendable {
    /// Opened once and kept; nil when the app was built without the pack.
    static let footprints = named("footprints")
    static let symbols = named("symbols")

    private static func named(_ name: String) -> LibraryPack? {
        guard let url = Bundle.main.url(forResource: name, withExtension: "nlpack"),
              let data = try? NSData(contentsOf: url, options: .mappedIfSafe),
              let handle = kp_libpack_open(data.bytes, data.length, nil, 0) else { return nil }

        return LibraryPack(data: data, handle: handle)
    }

    let libraries: [String]
    /// Version and licence: "KiCad 10.0.4, CC-BY-SA 4.0".
    let title: String

    /// The core reads from these bytes while the pack is open.
    private let data: NSData
    private let handle: OpaquePointer

    private init(data: NSData, handle: OpaquePointer) {
        self.data = data
        self.handle = handle
        libraries = (0..<kp_libpack_library_count(handle)).map { String(cString: kp_libpack_library_name(handle, $0)) }
        title = "KiCad \(String(cString: kp_libpack_version(handle))), \(String(cString: kp_libpack_licence(handle)))"
    }

    deinit {
        kp_libpack_free(handle)
    }

    /// Items that contain every word of the query in their name, library, description or keywords,
    /// best match first (no words = all, in library order); library nil = all of them.
    func search(_ query: String, library: String?, limit: Int) -> [FootprintID] {
        var index: Int32 = -1

        if let library {
            guard let found = libraries.firstIndex(of: library) else { return [] }

            index = Int32(found)
        }

        let count = min(Int32(clamping: limit), kp_libpack_item_count(handle))

        guard count > 0 else { return [] }

        var items = [Int32](repeating: 0, count: Int(count))
        let found = items.withUnsafeMutableBufferPointer { buffer in
            kp_libpack_search(handle, query, index, buffer.baseAddress, count)
        }

        return items.prefix(Int(found)).map { item in
            FootprintID(library: libraries[Int(kp_libpack_item_library(handle, item))],
                        name: String(cString: kp_libpack_item_name(handle, item)))
        }
    }

    /// The footprint's file text, nil when the pack does not have it.
    func read(_ footprint: FootprintID) -> Data? {
        var length = 0

        guard let text = kp_libpack_read(handle, kp_libpack_find(handle, footprint.id), &length) else { return nil }

        defer { kp_libpack_text_free(text) }
        return Data(bytes: text, count: length)
    }

    /// A symbol with everything it inherits, as the preview and the schematic editor take it; nil when
    /// the pack does not have it.
    func symbol(_ id: FootprintID) -> Data? {
        var length = 0

        guard let text = kp_libpack_symbol(handle, kp_libpack_find(handle, id.id), &length) else { return nil }

        defer { kp_libpack_text_free(text) }
        return Data(bytes: text, count: length)
    }

    /// Units of such a symbol ("A", "B" ...), at least 1.
    static func unitCount(of symbol: Data) -> Int {
        let units = symbol.withUnsafeBytes { raw in
            kp_symbol_unit_count(raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count)
        }

        return max(1, Int(units))
    }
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

    /// Reads "Library:Name"; nil when no library has it.
    func read(_ id: String) -> LibraryFootprint? {
        FootprintID(id).flatMap { read($0) }
    }

    /// The picked folder's file goes first; a footprint it does not have comes from KiCad's library.
    func read(_ footprint: FootprintID) -> LibraryFootprint? {
        guard let text = readFile(footprint) ?? LibraryPack.footprints?.read(footprint), !text.isEmpty else { return nil }

        return LibraryFootprint(id: footprint.id, text: text)
    }

    /// The footprint's file in the picked folder or among the examples.
    private func readFile(_ footprint: FootprintID) -> Data? {
        let data: Data?

        switch libraries.first(where: { $0.name == footprint.library })?.origin {
        case .folder(let url):
            let scoped = root?.startAccessingSecurityScopedResource() ?? false
            defer {
                if scoped {
                    root?.stopAccessingSecurityScopedResource()
                }
            }

            data = try? Data(contentsOf: url.appendingPathComponent(footprint.name + ".kicad_mod"))

        case .examples:
            data = BuiltInFootprints.files
                .first { $0.deletingPathExtension().lastPathComponent == footprint.name }
                .flatMap { try? Data(contentsOf: $0) }

        case .all, .pack, nil:
            data = nil
        }

        return data?.isEmpty == false ? data : nil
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
    /// Name of the entry for all libraries; KiCad does not allow it as a library name.
    static let allName = ":"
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

    /// Version and licence of the KiCad library in the app; nil when it was built without it.
    var packTitle: String? { LibraryPack.footprints?.title }

    /// The first library from the picked folder, else all of KiCad's (else the examples).
    var firstLibraryName: String {
        (libraries.first { $0.isFolder } ?? libraries.first { $0.origin == .all })?.name ?? Self.builtInName
    }

    /// A folder picked in the file browser.
    func choose(_ url: URL) {
        root = url
        saveBookmark(url)
        footprintCache = [:]
        scan()
    }

    /// The footprints of a library that contain every word of the query, best match first (no words = all
    /// of them in library order). KiCad's library is also searched by description and keywords.
    func search(_ query: String, in library: FootprintLibraryEntry, limit: Int) -> FootprintMatches {
        let found: [FootprintID]

        switch library.origin {
        case .folder, .examples:
            found = searchNames(query, in: library)
        case .pack:
            found = LibraryPack.footprints?.search(query, library: library.name, limit: limit + 1) ?? []
        case .all:
            let own = libraries.filter { $0.isFolder }
            let hidden = Set(own.map { $0.name })
            // the hidden libraries' items are left out below: ask for enough to fill the list
            let packed = LibraryPack.footprints?.search(query, library: nil,
                                                      limit: hidden.isEmpty ? limit + 1 : Int.max) ?? []
            found = own.flatMap { searchNames(query, in: $0) } + packed.filter { !hidden.contains($0.library) }
        }

        return FootprintMatches(items: Array(found.prefix(limit)), more: found.count > limit)
    }

    private func searchNames(_ query: String, in library: FootprintLibraryEntry) -> [FootprintID] {
        Self.matching(footprints(in: library), query).map { FootprintID(library: library.name, name: $0) }
    }

    /// The names that contain every word of the query (case ignored), shorter ones first; all of them when
    /// it is empty.
    static func matching(_ names: [String], _ query: String) -> [String] {
        let words = query.lowercased().split(whereSeparator: { $0.isWhitespace }).map(String.init)

        guard !words.isEmpty else { return names }

        let hits = names.filter { name in
            let lower = name.lowercased()
            return words.allSatisfy { lower.contains($0) }
        }

        // equal lengths keep the order of the library
        return hits.enumerated()
            .sorted { ($0.element.count, $0.offset) < ($1.element.count, $1.offset) }
            .map { $0.element }
    }

    /// Footprint names of a library in the picked folder or of the examples, sorted.
    private func footprints(in library: FootprintLibraryEntry) -> [String] {
        if let cached = footprintCache[library.name] {
            return cached
        }

        var names: [String] = []

        if case .folder(let url) = library.origin {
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
        var own: [FootprintLibraryEntry] = []
        problem = nil
        folderName = root?.lastPathComponent

        if let root {
            let libs = Self.prettyFolders(in: root)

            if libs.isEmpty {
                problem = String(localized: "No footprint libraries (.pretty folders) were found in this folder.")
            }

            own = libs.filter { $0.name != Self.builtInName }
        }

        let ownNames = Set(own.map { $0.name })
        let packed = (LibraryPack.footprints?.libraries ?? [])
            .filter { !ownNames.contains($0) && $0 != Self.builtInName }
            .map { FootprintLibraryEntry(name: $0, origin: .pack) }
        var found = own + packed + [FootprintLibraryEntry(name: Self.builtInName, origin: .examples)]

        if own.count + packed.count > 1 {
            found.insert(FootprintLibraryEntry(name: Self.allName, origin: .all), at: 0)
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
            FootprintLibraryEntry(name: url.deletingPathExtension().lastPathComponent, origin: .folder(url))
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
