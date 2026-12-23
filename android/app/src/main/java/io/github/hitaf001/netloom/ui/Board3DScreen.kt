// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.union
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.canvas.Board3DCanvas
import io.github.hitaf001.netloom.canvas.View3D
import io.github.hitaf001.netloom.canvas.View3DRequest
import io.github.hitaf001.netloom.core.BoardScene
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.tr
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

/**
 * The board in 3D over the 2D canvas: the scene is made in the background, again after every edit.
 * [flipped] and [fitToken] are the 2D view's own, so the toolbar's buttons work here too.
 */
@Composable
fun Board3DScreen(
    board: LoadedBoard,
    buildScene: (LoadedBoard) -> BoardScene?,
    flipped: Boolean,
    fitToken: Int,
    onFlip: (Boolean) -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
    selected: IntArray = IntArray(0),
    onPick: (Int) -> Unit = {},
) {
    var scene by remember { mutableStateOf<BoardScene?>(null) }
    var failed by remember { mutableStateOf(false) }
    var noteHidden by remember { mutableStateOf(false) }
    var request by remember { mutableStateOf<View3DRequest?>(null) }
    var requestCount by remember { mutableIntStateOf(0) }

    fun show(view: View3D) {
        requestCount += 1
        request = View3DRequest(view, requestCount)
    }

    /** The 2D view is on the same side afterwards. */
    fun turnTo(back: Boolean) {
        show(if (back) View3D.BACK else View3D.FRONT)
        onFlip(back)
    }

    LaunchedEffect(board) {
        // not cancelled halfway: the new scene must reach `scene`, which closes it
        withContext(NonCancellable) {
            val made = withContext(Dispatchers.Default) { buildScene(board) }
            val old = scene
            scene = made
            failed = made == null
            old?.close()
        }
    }

    // the note covers a part of the board on a small screen, so it does not stay
    LaunchedEffect(scene != null) {
        if (scene != null) {
            delay(8_000)
            noteHidden = true
        }
    }

    DisposableEffect(Unit) {
        onDispose {
            scene?.close()
            scene = null
        }
    }

    // the first values are the state at the start, later ones are the user's taps
    var seenFlipped by remember { mutableStateOf(flipped) }
    var seenFit by remember { mutableIntStateOf(fitToken) }

    LaunchedEffect(flipped, fitToken) {
        if (flipped != seenFlipped) {
            show(if (flipped) View3D.BACK else View3D.FRONT)
        } else if (fitToken != seenFit) {
            show(View3D.FIT)
        }
        seenFlipped = flipped
        seenFit = fitToken
    }

    val label = tr("3D view")

    Box(modifier = modifier) {
        Board3DCanvas(
            scene = scene,
            request = request,
            fromBack = flipped,
            onProblem = { failed = true },
            selected = selected,
            onPick = onPick,
            modifier = Modifier
                .fillMaxSize()
                .semantics { contentDescription = label },
        )

        val shown = scene
        when {
            failed -> Message(tr("This board cannot be shown in 3D."), Modifier.align(Alignment.Center))
            shown == null -> Message(
                text = tr("Preparing the 3D view…"),
                modifier = Modifier.align(Alignment.Center),
                busy = true,
            )
        }

        Column(
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .windowInsetsPadding(
                    WindowInsets.navigationBars.union(WindowInsets.displayCutout)
                        .only(WindowInsetsSides.Bottom + WindowInsetsSides.Horizontal),
                )
                .padding(12.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            val notes = buildList {
                if (shown != null && !shown.outlineClosed) {
                    add(tr("The board edge is not closed, so the board is shown as a rectangle."))
                }
                if (shown != null && shown.missing.isNotEmpty()) {
                    add(tr("Parts without a 3D model, drawn from their footprint: %lld / %lld", shown.missing.size, shown.partCount))
                }
                if (shown != null && shown.needsFolder > 0) {
                    add(tr("%lld 3D models of this board are in its project folder. Open the folder, not only the file, to see them.", shown.needsFolder))
                }
            }
            if (notes.isNotEmpty() && !noteHidden) {
                Surface(
                    shape = RoundedCornerShape(16.dp),
                    color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.88f),
                    border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f)),
                ) {
                    Row(
                        modifier = Modifier.padding(start = 14.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = notes.joinToString("\n"),
                            style = MaterialTheme.typography.bodySmall,
                            modifier = Modifier
                                .weight(1f, fill = false)
                                .padding(vertical = 6.dp),
                        )
                        val closeLabel = tr("Close")
                        NamedIconButton(name = closeLabel, onClick = { noteHidden = true }) {
                            Icon(NetloomIcons.Close, contentDescription = closeLabel)
                        }
                    }
                }
            }

            Surface(
                shape = RoundedCornerShape(28.dp),
                color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = 0.88f),
                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant),
                shadowElevation = 6.dp,
            ) {
                Row(
                    modifier = Modifier.padding(horizontal = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    ViewButton(NetloomIcons.Cube, tr("View at an angle")) { show(View3D.ANGLED) }
                    ViewButton(NetloomIcons.FlipTop, tr("View from top")) { turnTo(back = false) }
                    ViewButton(NetloomIcons.FlipBottom, tr("View from bottom")) { turnTo(back = true) }
                    ViewButton(NetloomIcons.Fit, tr("Fit")) { show(View3D.FIT) }
                    ViewButton(NetloomIcons.Close, tr("Close the 3D view"), onClose)
                }
            }
        }
    }
}

@Composable
private fun ViewButton(icon: ImageVector, label: String, onClick: () -> Unit) {
    NamedIconButton(name = label, onClick = onClick) {
        Icon(icon, contentDescription = label)
    }
}

@Composable
private fun Message(text: String, modifier: Modifier = Modifier, busy: Boolean = false) {
    Surface(
        modifier = modifier.padding(24.dp),
        shape = RoundedCornerShape(16.dp),
        color = MaterialTheme.colorScheme.surface.copy(alpha = 0.94f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant),
    ) {
        Column(
            modifier = Modifier.padding(horizontal = 24.dp, vertical = 18.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            if (busy) CircularProgressIndicator()
            Text(text = text, style = MaterialTheme.typography.titleMedium, textAlign = TextAlign.Center)
        }
    }
}
