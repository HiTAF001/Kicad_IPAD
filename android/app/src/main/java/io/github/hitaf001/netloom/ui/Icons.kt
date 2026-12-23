// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PathFillType
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.PathBuilder
import androidx.compose.ui.graphics.vector.path
import androidx.compose.ui.unit.dp

/**
 * Self-contained 24x24 stroke-path vector icons for Netloom (no external icon library).
 */
object NetloomIcons {

    private fun strokeIcon(
        name: String,
        strokeWidth: Float = 1.8f,
        block: PathBuilder.() -> Unit,
    ): ImageVector = ImageVector.Builder(
        name = name,
        defaultWidth = 24.dp,
        defaultHeight = 24.dp,
        viewportWidth = 24f,
        viewportHeight = 24f,
    ).apply {
        path(
            fill = null,
            stroke = SolidColor(Color.Black),
            strokeLineWidth = strokeWidth,
            strokeLineCap = StrokeCap.Round,
            strokeLineJoin = StrokeJoin.Round,
            pathFillType = PathFillType.NonZero,
            pathBuilder = block,
        )
    }.build()

    private fun PathBuilder.circle(cx: Float, cy: Float, r: Float) {
        moveTo(cx + r, cy)
        arcTo(r, r, 0f, isMoreThanHalf = true, isPositiveArc = false, cx - r, cy)
        arcTo(r, r, 0f, isMoreThanHalf = true, isPositiveArc = false, cx + r, cy)
        close()
    }

    private fun PathBuilder.rect(left: Float, top: Float, right: Float, bottom: Float) {
        moveTo(left, top)
        lineTo(right, top)
        lineTo(right, bottom)
        lineTo(left, bottom)
        close()
    }

    val Folder: ImageVector by lazy {
        strokeIcon("Folder") {
            moveTo(3f, 7f)
            lineTo(3f, 18f)
            quadTo(3f, 19.5f, 4.5f, 19.5f)
            lineTo(19.5f, 19.5f)
            quadTo(21f, 19.5f, 21f, 18f)
            lineTo(21f, 9f)
            quadTo(21f, 7.5f, 19.5f, 7.5f)
            lineTo(12f, 7.5f)
            lineTo(10f, 5.5f)
            lineTo(4.5f, 5.5f)
            quadTo(3f, 5.5f, 3f, 7f)
            close()
        }
    }

    val FolderOpen: ImageVector by lazy {
        strokeIcon("FolderOpen") {
            moveTo(3f, 18.5f)
            lineTo(3f, 6.5f)
            quadTo(3f, 5.5f, 4f, 5.5f)
            lineTo(9.5f, 5.5f)
            lineTo(11.5f, 7.5f)
            lineTo(19f, 7.5f)
            quadTo(20f, 7.5f, 20f, 8.5f)
            lineTo(20f, 10.5f)
            moveTo(3f, 18.5f)
            lineTo(5.5f, 11f)
            lineTo(21.5f, 11f)
            lineTo(19f, 18.5f)
            close()
        }
    }

    val Samples: ImageVector by lazy {
        strokeIcon("Samples") {
            rect(3.5f, 3.5f, 10f, 10f)
            rect(14f, 3.5f, 20.5f, 10f)
            rect(3.5f, 14f, 10f, 20.5f)
            rect(14f, 14f, 20.5f, 20.5f)
        }
    }

    val Cpu: ImageVector by lazy {
        strokeIcon("Cpu") {
            rect(6.5f, 6.5f, 17.5f, 17.5f)
            rect(9.5f, 9.5f, 14.5f, 14.5f)
            // Top pins
            moveTo(9.5f, 3f); lineTo(9.5f, 6.5f)
            moveTo(14.5f, 3f); lineTo(14.5f, 6.5f)
            // Bottom pins
            moveTo(9.5f, 17.5f); lineTo(9.5f, 21f)
            moveTo(14.5f, 17.5f); lineTo(14.5f, 21f)
            // Left pins
            moveTo(3f, 9.5f); lineTo(6.5f, 9.5f)
            moveTo(3f, 14.5f); lineTo(6.5f, 14.5f)
            // Right pins
            moveTo(17.5f, 9.5f); lineTo(21f, 9.5f)
            moveTo(17.5f, 14.5f); lineTo(21f, 14.5f)
        }
    }

    val Schematic: ImageVector by lazy {
        strokeIcon("Schematic") {
            rect(3f, 4f, 9f, 9f)
            rect(15f, 15f, 21f, 20f)
            rect(15f, 4f, 21f, 9f)
            moveTo(9f, 6.5f); lineTo(15f, 6.5f)
            moveTo(12f, 6.5f); lineTo(12f, 17.5f); lineTo(15f, 17.5f)
        }
    }

    val Sheets: ImageVector by lazy {
        strokeIcon("Sheets") {
            rect(4f, 4f, 16f, 15f)
            moveTo(8f, 19f); lineTo(20f, 19f); lineTo(20f, 8f)
        }
    }

    val ParentSheet: ImageVector by lazy {
        strokeIcon("ParentSheet") {
            moveTo(18f, 19f)
            lineTo(18f, 13f)
            quadTo(18f, 10f, 15f, 10f)
            lineTo(6f, 10f)
            moveTo(10f, 6f)
            lineTo(6f, 10f)
            lineTo(10f, 14f)
        }
    }

    val OpenSheet: ImageVector by lazy {
        strokeIcon("OpenSheet") {
            rect(3.5f, 3.5f, 20.5f, 20.5f)
            moveTo(8.5f, 8.5f); lineTo(15.5f, 15.5f)
            moveTo(15.5f, 10f); lineTo(15.5f, 15.5f); lineTo(10f, 15.5f)
        }
    }

    val Search: ImageVector by lazy {
        strokeIcon("Search") {
            circle(10.5f, 10.5f, 6.5f)
            moveTo(15.5f, 15.5f)
            lineTo(20.5f, 20.5f)
        }
    }

    val Ruler: ImageVector by lazy {
        strokeIcon("Ruler") {
            moveTo(3.5f, 16.5f)
            lineTo(16.5f, 3.5f)
            lineTo(20.5f, 7.5f)
            lineTo(7.5f, 20.5f)
            close()
            moveTo(7.5f, 12.5f); lineTo(9.5f, 14.5f)
            moveTo(10.5f, 9.5f); lineTo(12f, 11f)
            moveTo(13.5f, 6.5f); lineTo(15.5f, 8.5f)
        }
    }

