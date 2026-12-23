// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.File

class RecoveryTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    // org.json is only a stub on the JVM: the store is tried with a codec of its own
    private fun encode(info: RecoveryInfo): ByteArray {
        val bytes = ByteArrayOutputStream()
        DataOutputStream(bytes).use { out ->
            out.writeUTF(info.id)
            out.writeUTF(info.kind.raw)
            out.writeUTF(info.name)
            out.writeLong(info.date)
            out.writeInt(info.files.size)
            for (entry in info.files) {
                out.writeUTF(entry.name)
                out.writeUTF(entry.role.raw)
                out.writeBoolean(entry.modified)
            }
        }
        return bytes.toByteArray()
    }

    private fun decode(data: ByteArray): RecoveryInfo? = runCatching {
        DataInputStream(ByteArrayInputStream(data)).use { input ->
            val id = input.readUTF()
            val kind = RecoveryInfo.Kind.of(input.readUTF())!!
            val name = input.readUTF()
            val date = input.readLong()
            val files = List(input.readInt()) {
                RecoveryInfo.Entry(input.readUTF(), RecoveryInfo.Role.of(input.readUTF())!!, input.readBoolean())
            }
            RecoveryInfo(id = id, kind = kind, name = name, date = date, files = files)
        }
    }.getOrNull()

    private fun store(root: File) = RecoveryStore(root, ::encode, ::decode)

    private fun info(id: String = RecoveryInfo.newId(), date: Long = 1_000L) = RecoveryInfo(
        id = id,
        kind = RecoveryInfo.Kind.PROJECT,
        name = "board",
        date = date,
        files = listOf(
            RecoveryInfo.Entry("board.kicad_pcb", RecoveryInfo.Role.BOARD, true),
            RecoveryInfo.Entry("sheets/power.kicad_sch", RecoveryInfo.Role.SHEET, false),
        ),
    )

    private val board = "(kicad_pcb (version 20240108) \u00e7\u00fc)".toByteArray()
    private val sheet = ByteArray(70_000) { (it % 251).toByte() }

    @Test
    fun readsBackTheSameBytes() = runBlocking {
        val store = store(tempFolder.newFolder("recovery"))
        val kept = info()
        store.write(kept, listOf(board, sheet)).join()

        val found = store.all()
        assertEquals(listOf(kept), found)
        val files = store.read(found[0])
        assertArrayEquals(board, files[0])
        assertArrayEquals(sheet, files[1])
    }

    @Test
    fun dropsAnUnfinishedNewCopy() = runBlocking {
        val root = tempFolder.newFolder("recovery")
        val store = store(root)
        val kept = info()
        store.write(kept, listOf(board, sheet)).join()

        // ended while writing the next copy: no info.json yet
        val half = File(root, "${kept.id}.new").apply { mkdirs() }
        File(half, "0").writeBytes("half".toByteArray())

        val found = store.all()
        assertEquals(listOf(kept), found)
        assertFalse(half.exists())
        assertArrayEquals(board, store.read(found[0])[0])
    }

    @Test
    fun takesACompleteNewCopy() = runBlocking {
        val root = tempFolder.newFolder("recovery")
        val store = store(root)
        val old = info()
        store.write(old, listOf(board, sheet)).join()

        // ended between writing the new copy and moving it in place
        val newer = old.copy(date = 2_000L)
        val fresh = File(root, "${old.id}.new").apply { mkdirs() }
        File(fresh, "0").writeBytes("newer board".toByteArray())
        File(fresh, "1").writeBytes(sheet)
        File(fresh, "info.json").writeBytes(encode(newer))

        val found = store.all()
        assertEquals(listOf(newer), found)
        assertFalse(fresh.exists())
        assertTrue(File(root, old.id).isDirectory)
        assertArrayEquals("newer board".toByteArray(), store.read(found[0])[0])
    }

    @Test
    fun keepsTheNewestFive() = runBlocking {
        val store = store(tempFolder.newFolder("recovery"))
        val kept = (1..6).map { info(date = it * 1_000L) }
        for (item in kept) {
            store.write(item, listOf(board, sheet)).join()
        }

        val found = store.all()
        assertEquals(kept.drop(1).reversed(), found)
        assertEquals(found, store.all())
    }

    @Test
    fun aRemovedCopyStaysGone() = runBlocking {
        val root = tempFolder.newFolder("recovery")
        val store = store(root)
        val kept = info()
        store.write(kept, listOf(board, sheet))
        store.remove(kept.id).join()

        assertTrue(store.all().isEmpty())
        assertTrue(root.listFiles().orEmpty().isEmpty())
    }
}
