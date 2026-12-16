// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.canvas

import io.github.hitaf001.netloom.core.PointD

/**
 * Packs overlay shapes into the 12-double-per-shape format expected by `NativeCore.rendererSetOverlay`,
 * with screen-space sizes in dp matching `App/BoardRenderer.swift` (iPad 2 px/pt -> dp).
 */
object OverlayBuilder {
    private const val SHAPE_SEGMENT = 0.0
    private const val SHAPE_DISC = 1.0
    private const val STRIDE = 12

    /** Builds the measuring line and endpoint reticles, or `null` when nothing is measured. */
    fun buildMeasureOverlay(a: PointD?, b: PointD?): DoubleArray? {
        if (a == null) return null

        val points = if (b != null) listOf(a, b) else listOf(a)
        val shapeCount = (if (b != null) 2 else 0) + points.size * 3
        val out = DoubleArray(shapeCount * STRIDE)
        var offset = 0

        fun put(
            type: Double,
            r: Double,
            g: Double,
            bl: Double,
            alpha: Double,
            ax: Double,
            ay: Double,
            bx: Double,
            by: Double,
            widthDp: Double,
            extraDp: Double = 0.0,
        ) {
            out[offset] = type
            out[offset + 1] = 1.0 // inDp = true
            out[offset + 2] = r
            out[offset + 3] = g
            out[offset + 4] = bl
            out[offset + 5] = alpha
            out[offset + 6] = ax
            out[offset + 7] = ay
            out[offset + 8] = bx
            out[offset + 9] = by
            out[offset + 10] = widthDp
            out[offset + 11] = extraDp
            offset += STRIDE
        }

        // Dark outlines first (3 dp line, 4.5 dp discs)
        if (b != null) {
            put(SHAPE_SEGMENT, 0.0, 0.0, 0.0, 0.85, a.x, a.y, b.x, b.y, 3.0)
        }
        for (p in points) {
            put(SHAPE_DISC, 0.0, 0.0, 0.0, 0.85, p.x, p.y, 0.0, 0.0, 4.5)
        }

        // Bright yellow line and discs (1.5 dp line, 3 dp discs)
        if (b != null) {
            put(SHAPE_SEGMENT, 1.0, 0.84, 0.04, 1.0, a.x, a.y, b.x, b.y, 1.5)
        }
        for (p in points) {
            put(SHAPE_DISC, 1.0, 0.84, 0.04, 1.0, p.x, p.y, 0.0, 0.0, 3.0)
        }

        // Dark centre dots (1.25 dp)
        for (p in points) {
            put(SHAPE_DISC, 0.0, 0.0, 0.0, 0.85, p.x, p.y, 0.0, 0.0, 1.25)
        }

        return out
    }
}