    val FlipTop: ImageVector by lazy {
        strokeIcon("FlipTop") {
            rect(4f, 4f, 20f, 20f)
            moveTo(12f, 16f); lineTo(12f, 8f)
            moveTo(8.5f, 11.5f); lineTo(12f, 8f); lineTo(15.5f, 11.5f)
        }
    }

    val FlipBottom: ImageVector by lazy {
        strokeIcon("FlipBottom") {
            rect(4f, 4f, 20f, 20f)
            moveTo(12f, 8f); lineTo(12f, 16f)
            moveTo(8.5f, 12.5f); lineTo(12f, 16f); lineTo(15.5f, 12.5f)
        }
    }

    val FlipMirror: ImageVector by lazy {
        strokeIcon("FlipMirror") {
            moveTo(12f, 3.5f); lineTo(12f, 20.5f)
            moveTo(9f, 7f); lineTo(4f, 17f); lineTo(9f, 17f); close()
            moveTo(15f, 7f); lineTo(20f, 17f); lineTo(15f, 17f); close()
        }
    }

    val Cube: ImageVector by lazy {
        strokeIcon("Cube") {
            moveTo(12f, 3f); lineTo(20f, 7.5f); lineTo(20f, 16.5f); lineTo(12f, 21f); lineTo(4f, 16.5f); lineTo(4f, 7.5f); close()
            moveTo(4f, 7.5f); lineTo(12f, 12f); lineTo(20f, 7.5f)
            moveTo(12f, 12f); lineTo(12f, 21f)
        }
    }

    val Fit: ImageVector by lazy {
        // Corner brackets around a small board; the empty brackets are FullScreen
        strokeIcon("Fit") {
            moveTo(9f, 9f); lineTo(15f, 9f); lineTo(15f, 15f); lineTo(9f, 15f); close()
            moveTo(4f, 9f); lineTo(4f, 4f); lineTo(9f, 4f)
            moveTo(15f, 4f); lineTo(20f, 4f); lineTo(20f, 9f)
            moveTo(20f, 15f); lineTo(20f, 20f); lineTo(15f, 20f)
            moveTo(9f, 20f); lineTo(4f, 20f); lineTo(4f, 15f)
        }
    }

    val Layers: ImageVector by lazy {
        strokeIcon("Layers") {
            moveTo(12f, 3.5f); lineTo(20.5f, 8f); lineTo(12f, 12.5f); lineTo(3.5f, 8f); close()
            moveTo(3.5f, 12f); lineTo(12f, 16.5f); lineTo(20.5f, 12f)
            moveTo(3.5f, 16f); lineTo(12f, 20.5f); lineTo(20.5f, 16f)
        }
    }

    val Info: ImageVector by lazy {
        strokeIcon("Info") {
            circle(12f, 12f, 9f)
            moveTo(12f, 11f); lineTo(12f, 16.5f)
            moveTo(12f, 7.5f); lineTo(12f, 7.6f)
        }
    }

    val Help: ImageVector by lazy {
        strokeIcon("Help") {
            circle(12f, 12f, 9f)
            moveTo(9.5f, 9.5f)
            quadTo(9.5f, 7.2f, 12f, 7.2f)
            quadTo(14.5f, 7.2f, 14.5f, 9.5f)
            quadTo(14.5f, 11.2f, 12f, 12.2f)
            lineTo(12f, 13.5f)
            moveTo(12f, 16.8f); lineTo(12f, 16.9f)
        }
    }

    val More: ImageVector by lazy {
        strokeIcon("More", strokeWidth = 2.4f) {
            moveTo(12f, 6f); lineTo(12f, 6.1f)
            moveTo(12f, 12f); lineTo(12f, 12.1f)
            moveTo(12f, 18f); lineTo(12f, 18.1f)
        }
    }

    val Close: ImageVector by lazy {
        strokeIcon("Close") {
            moveTo(6f, 6f); lineTo(18f, 18f)
            moveTo(18f, 6f); lineTo(6f, 18f)
        }
    }

    val Check: ImageVector by lazy {
        strokeIcon("Check") {
            moveTo(5f, 12.5f); lineTo(10f, 17.5f); lineTo(19f, 6.5f)
        }
    }

    val Reset: ImageVector by lazy {
        strokeIcon("Reset") {
            moveTo(5f, 8.5f)
            arcTo(7.5f, 7.5f, 0f, isMoreThanHalf = true, isPositiveArc = true, 6.5f, 17f)
            moveTo(5f, 4.5f); lineTo(5f, 9f); lineTo(9.5f, 9f)
        }
    }

    val Focus: ImageVector by lazy {
        strokeIcon("Focus") {
            circle(12f, 12f, 5f)
            moveTo(12f, 3f); lineTo(12f, 6f)
            moveTo(12f, 18f); lineTo(12f, 21f)
            moveTo(3f, 12f); lineTo(6f, 12f)
            moveTo(18f, 12f); lineTo(21f, 12f)
        }
    }

    val NetHighlight: ImageVector by lazy {
        strokeIcon("NetHighlight") {
            circle(6f, 6f, 2.2f)
            circle(18f, 6f, 2.2f)
            circle(12f, 18f, 2.2f)
            moveTo(8.2f, 6f); lineTo(15.8f, 6f)
            moveTo(7.1f, 8f); lineTo(10.9f, 16f)
            moveTo(16.9f, 8f); lineTo(13.1f, 16f)
        }
    }

    val Scope: ImageVector by lazy {
        strokeIcon("Scope") {
            circle(12f, 12f, 7f)
            moveTo(12f, 2.5f); lineTo(12f, 7f)
            moveTo(12f, 17f); lineTo(12f, 21.5f)
            moveTo(2.5f, 12f); lineTo(7f, 12f)
            moveTo(17f, 12f); lineTo(21.5f, 12f)
        }
    }

    val ItemUnderneath: ImageVector by lazy {
        strokeIcon("ItemUnderneath") {
            moveTo(12f, 4f); lineTo(20f, 8.5f); lineTo(12f, 13f); lineTo(4f, 8.5f); close()
            moveTo(4f, 13.5f); lineTo(12f, 18f); lineTo(20f, 13.5f)
            moveTo(12f, 18f); lineTo(12f, 21f)
        }
    }

