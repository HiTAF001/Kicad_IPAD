// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.canvas

import android.animation.ValueAnimator
import android.content.Context
import android.opengl.EGL14
import android.opengl.GLSurfaceView
import android.view.GestureDetector
import android.view.InputDevice
import android.view.MotionEvent
import android.view.ViewConfiguration
import android.view.animation.DecelerateInterpolator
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
import io.github.hitaf001.netloom.core.BoardScene
import io.github.hitaf001.netloom.core.NativeCore
import java.util.concurrent.locks.ReentrantReadWriteLock
import javax.microedition.khronos.egl.EGL10
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.egl.EGLDisplay
import javax.microedition.khronos.opengles.GL10
import kotlin.concurrent.read
import kotlin.concurrent.write
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.pow

/** Directions the 3D view can be asked for. */
enum class View3D { ANGLED, FRONT, BACK, FIT }

/** Asks the 3D view to turn; a new [id] makes the same [view] count again. */
data class View3DRequest(val view: View3D, val id: Int)

/**
 * OpenGL ES 3 view of a [BoardScene]. One finger turns the board, two fingers move and zoom it, a
 * double tap comes closer, a two-finger tap shows the whole board again. The first look is from below
 * when `fromBack`. The camera's arithmetic is in the C++ core (`camera3d.h`).
 */
class Board3DView(context: Context, fromBack: Boolean) : GLSurfaceView(context) {

    private val rendererLock = ReentrantReadWriteLock()
    private var rendererHandle: Long = NativeCore.sceneRendererCreate()

    private val cameraLock = Any()
    private val camera = doubleArrayOf(
        0.0, 0.0, 0.0,
        if (fromBack) 180.0 - ANGLED_YAW else ANGLED_YAW,
        if (fromBack) -ANGLED_PITCH else ANGLED_PITCH,
        100.0,
    )
    private var scene: BoardScene? = null
    private var animator: ValueAnimator? = null

    /** The whole board stays in sight when the view changes size, until the user moves or zooms it. */
    private var keepFitted = true
    private var lastRequest = 0

    private var lastX = 0.0
    private var lastY = 0.0
    private var lastSpan = 0.0

    /** Two fingers were down in this gesture: the one that stays a little longer must not turn the board. */
    private var movedWithTwo = false
    private var tapPossible = false
    private var tapPath = 0.0
    private val touchSlop = ViewConfiguration.get(context).scaledTouchSlop

    var onProblem: (() -> Unit)? = null

    /** A tap on a part (its board footprint) or on nothing (-1). */
    var onPick: ((Int) -> Unit)? = null
    private var selected = IntArray(0)

    private val gestureDetector = GestureDetector(
        context,
        object : GestureDetector.SimpleOnGestureListener() {
            override fun onDown(e: MotionEvent): Boolean = true

            override fun onDoubleTap(e: MotionEvent): Boolean {
                zoomAt(2.0, e.x.toDouble(), e.y.toDouble())
                return true
            }

            override fun onSingleTapConfirmed(e: MotionEvent): Boolean {
                pickAt(e.x.toDouble(), e.y.toDouble())
                return true
            }
        },
    )

