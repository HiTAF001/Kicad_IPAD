// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInParent
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.TextMeasurer
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import io.github.hitaf001.netloom.core.AntennaKind
import io.github.hitaf001.netloom.core.AntennaModel
import io.github.hitaf001.netloom.core.AntennaResult
import io.github.hitaf001.netloom.core.AntennaShape
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.core.PartField
import io.github.hitaf001.netloom.tr
import java.util.Locale
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin
import kotlinx.coroutines.delay

/** Sizes, field calculation and footprint of an antenna; matches `AntennaSheet` in `App/AntennaViews.swift`. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun AntennaDialog(
    model: AntennaModel,
    board: LoadedBoard?,
    isWide: Boolean,
    demo: String?,
    onFootprint: (ByteArray) -> Unit,
    onDismiss: () -> Unit,
) {
    val context = LocalContext.current

    LaunchedEffect(Unit) {
        model.start(board)
        // automatic pictures
        if ((demo == "run" || demo == "tune") && model.result == null) model.run(tune = demo == "tune")
    }

    Dialog(
        onDismissRequest = onDismiss,
        properties = DialogProperties(usePlatformDefaultWidth = false, dismissOnClickOutside = false),
    ) {
        ShrinkForKeyboard()

        val scroll = rememberScrollState()
        var resultTop by remember { mutableIntStateOf(0) }
        val view = LocalView.current

        // minutes on a small device: a dark screen would stop the calculation
        DisposableEffect(view, model.progress != null) {
            view.keepScreenOn = model.progress != null
            onDispose { view.keepScreenOn = false }
        }
        LaunchedEffect(model.finished) {
            if (model.finished > 0) {
                // (the new rows need a moment to be there)
                delay(150L)
                scroll.animateScrollTo(resultTop)
            }
        }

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
                        text = tr("Antenna"),
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier.weight(1f),
                    )
                    TextButton(onClick = onDismiss) { Text(tr("Done")) }
                }
                HorizontalDivider()

                Column(
                    modifier = Modifier.weight(1f).verticalScroll(scroll).padding(16.dp),
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
                        AntennaKind.entries.forEachIndexed { i, kind ->
                            SegmentedButton(
                                selected = model.kind == kind,
                                onClick = { model.chooseKind(kind) },
                                shape = SegmentedButtonDefaults.itemShape(index = i, count = AntennaKind.entries.size),
                                icon = {},
                            ) {
                                Text(text = kind.title(context), maxLines = 1, overflow = TextOverflow.Ellipsis)
                            }
                        }
                    }
                    model.shape?.let { AntennaDrawing(it) }
                    SmallNote(
                        tr("The first sizes come from formulas. The calculation shows how the antenna works on this board; tuning changes the sizes until it works at the frequency."),
                    )

                    Actions(model = model, onFootprint = onFootprint)
                    model.result?.let { result ->
                        Column(
                            modifier = Modifier.onGloballyPositioned { resultTop = it.positionInParent().y.toInt() },
                            verticalArrangement = Arrangement.spacedBy(12.dp),
                        ) {
                            ResultRows(result)
                        }
                    }

                    for ((group, fields) in model.fields.groupBy { it.group }) {
                        if (group.isNotEmpty()) GroupHeading(group)
                        for (field in fields) AntennaField(model, field)
                    }
                    OutlinedButton(onClick = model::design, enabled = model.progress == null, modifier = Modifier.fillMaxWidth()) {
                        Text(tr("Sizes from the formulas"))
                    }
                }
            }
        }
    }
}

@Composable
private fun Actions(model: AntennaModel, onFootprint: (ByteArray) -> Unit) {
    val progress = model.progress

    if (progress != null) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            LinearProgressIndicator(progress = { progress.toFloat().coerceIn(0f, 1f) }, modifier = Modifier.weight(1f))
            Text("${(progress * 100).toInt()} %", color = MaterialTheme.colorScheme.onSurfaceVariant)
            TextButton(onClick = model::cancel) { Text(tr("Cancel")) }
        }
    } else {
        Button(onClick = { model.run(tune = true) }, modifier = Modifier.fillMaxWidth()) {
            Text(tr("Tune to the frequency"))
        }
        OutlinedButton(onClick = { model.run(tune = false) }, modifier = Modifier.fillMaxWidth()) {
            Text(tr("Calculate the fields"))
        }
    }
    model.error?.takeIf { it.isNotEmpty() }?.let { text ->
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(NetloomIcons.Warning, contentDescription = null, tint = NetloomWarningOrange)
            Text(text = text, color = NetloomWarningOrange, style = MaterialTheme.typography.bodyMedium)
        }
    }
    OutlinedButton(
        onClick = { model.footprint()?.let(onFootprint) },
        enabled = progress == null,
        modifier = Modifier.fillMaxWidth(),
    ) {
        Text(tr("Make the footprint"))
    }
    SmallNote(tr("Pad 1 is the feed, pad 2 the ground. The outline on User.Drawings is the ground plane the sizes were made for."))
}

@Composable
private fun SmallNote(text: String) {
    Text(text = text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

@Composable
private fun GroupHeading(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        fontWeight = FontWeight.SemiBold,
        color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(top = 6.dp),
    )
}

@Composable
private fun AntennaField(model: AntennaModel, field: PartField) {
    val focus = LocalFocusManager.current
    var text by remember(field.key, model.revision) { mutableStateOf(field.value) }
    var focused by remember { mutableStateOf(false) }

    fun commit() {
        val typed = text.replace(',', '.').trim()
        if (typed != field.value) model.set(field.key, typed)
    }

    OutlinedTextField(
        value = text,
        onValueChange = { text = it },
        label = { Text(text = field.label, maxLines = 1, overflow = TextOverflow.Ellipsis) },
        suffix = if (field.unit.isNotEmpty()) ({ Text(field.unit) }) else null,
        singleLine = true,
        enabled = model.progress == null,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal, imeAction = ImeAction.Done),
        keyboardActions = KeyboardActions(
            onDone = {
                commit()
                focus.clearFocus()
            },
        ),
        modifier = Modifier.fillMaxWidth().onFocusChanged {
            if (focused && !it.isFocused) commit()
            focused = it.isFocused
        },
    )
}

// ---- Drawings -------------------------------------------------------------------------------

/** The antenna on its board, front copper over back copper. */
@Composable
private fun AntennaDrawing(shape: AntennaShape) {
    val measurer = rememberTextMeasurer()

    Canvas(
        modifier = Modifier
            .fillMaxWidth()
            .height(230.dp)
            .background(Color(0xFF000F24), RoundedCornerShape(10.dp)),
    ) {
        if (shape.board.size != 2 || shape.board[0] <= 0 || shape.board[1] <= 0) return@Canvas
        val scale = min((size.width - 24.dp.toPx()) / shape.board[0], (size.height - 40.dp.toPx()) / shape.board[1])
        val left = (size.width - shape.board[0] * scale) / 2
        val bottom = size.height - 28.dp.toPx()

        fun at(x: Double, y: Double) = Offset((left + x * scale).toFloat(), (bottom - y * scale).toFloat())
        fun fill(r: DoubleArray, color: Color) {
            if (r.size != 4) return
            drawRect(color, at(r[0], r[3]), Size(((r[2] - r[0]) * scale).toFloat(), ((r[3] - r[1]) * scale).toFloat()))
        }
        fun dot(r: DoubleArray, color: Color, atLeast: Float) {
            if (r.size != 4) return
            val radius = max(atLeast, (min(r[2] - r[0], r[3] - r[1]) * scale / 2).toFloat())
            drawCircle(color, radius, at((r[0] + r[2]) / 2, (r[1] + r[3]) / 2))
        }

        fill(doubleArrayOf(0.0, 0.0, shape.board[0], shape.board[1]), Color(0xFF1A332B))
        shape.back.forEach { fill(it, Color(0xFF4D80C4).copy(alpha = 0.75f)) }
        shape.front.forEach { fill(it, Color(0xFFC73333).copy(alpha = 0.9f)) }
        shape.vias.forEach { dot(it, Color.White, 1.5.dp.toPx()) }
        dot(shape.feed, Color.Yellow, 4.dp.toPx())
        label(
            measurer,
            String.format(Locale.ROOT, "%.1f × %.1f mm", shape.board[0], shape.board[1]),
            Offset(size.width / 2, size.height - 14.dp.toPx()),
            TextStyle(color = Color(0xFFCCCCCC), fontSize = 12.sp),
            0.5f,
            0.5f,
        )
    }
}

