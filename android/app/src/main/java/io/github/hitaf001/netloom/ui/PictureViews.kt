// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import android.content.ActivityNotFoundException
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathFillType
import androidx.compose.ui.graphics.drawscope.withTransform
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import io.github.hitaf001.netloom.core.PictureLayer
import io.github.hitaf001.netloom.core.PictureModel
import io.github.hitaf001.netloom.core.TracedPicture
import io.github.hitaf001.netloom.tr
import java.util.Locale
import kotlin.math.min
import kotlin.math.roundToInt

/** As it looks on a green board. */
private val PictureLayer.color: Color
    get() = when (this) {
        PictureLayer.SILKSCREEN -> Color(0xFFF2F2ED)
        PictureLayer.COPPER -> Color(0xFF29804A)
        PictureLayer.BARE_COPPER -> Color(0xFFD9A852)
        PictureLayer.MASK -> Color(0xFFC7B885)
    }

/** A logo or drawing for the board; matches `PictureSheet` in `App/PictureViews.swift`. */
@Composable
fun PictureDialog(
    model: PictureModel,
    isWide: Boolean,
    canPlace: Boolean,
    demo: Boolean,
    onPlace: (ByteArray, Boolean) -> Unit,
    onFootprint: (ByteArray) -> Unit,
    onDismiss: () -> Unit,
) {
    val context = LocalContext.current
    val photos = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri ->
        uri?.let { model.load(context, it) }
    }
    val files = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        uri?.let { model.load(context, it) }
    }

    LaunchedEffect(Unit) {
        if (demo && !model.hasPicture) model.loadDemo(context)
    }

    Dialog(
        onDismissRequest = onDismiss,
        properties = DialogProperties(usePlatformDefaultWidth = false, dismissOnClickOutside = false),
    ) {
        ShrinkForKeyboard()

        Surface(
            modifier = if (isWide) {
                Modifier.widthIn(max = 640.dp).fillMaxWidth(0.9f).fillMaxHeight(0.92f)
            } else {
                Modifier.fillMaxSize()
            },
            shape = RoundedCornerShape(if (isWide) 24.dp else 0.dp),
            color = MaterialTheme.colorScheme.surface,
        ) {
            Column(modifier = Modifier.imePadding()) {
                Row(
                    modifier = Modifier.fillMaxWidth().padding(start = 16.dp, end = 8.dp, top = 4.dp, bottom = 4.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = tr("Picture on the board"),
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier.weight(1f),
                    )
                    TextButton(onClick = onDismiss) { Text(tr("Cancel")) }
                }
                HorizontalDivider()

                Column(
                    modifier = Modifier.weight(1f).verticalScroll(rememberScrollState()).padding(16.dp),
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    model.traced?.let { PictureDrawing(it, model.layer.color) }
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        SourceButton(tr("Choose from Photos"), Modifier.weight(1f)) {
                            photos.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly))
                        }
                        SourceButton(tr("Choose from Files"), Modifier.weight(1f)) { files.launch(arrayOf("image/*")) }
                    }
                    if (model.loading) LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
                    model.error?.takeIf { it.isNotEmpty() }?.let { Warning(it) }
                    Note(tr("The picture becomes shapes on the board. Logos and drawings with clear edges come out best."))

                    if (model.hasPicture) {
                        Settings(model)
                        model.traced?.let { Result(it) }
                        Actions(model, canPlace, onPlace, onFootprint)
                    }
                }
            }
        }
    }
}

