// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.canvas

import io.github.hitaf001.netloom.core.DRCMarker
import io.github.hitaf001.netloom.core.PointD
import io.github.hitaf001.netloom.core.RouteOverlayData
import io.github.hitaf001.netloom.core.SelectRect
import io.github.hitaf001.netloom.core.TuneOverlay

/**
 * Packs overlay shapes into the 12-double-per-shape format expected by `NativeCore.rendererSetOverlay`,
 * with screen-space sizes in dp matching `App/BoardRenderer.swift` (iPad 2 px/pt -> dp).
 */
object OverlayBuilder {
    private const val SHAPE_SEGMENT = 0.0
    private const val SHAPE_DISC = 1.0
    private const val SHAPE_RING = 2.0
    private const val SHAPE_DIAMOND = 3.0
    private const val STRIDE = 12

    /** The rectangle's sides (x0, y0, x1, y1), cut into dashes when it selects what it touches. */
    private fun selectRectEdges(rect: SelectRect): List<DoubleArray> {
        val x0 = minOf(rect.start.x, rect.end.x)
        val x1 = maxOf(rect.start.x, rect.end.x)
        val y0 = minOf(rect.start.y, rect.end.y)
        val y1 = maxOf(rect.start.y, rect.end.y)
        if (x1 - x0 <= 1e-9 && y1 - y0 <= 1e-9) return emptyList()
        val corners = listOf(
            doubleArrayOf(x0, y0, x1, y0),
            doubleArrayOf(x1, y0, x1, y1),
            doubleArrayOf(x1, y1, x0, y1),
            doubleArrayOf(x0, y1, x0, y0),
        )
        if (rect.inside) return corners

        val dash = maxOf(x1 - x0, y1 - y0) / 40.0
        val out = ArrayList<DoubleArray>()
        for (c in corners) {
            val len = kotlin.math.hypot(c[2] - c[0], c[3] - c[1])
            if (len <= 1e-9) continue
            val n = maxOf(1, (len / (2.0 * dash)).toInt())
            val step = len / n
            for (i in 0 until n) {
                val t0 = i * step / len
                val t1 = (i * step + step * 0.55) / len
                out.add(
                    doubleArrayOf(
                        c[0] + (c[2] - c[0]) * t0, c[1] + (c[3] - c[1]) * t0,
                        c[0] + (c[2] - c[0]) * t1, c[1] + (c[3] - c[1]) * t1,
                    ),
                )
            }
        }
        return out
    }

    /** Builds only the measuring line and endpoint reticles, or `null` when nothing is measured. */
    fun buildMeasureOverlay(a: PointD?, b: PointD?): DoubleArray? =
        buildOverlay(measureA = a, measureB = b, route = null, strokePoints = emptyList(), settle = 0.0)

