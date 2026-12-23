// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import java.util.Locale

/**
 * The files of a KiCad or Autodesk Eagle project: its board and/or its schematic, either of which
 * can be viewed and switched between. Pure Kotlin so sorting logic can be unit tested on the JVM.
 */
data class ProjectFiles(
    val name: String,
    val board: NamedFile?,
    val schematic: List<NamedFile>,
    val isEagle: Boolean = false,
    val projectRules: NamedFile? = null,
    val designRules: NamedFile? = null,
    /** Drawing sheets (.kicad_wks): the border and title block the project can ask for. */
    val drawingSheets: List<NamedFile> = emptyList(),
) {
    /** What the core reads for the page: the project file and the drawing sheets. */
    val pageFiles: List<NamedFile> get() = listOfNotNull(projectRules) + drawingSheets
    /** The sheets, then the files for their page. */
    val schematicFiles: List<NamedFile> get() = if (isEagle) schematic else schematic + pageFiles
    val hasBoard: Boolean get() = board != null
    val hasSchematic: Boolean get() = schematic.isNotEmpty()

    companion object {
        /**
         * Sorts files read from a folder or selection into a project; returns `null` when there is
         * no KiCad or Eagle board or schematic among them.
         */
        fun from(
            files: List<NamedFile>,
            name: String,
            eagleKindDetector: (ByteArray) -> Int = NativeCore::dataEagleKind,
        ): ProjectFiles? {
            var schematics = files.filter { pathExtension(it.name) == "kicad_sch" }
            var boards = files.filter { pathExtension(it.name) == "kicad_pcb" }
            val projectStems = linkedSetOf<String>()
            for (file in files) {
                if (pathExtension(file.name) == "kicad_pro") {
                    projectStems.add(fileStem(file.name))
                }
            }
            var isEagle = false

            if (schematics.isEmpty() && boards.isEmpty()) {
                boards = files.filter {
                    pathExtension(it.name) == "brd" && eagleKindDetector(it.data) == EagleKind.BOARD
                }
                schematics = files.filter {
                    pathExtension(it.name) == "sch" && eagleKindDetector(it.data) == EagleKind.SCHEMATIC
                }
                isEagle = true
            }

            if (schematics.isEmpty() && boards.isEmpty()) {
                return null
            }

            // Prefer the board matching the .kicad_pro stem; otherwise the one nearest the top of the folder.
            val board = boards.firstOrNull { fileStem(it.name) in projectStems }
                ?: boards.minWithOrNull(
                    compareBy<NamedFile> { it.name.count { c -> c == '/' } }
                        .thenBy { it.name },
                )

            val title = projectStems.firstOrNull()
                ?: board?.let { fileStem(it.name) }
                ?: name

            if (isEagle && board != null) {
                val boardStem = fileStem(board.name)
                schematics = schematics.sortedWith(
                    compareBy<NamedFile> { if (fileStem(it.name) == boardStem) 0 else 1 }
                        .thenBy { it.name },
                )
            }

            val projectRules = if (!isEagle) {
                if (board != null) {
                    findSibling(files, board.name, "kicad_pro")
                } else {
                    files.filter { pathExtension(it.name) == "kicad_pro" }
                        .minWithOrNull(
                            compareBy<NamedFile> { it.name.count { c -> c == '/' } }
                                .thenBy { it.name },
                        )
                }
            } else {
                null
            }
            val designRules = if (board != null && !isEagle) {
                findSibling(files, board.name, "kicad_dru")
            } else {
                null
            }

            return ProjectFiles(
                name = title,
                board = board,
                schematic = schematics,
                isEagle = isEagle,
                projectRules = projectRules,
                designRules = designRules,
                drawingSheets = files.filter { pathExtension(it.name) == "kicad_wks" },
            )
        }

        /**
         * Derives a clean display name for one or more picked files, e.g. `"board"` for
         * `board-F_Cu.gbr`, `board-B_Cu.gbr`. A single file or folder gives its own stem.
         */
        fun fabricationName(names: List<String>, fallback: String): String {
            if (names.isEmpty()) return fallback
            if (names.size == 1) {
                return fileStem(names[0]).ifEmpty { fallback }
            }

            val stems = names.map { fileStem(it) }
            var prefix = stems[0]
            for (i in 1 until stems.size) {
                val stem = stems[i]
                while (prefix.isNotEmpty() && !stem.startsWith(prefix)) {
                    prefix = prefix.dropLast(1)
                }
            }

            val trimmed = prefix.trim('-', '_', '.', ' ')
            return trimmed.ifEmpty { fallback }
        }

        internal fun lastPathComponent(path: String): String {
            val trimmed = path.trimEnd('/')
            val slash = trimmed.lastIndexOf('/')
            return if (slash >= 0) trimmed.substring(slash + 1) else trimmed
        }

        private fun parentDir(path: String): String {
            val trimmed = path.trimEnd('/')
            val slash = trimmed.lastIndexOf('/')
            return if (slash >= 0) trimmed.substring(0, slash) else ""
        }

        private fun findSibling(files: List<NamedFile>, boardPath: String, extension: String): NamedFile? {
            val dir = parentDir(boardPath)
            val stem = fileStem(boardPath)
            return files.firstOrNull {
                pathExtension(it.name) == extension && parentDir(it.name) == dir && fileStem(it.name) == stem
            } ?: files.firstOrNull {
                pathExtension(it.name) == extension && fileStem(it.name) == stem
            }
        }

        internal fun pathExtension(path: String): String {
            val base = lastPathComponent(path)
            val dot = base.lastIndexOf('.')
            return if (dot > 0 && dot < base.length - 1) {
                base.substring(dot + 1).lowercase(Locale.ROOT)
            } else {
                ""
            }
        }

        internal fun fileStem(path: String): String {
            val base = lastPathComponent(path)
            val dot = base.lastIndexOf('.')
            return if (dot > 0) base.substring(0, dot) else base
        }
    }
}
