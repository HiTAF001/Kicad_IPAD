// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom

import android.content.Context
import androidx.compose.runtime.Composable
import androidx.compose.ui.res.stringResource

private val PLACEHOLDER_REGEX = Regex("%lld|%@")

/**
 * Resolves a localized UI string by its exact English key from `tools/i18n/ui.tsv`.
 * Missing keys fall back to the English key with `%@` / `%lld` placeholders filled in.
 */
@Composable
fun tr(key: String, vararg args: Any): String {
    val id = uiStringRes(key)
    if (id != null) {
        return if (args.isEmpty()) stringResource(id) else stringResource(id, *args)
    }
    return formatFallback(key, args)
}

/**
 * Resolves a localized UI string outside composition using [Context].
 * Missing keys fall back to the English key with `%@` / `%lld` placeholders filled in.
 */
fun Context.tr(key: String, vararg args: Any): String {
    val id = uiStringRes(key)
    if (id != null) {
        return if (args.isEmpty()) getString(id) else getString(id, *args)
    }
    return formatFallback(key, args)
}

internal fun formatFallback(key: String, args: Array<out Any>): String {
    if (args.isEmpty()) return key
    var index = 0
    return PLACEHOLDER_REGEX.replace(key) { match ->
        if (index < args.size) args[index++].toString() else match.value
    }
}
