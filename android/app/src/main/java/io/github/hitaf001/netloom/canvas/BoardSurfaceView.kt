// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.canvas

import android.content.Context
import android.opengl.EGL14
import android.opengl.GLSurfaceView
import android.os.SystemClock
import android.view.GestureDetector
import android.view.InputDevice
import android.view.MotionEvent
import android.view.ViewConfiguration
import io.github.hitaf001.netloom.core.BoardBounds
import io.github.hitaf001.netloom.core.DRCMarker
import io.github.hitaf001.netloom.core.FocusRequest
import io.github.hitaf001.netloom.core.HighlightSpec
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.NativeCore
import io.github.hitaf001.netloom.core.ObjectCategory
import io.github.hitaf001.netloom.core.PointD
import io.github.hitaf001.netloom.core.RouteOverlayData
import io.github.hitaf001.netloom.core.RoutePreview
import io.github.hitaf001.netloom.core.RouteToolConfig
import io.github.hitaf001.netloom.core.SchematicWirePreview
import io.github.hitaf001.netloom.core.SelectRect
import io.github.hitaf001.netloom.core.TuneOverlay
import io.github.hitaf001.netloom.core.FlowOverlay
import java.util.concurrent.locks.ReentrantReadWriteLock
import javax.microedition.khronos.egl.EGL10
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.egl.EGLDisplay
import javax.microedition.khronos.opengles.GL10
import kotlin.concurrent.read
import kotlin.concurrent.write
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.pow

/**
 * OpenGL ES 3 surface view hosting the native `BoardRenderer`, with stencil 8 + 4x MSAA fallback,
 * `RENDERMODE_WHEN_DIRTY`, multi-pointer pan/pinch tracking, tap/double-tap, two-finger tap,
 * mouse wheel zoom, edit-mode footprint dragging with grid snapping, and stylus/finger track
 * drawing with historical motion events and settle animation.
 *
 * Uses default SurfaceView z-ordering (behind the window) so Compose panels, cards and sheets
 * composite cleanly above the board.
 */
class BoardSurfaceView(context: Context) : GLSurfaceView(context) {

    private val rendererLock = ReentrantReadWriteLock()
    private var rendererHandle: Long = NativeCore.rendererCreate()

    private val cameraLock = Any()
    private val camera = Camera()
    private var viewportWidth: Int = 0
    private var viewportHeight: Int = 0
    private var boardBounds: BoardBounds? = null
    private var needsFit: Boolean = true
    private var cameraAtFit: Boolean = false
    private var fitTopInsetPx: Float = 0f
    private var fitBottomInsetPx: Float = 0f
    private var pendingFocus: FocusRequest? = null

    private var currentBoard: LoadedBoard? = null
    private var visibleSlots: Set<Int> = emptySet()
    private var hiddenKinds: Set<Int> = emptySet()
    private var flipped: Boolean = false
    private var lastFitToken: Int = -1
    private var lastFitBounds: BoardBounds? = null
    private var highlight: HighlightSpec? = null
    private var measureA: PointD? = null
    private var measureB: PointD? = null
    private var lastFocusId: Int = 0

    /** Fits the board again whenever the view changes size (previews). */
    private var keepFitted: Boolean = false

    // Footprint dragging (edit mode)
    private var dragging: Boolean = false
    private var dragStartScreenX: Double = 0.0
    private var dragStartScreenY: Double = 0.0
    private var dragOffset: PointD? = null
    private var committedDragOffset: PointD? = null

    // Track drawing (stylus / optional finger)
    private var routeConfig: RouteToolConfig? = null
    private var strokePointerId: Int = -1
    private var strokeIsStylus: Boolean = false
    private var strokeActive: Boolean = false
    private var strokeStartScreenX: Double = 0.0
    private var strokeStartScreenY: Double = 0.0
    private var strokeLastScreenX: Double = 0.0
    private var strokeLastScreenY: Double = 0.0
    private val strokeWorldPoints = ArrayList<PointD>(128)
    private val pendingStrokePoints = ArrayList<PointD>(128)
    private var ignoreRemainingPointers: Boolean = false
    private var activeRoutePreview: RoutePreview? = null
    private var activeSchematicWirePreview: SchematicWirePreview? = null
    private var activeRouteOverlay: RouteOverlayData? = null
    private var committedRouteOverlay: RouteOverlayData? = null
    private var lastRouteBuildMs: Long = 0L
    private var settleStartMs: Long = 0L
    private var lastDemoStroke: List<PointD>? = null

    // Design rule check markers
    private var drcMarkers: List<DRCMarker> = emptyList()
    private var drcFocus: PointD? = null

    // Zone drawing polygon preview
    private var zonePolygon: List<PointD> = emptyList()
    private var tune: TuneOverlay? = null
    private var flow: FlowOverlay? = null
    private var selectRect: SelectRect? = null
    private var zoneColorArgb: Int = DEFAULT_ROUTE_COLOR

    var onTap: ((PointD, Double) -> Unit)? = null
    var onDragBegin: ((PointD, Double) -> Boolean)? = null
    var onDragSnap: ((PointD) -> PointD)? = null
    var onDragEnd: ((PointD) -> Boolean)? = null
    var routeBuilder: ((List<PointD>, Double, Double) -> RoutePreview?)? = null
    var onRouteFinished: ((RoutePreview?) -> Boolean)? = null
    var schematicWireBuilder: ((List<PointD>, Double) -> SchematicWirePreview?)? = null
    var onSchematicWireFinished: ((SchematicWirePreview?) -> Boolean)? = null
    var onStylus: (() -> Unit)? = null
    var onRenderError: ((status: Int, vertexMB: Int, indexMB: Int) -> Unit)? = null

