// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.canvas

import io.github.hitaf001.netloom.core.BoardBounds
import io.github.hitaf001.netloom.core.PointD
import kotlin.math.max
import kotlin.math.min

/** Immutable camera state passed to the OpenGL ES thread for drawing one frame. */
data class CameraSnapshot(
    val centerX: Double,
    val centerY: Double,
    val zoom: Double,
)

/**
 * Pure Kotlin 2D camera matching `App/BoardRenderer.swift` and `board_renderer.cpp`.
 *
 * [centerX], [centerY] are in board millimetres; [zoom] is in surface pixels per millimetre.
 */
class Camera {
    var centerX: Double = 0.0
        private set
    var centerY: Double = 0.0
        private set
    var zoom: Double = 1.0
        private set
    var fitZoom: Double = 1.0
        private set

    fun snapshot(): CameraSnapshot = CameraSnapshot(centerX, centerY, zoom)

    fun clampZoom(value: Double): Double {
        val minZoom = if (fitZoom > 0.0) fitZoom / 50.0 else 1e-4
        return value.coerceIn(minZoom, MAX_ZOOM)
    }

    /**
     * Fits [bounds] into the visible vertical area of the surface (between [topInsetPx] and
     * `viewportHeight - bottomInsetPx`) with an 8 % margin.
     */
    fun fit(
        bounds: BoardBounds,
        viewportWidth: Double,
        viewportHeight: Double,
        topInsetPx: Double = 0.0,
        bottomInsetPx: Double = 0.0,
    ) {
        if (viewportWidth <= 0.0 || viewportHeight <= 0.0) return
        var top = topInsetPx.coerceAtLeast(0.0)
        var bottom = bottomInsetPx.coerceAtLeast(0.0)
        var availH = viewportHeight - top - bottom
        if (availH < 1.0) {
            top = 0.0
            bottom = 0.0
            availH = viewportHeight
        }
        val bw = max(bounds.width, 1.0)
        val bh = max(bounds.height, 1.0)
        val z = min(viewportWidth / (bw * FIT_MARGIN), availH / (bh * FIT_MARGIN))
        zoom = z
        fitZoom = z
        centerX = bounds.midX
        centerY = bounds.midY + ((bottom - top) / 2.0) / z
    }

    /**
     * Frames [target] in the viewport. When [reserveRight] is set, reserves space for the
     * selection card (on the right for wide surfaces > 700 dp, at the bottom for narrow surfaces)
     * and centres the target in the remaining area.
     */
    fun focus(
        target: BoardBounds,
        boardBounds: BoardBounds?,
        viewportWidth: Double,
        viewportHeight: Double,
        density: Double,
        reserveRight: Boolean,
        flipped: Boolean,
    ) {
        if (viewportWidth <= 0.0 || viewportHeight <= 0.0) return
        val bw = max(target.width, 0.5)
        val bh = max(target.height, 0.5)

        val scale = if (density > 0.0) density else 2.0
        val isWide = viewportWidth > 700.0 * scale
        val reserveX = if (reserveRight && isWide) {
            min(410.0 * scale, viewportWidth * 0.42)
        } else {
            0.0
        }
        val reserveY = if (reserveRight && !isWide) {
            min(360.0 * scale, viewportHeight * 0.48)
        } else {
            0.0
        }

        val availW = max(viewportWidth - reserveX, 1.0)
        val availH = max(viewportHeight - reserveY, 1.0)
        var factor = 2.2
        if (boardBounds != null) {
            val rel = max(bw / max(boardBounds.width, 1.0), bh / max(boardBounds.height, 1.0))
            factor = if (rel > 0.35) 1.1 else 2.2
        }

        zoom = clampZoom(min(availW / (bw * factor), availH / (bh * factor)))
        val sign = flipSign(flipped)
        centerX = target.midX + (reserveX / 2.0) / zoom * sign
        centerY = target.midY + (reserveY / 2.0) / zoom
    }

    /**
     * Puts [target] below [bar] (surface pixels) when the bar covers it or it is out of view; otherwise nothing
     * moves. The zoom changes only when the target does not fit there.
     */
    fun reveal(
        target: BoardBounds,
        bar: BoardBounds,
        viewportWidth: Double,
        viewportHeight: Double,
        bottomPx: Double,
        flipped: Boolean,
    ) {
        val margin = min(viewportWidth, bottomPx - bar.maxY) * 0.06
        val availW = viewportWidth - 2.0 * margin
        val availH = bottomPx - bar.maxY - 2.0 * margin
        if (availW <= 1.0 || availH <= 1.0 || zoom <= 0.0) return

        val middleX = viewportWidth / 2.0
        val middleY = viewportHeight / 2.0
        val x1 = (target.minX - centerX) * flipSign(flipped) * zoom + middleX
        val x2 = (target.maxX - centerX) * flipSign(flipped) * zoom + middleX
        val left = min(x1, x2)
        val right = max(x1, x2)
        val top = (target.minY - centerY) * zoom + middleY
        val bottom = (target.maxY - centerY) * zoom + middleY
        val covered = left < bar.maxX && right > bar.minX && top < bar.maxY && bottom > bar.minY
        val inView = left >= 0.0 && right <= viewportWidth && top >= 0.0 && bottom <= bottomPx
        if (inView && !covered) return

        zoom = clampZoom(min(zoom, min(availW / max(target.width, 1e-3), availH / max(target.height, 1e-3))))
        centerX = target.midX
        centerY = target.midY + (middleY - (bar.maxY + bottomPx) / 2.0) / zoom
    }

    /** Converts a surface pixel coordinate `(px, py)` to board millimetres. */
    fun screenToWorld(
        px: Double,
        py: Double,
        viewportWidth: Double,
        viewportHeight: Double,
        flipped: Boolean,
    ): PointD {
        val ox = px - viewportWidth / 2.0
        val oy = py - viewportHeight / 2.0
        return PointD(
            x = centerX + ox / zoom * flipSign(flipped),
            y = centerY + oy / zoom,
        )
    }

    /** Pans the camera by a screen delta in surface pixels. */
    fun panByPixels(dx: Double, dy: Double, flipped: Boolean) {
        if (zoom <= 0.0) return
        centerX -= dx / zoom * flipSign(flipped)
        centerY -= dy / zoom
    }

    /** Zooms by [factor] while keeping the world point under `(pivotPx, pivotPy)` fixed on screen. */
    fun zoomAt(
        factor: Double,
        pivotPx: Double,
        pivotPy: Double,
        viewportWidth: Double,
        viewportHeight: Double,
        flipped: Boolean,
    ) {
        if (factor <= 0.0 || !factor.isFinite() || viewportWidth <= 0.0 || viewportHeight <= 0.0) return
        val before = screenToWorld(pivotPx, pivotPy, viewportWidth, viewportHeight, flipped)
        zoom = clampZoom(zoom * factor)
        val after = screenToWorld(pivotPx, pivotPy, viewportWidth, viewportHeight, flipped)
        centerX += before.x - after.x
        centerY += before.y - after.y
    }

    /** Touch picking tolerance in board millimetres (12 dp on screen). */
    fun touchToleranceMm(density: Double, dp: Double = 12.0): Double {
        if (zoom <= 0.0) return 0.0
        return dp * density / zoom
    }

    companion object {
        private const val FIT_MARGIN = 1.08
        private const val MAX_ZOOM = 100_000.0

        private fun flipSign(flipped: Boolean): Double = if (flipped) -1.0 else 1.0
    }
}