/** [ax], [ay]: which part of the text lies at [at], 0 to 1. */
private fun DrawScope.label(measurer: TextMeasurer, text: String, at: Offset, style: TextStyle, ax: Float, ay: Float) {
    val layout = measurer.measure(text, style)
    drawText(layout, topLeft = Offset(at.x - layout.size.width * ax, at.y - layout.size.height * ay))
}

private fun mhzText(v: Double): String = String.format(Locale.ROOT, if (v < 1000) "%.1f" else "%.0f", v)

@Composable
private fun ResultRows(result: AntennaResult) {
    val good = result.atDb <= -10

    GroupHeading(tr("Reflection (S11)"))
    if (!result.settled) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Icon(
                NetloomIcons.Warning,
                contentDescription = null,
                tint = NetloomWarningOrange,
                modifier = Modifier.size(20.dp),
            )
            Text(
                text = tr("The calculation ended before the fields had died away. Take these numbers as rough."),
                style = MaterialTheme.typography.bodyMedium,
            )
        }
    }
    if (result.mhz.size > 1 && result.mhz.size == result.s11.size) {
        ReflectionChart(mhz = result.mhz, db = result.s11, wanted = result.frequency)
    }
    ValueRow("${mhzText(result.frequency)} MHz") {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Icon(
                if (good) NetloomIcons.CheckCircle else NetloomIcons.Warning,
                contentDescription = null,
                tint = if (good) NetloomSuccessGreen else NetloomWarningOrange,
                modifier = Modifier.size(20.dp),
            )
            ValueText(String.format(Locale.ROOT, "%.1f dB", result.atDb))
        }
    }
    ValueRow(tr("Least reflection")) {
        ValueText(String.format(Locale.ROOT, "%.1f dB · ", result.bestDb) + mhzText(result.best) + " MHz")
    }
    ValueRow(tr("Band under −10 dB")) {
        ValueText(if (result.upper > result.lower) "${mhzText(result.lower)}–${mhzText(result.upper)} MHz" else tr("none"))
    }
    ValueRow(tr("Impedance")) {
        ValueText(
            String.format(Locale.ROOT, "%.1f %s j%.1f Ω", result.atR, if (result.atX < 0) "−" else "+", abs(result.atX)),
        )
    }

    GroupHeading(tr("Radiation pattern"))
    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        if (result.cutX.size > 2) PatternChart(result.cutX, tr("Across the board"), Modifier.weight(1f))
        if (result.cutY.size > 2) PatternChart(result.cutY, tr("Along the board"), Modifier.weight(1f))
    }
    ValueRow(tr("Gain")) { ValueText(String.format(Locale.ROOT, "%.1f dBi", result.gain)) }
    ValueRow(tr("Efficiency")) { ValueText(String.format(Locale.ROOT, "%.0f %%", result.efficiency * 100)) }
    SmallNote(
        tr("The calculation is for the bare board. A case, a battery or a hand nearby moves the frequency, so measure the finished device."),
    )
}

