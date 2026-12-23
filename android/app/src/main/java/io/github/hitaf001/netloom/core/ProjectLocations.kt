// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.content.Intent
import android.net.Uri
import io.github.hitaf001.netloom.tr
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.UUID

/**
 * A folder the user linked from any storage the system file browser shows (local storage,
 * Google Drive, OneDrive, Dropbox, a USB drive ...). Kept as a persisted SAF tree URI (or a
 * local app directory for the CI demo), so Netloom can list and open its projects again.
 */
data class ProjectLocation(
    val id: String,
    val name: String,
    val treeUri: String,
    val addedMs: Long,
) {
    val uri: Uri get() = Uri.parse(treeUri)
    val isLocalFile: Boolean get() = uri.scheme == "file"
}

/**
 * A project or file opened recently: inside a linked location or picked with the system file
 * browser.
 */
data class RecentItem(
    val id: String,
    val name: String,
    val isFolder: Boolean,
    val locationId: String?,
    val relativePath: String?,
    /** Document / tree / file URI to reopen. */
    val uri: String,
    /** Owning SAF tree URI when [uri] is a subfolder document inside a linked location. */
    val treeUri: String?,
    val openedMs: Long,
)

/** A KiCad project found in a location: a folder with a project, board or schematic file. */
data class ProjectEntry(
    val name: String,
    /** The project folder relative to the location (`""` = the location folder itself). */
    val relativePath: String,
    /** SAF document URI (or `file://` URI for demo folders) of the project folder. */
    val folderUri: Uri,
    val hasBoard: Boolean,
    val hasSchematic: Boolean,
    /** Latest modification time (ms since epoch), or `null` if unknown. */
    val modifiedMs: Long?,
    /** True when at least one project file is reported as not completely downloaded locally. */
    val inCloud: Boolean = false,
)

/**
 * Finds KiCad projects below a folder by their file names using [SafTree] (one query per folder),
 * matching `LocationScanner` in `App/ProjectLocations.swift`.
 */
object LocationScanner {
    private val DESIGN_EXTENSIONS = setOf("kicad_pro", "kicad_pcb", "kicad_sch")
    private const val MAX_DEPTH = 5
    private const val MAX_SEEN = 50_000

    private class FolderAccum(val uri: Uri) {
        var hasProject: Boolean = false
        var hasBoard: Boolean = false
        var hasSchematic: Boolean = false
        var modifiedMs: Long = 0L
        var projectName: String? = null
        var boardName: String? = null
        var inCloud: Boolean = false
    }

    /** The projects below [location], newest first. Call from a background thread (`Dispatchers.IO`). */
    fun projects(context: Context, location: ProjectLocation): List<ProjectEntry> {
        val uri = location.uri
        return if (location.isLocalFile) {
            val path = uri.path ?: throw NetloomException(context.tr("The folder could not be read."))
            scanLocal(context, File(path))
        } else {
            scanSaf(context, uri, location.name)
        }
    }

    private fun scanSaf(context: Context, treeUri: Uri, fallbackRootName: String): List<ProjectEntry> {
        val rootUri = SafTree.root(treeUri)
        val rootName = SafTree.name(context, rootUri)?.takeIf { it.isNotBlank() } ?: fallbackRootName
        val folders = LinkedHashMap<String, FolderAccum>()
        var seen = 0

        fun walk(dir: Uri, relPath: String, depth: Int) {
            if (seen > MAX_SEEN) return
            val children = try {
                SafTree.children(context, treeUri, dir)
            } catch (e: Exception) {
                if (depth == 0) throw e
                return
            }

            for (child in children) {
                seen += 1
                if (seen > MAX_SEEN) break

                if (child.isFolder) {
                    if (child.name.startsWith('.') || child.name.endsWith("-backups") || depth >= MAX_DEPTH) {
                        continue
                    }
                    val nextPath = if (relPath.isEmpty()) child.name else "$relPath/${child.name}"
                    walk(child.uri, nextPath, depth + 1)
                } else {
                    recordFile(folders, relPath, dir, child.name, child.lastModified, child.isPartial)
                }
            }
        }

        try {
            walk(rootUri, "", 0)
        } catch (_: SecurityException) {
            throw NetloomException(
                context.tr(
                    "The folder cannot be reached. It may have been moved, renamed or deleted, or its storage app may be signed out.",
                ),
            )
        } catch (_: Exception) {
            throw NetloomException(context.tr("The folder could not be read."))
        }

        return finalizeEntries(folders, rootName)
    }

