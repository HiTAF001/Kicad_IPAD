// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.content.Intent
import android.net.Uri
import io.github.hitaf001.netloom.tr
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap

/** A footprint read from its library file. */
class LibraryFootprint(
    /** "Library:Name", as KiCad writes it on the board. */
    val id: String,
    val text: ByteArray,
)

/** One `.pretty` library ([folder] null = the examples built into the app). */
data class FootprintLibraryEntry(
    val name: String,
    val folder: Uri?,
)

/** The libraries at hand, as the library browser shows them. */
data class FootprintLibraryState(
    val folderName: String? = null,
    val libraries: List<FootprintLibraryEntry> = listOf(FootprintLibraryEntry(FootprintLibrary.BUILT_IN_NAME, null)),
    val problem: String? = null,
) {
    /** The first library from the picked folder (else the examples). */
    val firstLibraryName: String
        get() = libraries.firstOrNull { it.folder != null }?.name ?: FootprintLibrary.BUILT_IN_NAME
}

/**
 * Footprint libraries for placing parts and for "Update PCB from schematic": a folder the user picked
 * (a KiCad footprints folder with `<Library>.pretty` folders, or one `.pretty` folder) and the example
 * footprints that ship with the app. Counterpart of `App/FootprintLibrary.swift`.
 *
 * Every function reads storage: call them from a background thread.
 */
class FootprintLibrary(private val context: Context) {

    private val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    @Volatile
    private var tree: Uri? = prefs.getString(KEY_TREE, null)?.let { Uri.parse(it) }

    /** Library name -> footprint name -> file. */
    private val files = ConcurrentHashMap<String, Map<String, Uri>>()

    @Volatile
    private var current: FootprintLibraryState? = null

    /** The bundled `.kicad_mod` files: footprint name -> asset path. */
    private val builtIn: Map<String, String> by lazy {
        val out = LinkedHashMap<String, String>()

        fun walk(dir: String) {
            for (name in context.assets.list(dir).orEmpty()) {
                val path = "$dir/$name"
                if (name.endsWith(FOOTPRINT_EXTENSION)) {
                    out[name.removeSuffix(FOOTPRINT_EXTENSION)] = path
                } else if ('.' !in name || name.endsWith(LIBRARY_EXTENSION)) {
                    walk(path)
                }
            }
        }

        walk(ASSET_FOLDER)
        out
    }

    /** The libraries; the picked folder is searched the first time. */
    fun state(): FootprintLibraryState = current ?: scan()

    /** The persisted SAF tree URI string currently chosen as the footprint library folder, if any. */
    fun treeUriString(): String? = tree?.toString()

    /** Takes the folder picked in the system's file browser and remembers it. */
    fun choose(treeUri: Uri): FootprintLibraryState {
        try {
            context.contentResolver.takePersistableUriPermission(treeUri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
        } catch (_: SecurityException) {
            // The folder still works until the app is closed.
        }
        prefs.edit().putString(KEY_TREE, treeUri.toString()).apply()
        tree = treeUri
        return scan()
    }

    /** Looks for `.pretty` folders: the picked folder itself, its sub-folders or theirs. */
    @Synchronized
    fun scan(): FootprintLibraryState {
        files.clear()
        val found = arrayListOf(FootprintLibraryEntry(BUILT_IN_NAME, null))
        var problem: String? = null
        var folderName: String? = null
        val picked = tree

        if (picked != null) {
            try {
                val root = SafTree.root(picked)
                folderName = SafTree.name(context, root)
                val libraries = prettyFolders(picked, root, folderName.orEmpty())
                if (libraries.isEmpty()) {
                    problem = context.tr("No footprint libraries (.pretty folders) were found in this folder.")
                }
                found += libraries.filter { it.name != BUILT_IN_NAME }
            } catch (_: Exception) {
                problem = context.tr("The folder could not be read.")
            }
        }

        return FootprintLibraryState(folderName, found, problem).also { current = it }
    }

    private fun prettyFolders(picked: Uri, root: Uri, rootName: String): List<FootprintLibraryEntry> {
        fun isPretty(name: String) = name.lowercase(Locale.ROOT).endsWith(LIBRARY_EXTENSION)
        fun entry(name: String, uri: Uri) = FootprintLibraryEntry(name.dropLast(LIBRARY_EXTENSION.length), uri)

        if (isPretty(rootName)) return listOf(entry(rootName, root))

        val out = ArrayList<FootprintLibraryEntry>()
        for (child in SafTree.children(context, picked, root)) {
            if (!child.isFolder) continue
            if (isPretty(child.name)) {
                out += entry(child.name, child.uri)
            } else {
                for (inner in SafTree.children(context, picked, child.uri)) {
                    if (inner.isFolder && isPretty(inner.name)) {
                        out += entry(inner.name, inner.uri)
                    }
                }
            }
        }
        return out.distinctBy { it.name }.sortedBy { it.name.lowercase(Locale.ROOT) }
    }

    /** Footprint names of [library], sorted. */
    fun footprints(library: FootprintLibraryEntry): List<String> {
        val names = if (library.folder == null) builtIn.keys else filesOf(library, library.folder).keys
        return names.sortedBy { it.lowercase(Locale.ROOT) }
    }

    private fun filesOf(library: FootprintLibraryEntry, folder: Uri): Map<String, Uri> {
        files[library.name]?.let { return it }
        val picked = tree ?: return emptyMap()
        val found = try {
            SafTree.children(context, picked, folder)
                .filter { !it.isFolder && it.name.endsWith(FOOTPRINT_EXTENSION) }
                .associate { it.name.removeSuffix(FOOTPRINT_EXTENSION) to it.uri }
        } catch (_: Exception) {
            return emptyMap()
        }
        files[library.name] = found
        return found
    }

    /** Reads "Library:Name"; null when the library or the file is not there. */
    fun read(id: String): LibraryFootprint? {
        val colon = id.indexOf(':')
        if (colon <= 0) return null
        return read(library = id.substring(0, colon), name = id.substring(colon + 1))
    }

    fun read(library: String, name: String): LibraryFootprint? {
        val entry = state().libraries.firstOrNull { it.name == library } ?: return null
        val text = try {
            if (entry.folder == null) {
                builtIn[name]?.let { path -> context.assets.open(path).use { it.readBytes() } }
            } else {
                filesOf(entry, entry.folder)[name]?.let { uri ->
                    context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
                }
            }
        } catch (_: Exception) {
            null
        }
        return if (text == null || text.isEmpty()) null else LibraryFootprint("$library:$name", text)
    }

    companion object {
        const val BUILT_IN_NAME = "Netloom"

        private const val PREFS_NAME = "netloom_footprints"
        private const val KEY_TREE = "library_folder"
        private const val ASSET_FOLDER = "samples"
        private const val LIBRARY_EXTENSION = ".pretty"
        private const val FOOTPRINT_EXTENSION = ".kicad_mod"
    }
}
