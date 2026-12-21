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

/** Where the footprints of a library entry come from. */
enum class FootprintOrigin {
    /** Every library at hand, to search them together. */
    ALL,

    /** A `.pretty` folder inside the folder the user picked. */
    FOLDER,

    /** KiCad's library, packed into the app. */
    PACK,

    /** The example footprints of the app. */
    EXAMPLES,
}

/** One library of the browser's list ([folder] only for [FootprintOrigin.FOLDER]). */
data class FootprintLibraryEntry(
    val name: String,
    val origin: FootprintOrigin,
    val folder: Uri? = null,
)

/** A footprint as KiCad names it on the board: "Library:Name". */
data class FootprintId(val library: String, val name: String) {
    override fun toString() = "$library:$name"

    companion object {
        fun parse(id: String): FootprintId? {
            val colon = id.indexOf(':')
            return if (colon <= 0) null else FootprintId(id.substring(0, colon), id.substring(colon + 1))
        }
    }
}

/** What a search found: the best matches, and whether there were more than asked for. */
data class FootprintMatches(
    val items: List<FootprintId> = emptyList(),
    val more: Boolean = false,
)

/** The libraries at hand, as the library browser shows them. */
data class FootprintLibraryState(
    val folderName: String? = null,
    val libraries: List<FootprintLibraryEntry> =
        listOf(FootprintLibraryEntry(FootprintLibrary.BUILT_IN_NAME, FootprintOrigin.EXAMPLES)),
    val problem: String? = null,
    /** Version and licence of the KiCad library in the app ("KiCad 10.0.4, CC-BY-SA 4.0"); null = not built in. */
    val packTitle: String? = null,
) {
    /** The first library from the picked folder, else all of KiCad's (else the examples). */
    val firstLibraryName: String
        get() = (
            libraries.firstOrNull { it.origin == FootprintOrigin.FOLDER }
                ?: libraries.firstOrNull { it.origin == FootprintOrigin.ALL }
            )?.name ?: FootprintLibrary.BUILT_IN_NAME
}