    val Warning: ImageVector by lazy {
        strokeIcon("Warning") {
            moveTo(12f, 3.5f); lineTo(21f, 19.5f); lineTo(3f, 19.5f); close()
            moveTo(12f, 9.5f); lineTo(12f, 14f)
            moveTo(12f, 16.8f); lineTo(12f, 16.9f)
        }
    }

    val Copper: ImageVector by lazy {
        strokeIcon("Copper") {
            moveTo(4f, 14f); lineTo(10f, 8f); lineTo(14f, 12f); lineTo(20f, 6f)
            moveTo(4f, 19f); lineTo(20f, 19f)
        }
    }

    val Track: ImageVector by lazy {
        strokeIcon("Track") {
            circle(5.5f, 18.5f, 2f)
            circle(18.5f, 5.5f, 2f)
            moveTo(7f, 17f); lineTo(11f, 13f); lineTo(11f, 9f); lineTo(17f, 6.8f)
        }
    }

    val Via: ImageVector by lazy {
        strokeIcon("Via") {
            circle(12f, 12f, 7.5f)
            circle(12f, 12f, 3f)
        }
    }

    val Pad: ImageVector by lazy {
        strokeIcon("Pad") {
            rect(5f, 5f, 19f, 19f)
            circle(12f, 12f, 2.5f)
        }
    }

    val Zone: ImageVector by lazy {
        strokeIcon("Zone") {
            rect(4f, 4f, 16f, 16f)
            moveTo(8f, 20f); lineTo(20f, 20f); lineTo(20f, 8f)
            moveTo(7f, 13f); lineTo(13f, 7f)
        }
    }

    /** A square and a circle: graphic shapes (a pencil would look like the track pencil). */
    val Graphic: ImageVector by lazy {
        strokeIcon("Graphic") {
            moveTo(3.5f, 3.5f); lineTo(13.5f, 3.5f); lineTo(13.5f, 13.5f); lineTo(3.5f, 13.5f); close()
            moveTo(20.5f, 14.5f)
            arcTo(6f, 6f, 0f, true, true, 8.5f, 14.5f)
            arcTo(6f, 6f, 0f, true, true, 20.5f, 14.5f)
        }
    }

    val TextIcon: ImageVector by lazy {
        strokeIcon("TextIcon") {
            moveTo(5f, 6f); lineTo(19f, 6f)
            moveTo(12f, 6f); lineTo(12f, 19f)
            moveTo(9f, 19f); lineTo(15f, 19f)
        }
    }

    val Hole: ImageVector by lazy {
        strokeIcon("Hole") {
            circle(12f, 12f, 8f)
            circle(12f, 12f, 2f)
        }
    }

    val LabelTag: ImageVector by lazy {
        strokeIcon("LabelTag") {
            moveTo(4f, 11.5f); lineTo(11.5f, 4f); lineTo(19.5f, 4f); lineTo(19.5f, 12f); lineTo(12f, 19.5f); close()
            moveTo(15.5f, 8.5f); lineTo(15.6f, 8.5f)
        }
    }

    val Bus: ImageVector by lazy {
        strokeIcon("Bus") {
            moveTo(3.5f, 6f); lineTo(20.5f, 6f)
            moveTo(3.5f, 8f); lineTo(20.5f, 8f)
            moveTo(5f, 8f); lineTo(8f, 11f); lineTo(8f, 19f)
            moveTo(10f, 8f); lineTo(13f, 11f); lineTo(13f, 19f)
            moveTo(15f, 8f); lineTo(18f, 11f); lineTo(18f, 19f)
        }
    }

    val Ratsnest: ImageVector by lazy {
        strokeIcon("Ratsnest") {
            moveTo(4.5f, 19.5f); lineTo(9f, 15f)
            moveTo(11.5f, 12.5f); lineTo(14.5f, 9.5f)
            moveTo(17f, 7f); lineTo(19.5f, 4.5f)
        }
    }

    val Pin: ImageVector by lazy {
        strokeIcon("Pin") {
            circle(7f, 12f, 2.5f)
            moveTo(9.5f, 12f); lineTo(20f, 12f)
        }
    }

    val Junction: ImageVector by lazy {
        strokeIcon("Junction") {
            circle(12f, 12f, 4f)
            moveTo(3f, 12f); lineTo(8f, 12f)
            moveTo(16f, 12f); lineTo(21f, 12f)
            moveTo(12f, 3f); lineTo(12f, 8f)
        }
    }

    /** Pin stub with an X on its end: schematic no-connect flag. */
    val NoConnect: ImageVector by lazy {
        strokeIcon("NoConnect") {
            moveTo(3.5f, 12f); lineTo(12.5f, 12f)
            moveTo(11.5f, 7.5f); lineTo(20.5f, 16.5f)
            moveTo(20.5f, 7.5f); lineTo(11.5f, 16.5f)
        }
    }

    /** Hash / number sign: annotate schematic references. */
    val Annotate: ImageVector by lazy {
        strokeIcon("Annotate") {
            moveTo(9.5f, 4.5f); lineTo(7.5f, 19.5f)
            moveTo(16.5f, 4.5f); lineTo(14.5f, 19.5f)
            moveTo(4.5f, 9f); lineTo(19.5f, 9f)
            moveTo(4.5f, 15f); lineTo(19.5f, 15f)
        }
    }

    val Note: ImageVector by lazy {
        strokeIcon("Note") {
            moveTo(4f, 6f); lineTo(20f, 6f)
            moveTo(4f, 11f); lineTo(17f, 11f)
            moveTo(4f, 16f); lineTo(20f, 16f)
            moveTo(4f, 20f); lineTo(13f, 20f)
        }
    }

    val SheetPin: ImageVector by lazy {
        strokeIcon("SheetPin") {
            moveTo(5f, 7f); lineTo(15f, 7f); lineTo(20f, 12f); lineTo(15f, 17f); lineTo(5f, 17f); close()
        }
    }

    val GestureDrag: ImageVector by lazy {
        strokeIcon("GestureDrag") {
            moveTo(12f, 3.5f); lineTo(12f, 20.5f)
            moveTo(3.5f, 12f); lineTo(20.5f, 12f)
            moveTo(9.5f, 6f); lineTo(12f, 3.5f); lineTo(14.5f, 6f)
            moveTo(9.5f, 18f); lineTo(12f, 20.5f); lineTo(14.5f, 18f)
            moveTo(6f, 9.5f); lineTo(3.5f, 12f); lineTo(6f, 14.5f)
            moveTo(18f, 9.5f); lineTo(20.5f, 12f); lineTo(18f, 14.5f)
        }
    }

