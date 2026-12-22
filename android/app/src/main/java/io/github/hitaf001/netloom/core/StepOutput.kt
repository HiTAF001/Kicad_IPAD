// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import java.time.LocalDateTime
import java.time.format.DateTimeFormatter
import java.time.temporal.ChronoUnit

/** What stands on the board in a STEP file (KP_STEP_PARTS_*). */
enum class StepParts(val raw: Int) {
    NONE(0),
    BOXES(1),
    MODELS(2),
}

/** Where its zero point is (KP_STEP_ORIGIN_*). */
enum class StepOrigin(val raw: Int) {
    CENTRE(0),
    DRILL(1),
    PAGE(2),
}

data class StepSettings(
    val parts: StepParts = StepParts.MODELS,
    val origin: StepOrigin = StepOrigin.CENTRE,
    val viaHoles: Boolean = false,
)

class StepOutput(val data: ByteArray, val notes: List<String>)

/**
 * The board as a STEP file (a background thread; slow). [scene]: this board in 3D for its parts, null =
 * none. Throws [NetloomException] with the core's message.
 */
fun LoadedBoard.makeStep(baseName: String, settings: StepSettings, scene: BoardScene?): StepOutput? =
    withHandleOrNull { h ->
        val step = NativeCore.stepMake(
            board = h,
            scene = scene?.takeIf { settings.parts != StepParts.NONE }?.withHandle { it } ?: 0L,
            baseName = baseName,
            flags = intArrayOf(settings.parts.raw, settings.origin.raw, if (settings.viaHoles) 1 else 0),
            date = LocalDateTime.now().truncatedTo(ChronoUnit.SECONDS).format(DateTimeFormatter.ISO_LOCAL_DATE_TIME),
        )
        if (step == 0L) return@withHandleOrNull null

        try {
            StepOutput(NativeCore.stepData(step), NativeCore.stepNotes(step).toList())
        } finally {
            NativeCore.stepFree(step)
        }
    }
