// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context

/** What a symbol search found: the best matches, and whether there were more than asked for. */
data class SymbolMatches(
    val items: List<FootprintId> = emptyList(),
    val more: Boolean = false,
)

/**
 * KiCad's symbol library, packed into the app (`tools/library`): what the schematic editor places.
 * Counterpart of `App/SymbolLibrary.swift`. Every function reads the pack: call them from a background
 * thread.
 */
class SymbolLibrary(private val context: Context) {
    private val pack: Long by lazy { open(context) }

    /** False when this build has no symbol pack. */
    val available: Boolean get() = pack != 0L

    /** The library names, in the pack's order. */
    val libraries: List<String> by lazy { if (pack == 0L) emptyList() else NativeCore.libpackLibraries(pack).toList() }

    /** "KiCad 10.0.4, CC-BY-SA 4.0"; null without a pack. */
    val title: String? by lazy {
        if (pack == 0L) null else NativeCore.libpackInfo(pack).let { (_, version, licence) -> "KiCad $version, $licence" }
    }

    /** Symbols that contain every word of [query], best first; [library] null = all libraries. */
    fun search(query: String, library: String?, max: Int): SymbolMatches {
        if (pack == 0L) return SymbolMatches()
        val index = if (library == null) -1 else libraries.indexOf(library).also { if (it < 0) return SymbolMatches() }
        val found = NativeCore.libpackSearch(pack, query, index, max + 1).mapNotNull { FootprintId.parse(it) }
        return SymbolMatches(found.take(max), more = found.size > max)
    }

    /** The symbol as the preview and the schematic editor take it; null when the pack does not have it. */
    fun read(id: FootprintId): ByteArray? = if (pack == 0L) null else NativeCore.libpackSymbol(pack, id.toString())

    companion object {
        private const val ASSET = "library/symbols.nlpack"

        @Volatile
        private var opened: Long? = null

        /** The pack is opened once and kept: its bytes are the mapped asset. */
        @Synchronized
        private fun open(context: Context): Long {
            opened?.let { return it }
            val handle = try {
                NativeCore.libpackOpen(context.applicationContext.assets, ASSET)
            } catch (_: NetloomException) {
                0L
            }
            opened = handle
            return handle
        }
    }
}
