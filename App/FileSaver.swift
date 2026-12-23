// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// The system's window that asks where files go, presented by UIKit itself.

import UIKit

@MainActor
final class FileSaver: NSObject, UIDocumentPickerDelegate {
    typealias File = (name: String, data: Data)

    /// The one that is open; the picker keeps its delegate only weakly.
    private static var current: FileSaver?

    private let folder: URL
    private let finished: (Result<[URL], Error>) -> Void

    private init(folder: URL, finished: @escaping (Result<[URL], Error>) -> Void) {
        self.folder = folder
        self.finished = finished
    }

    /// Asks for a place and copies the files there. `finished` is not called when the user cancels.
    static func save(_ files: [File], finished: @escaping (Result<[URL], Error>) -> Void) {
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent("save-" + UUID().uuidString, isDirectory: true)

        do {
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            let urls = try files.map { file -> URL in
                let url = folder.appendingPathComponent(file.name.replacingOccurrences(of: "/", with: "_"))
                try file.data.write(to: url)
                return url
            }

            guard let top = topController() else {
                throw NetloomError.message(String(localized: "The file could not be written."))
            }

            let saver = FileSaver(folder: folder, finished: finished)
            let picker = UIDocumentPickerViewController(forExporting: urls, asCopy: true)
            picker.shouldShowFileExtensions = true
            picker.delegate = saver
            current = saver
            top.present(picker, animated: true)
        } catch {
            try? FileManager.default.removeItem(at: folder)
            finished(.failure(error))
        }
    }

    /// What is on top: a sheet of the app, or the app itself.
    private static func topController() -> UIViewController? {
        let scenes = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }
        let scene = scenes.first { $0.activationState == .foregroundActive } ?? scenes.first
        var top = (scene?.windows.first { $0.isKeyWindow } ?? scene?.windows.first)?.rootViewController

        while let next = top?.presentedViewController, !next.isBeingDismissed {
            top = next
        }

        return top
    }

    private func end() {
        try? FileManager.default.removeItem(at: folder)
        Self.current = nil
    }

    func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        end()
        finished(.success(urls))
    }

    func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
        end()
    }
}