    private fun scanLocal(context: Context, root: File): List<ProjectEntry> {
        if (!root.isDirectory) {
            throw NetloomException(
                context.tr(
                    "The folder cannot be reached. It may have been moved, renamed or deleted, or its storage app may be signed out.",
                ),
            )
        }

        val folders = LinkedHashMap<String, FolderAccum>()
        var seen = 0

        fun walk(dir: File, relPath: String, depth: Int) {
            if (seen > MAX_SEEN) return
            val children = dir.listFiles() ?: return
            for (child in children) {
                seen += 1
                if (seen > MAX_SEEN) break
                val name = child.name
                if (name.startsWith('.')) continue
                if (child.isDirectory) {
                    if (name.endsWith("-backups") || depth >= MAX_DEPTH) continue
                    val nextPath = if (relPath.isEmpty()) name else "$relPath/$name"
                    walk(child, nextPath, depth + 1)
                } else if (child.isFile) {
                    recordFile(folders, relPath, Uri.fromFile(dir), name, child.lastModified())
                }
            }
        }

        walk(root, "", 0)
        return finalizeEntries(folders, root.name)
    }

    private fun recordFile(
        folders: MutableMap<String, FolderAccum>,
        relPath: String,
        folderUri: Uri,
        fileName: String,
        lastModified: Long,
        isPartial: Boolean = false,
    ) {
        val ext = ProjectFiles.pathExtension(fileName)
        if (ext !in DESIGN_EXTENSIONS) return

        val stem = ProjectFiles.fileStem(fileName)
        val folder = folders.getOrPut(relPath) { FolderAccum(folderUri) }
        when (ext) {
            "kicad_pro" -> {
                folder.hasProject = true
                folder.projectName = stem
            }
            "kicad_pcb" -> {
                folder.hasBoard = true
                if (folder.boardName == null) folder.boardName = stem
            }
            else -> {
                folder.hasSchematic = true
            }
        }
        if (lastModified > folder.modifiedMs) {
            folder.modifiedMs = lastModified
        }
        if (isPartial) {
            folder.inCloud = true
        }
    }

    private fun finalizeEntries(folders: Map<String, FolderAccum>, rootName: String): List<ProjectEntry> {
        // Top-down: a folder with only schematics inside a listed one holds its sub-sheets.
        val listed = LinkedHashSet<String>()
        val sortedPaths = folders.keys.sortedBy { pathDepth(it) }
        for (path in sortedPaths) {
            val folder = folders[path] ?: continue
            if (folder.hasProject || folder.hasBoard || !hasListedAncestor(path, listed)) {
                listed.add(path)
            }
        }

        val entries = ArrayList<ProjectEntry>(listed.size)
        for (path in listed) {
            val folder = folders[path] ?: continue
            val folderName = if (path.isEmpty()) rootName else ProjectFiles.lastPathComponent(path)
            entries.add(
                ProjectEntry(
                    name = folder.projectName ?: folder.boardName ?: folderName,
                    relativePath = path,
                    folderUri = folder.uri,
                    hasBoard = folder.hasBoard,
                    hasSchematic = folder.hasSchematic,
                    modifiedMs = folder.modifiedMs.takeIf { it > 0L },
                    inCloud = folder.inCloud,
                ),
            )
        }

        entries.sortWith(
            compareByDescending<ProjectEntry> { it.modifiedMs ?: Long.MIN_VALUE }
                .thenBy(String.CASE_INSENSITIVE_ORDER) { it.name },
        )
        return entries
    }

    private fun pathDepth(path: String): Int =
        if (path.isEmpty()) 0 else path.count { it == '/' } + 1

    private fun hasListedAncestor(path: String, listed: Set<String>): Boolean {
        if (path.isEmpty()) return false
        var current = path
        while (true) {
            val cut = current.lastIndexOf('/')
            if (cut < 0) break
            current = current.substring(0, cut)
            if (current in listed) return true
        }
        return "" in listed
    }
}

/**
 * Persists linked project locations and recent items in `SharedPreferences` and manages their
 * persisted SAF URI permissions, matching `LocationStore` in `App/ProjectLocations.swift`.
 */
class ProjectLocationsStore(private val context: Context) {