    val GestureTap: ImageVector by lazy {
        strokeIcon("GestureTap") {
            circle(12f, 12f, 3f)
            circle(12f, 12f, 7.5f)
        }
    }

    val MouseWheel: ImageVector by lazy {
        strokeIcon("MouseWheel") {
            moveTo(12f, 3f)
            quadTo(18f, 3f, 18f, 9f)
            lineTo(18f, 15f)
            quadTo(18f, 21f, 12f, 21f)
            quadTo(6f, 21f, 6f, 15f)
            lineTo(6f, 9f)
            quadTo(6f, 3f, 12f, 3f)
            close()
            moveTo(12f, 7f); lineTo(12f, 11f)
        }
    }

    val Edit: ImageVector by lazy {
        strokeIcon("Edit") {
            circle(12f, 12f, 9f)
            moveTo(8.5f, 15.5f); lineTo(9.5f, 12.2f); lineTo(14.5f, 7.2f); lineTo(16.8f, 9.5f)
            lineTo(11.8f, 14.5f); close()
        }
    }

    val Undo: ImageVector by lazy {
        strokeIcon("Undo") {
            moveTo(8.5f, 6.5f); lineTo(4.5f, 10.5f); lineTo(8.5f, 14.5f)
            moveTo(4.5f, 10.5f); lineTo(14.5f, 10.5f)
            quadTo(19.5f, 10.5f, 19.5f, 15f)
            quadTo(19.5f, 19f, 15f, 19f)
            lineTo(11f, 19f)
        }
    }

    val Redo: ImageVector by lazy {
        strokeIcon("Redo") {
            moveTo(15.5f, 6.5f); lineTo(19.5f, 10.5f); lineTo(15.5f, 14.5f)
            moveTo(19.5f, 10.5f); lineTo(9.5f, 10.5f)
            quadTo(4.5f, 10.5f, 4.5f, 15f)
            quadTo(4.5f, 19f, 9f, 19f)
            lineTo(13f, 19f)
        }
    }

    val DrawTrack: ImageVector by lazy {
        strokeIcon("DrawTrack") {
            moveTo(4f, 20f); lineTo(5.5f, 15.5f); lineTo(15.5f, 5.5f); lineTo(18.5f, 8.5f)
            lineTo(8.5f, 18.5f); close()
            moveTo(13.5f, 7.5f); lineTo(16.5f, 10.5f)
            moveTo(14.5f, 19.5f); lineTo(20f, 19.5f)
        }
    }

    val RotateLeft: ImageVector by lazy {
        strokeIcon("RotateLeft") {
            rect(4.5f, 11.5f, 13.5f, 20.5f)
            moveTo(14.3f, 3f); lineTo(11.5f, 5.5f); lineTo(14.3f, 8f)
            moveTo(11.5f, 5.5f); lineTo(14f, 5.5f)
            quadTo(19.5f, 5.5f, 19.5f, 11f)
            lineTo(19.5f, 13.5f)
        }
    }

    val RotateRight: ImageVector by lazy {
        strokeIcon("RotateRight") {
            rect(10.5f, 11.5f, 19.5f, 20.5f)
            moveTo(9.7f, 3f); lineTo(12.5f, 5.5f); lineTo(9.7f, 8f)
            moveTo(12.5f, 5.5f); lineTo(10f, 5.5f)
            quadTo(4.5f, 5.5f, 4.5f, 11f)
            lineTo(4.5f, 13.5f)
        }
    }

    /** Two triangles either side of a vertical axis: mirror left to right. */
    val MirrorHorizontal: ImageVector by lazy {
        strokeIcon("MirrorHorizontal") {
            moveTo(12f, 3.5f); lineTo(12f, 20.5f)
            moveTo(9f, 7f); lineTo(9f, 17f); lineTo(3f, 17f); close()
            moveTo(15f, 7f); lineTo(15f, 17f); lineTo(21f, 17f); close()
        }
    }

    /** Two triangles above and below a horizontal axis: mirror top to bottom. */
    val MirrorVertical: ImageVector by lazy {
        strokeIcon("MirrorVertical") {
            moveTo(3.5f, 12f); lineTo(20.5f, 12f)
            moveTo(7f, 9f); lineTo(17f, 9f); lineTo(17f, 3f); close()
            moveTo(7f, 15f); lineTo(17f, 15f); lineTo(17f, 21f); close()
        }
    }

    /** A sheet of paper with a plus: new board. */
    val NewBoard: ImageVector by lazy {
        strokeIcon("NewBoard") {
            moveTo(13.5f, 3.5f); lineTo(6f, 3.5f); lineTo(6f, 20.5f); lineTo(18f, 20.5f); lineTo(18f, 8f); close()
            moveTo(13.5f, 3.5f); lineTo(13.5f, 8f); lineTo(18f, 8f)
            moveTo(12f, 11f); lineTo(12f, 17f)
            moveTo(9f, 14f); lineTo(15f, 14f)
        }
    }

    /** A folder with a plus: choose the library folder. */
    val FolderAdd: ImageVector by lazy {
        strokeIcon("FolderAdd") {
            moveTo(3.5f, 19f); lineTo(3.5f, 5.5f); lineTo(9.5f, 5.5f); lineTo(11.5f, 8f); lineTo(20.5f, 8f)
            lineTo(20.5f, 19f); close()
            moveTo(12f, 10.5f); lineTo(12f, 16.5f)
            moveTo(9f, 13.5f); lineTo(15f, 13.5f)
        }
    }

    /** A part with pads and a plus: add a footprint from a library. */
    val AddFootprint: ImageVector by lazy {
        strokeIcon("AddFootprint") {
            moveTo(8f, 4f); lineTo(20f, 4f); lineTo(20f, 16f); lineTo(8f, 16f); close()
            moveTo(4f, 8f); lineTo(4f, 20f); lineTo(16f, 20f)
            moveTo(14f, 7f); lineTo(14f, 13f)
            moveTo(11f, 10f); lineTo(17f, 10f)
        }
    }

