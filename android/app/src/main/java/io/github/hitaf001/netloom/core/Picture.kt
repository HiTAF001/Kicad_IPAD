// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorSpace
import android.graphics.ImageDecoder
import android.graphics.Paint
import android.graphics.Typeface
import android.net.Uri
import android.os.Build
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import io.github.hitaf001.netloom.tr
import java.nio.ByteBuffer
import kotlin.math.max
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/*
 * A picture (logo, drawing) as polygons of a footprint, KiCad's Image Converter. The core follows the edges
 * (core/src/picture.cpp); ui/PictureViews.kt draws it. Matches App/PictureViews.swift.
 */

/** The board layers the picture goes on. */
enum class PictureLayer(val layers: String) {
    SILKSCREEN("F.SilkS"),
    COPPER("F.Cu"),
    BARE_COPPER("F.Cu,F.Mask"),
    MASK("F.Mask"),
    ;

    fun title(context: Context): String = when (this) {
        SILKSCREEN -> context.tr("Silkscreen")
        COPPER -> context.tr("Copper")
        BARE_COPPER -> context.tr("Bare copper")
        MASK -> context.tr("Opening in the solder mask")
    }
}

data class PictureSettings(
    /** Darker pixels are drawn, 1 to 255. */
    val threshold: Int = 128,
    val inverted: Boolean = false,
    /** mm, of what is drawn. */
    val width: Double = 20.0,
    /** mm2: smaller pieces and holes are left out. */
    val speck: Double = 0.01,
)

/** What is left of the picture on the board, in mm around its middle, y down. */
class TracedPicture(
    val width: Double,
    val height: Double,
    val points: Int,
    /** Share of the area in lines under 0.15 mm. */
    val thin: Double,
    /** Outlines and holes as x, y, x, y ..., to be filled even-odd. */
    val lines: Array<FloatArray>,
)

/** Owns a kp_picture; one call at a time. */
private class PictureHandle(private var pointer: Long) {
    /** null once closed. */
    @Synchronized
    fun <T> use(action: (Long) -> T): T? = if (pointer == 0L) null else action(pointer)

    @Synchronized
    fun close() {
        if (pointer != 0L) NativeCore.pictureFree(pointer)
        pointer = 0L
    }
}

/** Used on the main thread; the edges are followed in the background. */
class PictureModel(private val scope: CoroutineScope) : AutoCloseable {
    var settings by mutableStateOf(PictureSettings())
        private set
    var traced by mutableStateOf<TracedPicture?>(null)
        private set
    var error by mutableStateOf<String?>(null)
        private set
    var loading by mutableStateOf(false)
        private set
    var hasPicture by mutableStateOf(false)
        private set
    var layer by mutableStateOf(PictureLayer.SILKSCREEN)
    var back by mutableStateOf(false)

    private var handle: PictureHandle? = null
    private var name = ""
    private var tracing: Job? = null

    fun load(context: Context, uri: Uri) {
        val file = FileReader.displayName(context, uri).substringBeforeLast('.')
        // photos have numbers for names
        load(context, file.takeUnless { n -> n.isBlank() || n.all { it.isDigit() } } ?: "Picture") { decode(context, uri) }
    }

    /** Automatic pictures: a logo of letters, a ring and a dot. */
    fun loadDemo(context: Context) = load(context, "Netloom") { demo() }

    /** A new picture keeps the width; the threshold and the side that is drawn are its own. */
    private fun load(context: Context, name: String, read: () -> Bitmap) {
        loading = true
        error = null
        scope.launch {
            val next = withContext(Dispatchers.Default) {
                runCatching {
                    val bitmap = read()
                    val pixels = ByteBuffer.allocate(bitmap.byteCount)
                    bitmap.copyPixelsToBuffer(pixels)
                    val pointer = NativeCore.pictureCreate(pixels.array(), bitmap.width, bitmap.height)
                    Triple(pointer, NativeCore.pictureThreshold(pointer), NativeCore.pictureLightOnDark(pointer))
                }.getOrNull()?.takeIf { it.first != 0L }
            }
            loading = false
            if (next == null) {
                error = context.tr("The picture could not be read.")
                return@launch
            }
            handle?.close()
            handle = PictureHandle(next.first)
            this@PictureModel.name = name
            hasPicture = true
            change(settings.copy(threshold = next.second, inverted = next.third))
        }
    }

