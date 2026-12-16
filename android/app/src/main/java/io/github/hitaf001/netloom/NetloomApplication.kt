// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom

import android.app.Application
import android.content.Context
import android.content.res.Configuration
import io.github.hitaf001.netloom.core.NativeCore
import java.io.BufferedReader
import java.io.InputStreamReader
import java.nio.charset.StandardCharsets

/**
 * Application entry point that installs the C++ core's localized strings from `R.raw.core_strings`
 * before any board is loaded, and refreshes them whenever the app locale changes.
 */
class NetloomApplication : Application() {

    override fun onCreate() {
        super.onCreate()
        loadCoreTranslations(this)
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        loadCoreTranslations(this)
    }

    companion object {
        private val translationLock = Any()
        private var lastLocaleTags: String? = null

        /**
         * Installs translations for the current locale of [context] into the native core.
         * No-op when the locale has not changed since the previous call.
         */
        fun loadCoreTranslations(context: Context) {
            val tags = context.resources.configuration.locales.toLanguageTags()
            synchronized(translationLock) {
                if (tags == lastLocaleTags) return
                val keys = ArrayList<String>()
                val values = ArrayList<String>()
                try {
                    context.resources.openRawResource(R.raw.core_strings).use { stream ->
                        BufferedReader(InputStreamReader(stream, StandardCharsets.UTF_8)).useLines { lines ->
                            for (line in lines) {
                                if (line.isEmpty() || line.startsWith('#')) continue
                                val tab = line.indexOf('\t')
                                if (tab <= 0) continue
                                keys.add(unescapeRaw(line.substring(0, tab)))
                                values.add(unescapeRaw(line.substring(tab + 1)))
                            }
                        }
                    }
                } catch (_: Exception) {
                    // Fall back to built-in English strings in the core.
                    keys.clear()
                    values.clear()
                }
                NativeCore.setTranslations(keys.toTypedArray(), values.toTypedArray())
                lastLocaleTags = tags
            }
        }

        private fun unescapeRaw(text: String): String {
            if (!text.contains('\\')) return text
            val out = StringBuilder(text.length)
            var i = 0
            while (i < text.length) {
                val c = text[i]
                if (c == '\\' && i + 1 < text.length) {
                    when (text[i + 1]) {
                        'n' -> out.append('\n')
                        't' -> out.append('\t')
                        '\\' -> out.append('\\')
                        else -> {
                            out.append(c)
                            out.append(text[i + 1])
                        }
                    }
                    i += 2
                } else {
                    out.append(c)
                    i++
                }
            }
            return out.toString()
        }
    }
}