    private val density: Double
        get() = resources.displayMetrics.density.toDouble().coerceAtLeast(1.0)
    private val touchSlop: Double = ViewConfiguration.get(context).scaledTouchSlop.toDouble()

    // Pointer tracking for pan, pinch and two-finger tap.
    private var prevCentroidX: Double = 0.0
    private var prevCentroidY: Double = 0.0
    private var prevSpan: Double = 0.0
    private var gestureMoved: Boolean = false
    private var maxPointers: Int = 0
    private var firstDownTime: Long = 0L
    private var twoFingerMoved: Boolean = false
    private val pointerDownX = HashMap<Int, Float>(4)
    private val pointerDownY = HashMap<Int, Float>(4)

    private val settleRunnable = object : Runnable {
        override fun run() {
            val start = settleStartMs
            if (start == 0L) return
            val elapsed = SystemClock.uptimeMillis() - start
            if (elapsed >= SETTLE_DURATION_MS) {
                settleStartMs = 0L
                strokeWorldPoints.clear()
                pushOverlay()
                requestRender()
            } else {
                pushOverlay()
                requestRender()
                postOnAnimation(this)
            }
        }
    }

    private val gestureDetector = GestureDetector(
        context,
        object : GestureDetector.SimpleOnGestureListener() {
            override fun onDown(e: MotionEvent): Boolean = true

            override fun onSingleTapConfirmed(e: MotionEvent): Boolean {
                if (maxPointers > 1 || gestureMoved || dragging || strokeActive) return false
                val point: PointD
                val tolerance: Double
                synchronized(cameraLock) {
                    if (viewportWidth <= 0 || viewportHeight <= 0) return false
                    point = camera.screenToWorld(
                        px = e.x.toDouble(),
                        py = e.y.toDouble(),
                        viewportWidth = viewportWidth.toDouble(),
                        viewportHeight = viewportHeight.toDouble(),
                        flipped = flipped,
                    )
                    tolerance = camera.touchToleranceMm(density)
                }
                onTap?.invoke(point, tolerance)
                return true
            }

            override fun onDoubleTap(e: MotionEvent): Boolean {
                if (maxPointers > 1 || dragging || strokeActive) return false
                synchronized(cameraLock) {
                    if (viewportWidth <= 0 || viewportHeight <= 0) return false
                    camera.zoomAt(
                        factor = 2.0,
                        pivotPx = e.x.toDouble(),
                        pivotPy = e.y.toDouble(),
                        viewportWidth = viewportWidth.toDouble(),
                        viewportHeight = viewportHeight.toDouble(),
                        flipped = flipped,
                    )
                    cameraAtFit = false
                }
                requestRender()
                return true
            }
        },
    )

