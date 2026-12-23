// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertNull
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.InputStream

/** Reading files of any size, from providers that say how long a file is, do not say it, or are wrong. */
class ReadWholeTest {

    /** Says [said] bytes are there and gives at most [step] at a time. */
    private class Provider(data: ByteArray, private val said: Int, private val step: Int) : InputStream() {
        private val inner = ByteArrayInputStream(data)
        override fun available(): Int = said
        override fun read(): Int = inner.read()
        override fun read(b: ByteArray, off: Int, len: Int): Int = inner.read(b, off, minOf(len, step))
    }

    private fun bytes(size: Int) = ByteArray(size) { (it * 7 + it / 251).toByte() }

    @Test
    fun everySizeWithEveryAnswer() {
        val piece = 1024 * 1024
        for (size in listOf(0, 1, 2, 65_536, piece - 1, piece, piece + 1, piece + 2, 2 * piece + 5)) {
            val data = bytes(size)
            for (said in setOf(0, 1, size / 2, maxOf(size - 1, 0), size, size + 1, size + 5_000)) {
                for (step in listOf(4_093, Int.MAX_VALUE)) {
                    assertArrayEquals("size $size, said $said", data, readWhole(Provider(data, said, step)))
                }
            }
        }
    }

    @Test
    fun theLimitCountsWhatIsThere() {
        val data = bytes(10_000)
        for (said in listOf(0, 10_000)) {
            assertArrayEquals(data, readWhole(Provider(data, said, 999), maxBytes = 10_000L))
            assertNull(readWhole(Provider(data, said, 999), maxBytes = 9_999L))
        }
        assertArrayEquals(ByteArray(0), readWhole(Provider(ByteArray(0), 0, 1), maxBytes = 0L))
        assertNull(readWhole(Provider(bytes(1), 0, 1), maxBytes = 0L))
    }
}
