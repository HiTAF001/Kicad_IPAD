// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.ui

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

/** Matches `App/Assets.xcassets/AccentColor.colorset` (sRGB 0.902, 0.306, 0.255). */
val NetloomAccent = Color(0xFFE64E41)
val NetloomCpuRed = Color(0xFFC83434)
val NetloomWarningOrange = Color(0xFFF57C00)
val NetloomSuccessGreen = Color(0xFF2E7D32)
val NetloomMeasureYellow = Color(0xFFFFD60A)

private val LightColors = lightColorScheme(
    primary = NetloomAccent,
    onPrimary = Color.White,
    primaryContainer = Color(0xFFFFDAD5),
    onPrimaryContainer = Color(0xFF410002),
    secondary = Color(0xFF535F70),
    onSecondary = Color.White,
    secondaryContainer = Color(0xFFD7E3F7),
    onSecondaryContainer = Color(0xFF101C2B),
    tertiary = Color(0xFF6B5778),
    onTertiary = Color.White,
    background = Color(0xFFFAFAFA),
    onBackground = Color(0xFF1A1C1E),
    surface = Color(0xFFFAFAFA),
    onSurface = Color(0xFF1A1C1E),
    surfaceVariant = Color(0xFFE7E0DE),
    onSurfaceVariant = Color(0xFF534341),
    surfaceContainerLowest = Color(0xFFFFFFFF),
    surfaceContainerLow = Color(0xFFF4F3F5),
    surfaceContainer = Color(0xFFEEEEF0),
    surfaceContainerHigh = Color(0xFFE8E8EB),
    surfaceContainerHighest = Color(0xFFE2E2E6),
    outline = Color(0xFF857370),
    outlineVariant = Color(0xFFD8C2BF),
)

private val DarkColors = darkColorScheme(
    primary = Color(0xFFFF7A6E),
    onPrimary = Color(0xFF5C0A04),
    primaryContainer = Color(0xFF8C1D16),
    onPrimaryContainer = Color(0xFFFFDAD5),
    secondary = Color(0xFFBBC7DB),
    onSecondary = Color(0xFF253140),
    secondaryContainer = Color(0xFF3B4858),
    onSecondaryContainer = Color(0xFFD7E3F7),
    tertiary = Color(0xFFD6BEE4),
    onTertiary = Color(0xFF3B2948),
    background = Color(0xFF121417),
    onBackground = Color(0xFFE3E2E6),
    surface = Color(0xFF14161A),
    onSurface = Color(0xFFE3E2E6),
    surfaceVariant = Color(0xFF443736),
    onSurfaceVariant = Color(0xFFD8C2BF),
    surfaceContainerLowest = Color(0xFF0D0F12),
    surfaceContainerLow = Color(0xFF1A1D22),
    surfaceContainer = Color(0xFF1F2228),
    surfaceContainerHigh = Color(0xFF282C33),
    surfaceContainerHighest = Color(0xFF333740),
    outline = Color(0xFFA08C89),
    outlineVariant = Color(0xFF534341),
)

@Composable
fun NetloomTheme(
    darkTheme: Boolean = isSystemInDarkTheme(),
    content: @Composable () -> Unit,
) {
    MaterialTheme(
        colorScheme = if (darkTheme) DarkColors else LightColors,
        content = content,
    )
}
