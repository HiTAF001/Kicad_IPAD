// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

/** Paper and title block of a board or a sheet (KiCad's File > Page Settings). */
data class PageSettings(
    /** KiCad's name; [CUSTOM] = its own [width] and [height]. */
    val paper: String = "A4",
    /** mm, as the page lies. */
    val width: Double = 297.0,
    val height: Double = 210.0,
    val title: String = "",
    val date: String = "",
    val revision: String = "",
    val company: String = "",
    val comments: List<String> = List(COMMENTS) { "" },
) {
    /** In the order of KP_PAGE_*. */
    val texts: Array<String> get() = (listOf(paper, title, date, revision, company) + comments).toTypedArray()

    companion object {
        const val CUSTOM = "User"
        const val COMMENTS = 9

        /** KiCad's paper sizes, the size of one's own last. */
        val papers: List<String> by lazy { NativeCore.paperNames().toList() }

        /** mm, on its long side; null for a size of one's own. */
        fun paperSize(name: String): Pair<Double, Double>? =
            NativeCore.paperSize(name)?.takeIf { it.size == 2 }?.let { it[0] to it[1] }
    }
}

/** Paper and title block of the board or the open sheet. */
fun LoadedBoard.pageSettings(): PageSettings? = withHandleOrNull { h ->
    val texts = NativeCore.pageTexts(h)
    val size = NativeCore.pageSize(h)

    PageSettings(
        paper = texts[0],
        width = size[0],
        height = size[1],
        title = texts[1],
        date = texts[2],
        revision = texts[3],
        company = texts[4],
        comments = texts.drop(5).take(PageSettings.COMMENTS),
    )
}

/** The drawing sheet file of the project ("": KiCad's own), and why it is not used. */
fun LoadedBoard.drawingSheet(): Pair<String, String> =
    withHandleOrNull { h -> NativeCore.drawingSheet(h).let { it[0] to it[1] } } ?: ("" to "")

/** The project file and drawing sheets of a board, for the border and title block of its pages. */
fun LoadedBoard.setProject(files: List<NamedFile>, name: String) {
    withHandleOrNull { h ->
        NativeCore.setProject(
            h,
            Array(files.size) { files[it].name },
            Array(files.size) { files[it].data },
            name,
        )
    }
}
