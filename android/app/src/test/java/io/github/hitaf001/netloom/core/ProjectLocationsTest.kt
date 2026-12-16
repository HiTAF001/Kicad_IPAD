// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ProjectLocationsTest {

    private val treeA = "content://com.android.externalstorage.documents/tree/primary%3AProjects"
    private val treeB = "content://com.android.externalstorage.documents/tree/primary%3ALibraries"
    private val localFile = "file:///data/user/0/io.github.hitaf001.netloom/files/Netloom%20samples"

    @Test
    fun releasesWhenNothingElseUsesTreeUri() {
        assertTrue(
            shouldReleaseTreePermission(
                removedTreeUri = treeA,
                remainingLocationTreeUris = listOf(treeB),
                remainingRecentTreeUris = listOf(treeB),
                libraryTreeUri = treeB,
                openProjectTreeUris = listOf(treeB),
            ),
        )
    }

    @Test
    fun keepsLocalOrEmptyUris() {
        assertFalse(
            shouldReleaseTreePermission(
                removedTreeUri = localFile,
                remainingLocationTreeUris = emptyList(),
                remainingRecentTreeUris = emptyList(),
                libraryTreeUri = null,
                openProjectTreeUris = emptyList(),
            ),
        )
        assertFalse(
            shouldReleaseTreePermission(
                removedTreeUri = "",
                remainingLocationTreeUris = emptyList(),
                remainingRecentTreeUris = emptyList(),
                libraryTreeUri = null,
                openProjectTreeUris = emptyList(),
            ),
        )
    }

    @Test
    fun keepsWhenAnotherLocationUsesSameTreeUri() {
        assertFalse(
            shouldReleaseTreePermission(
                removedTreeUri = treeA,
                remainingLocationTreeUris = listOf(treeB, treeA),
                remainingRecentTreeUris = emptyList(),
                libraryTreeUri = null,
                openProjectTreeUris = emptyList(),
            ),
        )
    }

    @Test
    fun keepsWhenRecentItemUsesSameTreeUri() {
        assertFalse(
            shouldReleaseTreePermission(
                removedTreeUri = treeA,
                remainingLocationTreeUris = emptyList(),
                remainingRecentTreeUris = listOf(treeA),
                libraryTreeUri = null,
                openProjectTreeUris = emptyList(),
            ),
        )
    }

    @Test
    fun keepsWhenFootprintLibraryUsesSameTreeUri() {
        assertFalse(
            shouldReleaseTreePermission(
                removedTreeUri = treeA,
                remainingLocationTreeUris = emptyList(),
                remainingRecentTreeUris = emptyList(),
                libraryTreeUri = treeA,
                openProjectTreeUris = emptyList(),
            ),
        )
    }

    @Test
    fun keepsWhenOpenProjectUsesSameTreeUri() {
        assertFalse(
            shouldReleaseTreePermission(
                removedTreeUri = treeA,
                remainingLocationTreeUris = emptyList(),
                remainingRecentTreeUris = emptyList(),
                libraryTreeUri = null,
                openProjectTreeUris = listOf(treeB, treeA),
            ),
        )
    }
}