@Composable
private fun ValueRow(title: String, value: @Composable () -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(text = title, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.weight(1f))
        value()
    }
}

@Composable
private fun ValueText(text: String) {
    Text(text = text, style = MaterialTheme.typography.bodyMedium.copy(fontFeatureSettings = "tnum"))
}

/** S11 over the frequency; a tap reads the curve there. */
@Composable
private fun ReflectionChart(mhz: DoubleArray, db: DoubleArray, wanted: Double) {
    val measurer = rememberTextMeasurer()
    val ink = MaterialTheme.colorScheme.onSurfaceVariant
    val strong = MaterialTheme.colorScheme.onSurface
    val curveColor = MaterialTheme.colorScheme.primary
    val low = mhz.first()
    val high = mhz.last()
    val bottomDb = min(floor(((db.minOrNull() ?: 0.0) - 2) / 10) * 10, -20.0)
    var picked by remember(mhz) { mutableStateOf<Int?>(null) }

    Canvas(
        modifier = Modifier
            .fillMaxWidth()
            .height(210.dp)
            .pointerInput(mhz) {
                detectTapGestures { tap ->
                    val x0 = 34.dp.toPx()
                    val f = low + (tap.x - x0) / (size.width - 46.dp.toPx()) * (high - low)
                    picked = mhz.indices.minByOrNull { abs(mhz[it] - f) }
                }
            },
    ) {
        val x0 = 34.dp.toPx()
        val y0 = 22.dp.toPx()
        val width = max(size.width - 46.dp.toPx(), 1f)
        val height = max(size.height - 44.dp.toPx(), 1f)
        val small = TextStyle(color = ink, fontSize = 11.sp)

        fun x(f: Double) = (x0 + (f - low) / (high - low) * width).toFloat()
        fun y(d: Double) = (y0 + (d / bottomDb).coerceIn(0.0, 1.0) * height).toFloat()

        val step = if (bottomDb < -40) 20 else 10
        for (d in 0 downTo bottomDb.toInt() step step) {
            val limit = d == -10
            drawLine(
                color = ink.copy(alpha = if (limit) 0.8f else 0.25f),
                start = Offset(x0, y(d.toDouble())),
                end = Offset(x0 + width, y(d.toDouble())),
                strokeWidth = 1.dp.toPx(),
                pathEffect = if (limit) PathEffect.dashPathEffect(floatArrayOf(4.dp.toPx(), 3.dp.toPx())) else null,
            )
            label(measurer, "$d", Offset(x0 - 5.dp.toPx(), y(d.toDouble())), small, 1f, 0.5f)
        }
        for (i in 0..4) {
            val f = low + (high - low) * i / 4
            val text = String.format(Locale.ROOT, if (high < 1000) "%.1f" else "%.0f", f)
            label(measurer, text, Offset(x(f), y0 + height + 5.dp.toPx()), small, i / 4f, 0f)
        }
        label(measurer, "dB", Offset(x0 - 5.dp.toPx(), 2.dp.toPx()), small, 1f, 0f)
        label(measurer, "MHz", Offset(x0 + width, y0 + height - 2.dp.toPx()), small, 1f, 1f)

        if (wanted > low && wanted < high) {
            drawLine(ink.copy(alpha = 0.8f), Offset(x(wanted), y0), Offset(x(wanted), y0 + height), 1.dp.toPx())
        }
        val curve = Path()
        for (i in mhz.indices) {
            if (i == 0) curve.moveTo(x(mhz[i]), y(db[i])) else curve.lineTo(x(mhz[i]), y(db[i]))
        }
        drawPath(curve, curveColor, style = Stroke(width = 2.dp.toPx(), join = StrokeJoin.Round))

        picked?.takeIf { it in mhz.indices }?.let { i ->
            val p = Offset(x(mhz[i]), y(db[i]))
            drawCircle(curveColor, 5.dp.toPx(), p)
            val half = 60.dp.toPx()
            label(
                measurer,
                String.format(Locale.ROOT, "%.0f MHz · %.1f dB", mhz[i], db[i]),
                Offset(p.x.coerceIn(x0 + half, max(x0 + width - half, x0 + half)), 2.dp.toPx()),
                TextStyle(color = strong, fontSize = 12.sp, fontWeight = FontWeight.SemiBold),
                0.5f,
                0f,
            )
        }
    }
}

