// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import Foundation
import Metal

/// A board in 3D (kp_scene3d), uploaded to the GPU: its faces, edge, holes and parts. Making one may
/// take a while and belongs on a background thread; afterwards it does not change.
final class BoardScene: @unchecked Sendable {
    /// Copies of one mesh that are drawn together.
    struct Batch {
        let vertexOffset: Int
        let indexOffset: Int
        let indexCount: Int
        let instanceOffset: Int
        let instanceCount: Int
        let translucent: Bool
    }

    let flatVertices: MTLBuffer
    let flatIndices: MTLBuffer
    /// The steps that paint the front and the back face.
    let frontPasses: [kp_face_pass]
    let backPasses: [kp_face_pass]

    let solidVertices: MTLBuffer
    let solidIndices: MTLBuffer
    let instances: MTLBuffer
    /// The board footprint of each instance, in the order of `instances` (-1: edge and hole walls).
    let instanceFootprints: [Int32]
    /// Translucent ones last.
    let batches: [Batch]

    /// Footprints that ask for a 3D model.
    let partCount: Int
    /// References of the parts whose model is not in the app; they get a simple body made from the footprint.
    let missing: [String]
    /// False when the board edge has a gap: the board is shown as a rectangle then.
    let outlineClosed: Bool
    /// 3D models only the project folder has, while only the board file is open (PartModels.needsFolder).
    private(set) var needsFolder = 0

    /// For the camera's arithmetic (kp_camera3d_*).
    let handle: OpaquePointer

    /// Nil when the board cannot be shown (a schematic, or too little memory).
    static func build(_ board: LoadedBoard, own: PartModels) -> BoardScene? {
        guard let device = MetalContext.shared.device,
              let handle = board.makeScene3D(models: ModelPack.shared?.handle, own: own) else { return nil }

        if let scene = BoardScene(handle: handle, device: device) {
            scene.needsFolder = own.needsFolder
            return scene
        }

        kp_scene3d_free(handle)
        return nil
    }

    private init?(handle: OpaquePointer, device: MTLDevice) {
        var count = 0
        let flat = kp_scene3d_flat_vertices(handle, &count)
        let flatBytes = count * MemoryLayout<Float>.stride
        let flatIndex = kp_scene3d_flat_indices(handle, &count)
        let flatIndexBytes = count * MemoryLayout<UInt32>.stride

        // all meshes one after another in one buffer
        let meshes = Int(kp_scene3d_mesh_count(handle))
        var vertexOffsets: [Int] = [], indexOffsets: [Int] = [], indexCounts: [Int] = []
        var vertexBytes = 0, indexBytes = 0

        for m in 0..<meshes {
            vertexOffsets.append(vertexBytes)
            indexOffsets.append(indexBytes)
            _ = kp_scene3d_mesh_vertices(handle, Int32(m), &count)
            vertexBytes += count * MemoryLayout<kp_vertex3>.stride
            _ = kp_scene3d_mesh_indices(handle, Int32(m), &count)
            indexCounts.append(count)
            indexBytes += count * MemoryLayout<UInt32>.stride
        }

        // the instances of one mesh together
        let placed = (0..<kp_scene3d_instance_count(handle))
            .map { kp_scene3d_instance(handle, $0) }
            .sorted { a, b in
                a.translucent != b.translucent ? a.translucent < b.translucent : a.mesh < b.mesh
            }
        let matrixBytes = MemoryLayout<Float>.stride * 12

        // Metal has no empty buffers
        guard max(flatBytes, vertexBytes, indexBytes) <= device.maxBufferLength,
              let flatVertices = device.makeBuffer(length: max(flatBytes, 16), options: .storageModeShared),
              let flatIndices = device.makeBuffer(length: max(flatIndexBytes, 16), options: .storageModeShared),
              let solidVertices = device.makeBuffer(length: max(vertexBytes, 16), options: .storageModeShared),
              let solidIndices = device.makeBuffer(length: max(indexBytes, 16), options: .storageModeShared),
              let instances = device.makeBuffer(length: max(placed.count * matrixBytes, 16),
                                                options: .storageModeShared) else { return nil }

        if let flat, flatBytes > 0 {
            flatVertices.contents().copyMemory(from: flat, byteCount: flatBytes)
        }

        if let flatIndex, flatIndexBytes > 0 {
            flatIndices.contents().copyMemory(from: flatIndex, byteCount: flatIndexBytes)
        }

        for m in 0..<meshes {
            if let vertices = kp_scene3d_mesh_vertices(handle, Int32(m), &count), count > 0 {
                (solidVertices.contents() + vertexOffsets[m])
                    .copyMemory(from: vertices, byteCount: count * MemoryLayout<kp_vertex3>.stride)
            }

            if let indices = kp_scene3d_mesh_indices(handle, Int32(m), &count), count > 0 {
                (solidIndices.contents() + indexOffsets[m])
                    .copyMemory(from: indices, byteCount: count * MemoryLayout<UInt32>.stride)
            }
        }

        var batches: [Batch] = []
        var first = 0

        while first < placed.count {
            let mesh = Int(placed[first].mesh)
            let translucent = placed[first].translucent != 0
            var end = first

            while end < placed.count, Int(placed[end].mesh) == mesh, (placed[end].translucent != 0) == translucent {
                withUnsafeBytes(of: placed[end].matrix) { matrix in
                    (instances.contents() + end * matrixBytes).copyMemory(from: matrix.baseAddress!, byteCount: matrixBytes)
                }
                end += 1
            }

            if indexCounts[mesh] > 0 {
                batches.append(Batch(vertexOffset: vertexOffsets[mesh], indexOffset: indexOffsets[mesh],
                                     indexCount: indexCounts[mesh], instanceOffset: first * matrixBytes,
                                     instanceCount: end - first, translucent: translucent))
            }

            first = end
        }

        self.flatVertices = flatVertices
        self.flatIndices = flatIndices
        self.solidVertices = solidVertices
        self.solidIndices = solidIndices
        self.instances = instances
        self.instanceFootprints = placed.map { $0.footprint }
        self.batches = batches
        self.handle = handle
        frontPasses = (0..<kp_scene3d_pass_count(handle, 0)).map { kp_scene3d_pass(handle, 0, $0) }
        backPasses = (0..<kp_scene3d_pass_count(handle, 1)).map { kp_scene3d_pass(handle, 1, $0) }
        partCount = Int(kp_scene3d_part_count(handle))
        missing = (0..<kp_scene3d_missing_count(handle)).map { i in
            kp_scene3d_missing_reference(handle, i).map { String(cString: $0) } ?? ""
        }
        outlineClosed = kp_scene3d_outline_closed(handle) != 0

        // on the GPU now
        kp_scene3d_release_meshes(handle)
    }

    deinit {
        kp_scene3d_free(handle)
    }
}

/// KiCad's 3D models as one read-only file in the app; without it every part is a box.
final class ModelPack: @unchecked Sendable {
    /// Opened once and kept; nil when the app was built without the pack.
    static let shared: ModelPack? = {
        guard let url = Bundle.main.url(forResource: "models", withExtension: "nlpack"),
              let data = try? NSData(contentsOf: url, options: .mappedIfSafe),
              let handle = kp_libpack_open(data.bytes, data.length, nil, 0) else { return nil }

        return ModelPack(data: data, handle: handle)
    }()

    let handle: OpaquePointer

    /// The core reads from these bytes while the pack is open.
    private let data: NSData

    private init(data: NSData, handle: OpaquePointer) {
        self.data = data
        self.handle = handle
    }

    deinit {
        kp_libpack_free(handle)
    }
}
