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
import java.io.ByteArrayInputStream
import java.io.File
import java.io.IOException
import java.io.InputStream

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

        override fun openExisting(): InputStream? {
            steps.add("readExisting")
            readExistingError?.let { throw it }
            return content?.let { ByteArrayInputStream(it.copyOf()) }
        }

        override fun save(fileName: String, previous: InputStream): File? {
            steps.add("backup")
            backedUpName = fileName
            val bytes = previous.readBytes()
            backedUpBytes = bytes
            if (!backupSucceeds || bytes.isEmpty()) return null
            return File.createTempFile("netloom", ".backup").apply {
                deleteOnExit()
                writeBytes(bytes)
            }
        }

        override fun write(data: ByteArray) {
            steps.add("write")
            if (writeError != null) {
                content = data.copyOf(minOf(4, data.size))
                throw writeError
            }
            content = data.copyOf()
        }

        override fun holds(data: ByteArray): Boolean {
            steps.add("readBack")
            readBackError?.let { throw it }
            return FileWriter.sameContent(ByteArrayInputStream(readBackOverride ?: content ?: ByteArray(0)), data)
        }

        override fun restore(previous: InputStream) {
            steps.add("restore")
            restoreError?.let { throw it }
            content = previous.readBytes()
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

        // without a backup the bytes are read once more and kept in memory
        assertEquals(listOf("readExisting", "backup", "readExisting", "write", "restore"), store.steps)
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

        assertEquals(listOf("readExisting", "readExisting", "write", "readBack"), store.steps)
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

        assertEquals(listOf("readExisting", "readExisting", "write"), store.steps)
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
                previous = ByteArrayInputStream("snapshot-$i".toByteArray()),
                nowMs = baseMs + i * 1_000L,
            )
            assertNotNull(saved)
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
    @Test
    fun withoutBackupTheOldBytesComeBackFromMemory() {
        val oldBytes = "old content".toByteArray()
        val store = FakeStore(initial = oldBytes, readBackOverride = "corrupted".toByteArray(), backupSucceeds = false)

        try {
            FileWriter.safeOverwrite("new content".toByteArray(), "board.kicad_pcb", store, store, messages)
            fail("Expected IOException")
        } catch (e: IOException) {
            assertEquals(messages.verifyFailed, e.message)
        }

        assertArrayEquals(oldBytes, store.content)
    }

    /** The clock was set back: the newest copy has the oldest name, and it is the one that is needed. */
    @Test
    fun theCopyJustMadeIsNeverPruned() {
        val dir = tempFolder.newFolder("clock")
        val baseMs = 1_770_000_000_000L
        for (i in 0 until 10) {
            BackupStorage.saveToDir(dir, "a.kicad_pcb", ByteArrayInputStream(byteArrayOf(1)), baseMs + i * 1_000L)
        }

        val saved = BackupStorage.saveToDir(dir, "a.kicad_pcb", ByteArrayInputStream(byteArrayOf(7)), baseMs - 86_400_000L)

        assertArrayEquals(byteArrayOf(7), saved!!.readBytes())
        assertEquals(10, dir.listFiles()!!.size)
    }

    @Test
    fun sameContentSeesEveryDifference() {
        val data = ByteArray(200_000) { (it * 31).toByte() }
        fun same(other: ByteArray) = FileWriter.sameContent(ByteArrayInputStream(other), data)

        assertTrue(same(data.copyOf()))
        assertFalse(same(data.copyOf(data.size - 1)))
        assertFalse(same(data.copyOf(data.size + 1)))
        assertFalse(same(ByteArray(0)))
        for (at in listOf(0, 65_535, 65_536, data.size - 1)) {
            assertFalse(same(data.copyOf().also { it[at] = (it[at] + 1).toByte() }))
        }
    }
}
