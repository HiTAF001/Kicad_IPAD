// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Unsaved work survives the end of the app: a copy of every file of the open design is kept in the
// app's own folder a moment after each edit and when the app goes to the background, and goes away
// when the work is saved or dropped. The start screen offers what is left.

import SwiftUI
import UIKit

/// What was open when the app ended with unsaved edits. The files lie beside it, by number.
struct RecoveryInfo: Codable, Identifiable, Equatable {
    enum Kind: String, Codable {
        case project, board, schematic, footprint, symbol
    }

    enum Role: String, Codable {
        case board, sheet, project, part, drawingSheet
    }

    struct Entry: Codable, Equatable {
        /// Relative to the project folder.
        var name: String
        var role: Role
        var modified: Bool
    }

    var id: UUID
    var kind: Kind
    var name: String
    var date = Date()
    var files: [Entry]
    /// Bookmarks of where "Save" writes: the project folder, or the one file.
    var folder: Data?
    var file: Data?
    /// The working folder of a project in one file (ProjectFile.swift).
    var work: String?
    /// The schematic was shown, and which sheet of it.
    var onSchematic = false
    var sheet = 0
    /// The copper fills were older than the edits.
    var zonesStale = false
    /// Modification dates of the originals by name, so that a change made elsewhere is noticed.
    var known: [String: Date] = [:]
}

/// The kept copies, one folder each. Writing goes through one queue, in order.
enum RecoveryStore {
    /// Older ones are dropped.
    private static let limit = 5
    private static let queue = DispatchQueue(label: "io.github.hitaf001.netloom.recovery", qos: .utility)

    private static var root: URL {
        FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("Recovery", isDirectory: true)
    }

    private static func folder(_ id: UUID, fresh: Bool = false) -> URL {
        root.appendingPathComponent(id.uuidString + (fresh ? ".new" : ""), isDirectory: true)
    }

    /// The copy before stays whole until the new one is.
    static func write(_ info: RecoveryInfo, _ files: [Data], done: (@Sendable () -> Void)? = nil) {
        queue.async {
            defer { done?() }

            let fm = FileManager.default
            let fresh = folder(info.id, fresh: true), kept = folder(info.id)

            do {
                try? fm.removeItem(at: fresh)
                try fm.createDirectory(at: fresh, withIntermediateDirectories: true)

                for (i, data) in files.enumerated() {
                    try data.write(to: fresh.appendingPathComponent("\(i)"))
                }

                // last: a folder without it is not complete
                try JSONEncoder().encode(info).write(to: fresh.appendingPathComponent("info.json"), options: .atomic)
                try? fm.removeItem(at: kept)
                try fm.moveItem(at: fresh, to: kept)
            } catch {
                NSLog("Netloom: the recovery copy could not be written: %@", error.localizedDescription)
            }
        }
    }

    static func remove(_ id: UUID) {
        queue.async {
            try? FileManager.default.removeItem(at: folder(id))
            try? FileManager.default.removeItem(at: folder(id, fresh: true))
        }
    }

    /// What is left of earlier sessions, newest first.
    static func all() -> [RecoveryInfo] {
        queue.sync {
            let fm = FileManager.default
            let folders = (try? fm.contentsOfDirectory(at: root, includingPropertiesForKeys: nil)) ?? []
            var found: [UUID: (info: RecoveryInfo, folder: URL)] = [:]

            for url in folders {
                guard let json = try? Data(contentsOf: url.appendingPathComponent("info.json")),
                      let info = try? JSONDecoder().decode(RecoveryInfo.self, from: json) else {
                    try? fm.removeItem(at: url)
                    continue
                }

                if let other = found[info.id], other.info.date >= info.date { continue }

                found[info.id] = (info, url)
            }

            let sorted = found.values.sorted { $0.info.date > $1.info.date }

            for old in sorted.dropFirst(limit) {
                try? fm.removeItem(at: old.folder)
            }

            // ended between the two steps of a write: the new copy is complete
            for item in sorted.prefix(limit) where item.folder.pathExtension == "new" {
                try? fm.removeItem(at: folder(item.info.id))
                try? fm.moveItem(at: item.folder, to: folder(item.info.id))
            }

            return sorted.prefix(limit).map { $0.info }
        }
    }