/**
 * Footprint libraries for placing parts and for "Update PCB from schematic": KiCad's own library, packed
 * into the app (`tools/library`), a folder the user picked (a KiCad footprints folder with
 * `<Library>.pretty` folders, or one `.pretty` folder), whose libraries go before KiCad's of the same
 * name, and the example footprints of the app. Counterpart of `App/FootprintLibrary.swift`.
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

    /** KiCad's library packed into the app; null when this build has none. */
    private val pack: FootprintPack? by lazy { FootprintPack.open(context) }

    /** Native handle to the embedded KiCad footprint pack (`kp_libpack`), or 0 when this build has none. */
    fun packHandle(): Long = pack?.handle ?: 0L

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
        val inFolder = ArrayList<FootprintLibraryEntry>()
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
                inFolder += libraries.filter { it.name != BUILT_IN_NAME }
            } catch (_: Exception) {
                problem = context.tr("The folder could not be read.")
            }
        }

        val own = inFolder.mapTo(HashSet()) { it.name }
        val packed = pack?.libraries.orEmpty()
            .filter { it !in own && it != BUILT_IN_NAME }
            .map { FootprintLibraryEntry(it, FootprintOrigin.PACK) }
        val found = ArrayList<FootprintLibraryEntry>()
        if (inFolder.size + packed.size > 1) found += FootprintLibraryEntry(ALL_NAME, FootprintOrigin.ALL)
        found += inFolder
        found += packed
        found += FootprintLibraryEntry(BUILT_IN_NAME, FootprintOrigin.EXAMPLES)
        return FootprintLibraryState(folderName, found, problem, pack?.title).also { current = it }
    }

    private fun prettyFolders(picked: Uri, root: Uri, rootName: String): List<FootprintLibraryEntry> {
        fun isPretty(name: String) = name.lowercase(Locale.ROOT).endsWith(LIBRARY_EXTENSION)
        fun entry(name: String, uri: Uri) =
            FootprintLibraryEntry(name.dropLast(LIBRARY_EXTENSION.length), FootprintOrigin.FOLDER, uri)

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

    /**
     * The footprints of [library] that contain every word of [query], best match first (none = all of them
     * in library order). KiCad's library is also searched by description and keywords.
     */
    fun search(library: FootprintLibraryEntry, query: String, max: Int): FootprintMatches {
        val found = when (library.origin) {
            FootprintOrigin.FOLDER, FootprintOrigin.EXAMPLES -> searchNames(library, query)
            FootprintOrigin.PACK -> pack?.search(query, library.name, max + 1).orEmpty()
            FootprintOrigin.ALL -> {
                val libraries = state().libraries
                val own = libraries.filter { it.origin == FootprintOrigin.FOLDER }
                val hidden = own.mapTo(HashSet()) { it.name }
                // the hidden libraries' items are left out below: ask for enough to fill the list
                val packed = pack?.search(query, null, if (hidden.isEmpty()) max + 1 else Int.MAX_VALUE).orEmpty()
                own.flatMap { searchNames(it, query) } + packed.filter { it.library !in hidden }
            }
        }
        return FootprintMatches(found.take(max), more = found.size > max)
    }

    private fun searchNames(library: FootprintLibraryEntry, query: String): List<FootprintId> {
        val names = if (library.folder == null) builtIn.keys else filesOf(library, library.folder).keys
        return matchingNames(names, query).map { FootprintId(library.name, it) }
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
    fun read(id: String): LibraryFootprint? = FootprintId.parse(id)?.let { read(it) }

    /** The picked folder's file goes first; a footprint it does not have comes from KiCad's library. */
    fun read(id: FootprintId): LibraryFootprint? {
        val entry = state().libraries.firstOrNull { it.name == id.library && it.origin != FootprintOrigin.ALL }
        val text = try {
            when (entry?.origin) {
                FootprintOrigin.EXAMPLES -> builtIn[id.name]?.let { path -> context.assets.open(path).use { it.readBytes() } }
                FootprintOrigin.FOLDER -> entry.folder?.let { filesOf(entry, it)[id.name] }?.let { uri ->
                    context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
                }
                else -> null
            }
        } catch (_: Exception) {
            null
        }?.takeIf { it.isNotEmpty() } ?: pack?.read(id)
        return if (text == null || text.isEmpty()) null else LibraryFootprint(id.toString(), text)
    }

    companion object {
        const val BUILT_IN_NAME = "Netloom"

        /** Name of the entry for all libraries; KiCad does not allow it as a library name. */
        const val ALL_NAME = ":"

        /** The names that contain every word of [query] (case ignored): shorter ones first, all of them sorted when it is empty. */
        fun matchingNames(names: Collection<String>, query: String): List<String> {
            val words = query.lowercase(Locale.ROOT).split(' ', '\t').filter { it.isNotEmpty() }
            val sorted = names.sortedBy { it.lowercase(Locale.ROOT) }
            if (words.isEmpty()) return sorted
            return sorted
                .filter { name -> name.lowercase(Locale.ROOT).let { lower -> words.all { it in lower } } }
                .sortedBy { it.length }
        }

        private const val PREFS_NAME = "netloom_footprints"
        private const val KEY_TREE = "library_folder"
        private const val ASSET_FOLDER = "samples"
        private const val LIBRARY_EXTENSION = ".pretty"
        private const val FOOTPRINT_EXTENSION = ".kicad_mod"
    }
}

/** KiCad's footprint library as one read-only asset, searched and read by the C++ core. */
private class FootprintPack(val handle: Long) {

    val libraries: List<String> = NativeCore.libpackLibraries(handle).toList()

    val title: String = NativeCore.libpackInfo(handle).let { (_, version, licence) -> "KiCad $version, $licence" }

    /** [library] null = all of them. */
    fun search(query: String, library: String?, max: Int): List<FootprintId> {
        val index = if (library == null) -1 else libraries.indexOf(library).also { if (it < 0) return emptyList() }
        return NativeCore.libpackSearch(handle, query, index, max).mapNotNull { FootprintId.parse(it) }
    }

    fun read(id: FootprintId): ByteArray? = NativeCore.libpackRead(handle, id.toString())

    companion object {
        private const val ASSET = "library/footprints.nlpack"

        @Volatile
        private var opened: FootprintPack? = null

        /** The pack is opened once and kept: its bytes are the mapped asset. */
        @Synchronized
        fun open(context: Context): FootprintPack? {
            opened?.let { return it }
            return try {
                NativeCore.libpackOpen(context.applicationContext.assets, ASSET).takeIf { it != 0L }?.let { FootprintPack(it) }
            } catch (_: NetloomException) {
                null
            }?.also { opened = it }
        }
    }
}
