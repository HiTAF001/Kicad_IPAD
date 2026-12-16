// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.debug

import android.content.Context
import android.database.Cursor
import android.database.MatrixCursor
import android.net.Uri
import android.os.CancellationSignal
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import android.provider.DocumentsContract.Root
import android.provider.DocumentsProvider
import android.system.ErrnoException
import android.system.Os
import android.system.OsConstants
import java.io.File
import java.io.FileNotFoundException
import java.io.FileOutputStream
import java.io.IOException
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.atomic.AtomicReference

/**
 * Debug-only [DocumentsProvider] backed by a folder inside private app storage for CI save checks.
 *
 * Exposes no roots to the system file picker ([queryRoots] returns an empty cursor) and supports
 * injecting a one-shot write failure after N written bytes via [setFailAfterBytes].
 */
class TestDocumentsProvider : DocumentsProvider() {

    override fun onCreate(): Boolean {
        val ctx = context ?: return false
        val dir = rootDir(ctx)
        if (!dir.exists()) {
            dir.mkdirs()
        }
        return true
    }

    override fun queryRoots(projection: Array<out String>?): Cursor =
        MatrixCursor(projection ?: DEFAULT_ROOT_PROJECTION)

    override fun queryDocument(documentId: String, projection: Array<out String>?): Cursor {
        awaitPendingFault()
        val file = resolveExistingFile(documentId)
        val cursor = MatrixCursor(projection ?: DEFAULT_DOCUMENT_PROJECTION)
        includeFile(cursor, documentId, file)
        return cursor
    }

    override fun queryChildDocuments(
        parentDocumentId: String,
        projection: Array<out String>?,
        sortOrder: String?,
    ): Cursor {
        awaitPendingFault()
        val parent = resolveExistingFile(parentDocumentId)
        if (!parent.isDirectory) {
            throw FileNotFoundException("Not a directory: $parentDocumentId")
        }
        val cursor = MatrixCursor(projection ?: DEFAULT_DOCUMENT_PROJECTION)
        val children = parent.listFiles()?.sortedBy { it.name }.orEmpty()
        for (child in children) {
            includeFile(cursor, childDocId(parentDocumentId, child.name), child)
        }
        return cursor
    }

    override fun isChildDocument(parentDocumentId: String, documentId: String): Boolean {
        return try {
            val parentPath = resolvePath(parentDocumentId).canonicalPath
            val childPath = resolvePath(documentId).canonicalPath
            childPath == parentPath || childPath.startsWith("$parentPath${File.separator}")
        } catch (_: Exception) {
            false
        }
    }

    override fun createDocument(
        parentDocumentId: String,
        mimeType: String,
        displayName: String,
    ): String {
        awaitPendingFault()
        val parent = resolveExistingFile(parentDocumentId)
        if (!parent.isDirectory) {
            throw FileNotFoundException("Parent is not a directory: $parentDocumentId")
        }
        if (displayName.isBlank() || displayName == "." || displayName == ".." ||
            displayName.contains('/') || displayName.contains('\\')
        ) {
            throw FileNotFoundException("Invalid display name: $displayName")
        }
        val target = File(parent, displayName)
        val parentCanonical = parent.canonicalPath
        val targetCanonical = target.canonicalPath
        if (!targetCanonical.startsWith("$parentCanonical${File.separator}")) {
            throw FileNotFoundException("Target escapes parent directory: $displayName")
        }
        val created = if (mimeType == Document.MIME_TYPE_DIR) {
            target.isDirectory || target.mkdir()
        } else {
            target.isFile || target.createNewFile()
        }
        if (!created) {
            throw FileNotFoundException("Could not create document: $displayName")
        }
        return childDocId(parentDocumentId, target.name)
    }

    override fun openDocument(
        documentId: String,
        mode: String,
        signal: CancellationSignal?,
    ): ParcelFileDescriptor {
        awaitPendingFault()
        val file = resolveExistingFile(documentId)
        if (file.isDirectory) {
            throw FileNotFoundException("Cannot open directory: $documentId")
        }
        if (mode.contains('w')) {
            val limit = failAfterBytes.getAndSet(-1L)
            if (limit >= 0L) {
                return openFailingWritePipe(file, mode, limit)
            }
        }
        val accessMode = ParcelFileDescriptor.parseMode(mode)
        return ParcelFileDescriptor.open(file, accessMode)
    }

