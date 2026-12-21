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
                // the core asks only once for what it did not get, so a later build keeps this count
                needsFolder = if (treeUri == null || folderUri == null) wanted else 0
                searchProject(context)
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

    private fun searchProject(context: Context) {
        val tree = treeUri
        val folder = folderUri

        if (tree != null && folder != null) {
            FileReader.forEachFile(context, tree, folder, MAX_FOLDERS) { file ->
                if (NativeCore.partModelsWants(handle, file.name)) {
                    val data = FileReader.readOrNull(context, file.uri, MAX_FILE_BYTES)
                    if (data != null) NativeCore.partModelsAdd(handle, file.name, data)
                }
            }
        }
        NativeCore.partModelsSearchDone(handle)
    }

    private companion object {
        /** A project folder is small; a whole library below it is not searched to the end. */
        const val MAX_FOLDERS = 400
        const val MAX_FILE_BYTES = 128L * 1024L * 1024L
    }
}
