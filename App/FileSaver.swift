// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// The one way files leave the app: straight into Netloom's own folder, which the Files app shows, or to
// a place chosen in the system's window. That window is another program of the system; it can take long
// to fill (tens of seconds in the simulator) and is an empty page until then. Saving must not depend on it.

import SwiftUI
import UIKit

/// One file to save; the name may hold a path inside a project ("sheets/power.kicad_sch").
struct SaveFile {
    var name: String
    var data: Data
}

struct SaveJob {
    var files: [SaveFile]
    /// What several files are called together in Netloom's folder.
    var folder: String?
    /// The folder itself is what gets saved, wherever it goes.
    var isFolder = false

    /// What it is called where it goes, unless the user gives it another name.
    var name: String { folder ?? ((files.first?.name ?? "") as NSString).lastPathComponent }

    static func file(_ name: String, _ data: Data) -> SaveJob {
        SaveJob(files: [SaveFile(name: name, data: data)])
    }
}

/// What was saved, and where.
struct SavedFile {
    /// For the message.
    var name: String
    /// To write there again; nil when it is not known. Never the folder around the file.
    var url: URL?

    /// From what the system's window told: the file itself, or only the folder its copy went to (iOS 27). Then
    /// the file is looked for in there: the newest one that holds what was just written. A folder, or a file
    /// that only has the name, must not be taken for it: the next Save would go over that.
    static func find(_ job: SaveJob, told urls: [URL]) async -> SavedFile {
        let wanted = job.name

        guard let told = urls.first else { return SavedFile(name: wanted) }

        let scoped = told.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                told.stopAccessingSecurityScopedResource()
            }
        }

        guard job.files.count == 1, !job.isFolder, let file = job.files.first else {
            // of a folder only the name is of use; it may have got another one in the window
            let inside = job.files.first.map { told.appendingPathComponent($0.name).path } ?? ""
            let isIt = job.isFolder && FileManager.default.fileExists(atPath: inside)
            return SavedFile(name: isIt ? told.lastPathComponent : wanted)
        }

        guard (try? told.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory ?? told.hasDirectoryPath else {
            return SavedFile(name: told.lastPathComponent, url: told)
        }

        // a cloud's folder may show the new file a moment later
        for attempt in 0..<5 {
            if attempt > 0 {
                try? await Task.sleep(nanoseconds: 300_000_000)
            }

            if let url = newest(in: told, holding: file.data, type: (wanted as NSString).pathExtension) {
                return SavedFile(name: url.lastPathComponent, url: scoped ? withAccess(url) : url)
            }
        }

        return SavedFile(name: wanted)
    }

    private static func newest(in folder: URL, holding data: Data, type: String) -> URL? {
        let keys: Set<URLResourceKey> = [.isRegularFileKey, .fileSizeKey, .addedToDirectoryDateKey, .creationDateKey]
        let all = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: Array(keys))) ?? []
        var found: [(url: URL, date: Date)] = []

        for url in all where url.pathExtension.lowercased() == type.lowercased() {
            guard let values = try? url.resourceValues(forKeys: keys), values.isRegularFile == true,
                  values.fileSize == data.count, (try? Data(contentsOf: url)) == data else { continue }

            found.append((url, values.addedToDirectoryDate ?? values.creationDate ?? .distantPast))
        }

        found.sort { $0.date > $1.date }

        // two that cannot be told apart: neither
        if found.count > 1, found[0].date == found[1].date {
            return nil
        }

        return found.first?.url
    }

    /// Access was given to the folder; the file gets its own, which stays when the folder's ends.
    private static func withAccess(_ url: URL) -> URL {
        var stale = false

        guard let bookmark = try? url.bookmarkData(options: [], includingResourceValuesForKeys: nil, relativeTo: nil),
              let own = try? URL(resolvingBookmarkData: bookmark, options: [], relativeTo: nil,
                                 bookmarkDataIsStale: &stale) else { return url }

        return own
    }
}

@MainActor
final class FileSaver: NSObject, UIDocumentPickerDelegate {
    typealias Finished = (Result<SavedFile, Error>) -> Void

