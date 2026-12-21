// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ProjectFilesTest {

    private fun file(name: String, content: String = "x"): NamedFile =
        NamedFile(name = name, data = content.toByteArray())

    @Test
    fun prefersBoardMatchingKicadProStem() {
        val files = listOf(
            file("a_other.kicad_pcb"),
            file("sub/main.kicad_pcb"),
            file("main.kicad_pro"),
            file("main.kicad_sch"),
            file("sub/sheet.kicad_sch"),
        )

        val project = ProjectFiles.from(files, name = "folder") { EagleKind.NONE }

        assertNotNull(project)
        assertEquals("main", project!!.name)
        assertEquals("sub/main.kicad_pcb", project.board?.name)
        assertEquals(2, project.schematic.size)
        assertFalse(project.isEagle)
        assertTrue(project.hasBoard)
        assertTrue(project.hasSchematic)
    }

    @Test
    fun picksShallowestBoardThenAlphabeticalWhenNoProFile() {
        val files = listOf(
            file("deep/nested/alpha.kicad_pcb"),
            file("sub/zebra.kicad_pcb"),
            file("sub/beta.kicad_pcb"),
        )

        val project = ProjectFiles.from(files, name = "fallback") { EagleKind.NONE }

        assertNotNull(project)
        assertEquals("beta", project!!.name)
        assertEquals("sub/beta.kicad_pcb", project.board?.name)
        assertFalse(project.hasSchematic)
    }

    @Test
    fun schematicOnlyProjectUsesFolderName() {
        val files = listOf(
            file("root.kicad_sch"),
            file("power.KICAD_SCH"),
        )

        val project = ProjectFiles.from(files, name = "MyProject") { EagleKind.NONE }

        assertNotNull(project)
        assertEquals("MyProject", project!!.name)
        assertNull(project.board)
        assertEquals(2, project.schematic.size)
        assertTrue(project.hasSchematic)
    }

    @Test
    fun eagleProjectSortsMatchingSchematicFirst() {
        val files = listOf(
            file("aaa.sch", "EAGLE_SCH"),
            file("amp.brd", "EAGLE_BRD"),
            file("amp.sch", "EAGLE_SCH"),
            file("notes.brd", "NOT_EAGLE"),
        )
        val detector: (ByteArray) -> Int = { bytes ->
            when (bytes.decodeToString()) {
                "EAGLE_BRD" -> EagleKind.BOARD
                "EAGLE_SCH" -> EagleKind.SCHEMATIC
                else -> EagleKind.NONE
            }
        }

        val project = ProjectFiles.from(files, name = "EagleDir", eagleKindDetector = detector)

        assertNotNull(project)
        assertTrue(project!!.isEagle)
        assertEquals("amp", project.name)
        assertEquals("amp.brd", project.board?.name)
        assertEquals(listOf("amp.sch", "aaa.sch"), project.schematic.map { it.name })
    }

    @Test
    fun returnsNullForGerberOrUnrelatedFiles() {
        val files = listOf(
            file("board-F_Cu.gbr"),
            file("board-B_Cu.gbr"),
            file("board.drl"),
            file(".hidden"),
        )

        val project = ProjectFiles.from(files, name = "gerbers") { EagleKind.NONE }
        assertNull(project)
    }

    @Test
    fun fabricationNameExtractsCommonPrefixAndFallsBack() {
        assertEquals(
            "board",
            ProjectFiles.fabricationName(listOf("board-F_Cu.gbr", "board-B_Cu.gbr", "board.drl"), "Gerber files"),
        )
        assertEquals(
            "single_zip",
            ProjectFiles.fabricationName(listOf("path/to/single_zip.zip"), "Gerber files"),
        )
        assertEquals(
            "Gerber files",
            ProjectFiles.fabricationName(listOf("alpha.gbr", "beta.drl"), "Gerber files"),
        )
    }

    @Test
    fun extensionAndStemHandleDotsAndPaths() {
        assertEquals("kicad_pcb", ProjectFiles.pathExtension("dir.with.dot/MyBoard.KICAD_PCB"))
        assertEquals("", ProjectFiles.pathExtension("dir.with.dot/noext"))
        assertEquals("", ProjectFiles.pathExtension(".hidden"))
        assertEquals("MyBoard", ProjectFiles.fileStem("dir/MyBoard.kicad_pcb"))
        assertEquals(".hidden", ProjectFiles.fileStem(".hidden"))
    }

    @Test
    fun findsSiblingProjectAndDesignRuleFilesInBoardDirectory() {
        val files = listOf(
            file("board/amp.kicad_pcb"),
            file("board/amp.kicad_pro", "{}"),
            file("board/amp.kicad_dru", "(version 1)"),
            file("other/amp.kicad_pro", "{\"other\":true}"),
            file("other/amp.kicad_dru", "(version 1) other"),
        )

        val project = ProjectFiles.from(files, name = "root") { EagleKind.NONE }

        assertNotNull(project)
        assertEquals("board/amp.kicad_pro", project!!.projectRules?.name)
        assertEquals("board/amp.kicad_dru", project.designRules?.name)
    }

    @Test
    fun fallsBackToMatchingStemWhenRulesFileInDifferentFolder() {
        val files = listOf(
            file("pcb/main.kicad_pcb"),
            file("main.kicad_pro", "{}"),
            file("rules/main.kicad_dru", "(version 1)"),
        )

        val project = ProjectFiles.from(files, name = "root") { EagleKind.NONE }

        assertNotNull(project)
        assertEquals("main.kicad_pro", project!!.projectRules?.name)
        assertEquals("rules/main.kicad_dru", project.designRules?.name)
    }

    @Test
    fun schematicOnlyKeepsProjectFileForErcButNoDesignRules() {
        val schOnly = ProjectFiles.from(
            listOf(file("main.kicad_sch"), file("main.kicad_pro"), file("main.kicad_dru")),
            name = "sch",
        ) { EagleKind.NONE }
        assertNotNull(schOnly)
        assertEquals("main.kicad_pro", schOnly!!.projectRules?.name)
        assertNull(schOnly.designRules)
    }
}
