// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom

import android.content.Intent
import android.content.res.Configuration
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.lifecycle.ViewModelProvider
import io.github.hitaf001.netloom.ui.NetloomApp
import io.github.hitaf001.netloom.ui.NetloomTheme

/**
 * Single-activity host for the Compose UI and OpenGL ES board canvas.
 * Handles edge-to-edge display, incoming file intents, debug launch extras, and locale updates.
 */
class MainActivity : ComponentActivity() {

    private val viewModel: BoardViewModel by lazy {
        ViewModelProvider(this)[BoardViewModel::class.java]
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        NetloomApplication.loadCoreTranslations(this)
        enableEdgeToEdge()
        // the system brings an ended app back with the intent it was once started with
        val again = savedInstanceState != null || (intent.flags and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) != 0
        viewModel.handleInitialIntent(intent, again)

        setContent {
            NetloomTheme {
                NetloomApp(viewModel = viewModel)
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        viewModel.handleNewIntent(intent)
    }

    override fun onStop() {
        super.onStop()
        viewModel.keepUnsavedWork()
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        NetloomApplication.loadCoreTranslations(this)
        enableEdgeToEdge()
    }
}
