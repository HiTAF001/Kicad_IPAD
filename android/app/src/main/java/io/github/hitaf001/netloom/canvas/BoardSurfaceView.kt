// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.canvas

import android.content.Context
import android.opengl.EGL14
import android.opengl.GLSurfaceView
import android.view.GestureDetector
import android.view.InputDevice
import android.view.MotionEvent
import android.view.ViewConfiguration
import io.github.hitaf001.netloom.core.BoardBounds
import io.github.hitaf001.netloom.core.FocusRequest
import io.github.hitaf001.netloom.core.HighlightSpec
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.NativeCore
import io.github.hitaf001.netloom.core.ObjectCategory
import io.github.hitaf001.netloom.core.PointD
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
 * `RENDERMODE_WHEN_DIRTY`, custom multi-pointer pan/pinch tracking, tap/double-tap, two-finger tap,
 * and mouse wheel zoom.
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
    private var pendingFocus: FocusRequest? = null

    private var currentBoard: LoadedBoard? = null
    private var visibleSlots: Set<Int> = emptySet()
    private var hiddenKinds: Set<Int> = emptySet()
    private var flipped: Boolean = false
    private var lastFitToken: Int = -1
    private var highlight: HighlightSpec? = null
    private var measureA: PointD? = null
    private var measureB: PointD? = null
    private var lastFocusId: Int = 0

    var onTap: ((PointD, Double) -> Unit)? = null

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

    private val gestureDetector = GestureDetector(
        context,
        object : GestureDetector.SimpleOnGestureListener() {
            override fun onDown(e: MotionEvent): Boolean = true

            override fun onSingleTapConfirmed(e: MotionEvent): Boolean {
                if (maxPointers > 1 || gestureMoved) return false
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
                if (maxPointers > 1) return false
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

    /** Releases the native renderer after waiting for any active GL draw call to finish. */
    fun release() {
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
    ) {
        val boardChanged = board !== currentBoard
        var viewDirty = boardChanged
        var highlightDirty = boardChanged
        var overlayDirty = boardChanged
        var renderDirty = boardChanged

        if (boardChanged) {
            val sameDocument = board != null && currentBoard != null &&
                board.lineage != 0 && board.lineage == currentBoard!!.lineage
            currentBoard = board
            synchronized(cameraLock) {
                boardBounds = board?.bounds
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

        if (visibleSlots != this.visibleSlots || hiddenKinds != this.hiddenKinds || flipped != this.flipped) {
            this.visibleSlots = visibleSlots
            this.hiddenKinds = hiddenKinds
            synchronized(cameraLock) {
                this.flipped = flipped
            }
            viewDirty = true
            renderDirty = true
        }

        if (fitToken != lastFitToken) {
            lastFitToken = fitToken
            synchronized(cameraLock) {
                needsFit = true
            }
            renderDirty = true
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
                    NativeCore.rendererSetHighlight(r, spec.item.toIntArray(), spec.wholeNet)
                } else {
                    NativeCore.rendererSetHighlight(r, null, false)
                }
            }
        }

        if (overlayDirty) {
            val shapes = OverlayBuilder.buildMeasureOverlay(this.measureA, this.measureB)
            withRenderer { r -> NativeCore.rendererSetOverlay(r, shapes) }
        }

        if (renderDirty) {
            requestRender()
        }
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        if (w > 0 && h > 0) {
            synchronized(cameraLock) {
                viewportWidth = w
                viewportHeight = h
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
                maxPointers = 1
                gestureMoved = false
                twoFingerMoved = false
                firstDownTime = event.eventTime
                prevCentroidX = event.x.toDouble()
                prevCentroidY = event.y.toDouble()
                prevSpan = 0.0
                pointerDownX.clear()
                pointerDownY.clear()
                val id = event.getPointerId(0)
                pointerDownX[id] = event.x
                pointerDownY[id] = event.y
                gestureDetector.onTouchEvent(event)
            }

            MotionEvent.ACTION_POINTER_DOWN -> {
                maxPointers = max(maxPointers, event.pointerCount)
                val idx = event.actionIndex
                val id = event.getPointerId(idx)
                pointerDownX[id] = event.getX(idx)
                pointerDownY[id] = event.getY(idx)
                rebasePointers(event, ignoreIndex = -1)
                cancelGestureDetector(event)
            }

            MotionEvent.ACTION_MOVE -> {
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
                val upIndex = event.actionIndex
                val upId = event.getPointerId(upIndex)
                pointerDownX.remove(upId)
                pointerDownY.remove(upId)
                rebasePointers(event, ignoreIndex = upIndex)
            }

            MotionEvent.ACTION_UP -> {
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
                    }
                }
                requestRender()
                return true
            }
        }
        return super.onGenericMotionEvent(event)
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
            camera.fit(bounds, width.toDouble(), height.toDouble())
            needsFit = false
        }
        val focus = pendingFocus
        if (focus != null) {
            pendingFocus = null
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
                NativeCore.rendererDraw(
                    renderer = r,
                    width = w,
                    height = h,
                    centerX = snapshot.centerX,
                    centerY = snapshot.centerY,
                    zoom = snapshot.zoom,
                    density = density,
                )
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
    }
}
