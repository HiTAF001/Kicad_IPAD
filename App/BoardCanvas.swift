// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import MetalKit
import SwiftUI

/// SwiftUI wrapper around the Metal board view.
struct BoardCanvas: UIViewRepresentable {
    let board: LoadedBoard?
    let visibleSlots: Set<Int>
    let hiddenKinds: Set<Int>
    let flipped: Bool
    let fitToken: Int
    let highlight: HighlightSpec?
    let measureA: SIMD2<Double>?
    let measureB: SIMD2<Double>?
    let focus: FocusRequest?
    /// Offset of a footprint that was just moved, shown until the rebuilt board arrives.
    let dragPreview: SIMD2<Double>?
    /// World position (mm) and finger tolerance (mm).
    let onTap: @MainActor (SIMD2<Double>, Double) -> Void
    let onDragBegin: @MainActor (SIMD2<Double>, Double) -> Bool
    let onDragSnap: @MainActor (SIMD2<Double>) -> SIMD2<Double>
    let onDragEnd: @MainActor (SIMD2<Double>) -> Void
    /// Pencil track drawing (nil = off).
    var route: RouteToolConfig? = nil
    var routeBuilder: (@MainActor ([SIMD2<Double>], Double, Double) -> RoutePreview?)? = nil
    var onRouteFinished: (@MainActor (RoutePreview?) -> Void)? = nil
    var onPencil: (@MainActor () -> Void)? = nil
    /// Design rule check markers and the one in focus.
    var drcMarkers: [DRCMarker] = []
    var drcFocus: SIMD2<Double>? = nil
    /// A scripted stroke (CI screenshots).
    var demoStroke: [SIMD2<Double>]? = nil
    /// Fit the board again whenever the view changes size (small previews inside sheets).
    var keepFitted = false
    /// What a fit shows instead of the board bounds (a footprint with its texts).
    var fitBounds: BoardBounds? = nil
    /// Polygon corners shown while drawing a copper zone (empty = off).
    var zonePolygon: [SIMD2<Double>] = []
    var zoneColor: SIMD4<Float> = SIMD4<Float>(0.78, 0.2, 0.2, 1)
    /// Planned meanders over the line they replace (nil = none).
    var tune: TuneOverlay? = nil
    /// The voltage drop in the copper of a net, by colour (nil = none).
    var flow: FlowOverlay? = nil
    /// Top and bottom insets (in points) reserved for floating bars when fitting the board.
    var fitTopInset: CGFloat = 0
    var fitBottomInset: CGFloat = 0
    /// Pencil wire drawing on a schematic sheet (nil = off).
    var schematicWire: SchematicWireToolConfig? = nil
    var schematicWireBuilder: (@MainActor ([SIMD2<Double>], Double) -> SchematicWirePreview?)? = nil
    var onSchematicWireFinished: (@MainActor (SchematicWirePreview?) -> Void)? = nil
    /// Wire preview just committed, shown until the rebuilt schematic arrives.
    var pendingSchematicWire: SchematicWirePreview? = nil
    /// The selection rectangle being drawn (nil = none).
    var selectRect: SelectRect? = nil

    func makeCoordinator() -> BoardRenderer {
        BoardRenderer()
    }

    func makeUIView(context: Context) -> MTKView {
        let view = MTKView(frame: .zero, device: MetalContext.shared.device)
        context.coordinator.attach(to: view)
        return view
    }

    func updateUIView(_ view: MTKView, context: Context) {
        let renderer = context.coordinator
        renderer.onTap = onTap
        renderer.onDragBegin = onDragBegin
        renderer.onDragSnap = onDragSnap
        renderer.onDragEnd = onDragEnd
        renderer.routeBuilder = routeBuilder
        renderer.onRouteFinished = onRouteFinished
        renderer.schematicWireBuilder = schematicWireBuilder
        renderer.onSchematicWireFinished = onSchematicWireFinished
        renderer.onPencil = onPencil
        renderer.keepFitted = keepFitted
        renderer.fitBounds = fitBounds
        renderer.update(board: board,
                        visibleSlots: visibleSlots,
                        hiddenKinds: hiddenKinds,
                        flipped: flipped,
                        fitToken: fitToken,
                        highlight: highlight,
                        measureA: measureA,
                        measureB: measureB,
                        focus: focus,
                        dragPreview: dragPreview,
                        route: route,
                        drcMarkers: drcMarkers,
                        drcFocus: drcFocus,
                        demoStroke: demoStroke,
                        zonePolygon: zonePolygon,
                        zoneColor: zoneColor,
                        tune: tune,
                        flow: flow,
                        fitTopInset: fitTopInset,
                        fitBottomInset: fitBottomInset,
                        schematicWire: schematicWire,
                        pendingSchematicWire: pendingSchematicWire,
                        selectRect: selectRect)
    }
}
