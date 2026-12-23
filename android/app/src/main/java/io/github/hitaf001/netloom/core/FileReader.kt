// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import androidx.documentfile.provider.DocumentFile
import io.github.hitaf001.netloom.tr
import java.io.File
import java.io.IOException
import java.io.InputStream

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
    private val PROJECT_EXTENSIONS = setOf("kicad_sch", "kicad_pcb", "kicad_pro", "kicad_dru", "kicad_wks", "brd", "sch")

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
        if (SafTree.isLocal(uri)) return uri.path?.let { File(it).lastModified() }?.takeIf { it > 0L }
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
        val safName = try {
            SafTree.name(context, SafTree.root(treeUri))
        } catch (_: Exception) {
            null
        }
        if (!safName.isNullOrBlank()) return safName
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
        val root = try {
            SafTree.root(treeUri)
        } catch (_: Exception) {
            throw NetloomException(context.tr("The folder could not be read."))
        }
        return readProjectFolderWithUris(context, treeUri, root)
    }

    /**
     * Reads KiCad / Eagle project files from a folder [folderDocUri] inside a SAF tree [treeUri]
     * using [SafTree] (one query per folder). Returns `null` when no board or schematic is found.
     */
    fun readProjectFolderWithUris(context: Context, treeUri: Uri, folderDocUri: Uri): ProjectReadResult? {
        val files = ArrayList<NamedFile>()
        val uris = LinkedHashMap<String, Uri>()
        val totalBytes = LongArray(1)

        fun walk(dir: Uri, prefix: String, depth: Int) {
            if (depth > MAX_DEPTH) return
            val children = try {
                SafTree.children(context, treeUri, dir)
            } catch (_: SecurityException) {
                if (depth == 0) {
                    throw NetloomException(
                        context.tr(
                            "The folder cannot be reached. It may have been moved, renamed or deleted, or its storage app may be signed out.",
                        ),
                    )
                }
                return
            } catch (_: Exception) {
                if (depth == 0) {
                    throw NetloomException(context.tr("The folder could not be read."))
                }
                return
            }
            for (child in children) {
                if (child.isFolder) {
                    if (child.name.endsWith("-backups") || child.name.startsWith('.')) continue
                    val nextPrefix = if (prefix.isEmpty()) child.name else "$prefix/${child.name}"
                    walk(child.uri, nextPrefix, depth + 1)
                } else {
                    if (child.name.startsWith('.')) continue
                    if (ProjectFiles.pathExtension(child.name) !in PROJECT_EXTENSIONS) continue
                    val remaining = SIZE_LIMIT_BYTES - totalBytes[0]
                    val data = readBytesCapped(context, child.uri, remaining)
                    totalBytes[0] += data.size.toLong()
                    if (totalBytes[0] > SIZE_LIMIT_BYTES) {
                        throw NetloomException(context.tr("The selected files are too large."))
                    }
                    val relName = if (prefix.isEmpty()) child.name else "$prefix/${child.name}"
                    files.add(NamedFile(name = relName, data = data))
                    uris[relName] = child.uri
                }
            }
        }

        walk(folderDocUri, "", 0)
        return if (containsDesign(files)) ProjectReadResult(files = files, urisByName = uris) else null
    }

    /**
     * Calls [action] for every file below [folderDocUri], the folder's own files first, in at most
     * [maxFolders] folders. What cannot be listed is left out.
     */
    fun forEachFile(context: Context, treeUri: Uri, folderDocUri: Uri, maxFolders: Int, action: (SafEntry) -> Unit) {
        val folders = ArrayDeque(listOf(folderDocUri))
        var listed = 0

        while (folders.isNotEmpty() && listed < maxFolders) {
            listed += 1
            val children = try {
                SafTree.children(context, treeUri, folders.removeFirst())
            } catch (_: Exception) {
                continue
            }
            for (child in children) {
                if (!child.isFolder) {
                    action(child)
                } else if (!child.name.endsWith("-backups")) {
                    folders.addLast(child.uri)
                }
            }
        }
    }

    /** The bytes of a file, or null when it cannot be read or has more than [maxBytes]. */
    fun readOrNull(context: Context, uri: Uri, maxBytes: Long): ByteArray? = try {
        readBytesCapped(context, uri, maxBytes)
    } catch (_: Exception) {
        null
    }

    /**
     * Reads direct regular non-hidden files from a folder [folderDocUri] inside a SAF tree
     * [treeUri] (one level deep, for Gerber sets).
     */
    fun readAllFolder(context: Context, treeUri: Uri, folderDocUri: Uri): List<NamedFile> {
        val rawChildren = try {
            SafTree.children(context, treeUri, folderDocUri)
        } catch (_: SecurityException) {
            throw NetloomException(
                context.tr(
                    "The folder cannot be reached. It may have been moved, renamed or deleted, or its storage app may be signed out.",
                ),
            )
        } catch (_: Exception) {
            throw NetloomException(context.tr("The folder could not be read."))
        }
        val children = rawChildren
            .filter { !it.isFolder && !it.name.startsWith('.') }
            .sortedBy { it.name }
        val files = ArrayList<NamedFile>(children.size)
        var total = 0L

        for (child in children) {
            val data = readBytesCapped(context, child.uri, SIZE_LIMIT_BYTES - total)
            total += data.size.toLong()
            if (total > SIZE_LIMIT_BYTES) {
                throw NetloomException(context.tr("The selected files are too large."))
            }
            files.add(NamedFile(name = child.name, data = data))
        }

        if (files.isEmpty()) {
            throw NetloomException(context.tr("The folder is empty."))
        }
        return files
    }

    /**
     * Reads KiCad / Eagle project files from a local directory on disk (used by demo locations).
     * Returns `null` when no board or schematic is found inside.
     */
    fun readLocalProjectDir(context: Context, dir: File): List<NamedFile>? {
        if (!dir.isDirectory) {
            throw NetloomException(context.tr("The folder could not be read."))
        }
        val files = ArrayList<NamedFile>()
        var totalBytes = 0L

        fun walk(current: File, prefix: String, depth: Int) {
            if (depth > MAX_DEPTH) return
            val children = current.listFiles() ?: return
            for (child in children) {
                val childName = child.name
                if (childName.startsWith('.')) continue
                if (child.isDirectory) {
                    if (childName.endsWith("-backups")) continue
                    val nextPrefix = if (prefix.isEmpty()) childName else "$prefix/$childName"
                    walk(child, nextPrefix, depth + 1)
                } else if (child.isFile) {
                    if (ProjectFiles.pathExtension(childName) !in PROJECT_EXTENSIONS) continue
                    val size = child.length()
                    if (size > SIZE_LIMIT_BYTES - totalBytes) {
                        throw NetloomException(context.tr("The selected files are too large."))
                    }
                    val data = try {
                        child.readBytes()
                    } catch (_: Exception) {
                        throw NetloomException(context.tr("The file could not be read."))
                    }
                    totalBytes += data.size.toLong()
                    if (totalBytes > SIZE_LIMIT_BYTES) {
                        throw NetloomException(context.tr("The selected files are too large."))
                    }
                    val relName = if (prefix.isEmpty()) childName else "$prefix/$childName"
                    files.add(NamedFile(name = relName, data = data))
                }
            }
        }

        walk(dir, "", 0)
        return if (containsDesign(files)) files else null
    }

    /**
     * Reads direct regular non-hidden files from a SAF folder tree (one level deep, for Gerber sets).
     */
    fun readAllTree(context: Context, treeUri: Uri): List<NamedFile> {
        val root = try {
            SafTree.root(treeUri)
        } catch (_: Exception) {
            throw NetloomException(context.tr("The folder could not be read."))
        }
        return readAllFolder(context, treeUri, root)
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

        return stream.use { readWhole(it, maxBytes) }
            ?: throw NetloomException(context.tr("The selected files are too large."))
    }
}

