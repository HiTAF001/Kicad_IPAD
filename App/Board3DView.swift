// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// The board in 3D: a Metal view of a BoardScene, its gestures, and the screen around it.
//
// One finger turns the board, two fingers move and zoom it, a double tap comes closer, a two-finger
// tap shows the whole board again. The camera's arithmetic is in the C++ core (camera3d.h).

import MetalKit
import SwiftUI
import UIKit
import simd

/// Directions the 3D view can be asked for.
enum View3D {
    case angled, front, back, fit
}

/// Asks the 3D view to turn; a new id makes the same view count again.
struct View3DRequest: Equatable {
    let view: View3D
    let id: Int
}

// kp_vertex3 and kp_frame3d (kpcore.h) as Metal sees them; the light is Light3D in camera3d.h
private let shaderSource = """
#include <metal_stdlib>
using namespace metal;

struct Vertex3 {
    packed_float3 position;
    packed_char4 normal;
    packed_uchar4 color;
};

struct Instance {
    float4 row0, row1, row2;
};

struct Frame {
    float4x4 viewProjection;
    packed_float3 eye;
    packed_float3 keyLight;
    float ambient, key, head, gloss, shininess;
    int face;
};

struct FlatPass {
    float4 color;
    float z;
};

static float3 lit(float3 color, float3 normal, float3 world, constant Frame& f)
{
    float3 v = normalize(float3(f.eye) - world);
    float l = length(normal);
    float3 n = l > 1e-4 ? normal / l : v;
    n = dot(n, v) < 0.0 ? -n : n;
    float3 key = float3(f.keyLight);
    float shade = f.ambient + f.key * max(dot(n, key), 0.0) + f.head * dot(n, v);
    float shine = f.gloss * pow(max(dot(n, normalize(key + v)), 0.0), f.shininess);
    return min(color * shade + shine, float3(1.0));
}

struct FlatOut {
    float4 position [[position]];
    float3 world;
};

// the board's own frame has Y down
vertex FlatOut kp_flat_vertex(const device float2* positions [[buffer(0)]],
                              constant Frame& f [[buffer(1)]],
                              constant FlatPass& p [[buffer(2)]],
                              uint vid [[vertex_id]])
{
    FlatOut out;
    out.world = float3(positions[vid].x, -positions[vid].y, p.z);
    out.position = f.viewProjection * float4(out.world, 1.0);
    return out;
}

fragment float4 kp_flat_fragment(FlatOut in [[stage_in]],
                                 constant Frame& f [[buffer(1)]],
                                 constant FlatPass& p [[buffer(2)]])
{
    return float4(lit(p.color.rgb, float3(0.0, 0.0, 1.0), in.world, f), 1.0);
}

struct SolidOut {
    float4 position [[position]];
    float3 world;
    float3 normal;
    float4 color;
};

vertex SolidOut kp_solid_vertex(const device Vertex3* vertices [[buffer(0)]],
                                constant Frame& f [[buffer(1)]],
                                const device Instance* instances [[buffer(2)]],
                                const device float* tints [[buffer(3)]],
                                uint vid [[vertex_id]],
                                uint iid [[instance_id]])
{
    const device Vertex3& v = vertices[vid];
    const device Instance& m = instances[iid];
    float4 p = float4(float3(v.position), 1.0);
    float3 n = float3(char4(v.normal).xyz) / 127.0;

    SolidOut out;
    out.world = float3(dot(m.row0, p), dot(m.row1, p), dot(m.row2, p));
    out.normal = float3(dot(m.row0.xyz, n), dot(m.row1.xyz, n), dot(m.row2.xyz, n));
    // the parts of selected footprints in orange
    float4 c = float4(uchar4(v.color)) / 255.0;
    float t = tints[iid];
    out.color = float4(mix(c.rgb, float3(1.0, 0.55, 0.12), t * 0.7), max(c.a, t));
    out.position = f.viewProjection * float4(out.world, 1.0);
    return out;
}

fragment float4 kp_solid_fragment(SolidOut in [[stage_in]], constant Frame& f [[buffer(1)]])
{
    // premultiplied alpha
    return float4(lit(in.color.rgb, in.normal, in.world, f) * in.color.a, in.color.a);
}

struct BackOut {
    float4 position [[position]];
    float down;
};

// one triangle over the whole view, darker at the top
vertex BackOut kp_back_vertex(uint vid [[vertex_id]])
{
    float2 p = float2(vid == 1 ? 3.0 : -1.0, vid == 2 ? 3.0 : -1.0);
    BackOut out;
    out.down = 0.5 - p.y * 0.5;
    out.position = float4(p, 0.0, 1.0);
    return out;
}

fragment float4 kp_back_fragment(BackOut in [[stage_in]])
{
    return float4(mix(float3(0.16, 0.18, 0.23), float3(0.26, 0.29, 0.35), in.down), 1.0);
}
"""

