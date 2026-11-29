package com.manojanasuri16.retrosync

import android.Manifest
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.os.PowerManager
import android.provider.Settings
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.animateContentSize
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.compose.ui.platform.LocalLifecycleOwner
import com.manojanasuri16.retrosync.engine.Wire
import java.io.File

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: android.os.Bundle?) {
        super.onCreate(savedInstanceState)
        Core.init(this)
        Core.state.value = Core.state.value.copy(devices = Core.store.seenDevices())
        enableEdgeToEdge()
        setContent { RetroTheme { App() } }
    }
}

// ---- permission helpers

fun hasAllFiles(): Boolean = if (Build.VERSION.SDK_INT >= 30) Environment.isExternalStorageManager() else true
fun hasNotif(c: Context): Boolean = Build.VERSION.SDK_INT < 33 ||
    c.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED
fun batteryOk(c: Context): Boolean = (c.getSystemService(Context.POWER_SERVICE) as PowerManager).isIgnoringBatteryOptimizations(c.packageName)

fun copy(c: Context, label: String, text: String) {
    (c.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).setPrimaryClip(ClipData.newPlainText(label, text))
    Toast.makeText(c, "$label copied", Toast.LENGTH_SHORT).show()
}

@Composable
fun App() {
    val ctx = LocalContext.current
    val st by Core.state.collectAsState()
    val haptic = LocalHapticFeedback.current
    var screen by remember { mutableStateOf(if (Core.store.firstRunDone) "home" else "setup") }
    var selDev by remember { mutableStateOf("") }          // device entry id for detail / pairing
    var addDev by remember { mutableStateOf(false) }
    var perms by remember { mutableIntStateOf(0) }      // bump to recompute permission state
    val reduce = reducedMotion()

    val lc = LocalLifecycleOwner.current.lifecycle
    DisposableEffect(lc) {
        val o = LifecycleEventObserver { _, e -> if (e == Lifecycle.Event.ON_RESUME) perms++ }
        lc.addObserver(o); onDispose { lc.removeObserver(o) }
    }
    // Haptics only at meaningful moments: a finished sync, an error.
    LaunchedEffect(st.syncCounter) { if (st.syncCounter > 0) haptic.performHapticFeedback(HapticFeedbackType.LongPress) }
    LaunchedEffect(st.error) { if (st.error != null) haptic.performHapticFeedback(HapticFeedbackType.LongPress) }

    val notifLauncher = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { perms++ }

    fun toggle() {
        haptic.performHapticFeedback(HapticFeedbackType.LongPress)
        if (st.running) {
            ctx.startService(Intent(ctx, ServerService::class.java).setAction(ServerService.ACTION_STOP))
        } else {
            if (!hasAllFiles()) { screen = "setup"; return }
            if (!hasNotif(ctx) && Build.VERSION.SDK_INT >= 33) notifLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
            ctx.startForegroundService(Intent(ctx, ServerService::class.java))
        }
    }

    val enter = if (reduce) fadeIn() else slideInHorizontally(fluid()) { it / 3 } + fadeIn()
    val exit = if (reduce) fadeOut() else slideOutHorizontally(fluid()) { it / 3 } + fadeOut()

    androidx.compose.runtime.CompositionLocalProvider(androidx.compose.material3.LocalContentColor provides MaterialTheme.colorScheme.onBackground) {
    Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background)) {
        Home(st, onToggle = ::toggle, onSettings = { screen = "settings" }, onAddDevice = { addDev = true },
            onDevices = { screen = "devices" }, onDevice = { selDev = it; screen = "device" }, perms = perms)
        AnimatedVisibility(screen == "pair", enter = enter, exit = exit) {
            PairScreen(st, "Pair a Nokia", Core.store.pairingKey(), onBack = { screen = "settings" }, onStart = ::toggle)
        }
        AnimatedVisibility(screen == "devices", enter = enter, exit = exit) {
            DevicesScreen(st, onBack = { screen = "home" }, onDevice = { selDev = it; screen = "device" }, onAdd = { addDev = true })
        }
        AnimatedVisibility(screen == "device", enter = enter, exit = exit) {
            DeviceDetail(st, selDev, onBack = { screen = "devices" }, onQr = { screen = "pairdev" })
        }
        AnimatedVisibility(screen == "pairdev", enter = enter, exit = exit) {
            val d = remember(selDev, st.devRev) { Core.store.device(selDev) }
            PairScreen(st, "Pair " + (d?.name ?: "device"), d?.key ?: "", onBack = { screen = "device" }, onStart = ::toggle)
        }
        AnimatedVisibility(screen == "settings", enter = enter, exit = exit) {
            Settings(onBack = { screen = "home" }, perms = perms, onPerm = { perms++ }, onSharedQr = { screen = "pair" })
        }
        AnimatedVisibility(screen == "setup", enter = enter, exit = exit) {
            Setup(st, perms, onStart = ::toggle, onNotif = { if (Build.VERSION.SDK_INT >= 33) notifLauncher.launch(Manifest.permission.POST_NOTIFICATIONS) },
                onDone = { Core.store.firstRunDone = true; screen = "home" })
        }
    }
    if (addDev) AddDeviceDialog(onDismiss = { addDev = false }, onAdd = { n ->
        val d = Core.store.addDevice(n); addDev = false; selDev = d.id; screen = "pairdev" })
    }
}

