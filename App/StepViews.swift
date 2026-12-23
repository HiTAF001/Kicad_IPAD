// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// The board as a STEP file for mechanical CAD (kp_board_step).

import SwiftUI
import UniformTypeIdentifiers

extension UTType {
    static let stepModel = UTType(filenameExtension: "step") ?? .data
}

/// What stands on the board in the file (KP_STEP_PARTS_*).
enum StepParts: Int {
    case none = 0
    case boxes = 1
    case models = 2
}

/// Where the zero point is (KP_STEP_ORIGIN_*).
enum StepOrigin: Int {
    case centre = 0
    case drill = 1
    case page = 2
}

struct StepSettings: Equatable {
    var parts: StepParts = .models
    var origin: StepOrigin = .centre
    var viaHoles = false
}

struct StepOutput {
    let data: Data
    let notes: [String]
}

/// A 3D scene that is not shown: the parts of the file come from it. Made once per sheet.
final class StepScene: @unchecked Sendable {
    /// kp_scene3d with its meshes; only read once it is made.
    let handle: OpaquePointer

    init?(board: LoadedBoard, own: PartModels) {
        guard let handle = board.makeScene3D(models: ModelPack.shared?.handle, own: own) else { return nil }
        self.handle = handle
    }

    deinit {
        kp_scene3d_free(handle)
    }
}

struct StepSheet: View {
    @EnvironmentObject private var store: BoardStore
    @Environment(\.dismiss) private var dismiss

    @State private var settings = StepSettings()
    @State private var scene: StepScene?
    @State private var output: StepOutput?
    @State private var errorText: String?
    @State private var running = false
    @State private var showExporter = false
    @State private var shareURL: URL?

    private var fileName: String {
        store.documentName.replacingOccurrences(of: "/", with: "_") + ".step"
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    Picker("Parts", selection: $settings.parts) {
                        Text("With 3D models").tag(StepParts.models)
                        Text("As boxes").tag(StepParts.boxes)
                        Text("Board only").tag(StepParts.none)
                    }

                    Toggle("Holes of vias", isOn: $settings.viaHoles)

                    Picker("Origin", selection: $settings.origin) {
                        Text("Middle of the board").tag(StepOrigin.centre)
                        Text("Drill origin").tag(StepOrigin.drill)
                        Text("Corner of the sheet").tag(StepOrigin.page)
                    }
                } footer: {
                    Text("For mechanical design, such as an enclosure: Fusion, FreeCAD, SolidWorks and other CAD programs open STEP files. The board is exact; round parts are made of small flat faces.")
                }

                Section {
                    if running {
                        HStack {
                            Text(verbatim: fileName)
                            Spacer()
                            ProgressView()
                        }
                    } else if let output {
                        LabeledContent {
                            Text(Int64(output.data.count), format: .byteCount(style: .file))
                        } label: {
                            Text(verbatim: fileName)
                        }

                        ForEach(output.notes, id: \.self) { note in
                            Label(note, systemImage: "info.circle")
                                .font(.callout)
                        }
                    } else if let errorText {
                        Label(errorText, systemImage: "exclamationmark.triangle.fill")
                            .foregroundStyle(.orange)
                    }
                }
            }
            .navigationTitle("3D model (STEP)")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Done") { dismiss() }
                }

                ToolbarItem(placement: .primaryAction) {
                    if let shareURL, !running {
                        ShareLink(item: shareURL)
                    }
                }

                ToolbarItem(placement: .confirmationAction) {
                    Button("Save") {
                        if UserDefaults.standard.string(forKey: "NetloomSaver") == "uikit" {
                            FileSaver.save([(name: fileName, data: output?.data ?? Data())]) { _ in }
                        } else {
                            showExporter = true
                        }
                    }
                        .disabled(output == nil || running)
                }
            }
            .fileExporter(isPresented: $showExporter, document: ExportFile(data: output?.data ?? Data()),
                          contentType: .stepModel, defaultFilename: fileName) { result in
                store.fabExportFinished(result)
            }
            .task(id: settings) { await make() }
        }
    }

    private func make() async {
        guard let board = store.board else { return }

        // a moment, so that quick taps make one file
        try? await Task.sleep(nanoseconds: 150_000_000)
        guard !Task.isCancelled else { return }

        running = true
        let wanted = settings
        let name = store.documentName
        let models = store.partModels
        let known = scene
        let (used, result) = await Task.detached(priority: .userInitiated) {
            () -> (StepScene?, Result<StepOutput, Error>) in
            let parts = wanted.parts == .none ? known : known ?? StepScene(board: board, own: models)
            return (parts, Result { try board.makeStep(baseName: name, settings: wanted, scene: parts) })
        }.value

        guard !Task.isCancelled else { return }

        scene = used
        running = false

        switch result {
        case .success(let made):
            output = made
            errorText = nil
            shareURL = writeForSharing(made.data)
        case .failure(let error):
            output = nil
            shareURL = nil
            errorText = error.localizedDescription
        }
    }

    private func writeForSharing(_ data: Data) -> URL? {
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent("step", isDirectory: true)
        let url = folder.appendingPathComponent(fileName)

        do {
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            try data.write(to: url, options: .atomic)
            return url
        } catch {
            return nil
        }
    }
}