private const val PATTERN_DEPTH = 30.0

/** One cut through the pattern, the board lying across the middle; rings every 10 dB. */
@Composable
private fun PatternChart(cut: DoubleArray, title: String, modifier: Modifier) {
    val measurer = rememberTextMeasurer()
    val ink = MaterialTheme.colorScheme.onSurfaceVariant
    val lineColor = MaterialTheme.colorScheme.primary

    Column(modifier = modifier, horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Canvas(modifier = Modifier.fillMaxWidth().height(170.dp)) {
            val centre = Offset(size.width / 2, size.height / 2)
            val radius = min(size.width, size.height) / 2 - 8.dp.toPx()
            val small = TextStyle(color = ink, fontSize = 11.sp)

            for (ring in 1..3) {
                val r = radius * ring / 3
                drawCircle(ink.copy(alpha = 0.25f), r, centre, style = Stroke(1.dp.toPx()))
                label(measurer, if (ring == 3) "0 dB" else "${(ring - 3) * 10}", Offset(centre.x + 3.dp.toPx(), centre.y - r), small, 0f, 0f)
            }
            drawRoundRect(
                color = ink,
                topLeft = Offset(centre.x - radius * 0.3f, centre.y - 2.dp.toPx()),
                size = Size(radius * 0.6f, 4.dp.toPx()),
                cornerRadius = CornerRadius(2.dp.toPx()),
            )
            val line = Path()
            for (i in cut.indices) {
                val r = radius * max(0.0, 1 + cut[i] / PATTERN_DEPTH)
                val angle = i.toDouble() / (cut.size - 1) * 2 * PI
                val px = (centre.x + r * sin(angle)).toFloat()
                val py = (centre.y - r * cos(angle)).toFloat()
                if (i == 0) line.moveTo(px, py) else line.lineTo(px, py)
            }
            line.close()
            drawPath(line, lineColor.copy(alpha = 0.12f))
            drawPath(line, lineColor, style = Stroke(width = 2.dp.toPx(), join = StrokeJoin.Round, cap = StrokeCap.Round))
        }
        Text(text = title, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}