    private val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    fun loadLocations(): List<ProjectLocation> {
        val raw = prefs.getString(KEY_LOCATIONS, null) ?: return emptyList()
        return try {
            val arr = JSONArray(raw)
            val out = ArrayList<ProjectLocation>(arr.length())
            for (i in 0 until arr.length()) {
                val o = arr.optJSONObject(i) ?: continue
                val id = o.optString("id")
                val name = o.optString("name")
                val treeUri = o.optString("treeUri")
                if (id.isNotEmpty() && treeUri.isNotEmpty()) {
                    out.add(ProjectLocation(id = id, name = name, treeUri = treeUri, addedMs = o.optLong("addedMs")))
                }
            }
            out
        } catch (_: Exception) {
            emptyList()
        }
    }

    fun loadRecents(): List<RecentItem> {
        val raw = prefs.getString(KEY_RECENTS, null) ?: return emptyList()
        return try {
            val arr = JSONArray(raw)
            val out = ArrayList<RecentItem>(arr.length())
            for (i in 0 until arr.length()) {
                val o = arr.optJSONObject(i) ?: continue
                val id = o.optString("id")
                val name = o.optString("name")
                val uri = o.optString("uri")
                if (id.isNotEmpty() && uri.isNotEmpty()) {
                    out.add(
                        RecentItem(
                            id = id,
                            name = name,
                            isFolder = o.optBoolean("isFolder"),
                            locationId = o.optString("locationId").ifEmpty { null },
                            relativePath = if (o.has("relativePath") && !o.isNull("relativePath")) {
                                o.optString("relativePath")
                            } else {
                                null
                            },
                            uri = uri,
                            treeUri = o.optString("treeUri").ifEmpty { null },
                            openedMs = o.optLong("openedMs"),
                        ),
                    )
                }
            }
            out
        } catch (_: Exception) {
            emptyList()
        }
    }

    private fun saveLocations(locations: List<ProjectLocation>) {
        val arr = JSONArray()
        for (loc in locations) {
            arr.put(
                JSONObject()
                    .put("id", loc.id)
                    .put("name", loc.name)
                    .put("treeUri", loc.treeUri)
                    .put("addedMs", loc.addedMs),
            )
        }
        prefs.edit().putString(KEY_LOCATIONS, arr.toString()).apply()
    }

    private fun saveRecents(recents: List<RecentItem>) {
        val arr = JSONArray()
        for (item in recents) {
            val o = JSONObject()
                .put("id", item.id)
                .put("name", item.name)
                .put("isFolder", item.isFolder)
                .put("uri", item.uri)
                .put("openedMs", item.openedMs)
            if (item.locationId != null) o.put("locationId", item.locationId)
            if (item.relativePath != null) o.put("relativePath", item.relativePath)
            if (item.treeUri != null) o.put("treeUri", item.treeUri)
            arr.put(o)
        }
        prefs.edit().putString(KEY_RECENTS, arr.toString()).apply()
    }

    /** Links a picked SAF tree folder (or refreshes it if already linked) and persists its permission. */
    fun addLocation(current: List<ProjectLocation>, treeUri: Uri): Pair<List<ProjectLocation>, ProjectLocation> {
        takePersistablePermission(treeUri)
        val root = SafTree.root(treeUri)
        val name = SafTree.name(context, root)?.takeIf { it.isNotBlank() } ?: FileReader.treeName(context, treeUri)
        val uriText = treeUri.toString()

        val existingIndex = current.indexOfFirst { it.treeUri == uriText }
        val next = current.toMutableList()
        val location = if (existingIndex >= 0) {
            current[existingIndex].copy(name = name).also { next[existingIndex] = it }
        } else {
            ProjectLocation(
                id = UUID.randomUUID().toString(),
                name = name,
                treeUri = uriText,
                addedMs = System.currentTimeMillis(),
            ).also { next.add(it) }
        }
        saveLocations(next)
        return next to location
    }