    init {
        setEGLContextClientVersion(3)
        setEGLConfigChooser(BoardEglConfigChooser())
        preserveEGLContextOnPause = true
        setRenderer(GlRenderer())
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    override fun onDetachedFromWindow() {
        cancelStroke()
        super.onDetachedFromWindow()
    }

    /** Releases the native renderer after waiting for any active GL draw call to finish. */
    fun release() {
        stopSettle()
        activeRoutePreview?.close()
        activeRoutePreview = null
        onPause()
        rendererLock.write {
            val h = rendererHandle
            if (h != 0L) {
                rendererHandle = 0L
                NativeCore.rendererFree(h)
            }
        }
    }

    fun updateState(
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
        fitBounds: BoardBounds? = null,
        fitTopInsetPx: Float = 0f,
        fitBottomInsetPx: Float = 0f,
        zonePolygon: List<PointD> = emptyList(),
        zoneColorArgb: Int = DEFAULT_ROUTE_COLOR,
        selectRect: SelectRect? = null,
        tune: TuneOverlay? = null,
        flow: FlowOverlay? = null,
    ) {
        keepFitted = fitBounds != null
        val boardChanged = board !== currentBoard
        var viewDirty = boardChanged
        var highlightDirty = boardChanged
        var offsetDirty = boardChanged
        var overlayDirty = boardChanged
        var renderDirty = boardChanged

        if (route != routeConfig) {
            routeConfig = route
            if (route == null) {
                cancelStroke()
                overlayDirty = true
            } else if (lastDemoStroke != null && strokePointerId == -1) {
                rebuildDemoStrokeOverlay(lastDemoStroke!!)
                overlayDirty = true
            }
            renderDirty = true
        }

        if (drcMarkers != this.drcMarkers || drcFocus != this.drcFocus) {
            this.drcMarkers = drcMarkers
            this.drcFocus = drcFocus
            overlayDirty = true
            renderDirty = true
        }

        if (selectRect != this.selectRect) {
            this.selectRect = selectRect
            overlayDirty = true
            renderDirty = true
        }

        if (tune != this.tune) {
            this.tune = tune
            overlayDirty = true
            renderDirty = true
        }

        if (flow !== this.flow) {
            this.flow = flow
            withRenderer { r -> NativeCore.rendererSetMap(r, flow?.points, flow?.counts) }
            renderDirty = true
        }

        if (zonePolygon != this.zonePolygon || zoneColorArgb != this.zoneColorArgb) {
            this.zonePolygon = zonePolygon
            this.zoneColorArgb = zoneColorArgb
            overlayDirty = true
            renderDirty = true
        }

        if (boardChanged) {
            // The track just committed is part of the rebuilt board now.
            committedRouteOverlay = null

            val sameDocument = board != null && currentBoard != null &&
                board.lineage != 0 && board.lineage == currentBoard!!.lineage
            currentBoard = board
            synchronized(cameraLock) {
                boardBounds = fitBounds ?: board?.bounds
                needsFit = needsFit || !sameDocument
            }
            if (board != null) {
                board.withHandleOrNull { bh ->
                    withRenderer { r -> NativeCore.rendererSetBoard(r, bh) }
                }
            } else {
                withRenderer { r -> NativeCore.rendererSetBoard(r, 0L) }
            }
        }

        if (!dragging && dragPreview != committedDragOffset) {
            committedDragOffset = dragPreview
            offsetDirty = true
            renderDirty = true
        }

        if (visibleSlots != this.visibleSlots || hiddenKinds != this.hiddenKinds || flipped != this.flipped) {
            this.visibleSlots = visibleSlots
            this.hiddenKinds = hiddenKinds
            synchronized(cameraLock) {
                this.flipped = flipped
            }
            viewDirty = true
            renderDirty = true
        }

        if (fitBounds != lastFitBounds) {
            lastFitBounds = fitBounds
            synchronized(cameraLock) {
                boardBounds = fitBounds ?: board?.bounds
                needsFit = true
            }
            renderDirty = true
        }

        if (fitToken != lastFitToken) {
            lastFitToken = fitToken
            synchronized(cameraLock) {
                boardBounds = fitBounds ?: board?.bounds
                needsFit = true
            }
            renderDirty = true
        }

        if (fitTopInsetPx != this.fitTopInsetPx || fitBottomInsetPx != this.fitBottomInsetPx) {
            var refit = false
            synchronized(cameraLock) {
                this.fitTopInsetPx = fitTopInsetPx
                this.fitBottomInsetPx = fitBottomInsetPx
                if (cameraAtFit) {
                    needsFit = true
                    refit = true
                }
            }
            if (refit) {
                renderDirty = true
            }
        }

        if (highlight != this.highlight) {
            this.highlight = highlight
            highlightDirty = true
            renderDirty = true
        }

        if (measureA != this.measureA || measureB != this.measureB) {
            this.measureA = measureA
            this.measureB = measureB
            overlayDirty = true
            renderDirty = true
        }

        if (focus != null && focus.id != lastFocusId) {
            lastFocusId = focus.id
            synchronized(cameraLock) {
                pendingFocus = focus
            }
            renderDirty = true
        }

        if (demoStroke != lastDemoStroke) {
            lastDemoStroke = demoStroke
            if (demoStroke != null) {
                stopSettle()
                rebuildDemoStrokeOverlay(demoStroke)
                overlayDirty = true
                renderDirty = true
            } else if (strokePointerId == -1 && settleStartMs == 0L) {
                strokeWorldPoints.clear()
                activeRouteOverlay = null
                overlayDirty = true
                renderDirty = true
            }
        }

        if (viewDirty) {
            val slotCount = board?.slots?.size ?: 0
            val visBytes = ByteArray(slotCount) { idx -> if (idx in visibleSlots) 1 else 0 }
            val hiddenMask = hiddenKinds.fold(0) { mask, kind ->
                if (kind in 0 until 32) mask or (1 shl kind) else mask
            }
            val showRatsnest = ObjectCategory.RATSNEST_KIND !in hiddenKinds
            withRenderer { r ->
                NativeCore.rendererSetView(r, visBytes, hiddenMask, showRatsnest, flipped)
            }
        }

        if (highlightDirty) {
            val spec = this.highlight
            withRenderer { r ->
                if (spec != null) {
                    NativeCore.rendererSetHighlight(r, spec.toIntArray(), spec.wholeNet)
                } else {
                    NativeCore.rendererSetHighlight(r, null, false)
                }
            }
        }

        if (offsetDirty) {
            pushHighlightOffset()
        }

        if (overlayDirty) {
            pushOverlay()
        }

        if (renderDirty) {
            requestRender()
        }
    }

    private fun rebuildDemoStrokeOverlay(points: List<PointD>) {
        strokeWorldPoints.clear()
        strokeWorldPoints.addAll(points)
        activeRoutePreview?.close()
        activeRoutePreview = null
        activeSchematicWirePreview = null
        if (routeConfig?.isSchematicWire == true) {
            val preview = schematicWireBuilder?.invoke(points, 2.0)
            activeRouteOverlay = preview?.toOverlayData(routeConfig?.colorArgb ?: SCHEMATIC_WIRE_COLOR)
        } else {
            val preview = routeBuilder?.invoke(points, 0.3, 1.0)
            activeRouteOverlay = preview?.toOverlayData(routeConfig?.colorArgb ?: DEFAULT_ROUTE_COLOR)
            preview?.close()
        }
    }

    private fun pushHighlightOffset() {
        val offset = dragOffset ?: committedDragOffset
        withRenderer { r ->
            NativeCore.rendererSetOffset(r, offset?.x ?: 0.0, offset?.y ?: 0.0)
        }
    }

    private fun pushOverlay() {
        val settle = if (settleStartMs != 0L) {
            ((SystemClock.uptimeMillis() - settleStartMs).toDouble() / SETTLE_DURATION_MS).coerceIn(0.0, 1.0)
        } else {
            0.0
        }
        val route = activeRouteOverlay ?: committedRouteOverlay
        val shapes = OverlayBuilder.buildOverlay(
            measureA = measureA,
            measureB = measureB,
            route = route,
            strokePoints = strokeWorldPoints,
            settle = settle,
            drcMarkers = drcMarkers,
            drcFocus = drcFocus,
            zonePolygon = zonePolygon,
            zoneColorArgb = zoneColorArgb,
            lightBackground = currentBoard?.isSchematic == true,
            selectRect = selectRect,
            tune = tune,
        )
        withRenderer { r -> NativeCore.rendererSetOverlay(r, shapes) }
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        if (w > 0 && h > 0) {
            synchronized(cameraLock) {
                viewportWidth = w
                viewportHeight = h
                needsFit = needsFit || keepFitted
                applyPendingCameraLocked(w, h)
            }
            requestRender()
        }
    }

    override fun performClick(): Boolean {
        return super.performClick()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val action = event.actionMasked

        when (action) {
            MotionEvent.ACTION_DOWN -> {
                ignoreRemainingPointers = false
                maxPointers = 1
                gestureMoved = false
                twoFingerMoved = false
                dragging = false
                firstDownTime = event.eventTime
                val sx = event.x.toDouble()
                val sy = event.y.toDouble()
                prevCentroidX = sx
                prevCentroidY = sy
                dragStartScreenX = sx
                dragStartScreenY = sy
                prevSpan = 0.0
                pointerDownX.clear()
                pointerDownY.clear()
                val id = event.getPointerId(0)
                pointerDownX[id] = event.x
                pointerDownY[id] = event.y

                val rc = routeConfig
                val isStylus = event.getToolType(0) == MotionEvent.TOOL_TYPE_STYLUS
                if (rc != null && (isStylus || rc.allowFinger)) {
                    strokePointerId = id
                    strokeIsStylus = isStylus
                    strokeActive = false
                    strokeStartScreenX = sx
                    strokeStartScreenY = sy
                    strokeLastScreenX = sx
                    strokeLastScreenY = sy
                    pendingStrokePoints.clear()
                    screenToWorld(sx, sy)?.let { pendingStrokePoints.add(it) }
                    if (isStylus) {
                        onStylus?.invoke()
                    }
                } else {
                    strokePointerId = -1
                    strokeIsStylus = false
                    strokeActive = false
                    pendingStrokePoints.clear()
                }

                gestureDetector.onTouchEvent(event)
            }

            MotionEvent.ACTION_POINTER_DOWN -> {
                if (ignoreRemainingPointers) return true
                if (strokePointerId != -1 && strokeIsStylus) {
                    // Palm resting on screen while drawing with a stylus: ignore it.
                    return true
                }
                maxPointers = max(maxPointers, event.pointerCount)
                if (strokePointerId != -1) {
                    // Second finger while drawing with a finger: two fingers always pan and zoom.
                    if (strokeActive) {
                        val wasSchematicWire = routeConfig?.isSchematicWire == true
                        cancelStroke()
                        if (wasSchematicWire) {
                            onSchematicWireFinished?.invoke(null)
                        }
                        pushOverlay()
                        requestRender()
                    } else {
                        strokePointerId = -1
                        strokeIsStylus = false
                        pendingStrokePoints.clear()
                    }
                }
                if (dragging) {
                    dragging = false
                    dragOffset = null
                    pushHighlightOffset()
                    requestRender()
                }
                val idx = event.actionIndex
                val id = event.getPointerId(idx)
                pointerDownX[id] = event.getX(idx)
                pointerDownY[id] = event.getY(idx)
                rebasePointers(event, ignoreIndex = -1)
                cancelGestureDetector(event)
            }

            MotionEvent.ACTION_MOVE -> {
                if (ignoreRemainingPointers) return true
                if (strokePointerId != -1) {
                    val idx = event.findPointerIndex(strokePointerId)
                    if (idx >= 0) {
                        val target = if (strokeActive) strokeWorldPoints else pendingStrokePoints
                        val hist = event.historySize
                        for (h in 0 until hist) {
                            appendStrokeScreenPoint(
                                target,
                                event.getHistoricalX(idx, h).toDouble(),
                                event.getHistoricalY(idx, h).toDouble(),
                            )
                        }
                        val curX = event.getX(idx).toDouble()
                        val curY = event.getY(idx).toDouble()
                        appendStrokeScreenPoint(target, curX, curY)

                        if (!strokeActive) {
                            gestureDetector.onTouchEvent(event)
                            if (hypot(curX - strokeStartScreenX, curY - strokeStartScreenY) > STROKE_START_DP * density) {
                                strokeActive = true
                                gestureMoved = true
                                stopSettle()
                                cancelGestureDetector(event)
                                activeRoutePreview?.close()
                                activeRoutePreview = null
                                activeSchematicWirePreview = null
                                activeRouteOverlay = null
                                strokeWorldPoints.clear()
                                strokeWorldPoints.addAll(pendingStrokePoints)
                                pendingStrokePoints.clear()
                                lastRouteBuildMs = 0L
                            }
                        }

                        if (strokeActive) {
                            val now = SystemClock.uptimeMillis()
                            val isSchematicWire = routeConfig?.isSchematicWire == true
                            val hasPreview = if (isSchematicWire) {
                                activeSchematicWirePreview != null
                            } else {
                                activeRoutePreview != null
                            }
                            if (now - lastRouteBuildMs >= ROUTE_BUILD_INTERVAL_MS || !hasPreview) {
                                lastRouteBuildMs = now
                                if (isSchematicWire) {
                                    val built = buildLiveSchematicWirePreview()
                                    activeSchematicWirePreview = built
                                    activeRouteOverlay = built?.toOverlayData(
                                        routeConfig?.colorArgb ?: SCHEMATIC_WIRE_COLOR,
                                    )
                                } else {
                                    val built = buildLiveRoutePreview()
                                    activeRoutePreview?.close()
                                    activeRoutePreview = built
                                    activeRouteOverlay = built?.toOverlayData(
                                        routeConfig?.colorArgb ?: DEFAULT_ROUTE_COLOR,
                                    )
                                }
                            }
                            pushOverlay()
                            requestRender()
                        }
                    }
                    return true
                }

                if (dragging) {
                    val raw = screenDeltaToWorld(
                        event.x.toDouble() - dragStartScreenX,
                        event.y.toDouble() - dragStartScreenY,
                    )
                    if (raw != null) {
                        dragOffset = onDragSnap?.invoke(raw) ?: raw
                        pushHighlightOffset()
                        requestRender()
                    }
                    return true
                }

                // When finger drawing is on, one finger does not pan the board; two fingers always pan/zoom.
                if (routeConfig?.allowFinger == true && event.pointerCount == 1) {
                    return true
                }

                if (maxPointers == 1) {
                    gestureDetector.onTouchEvent(event)
                }

                // Track whether any pointer moved beyond touchSlop (invalidates two-finger tap).
                if (!twoFingerMoved) {
                    for (i in 0 until event.pointerCount) {
                        val id = event.getPointerId(i)
                        val sx = pointerDownX[id] ?: continue
                        val sy = pointerDownY[id] ?: continue
                        if (hypot((event.getX(i) - sx).toDouble(), (event.getY(i) - sy).toDouble()) > touchSlop) {
                            twoFingerMoved = true
                            break
                        }
                    }
                }

                val cx: Double
                val cy: Double
                val span: Double
                val active = event.pointerCount
                if (active > 0) {
                    var sumX = 0.0
                    var sumY = 0.0
                    for (i in 0 until active) {
                        sumX += event.getX(i).toDouble()
                        sumY += event.getY(i).toDouble()
                    }
                    cx = sumX / active
                    cy = sumY / active
                    span = if (active >= 2) {
                        var sumDist = 0.0
                        for (i in 0 until active) {
                            sumDist += hypot(event.getX(i).toDouble() - cx, event.getY(i).toDouble() - cy)
                        }
                        2.0 * sumDist / active
                    } else {
                        0.0
                    }

                    if (!gestureMoved) {
                        val moved = if (active >= 2) {
                            hypot(cx - prevCentroidX, cy - prevCentroidY) > touchSlop * 0.5 ||
                                (prevSpan > 0.0 && abs(span - prevSpan) > touchSlop * 0.5)
                        } else {
                            hypot(cx - prevCentroidX, cy - prevCentroidY) > touchSlop
                        }
                        if (moved) {
                            if (active == 1 && maxPointers == 1 && routeConfig == null && onDragBegin != null) {
                                val startWorld = screenToWorld(dragStartScreenX, dragStartScreenY)
                                val tol = synchronized(cameraLock) { camera.touchToleranceMm(density) }
                                if (startWorld != null && onDragBegin?.invoke(startWorld, tol) == true) {
                                    dragging = true
                                    gestureMoved = true
                                    cancelGestureDetector(event)
                                    val raw = screenDeltaToWorld(cx - dragStartScreenX, cy - dragStartScreenY)
                                    if (raw != null) {
                                        dragOffset = onDragSnap?.invoke(raw) ?: raw
                                        pushHighlightOffset()
                                        requestRender()
                                    }
                                    return true
                                }
                            }
                            gestureMoved = true
                            prevCentroidX = cx
                            prevCentroidY = cy
                            prevSpan = span
                        }
                    } else {
                        val dx = cx - prevCentroidX
                        val dy = cy - prevCentroidY
                        var changed = false

                        synchronized(cameraLock) {
                            if (viewportWidth > 0 && viewportHeight > 0) {
                                if (dx != 0.0 || dy != 0.0) {
                                    camera.panByPixels(dx, dy, flipped)
                                    cameraAtFit = false
                                    changed = true
                                }
                                if (active >= 2 && prevSpan > MIN_SPAN_PX && span > MIN_SPAN_PX) {
                                    val factor = span / prevSpan
                                    if (abs(factor - 1.0) > 1e-4) {
                                        camera.zoomAt(
                                            factor = factor,
                                            pivotPx = cx,
                                            pivotPy = cy,
                                            viewportWidth = viewportWidth.toDouble(),
                                            viewportHeight = viewportHeight.toDouble(),
                                            flipped = flipped,
                                        )
                                        cameraAtFit = false
                                        changed = true
                                    }
                                }
                            }
                        }

                        prevCentroidX = cx
                        prevCentroidY = cy
                        prevSpan = span
                        if (changed) {
                            requestRender()
                        }
                    }
                }
            }

            MotionEvent.ACTION_POINTER_UP -> {
                if (ignoreRemainingPointers) return true
                val upIndex = event.actionIndex
                val upId = event.getPointerId(upIndex)
                if (strokePointerId != -1) {
                    if (upId == strokePointerId) {
                        val wasStylus = strokeIsStylus
                        if (strokeActive) {
                            finishActiveStroke(
                                event.getX(upIndex).toDouble(),
                                event.getY(upIndex).toDouble(),
                            )
                        } else {
                            strokePointerId = -1
                            strokeIsStylus = false
                            pendingStrokePoints.clear()
                        }
                        if (wasStylus) {
                            ignoreRemainingPointers = true
                            return true
                        }
                    } else {
                        // An ignored palm pointer lifted while stylus is still drawing.
                        return true
                    }
                }
                pointerDownX.remove(upId)
                pointerDownY.remove(upId)
                rebasePointers(event, ignoreIndex = upIndex)
            }

            MotionEvent.ACTION_UP -> {
                if (ignoreRemainingPointers) {
                    ignoreRemainingPointers = false
                    prevSpan = 0.0
                    pointerDownX.clear()
                    pointerDownY.clear()
                    return true
                }
                if (strokePointerId != -1) {
                    val idx = event.findPointerIndex(strokePointerId)
                    val endX = if (idx >= 0) event.getX(idx).toDouble() else strokeLastScreenX
                    val endY = if (idx >= 0) event.getY(idx).toDouble() else strokeLastScreenY
                    val wasActive = strokeActive
                    if (wasActive) {
                        finishActiveStroke(endX, endY)
                    } else {
                        strokePointerId = -1
                        strokeIsStylus = false
                        pendingStrokePoints.clear()
                        gestureDetector.onTouchEvent(event)
                        performClick()
                    }
                    prevSpan = 0.0
                    pointerDownX.clear()
                    pointerDownY.clear()
                    return true
                }

                if (dragging) {
                    val raw = screenDeltaToWorld(
                        event.x.toDouble() - dragStartScreenX,
                        event.y.toDouble() - dragStartScreenY,
                    )
                    dragging = false
                    dragOffset = null
                    if (raw != null) {
                        val snapped = onDragSnap?.invoke(raw) ?: raw
                        val accepted = onDragEnd?.invoke(raw) == true
                        committedDragOffset = if (accepted && hypot(snapped.x, snapped.y) > 1e-6) snapped else null
                        pushHighlightOffset()
                        requestRender()
                    } else {
                        pushHighlightOffset()
                        requestRender()
                    }
                    prevSpan = 0.0
                    pointerDownX.clear()
                    pointerDownY.clear()
                    return true
                }

                if (maxPointers == 1) {
                    gestureDetector.onTouchEvent(event)
                } else if (
                    maxPointers == 2 &&
                    !twoFingerMoved &&
                    !gestureMoved &&
                    (event.eventTime - firstDownTime) <= TWO_FINGER_TAP_TIMEOUT_MS
                ) {
                    synchronized(cameraLock) {
                        needsFit = true
                    }
                    requestRender()
                }
                if (!gestureMoved) {
                    performClick()
                }
                prevSpan = 0.0
                pointerDownX.clear()
                pointerDownY.clear()
            }

            MotionEvent.ACTION_CANCEL -> {
                ignoreRemainingPointers = false
                if (strokePointerId != -1) {
                    if (strokeActive) {
                        val wasSchematicWire = routeConfig?.isSchematicWire == true
                        cancelStroke()
                        if (wasSchematicWire) {
                            onSchematicWireFinished?.invoke(null)
                        }
                        pushOverlay()
                        requestRender()
                    } else {
                        strokePointerId = -1
                        strokeIsStylus = false
                        pendingStrokePoints.clear()
                    }
                }
                if (dragging) {
                    dragging = false
                    dragOffset = null
                    pushHighlightOffset()
                    requestRender()
                }
                gestureDetector.onTouchEvent(event)
                prevSpan = 0.0
                gestureMoved = false
                pointerDownX.clear()
                pointerDownY.clear()
            }
        }

        return true
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        if (event.actionMasked == MotionEvent.ACTION_SCROLL &&
            (event.isFromSource(InputDevice.SOURCE_CLASS_POINTER) ||
                event.isFromSource(InputDevice.SOURCE_MOUSE))
        ) {
            val vScroll = event.getAxisValue(MotionEvent.AXIS_VSCROLL)
            if (vScroll != 0f) {
                val factor = 1.18.pow(vScroll.toDouble())
                synchronized(cameraLock) {
                    if (viewportWidth > 0 && viewportHeight > 0) {
                        camera.zoomAt(
                            factor = factor,
                            pivotPx = event.x.toDouble(),
                            pivotPy = event.y.toDouble(),
                            viewportWidth = viewportWidth.toDouble(),
                            viewportHeight = viewportHeight.toDouble(),
                            flipped = flipped,
                        )
                        cameraAtFit = false
                    }
                }
                requestRender()
                return true
            }
        }
        return super.onGenericMotionEvent(event)
    }

    private fun screenToWorld(px: Double, py: Double): PointD? {
        synchronized(cameraLock) {
            if (viewportWidth <= 0 || viewportHeight <= 0) return null
            return camera.screenToWorld(
                px = px,
                py = py,
                viewportWidth = viewportWidth.toDouble(),
                viewportHeight = viewportHeight.toDouble(),
                flipped = flipped,
            )
        }
    }

    private fun screenDeltaToWorld(dxPx: Double, dyPx: Double): PointD? {
        synchronized(cameraLock) {
            if (camera.zoom <= 0.0) return null
            val sign = if (flipped) -1.0 else 1.0
            return PointD(
                x = dxPx / camera.zoom * sign,
                y = dyPx / camera.zoom,
            )
        }
    }

    private fun appendStrokeScreenPoint(target: MutableList<PointD>, sx: Double, sy: Double) {
        if (target.isNotEmpty()) {
            val minStep = STROKE_SAMPLE_DP * density
            if (hypot(sx - strokeLastScreenX, sy - strokeLastScreenY) < minStep) {
                return
            }
        }
        val world = screenToWorld(sx, sy) ?: return
        strokeLastScreenX = sx
        strokeLastScreenY = sy
        target.add(world)
    }

    private fun buildLiveRoutePreview(): RoutePreview? {
        if (strokeWorldPoints.size < 2) return null
        val zoom = synchronized(cameraLock) { camera.zoom }
        if (zoom <= 0.0) return null
        val tol = (5.0 * density / zoom).coerceIn(0.03, 2.0)
        val snap = (16.0 * density / zoom).coerceIn(0.15, 3.0)
        return routeBuilder?.invoke(strokeWorldPoints, tol, snap)
    }

    private fun buildLiveSchematicWirePreview(): SchematicWirePreview? {
        if (strokeWorldPoints.size < 2) return null
        val zoom = synchronized(cameraLock) { camera.zoom }
        if (zoom <= 0.0) return null
        val snap = (16.0 * density / zoom).coerceIn(0.15, 3.0)
        return schematicWireBuilder?.invoke(strokeWorldPoints, snap)
    }

    private fun finishActiveStroke(endScreenX: Double, endScreenY: Double) {
        screenToWorld(endScreenX, endScreenY)?.let { strokeWorldPoints.add(it) }
        if (routeConfig?.isSchematicWire == true) {
            val finished = buildLiveSchematicWirePreview()
            activeSchematicWirePreview = null
            activeRouteOverlay = null
            strokePointerId = -1
            strokeIsStylus = false
            strokeActive = false
            pendingStrokePoints.clear()

            val overlay = if (finished != null && finished.canCommit) {
                finished.toOverlayData(routeConfig?.colorArgb ?: SCHEMATIC_WIRE_COLOR)
            } else {
                null
            }
            val accepted = onSchematicWireFinished?.invoke(finished) == true
            if (accepted && overlay != null) {
                committedRouteOverlay = overlay
            }

            startSettle()
            return
        }

        val finished = buildLiveRoutePreview()
        activeRoutePreview?.close()
        activeRoutePreview = null
        activeSchematicWirePreview = null
        activeRouteOverlay = null
        strokePointerId = -1
        strokeIsStylus = false
        strokeActive = false
        pendingStrokePoints.clear()

        val overlay = if (finished != null && finished.canCommit) {
            finished.toOverlayData(routeConfig?.colorArgb ?: DEFAULT_ROUTE_COLOR)
        } else {
            null
        }
        val callback = onRouteFinished
        val accepted = if (callback != null) {
            callback(finished)
        } else {
            finished?.close()
            false
        }
        if (accepted && overlay != null) {
            committedRouteOverlay = overlay
        }

        startSettle()
    }

    private fun cancelStroke() {
        stopSettle()
        strokePointerId = -1
        strokeIsStylus = false
        strokeActive = false
        pendingStrokePoints.clear()
        strokeWorldPoints.clear()
        activeRoutePreview?.close()
        activeRoutePreview = null
        activeSchematicWirePreview = null
        activeRouteOverlay = null
    }

    private fun startSettle() {
        settleStartMs = SystemClock.uptimeMillis()
        removeCallbacks(settleRunnable)
        pushOverlay()
        requestRender()
        postOnAnimation(settleRunnable)
    }

    private fun stopSettle() {
        settleStartMs = 0L
        removeCallbacks(settleRunnable)
    }

    private fun rebasePointers(event: MotionEvent, ignoreIndex: Int) {
        var count = 0
        var sumX = 0.0
        var sumY = 0.0
        for (i in 0 until event.pointerCount) {
            if (i == ignoreIndex) continue
            sumX += event.getX(i).toDouble()
            sumY += event.getY(i).toDouble()
            count++
        }
        if (count == 0) {
            prevSpan = 0.0
            return
        }
        val cx = sumX / count
        val cy = sumY / count
        prevCentroidX = cx
        prevCentroidY = cy
        prevSpan = if (count >= 2) {
            var sumDist = 0.0
            for (i in 0 until event.pointerCount) {
                if (i == ignoreIndex) continue
                sumDist += hypot(event.getX(i).toDouble() - cx, event.getY(i).toDouble() - cy)
            }
            2.0 * sumDist / count
        } else {
            0.0
        }
    }

    private fun cancelGestureDetector(source: MotionEvent) {
        val cancel = MotionEvent.obtain(source)
        cancel.action = MotionEvent.ACTION_CANCEL
        gestureDetector.onTouchEvent(cancel)
        cancel.recycle()
    }

    private inline fun withRenderer(block: (Long) -> Unit) {
        rendererLock.read {
            val h = rendererHandle
            if (h != 0L) {
                block(h)
            }
        }
    }

    private fun applyPendingCameraLocked(width: Int, height: Int) {
        if (width <= 0 || height <= 0) return
        val bounds = boardBounds
        if (needsFit && bounds != null) {
            camera.fit(
                bounds = bounds,
                viewportWidth = width.toDouble(),
                viewportHeight = height.toDouble(),
                topInsetPx = fitTopInsetPx.toDouble(),
                bottomInsetPx = fitBottomInsetPx.toDouble(),
            )
            needsFit = false
            cameraAtFit = true
        }
        val focus = pendingFocus
        if (focus != null) {
            pendingFocus = null
            if (focus.besideBar != null) {
                camera.reveal(
                    target = focus.bounds,
                    bar = focus.besideBar,
                    viewportWidth = width.toDouble(),
                    viewportHeight = height.toDouble(),
                    bottomPx = height - fitBottomInsetPx.toDouble(),
                    flipped = flipped,
                )
            } else {
                camera.focus(
                    target = focus.bounds,
                    boardBounds = bounds,
                    viewportWidth = width.toDouble(),
                    viewportHeight = height.toDouble(),
                    density = density,
                    reserveRight = focus.reserveRight,
                    flipped = flipped,
                )
            }
            cameraAtFit = false
        }
    }

    private inner class GlRenderer : Renderer {
        private var surfaceWidth: Int = 0
        private var surfaceHeight: Int = 0

        override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
            withRenderer { r -> NativeCore.rendererSurfaceCreated(r) }
        }

        override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
            surfaceWidth = width
            surfaceHeight = height
            synchronized(cameraLock) {
                viewportWidth = width
                viewportHeight = height
                applyPendingCameraLocked(width, height)
            }
        }

