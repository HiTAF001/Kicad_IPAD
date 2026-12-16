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
import io.github.hitaf001.netloom.core.FocusRequest
import io.github.hitaf001.netloom.core.HighlightSpec
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.PointD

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
    onTap: (PointD, Double) -> Unit,
    modifier: Modifier = Modifier,
) {
    val latestOnTap by rememberUpdatedState(onTap)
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
            }
        },
        update = { view ->
            view.onTap = { point, tolerance -> latestOnTap(point, tolerance) }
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
