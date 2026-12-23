// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import androidx.documentfile.provider.DocumentFile
import io.github.hitaf001.netloom.tr
import java.io.ByteArrayInputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong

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

    /** Edits of an earlier session (Recovery.kt). */
    fun markUnsaved() {
        withHandleOrNull { NativeCore.docMarkUnsaved(it) }
    }

    /** Full file contents serialized to memory, ready to be written to an output stream. */
    fun text(): ByteArray = try {
        withHandleOrNull { NativeCore.docText(it) } ?: ByteArray(0)
    } catch (_: OutOfMemoryError) {
        ByteArray(0) // for the callers the same as a document that cannot be read just now
    }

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

/** Minimal document I/O contract used by [FileWriter.safeOverwrite] so its step order can be unit tested. */
internal interface DocumentIO {
    /** The file as it is now, null when it cannot be read. */
    fun openExisting(): InputStream?
    fun write(data: ByteArray)

    /** Whether the file, read again, has exactly these bytes. */
    fun holds(data: ByteArray): Boolean
    fun restore(previous: InputStream)
}

/** Persists the pre-overwrite bytes of a file in private storage. */
internal interface BackupSink {
    /** The copy that was made; null when that failed or there was nothing to copy. */
    fun save(fileName: String, previous: InputStream): File?
}

/** Localized messages used by [FileWriter.safeOverwrite]. */
internal data class SafeWriteMessages(
    val writeFailed: String,
    val verifyFailed: String,
    val restoreFailedWithBackup: String,
    val restoreFailedNoBackup: String,
)

/**
 * Keeps the newest [MAX_BACKUPS] pre-overwrite snapshots in `filesDir/backup` with timestamped names.
 */
internal object BackupStorage {
    private const val MAX_BACKUPS = 10
    private const val MAX_NAME_LENGTH = 120
    private const val COPY_BUFFER_BYTES = 64 * 1024
    private val lock = Any()
    private val sequence = AtomicLong(0L)

    fun dir(context: Context): File = File(context.filesDir, "backup")

    fun saveToDir(
        backupDir: File,
        fileName: String,
        previous: InputStream,
        nowMs: Long = System.currentTimeMillis(),
    ): File? {
        synchronized(lock) {
            if (!backupDir.exists() && !backupDir.mkdirs() && !backupDir.isDirectory) {
                return null
            }
            val timestamp = SimpleDateFormat("yyyyMMdd-HHmmss-SSS", Locale.US).format(Date(nowMs))
            val safeName = sanitizeName(fileName)
            val seq = sequence.getAndIncrement()
            val target = File(backupDir, "${timestamp}-${String.format(Locale.US, "%06d", seq)}_${safeName}")
            val tmp = File(backupDir, ".tmp-${System.nanoTime()}")
            try {
                val size = tmp.outputStream().use { previous.copyTo(it, COPY_BUFFER_BYTES) }
                if (size == 0L || !tmp.renameTo(target)) {
                    tmp.delete()
                    return null
                }
            } catch (_: Exception) {
                tmp.delete()
                return null
            }
            prune(backupDir, keep = target)
            return target
        }
    }

    /** [keep] is still needed, even when the clock was set back and its name sorts as an old one. */
    private fun prune(backupDir: File, keep: File) {
        val files = backupDir.listFiles { f -> f.isFile && !f.name.startsWith(".") } ?: return
        if (files.size <= MAX_BACKUPS) return
        files.sortWith(
            compareByDescending<File> { it == keep }.thenByDescending { it.name }.thenByDescending { it.lastModified() },
        )
        for (i in MAX_BACKUPS until files.size) {
            files[i].delete()
        }
    }

    internal fun sanitizeName(fileName: String): String {
        val base = fileName.substringAfterLast('/').substringAfterLast('\\')
        val cleaned = buildString(base.length) {
            for (ch in base) {
                append(if (ch.isLetterOrDigit() || ch == '.' || ch == '_' || ch == '-') ch else '_')
            }
        }.replace("..", "_").trimStart('.')
        val nonEmpty = cleaned.ifBlank { "file" }
        return if (nonEmpty.length > MAX_NAME_LENGTH) nonEmpty.take(MAX_NAME_LENGTH) else nonEmpty
    }
}

/**
 * Writes serialized files back through a Storage Access Framework URI using safe overwrite:
 * back up existing bytes, write with `"wt"`, verify by reading back once, and restore the previous
 * bytes if writing or verification fails.
 *
 * A board can have 90 MB and an app's heap 256 MB: next to the new text no second copy of the file is
 * held in memory. The old one goes to the backup piece by piece, and is compared and restored that way.
 */
