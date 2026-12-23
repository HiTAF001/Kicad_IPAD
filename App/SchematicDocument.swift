// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// The editable files behind a schematic (kp_sch_doc in the core): the root sheet and its
// sub-sheet files, with undo/redo. Unedited items are written back byte for byte.
//
// Not thread-safe; BoardStore uses it like BoardDocument (edits on the main actor, rebuilds of
// the sheet view on a background task only after the main actor is done with it).

import Foundation
import SwiftUI
import UniformTypeIdentifiers

final class SchematicDocument: @unchecked Sendable {
    let handle: OpaquePointer
    /// Same for every sheet view built from this document (keeps the camera across rebuilds).
    let lineage: Int

    // apart from BoardDocument's numbers
    private static var nextLineage = 1_000_000
    private static let lineageLock = NSLock()

    private init(handle: OpaquePointer) {
        self.handle = handle
        SchematicDocument.lineageLock.lock()
        lineage = SchematicDocument.nextLineage
        SchematicDocument.nextLineage += 1
        SchematicDocument.lineageLock.unlock()
    }

    deinit {
        kp_sch_doc_free(handle)
    }

    /// files: names relative to the project folder; the root is guessed when not given.
    static func create(files: [(name: String, data: Data)], root: Int? = nil) throws -> SchematicDocument {
        guard let input = kp_fab_input_new() else {
            throw NetloomError.message(String(localized: "Out of memory."))
        }

        defer { kp_fab_input_free(input) }

        for file in files {
            file.data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) in
                guard let base = raw.baseAddress, raw.count > 0 else { return }
                kp_fab_input_add(input, file.name, base.assumingMemoryBound(to: CChar.self), raw.count)
            }
        }

        let rootIndex = root ?? Int(kp_sch_guess_root(input))

        guard rootIndex >= 0 else {
            throw NetloomError.message(String(localized: "No schematic file was found."))
        }

        let errorSize = 1024
        var errorBuffer = [CChar](repeating: 0, count: errorSize)
        let handle = errorBuffer.withUnsafeMutableBufferPointer { errPtr -> OpaquePointer? in
            kp_sch_doc_create(input, Int32(rootIndex), errPtr.baseAddress, errorSize)
        }

        guard let handle else {
            let message = errorBuffer.withUnsafeBufferPointer { ptr -> String in
                guard let base = ptr.baseAddress else { return "" }
                return String(cString: base)
            }
            throw NetloomError.message(message.isEmpty ? String(localized: "The file could not be opened.") : message)
        }

        return SchematicDocument(handle: handle)
    }

    var isModified: Bool { kp_sch_doc_modified(handle) != 0 }
    var canUndo: Bool { kp_sch_doc_can_undo(handle) != 0 }
    var canRedo: Bool { kp_sch_doc_can_redo(handle) != 0 }
    var undoLabel: String { kp_sch_doc_undo_label(handle).map { String(cString: $0) } ?? "" }
    var redoLabel: String { kp_sch_doc_redo_label(handle).map { String(cString: $0) } ?? "" }

    func undo() -> Bool { kp_sch_doc_undo(handle) != 0 }
    func redo() -> Bool { kp_sch_doc_redo(handle) != 0 }

    var fileCount: Int { Int(kp_sch_doc_file_count(handle)) }

    /// Name as given when the document was made (relative to the project folder).
    func fileName(_ file: Int) -> String {
        kp_sch_doc_file_name(handle, Int32(file)).map { String(cString: $0) } ?? ""
    }

    func isFileModified(_ file: Int) -> Bool { kp_sch_doc_file_modified(handle, Int32(file)) != 0 }

    /// One file as it would be saved now.
    func fileText(_ file: Int) -> Data {
        var length = 0

        guard let p = kp_sch_doc_file_text(handle, Int32(file), &length), length > 0 else { return Data() }

        return Data(bytes: p, count: length)
    }

    /// All files (name, text) as they would be saved now.
    func allFiles() -> [(name: String, data: Data)] {
        (0..<fileCount).map { (name: fileName($0), data: fileText($0)) }
    }

    /// file -1 = every file.
    func markSaved(_ file: Int = -1) { kp_sch_doc_mark_saved(handle, Int32(file)) }
    /// Edits of an earlier session (Recovery.swift).
    func markUnsaved(_ file: Int) { kp_sch_doc_mark_unsaved(handle, Int32(file)) }
}

/// One schematic file for "Save as" (fileExporter with several documents).
struct KiCadSchematicFile: FileDocument {
    static var readableContentTypes: [UTType] { [.kicadSchematic] }
    static var writableContentTypes: [UTType] { [.kicadSchematic] }

    var name: String
    var data: Data

    init(name: String, data: Data) {
        self.name = name
        self.data = data
    }

    init(configuration: ReadConfiguration) throws {
        name = configuration.file.preferredFilename ?? ""
        data = configuration.file.regularFileContents ?? Data()
    }

    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        let wrapper = FileWrapper(regularFileWithContents: data)
        wrapper.preferredFilename = (name as NSString).lastPathComponent
        return wrapper
    }
}
