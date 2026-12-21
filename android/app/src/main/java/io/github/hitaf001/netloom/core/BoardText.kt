// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import io.github.hitaf001.netloom.tr

/** Severity of a board text conversion diagnostic (`KP_TEXT_*` in `kpcore.h`). */
enum class BoardTextSeverity(val raw: Int) {
    ERROR(0),
    WARNING(1),
    NOTE(2),
    ;

    companion object {
        fun fromRaw(raw: Int): BoardTextSeverity = when (raw) {
            0 -> ERROR
            1 -> WARNING
            else -> NOTE
        }
    }
}

/** One diagnostic line from board text conversion (`line` and `column` are 1-based; 0 = none). */
data class BoardTextIssue(
    val severity: BoardTextSeverity,
    val line: Int,
    val column: Int,
    val message: String,
)

/** Element counts returned by `kp_board_text_counts`. */
data class BoardTextCounts(
    val footprints: Int = 0,
    val nets: Int = 0,
    val tracks: Int = 0,
    val vias: Int = 0,
    val zones: Int = 0,
)

/** Result of converting Netloom board text (`NativeCore.boardTextConvert`). */
class BoardTextResult(
    val ok: Boolean,
    val boardBytes: ByteArray?,
    val issues: List<BoardTextIssue>,
    val counts: BoardTextCounts,
) {
    val errorCount: Int get() = issues.count { it.severity == BoardTextSeverity.ERROR }
    val warningCount: Int get() = issues.count { it.severity == BoardTextSeverity.WARNING }
    val noteCount: Int get() = issues.count { it.severity == BoardTextSeverity.NOTE }

    /** Issues ordered errors first, then warnings, then notes, keeping source order within each group. */
    val orderedIssues: List<BoardTextIssue>
        get() = issues.sortedBy { it.severity.raw }
}

/**
 * Recognition and conversion of Netloom board text (`docs/board-text.md`) into KiCad 10 boards.
 * Pure Kotlin helpers can be unit tested on the JVM without loading the native library.
 */
object BoardText {
    private const val BOARD_TEXT_HEADER = "(netloom_board"
    private const val KICAD_PCB_HEADER = "(kicad_pcb"
    private val BOARD_TEXT_BYTES = BOARD_TEXT_HEADER.toByteArray(Charsets.US_ASCII)
    private val KICAD_PCB_BYTES = KICAD_PCB_HEADER.toByteArray(Charsets.US_ASCII)

    /**
     * Returns true when [data] starts with `(netloom_board` after optional UTF-8 BOM, ASCII
     * whitespace and `;` comment lines. Scans raw bytes without decoding the entire file.
     */
    fun looksLikeBoardText(data: ByteArray): Boolean {
        val start = skipWhitespaceAndComments(data)
        return matchesAsciiPrefix(data, start, BOARD_TEXT_BYTES)
    }

    /**
     * Returns true when [text] starts with `(netloom_board` after optional UTF-8 BOM, whitespace
     * and `;` comment lines.
     */
    fun looksLikeBoardText(text: String): Boolean {
        var i = 0
        val n = text.length
        if (n > 0 && text[0] == '\uFEFF') {
            i = 1
        }
        while (i < n) {
            when (text[i]) {
                ' ', '\t', '\r', '\n', '\u000C' -> i++
                ';' -> {
                    i++
                    while (i < n && text[i] != '\n') i++
                }
                else -> break
            }
        }
        return text.startsWith(BOARD_TEXT_HEADER, startIndex = i)
    }

    /** Returns true when [data] starts with `(kicad_pcb` after optional BOM and ASCII whitespace. */
    fun looksLikeKicadPcb(data: ByteArray): Boolean {
        var i = skipUtf8Bom(data)
        val n = data.size
        while (i < n) {
            when (data[i].toInt() and 0xFF) {
                ' '.code, '\t'.code, '\r'.code, '\n'.code, 0x0C -> i++
                else -> break
            }
        }
        return matchesAsciiPrefix(data, i, KICAD_PCB_BYTES)
    }

