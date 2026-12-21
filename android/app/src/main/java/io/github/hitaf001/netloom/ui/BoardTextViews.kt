// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import io.github.hitaf001.netloom.core.BoardText
import io.github.hitaf001.netloom.core.BoardTextResult
import io.github.hitaf001.netloom.core.BoardTextSeverity
import io.github.hitaf001.netloom.tr

/**
 * Scrollable list of issues from converting Netloom board text: errors first, then warnings and
 * notes, each formatted as "line L, column C: message", with Copy and Close buttons.
 */
@Composable
fun BoardTextIssuesDialog(
    result: BoardTextResult,
    onCopy: () -> Unit,
    onDismiss: () -> Unit,
) {
    val context = LocalContext.current
    val issues = remember(result) { result.orderedIssues }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = {
            Text(if (result.ok) tr("Board text details") else tr("Board text could not be opened"))
        },
        text = {
            Column(
                modifier = Modifier.fillMaxWidth(),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                val summary = if (result.ok) {
                    val c = result.counts
                    val countsText = tr(
                        "%lld footprints, %lld nets, %lld tracks, %lld vias, %lld zones",
                        c.footprints,
                        c.nets,
                        c.tracks,
                        c.vias,
                        c.zones,
                    )
                    "$countsText · ${tr("Warnings: %@", result.warningCount.toString())}"
                } else {
                    val errorsText = tr("Errors: %@", result.errorCount.toString())
                    if (result.warningCount > 0) {
                        "$errorsText · ${tr("Warnings: %@", result.warningCount.toString())}"
                    } else {
                        errorsText
                    }
                }
                Text(
                    text = summary,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )

                HorizontalDivider()

                LazyColumn(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(max = 320.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    if (issues.isEmpty()) {
                        item {
                            Text(
                                text = tr("The file could not be opened."),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurface,
                            )
                        }
                    } else {
                        items(issues) { issue ->
                            val (icon, tint) = when (issue.severity) {
                                BoardTextSeverity.ERROR ->
                                    NetloomIcons.ErrorOctagon to MaterialTheme.colorScheme.error
                                BoardTextSeverity.WARNING ->
                                    NetloomIcons.Warning to NetloomWarningOrange
                                BoardTextSeverity.NOTE ->
                                    NetloomIcons.Info to MaterialTheme.colorScheme.onSurfaceVariant
                            }
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                verticalAlignment = Alignment.Top,
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                Icon(
                                    imageVector = icon,
                                    contentDescription = null,
                                    tint = tint,
                                    modifier = Modifier
                                        .padding(top = 2.dp)
                                        .size(16.dp),
                                )
                                Text(
                                    text = BoardText.formatIssue(context, issue),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurface,
                                    modifier = Modifier.weight(1f),
                                )
                            }
                        }
                    }
                }
            }
        },
        dismissButton = {
            TextButton(
                onClick = onCopy,
                enabled = issues.isNotEmpty(),
            ) {
                Text(tr("Copy"))
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) {
                Text(tr("Close"))
            }
        },
    )
}