    fun change(next: PictureSettings) {
        settings = next
        val source = handle ?: return
        tracing?.cancel()
        tracing = scope.launch {
            // a moment, so that a moving slider does not start a job for every step
            delay(60L)
            val result = withContext(Dispatchers.Default) {
                runCatching {
                    source.use { p ->
                        val info = DoubleArray(4)
                        val lines = NativeCore.pictureTrace(p, next.threshold, next.inverted, next.width, next.speck, info)
                        TracedPicture(info[0], info[1], info[2].toInt(), info[3], lines)
                    }
                }
            }
            traced = result.getOrNull()
            error = result.exceptionOrNull()?.message
        }
    }

    fun automaticThreshold() {
        handle?.use { NativeCore.pictureThreshold(it) }?.let { change(settings.copy(threshold = it)) }
    }

    /** A .kicad_mod file with the settings as they are. */
    fun footprint(then: (ByteArray) -> Unit) {
        val source = handle ?: return
        val s = settings
        val layers = layer.layers
        scope.launch {
            withContext(Dispatchers.Default) {
                runCatching {
                    source.use { NativeCore.pictureFootprint(it, s.threshold, s.inverted, s.width, s.speck, name, layers) }
                }.getOrNull()
            }?.let(then)
        }
    }

    override fun close() {
        tracing?.cancel()
        handle?.close()
        handle = null
    }

    private companion object {
        /** More than a board can show. */
        const val MAX_SIZE = 2048

        /** Upright (from Android 9 on), and at most [MAX_SIZE] pixels a side. */
        fun decode(context: Context, uri: Uri): Bitmap {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                return ImageDecoder.decodeBitmap(ImageDecoder.createSource(context.contentResolver, uri)) { decoder, info, _ ->
                    decoder.allocator = ImageDecoder.ALLOCATOR_SOFTWARE
                    decoder.setTargetColorSpace(ColorSpace.get(ColorSpace.Named.SRGB))
                    val largest = max(info.size.width, info.size.height)
                    if (largest > MAX_SIZE) {
                        decoder.setTargetSize(
                            max(1, info.size.width * MAX_SIZE / largest),
                            max(1, info.size.height * MAX_SIZE / largest),
                        )
                    }
                }.plain()
            }

            fun open() = checkNotNull(context.contentResolver.openInputStream(uri))
            val options = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            open().use { BitmapFactory.decodeStream(it, null, options) }
            options.inSampleSize = 1
            while (max(options.outWidth, options.outHeight) / options.inSampleSize > MAX_SIZE) options.inSampleSize *= 2
            options.inJustDecodeBounds = false
            return checkNotNull(open().use { BitmapFactory.decodeStream(it, null, options) }).plain()
        }

        /** 4 bytes per pixel: some pictures come with other ones. */
        private fun Bitmap.plain(): Bitmap =
            if (config == Bitmap.Config.ARGB_8888) this else checkNotNull(copy(Bitmap.Config.ARGB_8888, false))

        fun demo(): Bitmap {
            val bitmap = Bitmap.createBitmap(1200, 360, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(bitmap)
            val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.BLACK }
            canvas.drawColor(Color.WHITE)
            canvas.drawCircle(170f, 180f, 35f, paint)
            paint.style = Paint.Style.STROKE
            paint.strokeWidth = 40f
            canvas.drawCircle(170f, 180f, 120f, paint)
            paint.style = Paint.Style.FILL
            paint.textSize = 190f
            paint.typeface = Typeface.DEFAULT_BOLD
            canvas.drawText("Netloom", 350f, 245f, paint)
            return bitmap
        }
    }
}