/// FlatPass in the shader.
private struct FlatPass {
    var color: SIMD4<Float>
    var z: Float
}

/// What tells the depth and stencil states of the face passes apart.
private struct FaceState: Hashable {
    let test: Int32
    let write: Int32
    let depthWrite: Bool
}

@MainActor
final class SceneRenderer: NSObject, MTKViewDelegate, UIGestureRecognizerDelegate {
    private static let angledYaw = -25.0
    private static let angledPitch = 50.0

    private let device = MetalContext.shared.device
    private var queue: MTLCommandQueue?
    private var backPipeline: MTLRenderPipelineState?
    private var flatPipeline: MTLRenderPipelineState?
    /// Stencil and depth only.
    private var maskPipeline: MTLRenderPipelineState?
    private var solidPipeline: MTLRenderPipelineState?
    private var glassPipeline: MTLRenderPipelineState?
    private var backState: MTLDepthStencilState?
    private var solidState: MTLDepthStencilState?
    private var glassState: MTLDepthStencilState?
    private var faceStates: [FaceState: MTLDepthStencilState] = [:]
    private weak var view: MTKView?

    private var scene: BoardScene?
    private var camera = kp_camera3d()
    /// Footprints whose parts are drawn in the selection colour, and one float per instance for them.
    private var selected: [Int32] = []
    private var tints: MTLBuffer?
    /// The scene the tints were made for (weak: a new scene at the same address must not reuse them).
    private weak var tintsScene: BoardScene?
    /// A tap on a part (its board footprint) or on nothing (-1).
    var onPick: ((Int) -> Void)?
    /// The whole board stays in sight when the view changes size, until the user moves or zooms it.
    private var keepFitted = true
    private var lastRequest = 0

    /// Two fingers were down in this drag: the finger that stays a little longer must not turn the board.
    private var movedWithTwo = false

    private var turnStart = kp_camera3d()
    private var turnEnd = kp_camera3d()
    private var turnBegan: CFTimeInterval = 0
    private var turnLink: CADisplayLink?

    // MARK: - Setup

    func attach(to view: MTKView, fromBack: Bool) {
        self.view = view
        camera.distance = 100
        camera.yaw = fromBack ? 180 - Self.angledYaw : Self.angledYaw
        camera.pitch = fromBack ? -Self.angledPitch : Self.angledPitch

        view.device = device
        view.delegate = self
        view.colorPixelFormat = .bgra8Unorm
        view.depthStencilPixelFormat = .depth32Float_stencil8
        view.sampleCount = (device?.supportsTextureSampleCount(4) ?? false) ? 4 : 1
        view.clearColor = MTLClearColor(red: 0.2, green: 0.22, blue: 0.28, alpha: 1)
        view.clearDepth = 1
        view.clearStencil = 0
        view.isPaused = true
        view.enableSetNeedsDisplay = true
        view.autoResizeDrawable = true
        view.isMultipleTouchEnabled = true
        view.backgroundColor = UIColor(red: 0.2, green: 0.22, blue: 0.28, alpha: 1)

        buildPipelines(for: view)
        addGestures(to: view)
    }