/**
 * All bytes of [input], null when there are more than [maxBytes].
 *
 * A growing buffer needs up to three times the file (a 90 MB board does not fit into a heap of 256 MB
 * that way), so the first piece is as long as the stream says it is; for a file it is the only one.
 */
internal fun readWhole(input: InputStream, maxBytes: Long = Int.MAX_VALUE.toLong()): ByteArray? {
    val said = try {
        input.available()
    } catch (_: IOException) {
        0
    }
    if (said > maxBytes) return null

    val pieces = ArrayList<ByteArray>()
    var piece = ByteArray(maxOf(said, 1))
    var used = 0
    var total = 0L

    while (true) {
        if (used == piece.size) {
            // full: is there more?
            val next = input.read()
            if (next < 0) break
            pieces.add(piece)
            piece = ByteArray(READ_PIECE_BYTES)
            piece[0] = next.toByte()
            used = 1
            total++
        } else {
            val n = input.read(piece, used, piece.size - used)
            if (n < 0) break
            used += n
            total += n.toLong()
        }
        if (total > maxBytes) return null
    }

    if (pieces.isEmpty()) return if (used == piece.size) piece else piece.copyOf(used)

    val whole = ByteArray(total.toInt())
    var at = 0
    for (full in pieces) {
        full.copyInto(whole, at)
        at += full.size
    }
    piece.copyInto(whole, at, 0, used)
    return whole
}

private const val READ_PIECE_BYTES = 1024 * 1024
