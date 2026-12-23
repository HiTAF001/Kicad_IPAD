// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import java.io.File
import java.io.IOException
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** The parts of a one-file project that need no Android and no core. */
class ProjectContainerTest {
    @get:Rule
    val temp = TemporaryFolder()

    @Test
    fun filesKeepTheirFoldersAndContent() {
        val folder = File(temp.root, "work")
        ProjectContainer.write(
            listOf(
                NamedFile("board.kicad_pcb", byteArrayOf(1, 2, 3)),
                NamedFile("lib.pretty/R 0402.kicad_mod", byteArrayOf(4)),
                NamedFile("3d/a/b/part.step", ByteArray(0)),
            ),
            folder,
        )
        assertArrayEquals(byteArrayOf(1, 2, 3), File(folder, "board.kicad_pcb").readBytes())
        assertArrayEquals(byteArrayOf(4), File(folder, "lib.pretty/R 0402.kicad_mod").readBytes())
        assertEquals(0L, File(folder, "3d/a/b/part.step").length())
        assertTrue(File(folder, "3d/a/b/part.step").exists())
    }

    @Test
    fun nothingIsWrittenOutsideTheFolder() {
        val folder = File(temp.root, "work")
        for (name in listOf("../out.txt", "a/../../out.txt")) {
            assertThrows(IOException::class.java) {
                ProjectContainer.write(listOf(NamedFile(name, byteArrayOf(1))), folder)
            }
        }
        assertFalse(File(temp.root, "out.txt").exists())
    }

    @Test
    fun knowsItsOwnFilesAndLeftovers() {
        assertTrue(ProjectContainer.isProjectFile("Amplifier.NETLOOM"))
        assertFalse(ProjectContainer.isProjectFile("netloom.zip"))
        assertTrue(ProjectArchive.isLeftover("~board.kicad_pcb.lck"))
        assertTrue(ProjectArchive.isLeftover("fp-info-cache"))
        assertTrue(ProjectArchive.isLeftover("old.netloom"))
        assertFalse(ProjectArchive.isLeftover("board.kicad_pro"))
    }
}