    /** A sine wave between two lines: impedance. */
    val Impedance: ImageVector by lazy {
        strokeIcon("Impedance") {
            moveTo(4f, 4.5f); lineTo(20f, 4.5f)
            moveTo(4f, 19.5f); lineTo(20f, 19.5f)
            moveTo(4f, 12f)
            quadTo(8f, 4.5f, 12f, 12f)
            quadTo(16f, 19.5f, 20f, 12f)
        }
    }

    /** A dashed rectangle: board outline. */
    val BoardOutline: ImageVector by lazy {
        strokeIcon("BoardOutline") {
            moveTo(4f, 7.5f); lineTo(4f, 4f); lineTo(7.5f, 4f)
            moveTo(10.5f, 4f); lineTo(13.5f, 4f)
            moveTo(16.5f, 4f); lineTo(20f, 4f); lineTo(20f, 7.5f)
            moveTo(20f, 10.5f); lineTo(20f, 13.5f)
            moveTo(20f, 16.5f); lineTo(20f, 20f); lineTo(16.5f, 20f)
            moveTo(13.5f, 20f); lineTo(10.5f, 20f)
            moveTo(7.5f, 20f); lineTo(4f, 20f); lineTo(4f, 16.5f)
            moveTo(4f, 13.5f); lineTo(4f, 10.5f)
        }
    }

    /** Two arrows chasing each other: update the board from the schematic. */
    val UpdatePcb: ImageVector by lazy {
        strokeIcon("UpdatePcb") {
            moveTo(4.5f, 11f)
            quadTo(5.5f, 5f, 12f, 5f)
            quadTo(16f, 5f, 18.5f, 8.5f)
            moveTo(18.8f, 4.5f); lineTo(18.8f, 8.8f); lineTo(14.5f, 8.8f)
            moveTo(19.5f, 13f)
            quadTo(18.5f, 19f, 12f, 19f)
            quadTo(8f, 19f, 5.5f, 15.5f)
            moveTo(5.2f, 19.5f); lineTo(5.2f, 15.2f); lineTo(9.5f, 15.2f)
        }
    }

    val Delete: ImageVector by lazy {
        strokeIcon("Delete") {
            moveTo(4.5f, 7f); lineTo(19.5f, 7f)
            moveTo(9f, 7f); lineTo(9.8f, 4.5f); lineTo(14.2f, 4.5f); lineTo(15f, 7f)
            moveTo(6.5f, 7f); lineTo(7.5f, 19.5f); lineTo(16.5f, 19.5f); lineTo(17.5f, 7f)
            moveTo(10f, 10.5f); lineTo(10f, 16.5f)
            moveTo(14f, 10.5f); lineTo(14f, 16.5f)
        }
    }

    val TextFields: ImageVector by lazy {
        strokeIcon("TextFields") {
            moveTo(9f, 5f); lineTo(15f, 5f)
            moveTo(12f, 5f); lineTo(12f, 19f)
            moveTo(9f, 19f); lineTo(15f, 19f)
            moveTo(5f, 9.5f); lineTo(9f, 9.5f)
            moveTo(15f, 14.5f); lineTo(19f, 14.5f)
        }
    }

    /** A track with meanders. */
    val Meander: ImageVector by lazy {
        strokeIcon("Meander") {
            moveTo(3f, 14f); lineTo(6f, 14f); lineTo(6f, 7f); lineTo(10f, 7f); lineTo(10f, 17f); lineTo(14f, 17f)
            lineTo(14f, 7f); lineTo(18f, 7f); lineTo(18f, 14f); lineTo(21f, 14f)
        }
    }

    val Equal: ImageVector by lazy {
        strokeIcon("Equal") {
            moveTo(6f, 9.5f); lineTo(18f, 9.5f)
            moveTo(6f, 14.5f); lineTo(18f, 14.5f)
        }
    }

    val SideBoth: ImageVector by lazy {
        strokeIcon("SideBoth") {
            moveTo(12f, 4f); lineTo(12f, 20f)
            moveTo(8.5f, 7.5f); lineTo(12f, 4f); lineTo(15.5f, 7.5f)
            moveTo(8.5f, 16.5f); lineTo(12f, 20f); lineTo(15.5f, 16.5f)
        }
    }

    val SideRight: ImageVector by lazy {
        strokeIcon("SideRight") {
            moveTo(5f, 4f); lineTo(5f, 20f)
            moveTo(9f, 12f); lineTo(19f, 12f)
            moveTo(15f, 8f); lineTo(19f, 12f); lineTo(15f, 16f)
        }
    }

    val SideLeft: ImageVector by lazy {
        strokeIcon("SideLeft") {
            moveTo(19f, 4f); lineTo(19f, 20f)
            moveTo(15f, 12f); lineTo(5f, 12f)
            moveTo(9f, 8f); lineTo(5f, 12f); lineTo(9f, 16f)
        }
    }

    val TrackWidth: ImageVector by lazy {
        strokeIcon("TrackWidth") {
            moveTo(4f, 7f); lineTo(20f, 7f)
            moveTo(6f, 12f); lineTo(18f, 12f)
            moveTo(8.5f, 17f); lineTo(15.5f, 17f)
        }
    }

    val Grid: ImageVector by lazy {
        strokeIcon("Grid") {
            rect(4f, 4f, 20f, 20f)
            moveTo(9.33f, 4f); lineTo(9.33f, 20f)
            moveTo(14.67f, 4f); lineTo(14.67f, 20f)
            moveTo(4f, 9.33f); lineTo(20f, 9.33f)
            moveTo(4f, 14.67f); lineTo(20f, 14.67f)
        }
    }

    val Save: ImageVector by lazy {
        strokeIcon("Save") {
            moveTo(12f, 4f); lineTo(12f, 15f)
            moveTo(8.5f, 11.5f); lineTo(12f, 15f); lineTo(15.5f, 11.5f)
            moveTo(5f, 15f); lineTo(5f, 19.5f); lineTo(19f, 19.5f); lineTo(19f, 15f)
        }
    }

    val Shove: ImageVector by lazy {
        strokeIcon("Shove") {
            moveTo(4f, 12f); lineTo(20f, 12f)
            moveTo(8f, 8f); lineTo(4f, 12f); lineTo(8f, 16f)
            moveTo(16f, 8f); lineTo(20f, 12f); lineTo(16f, 16f)
        }
    }

