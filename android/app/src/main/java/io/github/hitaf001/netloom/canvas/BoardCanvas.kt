// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.canvas

import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import io.github.hitaf001.netloom.core.BoardBounds
import io.github.hitaf001.netloom.core.DRCMarker
import io.github.hitaf001.netloom.core.FocusRequest
import io.github.hitaf001.netloom.core.HighlightSpec
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.PointD
import io.github.hitaf001.netloom.core.RoutePreview
import io.github.hitaf001.netloom.core.RouteToolConfig
import io.github.hitaf001.netloom.core.SchematicWirePreview
import io.github.hitaf001.netloom.core.SelectRect
import io.github.hitaf001.netloom.core.TuneOverlay
import io.github.hitaf001.netloom.core.FlowOverlay

/**
 * Compose wrapper around [BoardSurfaceView] that syncs view state and forwards lifecycle
 * pause/resume events to the underlying `GLSurfaceView`.
 */
@Composable
fun BoardCanvas(
    board: LoadedBoard?,
    visibleSlots: Set<Int>,
    hiddenKinds: Set<Int>,
    flipped: Boolean,
    fitToken: Int,
    highlight: HighlightSpec?,
    measureA: PointD?,
    measureB: PointD?,
    focus: FocusRequest?,
    dragPreview: PointD?,
    route: RouteToolConfig?,
    drcMarkers: List<DRCMarker>,
    drcFocus: PointD?,
    demoStroke: List<PointD>?,
    onTap: (PointD, Double) -> Unit,
    onDragBegin: (PointD, Double) -> Boolean,
    onDragSnap: (PointD) -> PointD,
    onDragEnd: (PointD) -> Boolean,
    routeBuilder: (List<PointD>, Double, Double) -> RoutePreview?,
    onRouteFinished: (RoutePreview?) -> Boolean,
    onStylus: () -> Unit,
    modifier: Modifier = Modifier,
    fitBounds: BoardBounds? = null,
    fitTopInsetPx: Float = 0f,
    fitBottomInsetPx: Float = 0f,
    onRenderError: ((status: Int, vertexMB: Int, indexMB: Int) -> Unit)? = null,
    zonePolygon: List<PointD> = emptyList(),
    zoneColorArgb: Int = 0xFFC73333.toInt(),
    schematicWireBuilder: ((List<PointD>, Double) -> SchematicWirePreview?)? = null,
    onSchematicWireFinished: ((SchematicWirePreview?) -> Boolean)? = null,
    selectRect: SelectRect? = null,
    tune: TuneOverlay? = null,
    flow: FlowOverlay? = null,
) {
    val latestOnTap by rememberUpdatedState(onTap)
    val latestOnDragBegin by rememberUpdatedState(onDragBegin)
    val latestOnDragSnap by rememberUpdatedState(onDragSnap)
    val latestOnDragEnd by rememberUpdatedState(onDragEnd)
    val latestRouteBuilder by rememberUpdatedState(routeBuilder)
    val latestOnRouteFinished by rememberUpdatedState(onRouteFinished)
    val latestSchematicWireBuilder by rememberUpdatedState(schematicWireBuilder)
    val latestOnSchematicWireFinished by rememberUpdatedState(onSchematicWireFinished)
    val latestOnStylus by rememberUpdatedState(onStylus)
    val latestOnRenderError by rememberUpdatedState(onRenderError)
    var surfaceView by remember { mutableStateOf<BoardSurfaceView?>(null) }
    val lifecycleOwner = LocalLifecycleOwner.current

    DisposableEffect(lifecycleOwner, surfaceView) {
        val view = surfaceView
        val observer = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_RESUME -> view?.onResume()
                Lifecycle.Event.ON_PAUSE -> view?.onPause()
                else -> Unit
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
        }
    }

    AndroidView(
        modifier = modifier,
        factory = { context ->
            BoardSurfaceView(context).also { view ->
                surfaceView = view
                view.onTap = { point, tolerance -> latestOnTap(point, tolerance) }
                view.onDragBegin = { point, tolerance -> latestOnDragBegin(point, tolerance) }
                view.onDragSnap = { raw -> latestOnDragSnap(raw) }
                view.onDragEnd = { raw -> latestOnDragEnd(raw) }
                view.routeBuilder = { pts, tol, snap -> latestRouteBuilder(pts, tol, snap) }
                view.onRouteFinished = { preview -> latestOnRouteFinished(preview) }
                view.schematicWireBuilder = { pts, snap -> latestSchematicWireBuilder?.invoke(pts, snap) }
                view.onSchematicWireFinished = { preview -> latestOnSchematicWireFinished?.invoke(preview) == true }
                view.onStylus = { latestOnStylus() }
                view.onRenderError = { status, vMB, iMB -> latestOnRenderError?.invoke(status, vMB, iMB) }
            }
        },
        update = { view ->
            view.onTap = { point, tolerance -> latestOnTap(point, tolerance) }
            view.onDragBegin = { point, tolerance -> latestOnDragBegin(point, tolerance) }
            view.onDragSnap = { raw -> latestOnDragSnap(raw) }
            view.onDragEnd = { raw -> latestOnDragEnd(raw) }
            view.routeBuilder = { pts, tol, snap -> latestRouteBuilder(pts, tol, snap) }
            view.onRouteFinished = { preview -> latestOnRouteFinished(preview) }
            view.schematicWireBuilder = { pts, snap -> latestSchematicWireBuilder?.invoke(pts, snap) }
            view.onSchematicWireFinished = { preview -> latestOnSchematicWireFinished?.invoke(preview) == true }
            view.onStylus = { latestOnStylus() }
            view.onRenderError = { status, vMB, iMB -> latestOnRenderError?.invoke(status, vMB, iMB) }
            view.updateState(
                board = board,
                visibleSlots = visibleSlots,
                hiddenKinds = hiddenKinds,
                flipped = flipped,
                fitToken = fitToken,
                highlight = highlight,
                measureA = measureA,
                measureB = measureB,
                focus = focus,
                dragPreview = dragPreview,
                route = route,
                drcMarkers = drcMarkers,
                drcFocus = drcFocus,
                demoStroke = demoStroke,
                fitBounds = fitBounds,
                fitTopInsetPx = fitTopInsetPx,
                fitBottomInsetPx = fitBottomInsetPx,
                zonePolygon = zonePolygon,
                zoneColorArgb = zoneColorArgb,
                selectRect = selectRect,
                tune = tune,
                flow = flow,
            )
        },
        onRelease = { view ->
            if (surfaceView === view) {
                surfaceView = null
            }
            view.release()
        },
    )
}