// ---- reusable bits

@Composable
fun Card(modifier: Modifier = Modifier, content: @Composable () -> Unit) {
    Box(modifier.fillMaxWidth().animateContentSize(fluid())
        .background(MaterialTheme.colorScheme.surfaceContainer, RoundedCornerShape(28.dp)).padding(20.dp)) {
        androidx.compose.runtime.CompositionLocalProvider(androidx.compose.material3.LocalContentColor provides MaterialTheme.colorScheme.onSurface) { Column { content() } }
    }
}

@Composable
fun Label(text: String) = Text(text, style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)

@Composable
fun TopBar(title: String, trailing: (@Composable () -> Unit)? = null, leading: (@Composable () -> Unit)? = null) {
    // translucent: content scrolls underneath; a soft fade instead of a divider
    val bg = MaterialTheme.colorScheme.background
    Column(Modifier.fillMaxWidth()) {
        Row(Modifier.fillMaxWidth().background(bg.copy(alpha = 0.86f)).windowInsetsPadding(WindowInsets.statusBars)
            .padding(horizontal = 20.dp, vertical = 10.dp), verticalAlignment = Alignment.CenterVertically) {
            leading?.invoke()
            Text(title, style = MaterialTheme.typography.headlineMedium, modifier = Modifier.weight(1f))
            trailing?.invoke()
        }
        Box(Modifier.fillMaxWidth().height(18.dp).background(Brush.verticalGradient(listOf(bg.copy(alpha = 0.86f), Color.Transparent))))
    }
}