/** (a device may have no app that shows files) */
@Composable
private fun SourceButton(text: String, modifier: Modifier, open: () -> Unit) {
    OutlinedButton(
        onClick = {
            try {
                open()
            } catch (_: ActivityNotFoundException) {
                // the other button is left
            }
        },
        modifier = modifier,
    ) {
        Text(text = text, maxLines = 2, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
private fun Settings(model: PictureModel) {
    val context = LocalContext.current
    val settings = model.settings

    Column {
        ChoiceRow(
            label = tr("Layer"),
            current = model.layer.title(context),
            choices = PictureLayer.entries.map { it.name to it.title(context) },
        ) { model.layer = PictureLayer.valueOf(it) }
    }
    NumberField(tr("Width"), "mm", settings.width, 0.1..1000.0) { model.change(model.settings.copy(width = it)) }
    Column {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(text = tr("Threshold"), style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
            TextButton(onClick = model::automaticThreshold) { Text(tr("Automatic")) }
        }
        val name = tr("Threshold")
        Slider(
            value = settings.threshold.toFloat(),
            onValueChange = { model.change(model.settings.copy(threshold = it.roundToInt().coerceIn(1, 255))) },
            valueRange = 1f..255f,
            modifier = Modifier.semantics { contentDescription = name },
        )
    }
    SwitchRow(tr("Light parts instead of the dark ones"), settings.inverted) {
        model.change(model.settings.copy(inverted = it))
    }
    NumberField(tr("Leave out specks under"), "mm²", settings.speck, 0.0..100.0) {
        model.change(model.settings.copy(speck = it))
    }
}

@Composable
private fun Result(traced: TracedPicture) {
    Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
        ValueRow(tr("Size"), String.format(Locale.ROOT, "%.2f × %.2f mm", traced.width, traced.height))
        ValueRow(tr("Points"), traced.points.toString())
        if (traced.thin > 0.02) {
            Warning(tr("Some lines are thinner than 0.15 mm: a manufacturer may leave them out. Make the picture wider."))
        }
    }
}

@Composable
private fun Actions(
    model: PictureModel,
    canPlace: Boolean,
    onPlace: (ByteArray, Boolean) -> Unit,
    onFootprint: (ByteArray) -> Unit,
) {
    val ready = model.traced != null

    if (canPlace) {
        SwitchRow(tr("Back side"), model.back) { model.back = it }
        Button(
            onClick = {
                val back = model.back
                model.footprint { onPlace(it, back) }
            },
            enabled = ready,
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(tr("Place on the board"))
        }
    }
    OutlinedButton(onClick = { model.footprint(onFootprint) }, enabled = ready, modifier = Modifier.fillMaxWidth()) {
        Text(tr("Open as a footprint"))
    }
}

/** Counts as soon as it can be read. */
@Composable
private fun NumberField(label: String, unit: String, value: Double, range: ClosedRange<Double>, onChange: (Double) -> Unit) {
    var text by remember { mutableStateOf(value.toBigDecimal().stripTrailingZeros().toPlainString()) }

    fun read(typed: String): Double? = typed.replace(',', '.').trim().toDoubleOrNull()?.takeIf { it in range }

    OutlinedTextField(
        value = text,
        onValueChange = { typed ->
            text = typed
            read(typed)?.takeIf { it != value }?.let(onChange)
        },
        label = { Text(text = label, maxLines = 1, overflow = TextOverflow.Ellipsis) },
        suffix = { Text(unit) },
        singleLine = true,
        isError = read(text) == null,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal),
        modifier = Modifier.fillMaxWidth(),
    )
}

@Composable
private fun SwitchRow(label: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(
        modifier = Modifier.fillMaxWidth().clickable { onChange(!checked) }.heightIn(min = 48.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text(text = label, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
        Switch(checked = checked, onCheckedChange = onChange)
    }
}

@Composable
private fun ValueRow(label: String, value: String) {
    Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(text = label, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
        Text(text = value, style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

@Composable
private fun Warning(text: String) {
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
        Icon(NetloomIcons.Warning, contentDescription = null, tint = NetloomWarningOrange)
        Text(text = text, color = NetloomWarningOrange, style = MaterialTheme.typography.bodyMedium)
    }
}

@Composable
private fun Note(text: String) {
    Text(text = text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

/** The shapes on a piece of green board. */
@Composable
private fun PictureDrawing(picture: TracedPicture, color: Color) {
    val name = tr("Picture on the board")
    val path = remember(picture) {
        Path().apply {
            fillType = PathFillType.EvenOdd
            for (line in picture.lines) {
                if (line.size < 6) continue
                moveTo(line[0], line[1])
                for (i in 2 until line.size - 1 step 2) lineTo(line[i], line[i + 1])
                close()
            }
        }
    }

    Canvas(
        modifier = Modifier
            .fillMaxWidth()
            .height(220.dp)
            .background(Color(0xFF0F4F2B), RoundedCornerShape(10.dp))
            .semantics { contentDescription = name },
    ) {
        if (picture.width <= 0 || picture.height <= 0) return@Canvas
        val edge = 32.dp.toPx()
        val scale = min((size.width - edge) / picture.width, (size.height - edge) / picture.height).toFloat()
        withTransform({
            translate(size.width / 2, size.height / 2)
            scale(scale, scale, Offset.Zero)
        }) {
            drawPath(path, color)
        }
    }
}
