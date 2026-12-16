// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.net.Uri
import android.os.Build
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document

/** One file or folder below a folder the user picked. */
data class SafEntry(
    val uri: Uri,
    val name: String,
    val isFolder: Boolean,
    /** Last change in milliseconds, 0 when the storage does not say. */
    val lastModified: Long,
    /** True when the provider marks the document as not completely present locally. */
    val isPartial: Boolean = false,
)

/**
 * Lists folders of the Storage Access Framework with one query per folder. `DocumentFile` asks the
 * storage once more for every name, which takes minutes in a KiCad library folder.
 */
object SafTree {

    private val COLUMNS = arrayOf(
        Document.COLUMN_DOCUMENT_ID,
        Document.COLUMN_DISPLAY_NAME,
        Document.COLUMN_MIME_TYPE,
        Document.COLUMN_LAST_MODIFIED,
        Document.COLUMN_FLAGS,
    )

    /** The document of the picked folder itself. */
    fun root(treeUri: Uri): Uri =
        DocumentsContract.buildDocumentUriUsingTree(treeUri, DocumentsContract.getTreeDocumentId(treeUri))

    /** What is directly in [folder], a document below [treeUri]; hidden files are left out. Throws on no access. */
    fun children(context: Context, treeUri: Uri, folder: Uri): List<SafEntry> {
        val query = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, DocumentsContract.getDocumentId(folder))
        val out = ArrayList<SafEntry>()
        context.contentResolver.query(query, COLUMNS, null, null, null)?.use { c ->
            while (c.moveToNext()) {
                val id = c.getString(0) ?: continue
                val name = c.getString(1) ?: continue
                if (name.startsWith('.')) continue
                val flags = if (c.isNull(4)) 0 else c.getInt(4)
                val partial = Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q &&
                    (flags and Document.FLAG_PARTIAL) != 0
                out += SafEntry(
                    uri = DocumentsContract.buildDocumentUriUsingTree(treeUri, id),
                    name = name,
                    isFolder = c.getString(2) == Document.MIME_TYPE_DIR,
                    lastModified = if (c.isNull(3)) 0L else c.getLong(3),
                    isPartial = partial,
                )
            }
        }
        return out
    }

    /** Display name of one document, or null when it cannot be read. */
    fun name(context: Context, document: Uri): String? = try {
        context.contentResolver.query(document, arrayOf(Document.COLUMN_DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) c.getString(0) else null
        }
    } catch (_: Exception) {
        null
    }
}
