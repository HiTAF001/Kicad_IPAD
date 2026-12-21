// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.canvas

import io.github.hitaf001.netloom.core.BoardBounds
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class CameraTest {

    @Test
    fun fitCentresBoardAndAppliesMargin() {
        val camera = Camera()
        val bounds = BoardBounds(minX = 10.0, minY = 20.0, maxX = 110.0, maxY = 70.0)

        camera.fit(bounds, viewportWidth = 1080.0, viewportHeight = 1080.0)

        assertEquals(60.0, camera.centerX, 1e-9)
        assertEquals(45.0, camera.centerY, 1e-9)
        // Width is 100 mm, height is 50 mm; width-limited: 1080 / (100 * 1.08) = 10 px/mm
        assertEquals(10.0, camera.zoom, 1e-9)
        assertEquals(10.0, camera.fitZoom, 1e-9)
    }

    @Test
    fun fitRespectsTopAndBottomInsets() {
        val camera = Camera()
        val bounds = BoardBounds(minX = 0.0, minY = 0.0, maxX = 100.0, maxY = 100.0)

        // Viewport 1080x1380 with 200 px top inset and 100 px bottom inset -> 1080 px visible height
        camera.fit(
            bounds = bounds,
            viewportWidth = 1080.0,
            viewportHeight = 1380.0,
            topInsetPx = 200.0,
            bottomInsetPx = 100.0,
        )

        assertEquals(10.0, camera.zoom, 1e-9)
        // Visible vertical centre is at py = 200 + 1080 / 2 = 740 px
        val visibleCentre = camera.screenToWorld(540.0, 740.0, 1080.0, 1380.0, flipped = false)
        assertEquals(50.0, visibleCentre.x, 1e-9)
        assertEquals(50.0, visibleCentre.y, 1e-9)
    }

    @Test
    fun fitHeightLimitedAndTinyBoundsClamped() {
        val camera = Camera()
        val tiny = BoardBounds(minX = 5.0, minY = 5.0, maxX = 5.2, maxY = 5.2)

        camera.fit(tiny, viewportWidth = 1080.0, viewportHeight = 540.0)

        assertEquals(5.1, camera.centerX, 1e-9)
        assertEquals(5.1, camera.centerY, 1e-9)
        // Width and height clamp to 1.0 mm; height-limited: 540 / (1.0 * 1.08) = 500 px/mm
        assertEquals(500.0, camera.zoom, 1e-9)
    }

    @Test
    fun screenToWorldRespectsFlip() {
        val camera = Camera()
        camera.fit(BoardBounds(0.0, 0.0, 100.0, 100.0), viewportWidth = 1080.0, viewportHeight = 1080.0)

        val centre = camera.screenToWorld(540.0, 540.0, 1080.0, 1080.0, flipped = false)
        assertEquals(50.0, centre.x, 1e-9)
        assertEquals(50.0, centre.y, 1e-9)

        // +100 px right, +50 px down at 10 px/mm => +10 mm X, +5 mm Y
        val normal = camera.screenToWorld(640.0, 590.0, 1080.0, 1080.0, flipped = false)
        assertEquals(60.0, normal.x, 1e-9)
        assertEquals(55.0, normal.y, 1e-9)

        // Flipped mirrors X only
        val flipped = camera.screenToWorld(640.0, 590.0, 1080.0, 1080.0, flipped = true)
        assertEquals(40.0, flipped.x, 1e-9)
        assertEquals(55.0, flipped.y, 1e-9)
    }

    @Test
    fun panByPixelsMovesCameraOppositeToDrag() {
        val camera = Camera()
        camera.fit(BoardBounds(0.0, 0.0, 100.0, 100.0), viewportWidth = 1080.0, viewportHeight = 1080.0)

        camera.panByPixels(dx = 100.0, dy = -50.0, flipped = false)
        assertEquals(40.0, camera.centerX, 1e-9)
        assertEquals(55.0, camera.centerY, 1e-9)

        camera.panByPixels(dx = 100.0, dy = 50.0, flipped = true)
        assertEquals(50.0, camera.centerX, 1e-9)
        assertEquals(50.0, camera.centerY, 1e-9)
    }

    @Test
    fun zoomAtKeepsPivotWorldPointFixed() {
        val camera = Camera()
        camera.fit(BoardBounds(0.0, 0.0, 100.0, 100.0), viewportWidth = 1080.0, viewportHeight = 1080.0)

        for (flipped in listOf(false, true)) {
            val pivotX = 320.0
            val pivotY = 710.0
            val before = camera.screenToWorld(pivotX, pivotY, 1080.0, 1080.0, flipped)
            camera.zoomAt(2.5, pivotX, pivotY, 1080.0, 1080.0, flipped)
            val after = camera.screenToWorld(pivotX, pivotY, 1080.0, 1080.0, flipped)

            assertEquals(before.x, after.x, 1e-9)
            assertEquals(before.y, after.y, 1e-9)
        }
    }

    @Test
    fun clampZoomEnforcesMinAndMaxBounds() {
        val camera = Camera()
        camera.fit(BoardBounds(0.0, 0.0, 100.0, 100.0), viewportWidth = 1080.0, viewportHeight = 1080.0)

        assertEquals(camera.fitZoom / 50.0, camera.clampZoom(1e-6), 1e-9)
        assertEquals(100_000.0, camera.clampZoom(999_999.0), 1e-9)
    }

    @Test
    fun focusReservesCardSpaceRightOnWideAndBottomOnNarrow() {
        val boardBounds = BoardBounds(0.0, 0.0, 100.0, 80.0)
        val target = BoardBounds(40.0, 30.0, 50.0, 40.0)

        // Wide window: 2560x1600 @ density 2.0 => 1280 dp wide (> 700 dp), reserveX = min(820, 1075.2) = 820 px
        val wide = Camera()
        wide.fit(boardBounds, 2560.0, 1600.0)
        wide.focus(
            target = target,
            boardBounds = boardBounds,
            viewportWidth = 2560.0,
            viewportHeight = 1600.0,
            density = 2.0,
            reserveRight = true,
            flipped = false,
        )
        // Target midX (45.0) should land at the middle of the free area (2560 - 820) / 2 = 870 px
        val worldAtFreeCentre = wide.screenToWorld(870.0, 800.0, 2560.0, 1600.0, flipped = false)
        assertEquals(45.0, worldAtFreeCentre.x, 1e-9)
        assertEquals(35.0, worldAtFreeCentre.y, 1e-9)

        // Narrow window: 1080x2400 @ density 2.625 => ~411 dp wide (<= 700 dp), reserveY = min(945, 1152) = 945 px
        val narrow = Camera()
        narrow.fit(boardBounds, 1080.0, 2400.0)
        narrow.focus(
            target = target,
            boardBounds = boardBounds,
            viewportWidth = 1080.0,
            viewportHeight = 2400.0,
            density = 2.625,
            reserveRight = true,
            flipped = false,
        )
        // Target midY (35.0) should land at the middle of the free height (2400 - 945) / 2 = 727.5 px
        val narrowWorld = narrow.screenToWorld(540.0, 727.5, 1080.0, 2400.0, flipped = false)
        assertEquals(45.0, narrowWorld.x, 1e-9)
        assertEquals(35.0, narrowWorld.y, 1e-9)
    }

    @Test
    fun focusUsesTighterFactorForLargeTargets() {
        val boardBounds = BoardBounds(0.0, 0.0, 100.0, 100.0)
        val smallTarget = BoardBounds(45.0, 45.0, 55.0, 55.0) // 10% of board -> factor 2.2
        val bigTarget = BoardBounds(10.0, 10.0, 70.0, 70.0)   // 60% of board -> factor 1.1

        val camSmall = Camera()
        camSmall.fit(boardBounds, 1000.0, 1000.0)
        camSmall.focus(smallTarget, boardBounds, 1000.0, 1000.0, density = 2.0, reserveRight = false, flipped = false)

        val camBig = Camera()
        camBig.fit(boardBounds, 1000.0, 1000.0)
        camBig.focus(bigTarget, boardBounds, 1000.0, 1000.0, density = 2.0, reserveRight = false, flipped = false)

        assertEquals(1000.0 / (10.0 * 2.2), camSmall.zoom, 1e-9)
        assertEquals(1000.0 / (60.0 * 1.1), camBig.zoom, 1e-9)
        assertTrue(camSmall.zoom > camBig.zoom)
    }

    @Test
    fun touchToleranceAndSnapshotMatchCameraState() {
        val camera = Camera()
        camera.fit(BoardBounds(0.0, 0.0, 100.0, 100.0), viewportWidth = 1080.0, viewportHeight = 1080.0)

        assertEquals(3.6, camera.touchToleranceMm(density = 3.0), 1e-9)
        val snap = camera.snapshot()
        assertEquals(camera.centerX, snap.centerX, 1e-9)
        assertEquals(camera.centerY, snap.centerY, 1e-9)
        assertEquals(camera.zoom, snap.zoom, 1e-9)
    }
}
