// SPDX-License-Identifier: Apache-2.0
package com.muse.box3.ui

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

val Blue = Color(0xFF2563EB)
val Teal = Color(0xFF0F766E)
val Green = Color(0xFF15803D)
@Composable fun Box3Theme(content: @Composable () -> Unit) {
    val colors = if (isSystemInDarkTheme()) darkColorScheme(primary = Color(0xFF60A5FA), secondary = Color(0xFF2DD4BF),
        background = Color(0xFF10151C), surface = Color(0xFF18212B))
    else lightColorScheme(primary = Blue, secondary = Teal, background = Color(0xFFF2F5F9), surface = Color.White)
    MaterialTheme(colorScheme = colors, content = content)
}