        override fun onDrawFrame(gl: GL10?) {
            val w = surfaceWidth
            val h = surfaceHeight
            val snapshot = synchronized(cameraLock) {
                if (w > 0 && h > 0) {
                    viewportWidth = w
                    viewportHeight = h
                    applyPendingCameraLocked(w, h)
                }
                camera.snapshot()
            }
            withRenderer { r ->
                val status = NativeCore.rendererDraw(
                    renderer = r,
                    width = w,
                    height = h,
                    centerX = snapshot.centerX,
                    centerY = snapshot.centerY,
                    zoom = snapshot.zoom,
                    density = density,
                )
                if (status != 0) {
                    val sizes = NativeCore.rendererErrorSizesMB(r)
                    val vMB = sizes.getOrElse(0) { 0 }
                    val iMB = sizes.getOrElse(1) { 0 }
                    post { onRenderError?.invoke(status, vMB, iMB) }
                }
            }
        }
    }

    /**
     * Picks an OpenGL ES 3-compatible EGLConfig with an 8-bit stencil buffer and 4x MSAA,
     * falling back to 2x MSAA and then non-multisampled configs if unsupported.
     */
    private class BoardEglConfigChooser : EGLConfigChooser {
        override fun chooseConfig(egl: EGL10, display: EGLDisplay): EGLConfig {
            val candidates = listOf(
                attribs(r = 8, g = 8, b = 8, a = 8, stencil = 8, samples = 4),
                attribs(r = 8, g = 8, b = 8, a = 0, stencil = 8, samples = 4),
                attribs(r = 8, g = 8, b = 8, a = 8, stencil = 8, samples = 2),
                attribs(r = 8, g = 8, b = 8, a = 0, stencil = 8, samples = 2),
                attribs(r = 8, g = 8, b = 8, a = 8, stencil = 8, samples = 0),
                attribs(r = 8, g = 8, b = 8, a = 0, stencil = 8, samples = 0),
                attribs(r = 5, g = 6, b = 5, a = 0, stencil = 8, samples = 0),
                intArrayOf(
                    EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                    EGL10.EGL_STENCIL_SIZE, 8,
                    EGL10.EGL_NONE,
                ),
            )

            val numConfig = IntArray(1)
            for (spec in candidates) {
                if (!egl.eglChooseConfig(display, spec, null, 0, numConfig) || numConfig[0] <= 0) {
                    continue
                }
                val count = numConfig[0]
                val configs = arrayOfNulls<EGLConfig>(count)
                if (!egl.eglChooseConfig(display, spec, configs, count, numConfig)) {
                    continue
                }
                val chosen = pickBest(egl, display, configs)
                if (chosen != null) return chosen
            }

            // Absolute last resort: any ES2/3 config.
            val fallbackSpec = intArrayOf(
                EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                EGL10.EGL_NONE,
            )
            if (egl.eglChooseConfig(display, fallbackSpec, null, 0, numConfig) && numConfig[0] > 0) {
                val configs = arrayOfNulls<EGLConfig>(numConfig[0])
                if (egl.eglChooseConfig(display, fallbackSpec, configs, configs.size, numConfig)) {
                    configs.firstOrNull { it != null }?.let { return it }
                }
            }

            throw IllegalArgumentException("No suitable OpenGL ES 3 EGLConfig found")
        }

        private fun attribs(r: Int, g: Int, b: Int, a: Int, stencil: Int, samples: Int): IntArray {
            val list = ArrayList<Int>(20)
            list.add(EGL14.EGL_RENDERABLE_TYPE)
            list.add(EGL14.EGL_OPENGL_ES2_BIT)
            list.add(EGL10.EGL_RED_SIZE)
            list.add(r)
            list.add(EGL10.EGL_GREEN_SIZE)
            list.add(g)
            list.add(EGL10.EGL_BLUE_SIZE)
            list.add(b)
            if (a > 0) {
                list.add(EGL10.EGL_ALPHA_SIZE)
                list.add(a)
            }
            list.add(EGL10.EGL_STENCIL_SIZE)
            list.add(stencil)
            if (samples > 0) {
                list.add(EGL10.EGL_SAMPLE_BUFFERS)
                list.add(1)
                list.add(EGL10.EGL_SAMPLES)
                list.add(samples)
            }
            list.add(EGL10.EGL_NONE)
            return list.toIntArray()
        }

        private fun pickBest(egl: EGL10, display: EGLDisplay, configs: Array<EGLConfig?>): EGLConfig? {
            var best: EGLConfig? = null
            var bestDepth = Int.MAX_VALUE
            val value = IntArray(1)

            for (config in configs) {
                if (config == null) continue
                val stencil = attrib(egl, display, config, EGL10.EGL_STENCIL_SIZE, value)
                if (stencil < 8) continue
                val depth = attrib(egl, display, config, EGL10.EGL_DEPTH_SIZE, value)
                if (best == null || depth < bestDepth) {
                    best = config
                    bestDepth = depth
                }
            }
            return best ?: configs.firstOrNull { it != null }
        }

        private fun attrib(egl: EGL10, display: EGLDisplay, config: EGLConfig, attr: Int, buf: IntArray): Int {
            return if (egl.eglGetConfigAttrib(display, config, attr, buf)) buf[0] else 0
        }
    }

    companion object {
        private const val MIN_SPAN_PX = 16.0
        private const val TWO_FINGER_TAP_TIMEOUT_MS = 350L
        private const val STROKE_SAMPLE_DP = 0.75
        private const val STROKE_START_DP = 6.0
        private const val ROUTE_BUILD_INTERVAL_MS = 40L
        private const val SETTLE_DURATION_MS = 450L
        private const val DEFAULT_ROUTE_COLOR = 0xFFC73333.toInt()
        private const val SCHEMATIC_WIRE_COLOR = 0xFF009600.toInt()
    }
}
