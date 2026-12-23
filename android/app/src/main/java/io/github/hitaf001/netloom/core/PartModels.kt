// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.net.Uri
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

/**
 * 3D models that are not in the app's library: STEP files inside the board or in the folder of its
 * project ([folderUri], a document below [treeUri]). One object per open design: what it converted is kept
 * while the board is edited.
 */
class PartModels(private val treeUri: Uri?, private val folderUri: Uri?) : AutoCloseable {
    private val lock = ReentrantLock()
    private var handle: Long = NativeCore.partModelsCreate()

    @Volatile
    private var closed = false

    /** Models that only a file of the project can give while no project folder is open: those parts stay
     *  boxes until the folder is opened instead of the file. */
    @Volatile
    var needsFolder: Int = 0
        private set

    /** A scene of [board] with these models, 0 when it cannot be shown. Slow. */
    fun buildScene(context: Context, board: Long, pack: Long): Long {
        val scene = lock.withLock {
            val wanted = if (handle != 0L) NativeCore.partModelsUpdate(handle, board, pack) else 0
            if (wanted > 0) {
                val found = searchProject(context)
                // the core asks only once for what it did not get, so a later build keeps this count
                needsFolder = if (treeUri == null || folderUri == null) maxOf(0, wanted - found) else 0
            }
            NativeCore.sceneBuild(board, pack, handle)
        }
        if (closed) close()
        return scene
    }

    /** Does not wait for a scene in the making: that one cleans up afterwards. */
    override fun close() {
        closed = true
        if (lock.tryLock()) {
            try {
                NativeCore.partModelsFree(handle)
                handle = 0L
            } finally {
                lock.unlock()
            }
        }
    }

    /** Gives the core the files it asks for; how many of a sample's own models it got. */
    private fun searchProject(context: Context): Int {
        val tree = treeUri
        val folder = folderUri
        var found = 0

        if (tree != null && folder != null) {
            FileReader.forEachFile(context, tree, folder, MAX_FOLDERS) { file ->
                if (NativeCore.partModelsWants(handle, file.name)) {
                    val data = FileReader.readOrNull(context, file.uri, MAX_FILE_BYTES)
                    if (data != null) NativeCore.partModelsAdd(handle, file.name, data)
                }
            }
        } else {
            found = SAMPLE_MODELS.count { path ->
                val name = path.substringAfterLast('/')
                NativeCore.partModelsWants(handle, name) &&
                    runCatching { context.assets.open("samples/$path").use { it.readBytes() } }
                        .getOrNull()?.let { NativeCore.partModelsAdd(handle, name, it) } == true
            }
        }
        NativeCore.partModelsSearchDone(handle)
        return found
    }

    private companion object {
        /** The sample boards have models of their own; a sample has no project folder. */
        val SAMPLE_MODELS = listOf(
            "libs/3d_shapes/adjustable_rx2v4.wrl",
            "libs/3d_shapes/textool_40.wrl",
            "3d_shapes/ecc83.wrl",
        )

        /** A project folder is small; a whole library below it is not searched to the end. */
        const val MAX_FOLDERS = 400
        const val MAX_FILE_BYTES = 128L * 1024L * 1024L
    }
}