object FileWriter {
    private const val CHUNK_BYTES = 64 * 1024

    /** Returns true when the SAF URI grants write permission and advertises write support. */
    fun canWrite(context: Context, uri: Uri): Boolean {
        if (SafTree.isLocal(uri)) return uri.path?.let { File(it).canWrite() } == true
        return try {
            DocumentFile.fromSingleUri(context, uri)?.canWrite() == true
        } catch (_: Exception) {
            false
        }
    }

    /**
     * Safely writes the complete in-memory [data] to [uri] using truncate-write mode (`"wt"`).
     * Existing bytes are backed up to `filesDir/backup` before overwriting, verified by reading
     * back once after writing, and restored if writing or verification fails.
     *
     * Throws [WriteAccessDeniedException] if the provider refuses write access, or [IOException]
     * if writing, flushing or verification fails.
     */
    fun write(context: Context, uri: Uri, data: ByteArray, allowEmpty: Boolean = false) {
        val messages = SafeWriteMessages(
            writeFailed = context.tr("The file could not be written."),
            verifyFailed = context.tr("The saved file did not match what was written."),
            restoreFailedWithBackup = context.tr("The previous file could not be restored either. A backup copy is kept in the app."),
            restoreFailedNoBackup = context.tr("The previous file could not be restored either."),
        )
        val fileName = try {
            FileReader.displayName(context, uri)
        } catch (_: Exception) {
            "file"
        }
        val io = ContentResolverDocumentIO(context, uri, messages.writeFailed)
        val backup = object : BackupSink {
            override fun save(fileName: String, previous: InputStream): File? =
                BackupStorage.saveToDir(BackupStorage.dir(context), fileName, previous)
        }
        try {
            safeOverwrite(
                data = data,
                fileName = fileName,
                io = io,
                backup = backup,
                messages = messages,
                allowEmpty = allowEmpty,
            )
        } catch (e: OutOfMemoryError) {
            throw IOException(context.tr("Out of memory."), e)
        }
    }

    internal fun safeOverwrite(
        data: ByteArray,
        fileName: String,
        io: DocumentIO,
        backup: BackupSink,
        messages: SafeWriteMessages,
        allowEmpty: Boolean = false,
    ) {
        if (!allowEmpty && data.isEmpty()) {
            throw IOException(messages.writeFailed)
        }

        val previous = keepPrevious(io, backup, fileName)

        try {
            io.write(data)
        } catch (e: WriteAccessDeniedException) {
            throw e
        } catch (e: Exception) {
            throw handleWriteFailure(io, previous, e, messages)
        }

        val differs = try {
            !io.holds(data)
        } catch (_: Exception) {
            false // it cannot be read just now, which says nothing about what was written
        }

        if (differs) {
            throw handleWriteFailure(io, previous, IOException(messages.verifyFailed), messages)
        }
    }

    /** What the file held before: the backup, or the bytes themselves when there is no backup. */
    private class Previous(val backup: File?, private val bytes: ByteArray?) {
        fun open(): InputStream = backup?.inputStream() ?: ByteArrayInputStream(bytes ?: ByteArray(0))
    }

    /** Null when the file cannot be read. */
    private fun keepPrevious(io: DocumentIO, backup: BackupSink, fileName: String): Previous? {
        val copy = try {
            val existing = io.openExisting() ?: return null
            existing.use { backup.save(fileName, it) }
        } catch (_: Exception) {
            null
        }
        if (copy != null) return Previous(copy, null)

        return try {
            io.openExisting()?.use { readWhole(it) }?.let { Previous(null, it) }
        } catch (_: Exception) {
            null
        } catch (_: OutOfMemoryError) {
            null
        }
    }

    /** Whether [input] gives exactly the bytes of [data]. */
    internal fun sameContent(input: InputStream, data: ByteArray): Boolean {
        val buffer = ByteArray(CHUNK_BYTES)
        var at = 0
        while (true) {
            val n = input.read(buffer)
            if (n < 0) return at == data.size
            if (n > data.size - at) return false
            for (i in 0 until n) {
                if (buffer[i] != data[at + i]) return false
            }
            at += n
        }
    }

    private fun handleWriteFailure(
        io: DocumentIO,
        previous: Previous?,
        failure: Exception,
        messages: SafeWriteMessages,
    ): IOException {
        val base = failure.message?.takeIf { it.isNotBlank() } ?: messages.writeFailed
        if (previous == null) {
            return if (failure is IOException && !failure.message.isNullOrBlank()) {
                failure
            } else {
                IOException(base, failure)
            }
        }
        return try {
            previous.open().use { io.restore(it) }
            if (failure is IOException && !failure.message.isNullOrBlank()) {
                failure
            } else {
                IOException(base, failure)
            }
        } catch (restoreError: Exception) {
            val suffix = if (previous.backup != null) messages.restoreFailedWithBackup else messages.restoreFailedNoBackup
            IOException("$base $suffix", failure).apply {
                addSuppressed(restoreError)
            }
        }
    }

