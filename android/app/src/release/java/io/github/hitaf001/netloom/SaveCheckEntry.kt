// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom

import android.content.Intent

/** Release no-op stub; the debug save-check driver lives exclusively in `src/debug`. */
internal object SaveCheckEntry {
    fun handle(viewModel: BoardViewModel, intent: Intent): Boolean = false
}
