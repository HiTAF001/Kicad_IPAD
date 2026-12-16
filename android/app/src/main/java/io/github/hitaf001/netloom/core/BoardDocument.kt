// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import io.github.hitaf001.netloom.tr
import java.io.IOException
import java.util.concurrent.atomic.AtomicInteger

/**
 * Editable lossless KiCad board document (`kp_doc` in the core), counterpart of `App/BoardDocument.swift`.
 *
 * Keeps the original file text and writes unedited items back byte for byte, with undo/redo.
 * Not thread-safe on its own: `BoardViewModel` ensures edits, undo/redo and text serialization
 * run on the main thread while no rebuild is active, and background rebuilds only start once the
 * main thread is finished mutating it.
 */
class BoardDocument private constructor(handle: Long) : AutoCloseable {

    private val handleLock = Any()
    private var nativeHandle: Long = handle
    private var activeUsers: Int = 0
    private var releasePending: Boolean = false

    /** Shared by every [LoadedBoard] built from this document so rebuilds preserve the camera. */
    val lineage: Int = nextLineage.getAndIncrement()

    /** Borrows the native `kp_doc` handle safely while [block] runs; returns `null` if closed. */
    inline fun <T> withHandleOrNull(block: (Long) -> T): T? {
        val h = acquireHandle()
        if (h == 0L) return null
        return try {
            block(h)
        } finally {
            releaseHandle()
        }
    }

    @PublishedApi
    internal fun acquireHandle(): Long = synchronized(handleLock) {
        if (nativeHandle == 0L || releasePending) {
            0L
        } else {
            activeUsers++
            nativeHandle
        }
    }

    @PublishedApi
    internal fun releaseHandle() {
        val toFree = synchronized(handleLock) {
            activeUsers--
            if (activeUsers == 0 && releasePending && nativeHandle != 0L) {
                val h = nativeHandle
                nativeHandle = 0L
                h
            } else {
                0L
            }
        }
        if (toFree != 0L) {
            NativeCore.docFree(toFree)
        }
    }

    override fun close() {
        val toFree = synchronized(handleLock) {
            if (nativeHandle == 0L) {
                0L
            } else if (activeUsers == 0) {
                val h = nativeHandle
                nativeHandle = 0L
                releasePending = true
                h
            } else {
                releasePending = true
                0L
            }
        }
        if (toFree != 0L) {
            NativeCore.docFree(toFree)
        }
    }

    private fun flags(): Int = withHandleOrNull { NativeCore.docFlags(it) } ?: 0

    val isModified: Boolean get() = (flags() and FLAG_MODIFIED) != 0
    val canUndo: Boolean get() = (flags() and FLAG_CAN_UNDO) != 0
    val canRedo: Boolean get() = (flags() and FLAG_CAN_REDO) != 0

    val undoLabel: String
        get() = withHandleOrNull { h ->
            if ((NativeCore.docFlags(h) and FLAG_CAN_UNDO) == 0) "" else NativeCore.docLabels(h).getOrElse(0) { "" }
        }.orEmpty()

    val redoLabel: String
        get() = withHandleOrNull { h ->
            if ((NativeCore.docFlags(h) and FLAG_CAN_REDO) == 0) "" else NativeCore.docLabels(h).getOrElse(1) { "" }
        }.orEmpty()

    /** Snapshot of the document flags and undo/redo labels for the UI. */
    fun state(): DocumentState = withHandleOrNull { h ->
        val f = NativeCore.docFlags(h)
        val canU = (f and FLAG_CAN_UNDO) != 0
        val canR = (f and FLAG_CAN_REDO) != 0
        val labels = if (canU || canR) NativeCore.docLabels(h) else null
        DocumentState(
            modified = (f and FLAG_MODIFIED) != 0,
            canUndo = canU,
            canRedo = canR,
            undoLabel = if (canU) labels?.getOrElse(0) { "" }.orEmpty() else "",
            redoLabel = if (canR) labels?.getOrElse(1) { "" }.orEmpty() else "",
        )
    } ?: DocumentState()

    fun undo(): Boolean = withHandleOrNull { NativeCore.docUndo(it) } ?: false

    fun redo(): Boolean = withHandleOrNull { NativeCore.docRedo(it) } ?: false

    fun markSaved() {
        withHandleOrNull { NativeCore.docMarkSaved(it) }
    }