    private class ContentResolverDocumentIO(
        private val context: Context,
        private val uri: Uri,
        private val writeFailed: String,
    ) : DocumentIO {
        override fun openExisting(): InputStream? = context.contentResolver.openInputStream(uri)

        override fun write(data: ByteArray) {
            writeRaw(ByteArrayInputStream(data))
        }

        override fun holds(data: ByteArray): Boolean {
            val stream = context.contentResolver.openInputStream(uri) ?: throw IOException(writeFailed)
            return stream.use { sameContent(it, data) }
        }

        override fun restore(previous: InputStream) {
            writeRaw(previous)
        }

        private fun writeRaw(content: InputStream) {
            val stream = try {
                context.contentResolver.openOutputStream(uri, "wt")
            } catch (e: SecurityException) {
                throw WriteAccessDeniedException(
                    e.message?.takeIf { it.isNotBlank() } ?: writeFailed,
                    e,
                )
            } catch (e: UnsupportedOperationException) {
                throw WriteAccessDeniedException(
                    e.message?.takeIf { it.isNotBlank() } ?: writeFailed,
                    e,
                )
            } ?: throw IOException(writeFailed)

            stream.use { out ->
                content.copyTo(out, CHUNK_BYTES)
                out.flush()
            }
        }
    }

    /** The directory of the file [name] (`/` between directories) below [folder], a document of [treeUri]. */
    private fun directoryOf(context: Context, treeUri: Uri, folder: Uri, name: String): Uri? {
        var dir = folder
        for (part in name.split('/').dropLast(1)) {
            if (part.isEmpty() || part == ".") continue
            if (part == "..") return null
            dir = SafTree.children(context, treeUri, dir).firstOrNull { it.isFolder && it.name == part }?.uri ?: return null
        }
        return dir
    }

    /** The file [name] (`/` between directories) in a project folder, null when there is none. */
    fun find(context: Context, treeUri: Uri, folder: Uri, name: String): Uri? {
        val dir = directoryOf(context, treeUri, folder, name) ?: return null
        val last = name.substringAfterLast('/')
        return SafTree.children(context, treeUri, dir).firstOrNull { !it.isFolder && it.name.equals(last, ignoreCase = true) }?.uri
    }

    /** A new, empty file [name] in a project folder, where [find] has none; its directory is there. */
    fun create(context: Context, treeUri: Uri, folder: Uri, name: String): Uri {
        val failed = context.tr("The file could not be written.")
        val dir = directoryOf(context, treeUri, folder, name) ?: throw IOException(failed)
        val last = name.substringAfterLast('/')

        if (SafTree.isLocal(dir)) {
            val file = File(dir.path ?: throw IOException(failed), last)
            file.createNewFile()
            return Uri.fromFile(file)
        }
        return try {
            DocumentsContract.createDocument(context.contentResolver, dir, "application/octet-stream", last)
        } catch (e: SecurityException) {
            throw WriteAccessDeniedException(failed, e)
        } catch (e: UnsupportedOperationException) {
            throw WriteAccessDeniedException(failed, e)
        } ?: throw IOException(failed)
    }

    /**
     * Writes [files] (names relative to the folder, `/` between directories) below the picked folder
     * [treeUri] and returns where each one went. Nothing is overwritten: when one of the files is there
     * already, all of them go into a new folder [folderName] beside it; with [ownFolder] always.
     */
    fun writeToTree(
        context: Context,
        treeUri: Uri,
        files: List<NamedFile>,
        folderName: String,
        ownFolder: Boolean = false,
    ): Map<String, Uri> {
        val failed = context.tr("The file could not be written.")
        val root = DocumentFile.fromTreeUri(context, treeUri) ?: throw IOException(failed)
        val paths = files.map { file -> file.name.split('/').filter { it.isNotEmpty() && it != "." && it != ".." } }
        // a whole project may have empty files, a schematic of the app's own making has none
        if (files.isEmpty() || paths.any { it.isEmpty() } || (!ownFolder && files.any { it.data.isEmpty() })) {
            throw IOException(failed)
        }

        val taken = ownFolder || paths.any { path ->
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
            write(context, created.uri, file.data, allowEmpty = ownFolder)
            written[file.name] = created.uri
        }
        return written
    }
}