    /// The one that is open; the picker keeps its delegate only weakly.
    private static var current: FileSaver?

    private let job: SaveJob
    private let folder: URL
    private let finished: Finished
    private var isTold = false
    /// Takes no touches until the saved file is found.
    private var blocked: UIWindow?

    private init(job: SaveJob, folder: URL, finished: @escaping Finished) {
        self.job = job
        self.folder = folder
        self.finished = finished
    }

    /// Asks where, and writes. `finished` is not called when the user cancels.
    static func save(_ job: SaveJob, finished: @escaping Finished) {
        guard !job.files.isEmpty else { return }

        let name = job.name
        let alert = UIAlertController(title: String(localized: "Where should it be saved?"),
                                      message: name, preferredStyle: .alert)
        alert.addAction(UIAlertAction(title: String(localized: "In Netloom's folder"), style: .default) { _ in
            let result = Result { try saveHere(job) }
            finished(result)
            confirm(result)
        })
        alert.addAction(UIAlertAction(title: String(localized: "Choose a place…"), style: .default) { _ in
            choosePlace(job, finished: finished)
        })
        alert.addAction(UIAlertAction(title: String(localized: "Cancel"), style: .cancel))
        present(alert, finished: finished)
    }

    /// The board's screen says by itself what was saved; over it, a sheet hides that.
    private static func confirm(_ result: Result<SavedFile, Error>) {
        Task { @MainActor in
            try? await Task.sleep(nanoseconds: 500_000_000)

            guard let top = topController(), top.presentingViewController != nil else { return }

            let alert: UIAlertController

            switch result {
            case .success(let saved):
                alert = UIAlertController(title: String(localized: "Saved: \(saved.name)"),
                                          message: String(localized: "The Files app shows Netloom's folder under “On My iPhone” or “On My iPad”."),
                                          preferredStyle: .alert)
            case .failure(let error):
                alert = UIAlertController(title: String(localized: "The file could not be written."),
                                          message: error.localizedDescription, preferredStyle: .alert)
            }

            alert.addAction(UIAlertAction(title: String(localized: "OK"), style: .default))
            top.present(alert, animated: true)
        }
    }

    // MARK: - Netloom's folder

    private static func saveHere(_ job: SaveJob) throws -> SavedFile {
        let documents = try FileManager.default.url(for: .documentDirectory, in: .userDomainMask, appropriateFor: nil, create: true)

        if let name = job.folder {
            let target = free(name, in: documents)
            try write(job.files, into: target)
            return SavedFile(name: target.lastPathComponent)
        }

        let written = try job.files.map { file in
            let target = free((file.name as NSString).lastPathComponent, in: documents)
            try file.data.write(to: target, options: .atomic)
            return target
        }

        return SavedFile(name: written.first?.lastPathComponent ?? "", url: written.count == 1 ? written[0] : nil)
    }

    /// A name nothing has there yet: "board.step", "board (1).step", ... Nothing gets replaced.
    private static func free(_ name: String, in folder: URL) -> URL {
        let clean = name.replacingOccurrences(of: "/", with: "_")
        let base = (clean as NSString).deletingPathExtension
        let ext = (clean as NSString).pathExtension
        var url = folder.appendingPathComponent(clean)
        var n = 1

        while FileManager.default.fileExists(atPath: url.path) {
            url = folder.appendingPathComponent("\(base) (\(n))" + (ext.isEmpty ? "" : "." + ext))
            n += 1
        }

        return url
    }

    /// The files with their folders. No path leaves `folder`.
    private static func write(_ files: [SaveFile], into folder: URL) throws {
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)