@Composable
fun Home(st: UiState, onToggle: () -> Unit, onSettings: () -> Unit, onAddDevice: () -> Unit, onDevices: () -> Unit, onDevice: (String) -> Unit, perms: Int) {
    val ctx = LocalContext.current
    val devs = remember(st.devRev, perms) { Core.store.devices() }
    val seenF = remember(st.devRev, perms) { Core.store.folderSeen() }
    var folders by remember { mutableStateOf(Core.store.folders()) }
    var adding by remember { mutableStateOf(false) }
    val listState = rememberLazyListState()
    LaunchedEffect(st.log.size, perms, st.devRev) { folders = Core.store.folders() }
    val primary = MaterialTheme.colorScheme.primary
    val active = st.running
    val statusText = when {
        st.error != null -> st.error
        st.serving -> "Serving"
        st.pausedReason != null -> st.pausedReason
        active -> "Starting…"
        else -> "Stopped"
    }

    Box(Modifier.fillMaxSize()) {
        LazyColumn(state = listState, modifier = Modifier.fillMaxSize(),
            contentPadding = androidx.compose.foundation.layout.PaddingValues(start = 16.dp, end = 16.dp, top = 96.dp, bottom = 96.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)) {
            item(key = "status") {
                Card {
                    Label("Status")
                    Text(statusText ?: "", style = MaterialTheme.typography.headlineLarge,
                        color = if (st.error != null) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurface)
                    Spacer(Modifier.height(4.dp))
                    Text(if (st.ip.isNotEmpty() && st.serving) "${st.ip}:${st.port}" else "Not reachable by phones", style = MaterialTheme.typography.bodyLarge,
                        fontFamily = FontFamily.Monospace, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    Spacer(Modifier.height(16.dp))
                    Pill("Add device (QR)", primary, MaterialTheme.colorScheme.onPrimary, Modifier.fillMaxWidth(), onClick = onAddDevice)
                    Spacer(Modifier.height(8.dp))
                    Pill(if (active) "Stop serving" else "Start serving",
                        color = if (active) MaterialTheme.colorScheme.errorContainer else MaterialTheme.colorScheme.secondaryContainer,
                        onColor = if (active) MaterialTheme.colorScheme.onErrorContainer else MaterialTheme.colorScheme.onSecondaryContainer,
                        modifier = Modifier.fillMaxWidth(), onClick = onToggle)
                    if (!hasAllFiles()) {
                        Spacer(Modifier.height(10.dp))
                        Text("All files access is off, so received photos cannot be saved. Open Settings to allow it.",
                            style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.error)
                    }
                }
            }
            item(key = "devices-card") {
                Card {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Text("Devices", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f))
                        TextButton(onClick = onDevices) { Text("All (${devs.size})") }
                    }
                    if (devs.isEmpty()) Text("None yet. Add a device to get its own QR code, or a phone using the shared key appears here by itself.",
                        style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    devs.sortedByDescending { it.lastSeen }.take(4).forEach { d ->
                        DeviceRow(d, st, folders.count { it.device == d.boundId && d.boundId.isNotEmpty() }, Modifier.pressable { onDevice(d.id) })
                    }
                }
            }
            item(key = "folders-h") {
                Row(Modifier.fillMaxWidth().padding(top = 8.dp, start = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                    Text("Folders", style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f))
                    Pill("Add", MaterialTheme.colorScheme.secondaryContainer, MaterialTheme.colorScheme.onSecondaryContainer) { adding = true }
                }
            }
            if (folders.isEmpty()) item(key = "folders-empty") {
                Text("None yet. A folder appears here by itself when a paired phone syncs one, or add one to choose where it is stored.",
                    style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 4.dp))
            }
            val groups = folders.groupBy { it.device }.entries.sortedBy { Core.store.deviceName(it.key).lowercase() }
            groups.forEach { (dev, list) ->
            item(key = "g-" + dev) { Text(Core.store.deviceName(dev), style = MaterialTheme.typography.titleMedium,
                color = MaterialTheme.colorScheme.primary, modifier = Modifier.padding(start = 4.dp, top = 4.dp)) }
            items(list, key = { it.name + "\u0000" + it.device }) { f ->
                Card {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text(f.name, style = MaterialTheme.typography.titleMedium)
                            Text(f.root, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
                            Label(modeLabel(f.mode) + "  ·  " + (seenF[f.name + "\u0000" + f.device]?.let { "synced " + ago(it) } ?: "not synced yet"))
                        }
                        TextButton(onClick = { Core.store.removeFolder(f); folders = Core.store.folders() }) { Text("Remove") }
                    }
                }
            }
            }
            item(key = "act-h") { Text("Activity", style = MaterialTheme.typography.titleLarge, modifier = Modifier.padding(top = 8.dp, start = 4.dp)) }
            item(key = "last") {
                Card { Label("Last sync"); Text(st.lastActivity, style = MaterialTheme.typography.bodyLarge) }
            }
            items(st.log.take(100), key = { it.id }) { l ->
                Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp)) {
                    Text(l.time, style = MaterialTheme.typography.bodyMedium, fontFamily = FontFamily.Monospace, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    Spacer(Modifier.size(8.dp))
                    Text(l.text, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.weight(1f))
                }
            }
        }
        Box(Modifier.align(Alignment.TopCenter)) {
            TopBar("RetroSync", trailing = { Pill("Settings", Color.Transparent, MaterialTheme.colorScheme.primary, onClick = onSettings) })
        }
        // scroll-edge fade at the bottom instead of a hard cut
        Box(Modifier.align(Alignment.BottomCenter).fillMaxWidth().height(40.dp).windowInsetsPadding(WindowInsets.navigationBars)
            .background(Brush.verticalGradient(listOf(Color.Transparent, MaterialTheme.colorScheme.background.copy(alpha = 0.9f)))))
    }
    if (adding) AddFolderDialog(onDismiss = { adding = false }, onAdd = { Core.store.addFolder(it); folders = Core.store.folders(); adding = false })
}

fun modeLabel(m: String) = when (m) {
    "sendonly" -> "Phones upload only"
    "receiveonly" -> "Phones download only"
    else -> "Two-way"
}

