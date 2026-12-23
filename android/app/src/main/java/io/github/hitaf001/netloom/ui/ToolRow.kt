// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.gestures.animateScrollBy
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.waitForUpOrCancellation
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.CompositingStrategy
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.launch

private val FADE = 30.dp
private val ARROW = 20.dp

/**
 * Tools that scroll sideways. Where there are more of them they fade out towards a small arrow, which
 * moves on to the next ones when it is tapped.
 */
@Composable
fun Modifier.scrollingTools(state: ScrollState = rememberScrollState()): Modifier {
    val scope = rememberCoroutineScope()
    val color = MaterialTheme.colorScheme.onSurfaceVariant

    return this
        .graphicsLayer { compositingStrategy = CompositingStrategy.Offscreen }
        .drawWithContent {
            drawContent()

            if (state.canScrollBackward) moreTools(atEnd = false, color)
            if (state.canScrollForward) moreTools(atEnd = true, color)
        }
        .pointerInput(state) {
            awaitEachGesture {
                val down = awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)
                val forward = down.position.x > size.width - ARROW.toPx() && state.canScrollForward
                val back = down.position.x < ARROW.toPx() && state.canScrollBackward

                if (forward || back) {
                    down.consume()

                    if (waitForUpOrCancellation(PointerEventPass.Initial) != null) {
                        val step = size.width * if (forward) 0.8f else -0.8f
                        scope.launch { state.animateScrollBy(step) }
                    }
                }
            }
        }
        .horizontalScroll(state)
}

private fun DrawScope.moreTools(atEnd: Boolean, color: Color) {
    val fade = FADE.toPx()
    val left = if (atEnd) size.width - fade else 0f
    val colors = if (atEnd) listOf(Color.Black, Color.Transparent) else listOf(Color.Transparent, Color.Black)

    drawRect(
        brush = Brush.horizontalGradient(colors, startX = left, endX = left + fade),
        topLeft = Offset(left, 0f),
        size = Size(fade, size.height),
        blendMode = BlendMode.DstIn,
    )

    val half = 6.dp.toPx()
    val point = if (atEnd) size.width - 5.dp.toPx() else 5.dp.toPx()
    val open = if (atEnd) point - 4.dp.toPx() else point + 4.dp.toPx()
    val middle = size.height / 2

    for (end in listOf(middle - half, middle + half)) {
        drawLine(color, Offset(open, end), Offset(point, middle), strokeWidth = 2.dp.toPx(), cap = StrokeCap.Round)
    }
}