        for file in files {
            let parts = file.name.split(separator: "/").map(String.init).filter { $0 != "." && $0 != ".." }

            guard !parts.isEmpty else { continue }

            let url = parts.reduce(folder) { $0.appendingPathComponent($1) }
            try FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
            try file.data.write(to: url, options: .atomic)
        }
    }

    // MARK: - The system's window

    private static func choosePlace(_ job: SaveJob, finished: @escaping Finished) {
        let temporary = FileManager.default.temporaryDirectory
            .appendingPathComponent("save-" + UUID().uuidString, isDirectory: true)

        do {
            var urls: [URL]

            if job.isFolder, let name = job.folder {
                let folder = temporary.appendingPathComponent(name.replacingOccurrences(of: "/", with: "_"), isDirectory: true)
                try write(job.files, into: folder)
                urls = [folder]
            } else {
                try write(job.files, into: temporary)
                urls = try FileManager.default.contentsOfDirectory(at: temporary, includingPropertiesForKeys: nil)
            }

            let saver = FileSaver(job: job, folder: temporary, finished: finished)
            let picker = UIDocumentPickerViewController(forExporting: urls, asCopy: true)
            picker.shouldShowFileExtensions = true
            picker.delegate = saver
            current = saver
            present(picker, finished: finished)
        } catch {
            try? FileManager.default.removeItem(at: temporary)
            finished(.failure(error))
        }
    }

    /// Presents on what is in front. What asked for it (a menu, a question) may still be going away. UIKit keeps
    /// a window it gets meanwhile for the end of that, and does not say so: given the same one again it presents
    /// it twice, which ends the app. So nothing is presented while something moves.
    private static func present(_ controller: UIViewController, tries: Int = 100, finished: @escaping Finished) {
        guard controller.presentingViewController == nil else { return }

        var asked = false

        if let top = topController(), top.transitionCoordinator == nil {
            top.present(controller, animated: true)
            asked = true
        }

        guard controller.presentingViewController == nil else { return }

        guard tries > 0 else {
            finished(.failure(NetloomError.message(String(localized: "The file could not be written."))))
            return
        }

        Task { @MainActor in
            try? await Task.sleep(nanoseconds: asked ? 1_000_000_000 : 100_000_000)
            present(controller, tries: tries - (asked ? 10 : 1), finished: finished)
        }
    }

    /// What is in front: a sheet of the app, or the app itself; nil while something goes away.
    private static func topController() -> UIViewController? {
        var top = window()?.rootViewController

        while let next = top?.presentedViewController {
            if next.isBeingDismissed {
                return nil
            }

            top = next
        }

        return top
    }

    private static func window() -> UIWindow? {
        let scenes = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }
        let scene = scenes.first { $0.activationState == .foregroundActive } ?? scenes.first
        return scene?.windows.first { $0.isKeyWindow } ?? scene?.windows.first
    }

    private func end() {
        try? FileManager.default.removeItem(at: folder)

        if Self.current === self {
            Self.current = nil
        }
    }

    func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        end()
        let job = job

        // an edit made while the file is looked for would count as saved: no touch until then
        blocked = Self.window()
        blocked?.isUserInteractionEnabled = false

        Task { @MainActor in
            let saved = await Task.detached(priority: .userInitiated) { await SavedFile.find(job, told: urls) }.value
            told(saved)
        }

        // a server that does not answer
        Task { @MainActor in
            try? await Task.sleep(nanoseconds: 3_000_000_000)
            told(SavedFile(name: job.name))
        }
    }

    /// The first answer counts.
    private func told(_ saved: SavedFile) {
        guard !isTold else { return }

        isTold = true
        blocked?.isUserInteractionEnabled = true
        blocked = nil
        finished(.success(saved))
    }

    func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
        end()
    }
}

extension View {
    /// Saves what `job` gives once `isPresented` turns true (instead of fileExporter).
    func fileSaver(isPresented: Binding<Bool>, job: @escaping () -> SaveJob,
                   finished: @escaping (Result<SavedFile, Error>) -> Void) -> some View {
        onChange(of: isPresented.wrappedValue) { shown in
            guard shown else { return }

            isPresented.wrappedValue = false
            FileSaver.save(job(), finished: finished)
        }
    }

    /// The same for one file.
    func fileSaver(isPresented: Binding<Bool>, name: @escaping () -> String, data: @escaping () -> Data,
                   finished: @escaping (Result<SavedFile, Error>) -> Void) -> some View {
        fileSaver(isPresented: isPresented, job: { .file(name(), data()) }, finished: finished)
    }
}