    val FingerDraw: ImageVector by lazy {
        strokeIcon("FingerDraw") {
            moveTo(10.5f, 13f); lineTo(10.5f, 5.5f)
            quadTo(10.5f, 4f, 12f, 4f)
            quadTo(13.5f, 4f, 13.5f, 5.5f)
            lineTo(13.5f, 11.5f)
            lineTo(16f, 11.5f)
            quadTo(18f, 11.5f, 18f, 13.5f)
            lineTo(18f, 16.5f)
            quadTo(18f, 20f, 14.5f, 20f)
            lineTo(10.5f, 20f)
            quadTo(7.5f, 20f, 6.5f, 17f)
            lineTo(5.5f, 14f)
            quadTo(5f, 12.5f, 6.5f, 12f)
            quadTo(8f, 11.5f, 9f, 13f)
            lineTo(10.5f, 14.5f)
        }
    }

    val CheckCircle: ImageVector by lazy {
        strokeIcon("CheckCircle") {
            circle(12f, 12f, 9f)
            moveTo(8f, 12.5f); lineTo(10.8f, 15.3f); lineTo(16.2f, 9.2f)
        }
    }

    val HandStop: ImageVector by lazy {
        strokeIcon("HandStop") {
            circle(12f, 12f, 9f)
            moveTo(6.5f, 6.5f); lineTo(17.5f, 17.5f)
        }
    }

    val ShieldCheck: ImageVector by lazy {
        strokeIcon("ShieldCheck") {
            moveTo(12f, 3f)
            lineTo(19.5f, 6f)
            lineTo(19.5f, 11.5f)
            quadTo(19.5f, 17.5f, 12f, 21f)
            quadTo(4.5f, 17.5f, 4.5f, 11.5f)
            lineTo(4.5f, 6f)
            close()
            moveTo(8.5f, 12f); lineTo(11f, 14.5f); lineTo(15.5f, 9.5f)
        }
    }

    val ShieldAlert: ImageVector by lazy {
        strokeIcon("ShieldAlert") {
            moveTo(12f, 3f)
            lineTo(19.5f, 6f)
            lineTo(19.5f, 11.5f)
            quadTo(19.5f, 17.5f, 12f, 21f)
            quadTo(4.5f, 17.5f, 4.5f, 11.5f)
            lineTo(4.5f, 6f)
            close()
            moveTo(12f, 8.5f); lineTo(12f, 13f)
            moveTo(12f, 15.8f); lineTo(12f, 15.9f)
        }
    }

    val ErrorOctagon: ImageVector by lazy {
        strokeIcon("ErrorOctagon") {
            moveTo(8.2f, 3.5f)
            lineTo(15.8f, 3.5f)
            lineTo(20.5f, 8.2f)
            lineTo(20.5f, 15.8f)
            lineTo(15.8f, 20.5f)
            lineTo(8.2f, 20.5f)
            lineTo(3.5f, 15.8f)
            lineTo(3.5f, 8.2f)
            close()
            moveTo(9f, 9f); lineTo(15f, 15f)
            moveTo(15f, 9f); lineTo(9f, 15f)
        }
    }

    val Excluded: ImageVector by lazy {
        strokeIcon("Excluded") {
            circle(12f, 12f, 8.5f)
            moveTo(8f, 12f); lineTo(16f, 12f)
        }
    }

    val ShippingBox: ImageVector by lazy {
        strokeIcon("ShippingBox") {
            moveTo(12f, 3f); lineTo(20.5f, 7.5f); lineTo(20.5f, 16.5f); lineTo(12f, 21f)
            lineTo(3.5f, 16.5f); lineTo(3.5f, 7.5f); close()
            moveTo(3.5f, 7.5f); lineTo(12f, 12f); lineTo(20.5f, 7.5f)
            moveTo(12f, 12f); lineTo(12f, 21f)
            moveTo(7.75f, 5.25f); lineTo(16.25f, 9.75f)
        }
    }

    val Share: ImageVector by lazy {
        strokeIcon("Share") {
            circle(18f, 5.5f, 2.5f)
            circle(6f, 12f, 2.5f)
            circle(18f, 18.5f, 2.5f)
            moveTo(8.2f, 10.8f); lineTo(15.8f, 6.7f)
            moveTo(8.2f, 13.2f); lineTo(15.8f, 17.3f)
        }
    }

    val Mechanical: ImageVector by lazy {
        // An open box with a board in it
        strokeIcon("Mechanical") {
            moveTo(3f, 10f); lineTo(3f, 16f); lineTo(12f, 20.5f); lineTo(21f, 16f); lineTo(21f, 10f)
            moveTo(12f, 14.5f); lineTo(12f, 20.5f)
            moveTo(3f, 10f); lineTo(12f, 14.5f); lineTo(21f, 10f); lineTo(12f, 5.5f); close()
            moveTo(8f, 10f); lineTo(12f, 12f); lineTo(16f, 10f); lineTo(12f, 8f); close()
        }
    }

    /** A project in one file: a document with a zip. */
    val ProjectFile: ImageVector by lazy {
        strokeIcon("ProjectFile") {
            moveTo(6f, 3.5f); lineTo(14f, 3.5f); lineTo(18.5f, 8f); lineTo(18.5f, 20.5f)
            lineTo(6f, 20.5f); close()
            moveTo(11f, 11f); lineTo(13f, 11f)
            moveTo(11f, 13.5f); lineTo(13f, 13.5f)
            moveTo(11f, 16f); lineTo(13f, 16f); lineTo(13f, 18.5f); lineTo(11f, 18.5f); close()
        }
    }

    val Document: ImageVector by lazy {
        strokeIcon("Document") {
            moveTo(6f, 3.5f); lineTo(14f, 3.5f); lineTo(18.5f, 8f); lineTo(18.5f, 20.5f)
            lineTo(6f, 20.5f); close()
            moveTo(14f, 3.5f); lineTo(14f, 8f); lineTo(18.5f, 8f)
        }
    }

    /** A page with its title block. */
    val Page: ImageVector by lazy {
        strokeIcon("Page") {
            rect(3.5f, 5f, 20.5f, 19f)
            moveTo(12f, 19f); lineTo(12f, 14.5f); lineTo(20.5f, 14.5f)
            moveTo(12f, 16.8f); lineTo(20.5f, 16.8f)
        }
    }