    init {
        setEGLContextClientVersion(3)
        setEGLConfigChooser(DepthConfigChooser())
        preserveEGLContextOnPause = true
        // above the 2D board, which stays where it is underneath
        setZOrderMediaOverlay(true)
        setRenderer(GlRenderer())
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    /** Releases the native renderer after waiting for a frame that is being drawn. */
    fun release() {
        animator?.cancel()
        scene = null
        onPause()
        rendererLock.write {
            val h = rendererHandle
            rendererHandle = 0L
            if (h != 0L) NativeCore.sceneRendererFree(h)
        }
    }

    /** [scene] stays the caller's; it must not be closed before another one (or null) is set. */
    fun setScene(scene: BoardScene?) {
        if (scene === this.scene) return
        val first = this.scene == null
        this.scene = scene
        withRenderer { r -> NativeCore.sceneRendererSetScene(r, scene?.withHandle { it } ?: 0L) }
        // an edited board keeps the point of view
        if (first || keepFitted) fitNow()
        requestRender()
    }

    /** Footprints whose parts are drawn in the selection colour. */
    fun setSelected(footprints: IntArray) {
        if (footprints.contentEquals(selected)) return
        selected = footprints
        withRenderer { r -> NativeCore.sceneRendererSetSelected(r, footprints) }
        requestRender()
    }

    /** The part under a view point, through the same camera the frame is drawn with. */
    private fun pickAt(x: Double, y: Double) {
        val w = width.coerceAtLeast(1).toDouble()
        val h = height.coerceAtLeast(1).toDouble()
        val view = synchronized(cameraLock) { camera.copyOf() }
        val footprint = scene?.withHandle { s ->
            NativeCore.scenePick(s, view, w / h, x / w * 2.0 - 1.0, 1.0 - y / h * 2.0)
        } ?: -1
        onPick?.invoke(footprint)
    }

    fun request(request: View3DRequest?) {
        if (request == null || request.id == lastRequest) return
        lastRequest = request.id
        show(request.view)
    }

    private fun show(view: View3D) {
        val target = synchronized(cameraLock) { camera.copyOf() }
        when (view) {
            View3D.FRONT -> turn(target, yaw = 0.0, pitch = 90.0)
            // like the 2D view from below: the board's top edge stays up
            View3D.BACK -> turn(target, yaw = 180.0, pitch = -90.0)
            View3D.ANGLED -> if (target[PITCH] >= 0) {
                turn(target, yaw = ANGLED_YAW, pitch = ANGLED_PITCH)
            } else {
                turn(target, yaw = 180.0 - ANGLED_YAW, pitch = -ANGLED_PITCH)
            }
            View3D.FIT -> Unit
        }
        keepFitted = true
        if (width <= 0 || height <= 0) {
            synchronized(cameraLock) { target.copyInto(camera) }
            return
        }
        scene?.withHandle { NativeCore.cameraFit(target, it, aspect()) }
        animateTo(target)
    }

    private fun turn(target: DoubleArray, yaw: Double, pitch: Double) {
        // the shorter way round
        val turns = Math.rint((target[YAW] - yaw) / 360.0)
        target[YAW] = yaw + turns * 360.0
        target[PITCH] = pitch
    }

    private fun animateTo(target: DoubleArray) {
        animator?.cancel()
        val start = synchronized(cameraLock) { camera.copyOf() }
        animator = ValueAnimator.ofFloat(0f, 1f).apply {
            duration = 350L
            interpolator = DecelerateInterpolator()
            addUpdateListener { a ->
                val t = (a.animatedValue as Float).toDouble()
                synchronized(cameraLock) {
                    for (i in camera.indices) camera[i] = start[i] + (target[i] - start[i]) * t
                }
                requestRender()
            }
            start()
        }
    }

    private fun aspect(): Double = width.toDouble() / height.coerceAtLeast(1)

    private fun fitNow() {
        if (width <= 0 || height <= 0) return
        synchronized(cameraLock) {
            scene?.withHandle { NativeCore.cameraFit(camera, it, aspect()) }
        }
    }

    private fun zoomAt(factor: Double, x: Double, y: Double) {
        if (height <= 0 || !factor.isFinite() || factor <= 0.0) return
        stopAnimation()
        keepFitted = false
        synchronized(cameraLock) {
            scene?.withHandle {
                NativeCore.cameraZoom(camera, it, factor, (x - width / 2.0) / height, (y - height / 2.0) / height)
            }
        }
        requestRender()
    }

    private fun stopAnimation() {
        animator?.cancel()
        animator = null
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        if (keepFitted) {
            stopAnimation()
            fitNow()
        }
        requestRender()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        gestureDetector.onTouchEvent(event)
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                stopAnimation()
                movedWithTwo = false
                tapPossible = false
                rebase(event, skip = -1)
            }
            MotionEvent.ACTION_POINTER_DOWN -> {
                movedWithTwo = true
                tapPossible = event.pointerCount == 2
                tapPath = 0.0
                rebase(event, skip = -1)
            }
            MotionEvent.ACTION_UP -> {
                if (tapPossible && tapPath < touchSlop &&
                    event.eventTime - event.downTime <= TWO_FINGER_TAP_TIMEOUT_MS
                ) {
                    show(View3D.FIT)
                }
            }
            MotionEvent.ACTION_POINTER_UP -> rebase(event, skip = event.actionIndex)
            MotionEvent.ACTION_MOVE -> {
                val oldX = lastX
                val oldY = lastY
                val oldSpan = lastSpan
                rebase(event, skip = -1)
                val h = height.coerceAtLeast(1).toDouble()
                val dx = (lastX - oldX) / h
                val dy = (lastY - oldY) / h
                val mouseMove = event.isFromSource(InputDevice.SOURCE_MOUSE) &&
                    event.buttonState and (MotionEvent.BUTTON_SECONDARY or MotionEvent.BUTTON_TERTIARY) != 0
                tapPath += hypot(lastX - oldX, lastY - oldY)
                // two resting fingers tremble a little; that is still a tap
                if (movedWithTwo && tapPossible && tapPath < touchSlop && abs(lastSpan - oldSpan) < 1.0) return true
                if (movedWithTwo || mouseMove) {
                    tapPossible = false
                    keepFitted = false
                    synchronized(cameraLock) { NativeCore.cameraPan(camera, dx, dy) }
                    if (oldSpan > 0.0 && lastSpan > 0.0) zoomAt(lastSpan / oldSpan, lastX, lastY)
                } else {
                    synchronized(cameraLock) { NativeCore.cameraOrbit(camera, dx, dy) }
                }
                requestRender()
            }
        }
        return true
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        if (event.actionMasked == MotionEvent.ACTION_SCROLL) {
            zoomAt(1.2.pow(event.getAxisValue(MotionEvent.AXIS_VSCROLL).toDouble()), event.x.toDouble(), event.y.toDouble())
            return true
        }
        return super.onGenericMotionEvent(event)
    }

    /** Remembers the middle of the fingers and how far apart they are. */
    private fun rebase(event: MotionEvent, skip: Int) {
        val pointers = (0 until event.pointerCount).filter { it != skip }
        if (pointers.isEmpty()) return
        lastX = pointers.sumOf { event.getX(it).toDouble() } / pointers.size
        lastY = pointers.sumOf { event.getY(it).toDouble() } / pointers.size
        lastSpan = if (pointers.size < 2) {
            0.0
        } else {
            pointers.sumOf { hypot(event.getX(it) - lastX, event.getY(it) - lastY) } / pointers.size
        }
    }

    private inline fun withRenderer(block: (Long) -> Unit) {
        rendererLock.read {
            val h = rendererHandle
            if (h != 0L) block(h)
        }
    }

    private inner class GlRenderer : Renderer {
        private var surfaceWidth = 0
        private var surfaceHeight = 0

        override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
            withRenderer { NativeCore.sceneRendererSurfaceCreated(it) }
        }

        override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
            surfaceWidth = width
            surfaceHeight = height
        }

        override fun onDrawFrame(gl: GL10?) {
            val view = synchronized(cameraLock) { camera.copyOf() }
            withRenderer { r ->
                if (!NativeCore.sceneRendererDraw(r, surfaceWidth, surfaceHeight, view)) {
                    post { onProblem?.invoke() }
                }
            }
        }
    }

    /** 24 (else 16) bit depth, 8 bit stencil and the smoothest edges the device offers. */
    private class DepthConfigChooser : EGLConfigChooser {
        override fun chooseConfig(egl: EGL10, display: EGLDisplay): EGLConfig {
            for (depth in intArrayOf(24, 16)) {
                for (samples in intArrayOf(4, 2, 0)) {
                    choose(egl, display, depth, samples)?.let { return it }
                }
            }
            throw IllegalArgumentException("No suitable OpenGL ES 3 EGLConfig found")
        }

        private fun choose(egl: EGL10, display: EGLDisplay, depth: Int, samples: Int): EGLConfig? {
            val wanted = intArrayOf(
                EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                EGL10.EGL_RED_SIZE, 8,
                EGL10.EGL_GREEN_SIZE, 8,
                EGL10.EGL_BLUE_SIZE, 8,
                EGL10.EGL_DEPTH_SIZE, depth,
                EGL10.EGL_STENCIL_SIZE, 8,
                EGL10.EGL_SAMPLE_BUFFERS, if (samples > 0) 1 else 0,
                EGL10.EGL_SAMPLES, samples,
                EGL10.EGL_NONE,
            )
            val count = IntArray(1)
            val configs = arrayOfNulls<EGLConfig>(1)
            return if (egl.eglChooseConfig(display, wanted, configs, 1, count) && count[0] > 0) configs[0] else null
        }
    }

    private companion object {
        const val YAW = 3
        const val PITCH = 4
        const val ANGLED_YAW = -25.0
        const val ANGLED_PITCH = 50.0
        const val TWO_FINGER_TAP_TIMEOUT_MS = 300L
    }
}

/** Compose wrapper of [Board3DView]; pauses and resumes it with the activity. */
@Composable
fun Board3DCanvas(
    scene: BoardScene?,
    request: View3DRequest?,
    fromBack: Boolean,
    onProblem: () -> Unit,
    modifier: Modifier = Modifier,
    selected: IntArray = IntArray(0),
    onPick: (Int) -> Unit = {},
) {
    val latestOnProblem by rememberUpdatedState(onProblem)
    val latestOnPick by rememberUpdatedState(onPick)
    var surfaceView by remember { mutableStateOf<Board3DView?>(null) }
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
        onDispose { lifecycleOwner.lifecycle.removeObserver(observer) }
    }

    AndroidView(
        modifier = modifier,
        factory = { context ->
            Board3DView(context, fromBack).also { view ->
                surfaceView = view
                view.onProblem = { latestOnProblem() }
                view.onPick = { fp -> latestOnPick(fp) }
            }
        },
        update = { view ->
            view.setScene(scene)
            view.setSelected(selected)
            view.request(request)
        },
        onRelease = { view ->
            if (surfaceView === view) surfaceView = null
            view.release()
        },
    )
}
