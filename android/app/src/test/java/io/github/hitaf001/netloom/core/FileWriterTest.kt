// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.IOException

class FileWriterTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    private val messages = SafeWriteMessages(
        writeFailed = "The file could not be written.",
        verifyFailed = "The saved file did not match what was written.",
        restoreFailedWithBackup = "The previous file could not be restored either. A backup copy is kept in the app.",
        restoreFailedNoBackup = "The previous file could not be restored either.",
    )

    private class FakeStore(
        initial: ByteArray? = "original board".toByteArray(),
        private val readExistingError: Exception? = null,
        private val writeError: Exception? = null,
        private val readBackError: Exception? = null,
        private val readBackOverride: ByteArray? = null,
        private val restoreError: Exception? = null,
        private val backupSucceeds: Boolean = true,
    ) : DocumentIO, BackupSink {
        val steps = ArrayList<String>()
        var content: ByteArray? = initial?.copyOf()
        var backedUpName: String? = null
        var backedUpBytes: ByteArray? = null

        override fun readExisting(): ByteArray? {
            steps.add("readExisting")
            readExistingError?.let { throw it }
            return content?.copyOf()
        }

        override fun save(fileName: String, data: ByteArray): Boolean {
            steps.add("backup")
            backedUpName = fileName
            backedUpBytes = data.copyOf()
            return backupSucceeds
        }

        override fun write(data: ByteArray) {
            steps.add("write")
            if (writeError != null) {
                content = data.copyOf(minOf(4, data.size))
                throw writeError
            }
            content = data.copyOf()
        }

        override fun readBack(): ByteArray {
            steps.add("readBack")
            readBackError?.let { throw it }
            return (readBackOverride ?: content ?: ByteArray(0)).copyOf()
        }

        override fun restore(data: ByteArray) {
            steps.add("restore")
            restoreError?.let { throw it }
            content = data.copyOf()
        }
    }

    @Test
    fun successBacksUpWritesAndVerifiesInOrder() {
        val oldBytes = "old content".toByteArray()
        val newBytes = "new content".toByteArray()
        val store = FakeStore(initial = oldBytes)

        FileWriter.safeOverwrite(
            data = newBytes,
            fileName = "board.kicad_pcb",
            io = store,
            backup = store,
            messages = messages,
        )

        assertEquals(listOf("readExisting", "backup", "write", "readBack"), store.steps)
        assertArrayEquals(newBytes, store.content)
        assertEquals("board.kicad_pcb", store.backedUpName)
        assertArrayEquals(oldBytes, store.backedUpBytes)
    }

    @Test
    fun writeFailureRestoresOldBytesInOrder() {
        val oldBytes = "old content".toByteArray()
        val newBytes = "new content".toByteArray()
        val store = FakeStore(
            initial = oldBytes,
            writeError = IOException("Disk full"),
        )

        try {
            FileWriter.safeOverwrite(
                data = newBytes,
                fileName = "board.kicad_pcb",
                io = store,
                backup = store,
                messages = messages,
            )
            fail("Expected IOException")
        } catch (e: IOException) {
            assertEquals("Disk full", e.message)
        }

        assertEquals(listOf("readExisting", "backup", "write", "restore"), store.steps)
        assertArrayEquals(oldBytes, store.content)
        assertArrayEquals(oldBytes, store.backedUpBytes)
    }

    @Test
    fun restoreFailureReportsBackupWhenBackupSucceeded() {
        val oldBytes = "old content".toByteArray()
        val newBytes = "new content".toByteArray()
        val store = FakeStore(
            initial = oldBytes,
            writeError = IOException("Disk full"),
            restoreError = IOException("Provider disconnected"),
            backupSucceeds = true,
        )

        try {
            FileWriter.safeOverwrite(
                data = newBytes,
                fileName = "board.kicad_pcb",
                io = store,
                backup = store,
                messages = messages,
            )
            fail("Expected IOException")
        } catch (e: IOException) {
            val msg = e.message.orEmpty()
            assertTrue(msg.contains("Disk full"))
            assertTrue(msg.contains(messages.restoreFailedWithBackup))
        }

        assertEquals(listOf("readExisting", "backup", "write", "restore"), store.steps)
        assertArrayEquals(oldBytes, store.backedUpBytes)
    }

    @Test
    fun restoreFailureDoesNotClaimBackupWhenBackupFailed() {
        val oldBytes = "old content".toByteArray()
        val newBytes = "new content".toByteArray()
        val store = FakeStore(
            initial = oldBytes,
            writeError = IOException("Disk full"),
            restoreError = IOException("Provider disconnected"),
            backupSucceeds = false,
        )

        try {
            FileWriter.safeOverwrite(
                data = newBytes,
                fileName = "board.kicad_pcb",
                io = store,
                backup = store,
                messages = messages,
            )
            fail("Expected IOException")
        } catch (e: IOException) {
            val msg = e.message.orEmpty()
            assertTrue(msg.contains("Disk full"))
            assertTrue(msg.contains(messages.restoreFailedNoBackup))
            assertFalse(msg.contains(messages.restoreFailedWithBackup))
        }

        assertEquals(listOf("readExisting", "backup", "write", "restore"), store.steps)
    }

    @Test
    fun wrongContentOnReadBackRestoresOldBytesAndFails() {
        val oldBytes = "old content".toByteArray()
        val newBytes = "new content".toByteArray()
        val store = FakeStore(
            initial = oldBytes,
            readBackOverride = "corrupted".toByteArray(),
        )

        try {
            FileWriter.safeOverwrite(
                data = newBytes,
                fileName = "board.kicad_pcb",
                io = store,
                backup = store,
                messages = messages,
            )
            fail("Expected IOException")
        } catch (e: IOException) {
            assertEquals(messages.verifyFailed, e.message)
        }

        assertEquals(listOf("readExisting", "backup", "write", "readBack", "restore"), store.steps)
        assertArrayEquals(oldBytes, store.content)
    }

    @Test
    fun readBackExceptionIsNotAFailure() {
        val oldBytes = "old content".toByteArray()
        val newBytes = "new content".toByteArray()
        val store = FakeStore(
            initial = oldBytes,
            readBackError = IOException("Provider busy"),
        )

        FileWriter.safeOverwrite(
            data = newBytes,
            fileName = "board.kicad_pcb",
            io = store,
            backup = store,
            messages = messages,
        )

        assertEquals(listOf("readExisting", "backup", "write", "readBack"), store.steps)
        assertArrayEquals(newBytes, store.content)
    }

    @Test
    fun unreadableOldBytesContinuesWithoutBackup() {
        val newBytes = "new content".toByteArray()
        val store = FakeStore(
            initial = "unreachable".toByteArray(),
            readExistingError = IOException("Cannot read"),
        )

        FileWriter.safeOverwrite(
            data = newBytes,
            fileName = "board.kicad_pcb",
            io = store,
            backup = store,
            messages = messages,
        )

        assertEquals(listOf("readExisting", "write", "readBack"), store.steps)
        assertArrayEquals(newBytes, store.content)
    }

    @Test
    fun writeFailureWithUnreadableOldBytesDoesNotClaimBackup() {
        val newBytes = "new content".toByteArray()
        val store = FakeStore(
            initial = "unreachable".toByteArray(),
            readExistingError = IOException("Cannot read"),
            writeError = IOException("Write error"),
        )

        try {
            FileWriter.safeOverwrite(
                data = newBytes,
                fileName = "board.kicad_pcb",
                io = store,
                backup = store,
                messages = messages,
            )
            fail("Expected IOException")
        } catch (e: IOException) {
            assertEquals("Write error", e.message)
        }

        assertEquals(listOf("readExisting", "write"), store.steps)
    }

    @Test
    fun writeAccessDeniedIsRethrownWithoutRestoring() {
        val oldBytes = "old content".toByteArray()
        val newBytes = "new content".toByteArray()
        val store = FakeStore(
            initial = oldBytes,
            writeError = WriteAccessDeniedException("Read-only"),
        )

        try {
            FileWriter.safeOverwrite(
                data = newBytes,
                fileName = "board.kicad_pcb",
                io = store,
                backup = store,
                messages = messages,
            )
            fail("Expected WriteAccessDeniedException")
        } catch (e: WriteAccessDeniedException) {
            assertEquals("Read-only", e.message)
        }

        assertEquals(listOf("readExisting", "backup", "write"), store.steps)
    }

    @Test
    fun allowEmptyPermitsWritingEmptyDocument() {
        val store = FakeStore(initial = "old".toByteArray())

        try {
            FileWriter.safeOverwrite(
                data = ByteArray(0),
                fileName = "rules.kicad_dru",
                io = store,
                backup = store,
                messages = messages,
                allowEmpty = false,
            )
            fail("Expected IOException for empty data")
        } catch (_: IOException) {
            assertTrue(store.steps.isEmpty())
        }

        FileWriter.safeOverwrite(
            data = ByteArray(0),
            fileName = "rules.kicad_dru",
            io = store,
            backup = store,
            messages = messages,
            allowEmpty = true,
        )

        assertEquals(listOf("readExisting", "backup", "write", "readBack"), store.steps)
        assertArrayEquals(ByteArray(0), store.content)
    }

    @Test
    fun backupStorageKeepsNewestTenWithDateAndFileName() {
        val dir = tempFolder.newFolder("backup")
        val baseMs = 1_770_000_000_000L

        for (i in 0 until 15) {
            val saved = BackupStorage.saveToDir(
                backupDir = dir,
                fileName = "sub/board_$i.kicad_pcb",
                data = "snapshot-$i".toByteArray(),
                nowMs = baseMs + i * 1_000L,
            )
            assertTrue(saved)
        }

        val files = dir.listFiles()?.sortedBy { it.name }
        assertNotNull(files)
        assertEquals(10, files!!.size)

        val pattern = Regex("""\d{8}-\d{6}-\d{3}-\d{6}_board_(\d+)\.kicad_pcb""")
        for (idx in 0 until 10) {
            val expectedNum = idx + 5
            val f = files[idx]
            val match = pattern.matchEntire(f.name)
            assertNotNull("Unexpected backup file name: ${f.name}", match)
            assertEquals(expectedNum.toString(), match!!.groupValues[1])
            assertEquals("snapshot-$expectedNum", f.readText())
        }
    }
}
