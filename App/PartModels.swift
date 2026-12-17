// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import Foundation

/// 3D models that are not in the app's library: STEP files inside the board or in the folder of its
/// project. One object per open design: what it converted is kept while the board is edited.
final class PartModels: @unchecked Sendable {
    /// kp_part_models; its functions may be called from any thread.
    let handle = kp_part_models_create()
    private let folder: URL?

    /// folder: the project's folder, nil when only a file was opened.
    init(folder: URL?) {
        self.folder = folder
    }

    deinit {
        kp_part_models_free(handle)
    }

    /// Gives the core the files of the project that it asks for. May take a while.
    func searchProject() {
        if let folder {
            FileReader.forEachFile(below: folder) { url in
                let name = url.lastPathComponent

                guard kp_part_models_wants(handle, name) != 0,
                      (try? url.resourceValues(forKeys: [.fileSizeKey]))?.fileSize ?? 0 <= Self.largestFile,
                      let data = try? FileReader.read(url: url) else { return }

                data.withUnsafeBytes { bytes in
                    _ = kp_part_models_add(handle, name, bytes.baseAddress, bytes.count)
                }
            }
        }

        kp_part_models_search_done(handle)
    }

    private static let largestFile = 128 * 1024 * 1024
}
