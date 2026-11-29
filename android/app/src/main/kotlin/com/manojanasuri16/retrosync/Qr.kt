package com.manojanasuri16.retrosync

import android.app.Activity
import android.content.Context
import android.content.ContextWrapper
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.google.zxing.BarcodeFormat
import com.google.zxing.EncodeHintType
import com.google.zxing.qrcode.QRCodeWriter
import com.google.zxing.qrcode.decoder.ErrorCorrectionLevel
import com.manojanasuri16.retrosync.engine.PairingCodec
import com.manojanasuri16.retrosync.engine.QrLayout
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.width
import androidx.compose.material3.Switch
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.compose.ui.window.DialogWindowProvider
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import android.view.WindowManager

/** Module matrix (no quiet zone; the renderer adds 4 modules). */
fun qrModules(text: String, ecc: ErrorCorrectionLevel = ErrorCorrectionLevel.L): Array<BooleanArray> {
    val m = QRCodeWriter().encode(text, BarcodeFormat.QR_CODE, 0, 0,
        mapOf(EncodeHintType.ERROR_CORRECTION to ecc, EncodeHintType.MARGIN to 0, EncodeHintType.CHARACTER_SET to "ISO-8859-1"))
    return Array(m.height) { y -> BooleanArray(m.width) { x -> m.get(x, y) } }
}

/** Pure white, pure black, square modules of a whole number of pixels, whole-pixel centring. No rounding, gradients or animation. */
@Composable
fun QrCanvas(text: String, ecc: ErrorCorrectionLevel, modifier: Modifier = Modifier) {
    val mods = remember(text, ecc) { qrModules(text, ecc) }
    Canvas(modifier) {
        drawRect(Color.White)
        val cell = QrLayout.moduleSize(minOf(size.width, size.height).toInt(), mods.size)
        val side = QrLayout.side(mods.size, cell)
        val ox = QrLayout.offset(size.width.toInt(), side) + QrLayout.QUIET * cell
        val oy = QrLayout.offset(size.height.toInt(), side) + QrLayout.QUIET * cell
        for (y in mods.indices) for (x in mods.indices) if (mods[y][x])
            drawRect(Color.Black, Offset((ox + x * cell).toFloat(), (oy + y * cell).toFloat()), Size(cell.toFloat(), cell.toFloat()))
    }
}

private fun Context.activity(): Activity? { var c = this; while (c is ContextWrapper) { if (c is Activity) return c; c = c.baseContext }; return null }

/** Max screen brightness while this is composed. */
@Composable
fun MaxBrightness() {
    val ctx = LocalContext.current
    DisposableEffect(Unit) {
        val w = ctx.activity()?.window
        val old = w?.attributes?.screenBrightness
        w?.let { it.attributes = it.attributes.apply { screenBrightness = 1f } }
        onDispose { w?.let { win -> win.attributes = win.attributes.apply { screenBrightness = old ?: -1f } } }
    }
}

/** QR card content: the code (forced white card, ~80% width) plus address and key, or a clear message. */
@Composable
fun PairingQr(st: UiState, onStart: () -> Unit, key: String = remember { Core.store.pairingKey() }) {
    val name = Core.store.serverName
    val payload = if (st.serving && st.ip.isNotEmpty()) PairingCodec.encode(st.ip, st.port, key, QrLayout.shortName(PairingCodec.sanitizeName(name))) else null
    if (payload == null) {
        val why = when {
            !st.running -> "The server is not running, so there is no address to put in a QR code."
            st.ip.isEmpty() || !st.serving -> "No Wi-Fi address yet. Connect to Wi-Fi (${st.pausedReason ?: "waiting for the server"}) and the QR code appears here."
            else -> "This address cannot be put in a QR code."
        }
        Text(why, style = MaterialTheme.typography.bodyMedium)
        if (!st.running) {
            Spacer(Modifier.height(10.dp))
            Pill("Start serving", MaterialTheme.colorScheme.primary, MaterialTheme.colorScheme.onPrimary, Modifier.fillMaxWidth(), onClick = onStart)
        }
        return
    }
    MaxBrightness()
    var match by remember { mutableStateOf(Core.store.matchNokia) }
    var step by remember { mutableStateOf(Core.store.qrStep.coerceIn(0, QrLayout.STEPS.size - 1)) }
    var big by remember { mutableStateOf(false) }
    val ecc = if (match) ErrorCorrectionLevel.L else ErrorCorrectionLevel.M
    val density = LocalDensity.current
    Column(Modifier.fillMaxWidth(), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(10.dp)) {
        BoxWithConstraints(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
            val fullPx = with(density) { maxWidth.roundToPx() }
            val wPx = QrLayout.widthForStep(fullPx, step, match)
            val wDp = with(density) { wPx.toDp() }
            QrCanvas(payload, ecc, Modifier.width(wDp).aspectRatio(1f).clickable { big = true })
        }
        Pill("Fill screen", MaterialTheme.colorScheme.primary, MaterialTheme.colorScheme.onPrimary, Modifier.fillMaxWidth()) { big = true }
        if (!match) Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.SpaceBetween) {
            Text("QR size", style = MaterialTheme.typography.bodyLarge)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Pill("Smaller", MaterialTheme.colorScheme.secondaryContainer, MaterialTheme.colorScheme.onSecondaryContainer) { step = (step - 1).coerceAtLeast(0); Core.store.qrStep = step }
                Pill("Larger", MaterialTheme.colorScheme.secondaryContainer, MaterialTheme.colorScheme.onSecondaryContainer) { step = (step + 1).coerceAtMost(QrLayout.STEPS.size - 1); Core.store.qrStep = step }
            }
        }
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.SpaceBetween) {
            Text("Match Nokia camera (high contrast, larger code)", style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f).padding(end = 12.dp))
            Switch(match, { match = it; Core.store.matchNokia = it })
        }
        Text("${st.ip}:${st.port}", style = MaterialTheme.typography.titleLarge, fontFamily = FontFamily.Monospace, textAlign = TextAlign.Center)
        Text(key, style = MaterialTheme.typography.bodyLarge, fontFamily = FontFamily.Monospace, textAlign = TextAlign.Center)
        Text("On the Nokia: RetroSync > Scan QR", style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center, modifier = Modifier.padding(horizontal = 4.dp))
        Text("Hold the Nokia 15-25 cm away, keep the code filling the camera view, and keep still. If the Nokia cannot focus, step back a bit.",
            style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center)
    }
    if (big) BigQr(payload, ecc) { big = false }
}

/** Full-screen, immersive, pure white page with the largest whole-pixel QR. Tap or Back closes. */
@Composable
fun BigQr(payload: String, ecc: ErrorCorrectionLevel, onClose: () -> Unit) {
    Dialog(onDismissRequest = onClose, properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false)) {
        val view = LocalView.current
        DisposableEffect(view) {
            val w = (view.parent as? DialogWindowProvider)?.window
            if (w != null) {
                WindowCompat.setDecorFitsSystemWindows(w, false)
                w.attributes = w.attributes.apply { screenBrightness = 1f }
                w.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                if (android.os.Build.VERSION.SDK_INT >= 28) w.attributes = w.attributes.apply {
                    layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES }
                WindowInsetsControllerCompat(w, view).apply {
                    systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                    hide(WindowInsetsCompat.Type.systemBars())
                }
            }
            onDispose { w?.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) }
        }
        QrCanvas(payload, ecc, Modifier.fillMaxSize().clickable(indication = null, interactionSource = remember { androidx.compose.foundation.interaction.MutableInteractionSource() }) { onClose() })
    }
}