    /** Full file contents serialized to memory, ready to be written to an output stream. */
    fun text(): ByteArray = withHandleOrNull { NativeCore.docText(it) } ?: ByteArray(0)

    companion object {
        private const val FLAG_MODIFIED = 1
        private const val FLAG_CAN_UNDO = 2
        private const val FLAG_CAN_REDO = 4

        private val nextLineage = AtomicInteger(1)

        /** Opens `.kicad_pcb` bytes as an editable lossless document. Throws [NetloomException]. */
        fun create(data: ByteArray): BoardDocument {
            val handle = NativeCore.docCreate(data)
            return BoardDocument(handle)
        }

        /** Creates a new empty KiCad 10 board with [copperLayers] copper layers. Throws [NetloomException]. */
        fun createNew(copperLayers: Int): BoardDocument {
            val handle = NativeCore.docCreateNew(copperLayers)
            return BoardDocument(handle)
        }
    }
}

/** Snapshot of the document state shown by the UI, mirroring `DocumentState` in `App/BoardDocument.swift`. */
data class DocumentState(
    val modified: Boolean = false,
    val canUndo: Boolean = false,
    val canRedo: Boolean = false,
    val undoLabel: String = "",
    val redoLabel: String = "",
)

/** Thrown when a SAF document URI cannot be opened for writing so the caller can fall back to "Save as". */
class WriteAccessDeniedException(message: String, cause: Throwable? = null) : Exception(message, cause)

/** Writes serialized board bytes back through a Storage Access Framework URI using mode `"wt"`. */
object FileWriter {
    /** Returns true when the SAF URI grants write permission and advertises write support. */
    fun canWrite(context: Context, uri: Uri): Boolean {
        return try {
            DocumentFile.fromSingleUri(context, uri)?.canWrite() == true
        } catch (_: Exception) {
            false
        }
    }

    /**
     * Writes the complete in-memory [data] to [uri] using truncate-write mode (`"wt"`).
     * Throws [WriteAccessDeniedException] if the provider refuses write access, or [IOException]
     * if writing or flushing fails.
     */
    fun write(context: Context, uri: Uri, data: ByteArray) {
        if (data.isEmpty()) {
            throw IOException(context.tr("The file could not be written."))
        }
        val stream = try {
            context.contentResolver.openOutputStream(uri, "wt")
        } catch (e: SecurityException) {
            throw WriteAccessDeniedException(
                e.message?.takeIf { it.isNotBlank() } ?: context.tr("The file could not be written."),
                e,
            )
        } catch (e: UnsupportedOperationException) {
            throw WriteAccessDeniedException(
                e.message?.takeIf { it.isNotBlank() } ?: context.tr("The file could not be written."),
                e,
            )
        } ?: throw IOException(context.tr("The file could not be written."))

        stream.use { out ->
            out.write(data)
            out.flush()
        }
    }

    /**
     * Writes [files] (names relative to the folder, `/` between directories) below the picked folder
     * [treeUri] and returns where each one went. Nothing is overwritten: when one of the files is there
     * already, all of them go into a new folder [folderName] beside it.
     */
    fun writeToTree(context: Context, treeUri: Uri, files: List<NamedFile>, folderName: String): Map<String, Uri> {
        val failed = context.tr("The file could not be written.")
        val root = DocumentFile.fromTreeUri(context, treeUri) ?: throw IOException(failed)
        val paths = files.map { file -> file.name.split('/').filter { it.isNotEmpty() && it != "." && it != ".." } }
        if (files.isEmpty() || paths.any { it.isEmpty() } || files.any { it.data.isEmpty() }) {
            throw IOException(failed)
        }

        val taken = paths.any { path ->
            var at: DocumentFile? = root
            for (part in path) {
                at = at?.findFile(part)
            }
            at != null
        }
        val target = (if (taken) root.createDirectory(folderName) else root) ?: throw IOException(failed)

        val written = LinkedHashMap<String, Uri>(files.size)
        for ((i, file) in files.withIndex()) {
            var dir = target
            for (part in paths[i].dropLast(1)) {
                dir = dir.findFile(part)?.takeIf { it.isDirectory } ?: dir.createDirectory(part)
                    ?: throw IOException(failed)
            }
            val created = dir.createFile("application/octet-stream", paths[i].last()) ?: throw IOException(failed)
            write(context, created.uri, file.data)
            written[file.name] = created.uri
        }
        return written
    }
}