    private func buildPipelines(for view: MTKView) {
        guard let device else { return }

        queue = device.makeCommandQueue()

        do {
            let library = try device.makeLibrary(source: shaderSource, options: nil)

            func pipeline(_ label: String, _ vertex: String, _ fragment: String, color: Bool = true,
                          blended: Bool = false) throws -> MTLRenderPipelineState {
                let desc = MTLRenderPipelineDescriptor()
                desc.label = label
                desc.vertexFunction = library.makeFunction(name: vertex)
                desc.fragmentFunction = library.makeFunction(name: fragment)
                desc.rasterSampleCount = view.sampleCount
                desc.depthAttachmentPixelFormat = view.depthStencilPixelFormat
                desc.stencilAttachmentPixelFormat = view.depthStencilPixelFormat

                let attachment = desc.colorAttachments[0]!
                attachment.pixelFormat = view.colorPixelFormat
                attachment.writeMask = color ? .all : []
                attachment.isBlendingEnabled = blended
                attachment.sourceRGBBlendFactor = .one
                attachment.sourceAlphaBlendFactor = .one
                attachment.destinationRGBBlendFactor = blended ? .oneMinusSourceAlpha : .zero
                attachment.destinationAlphaBlendFactor = blended ? .oneMinusSourceAlpha : .zero
                return try device.makeRenderPipelineState(descriptor: desc)
            }

            backPipeline = try pipeline("3D background", "kp_back_vertex", "kp_back_fragment")
            flatPipeline = try pipeline("3D board face", "kp_flat_vertex", "kp_flat_fragment")
            maskPipeline = try pipeline("3D face mask", "kp_flat_vertex", "kp_flat_fragment", color: false)
            solidPipeline = try pipeline("3D parts", "kp_solid_vertex", "kp_solid_fragment")
            glassPipeline = try pipeline("3D boxes", "kp_solid_vertex", "kp_solid_fragment", blended: true)
        } catch {
            NSLog("Netloom: 3D pipeline error: \(error)")
        }

        func state(_ compare: MTLCompareFunction, write: Bool) -> MTLDepthStencilState? {
            let desc = MTLDepthStencilDescriptor()
            desc.depthCompareFunction = compare
            desc.isDepthWriteEnabled = write
            return device.makeDepthStencilState(descriptor: desc)
        }

        backState = state(.always, write: false)
        solidState = state(.less, write: true)
        glassState = state(.less, write: false)
    }

    private func faceState(for pass: kp_face_pass) -> MTLDepthStencilState? {
        let key = FaceState(test: pass.test, write: pass.write, depthWrite: pass.depth_write != 0)

        if let known = faceStates[key] {
            return known
        }

        let stencil = MTLStencilDescriptor()
        stencil.stencilCompareFunction = .equal
        stencil.stencilFailureOperation = .keep
        stencil.depthFailureOperation = .keep
        stencil.depthStencilPassOperation = pass.write != 0 ? .replace : .keep
        stencil.readMask = UInt32(truncatingIfNeeded: pass.test)
        stencil.writeMask = UInt32(truncatingIfNeeded: pass.write)

        let desc = MTLDepthStencilDescriptor()
        desc.depthCompareFunction = .always
        desc.isDepthWriteEnabled = pass.depth_write != 0
        desc.frontFaceStencil = stencil
        desc.backFaceStencil = stencil

        let state = device?.makeDepthStencilState(descriptor: desc)
        faceStates[key] = state
        return state
    }