    private fun openFailingWritePipe(
        file: File,
        mode: String,
        limit: Long,
    ): ParcelFileDescriptor {
        if (mode.contains('t')) {
            try {
                FileOutputStream(file, false).close()
            } catch (e: IOException) {
                throw FileNotFoundException(e.message)
            }
        }
        val latch = CountDownLatch(1)
        activeFaultLatch.set(latch)
        val pipe = try {
            ParcelFileDescriptor.createReliablePipe()
        } catch (e: IOException) {
            latch.countDown()
            throw FileNotFoundException(e.message)
        }
        val readEnd = pipe[0]
        val writeEnd = pipe[1]
        val worker = Thread(
            {
                var hitLimit = false
                try {
                    var remaining = limit
                    val buf = ByteArray(4096)
                    FileOutputStream(file, false).use { out ->
                        while (remaining > 0L) {
                            val want = minOf(buf.size.toLong(), remaining).toInt()
                            val n = try {
                                Os.read(readEnd.fileDescriptor, buf, 0, want)
                            } catch (e: ErrnoException) {
                                if (e.errno == OsConstants.EINTR) continue
                                throw IOException(e)
                            }
                            if (n <= 0) break
                            out.write(buf, 0, n)
                            remaining -= n.toLong()
                        }
                        out.flush()
                    }
                    if (remaining == 0L) {
                        hitLimit = true
                    }
                } catch (_: IOException) {
                    hitLimit = true
                } finally {
                    try {
                        if (hitLimit) {
                            readEnd.closeWithError("Simulated write failure after $limit bytes")
                        } else {
                            readEnd.close()
                        }
                    } catch (_: IOException) {
                        // Best effort close.
                    }
                    latch.countDown()
                }
            },
            "TestDocumentsProviderFault",
        )
        worker.isDaemon = true
        worker.start()
        return writeEnd
    }

    private fun includeFile(cursor: MatrixCursor, docId: String, file: File) {
        val isDir = file.isDirectory
        val mime = when {
            isDir -> Document.MIME_TYPE_DIR
            file.name.endsWith(".txt", ignoreCase = true) -> "text/plain"
            else -> "application/octet-stream"
        }
        val flags = if (isDir) {
            Document.FLAG_DIR_SUPPORTS_CREATE
        } else {
            Document.FLAG_SUPPORTS_WRITE or Document.FLAG_SUPPORTS_DELETE
        }
        val displayName = if (docId == ROOT_DOC_ID) FOLDER_NAME else file.name
        val size = if (isDir) 0L else file.length()
        cursor.newRow()
            .add(Document.COLUMN_DOCUMENT_ID, docId)
            .add(Document.COLUMN_DISPLAY_NAME, displayName)
            .add(Document.COLUMN_MIME_TYPE, mime)
            .add(Document.COLUMN_LAST_MODIFIED, file.lastModified())
            .add(Document.COLUMN_FLAGS, flags)
            .add(Document.COLUMN_SIZE, size)
    }

    private fun resolveExistingFile(documentId: String): File {
        val file = resolvePath(documentId)
        if (!file.exists()) {
            throw FileNotFoundException("Document not found: $documentId")
        }
        return file
    }

    private fun resolvePath(documentId: String): File {
        val ctx = context ?: throw FileNotFoundException("Provider context unavailable")
        val base = rootDir(ctx).canonicalFile
        if (documentId == ROOT_DOC_ID) {
            if (!base.exists()) {
                base.mkdirs()
            }
            return base
        }
        val prefix = "$ROOT_DOC_ID/"
        if (!documentId.startsWith(prefix)) {
            throw FileNotFoundException("Unknown document id: $documentId")
        }
        val rel = documentId.removePrefix(prefix)
        val segments = rel.split('/')
        if (segments.isEmpty() || segments.any { it.isEmpty() || it == "." || it == ".." || it.contains('\\') }) {
            throw FileNotFoundException("Invalid document id: $documentId")
        }
        val target = File(base, rel).canonicalFile
        if (target.path != base.path && !target.path.startsWith("${base.path}${File.separator}")) {
            throw FileNotFoundException("Document escapes root: $documentId")
        }
        return target
    }

    private fun childDocId(parentDocId: String, name: String): String = "$parentDocId/$name"

    companion object {
        const val ROOT_DOC_ID = "root"
        const val FOLDER_NAME = "save_check_docs"

        private val failAfterBytes = AtomicLong(-1L)
        private val activeFaultLatch = AtomicReference<CountDownLatch?>(null)

        private val DEFAULT_ROOT_PROJECTION = arrayOf(
            Root.COLUMN_ROOT_ID,
            Root.COLUMN_FLAGS,
            Root.COLUMN_TITLE,
            Root.COLUMN_DOCUMENT_ID,
            Root.COLUMN_MIME_TYPES,
        )

        private val DEFAULT_DOCUMENT_PROJECTION = arrayOf(
            Document.COLUMN_DOCUMENT_ID,
            Document.COLUMN_DISPLAY_NAME,
            Document.COLUMN_MIME_TYPE,
            Document.COLUMN_LAST_MODIFIED,
            Document.COLUMN_FLAGS,
            Document.COLUMN_SIZE,
        )

        fun authority(context: Context): String = "${context.packageName}.testdocs"

        fun rootDir(context: Context): File = File(context.filesDir, FOLDER_NAME)

        fun treeUri(context: Context): Uri =
            DocumentsContract.buildTreeDocumentUri(authority(context), ROOT_DOC_ID)

        /** Arms a one-shot write failure after [limit] bytes (negative disables). */
        fun setFailAfterBytes(limit: Long) {
            failAfterBytes.set(limit)
        }

        fun clearFailAfterBytes() {
            failAfterBytes.set(-1L)
        }

        fun awaitPendingFault() {
            activeFaultLatch.get()?.await(5L, TimeUnit.SECONDS)
        }
    }
}