    static func read(_ info: RecoveryInfo) throws -> [Data] {
        try queue.sync {
            try info.files.indices.map { try Data(contentsOf: folder(info.id).appendingPathComponent("\($0)")) }
        }
    }

    static func bookmark(_ url: URL?) -> Data? {
        guard let url else { return nil }

        let scoped = url.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                url.stopAccessingSecurityScopedResource()
            }
        }

        return try? url.bookmarkData(options: [], includingResourceValuesForKeys: nil, relativeTo: nil)
    }

    /// nil when the place is gone: "Save" then asks for a new one.
    static func resolve(_ bookmark: Data?) -> URL? {
        guard let bookmark else { return nil }

        var stale = false
        return try? URL(resolvingBookmarkData: bookmark, options: [], relativeTo: nil, bookmarkDataIsStale: &stale)
    }
}

/// Keeps one document's copy up to date: a moment after the last edit, and at once when asked.
@MainActor
final class RecoveryKeeper {
    private(set) var id = UUID()
    private var task: Task<Void, Never>?
    private var written = false
    /// What to keep; nil while the document cannot be read just now.
    var snapshot: () -> (info: RecoveryInfo, files: [Data])? = { nil }
    var isUnsaved: () -> Bool = { false }

    /// After every change of the document's state.
    func changed() {
        task?.cancel()

        guard isUnsaved() else {
            drop()
            return
        }

        task = Task { @MainActor [weak self] in
            try? await Task.sleep(nanoseconds: 2_000_000_000)

            // while the board is being built again its text cannot be read
            while !Task.isCancelled, let self, !self.keep(done: nil) {
                try? await Task.sleep(nanoseconds: 300_000_000)
            }
        }
    }

    /// False: try again in a moment.
    private func keep(done: (@Sendable () -> Void)?) -> Bool {
        guard isUnsaved() else {
            drop()
            done?()
            return true
        }

        guard let (info, files) = snapshot() else { return false }

        written = true
        RecoveryStore.write(info, files, done: done)
        return true
    }

    /// The app goes to the background, from where it can be ended without another word.
    func keepNow() {
        guard isUnsaved() else { return }

        task?.cancel()

        let app = UIApplication.shared
        var work = UIBackgroundTaskIdentifier.invalid
        let end: @MainActor () -> Void = {
            if work != .invalid {
                app.endBackgroundTask(work)
                work = .invalid
            }
        }
        work = app.beginBackgroundTask(withName: "Recovery copy") { MainActor.assumeIsolated { end() } }

        task = Task { @MainActor [weak self] in
            for _ in 0..<50 {
                guard let self else { break }

                if self.keep(done: { Task { @MainActor in end() } }) {
                    return
                }

                try? await Task.sleep(nanoseconds: 200_000_000)
            }

            end()
        }
    }

    /// Saved, or dropped by the user.
    func drop() {
        task?.cancel()
        task = nil

        if written {
            written = false
            RecoveryStore.remove(id)
        }
    }

    /// Another document; a copy that is still there stays unless it was dropped.
    func begin(_ recovered: UUID? = nil) {
        task?.cancel()
        task = nil
        id = recovered ?? UUID()
        written = recovered != nil
    }
}

/// A kept copy as documents again, each file with edits marked as unsaved (made on a background task).
struct RecoveredDesign: @unchecked Sendable {
    var project: ProjectFiles?
    var folder: URL?
    var file: URL?
    var board: ParkedView?
    var schematic: ParkedView?
    var part: PartEditRequest?
    var container: ProjectContainer?