    /**
     * Removes a linked location and drops its recent entries. Releases the persisted SAF tree
     * permission only when nothing else in the app still uses the same tree URI.
     */
    fun removeLocation(
        locations: List<ProjectLocation>,
        recents: List<RecentItem>,
        locationId: String,
        libraryTreeUri: String? = null,
        openProjectTreeUris: Collection<String> = emptyList(),
    ): Pair<List<ProjectLocation>, List<RecentItem>> {
        val removed = locations.firstOrNull { it.id == locationId }
        val nextLocations = locations.filterNot { it.id == locationId }
        val nextRecents = recents.filterNot { it.locationId == locationId }
        if (removed != null && shouldReleaseTreePermission(
                removedTreeUri = removed.treeUri,
                remainingLocationTreeUris = nextLocations.map { it.treeUri },
                remainingRecentTreeUris = nextRecents.flatMap { listOfNotNull(it.treeUri, it.uri) },
                libraryTreeUri = libraryTreeUri,
                openProjectTreeUris = openProjectTreeUris,
            )
        ) {
            releasePersistablePermission(removed.uri)
        }
        saveLocations(nextLocations)
        saveRecents(nextRecents)
        return nextLocations to nextRecents
    }

    fun notePickedFile(recents: List<RecentItem>, uri: Uri, displayName: String): List<RecentItem> {
        val uriText = uri.toString()
        val item = RecentItem(
            id = UUID.randomUUID().toString(),
            name = ProjectFiles.fileStem(displayName).ifEmpty { displayName },
            isFolder = false,
            locationId = null,
            relativePath = null,
            uri = uriText,
            treeUri = null,
            openedMs = System.currentTimeMillis(),
        )
        return remember(recents, item) { it.locationId == null && it.uri == uriText }
    }

    fun notePickedFolder(recents: List<RecentItem>, treeUri: Uri, folderName: String): List<RecentItem> {
        val uriText = treeUri.toString()
        val item = RecentItem(
            id = UUID.randomUUID().toString(),
            name = folderName,
            isFolder = true,
            locationId = null,
            relativePath = null,
            uri = uriText,
            treeUri = uriText,
            openedMs = System.currentTimeMillis(),
        )
        return remember(recents, item) { it.locationId == null && it.uri == uriText }
    }

    fun noteOpenedProject(
        recents: List<RecentItem>,
        entry: ProjectEntry,
        location: ProjectLocation,
    ): List<RecentItem> {
        val item = RecentItem(
            id = UUID.randomUUID().toString(),
            name = entry.name,
            isFolder = true,
            locationId = location.id,
            relativePath = entry.relativePath,
            uri = entry.folderUri.toString(),
            treeUri = location.treeUri,
            openedMs = System.currentTimeMillis(),
        )
        return remember(recents, item) {
            it.locationId == location.id && it.relativePath == entry.relativePath
        }
    }

    fun touchRecent(recents: List<RecentItem>, item: RecentItem): List<RecentItem> =
        remember(recents, item.copy(openedMs = System.currentTimeMillis())) { it.id == item.id }

    fun removeRecent(recents: List<RecentItem>, id: String): List<RecentItem> {
        val next = recents.filterNot { it.id == id }
        saveRecents(next)
        return next
    }

    /** Checks whether [item] can still be read (call on `Dispatchers.IO`). */
    fun canReach(item: RecentItem, locations: List<ProjectLocation>): Boolean {
        val parsed = Uri.parse(item.uri)
        if (parsed.scheme == "file") {
            val path = parsed.path ?: return false
            return File(path).exists()
        }
        if (item.locationId != null) {
            val location = locations.firstOrNull { it.id == item.locationId } ?: return false
            if (location.isLocalFile) {
                val path = parsed.path ?: return false
                return File(path).exists()
            }
            return SafTree.name(context, parsed) != null
        }
        return if (item.isFolder) {
            try {
                SafTree.name(context, SafTree.root(parsed)) != null
            } catch (_: Exception) {
                false
            }
        } else {
            SafTree.name(context, parsed) != null
        }
    }

    /** The location (and subfolder) of a recent item, or how it was opened. */
    fun placeName(item: RecentItem, locations: List<ProjectLocation>): String {
        val locId = item.locationId
        if (locId != null) {
            val location = locations.firstOrNull { it.id == locId }
            if (location != null) {
                val rel = item.relativePath
                return if (rel.isNullOrEmpty()) location.name else "${location.name} › $rel"
            }
        }
        return context.tr("Opened from the Files app")
    }

