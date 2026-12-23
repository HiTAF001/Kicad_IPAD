// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Unsaved work survives the end of the app: a copy of every file of the open design is kept in the
// app's own folder a moment after each edit and when the app goes to the background, and goes away
// when the work is saved or dropped. The start screen offers what is left. Matches App/Recovery.swift.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.util.Log
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.UUID
import java.util.concurrent.Executors

/** What was open when the app ended with unsaved edits. The files lie beside it, by number. */
data class RecoveryInfo(
    val id: String,
    val kind: Kind,
    val name: String,
    val date: Long = System.currentTimeMillis(),
    val files: List<Entry>,
    /** Where "Save" writes, as uri text: the project folder and its tree, or the one file. */
    val folder: String? = null,
    val tree: String? = null,
    val file: String? = null,
    /** A one-file project: its working folder, and the file itself (null while it has none of its own). */
    val work: String? = null,
    val container: String? = null,
    /** Each file of a project by its name, as uri text. */
    val uris: Map<String, String> = emptyMap(),
    /** The schematic was shown, and which sheet of it. */
    val onSchematic: Boolean = false,
    val sheet: Int = 0,
    /** The copper fills were older than the edits. */
    val zonesStale: Boolean = false,
    /** Modification dates of the originals by uri text, so that a change made elsewhere is noticed. */
    val known: Map<String, Long> = emptyMap(),
) {
    enum class Kind(val raw: String) {
        PROJECT("project"), BOARD("board"), SCHEMATIC("schematic"), FOOTPRINT("footprint"), SYMBOL("symbol");

        companion object {
            fun of(raw: String): Kind? = entries.firstOrNull { it.raw == raw }
        }
    }

    enum class Role(val raw: String) {
        BOARD("board"), SHEET("sheet"), PROJECT("project"), RULES("rules"), PART("part"),
        DRAWING_SHEET("drawingSheet");

        companion object {
            fun of(raw: String): Role? = entries.firstOrNull { it.raw == raw }
        }
    }

    /** [name] is relative to the project folder. */
    data class Entry(val name: String, val role: Role, val modified: Boolean)

    fun toJson(): ByteArray {
        val o = JSONObject()
        o.put("id", id)
        o.put("kind", kind.raw)
        o.put("name", name)
        o.put("date", date)
        o.put("files", JSONArray().apply {
            for (entry in files) {
                put(JSONObject().put("name", entry.name).put("role", entry.role.raw).put("modified", entry.modified))
            }
        })
        folder?.let { o.put("folder", it) }
        tree?.let { o.put("tree", it) }
        file?.let { o.put("file", it) }
        work?.let { o.put("work", it) }
        container?.let { o.put("container", it) }
        o.put("uris", JSONObject().apply { for ((k, v) in uris) put(k, v) })
        o.put("onSchematic", onSchematic)
        o.put("sheet", sheet)
        o.put("zonesStale", zonesStale)
        o.put("known", JSONObject().apply { for ((k, v) in known) put(k, v) })
        return o.toString().toByteArray(Charsets.UTF_8)
    }

    companion object {
        fun newId(): String = UUID.randomUUID().toString()

        /** null when [data] is not a complete description. */
        fun fromJson(data: ByteArray): RecoveryInfo? = runCatching {
            val o = JSONObject(String(data, Charsets.UTF_8))
            val list = o.getJSONArray("files")
            val files = List(list.length()) { i ->
                val e = list.getJSONObject(i)
                Entry(e.getString("name"), Role.of(e.getString("role")) ?: return null, e.optBoolean("modified"))
            }
            val uris = o.optJSONObject("uris")
            val known = o.optJSONObject("known")
            RecoveryInfo(
                id = o.getString("id"),
                kind = Kind.of(o.getString("kind")) ?: return null,
                name = o.getString("name"),
                date = o.getLong("date"),
                files = files,
                folder = o.optString("folder").takeIf { o.has("folder") },
                tree = o.optString("tree").takeIf { o.has("tree") },
                file = o.optString("file").takeIf { o.has("file") },
                work = o.optString("work").takeIf { o.has("work") },
                container = o.optString("container").takeIf { o.has("container") },
                uris = uris?.keys()?.asSequence()?.associateWith { uris.getString(it) }.orEmpty(),
                onSchematic = o.optBoolean("onSchematic"),
                sheet = o.optInt("sheet"),
                zonesStale = o.optBoolean("zonesStale"),
                known = known?.keys()?.asSequence()?.associateWith { known.getLong(it) }.orEmpty(),
            )
        }.getOrNull()
    }
}

/** A copy to keep: the description and the files' bytes, in the order of [RecoveryInfo.files]. */
class RecoverySnapshot(val info: RecoveryInfo, val files: List<ByteArray>)

/**
 * The kept copies below [root], one folder each. Every read and write goes through one thread, in
 * order, and outlives the screen that asked for it.
 */
