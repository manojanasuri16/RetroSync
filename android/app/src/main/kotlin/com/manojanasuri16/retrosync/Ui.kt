package com.manojanasuri16.retrosync

import android.content.Context
import android.os.Build
import android.provider.Settings
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.spring
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.ColorScheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.dynamicDarkColorScheme
import androidx.compose.material3.dynamicLightColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.scale
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

/** One spring for everything touchable: critically damped, medium stiffness, interruptible. */
fun <T> fluid() = spring<T>(dampingRatio = 1f, stiffness = Spring.StiffnessMedium)
/** Slight bounce, only for things released from a drag/flick. */
fun <T> release() = spring<T>(dampingRatio = 0.8f, stiffness = Spring.StiffnessMedium)

@Composable
fun reducedMotion(): Boolean {
    val ctx = LocalContext.current
    return remember { Settings.Global.getFloat(ctx.contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 1f) == 0f }
}

private val Teal = Color(0xFF0B6E6E)
private val LightScheme = lightColorScheme(primary = Teal, onPrimary = Color.White, primaryContainer = Color(0xFFBDEEEA),
    surface = Color(0xFFF6FAF9), background = Color(0xFFF6FAF9))
private val DarkScheme = darkColorScheme(primary = Color(0xFF7FD6D0), onPrimary = Color(0xFF003735), primaryContainer = Color(0xFF00504D),
    surface = Color(0xFF0E1414), background = Color(0xFF0E1414))

// System font; tight tracking and leading on large titles, ~0 on body, weight for hierarchy.
private val Type = Typography(
    headlineLarge = TextStyle(fontSize = 34.sp, lineHeight = 38.sp, letterSpacing = (-0.8).sp, fontWeight = FontWeight.Bold),
    headlineMedium = TextStyle(fontSize = 26.sp, lineHeight = 30.sp, letterSpacing = (-0.5).sp, fontWeight = FontWeight.Bold),
    titleLarge = TextStyle(fontSize = 22.sp, lineHeight = 26.sp, letterSpacing = (-0.3).sp, fontWeight = FontWeight.SemiBold),
    titleMedium = TextStyle(fontSize = 16.sp, lineHeight = 22.sp, letterSpacing = 0.sp, fontWeight = FontWeight.SemiBold),
    bodyLarge = TextStyle(fontSize = 16.sp, lineHeight = 22.sp, letterSpacing = 0.sp),
    bodyMedium = TextStyle(fontSize = 14.sp, lineHeight = 20.sp, letterSpacing = 0.sp),
    labelLarge = TextStyle(fontSize = 14.sp, lineHeight = 18.sp, letterSpacing = 0.sp, fontWeight = FontWeight.Medium),
    labelMedium = TextStyle(fontSize = 12.sp, lineHeight = 16.sp, letterSpacing = 0.2.sp, fontWeight = FontWeight.Medium),
)

@Composable
fun RetroTheme(content: @Composable () -> Unit) {
    val dark = isSystemInDarkTheme()
    val ctx = LocalContext.current
    val scheme: ColorScheme = when {
        Build.VERSION.SDK_INT >= 31 -> if (dark) dynamicDarkColorScheme(ctx) else dynamicLightColorScheme(ctx)
        dark -> DarkScheme
        else -> LightScheme
    }
    MaterialTheme(colorScheme = scheme, typography = Type, content = content)
}

/** Reacts on touch-down (not release) with a spring scale; always interruptible. */
@Composable
fun Modifier.pressable(enabled: Boolean = true, label: String? = null, onClick: () -> Unit): Modifier {
    var pressed by remember { mutableStateOf(false) }
    val s by animateFloatAsState(if (pressed) 0.96f else 1f, fluid(), label = "press")
    return this.scale(s)
        .semantics(mergeDescendants = true) { role = Role.Button; onClick(label) { onClick(); true } }
        .pointerInput(enabled) {
            if (enabled) detectTapGestures(onPress = { pressed = true; try { tryAwaitRelease() } finally { pressed = false } }, onTap = { onClick() })
        }
}

@Composable
fun Pill(text: String, color: Color, onColor: Color, modifier: Modifier = Modifier, onClick: () -> Unit) {
    val c by animateColorAsState(color, fluid(), label = "pill")
    Box(
        modifier.pressable(onClick = onClick).background(c, RoundedCornerShape(50)).padding(horizontal = 20.dp, vertical = 12.dp),
    ) { androidx.compose.material3.Text(text, color = onColor, style = MaterialTheme.typography.labelLarge) }
}

fun Context.dp(v: Int) = (v * resources.displayMetrics.density).toInt()