    /** A pocket calculator. */
    val Calculator: ImageVector by lazy {
        strokeIcon("Calculator") {
            rect(5f, 3f, 19f, 21f)
            rect(8f, 6f, 16f, 9.5f)
            moveTo(8.5f, 13.5f); lineTo(8.6f, 13.5f); moveTo(12f, 13.5f); lineTo(12.1f, 13.5f)
            moveTo(15.4f, 13.5f); lineTo(15.5f, 13.5f)
            moveTo(8.5f, 17.5f); lineTo(8.6f, 17.5f); moveTo(12f, 17.5f); lineTo(12.1f, 17.5f)
            moveTo(15.4f, 17.5f); lineTo(15.5f, 17.5f)
        }
    }

    val RuleList: ImageVector by lazy {
        strokeIcon("RuleList") {
            rect(3.5f, 4.5f, 20.5f, 19.5f)
            moveTo(7f, 9f); lineTo(7.1f, 9f); moveTo(10f, 9f); lineTo(17f, 9f)
            moveTo(7f, 12f); lineTo(7.1f, 12f); moveTo(10f, 12f); lineTo(17f, 12f)
            moveTo(7f, 15f); lineTo(7.1f, 15f); moveTo(10f, 15f); lineTo(17f, 15f)
        }
    }

    val Eye: ImageVector by lazy {
        strokeIcon("Eye") {
            moveTo(2.5f, 12f)
            quadTo(12f, 4.5f, 21.5f, 12f)
            quadTo(12f, 19.5f, 2.5f, 12f)
            close()
            circle(12f, 12f, 3f)
        }
    }

    val ChevronDown: ImageVector by lazy {
        strokeIcon("ChevronDown") {
            moveTo(6.5f, 9.5f); lineTo(12f, 15f); lineTo(17.5f, 9.5f)
        }
    }

    val ChevronLeft: ImageVector by lazy {
        strokeIcon("ChevronLeft") {
            moveTo(14.5f, 5.5f); lineTo(8f, 12f); lineTo(14.5f, 18.5f)
        }
    }

    val ChevronRight: ImageVector by lazy {
        strokeIcon("ChevronRight") {
            moveTo(9.5f, 6.5f); lineTo(15f, 12f); lineTo(9.5f, 17.5f)
        }
    }

    val Plus: ImageVector by lazy {
        strokeIcon("Plus") {
            moveTo(12f, 5f); lineTo(12f, 19f)
            moveTo(5f, 12f); lineTo(19f, 12f)
        }
    }

    /** Cloud / drive folder: projects and locations. */
    val Locations: ImageVector by lazy {
        strokeIcon("Locations") {
            moveTo(4f, 14.5f)
            lineTo(4f, 17.5f)
            quadTo(4f, 19.5f, 6f, 19.5f)
            lineTo(18f, 19.5f)
            quadTo(20f, 19.5f, 20f, 17.5f)
            lineTo(20f, 14.5f)
            quadTo(20f, 13f, 18.5f, 13f)
            lineTo(5.5f, 13f)
            quadTo(4f, 13f, 4f, 14.5f)
            close()
            moveTo(7.5f, 16.25f); lineTo(7.6f, 16.25f)
            moveTo(7.5f, 10.5f)
            quadTo(5.5f, 10.5f, 5.5f, 8.5f)
            quadTo(5.5f, 6.5f, 7.8f, 6.5f)
            quadTo(8.5f, 4f, 11.8f, 4f)
            quadTo(15.2f, 4f, 15.8f, 6.8f)
            quadTo(18.5f, 6.8f, 18.5f, 8.8f)
            quadTo(18.5f, 10.5f, 16.5f, 10.5f)
            close()
        }
    }

    /** Cloud with a downward arrow: item only in the cloud, not downloaded yet. */
    val CloudDownload: ImageVector by lazy {
        strokeIcon("CloudDownload") {
            moveTo(6.5f, 15.5f)
            quadTo(3.5f, 15.5f, 3.5f, 12.5f)
            quadTo(3.5f, 9.8f, 6.2f, 9.5f)
            quadTo(7.2f, 5.5f, 11.5f, 5.5f)
            quadTo(15.8f, 5.5f, 16.8f, 9.2f)
            quadTo(20.5f, 9.4f, 20.5f, 12.5f)
            quadTo(20.5f, 15.5f, 17.5f, 15.5f)
            moveTo(12f, 11f); lineTo(12f, 19f)
            moveTo(9f, 16f); lineTo(12f, 19f); lineTo(15f, 16f)
        }
    }

    /** Hatched copper zone rectangle: fill zones. */
    val Line: ImageVector by lazy {
        strokeIcon("Line") {
            circle(5f, 19f, 1.6f)
            circle(19f, 5f, 1.6f)
            moveTo(6.2f, 17.8f); lineTo(17.8f, 6.2f)
        }
    }

    val Rectangle: ImageVector by lazy {
        strokeIcon("Rectangle") { rect(3.5f, 6f, 20.5f, 18f) }
    }

    val Circle: ImageVector by lazy {
        strokeIcon("Circle") { circle(12f, 12f, 8f) }
    }

    val Arc: ImageVector by lazy {
        strokeIcon("Arc") {
            circle(4.5f, 18f, 1.6f)
            circle(19.5f, 18f, 1.6f)
            moveTo(4.5f, 16.2f)
            arcTo(7.7f, 7.7f, 0f, isMoreThanHalf = false, isPositiveArc = true, 19.5f, 16.2f)
        }
    }

    val Polygon: ImageVector by lazy {
        strokeIcon("Polygon") {
            moveTo(12f, 3.5f); lineTo(20.5f, 10f); lineTo(17f, 20f); lineTo(7f, 20f); lineTo(3.5f, 10f); close()
        }
    }

    /** Nine squares: copies in rows and columns. */
    val Copies: ImageVector by lazy {
        strokeIcon("Copies") {
            for (x in 0..2) {
                for (y in 0..2) {
                    val left = 4f + x * 6f
                    val top = 4f + y * 6f
                    rect(left, top, left + 4f, top + 4f)
                }
            }
        }
    }

    val ListItems: ImageVector by lazy {
        strokeIcon("ListItems") {
            for (y in 0..2) {
                val at = 6f + y * 6f
                circle(4.5f, at, 0.8f)
                moveTo(8.5f, at); lineTo(20.5f, at)
            }
        }
    }