    init(_ info: RecoveryInfo) throws {
        let files = zip(info.files, try RecoveryStore.read(info)).map { (entry: $0, data: $1) }
        folder = RecoveryStore.resolve(info.folder)
        file = RecoveryStore.resolve(info.file)

        if let work = info.work, let opened = ProjectContainer(work: work, url: file, name: info.name) {
            container = opened
            folder = opened.folder
            file = nil
        }

        if info.kind == .footprint || info.kind == .symbol {
            guard let text = files.first?.data else {
                throw NetloomError.message(String(localized: "The file could not be opened."))
            }

            part = PartEditRequest(kind: info.kind == .footprint ? .footprint : .symbol, text: text, name: info.name, file: file,
                                   recovered: info.id)
            return
        }

        let boardFile = files.first { $0.entry.role == .board }
        let sheets = files.filter { $0.entry.role == .sheet }
        let sheetFiles = sheets.map { (name: $0.entry.name, data: $0.data) }

        if info.kind == .project {
            project = ProjectFiles(name: info.name, board: boardFile.map { (name: $0.entry.name, data: $0.data) }, schematic: sheetFiles)
            project?.projectFile = files.first { $0.entry.role == .project }.map { (name: $0.entry.name, data: $0.data) }
            project?.drawingSheets = files.filter { $0.entry.role == .drawingSheet }.map { (name: $0.entry.name, data: $0.data) }
        }

        // a view without edits that was not shown is read again when it is wanted
        if let boardFile, boardFile.entry.modified || !info.onSchematic {
            let document = try BoardDocument.create(data: boardFile.data)

            if boardFile.entry.modified {
                document.markUnsaved()
            }

            let place = info.kind == .project ? folder?.appendingPathComponent(boardFile.entry.name) : file
            board = ParkedView(board: try LoadedBoard.load(document: document, name: info.name, fileSize: boardFile.data.count),
                               document: document, fileURL: place, docState: DocumentState(document),
                               zonesCleanDepths: info.zonesStale ? [] : [0])
        }

        if sheets.contains(where: { $0.entry.modified }) {
            let document = try SchematicDocument.create(files: project?.schematicFiles ?? sheetFiles)
            let changed = Set(sheets.filter { $0.entry.modified }.map { $0.entry.name })

            for i in 0..<document.fileCount where changed.contains(document.fileName(i)) {
                document.markUnsaved(i)
            }

            schematic = ParkedView(board: try LoadedBoard.load(schematic: document, sheet: info.sheet, name: info.name),
                                   document: nil, fileURL: nil, docState: DocumentState(document), schDocument: document)
        } else if info.onSchematic, !sheets.isEmpty {
            schematic = ParkedView(board: try LoadedBoard.loadSchematic(files: project?.schematicFiles ?? sheetFiles, name: info.name),
                                   document: nil, fileURL: nil, docState: DocumentState())
        }
    }
}

/// The start screen's list of unsaved work.
struct RecoveryCard: View {
    @EnvironmentObject private var store: BoardStore
    @State private var deleting: RecoveryInfo?

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Label("Unsaved work", systemImage: "clock.arrow.circlepath")
                .font(.headline)

            Text("Netloom ended before these changes were saved.")
                .font(.footnote)
                .foregroundStyle(.secondary)

            ForEach(store.recoverable) { item in
                HStack(spacing: 12) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(verbatim: item.name)
                            .lineLimit(1)
                        Text(item.date, format: .dateTime.day().month().hour().minute())
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }

                    Spacer(minLength: 0)

                    Button("Restore") { store.recover(item) }
                        .buttonStyle(.borderedProminent)

                    Button(role: .destructive) {
                        deleting = item
                    } label: {
                        Image(systemName: "trash")
                            .frame(minWidth: 32, minHeight: 32)
                    }
                    .accessibilityLabel("Delete")
                }
            }
        }
        .frame(maxWidth: 360, alignment: .leading)
        .padding()
        .background(Color.orange.opacity(0.14), in: RoundedRectangle(cornerRadius: 14))
        .overlay(RoundedRectangle(cornerRadius: 14).stroke(Color.orange.opacity(0.5)))
        .confirmationDialog("Delete the unsaved changes? They cannot be restored afterwards.",
                            isPresented: Binding(get: { deleting != nil }, set: { if !$0 { deleting = nil } }),
                            titleVisibility: .visible, presenting: deleting) { item in
            Button("Delete", role: .destructive) { store.forgetRecovery(item) }
        }
    }
}
