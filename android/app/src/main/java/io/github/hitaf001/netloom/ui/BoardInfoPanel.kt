// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import android.text.format.Formatter
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.core.LoadedBoard
import io.github.hitaf001.netloom.tr
import java.text.NumberFormat
import java.util.Locale

/**
 * Board, Gerber and schematic summary panel, matching `App/BoardInfoView.swift`.
 */
@Composable
fun BoardInfoPanel(
    board: LoadedBoard,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val context = LocalContext.current
    val stats = board.stats
    val rootSheetLabel = tr("Root sheet")
    val kicadVersionText = if (board.generatorVersion.isEmpty()) {
        board.generator.ifEmpty { tr("Unknown") }
    } else {
        "${board.generatorVersion} (${board.generator})"
    }
    val sizeText = Formatter.formatFileSize(context, board.fileSize.toLong())
    val trianglesText = NumberFormat.getIntegerInstance().format(stats.triangleCount)

    Column(modifier = modifier.fillMaxWidth()) {
        PanelHeader(
            title = if (board.isSchematic) tr("Schematic info") else tr("Board info"),
            onClose = onClose,
        )
        HorizontalDivider()

        LazyColumn(
            contentPadding = PaddingValues(bottom = 20.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            item(key = "file_section") {
                SectionTitle(tr("File"))
                InfoSummaryRow(tr("Name"), board.name)
                if (board.title.isNotEmpty()) {
                    InfoSummaryRow(tr("Title"), board.title)
                }
                if (board.revision.isNotEmpty()) {
                    InfoSummaryRow(tr("Revision"), board.revision)
                }
                if (board.company.isNotEmpty()) {
                    InfoSummaryRow(tr("Company"), board.company)
                }
                if (board.date.isNotEmpty()) {
                    InfoSummaryRow(tr("Date"), board.date)
                }
                if (board.isFabrication) {
                    InfoSummaryRow(tr("Type"), tr("Gerber and drill files (view only)"))
                } else {
                    if (board.isSchematic) {
                        InfoSummaryRow(tr("Type"), tr("Schematic (view only)"))
                    }
                    InfoSummaryRow("KiCad", kicadVersionText)
                    InfoSummaryRow(tr("File format"), stats.fileVersion.toString())
                }
                InfoSummaryRow(tr("Size"), sizeText)
            }

            if (board.isSchematic) {
                item(key = "sch_section") {
                    SectionTitle(tr("Schematic"))
                    InfoSummaryRow(tr("Sheets"), board.sheets.size.toString())
                    val current = board.currentSheet
                    if (current != null) {
                        val sheetTitle = current.displayTitle(rootSheetLabel)
                        val display = if (current.page.isEmpty()) sheetTitle else "$sheetTitle (${current.page})"
                        InfoSummaryRow(tr("This sheet"), display)
                        if (current.file.isNotEmpty()) {
                            InfoSummaryRow(tr("File"), current.file)
                        }
                    }
                    InfoSummaryRow(
                        tr("Paper"),
                        String.format(Locale.US, "%.0f × %.0f mm", stats.widthMm, stats.heightMm),
                    )
                    InfoSummaryRow(tr("Nets"), stats.nets.toString())
                }

                item(key = "sch_sheet_contents") {
                    SectionTitle(tr("On this sheet"))
                    InfoSummaryRow(tr("Symbols"), stats.footprints.toString())
                    InfoSummaryRow(tr("Pins"), stats.pads.toString())
                    InfoSummaryRow(tr("Wires"), stats.tracks.toString())
                    InfoSummaryRow(tr("Labels"), stats.texts.toString())
                }

                if (board.missingSheetFiles.isNotEmpty()) {
                    item(key = "missing_header") {
                        SectionTitle(tr("Missing sub-sheet files"))
                    }
                    itemsIndexed(board.missingSheetFiles, key = { idx, _ -> "miss_$idx" }) { _, file ->
                        Text(
                            text = file,
                            style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                            modifier = Modifier.padding(horizontal = 16.dp, vertical = 3.dp),
                        )
                    }
                    item(key = "missing_hint") {
                        Text(
                            text = tr("Open the project folder to see these sheets."),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(horizontal = 16.dp, vertical = 6.dp),
                        )
                    }
                }
            } else {
                item(key = "board_section") {
                    SectionTitle(tr("Board"))
                    InfoSummaryRow(
                        tr("Dimensions"),
                        if (stats.widthMm > 0.0) {
                            String.format(Locale.US, "%.2f × %.2f mm", stats.widthMm, stats.heightMm)
                        } else {
                            tr("No board outline (Edge.Cuts)")
                        },
                    )
                    if (!board.isFabrication) {
                        InfoSummaryRow(
                            tr("Thickness"),
                            String.format(Locale.US, "%.2f mm", stats.thicknessMm),
                        )
                    }
                    InfoSummaryRow(tr("Copper layers"), stats.copperLayers.toString())
                }

                if (board.isFabrication) {
                    item(key = "fab_contents") {
                        SectionTitle(tr("Contents"))
                        InfoSummaryRow(tr("Drill holes"), stats.holes.toString())
                        InfoSummaryRow(tr("Drawn objects"), stats.graphics.toString())
                    }
                } else {
                    item(key = "kicad_contents") {
                        SectionTitle(tr("Contents"))
                        InfoSummaryRow(tr("Footprints"), stats.footprints.toString())
                        InfoSummaryRow(tr("Pads"), stats.pads.toString())
                        InfoSummaryRow(
                            tr("Tracks"),
                            if (stats.arcs > 0) {
                                tr("%lld straight + %lld arc", stats.tracks, stats.arcs)
                            } else {
                                stats.tracks.toString()
                            },
                        )
                        InfoSummaryRow(tr("Vias"), stats.vias.toString())
                        InfoSummaryRow(tr("Holes (total)"), stats.holes.toString())
                        InfoSummaryRow(
                            tr("Copper zones"),
                            if (stats.keepouts > 0) {
                                tr("%lld (+%lld keepout)", stats.zones, stats.keepouts)
                            } else {
                                stats.zones.toString()
                            },
                        )
                        InfoSummaryRow(tr("Nets"), stats.nets.toString())
                        InfoSummaryRow(
                            tr("Unconnected"),
                            if (stats.unconnected == 0) {
                                tr("None — all connections complete")
                            } else {
                                tr("%lld connections missing (ratsnest)", stats.unconnected)
                            },
                        )
                        InfoSummaryRow(tr("Board graphics"), stats.graphics.toString())
                        InfoSummaryRow(tr("Board texts"), stats.texts.toString())
                    }
                }
            }

            item(key = "perf_section") {
                SectionTitle(tr("Performance"))
                InfoSummaryRow(tr("Parsing"), String.format(Locale.US, "%.0f ms", stats.parseMs))
                InfoSummaryRow(tr("Geometry"), String.format(Locale.US, "%.0f ms", stats.meshMs))
                InfoSummaryRow(tr("Connectivity"), String.format(Locale.US, "%.0f ms", stats.connMs))
                InfoSummaryRow(tr("Triangles"), trianglesText)
            }

            if (board.warnings.isNotEmpty()) {
                item(key = "warnings_header") {
                    SectionTitle(tr("Warnings"))
                }
                itemsIndexed(board.warnings, key = { idx, _ -> "warn_$idx" }) { _, warning ->
                    Text(
                        text = warning,
                        style = MaterialTheme.typography.bodySmall,
                        modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp),
                    )
                }
            }
        }
    }
}

@Composable
private fun InfoSummaryRow(title: String, value: String) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 16.dp, vertical = 7.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        verticalAlignment = Alignment.Top,
    ) {
        Text(
            text = title,
            style = MaterialTheme.typography.bodyMedium,
            modifier = Modifier.weight(1f),
        )
        Text(
            text = value,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.End,
            modifier = Modifier.weight(1.2f),
        )
    }
}
