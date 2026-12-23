// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.MutatePriority
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.waitForUpOrCancellation
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.IconButton
import androidx.compose.material3.IconButtonColors
import androidx.compose.material3.IconButtonDefaults
import androidx.compose.material3.PlainTooltip
import androidx.compose.material3.Text
import androidx.compose.material3.TooltipBox
import androidx.compose.material3.TooltipDefaults
import androidx.compose.material3.TooltipState
import androidx.compose.material3.rememberTooltipState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.PointerEventTimeoutCancellationException
import androidx.compose.ui.input.pointer.PointerEventType
import androidx.compose.ui.input.pointer.PointerInputChange
import androidx.compose.ui.input.pointer.PointerType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.onLongClick
import androidx.compose.ui.semantics.semantics
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.launch

/** How long the end of a short tap may be under way in a busy app. */
private const val LATE_MILLIS = 150L

/**
 * Icon-only button that displays its localized [name] in a plain tooltip on long press or hover,
 * while a normal tap invokes [onClick].
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun NamedIconButton(
    name: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    colors: IconButtonColors = IconButtonDefaults.iconButtonColors(),
    content: @Composable () -> Unit,
) {
    val state = rememberTooltipState()

    TooltipBox(
        positionProvider = TooltipDefaults.rememberPlainTooltipPositionProvider(),
        tooltip = { PlainTooltip { Text(name) } },
        state = state,
        modifier = Modifier.showsName(state, rememberCoroutineScope()),
        enableUserInput = false,
    ) {
        IconButton(
            onClick = onClick,
            modifier = modifier,
            enabled = enabled,
            colors = colors,
            content = content,
        )
    }
}

/**
 * Shows the name while a finger rests on the button or a mouse is over it. How long the finger rested is taken
 * from its own times: TooltipBox goes by the clock, and in an app that is busy for a moment a short tap would
 * pass for a long one and be lost.
 */
@OptIn(ExperimentalMaterial3Api::class)
private fun Modifier.showsName(state: TooltipState, scope: CoroutineScope): Modifier {
    fun show() = scope.launch { state.show(MutatePriority.UserInput) }

    return this
        .pointerInput(state) {
            awaitEachGesture {
                val down = awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)

                if (down.type != PointerType.Touch && down.type != PointerType.Stylus) return@awaitEachGesture

                val rest = viewConfiguration.longPressTimeoutMillis

                try {
                    withTimeout(rest) { waitForUpOrCancellation(PointerEventPass.Initial) }
                    return@awaitEachGesture
                } catch (_: PointerEventTimeoutCancellationException) {
                    // it rests there, or the app was busy and its end comes only now
                }

                var shown = false

                val up: PointerInputChange? = try {
                    withTimeout(LATE_MILLIS) { waitForUpOrCancellation(PointerEventPass.Initial) }
                } catch (_: PointerEventTimeoutCancellationException) {
                    show()
                    shown = true
                    waitForUpOrCancellation(PointerEventPass.Initial)
                }

                // the end of a long press is no tap; a short one counts however late its end comes
                if (up != null && up.uptimeMillis - down.uptimeMillis >= rest) {
                    if (!shown) {
                        show()
                    }

                    up.consume()
                }
            }
        }
        .pointerInput(state) {
            awaitPointerEventScope {
                while (true) {
                    val event = awaitPointerEvent(PointerEventPass.Initial)

                    if (event.changes.firstOrNull()?.type != PointerType.Mouse) continue

                    when (event.type) {
                        PointerEventType.Enter -> show()
                        PointerEventType.Exit -> state.dismiss()
                    }
                }
            }
        }
        .semantics(mergeDescendants = true) {
            onLongClick {
                show()
                true
            }
        }
}
