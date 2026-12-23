// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// A project in one file (.netloom): a zip with the files of the KiCad project as they are. It is
// unpacked into a folder of the app's own, everything works on that folder like on any project
// folder, and every save packs it into the one file again.

import SwiftUI
import UniformTypeIdentifiers

extension UTType {
    static let netloomProject = UTType(exportedAs: "io.github.hitaf001.netloom.project")
}

/// The files of a project as one, and back (archive.cpp in the core).
enum ProjectArchive {
    typealias File = (name: String, data: Data)

    private static func withInput<T>(_ files: [File], _ body: (OpaquePointer) throws -> T) throws -> T {
        guard let input = kp_fab_input_new() else {
            throw NetloomError.message(String(localized: "Out of memory."))
        }

        defer { kp_fab_input_free(input) }

        for file in files {
            if file.data.isEmpty {
                kp_fab_input_add(input, file.name, "", 0)
                continue
            }

            file.data.withUnsafeBytes { raw in
                kp_fab_input_add(input, file.name, raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count)
            }
        }

        return try body(input)
    }

    private static func text(_ error: [CChar]) -> String {
        let message = error.withUnsafeBufferPointer { $0.baseAddress.map { String(cString: $0) } ?? "" }
        return message.isEmpty ? String(localized: "The file could not be opened.") : message
    }

    static func isZip(_ data: Data) -> Bool {
        data.withUnsafeBytes { raw in
            kp_data_is_zip(raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count) != 0
        }
    }

    static func unpack(_ data: Data) throws -> [File] {
        var error = [CChar](repeating: 0, count: 512)
        let input = data.withUnsafeBytes { raw in
            error.withUnsafeMutableBufferPointer { e in
                kp_project_unpack(raw.baseAddress?.assumingMemoryBound(to: CChar.self), raw.count, e.baseAddress, e.count)
            }
        }

        guard let input else { throw NetloomError.message(text(error)) }

        defer { kp_fab_input_free(input) }

        return (0..<kp_fab_input_count(input)).map { i in
            var length = 0
            let content = kp_fab_input_data(input, i, &length)
            return (name: String(cString: kp_fab_input_name(input, i)), data: content.map { Data(bytes: $0, count: length) } ?? Data())
        }
    }

    static func pack(_ files: [File]) throws -> Data {
        let format = DateFormatter()
        format.locale = Locale(identifier: "en_US_POSIX")
        format.dateFormat = "yyyy-MM-dd'T'HH:mm:ss"
        let date = format.string(from: Date())
        var error = [CChar](repeating: 0, count: 512)

        return try withInput(files) { input in
            var length = 0
            let packed = error.withUnsafeMutableBufferPointer { e in kp_project_pack(input, date, &length, e.baseAddress, e.count) }

            guard let packed, length > 0 else { throw NetloomError.message(text(error)) }

            return Data(bytes: packed, count: length)
        }
    }

    /// What KiCad would miss in these files, one sentence each.
    static func problems(_ files: [File]) -> [String] {
        let lines = try? withInput(files) { input in kp_project_check(input).map { String(cString: $0) } ?? "" }
        return (lines ?? "").split(separator: "\n").map(String.init)
    }

    /// Every file of a project folder; what KiCad and the system leave behind stays out.
    static func files(in folder: URL) throws -> [File] {
        var urls: [URL] = []
        FileReader.forEachFile(below: folder) { urls.append($0) }

        let scoped = folder.startAccessingSecurityScopedResource()
        defer {
            if scoped {
                folder.stopAccessingSecurityScopedResource()
            }
        }

        var base = folder.standardizedFileURL.path

        while base.hasSuffix("/") {
            base.removeLast()
        }

        var files: [File] = []
        var total = 0

        for url in urls.sorted(by: { $0.path < $1.path }) {
            let name = url.lastPathComponent

            if name.hasSuffix(".lck") || name == "fp-info-cache" || name.hasSuffix("." + ProjectContainer.fileExtension) { continue }

            let data = try FileReader.read(url: url)
            total += data.count

            if total > 512 * 1024 * 1024 {
                throw NetloomError.message(String(localized: "The selected files are too large."))
            }

            var path = url.standardizedFileURL.path

            guard path.hasPrefix(base + "/") else {
                throw NetloomError.message(String(localized: "The file could not be read."))
            }

            path = String(path.dropFirst(base.count + 1))
            files.append((name: path, data: data))
        }

        return files
    }
}

/// An open project file and the folder it is worked on in.
final class ProjectContainer: @unchecked Sendable {
    static let fileExtension = "netloom"

    /// The file it is saved to; nil for a zip from KiCad, which gets a file of its own when it is saved.
    let url: URL?
    let name: String
    /// The name of its folder below the working folders.
    let work: String

    private static var root: URL {
        FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("Work", isDirectory: true)
    }

    var folder: URL { Self.root.appendingPathComponent(work, isDirectory: true) }

    /// Unpacks a file into a new working folder.
    init(_ data: Data, url: URL?, name: String) throws {
        self.url = url
        self.name = name
        work = UUID().uuidString

        do {
            for file in try ProjectArchive.unpack(data) {
                let place = folder.appendingPathComponent(file.name)
                try FileManager.default.createDirectory(at: place.deletingLastPathComponent(), withIntermediateDirectories: true)
                try file.data.write(to: place)
            }
        } catch {
            try? FileManager.default.removeItem(at: Self.root.appendingPathComponent(work, isDirectory: true))
            throw error
        }
    }

