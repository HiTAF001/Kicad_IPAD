// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.canvas

import io.github.hitaf001.netloom.core.DRCMarker
import io.github.hitaf001.netloom.core.PointD
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

class OverlayBuilderTest {

    @Test
    fun returnsNullWhenAllOverlaysAreEmpty() {
        val result = OverlayBuilder.buildOverlay(
            measureA = null,
            measureB = null,
            route = null,
            strokePoints = emptyList(),
            settle = 0.0,
            drcMarkers = emptyList(),
            drcFocus = null,
        )
        assertNull(result)
    }

    @Test
    fun buildsDrcMarkerDiamondsAndFocusRingInOrder() {
        val markers = listOf(
            DRCMarker(position = PointD(10.0, 20.0), isError = true),
            DRCMarker(position = PointD(30.0, 40.0), isError = false),
        )
        val focus = PointD(10.0, 20.0)

        val result = OverlayBuilder.buildOverlay(
            measureA = null,
            measureB = null,
            route = null,
            strokePoints = emptyList(),
            settle = 0.0,
            drcMarkers = markers,
            drcFocus = focus,
        )

        assertNotNull(result)
        // 2 outlines + 1 error + 1 warning + 1 focus ring = 5 shapes * 12 doubles
        assertEquals(5 * 12, result!!.size)

        // Shape 0: dark outline for marker 0 (DIAMOND = 3.0, inDp = 1.0, radius = 8.0)
        assertEquals(3.0, result[0], 1e-9)
        assertEquals(1.0, result[1], 1e-9)
        assertEquals(0.8, result[5], 1e-9)
        assertEquals(10.0, result[6], 1e-9)
        assertEquals(20.0, result[7], 1e-9)
        assertEquals(8.0, result[10], 1e-9)

        // Shape 1: dark outline for marker 1
        assertEquals(3.0, result[12], 1e-9)
        assertEquals(30.0, result[18], 1e-9)
        assertEquals(40.0, result[19], 1e-9)

        // Shape 2: red error diamond (radius = 6.0)
        assertEquals(3.0, result[24], 1e-9)
        assertEquals(1.0, result[26], 1e-9)
        assertEquals(0.25, result[27], 1e-9)
        assertEquals(0.25, result[28], 1e-9)
        assertEquals(6.0, result[34], 1e-9)

        // Shape 3: amber warning diamond (radius = 6.0)
        assertEquals(3.0, result[36], 1e-9)
        assertEquals(1.0, result[38], 1e-9)
        assertEquals(0.78, result[39], 1e-9)
        assertEquals(0.1, result[40], 1e-9)
        assertEquals(6.0, result[46], 1e-9)

        // Shape 4: white focus ring (RING = 2.0, radius = 16.0, stroke = 3.0)
        assertEquals(2.0, result[48], 1e-9)
        assertEquals(1.0, result[49], 1e-9)
        assertEquals(0.95, result[53], 1e-9)
        assertEquals(10.0, result[54], 1e-9)
        assertEquals(20.0, result[55], 1e-9)
        assertEquals(16.0, result[58], 1e-9)
        assertEquals(3.0, result[59], 1e-9)
    }

    @Test
    fun buildsFocusRingWithoutMarkers() {
        val result = OverlayBuilder.buildOverlay(
            measureA = null,
            measureB = null,
            route = null,
            strokePoints = emptyList(),
            settle = 0.0,
            drcMarkers = emptyList(),
            drcFocus = PointD(5.5, -2.5),
        )
        assertNotNull(result)
        assertEquals(12, result!!.size)
        assertEquals(2.0, result[0], 1e-9)
        assertEquals(5.5, result[6], 1e-9)
        assertEquals(-2.5, result[7], 1e-9)
    }
}