    fun isBoardTextExtension(fileName: String): Boolean =
        ProjectFiles.pathExtension(fileName) == "nlboard"

    fun isTextExtension(fileName: String): Boolean =
        ProjectFiles.pathExtension(fileName) == "txt"

    /** Replaces the text file's extension with `.kicad_pcb` (e.g. `amp.nlboard` -> `amp.kicad_pcb`). */
    fun boardNameForFile(fileName: String): String {
        val stem = ProjectFiles.fileStem(fileName).trim().trimStart('.')
        return "${stem.ifEmpty { "board" }}.kicad_pcb"
    }

    /** Formats a single conversion issue as `"line L, column C: message"` (or without column/line if 0). */
    fun formatIssue(context: Context, issue: BoardTextIssue): String = when {
        issue.line > 0 && issue.column > 0 ->
            context.tr("line %lld, column %lld: %@", issue.line, issue.column, issue.message)
        issue.line > 0 ->
            context.tr("line %lld: %@", issue.line, issue.message)
        else -> issue.message
    }

    /** Formats all ordered issues (errors first) as newline-separated text for the clipboard. */
    fun formatIssuesForClipboard(context: Context, result: BoardTextResult): String =
        result.orderedIssues.joinToString("\n") { formatIssue(context, it) }

    /** Converts Netloom board text bytes using the embedded footprint library [packHandle] (0 = none). */
    fun convert(packHandle: Long, data: ByteArray): BoardTextResult {
        val raw = NativeCore.boardTextConvert(packHandle, data)
        val boardBytes = raw.getOrNull(0) as? ByteArray
        val ints = raw.getOrNull(1) as? IntArray ?: IntArray(0)
        @Suppress("UNCHECKED_CAST")
        val messages = raw.getOrNull(2) as? Array<String> ?: emptyArray()

        val ok = ints.getOrElse(0) { 0 } != 0
        val counts = BoardTextCounts(
            footprints = ints.getOrElse(1) { 0 },
            nets = ints.getOrElse(2) { 0 },
            tracks = ints.getOrElse(3) { 0 },
            vias = ints.getOrElse(4) { 0 },
            zones = ints.getOrElse(5) { 0 },
        )

        val issueCount = minOf(messages.size, maxOf(0, (ints.size - 6) / 3))
        val issues = ArrayList<BoardTextIssue>(issueCount)
        for (i in 0 until issueCount) {
            val base = 6 + i * 3
            issues.add(
                BoardTextIssue(
                    severity = BoardTextSeverity.fromRaw(ints[base]),
                    line = ints[base + 1],
                    column = ints[base + 2],
                    message = messages[i],
                ),
            )
        }

        return BoardTextResult(
            ok = ok,
            boardBytes = if (ok) boardBytes else null,
            issues = issues,
            counts = counts,
        )
    }

    private fun skipUtf8Bom(data: ByteArray): Int =
        if (data.size >= 3 &&
            data[0] == 0xEF.toByte() &&
            data[1] == 0xBB.toByte() &&
            data[2] == 0xBF.toByte()
        ) {
            3
        } else {
            0
        }

    private fun skipWhitespaceAndComments(data: ByteArray): Int {
        var i = skipUtf8Bom(data)
        val n = data.size
        while (i < n) {
            when (data[i].toInt() and 0xFF) {
                ' '.code, '\t'.code, '\r'.code, '\n'.code, 0x0C -> i++
                ';'.code -> {
                    i++
                    while (i < n && data[i] != '\n'.code.toByte()) i++
                }
                else -> break
            }
        }
        return i
    }

    private fun matchesAsciiPrefix(data: ByteArray, offset: Int, prefix: ByteArray): Boolean {
        if (data.size - offset < prefix.size) return false
        for (j in prefix.indices) {
            if (data[offset + j] != prefix[j]) return false
        }
        return true
    }
}
