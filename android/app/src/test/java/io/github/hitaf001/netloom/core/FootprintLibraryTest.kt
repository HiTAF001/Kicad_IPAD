// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class FootprintLibraryTest {

    private val names = listOf("SOIC-8_3.9x4.9mm", "R_0603_1608Metric", "r_0402", "SOIC-16_3.9x9.9mm", "R_0603")

    @Test
    fun emptySearchListsEverythingInOrder() {
        assertEquals(
            listOf("r_0402", "R_0603", "R_0603_1608Metric", "SOIC-16_3.9x9.9mm", "SOIC-8_3.9x4.9mm"),
            FootprintLibrary.matchingNames(names, "  "),
        )
    }

    @Test
    fun everyWordMustMatchAndShorterNamesGoFirst() {
        assertEquals(listOf("R_0603", "R_0603_1608Metric"), FootprintLibrary.matchingNames(names, "0603 r"))
        assertEquals(listOf("SOIC-8_3.9x4.9mm"), FootprintLibrary.matchingNames(names, "soic 4.9"))
        assertEquals(emptyList<String>(), FootprintLibrary.matchingNames(names, "soic 0603"))
    }

    @Test
    fun footprintIdIsSplitAtTheFirstColon() {
        assertEquals(FootprintId("Package_SO", "SOIC-8"), FootprintId.parse("Package_SO:SOIC-8"))
        assertEquals("Package_SO:SOIC-8", FootprintId("Package_SO", "SOIC-8").toString())
        assertNull(FootprintId.parse("SOIC-8"))
        assertNull(FootprintId.parse(":SOIC-8"))
    }

    @Test
    fun thePickedFolderIsOpenedFirstThenAllLibraries() {
        val all = FootprintLibraryEntry(FootprintLibrary.ALL_NAME, FootprintOrigin.ALL)
        val mine = FootprintLibraryEntry("Mine", FootprintOrigin.FOLDER)
        val packed = FootprintLibraryEntry("Package_SO", FootprintOrigin.PACK)
        val examples = FootprintLibraryEntry(FootprintLibrary.BUILT_IN_NAME, FootprintOrigin.EXAMPLES)

        assertEquals("Mine", FootprintLibraryState(libraries = listOf(all, mine, packed, examples)).firstLibraryName)
        assertEquals(FootprintLibrary.ALL_NAME, FootprintLibraryState(libraries = listOf(all, packed, examples)).firstLibraryName)
        assertEquals(FootprintLibrary.BUILT_IN_NAME, FootprintLibraryState().firstLibraryName)
    }
}
