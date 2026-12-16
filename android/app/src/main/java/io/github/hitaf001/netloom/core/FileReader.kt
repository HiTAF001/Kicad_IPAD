// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import androidx.documentfile.provider.DocumentFile
import io.github.hitaf001.netloom.tr
import java.io.ByteArrayOutputStream

/** Project files read from SAF along with the source URI of each file (for saving and watching). */
data class ProjectReadResult(
    val files: List<NamedFile>,
    val urisByName: Map<String, Uri>,
)

/**
 * Reads picked files and Storage Access Framework project folders, mirroring `FileReader` in
 * `App/BoardStore.swift` (up to 5 folder levels, skipping `-backups` and hidden folders, 512 MB cap).
 */
object FileReader {
    private const val SIZE_LIMIT_BYTES: Long = 512L * 1024L * 1024L
    private const val MAX_DEPTH: Int = 4
    private val PROJECT_EXTENSIONS = setOf("kicad_sch", "kicad_pcb", "kicad_pro", "kicad_dru", "brd", "sch")

    fun displayName(context: Context, uri: Uri): String {
        try {
            context.contentResolver.query(
                uri,
                arrayOf(OpenableColumns.DISPLAY_NAME),
                null,
                null,
                null,
            )?.use { cursor ->
                if (cursor.moveToFirst()) {
                    val idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    if (idx >= 0) {
                        val name = cursor.getString(idx)
                        if (!name.isNullOrBlank()) return name
                    }
                }
            }
        } catch (_: Exception) {
            // Fall back to URI segment.
        }
        val segment = uri.lastPathSegment.orEmpty()
        return segment.substringAfterLast('/').substringAfterLast(':').ifBlank { "board" }
    }