class RecoveryStore(
    private val root: File,
    private val encode: (RecoveryInfo) -> ByteArray = { it.toJson() },
    private val decode: (ByteArray) -> RecoveryInfo? = RecoveryInfo::fromJson,
) {
    private val dispatcher = Executors.newSingleThreadExecutor { r ->
        Thread(r, "netloom-recovery").apply { isDaemon = true }
    }.asCoroutineDispatcher()

    /** Not tied to a screen: a write that has begun is finished. */
    private val scope = CoroutineScope(SupervisorJob() + dispatcher)

    private fun folder(id: String, fresh: Boolean = false): File = File(root, id + if (fresh) ".new" else "")

    /** The copy before stays whole until the new one is. */
    fun write(info: RecoveryInfo, files: List<ByteArray>): Job = scope.launch {
        val fresh = folder(info.id, fresh = true)
        val kept = folder(info.id)
        try {
            fresh.deleteRecursively()
            if (!fresh.mkdirs()) throw java.io.IOException("cannot create $fresh")
            for ((i, data) in files.withIndex()) {
                File(fresh, "$i").writeBytes(data)
            }
            // last: a folder without it is not complete
            val temp = File(fresh, "info.json.tmp")
            temp.writeBytes(encode(info))
            if (!temp.renameTo(File(fresh, INFO))) throw java.io.IOException("cannot finish $fresh")
            kept.deleteRecursively()
            if (!fresh.renameTo(kept)) throw java.io.IOException("cannot move $fresh")
        } catch (e: Exception) {
            Log.w(TAG, "the recovery copy could not be written", e)
        }
    }

    fun remove(id: String): Job = scope.launch {
        folder(id).deleteRecursively()
        folder(id, fresh = true).deleteRecursively()
    }

    /** What is left of earlier sessions, newest first; incomplete folders go away. */
    suspend fun all(): List<RecoveryInfo> = withContext(dispatcher) {
        val found = LinkedHashMap<String, Pair<RecoveryInfo, File>>()

        for (dir in root.listFiles().orEmpty()) {
            val info = runCatching { File(dir, INFO).readBytes() }.getOrNull()?.let(decode)
            if (!dir.isDirectory || info == null || dir.name.removeSuffix(".new") != info.id) {
                dir.deleteRecursively()
                continue
            }
            // a complete new copy is newer than the one it was to replace
            val other = found[info.id]
            if (other != null && other.second.name.endsWith(".new")) continue
            found[info.id] = info to dir
        }

        val sorted = found.values.sortedByDescending { it.first.date }

        for ((info, _) in sorted.drop(LIMIT)) {
            folder(info.id).deleteRecursively()
            folder(info.id, fresh = true).deleteRecursively()
        }

        // ended between the two steps of a write: the new copy is complete
        for ((info, dir) in sorted.take(LIMIT)) {
            if (dir.name.endsWith(".new")) {
                folder(info.id).deleteRecursively()
                dir.renameTo(folder(info.id))
            }
        }

        sorted.take(LIMIT).map { it.first }
    }

    /** The files of [info], in its order. Throws when one is missing. */
    suspend fun read(info: RecoveryInfo): List<ByteArray> = withContext(dispatcher) {
        val dir = folder(info.id).takeIf { it.isDirectory } ?: folder(info.id, fresh = true)
        info.files.indices.map { File(dir, "$it").readBytes() }
    }

    companion object {
        private const val TAG = "Netloom"
        private const val INFO = "info.json"

        /** Older ones are dropped. */
        const val LIMIT = 5

        @Volatile
        private var shared: RecoveryStore? = null

        /** One store, and so one queue, for the whole app. */
        fun of(context: Context): RecoveryStore = shared ?: synchronized(this) {
            shared ?: RecoveryStore(File(context.applicationContext.filesDir, "recovery")).also { shared = it }
        }
    }
}

/**
 * Keeps one document's copy up to date: a moment after the last edit, and at once when asked.
 * Used on the main thread; [scope] only times the work, the store writes on its own.
 */
class RecoveryKeeper(private val store: RecoveryStore, private val scope: CoroutineScope) {
    var id: String = RecoveryInfo.newId()
        private set
    private var job: Job? = null
    private var written = false

    /** What to keep; null while the document cannot be read just now. */
    var snapshot: () -> RecoverySnapshot? = { null }
    var isUnsaved: () -> Boolean = { false }

    /** After every change of the document's state. */
    fun changed() {
        job?.cancel()
        if (!isUnsaved()) {
            drop()
            return
        }
        job = scope.launch {
            delay(DELAY_MS)
            // while the board is being built again, loaded or saved its text cannot be read
            while (isActive && !keep()) {
                delay(RETRY_MS)
            }
        }
    }

    /** False: try again in a moment. */
    private fun keep(): Boolean {
        if (!isUnsaved()) {
            drop()
            return true
        }
        val snap = snapshot() ?: return false
        written = true
        store.write(snap.info, snap.files)
        return true
    }

    /** The app goes to the background, from where it can be ended without another word. */
    fun keepNow() {
        if (!isUnsaved()) return
        job?.cancel()
        job = null
        if (keep()) return
        job = scope.launch {
            repeat(50) {
                delay(200L)
                if (keep()) return@launch
            }
        }
    }

    /** Saved, or dropped by the user. */
    fun drop() {
        job?.cancel()
        job = null
        if (written) {
            written = false
            store.remove(id)
        }
    }

    /** Another document; a copy that is still there stays unless it was dropped. */
    fun begin(recovered: String? = null) {
        job?.cancel()
        job = null
        id = recovered ?: RecoveryInfo.newId()
        written = recovered != null
    }

    private companion object {
        const val DELAY_MS = 2_000L
        const val RETRY_MS = 300L
    }
}