    private func addGestures(to view: MTKView) {
        let pan = UIPanGestureRecognizer(target: self, action: #selector(handlePan(_:)))
        pan.maximumNumberOfTouches = 2
        pan.allowedScrollTypesMask = .all // trackpad / mouse wheel scrolling moves the board
        pan.delegate = self
        view.addGestureRecognizer(pan)

        let pinch = UIPinchGestureRecognizer(target: self, action: #selector(handlePinch(_:)))
        pinch.delegate = self
        view.addGestureRecognizer(pinch)

        let doubleTap = UITapGestureRecognizer(target: self, action: #selector(handleDoubleTap(_:)))
        doubleTap.numberOfTapsRequired = 2
        view.addGestureRecognizer(doubleTap)

        let twoFingerTap = UITapGestureRecognizer(target: self, action: #selector(handleTwoFingerTap(_:)))
        twoFingerTap.numberOfTouchesRequired = 2
        view.addGestureRecognizer(twoFingerTap)

        let tap = UITapGestureRecognizer(target: self, action: #selector(handleTap(_:)))
        tap.require(toFail: doubleTap)
        view.addGestureRecognizer(tap)
    }

    func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer,
                           shouldRecognizeSimultaneouslyWith otherGestureRecognizer: UIGestureRecognizer) -> Bool {
        true
    }

    // MARK: - State from SwiftUI

    func update(scene: BoardScene?, request: View3DRequest?, selected: [Int32]) {
        if selected != self.selected {
            self.selected = selected
            tintsScene = nil
            view?.setNeedsDisplay()
        }

        if scene !== self.scene {
            let first = self.scene == nil
            self.scene = scene

            // an edited board keeps the point of view
            if first || keepFitted {
                fitNow()
            }

            view?.setNeedsDisplay()
        }

        if let request, request.id != lastRequest {
            lastRequest = request.id
            show(request.view)
        }
    }

    private func show(_ direction: View3D) {
        var target = camera

        switch direction {
        case .front:
            turn(&target, yaw: 0, pitch: 90)
        case .back:
            // like the 2D view from below: the board's top edge stays up
            turn(&target, yaw: 180, pitch: -90)
        case .angled:
            if target.pitch >= 0 {
                turn(&target, yaw: Self.angledYaw, pitch: Self.angledPitch)
            } else {
                turn(&target, yaw: 180 - Self.angledYaw, pitch: -Self.angledPitch)
            }
        case .fit:
            break
        }

        keepFitted = true

        if let scene, let aspect {
            kp_camera3d_fit(&target, scene.handle, aspect)
        }

        animate(to: target)
    }

    private func turn(_ target: inout kp_camera3d, yaw: Double, pitch: Double) {
        // the shorter way round
        target.yaw = yaw + ((target.yaw - yaw) / 360).rounded() * 360
        target.pitch = pitch
    }

    /// Width / height of the view; nil before it has a size.
    private var aspect: Double? {
        guard let size = view?.bounds.size, size.width > 0, size.height > 0 else { return nil }
        return Double(size.width / size.height)
    }

    private func fitNow() {
        guard let scene, let aspect else { return }
        stopTurning()
        kp_camera3d_fit(&camera, scene.handle, aspect)
    }

    // MARK: - Turning to a direction

    private func animate(to target: kp_camera3d) {
        stopTurning()

        guard !UIAccessibility.isReduceMotionEnabled, aspect != nil else {
            camera = target
            view?.setNeedsDisplay()
            return
        }

        turnStart = camera
        turnEnd = target
        turnBegan = CACurrentMediaTime()
        let link = CADisplayLink(target: self, selector: #selector(turnTick))
        link.add(to: .main, forMode: .common)
        turnLink = link
    }

    @objc private func turnTick() {
        let t = min(1, (CACurrentMediaTime() - turnBegan) / 0.35)
        let k = 1 - (1 - t) * (1 - t) // slows down at the end

        func between(_ a: Double, _ b: Double) -> Double {
            a + (b - a) * k
        }

        camera.target.0 = between(turnStart.target.0, turnEnd.target.0)
        camera.target.1 = between(turnStart.target.1, turnEnd.target.1)
        camera.target.2 = between(turnStart.target.2, turnEnd.target.2)
        camera.yaw = between(turnStart.yaw, turnEnd.yaw)
        camera.pitch = between(turnStart.pitch, turnEnd.pitch)
        camera.distance = between(turnStart.distance, turnEnd.distance)

        if t >= 1 {
            stopTurning()
        }

        view?.setNeedsDisplay()
    }

    /// The display link keeps this object alive, so it must end with the view.
    func stopTurning() {
        turnLink?.invalidate()
        turnLink = nil
    }

    // MARK: - Gestures

    @objc private func handlePan(_ gesture: UIPanGestureRecognizer) {
        guard let view, view.bounds.height > 0 else { return }

        if gesture.state == .began {
            stopTurning()
            movedWithTwo = false
        }

        guard gesture.state == .began || gesture.state == .changed else { return }

        let move = gesture.translation(in: view)
        gesture.setTranslation(.zero, in: view)
        let dx = Double(move.x / view.bounds.height)
        let dy = Double(move.y / view.bounds.height)

        // no touches = scrolling with a trackpad or a mouse wheel
        if gesture.numberOfTouches != 1 {
            movedWithTwo = true
        }

        if movedWithTwo {
            keepFitted = false
            kp_camera3d_pan(&camera, dx, dy)
        } else {
            kp_camera3d_orbit(&camera, dx, dy)
        }

        view.setNeedsDisplay()
    }

    @objc private func handlePinch(_ gesture: UIPinchGestureRecognizer) {
        guard gesture.state == .began || gesture.state == .changed else { return }

        zoom(by: Double(gesture.scale), at: gesture.location(in: view))
        gesture.scale = 1
    }

    @objc private func handleDoubleTap(_ gesture: UITapGestureRecognizer) {
        zoom(by: 2, at: gesture.location(in: view))
    }

    @objc private func handleTwoFingerTap(_ gesture: UITapGestureRecognizer) {
        show(.fit)
    }

    /// The part under a tap, through the same camera the frame is drawn with.
    @objc private func handleTap(_ gesture: UITapGestureRecognizer) {
        guard let scene, let view, let aspect, view.bounds.width > 0, view.bounds.height > 0 else { return }

        let p = gesture.location(in: view)
        let nx = Float(p.x / view.bounds.width * 2 - 1)
        let ny = Float(1 - p.y / view.bounds.height * 2)
        let frame = kp_camera3d_frame(&camera, scene.handle, aspect, 1)
        let m = withUnsafeBytes(of: frame.view_projection) { Array($0.bindMemory(to: Float.self)) }
        let vp = simd_float4x4(columns: (SIMD4(m[0], m[1], m[2], m[3]), SIMD4(m[4], m[5], m[6], m[7]),
                                         SIMD4(m[8], m[9], m[10], m[11]), SIMD4(m[12], m[13], m[14], m[15])))
        let inverse = vp.inverse

        // Metal's depth runs from 0 (near) to 1 (far)
        func unproject(_ z: Float) -> SIMD3<Double> {
            let w = inverse * SIMD4(nx, ny, z, 1)
            return SIMD3(Double(w.x / w.w), Double(w.y / w.w), Double(w.z / w.w))
        }

        let near = unproject(0)
        let far = unproject(1)
        let d = far - near
        onPick?(Int(kp_scene3d_pick(scene.handle, near.x, near.y, near.z, d.x, d.y, d.z)))
    }

    /// One float per instance: 1 for the parts of selected footprints.
    private func tintBuffer(for scene: BoardScene) -> MTLBuffer? {
        if tintsScene === scene, let tints {
            return tints
        }

        let chosen = Set(selected)
        var values = scene.instanceFootprints.map { $0 >= 0 && chosen.contains($0) ? Float(1) : Float(0) }

        if values.isEmpty {
            values = [0]
        }

        tints = device?.makeBuffer(bytes: values, length: values.count * MemoryLayout<Float>.stride,
                                   options: .storageModeShared)
        tintsScene = scene
        return tints
    }

    private func zoom(by factor: Double, at point: CGPoint) {
        guard let scene, let view, view.bounds.height > 0, factor.isFinite, factor > 0 else { return }

        stopTurning()
        keepFitted = false
        let height = view.bounds.height
        kp_camera3d_zoom(&camera, scene.handle, factor, Double((point.x - view.bounds.midX) / height),
                         Double((point.y - view.bounds.midY) / height))
        view.setNeedsDisplay()
    }

    // MARK: - Drawing

    func mtkView(_ view: MTKView, drawableSizeWillChange size: CGSize) {
        if keepFitted {
            fitNow()
        }

        view.setNeedsDisplay()
    }

    func draw(in view: MTKView) {
        guard let queue, let backPipeline, let flatPipeline, let maskPipeline, let solidPipeline, let glassPipeline,
              let descriptor = view.currentRenderPassDescriptor, let drawable = view.currentDrawable,
              let commands = queue.makeCommandBuffer(),
              let encoder = commands.makeRenderCommandEncoder(descriptor: descriptor) else { return }

        encoder.setCullMode(.none)

        if let backState {
            encoder.setRenderPipelineState(backPipeline)
            encoder.setDepthStencilState(backState)
            encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        }

        if let scene, let aspect, let solidState, let glassState {
            var frame = kp_camera3d_frame(&camera, scene.handle, aspect, 1)
            encoder.setVertexBytes(&frame, length: MemoryLayout<kp_frame3d>.stride, index: 1)
            encoder.setFragmentBytes(&frame, length: MemoryLayout<kp_frame3d>.stride, index: 1)

            if frame.face != 0 {
                encoder.setVertexBuffer(scene.flatVertices, offset: 0, index: 0)

                for pass in frame.face < 0 ? scene.backPasses : scene.frontPasses where pass.index_count > 0 {
                    guard let state = faceState(for: pass) else { continue }

                    var flat = FlatPass(color: SIMD4(pass.r, pass.g, pass.b, 1), z: pass.z)
                    encoder.setRenderPipelineState(pass.color_write != 0 ? flatPipeline : maskPipeline)
                    encoder.setDepthStencilState(state)
                    encoder.setStencilReferenceValue(UInt32(truncatingIfNeeded: pass.ref))
                    encoder.setVertexBytes(&flat, length: MemoryLayout<FlatPass>.stride, index: 2)
                    encoder.setFragmentBytes(&flat, length: MemoryLayout<FlatPass>.stride, index: 2)
                    encoder.drawIndexedPrimitives(type: .triangle, indexCount: Int(pass.index_count), indexType: .uint32,
                                                  indexBuffer: scene.flatIndices,
                                                  indexBufferOffset: Int(pass.index_start) * MemoryLayout<UInt32>.stride)
                }
            }

            let tints = tintBuffer(for: scene)
            let matrixBytes = MemoryLayout<Float>.stride * 12

            for batch in scene.batches {
                guard let tints else { break }

                encoder.setRenderPipelineState(batch.translucent ? glassPipeline : solidPipeline)
                encoder.setDepthStencilState(batch.translucent ? glassState : solidState)
                encoder.setVertexBuffer(scene.solidVertices, offset: batch.vertexOffset, index: 0)
                encoder.setVertexBuffer(scene.instances, offset: batch.instanceOffset, index: 2)
                encoder.setVertexBuffer(tints, offset: batch.instanceOffset / matrixBytes * MemoryLayout<Float>.stride,
                                        index: 3)
                encoder.drawIndexedPrimitives(type: .triangle, indexCount: batch.indexCount, indexType: .uint32,
                                              indexBuffer: scene.solidIndices, indexBufferOffset: batch.indexOffset,
                                              instanceCount: batch.instanceCount)
            }
        }

        encoder.endEncoding()
        commands.present(drawable)
        commands.commit()
    }
}

/// SwiftUI wrapper around the 3D Metal view.
struct Board3DCanvas: UIViewRepresentable {
    let scene: BoardScene?
    let request: View3DRequest?
    /// The first look is from below.
    let fromBack: Bool
    /// Footprints drawn in the selection colour.
    var selected: [Int32] = []
    /// A tap on a part (its board footprint) or on nothing (-1).
    var onPick: (Int) -> Void = { _ in }

    func makeCoordinator() -> SceneRenderer {
        SceneRenderer()
    }

    func makeUIView(context: Context) -> MTKView {
        let view = MTKView(frame: .zero, device: MetalContext.shared.device)
        context.coordinator.attach(to: view, fromBack: fromBack)
        return view
    }

    func updateUIView(_ view: MTKView, context: Context) {
        context.coordinator.onPick = onPick
        context.coordinator.update(scene: scene, request: request, selected: selected)
    }

    static func dismantleUIView(_ view: MTKView, coordinator: SceneRenderer) {
        coordinator.stopTurning()
    }
}

/// The board in 3D over the 2D canvas: the scene is made in the background, again after every edit.
/// The toolbar's "View from bottom" and "Fit" work here too.
struct Board3DScreen: View {
    @EnvironmentObject private var store: BoardStore
    let board: LoadedBoard

    @State private var scene: BoardScene?
    @State private var failed = false
    @State private var noteHidden = false
    @State private var request: View3DRequest?

    var body: some View {
        ZStack {
            Board3DCanvas(scene: scene, request: request, fromBack: store.flipped,
                          selected: store.selectedFootprints, onPick: { store.pick3D($0) })
                .ignoresSafeArea()
                .accessibilityLabel("3D view")

            if failed {
                message { Text("This board cannot be shown in 3D.") }
            } else if scene == nil {
                message {
                    ProgressView()
                    Text("Preparing the 3D view…")
                }
            }

            if !store.isFullScreen {
                VStack(spacing: 8) {
                    if let scene, !noteHidden, !scene.outlineClosed || !scene.missing.isEmpty {
                        note(scene)
                    }

                    controls
                }
                .padding(12)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottom)
            }
        }
        .task(id: ObjectIdentifier(board)) {
            let board = board
            let models = store.partModels
            let made = await Task.detached(priority: .userInitiated) { BoardScene.build(board, own: models) }.value

            // another edit came in the meantime
            guard !Task.isCancelled else { return }

            scene = made
            failed = made == nil

            // the note covers a part of the board, so it does not stay
            try? await Task.sleep(nanoseconds: 8_000_000_000)

            if !Task.isCancelled {
                noteHidden = true
            }
        }
        .onChange(of: store.flipped) { flipped in
            show(flipped ? .back : .front)
        }
        .onChange(of: store.fitToken) { _ in
            show(.fit)
        }
    }

    private func show(_ view: View3D) {
        request = View3DRequest(view: view, id: (request?.id ?? 0) + 1)
    }

    /// Turns to one side; the 2D view is on the same side afterwards.
    private func show(side: View3D) {
        show(side)
        store.flipped = side == .back
    }

    private var controls: some View {
        HStack(spacing: 6) {
            NamedIconButton(String(localized: "View at an angle"),
                            systemImage: "cube",
                            bubbleEdge: .top) { show(.angled) }
            NamedIconButton(String(localized: "View from top"),
                            systemImage: "arrow.up.square",
                            bubbleEdge: .top) { show(side: .front) }
            NamedIconButton(String(localized: "View from bottom"),
                            systemImage: "arrow.down.square",
                            bubbleEdge: .top) { show(side: .back) }
            NamedIconButton(String(localized: "Fit"),
                            systemImage: "viewfinder",
                            bubbleEdge: .top) { show(.fit) }
            NamedIconButton(String(localized: "Close the 3D view"),
                            systemImage: "xmark.circle.fill",
                            tint: Color(uiColor: .tertiaryLabel),
                            bubbleEdge: .top) { store.setView3D(false) }
        }
        .font(.title3)
        .padding(.horizontal, 8)
        .padding(.vertical, 4)
        .floatingBarSurface()
    }

    private func note(_ scene: BoardScene) -> some View {
        HStack(spacing: 10) {
            VStack(alignment: .leading, spacing: 2) {
                if !scene.outlineClosed {
                    Text("The board edge is not closed, so the board is shown as a rectangle.")
                }

                if !scene.missing.isEmpty {
                    Text("Parts without a 3D model, drawn from their footprint: \(scene.missing.count) / \(scene.partCount)")
                }

                if scene.needsFolder > 0 {
                    Text("\(Int(scene.needsFolder)) 3D models of this board are in its project folder. Open the folder, not only the file, to see them.")
                }
            }

            Button { noteHidden = true } label: {
                Image(systemName: "xmark.circle.fill")
                    .foregroundStyle(Color.secondary)
            }
            .buttonStyle(.borderless)
            .accessibilityLabel("Close")
        }
        .font(.footnote)
        .padding(.horizontal, 14)
        .padding(.vertical, 8)
        .background(Color(uiColor: .systemBackground).opacity(0.9), in: RoundedRectangle(cornerRadius: 14))
    }

    private func message<Content: View>(@ViewBuilder content: () -> Content) -> some View {
        VStack(spacing: 12, content: content)
            .font(.headline)
            .multilineTextAlignment(.center)
            .padding(24)
            .background(Color(uiColor: .systemBackground).opacity(0.95), in: RoundedRectangle(cornerRadius: 16))
            .padding(24)
    }
}