@Composable
fun AddFolderDialog(onDismiss: () -> Unit, onAdd: (FolderRow) -> Unit) {
    var name by remember { mutableStateOf("") }
    var dir by remember { mutableStateOf("") }
    var mode by remember { mutableStateOf("twoway") }
    var device by remember { mutableStateOf("") }
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri: Uri? ->
        treePath(uri)?.let { dir = it }
    }
    val shown = dir.ifEmpty { File(Core.store.baseDir, name.ifEmpty { "<name>" }).path }
    AlertDialog(onDismissRequest = onDismiss,
        title = { Text("Add a folder") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(name, { name = it }, label = { Text("Folder name on the phone") }, singleLine = true)
                OutlinedTextField(shown, { dir = it }, label = { Text("Stored in") }, supportingText = { Text("Default: Pictures/RetroSync/<name>") })
                TextButton(onClick = { picker.launch(null) }) { Text("Choose directory…") }
                OutlinedTextField(device, { device = it }, label = { Text("Only for device id (optional)") }, singleLine = true)
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    listOf("twoway" to "Two-way", "sendonly" to "Upload only", "receiveonly" to "Download only").forEach { (m, l) ->
                        Pill(l, if (mode == m) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.secondaryContainer,
                            if (mode == m) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSecondaryContainer) { mode = m }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(enabled = name.isNotBlank(), onClick = { onAdd(FolderRow(name.trim(), shown, device.trim(), mode)) }) { Text("Add") }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } })
}

/** content://...tree/primary:Pictures/x -> /storage/emulated/0/Pictures/x (primary storage only). */
fun treePath(uri: Uri?): String? {
    val id = uri?.lastPathSegment ?: return null
    val (vol, rest) = id.split(":", limit = 2).let { it[0] to it.getOrElse(1) { "" } }
    if (vol != "primary") return null
    return File(Environment.getExternalStorageDirectory(), rest).path
}

@Composable
fun Row2(title: String, sub: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) { Text(title, style = MaterialTheme.typography.titleMedium); Text(sub, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant) }
        Switch(checked, onChange)
    }
}

fun openAllFiles(c: Context) {
    val i = if (Build.VERSION.SDK_INT >= 30) Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:${c.packageName}"))
    else Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:${c.packageName}"))
    c.startActivity(i)
}

@Composable
fun Settings(onBack: () -> Unit, perms: Int, onPerm: () -> Unit, onSharedQr: () -> Unit) {
    val ctx = LocalContext.current
    var wifi by remember { mutableStateOf(Core.store.wifiOnly) }
    var charge by remember { mutableStateOf(Core.store.chargingOnly) }
    var key by remember { mutableStateOf(Core.store.pairingKey()) }
    var confirm by remember { mutableStateOf(false) }
    var shared by remember { mutableStateOf(Core.store.allowShared) }
    Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background)) {
        Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(top = 96.dp, bottom = 24.dp).padding(horizontal = 16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Card {
                Label("Serve only when")
                Row2("On Wi-Fi", "Pause on mobile data", wifi) { wifi = it; Core.store.wifiOnly = it }
                Row2("Charging", "Pause on battery", charge) { charge = it; Core.store.chargingOnly = it }
            }
            Card {
                Label("Permissions")
                PermRow("All files access", "Needed to save photos in the folders you choose", hasAllFiles(), perms) { openAllFiles(ctx) }
                PermRow("Notifications", "Shows the serving status and a Stop button", hasNotif(ctx), perms) {
                    ctx.startActivity(Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(Settings.EXTRA_APP_PACKAGE, ctx.packageName)) }
                PermRow("Unrestricted battery", "Keeps the server alive with the screen off", batteryOk(ctx), perms) {
                    @Suppress("BatteryLife")
                    ctx.startActivity(Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:${ctx.packageName}"))) }
            }
            Card {
                Row2("Allow phones that use the shared key", "On: a phone with the shared key appears as a new device. Off: only devices added with their own QR can connect.", shared) { shared = it; Core.store.allowShared = it }
            }
            Card {
                Label("Shared pairing key")
                Text(key, style = MaterialTheme.typography.bodyLarge, fontFamily = FontFamily.Monospace)
                Spacer(Modifier.height(8.dp))
                Pill("Show shared QR", MaterialTheme.colorScheme.secondaryContainer, MaterialTheme.colorScheme.onSecondaryContainer, onClick = onSharedQr)
                Spacer(Modifier.height(8.dp))
                Pill("Make a new key", MaterialTheme.colorScheme.errorContainer, MaterialTheme.colorScheme.onErrorContainer) { confirm = true }
                Spacer(Modifier.height(6.dp))
                Label("A new key locks out every phone until you type it in there.")
            }
            Text("RetroSync 1.0.3 · traffic is not encrypted: use a Wi-Fi you trust.", style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 4.dp))
        }
        Box(Modifier.align(Alignment.TopCenter)) {
            TopBar("Settings", trailing = { Pill("Done", Color.Transparent, MaterialTheme.colorScheme.primary, onClick = onBack) })
        }
    }
    if (confirm) AlertDialog(onDismissRequest = { confirm = false },
        title = { Text("Make a new key?") }, text = { Text("Phones already paired will be refused until you enter the new key on them.") },
        confirmButton = { TextButton(onClick = { key = Core.store.regenerateKey(); confirm = false }) { Text("Make new key") } },
        dismissButton = { TextButton(onClick = { confirm = false }) { Text("Cancel") } })
}

