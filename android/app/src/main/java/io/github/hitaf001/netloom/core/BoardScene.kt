// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context

/**
 * A board in 3D (`kp_scene3d`): its faces, edge, holes and parts, ready for the renderer. [build] may
 * take a while and belongs on a background thread; everything else happens on the main thread.
 */
class BoardScene private constructor(private var handle: Long, val needsFolder: Int) : AutoCloseable {

    /** Footprints that ask for a 3D model. */
    val partCount: Int

    /** False when the board edge has a gap: the board is shown as a rectangle then. */
    val outlineClosed: Boolean

    /** References of the parts whose model is not in the app; they get a simple body made from the footprint. */
    val missing: List<String> = NativeCore.sceneMissing(handle).toList()

    init {
        val (parts, closed) = NativeCore.sceneInfo(handle)
        partCount = parts
        outlineClosed = closed != 0
    }

    /** Calls [block] with the native handle unless the scene is closed. */
    fun <T> withHandle(block: (Long) -> T): T? = handle.takeIf { it != 0L }?.let(block)

    /** The renderer keeps its own reference, so this is safe while a frame is drawn. */
    override fun close() {
        val h = handle
        handle = 0L
        if (h != 0L) NativeCore.sceneFree(h)
    }

    companion object {
        /** Null when the board cannot be shown (a schematic, or too little memory). */
        fun build(context: Context, board: LoadedBoard, own: PartModels): BoardScene? {
            val pack = ModelPack.handle(context)
            val handle = board.withHandleOrNull { own.buildScene(context, it, pack) } ?: 0L
            return if (handle != 0L) BoardScene(handle, own.needsFolder) else null
        }
    }
}

/** KiCad's 3D models as one read-only asset; without it every part is a box. */
object ModelPack {
    private const val ASSET = "library/models.nlpack"

    private var handle: Long = 0L
    private var tried: Boolean = false

    /** The pack is opened once and kept: its bytes are the mapped asset. 0 = the app was built without it. */
    @Synchronized
    fun handle(context: Context): Long {
        if (!tried) {
            tried = true
            handle = try {
                NativeCore.libpackOpen(context.applicationContext.assets, ASSET)
            } catch (_: NetloomException) {
                0L
            }
        }
        return handle
    }
}