    /** A mast with waves on both sides. */
    /** A flash: current. */
    val Bolt: ImageVector by lazy {
        strokeIcon("Bolt") {
            moveTo(13f, 3f); lineTo(5.5f, 13.5f); lineTo(11.5f, 13.5f); lineTo(11f, 21f)
            lineTo(18.5f, 10.5f); lineTo(12.5f, 10.5f); close()
        }
    }

    val Antenna: ImageVector by lazy {
        strokeIcon("Antenna") {
            circle(12f, 9f, 1.6f)
            moveTo(12f, 10.6f); lineTo(12f, 20.5f)
            moveTo(8.5f, 12.5f)
            arcTo(4.95f, 4.95f, 0f, isMoreThanHalf = false, isPositiveArc = true, 8.5f, 5.5f)
            moveTo(15.5f, 12.5f)
            arcTo(4.95f, 4.95f, 0f, isMoreThanHalf = false, isPositiveArc = false, 15.5f, 5.5f)
            moveTo(5.7f, 15.3f)
            arcTo(8.9f, 8.9f, 0f, isMoreThanHalf = false, isPositiveArc = true, 5.7f, 2.7f)
            moveTo(18.3f, 15.3f)
            arcTo(8.9f, 8.9f, 0f, isMoreThanHalf = false, isPositiveArc = false, 18.3f, 2.7f)
        }
    }

    /** A frame with the sun over two hills. */
    val Picture: ImageVector by lazy {
        strokeIcon("Picture") {
            moveTo(3.5f, 5f); lineTo(20.5f, 5f); lineTo(20.5f, 19f); lineTo(3.5f, 19f); close()
            circle(8.5f, 9.5f, 1.6f)
            moveTo(3.5f, 17f); lineTo(9f, 12.5f); lineTo(12.5f, 15.5f); lineTo(16f, 11.5f); lineTo(20.5f, 16f)
        }
    }

    val SelectArea: ImageVector by lazy {
        // A dashed selection rectangle with a pointer in its corner
        strokeIcon("SelectArea") {
            moveTo(3.5f, 3.5f); lineTo(6.5f, 3.5f)
            moveTo(9f, 3.5f); lineTo(12f, 3.5f)
            moveTo(14.5f, 3.5f); lineTo(17.5f, 3.5f); lineTo(17.5f, 6.5f)
            moveTo(17.5f, 9f); lineTo(17.5f, 10.5f)
            moveTo(3.5f, 6f); lineTo(3.5f, 9f)
            moveTo(3.5f, 11.5f); lineTo(3.5f, 14.5f); lineTo(6.5f, 14.5f)
            moveTo(9f, 14.5f); lineTo(10.5f, 14.5f)
            moveTo(12.5f, 12.5f); lineTo(20.5f, 15.5f); lineTo(17f, 17f); lineTo(15.5f, 20.5f); close()
        }
    }

    val Copy: ImageVector by lazy {
        strokeIcon("Copy") {
            moveTo(9f, 8f); lineTo(19f, 8f); lineTo(19f, 20f); lineTo(9f, 20f); close()
            moveTo(15f, 8f); lineTo(15f, 4f); lineTo(5f, 4f); lineTo(5f, 16f); lineTo(9f, 16f)
        }
    }

    val Cut: ImageVector by lazy {
        strokeIcon("Cut") {
            circle(6.5f, 17.5f, 2.5f)
            circle(17.5f, 17.5f, 2.5f)
            moveTo(8.5f, 16f); lineTo(17f, 4f)
            moveTo(15.5f, 16f); lineTo(7f, 4f)
        }
    }

    val Paste: ImageVector by lazy {
        strokeIcon("Paste") {
            moveTo(9f, 5f); lineTo(6f, 5f); lineTo(6f, 20.5f); lineTo(18f, 20.5f); lineTo(18f, 5f); lineTo(15f, 5f)
            moveTo(9f, 3.5f); lineTo(15f, 3.5f); lineTo(15f, 6.5f); lineTo(9f, 6.5f); close()
            moveTo(9f, 11f); lineTo(15f, 11f)
            moveTo(9f, 15f); lineTo(13f, 15f)
        }
    }

    val FlipSide: ImageVector by lazy {
        // A part turning over to the other side of the board
        strokeIcon("FlipSide") {
            moveTo(3f, 12f); lineTo(21f, 12f)
            moveTo(8f, 9f); lineTo(16f, 9f); lineTo(16f, 6f); lineTo(8f, 6f); close()
            moveTo(8f, 15f); lineTo(16f, 15f); lineTo(16f, 18f); lineTo(8f, 18f); close()
            moveTo(19f, 5f); quadTo(21.5f, 7.5f, 19.5f, 10f)
            moveTo(19.5f, 10f); lineTo(19.5f, 8f)
            moveTo(19.5f, 10f); lineTo(17.5f, 10f)
        }
    }

    val FillZones: ImageVector by lazy {
        strokeIcon("FillZones") {
            rect(4f, 4f, 20f, 20f)
            moveTo(4f, 10f); lineTo(10f, 4f)
            moveTo(4f, 16f); lineTo(16f, 4f)
            moveTo(6f, 20f); lineTo(20f, 6f)
            moveTo(12f, 20f); lineTo(20f, 12f)
            moveTo(18f, 20f); lineTo(20f, 18f)
        }
    }

    /** Four outward corner brackets: enter full-screen mode. */
    val FullScreen: ImageVector by lazy {
        strokeIcon("FullScreen") {
            moveTo(4f, 9f); lineTo(4f, 4f); lineTo(9f, 4f)
            moveTo(15f, 4f); lineTo(20f, 4f); lineTo(20f, 9f)
            moveTo(20f, 15f); lineTo(20f, 20f); lineTo(15f, 20f)
            moveTo(9f, 20f); lineTo(4f, 20f); lineTo(4f, 15f)
        }
    }

    /** Four inward corner brackets: leave full-screen mode. */
    val ExitFullScreen: ImageVector by lazy {
        strokeIcon("ExitFullScreen") {
            moveTo(4f, 9f); lineTo(9f, 9f); lineTo(9f, 4f)
            moveTo(15f, 4f); lineTo(15f, 9f); lineTo(20f, 9f)
            moveTo(20f, 15f); lineTo(15f, 15f); lineTo(15f, 20f)
            moveTo(9f, 20f); lineTo(9f, 15f); lineTo(4f, 15f)
        }
    }
}