@Composable
fun PermRow(title: String, sub: String, ok: Boolean, perms: Int, onFix: () -> Unit) {
    Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.titleMedium)
            Text(if (ok) "Allowed" else sub, style = MaterialTheme.typography.bodyMedium,
                color = if (ok) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant)
        }
        if (!ok) Pill("Allow", MaterialTheme.colorScheme.primary, MaterialTheme.colorScheme.onPrimary, onClick = onFix)
    }
}

@Composable
fun Setup(st: UiState, perms: Int, onStart: () -> Unit, onNotif: () -> Unit, onDone: () -> Unit) {
    val ctx = LocalContext.current
    val key = remember { Core.store.pairingKey() }
    val files = hasAllFiles()
    Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background)) {
        Column(Modifier.fillMaxSize().windowInsetsPadding(WindowInsets.statusBars).windowInsetsPadding(WindowInsets.navigationBars)
            .padding(horizontal = 16.dp, vertical = 24.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Text("Set up RetroSync", style = MaterialTheme.typography.headlineLarge, modifier = Modifier.padding(horizontal = 4.dp))
            Text("This phone becomes the sync server for your Nokias. Three things first.", style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 4.dp))
            Card {
                Label("1  Allow saving photos")
                Text("RetroSync stores received files in ordinary folders, so it needs All files access.", style = MaterialTheme.typography.bodyMedium)
                Spacer(Modifier.height(8.dp))
                if (files) Text("Allowed", color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.titleMedium)
                else Pill("Allow all files access", MaterialTheme.colorScheme.primary, MaterialTheme.colorScheme.onPrimary) { openAllFiles(ctx) }
            }
            Card {
                Label("2  Notifications and battery")
                Text("Lets the server stay on with the screen off, and shows a Stop button.", style = MaterialTheme.typography.bodyMedium)
                Spacer(Modifier.height(8.dp))
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    if (!hasNotif(ctx)) Pill("Notifications", MaterialTheme.colorScheme.secondaryContainer, MaterialTheme.colorScheme.onSecondaryContainer, onClick = onNotif)
                    if (!batteryOk(ctx)) Pill("Battery", MaterialTheme.colorScheme.secondaryContainer, MaterialTheme.colorScheme.onSecondaryContainer) {
                        @Suppress("BatteryLife")
                        ctx.startActivity(Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:${ctx.packageName}"))) }
                    if (hasNotif(ctx) && batteryOk(ctx)) Text("Allowed", color = MaterialTheme.colorScheme.primary, style = MaterialTheme.typography.titleMedium)
                }
            }
            Card {
                Label("3  Enter this on each Nokia")
                Text(key, style = MaterialTheme.typography.titleLarge, fontFamily = FontFamily.Monospace)
                Text("Port 8388 · address shown on the next screen once serving", style = MaterialTheme.typography.bodyMedium)
                Text("Receiving folder: ${File(Core.store.baseDir, "<folder name>").path}", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                Spacer(Modifier.height(10.dp))
                PairingQr(st, onStart)
                Spacer(Modifier.height(6.dp))
                Text("On the Nokia: RetroSync > Scan QR (or Add server to type the address and key).", style = MaterialTheme.typography.bodyMedium)
            }
            Spacer(Modifier.weight(1f))
            Pill("Continue", MaterialTheme.colorScheme.primary, MaterialTheme.colorScheme.onPrimary, Modifier.fillMaxWidth(), onClick = onDone)
        }
    }
}

@Composable
fun PairScreen(st: UiState, title: String, key: String, onBack: () -> Unit, onStart: () -> Unit) {
    Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background)) {
        Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).windowInsetsPadding(WindowInsets.navigationBars)
            .padding(start = 16.dp, end = 16.dp, top = 96.dp, bottom = 24.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Card { if (key.isEmpty()) Text("This device has no key of its own.") else PairingQr(st, onStart, key) }
            Text("Point the Nokia camera at the code from about 15 to 25 cm. Traffic is not encrypted, so pair on a Wi-Fi you trust.",
                style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 4.dp))
        }
        Box(Modifier.align(Alignment.TopCenter)) {
            TopBar(title, trailing = { Pill("Done", Color.Transparent, MaterialTheme.colorScheme.primary, onClick = onBack) })
        }
    }
}