    /** Last modification time (ms since epoch) reported by the SAF provider, or `null` if unavailable. */
    fun lastModified(context: Context, uri: Uri): Long? {
        try {
            context.contentResolver.query(
                uri,
                arrayOf(DocumentsContract.Document.COLUMN_LAST_MODIFIED),
                null,
                null,
                null,
            )?.use { cursor ->
                if (cursor.moveToFirst()) {
                    val idx = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_LAST_MODIFIED)
                    if (idx >= 0 && !cursor.isNull(idx)) {
                        val ms = cursor.getLong(idx)
                        if (ms > 0L) return ms
                    }
                }
            }
        } catch (_: Exception) {
            // Provider may not expose metadata or permission may have lapsed.
        }
        return try {
            DocumentFile.fromSingleUri(context, uri)?.lastModified()?.takeIf { it > 0L }
        } catch (_: Exception) {
            null
        }
    }

    fun treeName(context: Context, treeUri: Uri): String {
        val doc = DocumentFile.fromTreeUri(context, treeUri)
        val name = doc?.name
        if (!name.isNullOrBlank()) return name
        return displayName(context, treeUri)
    }

    fun read(context: Context, uri: Uri): NamedFile {
        val name = displayName(context, uri)
        val data = readBytesCapped(context, uri, SIZE_LIMIT_BYTES)
        return NamedFile(name = name, data = data)
    }

    /**
     * Reads KiCad / Eagle project files from a SAF folder tree, named relative to the folder.
     * Returns `null` when no board or schematic is found inside.
     */
    fun readProjectTree(context: Context, treeUri: Uri): List<NamedFile>? =
        readProjectTreeWithUris(context, treeUri)?.files

    /**
     * Reads KiCad / Eagle project files from a SAF folder tree together with each file's SAF URI.
     * Returns `null` when no board or schematic is found inside.
     */
    fun readProjectTreeWithUris(context: Context, treeUri: Uri): ProjectReadResult? {
        val root = DocumentFile.fromTreeUri(context, treeUri)
            ?: throw NetloomException(context.tr("The folder could not be read."))
        val files = ArrayList<NamedFile>()
        val uris = LinkedHashMap<String, Uri>()
        val totalBytes = LongArray(1)

        fun walk(dir: DocumentFile, prefix: String, depth: Int) {
            if (depth > MAX_DEPTH) return
            val children = dir.listFiles()
            for (child in children) {
                val childName = child.name ?: continue
                if (child.isDirectory) {
                    if (childName.endsWith("-backups") || childName.startsWith('.')) continue
                    val nextPrefix = if (prefix.isEmpty()) childName else "$prefix/$childName"
                    walk(child, nextPrefix, depth + 1)
                } else if (child.isFile) {
                    if (childName.startsWith('.')) continue
                    if (ProjectFiles.pathExtension(childName) !in PROJECT_EXTENSIONS) continue
                    val remaining = SIZE_LIMIT_BYTES - totalBytes[0]
                    val data = readBytesCapped(context, child.uri, remaining)
                    totalBytes[0] += data.size.toLong()
                    if (totalBytes[0] > SIZE_LIMIT_BYTES) {
                        throw NetloomException(context.tr("The selected files are too large."))
                    }
                    val relName = if (prefix.isEmpty()) childName else "$prefix/$childName"
                    files.add(NamedFile(name = relName, data = data))
                    uris[relName] = child.uri
                }
            }
        }

        walk(root, "", 0)
        return if (containsDesign(files)) ProjectReadResult(files = files, urisByName = uris) else null
    }

    /**
     * Reads direct regular non-hidden files from a SAF folder tree (one level deep, for Gerber sets).
     */
    fun readAllTree(context: Context, treeUri: Uri): List<NamedFile> {
        val root = DocumentFile.fromTreeUri(context, treeUri)
            ?: throw NetloomException(context.tr("The folder could not be read."))
        val children = root.listFiles()
            .filter { it.isFile && !(it.name.orEmpty().startsWith('.')) }
            .sortedBy { it.name.orEmpty() }
        val files = ArrayList<NamedFile>(children.size)
        var total = 0L

        for (child in children) {
            val childName = child.name ?: continue
            val data = readBytesCapped(context, child.uri, SIZE_LIMIT_BYTES - total)
            total += data.size.toLong()
            if (total > SIZE_LIMIT_BYTES) {
                throw NetloomException(context.tr("The selected files are too large."))
            }
            files.add(NamedFile(name = childName, data = data))
        }

        if (files.isEmpty()) {
            throw NetloomException(context.tr("The folder is empty."))
        }
        return files
    }

    /**
     * Reads KiCad / Eagle project files among multiple picked file URIs.
     * Returns `null` when none of them is a board or schematic.
     */
    fun readProjectUris(context: Context, uris: List<Uri>): List<NamedFile>? =
        readProjectUrisWithUris(context, uris)?.files

    /**
     * Reads KiCad / Eagle project files among multiple picked file URIs together with each file's URI.
     * Returns `null` when none of them is a board or schematic.
     */
    fun readProjectUrisWithUris(context: Context, uris: List<Uri>): ProjectReadResult? {
        val files = ArrayList<NamedFile>()
        val uriMap = LinkedHashMap<String, Uri>()
        var total = 0L

        for (uri in uris) {
            val name = displayName(context, uri)
            if (ProjectFiles.pathExtension(name) !in PROJECT_EXTENSIONS) continue
            val data = readBytesCapped(context, uri, SIZE_LIMIT_BYTES - total)
            total += data.size.toLong()
            if (total > SIZE_LIMIT_BYTES) {
                throw NetloomException(context.tr("The selected files are too large."))
            }
            files.add(NamedFile(name = name, data = data))
            uriMap[name] = uri
        }

        return if (containsDesign(files)) ProjectReadResult(files = files, urisByName = uriMap) else null
    }

    /** Reads all picked file URIs (for Gerber / drill / ZIP sets). */
    fun readAllUris(context: Context, uris: List<Uri>): List<NamedFile> {
        val files = ArrayList<NamedFile>(uris.size)
        var total = 0L

        for (uri in uris) {
            val name = displayName(context, uri)
            val data = readBytesCapped(context, uri, SIZE_LIMIT_BYTES - total)
            total += data.size.toLong()
            if (total > SIZE_LIMIT_BYTES) {
                throw NetloomException(context.tr("The selected files are too large."))
            }
            files.add(NamedFile(name = name, data = data))
        }

        if (files.isEmpty()) {
            throw NetloomException(context.tr("The folder is empty."))
        }
        return files
    }

    private fun containsDesign(files: List<NamedFile>): Boolean {
        return files.any {
            val ext = ProjectFiles.pathExtension(it.name)
            ext == "kicad_sch" || ext == "kicad_pcb"
        } || files.any {
            LoadedBoard.eagleKind(it.data) != EagleKind.NONE
        }
    }

    private fun readBytesCapped(context: Context, uri: Uri, maxBytes: Long): ByteArray {
        val stream = try {
            context.contentResolver.openInputStream(uri)
        } catch (_: Exception) {
            null
        } ?: throw NetloomException(context.tr("The file could not be read."))

        return stream.use { input ->
            val out = ByteArrayOutputStream()
            val buffer = ByteArray(16 * 1024)
            var total = 0L
            while (true) {
                val read = input.read(buffer)
                if (read < 0) break
                total += read.toLong()
                if (total > maxBytes) {
                    throw NetloomException(context.tr("The selected files are too large."))
                }
                out.write(buffer, 0, read)
            }
            out.toByteArray()
        }
    }
}