    /**
     * Builds the combined overlay: route preview (shoved tracks in orange, clean tracks, vias,
     * anchor rings, conflict rings), fading hand-drawn stroke, DRC markers and focus ring,
     * zone drawing polygon preview, and measuring overlay.
     */
    fun buildOverlay(
        measureA: PointD?,
        measureB: PointD?,
        route: RouteOverlayData?,
        strokePoints: List<PointD>,
        settle: Double,
        drcMarkers: List<DRCMarker> = emptyList(),
        drcFocus: PointD? = null,
        zonePolygon: List<PointD> = emptyList(),
        zoneColorArgb: Int = 0xFFC73333.toInt(),
        lightBackground: Boolean = false,
        selectRect: SelectRect? = null,
        tune: TuneOverlay? = null,
    ): DoubleArray? {
        val strokeAlpha = 0.6 * (1.0 - settle.coerceIn(0.0, 1.0))
        val hasStroke = strokePoints.size >= 2 && strokeAlpha > 1e-3
        if (measureA == null && route == null && !hasStroke && drcMarkers.isEmpty() && drcFocus == null &&
            zonePolygon.isEmpty() && selectRect == null && tune == null
        ) {
            return null
        }
        val rectEdges = selectRect?.let { selectRectEdges(it) }.orEmpty()

        var shapeCount = 0
        if (route != null) {
            shapeCount += route.shoved.size
            shapeCount += route.tracks.size
            shapeCount += route.vias.size * 2
            if (route.anchors.size >= 2) {
                if (route.startAnchored) shapeCount += 1
                if (route.endAnchored) shapeCount += 1
            }
            shapeCount += route.conflicts.size
        }
        if (hasStroke) {
            shapeCount += (strokePoints.size - 1) + strokePoints.size
        }
        if (drcMarkers.isNotEmpty()) {
            shapeCount += drcMarkers.size * 2
        }
        if (drcFocus != null) {
            shapeCount += 1
        }
        if (zonePolygon.isNotEmpty()) {
            val n = zonePolygon.size
            val edges = if (n >= 2) n - 1 else 0
            val closing = if (n >= 3) 1 else 0
            shapeCount += edges * 2 + closing * 2 + n * 2 + 1
        }
        if (measureA != null) {
            val pointCount = if (measureB != null) 2 else 1
            shapeCount += (if (measureB != null) 2 else 0) + pointCount * 3
        }
        shapeCount += rectEdges.size * 2
        if (tune != null) {
            shapeCount += (tune.line.size - 1).coerceAtLeast(0) + (tune.path.size - 1).coerceAtLeast(0)
        }
        if (shapeCount == 0) return null

        val out = DoubleArray(shapeCount * STRIDE)
        var offset = 0

        fun put(
            type: Double,
            inDp: Boolean,
            r: Double,
            g: Double,
            bl: Double,
            alpha: Double,
            ax: Double,
            ay: Double,
            bx: Double,
            by: Double,
            width: Double,
            extra: Double = 0.0,
        ) {
            out[offset] = type
            out[offset + 1] = if (inDp) 1.0 else 0.0
            out[offset + 2] = r
            out[offset + 3] = g
            out[offset + 4] = bl
            out[offset + 5] = alpha
            out[offset + 6] = ax
            out[offset + 7] = ay
            out[offset + 8] = bx
            out[offset + 9] = by
            out[offset + 10] = width
            out[offset + 11] = extra
            offset += STRIDE
        }

        // ---- Length tuning: the line that goes, darkened, and the planned one over it
        if (tune != null) {
            for (i in 0 until tune.line.size - 1) {
                val a = tune.line[i]
                val b = tune.line[i + 1]
                put(SHAPE_SEGMENT, false, 0.0, 0.0, 0.0, 0.72, a.x, a.y, b.x, b.y, tune.width * 1.25, 3.0)
            }
            for (i in 0 until tune.path.size - 1) {
                val a = tune.path[i]
                val b = tune.path[i + 1]
                put(SHAPE_SEGMENT, false, 0.36, 0.95, 0.55, 1.0, a.x, a.y, b.x, b.y, tune.width, 1.5)
            }
        }

        // ---- Route preview (pushed tracks -> clean tracks -> vias -> anchors -> conflicts)
        if (route != null) {
            // Other nets' tracks pushed aside, in orange
            for (s in route.shoved) {
                put(
                    type = SHAPE_SEGMENT,
                    inDp = false,
                    r = 1.0,
                    g = 0.72,
                    bl = 0.22,
                    alpha = 0.8,
                    ax = s.x1.toDouble(),
                    ay = s.y1.toDouble(),
                    bx = s.x2.toDouble(),
                    by = s.y2.toDouble(),
                    width = s.width.toDouble(),
                    extra = 1.5,
                )
            }

            // Clean tracks of the route
            val trR: Double
            val trG: Double
            val trB: Double
            val trA: Double
            if (route.blocked) {
                trR = 1.0
                trG = 0.27
                trB = 0.23
                trA = 0.9
            } else {
                val baseR = ((route.colorArgb ushr 16) and 0xFF) / 255.0
                val baseG = ((route.colorArgb ushr 8) and 0xFF) / 255.0
                val baseB = (route.colorArgb and 0xFF) / 255.0
                val mix = if (lightBackground) 0.0 else 0.35
                trR = baseR + (1.0 - baseR) * mix
                trG = baseG + (1.0 - baseG) * mix
                trB = baseB + (1.0 - baseB) * mix
                trA = if (lightBackground) 0.95 else 0.92
            }

            val minDp = if (lightBackground) 2.2 else 1.5
            for (t in route.tracks) {
                put(
                    type = SHAPE_SEGMENT,
                    inDp = false,
                    r = trR,
                    g = trG,
                    bl = trB,
                    alpha = trA,
                    ax = t.x1.toDouble(),
                    ay = t.y1.toDouble(),
                    bx = t.x2.toDouble(),
                    by = t.y2.toDouble(),
                    width = route.width,
                    extra = minDp,
                )
            }

            // Vias: annular rings first, then drill holes (grouped by colour)
            for (v in route.vias) {
                put(
                    type = SHAPE_DISC,
                    inDp = false,
                    r = 0.85,
                    g = 0.85,
                    bl = 0.82,
                    alpha = 0.95,
                    ax = v.x.toDouble(),
                    ay = v.y.toDouble(),
                    bx = 0.0,
                    by = 0.0,
                    width = v.diameter.toDouble() / 2.0,
                )
            }
            for (v in route.vias) {
                put(
                    type = SHAPE_DISC,
                    inDp = false,
                    r = 0.1,
                    g = 0.1,
                    bl = 0.1,
                    alpha = 0.95,
                    ax = v.x.toDouble(),
                    ay = v.y.toDouble(),
                    bx = 0.0,
                    by = 0.0,
                    width = v.diameter.toDouble() / 4.0,
                )
            }

            // Anchor lock rings (green)
            if (route.anchors.size >= 2) {
                val ar = if (lightBackground) 0.0 else 0.3
                val ag = if (lightBackground) 0.62 else 0.95
                val ab = if (lightBackground) 0.22 else 0.45
                if (route.startAnchored) {
                    val a0 = route.anchors[0]
                    put(SHAPE_RING, true, ar, ag, ab, 1.0, a0.x, a0.y, 0.0, 0.0, 7.0, 2.2)
                }
                if (route.endAnchored) {
                    val a1 = route.anchors[1]
                    put(SHAPE_RING, true, ar, ag, ab, 1.0, a1.x, a1.y, 0.0, 0.0, 7.0, 2.2)
                }
            }

            // Conflict rings: shorts (red), then too-close warnings (amber)
            for (c in route.conflicts) {
                if (c.isShort) {
                    put(SHAPE_RING, true, 1.0, 0.2, 0.2, 1.0, c.x.toDouble(), c.y.toDouble(), 0.0, 0.0, 9.0, 2.5)
                }
            }
            for (c in route.conflicts) {
                if (!c.isShort) {
                    put(SHAPE_RING, true, 1.0, 0.72, 0.1, 1.0, c.x.toDouble(), c.y.toDouble(), 0.0, 0.0, 9.0, 2.5)
                }
            }
        }

        // ---- Hand-drawn stroke (fading white on PCB, dark grey on light schematics)
        if (hasStroke) {
            val sr = if (lightBackground) 0.2 else 1.0
            val sg = if (lightBackground) 0.2 else 1.0
            val sb = if (lightBackground) 0.2 else 1.0
            for (i in 0 until strokePoints.size - 1) {
                val p0 = strokePoints[i]
                val p1 = strokePoints[i + 1]
                put(SHAPE_SEGMENT, true, sr, sg, sb, strokeAlpha, p0.x, p0.y, p1.x, p1.y, 2.5)
            }
            for (p in strokePoints) {
                put(SHAPE_DISC, true, sr, sg, sb, strokeAlpha, p.x, p.y, 0.0, 0.0, 1.25)
            }
        }

        // ---- DRC markers and focus ring (matching drawDRCMarkers in App/BoardRenderer.swift)
        if (drcMarkers.isNotEmpty()) {
            // Dark outlines first (8 dp diamonds)
            for (m in drcMarkers) {
                put(SHAPE_DIAMOND, true, 0.0, 0.0, 0.0, 0.8, m.position.x, m.position.y, 0.0, 0.0, 8.0)
            }
            // Error diamonds (red, 6 dp)
            for (m in drcMarkers) {
                if (m.isError) {
                    put(SHAPE_DIAMOND, true, 1.0, 0.25, 0.25, 1.0, m.position.x, m.position.y, 0.0, 0.0, 6.0)
                }
            }
            // Warning diamonds (amber, 6 dp)
            for (m in drcMarkers) {
                if (!m.isError) {
                    put(SHAPE_DIAMOND, true, 1.0, 0.78, 0.1, 1.0, m.position.x, m.position.y, 0.0, 0.0, 6.0)
                }
            }
        }
        if (drcFocus != null) {
            if (lightBackground) {
                put(SHAPE_RING, true, 0.1, 0.1, 0.1, 0.9, drcFocus.x, drcFocus.y, 0.0, 0.0, 16.0, 3.0)
            } else {
                put(SHAPE_RING, true, 1.0, 1.0, 1.0, 0.95, drcFocus.x, drcFocus.y, 0.0, 0.0, 16.0, 3.0)
            }
        }

        // ---- Selection rectangle: solid when it takes what lies inside, dashed when what it touches
        if (rectEdges.isNotEmpty()) {
            val inside = selectRect?.inside == true
            val r = 0.35
            val g = if (inside) 0.62 else 0.85
            val b = if (inside) 1.0 else 0.45
            for (e in rectEdges) {
                put(SHAPE_SEGMENT, true, 0.0, 0.0, 0.0, 0.7, e[0], e[1], e[2], e[3], 3.0)
            }
            for (e in rectEdges) {
                put(SHAPE_SEGMENT, true, r, g, b, 1.0, e[0], e[1], e[2], e[3], 1.5)
            }
        }

        // ---- Zone polygon preview (open polyline + closing edge back to first corner)
        if (zonePolygon.isNotEmpty()) {
            val baseR = ((zoneColorArgb ushr 16) and 0xFF) / 255.0
            val baseG = ((zoneColorArgb ushr 8) and 0xFF) / 255.0
            val baseB = (zoneColorArgb and 0xFF) / 255.0
            val mix = 0.45
            val zr = baseR + (1.0 - baseR) * mix
            val zg = baseG + (1.0 - baseG) * mix
            val zb = baseB + (1.0 - baseB) * mix

            // Dark outlines under edges and corners
            for (i in 0 until zonePolygon.size - 1) {
                val p0 = zonePolygon[i]
                val p1 = zonePolygon[i + 1]
                put(SHAPE_SEGMENT, true, 0.0, 0.0, 0.0, 0.85, p0.x, p0.y, p1.x, p1.y, 3.5)
            }
            if (zonePolygon.size >= 3) {
                val first = zonePolygon.first()
                val last = zonePolygon.last()
                put(SHAPE_SEGMENT, true, 0.0, 0.0, 0.0, 0.55, last.x, last.y, first.x, first.y, 2.5)
            }
            for (p in zonePolygon) {
                put(SHAPE_DISC, true, 0.0, 0.0, 0.0, 0.85, p.x, p.y, 0.0, 0.0, 4.5)
            }

            // Bright copper-tinted edges and corners
            for (i in 0 until zonePolygon.size - 1) {
                val p0 = zonePolygon[i]
                val p1 = zonePolygon[i + 1]
                put(SHAPE_SEGMENT, true, zr, zg, zb, 0.95, p0.x, p0.y, p1.x, p1.y, 2.0)
            }
            if (zonePolygon.size >= 3) {
                val first = zonePolygon.first()
                val last = zonePolygon.last()
                put(SHAPE_SEGMENT, true, zr, zg, zb, 0.65, last.x, last.y, first.x, first.y, 1.5)
            }
            for (p in zonePolygon) {
                put(SHAPE_DISC, true, zr, zg, zb, 1.0, p.x, p.y, 0.0, 0.0, 3.0)
            }

            // Ring around the first corner so closing back to it is clear
            val first = zonePolygon.first()
            put(SHAPE_RING, true, zr, zg, zb, 0.95, first.x, first.y, 0.0, 0.0, 7.0, 2.0)
        }

        // ---- Measuring overlay
        if (measureA != null) {
            val points = if (measureB != null) listOf(measureA, measureB) else listOf(measureA)

            // Dark outlines first (3 dp line, 4.5 dp discs)
            if (measureB != null) {
                put(SHAPE_SEGMENT, true, 0.0, 0.0, 0.0, 0.85, measureA.x, measureA.y, measureB.x, measureB.y, 3.0)
            }
            for (p in points) {
                put(SHAPE_DISC, true, 0.0, 0.0, 0.0, 0.85, p.x, p.y, 0.0, 0.0, 4.5)
            }

            // Bright yellow line and discs (1.5 dp line, 3 dp discs)
            if (measureB != null) {
                put(SHAPE_SEGMENT, true, 1.0, 0.84, 0.04, 1.0, measureA.x, measureA.y, measureB.x, measureB.y, 1.5)
            }
            for (p in points) {
                put(SHAPE_DISC, true, 1.0, 0.84, 0.04, 1.0, p.x, p.y, 0.0, 0.0, 3.0)
            }

            // Dark centre dots (1.25 dp)
            for (p in points) {
                put(SHAPE_DISC, true, 0.0, 0.0, 0.0, 0.85, p.x, p.y, 0.0, 0.0, 1.25)
            }
        }

        return out
    }
}