    /// The working folder of an earlier session; nil when it is gone.
    init?(work: String, url: URL?, name: String) {
        self.url = url
        self.name = name
        self.work = work

        guard UUID(uuidString: work) != nil, FileManager.default.fileExists(atPath: folder.path) else { return nil }
    }

    /// Everything in the working folder, as one file.
    func packed() throws -> Data {
        try ProjectArchive.pack(try ProjectArchive.files(in: folder))
    }

    /// Writes the file anew. Nothing to do for one that has no place yet.
    func write() throws {
        guard let url else { return }

        try FileWriter.write(try packed(), to: url)
    }

    func removeFolder() {
        try? FileManager.default.removeItem(at: folder)
    }

    /// Working folders nothing refers to any more.
    static func removeOthers(than wanted: Set<String>) {
        let found = (try? FileManager.default.contentsOfDirectory(at: root, includingPropertiesForKeys: nil)) ?? []

        for url in found where !wanted.contains(url.lastPathComponent) {
            try? FileManager.default.removeItem(at: url)
        }
    }
}

/// The project file for "Save as" (fileExporter).
struct NetloomProjectFile: FileDocument {
    static var readableContentTypes: [UTType] { [.netloomProject] }

    var data: Data

    init(data: Data) {
        self.data = data
    }

    init(configuration: ReadConfiguration) throws {
        data = configuration.file.regularFileContents ?? Data()
    }

    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        FileWrapper(regularFileWithContents: data)
    }
}

/// The project as a folder of KiCad files (fileExporter).
struct KiCadProjectFolder: FileDocument {
    static var readableContentTypes: [UTType] { [.folder] }

    var files: [ProjectArchive.File]

    init(files: [ProjectArchive.File]) {
        self.files = files
    }

    init(configuration: ReadConfiguration) throws {
        files = []
    }

    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        let root = FileWrapper(directoryWithFileWrappers: [:])

        for file in files {
            var folder = root
            let parts = file.name.split(separator: "/").map(String.init)

            for part in parts.dropLast() {
                if let known = folder.fileWrappers?[part] {
                    folder = known
                } else {
                    let new = FileWrapper(directoryWithFileWrappers: [:])
                    new.preferredFilename = part
                    folder.addFileWrapper(new)
                    folder = new
                }
            }

            folder.addRegularFile(withContents: file.data, preferredFilename: parts.last ?? file.name)
        }

        return root
    }
}

/// The open project as one file, or as a folder for KiCad on a computer.
struct ProjectFileSheet: View {
    @EnvironmentObject private var store: BoardStore
    @EnvironmentObject private var locations: LocationStore
    @Environment(\.dismiss) private var dismiss
    @State private var files: [ProjectArchive.File] = []
    @State private var problems: [String] = []
    @State private var reading = true
    @State private var errorText: String?
    @State private var packed = NetloomProjectFile(data: Data())
    @State private var showFile = false
    @State private var showFolder = false

    private var size: Int64 { files.reduce(0) { $0 + Int64($1.data.count) } }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    if reading {
                        HStack {
                            Text(verbatim: store.documentName)
                            Spacer()
                            ProgressView()
                        }
                    } else if let errorText {
                        Label(errorText, systemImage: "exclamationmark.triangle.fill")
                            .foregroundStyle(.orange)
                    } else {
                        LabeledContent {
                            Text(size, format: .byteCount(style: .file))
                        } label: {
                            Text("\(files.count) files")
                        }
                    }
                } footer: {
                    Text("A .netloom file holds the whole KiCad project, unchanged: board, sheets, settings and libraries stay together. It is a ZIP file, so any computer can unpack it.")
                }

                if !problems.isEmpty {
                    Section("KiCad would miss this") {
                        ForEach(problems, id: \.self) { problem in
                            Label(problem, systemImage: "exclamationmark.triangle")
                                .font(.callout)
                        }
                    }
                }

                Section {
                    Button {
                        do {
                            packed = NetloomProjectFile(data: try ProjectArchive.pack(files))
                            showFile = true
                        } catch {
                            errorText = error.localizedDescription
                        }
                    } label: {
                        Label("Save as one file", systemImage: "doc.zipper")
                    }

                    Button {
                        showFolder = true
                    } label: {
                        Label("Save as a KiCad folder", systemImage: "folder")
                    }
                }
                .disabled(reading || files.isEmpty)
            }
            .navigationTitle("Project in one file")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Done") { dismiss() }
                }
            }
        }
        // one exporter per view: two on the same one shadow each other
        .background {
            Color.clear
                .fileExporter(isPresented: $showFile, document: packed, contentType: .netloomProject,
                              defaultFilename: store.documentName) { result in
                    switch result {
                    case .success(let url):
                        dismiss()
                        locations.notePicked([url])
                        store.projectFileSaved(url)
                    case .failure(let error):
                        errorText = error.localizedDescription
                    }
                }
        }
        .background {
            Color.clear
                .fileExporter(isPresented: $showFolder, document: KiCadProjectFolder(files: files), contentType: .folder,
                              defaultFilename: store.documentName) { result in
                    switch result {
                    case .success(let url):
                        dismiss()
                        store.showToast(String(localized: "Saved: \(url.lastPathComponent)"))
                    case .failure(let error):
                        errorText = error.localizedDescription
                    }
                }
        }
        .task {
            do {
                files = try await store.projectFiles()
                let all = files
                problems = await Task.detached { ProjectArchive.problems(all) }.value
            } catch {
                errorText = error.localizedDescription
            }

            reading = false
        }
    }
}