    /**
     * `--ez demoLocation true` (CI screenshots): copies the bundled samples into an app-private
     * folder `"Netloom samples"` and links it as a location, with one recent project.
     */
    fun ensureDemoLocation(
        locations: List<ProjectLocation>,
        recents: List<RecentItem>,
    ): Pair<List<ProjectLocation>, List<RecentItem>> {
        val root = File(context.filesDir, DEMO_FOLDER_NAME)
        val copies = listOf(
            Triple("PIC programmer", "pic_programmer", "kicad_pcb"),
            Triple("PIC programmer", "pic_programmer", "kicad_sch"),
            Triple("PIC programmer", "pic_sockets", "kicad_sch"),
            Triple("PIC programmer", "libs/3d_shapes/adjustable_rx2v4", "wrl"),
            Triple("PIC programmer", "libs/3d_shapes/textool_40", "wrl"),
            Triple("ECC83 amplifier", "ecc83-pp", "kicad_pcb"),
            Triple("ECC83 amplifier", "3d_shapes/ecc83", "wrl"),
        )

        for ((subFolder, stem, ext) in copies) {
            val fileName = "${stem.substringAfterLast('/')}.$ext"
            val folder = File(root, subFolder)
            val target = File(folder, fileName)
            if (target.exists()) continue
            try {
                folder.mkdirs()
                context.assets.open("samples/$stem.$ext").use { input ->
                    target.outputStream().use { output -> input.copyTo(output) }
                }
            } catch (_: Exception) {
                // Skip if a sample asset is unavailable.
            }
        }

        val rootUri = Uri.fromFile(root).toString()
        val existing = locations.firstOrNull { it.treeUri == rootUri }
        if (existing != null) {
            return locations to recents
        }

        val location = ProjectLocation(
            id = UUID.randomUUID().toString(),
            name = DEMO_FOLDER_NAME,
            treeUri = rootUri,
            addedMs = System.currentTimeMillis(),
        )
        val nextLocations = locations + location
        val picDir = File(root, "PIC programmer")
        val demoRecent = RecentItem(
            id = UUID.randomUUID().toString(),
            name = "pic_programmer",
            isFolder = true,
            locationId = location.id,
            relativePath = "PIC programmer",
            uri = Uri.fromFile(picDir).toString(),
            treeUri = rootUri,
            openedMs = System.currentTimeMillis(),
        )
        val nextRecents = (listOf(demoRecent) + recents).take(MAX_RECENTS)
        saveLocations(nextLocations)
        saveRecents(nextRecents)
        return nextLocations to nextRecents
    }

    private fun remember(
        recents: List<RecentItem>,
        item: RecentItem,
        same: (RecentItem) -> Boolean,
    ): List<RecentItem> {
        val next = ArrayList<RecentItem>(recents.size + 1)
        next.add(item)
        for (old in recents) {
            if (!same(old)) next.add(old)
            if (next.size >= MAX_RECENTS) break
        }
        saveRecents(next)
        return next
    }

    private fun takePersistablePermission(uri: Uri) {
        val rw = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
        try {
            context.contentResolver.takePersistableUriPermission(uri, rw)
        } catch (_: SecurityException) {
            try {
                context.contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            } catch (_: SecurityException) {
                // Folder still works until the app is closed.
            }
        }
    }

    private fun releasePersistablePermission(uri: Uri) {
        val rw = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
        try {
            context.contentResolver.releasePersistableUriPermission(uri, rw)
        } catch (_: Exception) {
            try {
                context.contentResolver.releasePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            } catch (_: Exception) {
                // Already released or not held.
            }
        }
    }

    companion object {
        private const val PREFS_NAME = "netloom_locations"
        private const val KEY_LOCATIONS = "locations_json"
        private const val KEY_RECENTS = "recents_json"
        private const val MAX_RECENTS = 12
        private const val DEMO_FOLDER_NAME = "Netloom samples"
    }
}

/**
 * Decides whether removing a location may release Android's persisted SAF permission for
 * [removedTreeUri]. Android stores one grant per tree URI across the whole app, so the grant must
 * stay active while any remaining location, recent entry, footprint library folder or open project
 * still references the same tree URI.
 */
internal fun shouldReleaseTreePermission(
    removedTreeUri: String,
    remainingLocationTreeUris: Collection<String>,
    remainingRecentTreeUris: Collection<String>,
    libraryTreeUri: String?,
    openProjectTreeUris: Collection<String>,
): Boolean {
    if (removedTreeUri.isEmpty() || removedTreeUri.startsWith("file:")) return false
    if (removedTreeUri in remainingLocationTreeUris) return false
    if (removedTreeUri in remainingRecentTreeUris) return false
    if (libraryTreeUri != null && removedTreeUri == libraryTreeUri) return false
    if (removedTreeUri in openProjectTreeUris) return false
    return true
}
