package com.manojanasuri16.retrosync

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.manojanasuri16.retrosync.engine.DeviceRec
import com.manojanasuri16.retrosync.engine.Wire

fun ago(ts: Long): String {
    if (ts <= 0) return "never"
    val s = (System.currentTimeMillis() - ts) / 1000
    return when {
        s < 60 -> "just now"
        s < 3600 -> "${s / 60} min ago"
        s < 86400 -> "${s / 3600} h ago"
        else -> java.text.SimpleDateFormat("d MMM HH:mm").format(java.util.Date(ts))
    }
}

fun statusOf(d: DeviceRec, st: UiState): String = when {
    d.revoked -> "Access revoked"
    d.boundId.isNotEmpty() && d.boundId in st.syncing -> "Syncing now"
    d.lastSeen > 0 -> "Idle · last sync " + ago(d.lastSeen)
    d.boundId.isEmpty() && d.key.isNotEmpty() -> "Waiting for first connection"
    else -> "Never connected"
}

@Composable
fun DeviceRow(d: DeviceRec, st: UiState, folderCount: Int, modifier: Modifier = Modifier) {
    Column(modifier.fillMaxWidth().padding(vertical = 8.dp)) {
        Text(d.name, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
        Text(statusOf(d, st), style = MaterialTheme.typography.bodyMedium,
            color = if (d.revoked) MaterialTheme.colorScheme.error else if (d.boundId in st.syncing && d.boundId.isNotEmpty()) MaterialTheme.colorScheme.primary
            else MaterialTheme.colorScheme.onSurfaceVariant)
        Label("$folderCount folders · ${d.filesIn} files received (${Wire.humanSize(d.bytesIn)})")
    }
}

@Composable
fun AddDeviceDialog(onDismiss: () -> Unit, onAdd: (String) -> Unit) {
    var name by remember { mutableStateOf("") }
    AlertDialog(onDismissRequest = onDismiss, title = { Text("Add device") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(name, { name = it.take(40) }, label = { Text("Name, for example Nokia N79") }, singleLine = true)
                Text("It gets its own pairing key and QR code. Its folders are stored under Pictures/RetroSync/<name>/.", style = MaterialTheme.typography.bodyMedium)
            }
        },
        confirmButton = { TextButton(enabled = name.isNotBlank(), onClick = { onAdd(name.trim()) }) { Text("Create and show QR") } },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } })
}

@Composable
fun DevicesScreen(st: UiState, onBack: () -> Unit, onDevice: (String) -> Unit, onAdd: () -> Unit) {
    val devs = remember(st.devRev, st.syncing) { Core.store.devices().sortedByDescending { it.lastSeen } }
    val folders = remember(st.devRev) { Core.store.folders() }
    Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background)) {
        LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 96.dp, bottom = 32.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)) {
            item { Pill("Add device (QR)", MaterialTheme.colorScheme.primary, MaterialTheme.colorScheme.onPrimary, Modifier.fillMaxWidth(), onClick = onAdd) }
            if (devs.isEmpty()) item { Text("No devices yet.", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant) }
            items(devs, key = { it.id }) { d ->
                Card(Modifier.pressable { onDevice(d.id) }) {
                    DeviceRow(d, st, folders.count { it.device == d.boundId && d.boundId.isNotEmpty() })
                }
            }
        }
        Box(Modifier.align(Alignment.TopCenter)) { TopBar("Devices", trailing = { Pill("Done", Color.Transparent, MaterialTheme.colorScheme.primary, onClick = onBack) }) }
    }
}

@Composable
fun DeviceDetail(st: UiState, id: String, onBack: () -> Unit, onQr: () -> Unit) {
    val d = remember(id, st.devRev, st.syncing) { Core.store.device(id) }
    val folders = remember(id, st.devRev) { Core.store.folders().filter { d != null && d.boundId.isNotEmpty() && it.device == d.boundId } }
    val seenF = remember(st.devRev) { Core.store.folderSeen() }
    var dialog by remember { mutableStateOf("") }
    var newName by remember(d?.name) { mutableStateOf(d?.name ?: "") }
    Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background)) {
        if (d == null) { Text("Device removed.", Modifier.padding(top = 100.dp, start = 20.dp)) } else
        LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 96.dp, bottom = 32.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)) {
            item {
                Card {
                    DeviceRow(d, st, folders.size)
                    Label(if (d.key.isEmpty()) "Uses the shared key" else "Own pairing key" + if (d.boundId.isEmpty()) " (not used yet)" else "")
                    if (d.boundId.isNotEmpty()) Label("Device id " + d.boundId)
                }
            }
            item {
                Card {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        Pill("Rename", MaterialTheme.colorScheme.secondaryContainer, MaterialTheme.colorScheme.onSecondaryContainer) { dialog = "rename" }
                        if (d.key.isNotEmpty()) Pill("Show QR", MaterialTheme.colorScheme.primary, MaterialTheme.colorScheme.onPrimary, onClick = onQr)
                    }
                    Spacer(Modifier.height(8.dp))
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        if (d.revoked) Pill("Allow again", MaterialTheme.colorScheme.secondaryContainer, MaterialTheme.colorScheme.onSecondaryContainer) { Core.store.revokeDevice(d.id, false) }
                        else Pill("Revoke access", MaterialTheme.colorScheme.errorContainer, MaterialTheme.colorScheme.onErrorContainer) { dialog = "revoke" }
                        if (d.key.isNotEmpty()) Pill("Reset pairing", MaterialTheme.colorScheme.secondaryContainer, MaterialTheme.colorScheme.onSecondaryContainer) { dialog = "reset" }
                    }
                    Spacer(Modifier.height(8.dp))
                    Pill("Remove", MaterialTheme.colorScheme.errorContainer, MaterialTheme.colorScheme.onErrorContainer) { dialog = "remove" }
                }
            }
            item { Text("Folders", style = MaterialTheme.typography.titleLarge, modifier = Modifier.padding(start = 4.dp)) }
            if (folders.isEmpty()) item { Text("None yet: a folder appears when this device syncs one.", style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(horizontal = 4.dp)) }
            items(folders, key = { it.name + "\u0000" + it.device }) { f ->
                Card {
                    Text(f.name, style = MaterialTheme.typography.titleMedium)
                    Text(f.root, style = MaterialTheme.typography.bodyMedium, fontFamily = FontFamily.Monospace, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    Label(modeLabel(f.mode) + "  ·  " + (seenF[f.name + "\u0000" + f.device]?.let { "synced " + ago(it) } ?: "not synced yet"))
                }
            }
        }
        Box(Modifier.align(Alignment.TopCenter)) { TopBar(d?.name ?: "Device", trailing = { Pill("Done", Color.Transparent, MaterialTheme.colorScheme.primary, onClick = onBack) }) }
    }
    if (d != null) when (dialog) {
        "rename" -> AlertDialog(onDismissRequest = { dialog = "" }, title = { Text("Rename device") },
            text = { OutlinedTextField(newName, { newName = it.take(40) }, singleLine = true) },
            confirmButton = { TextButton(enabled = newName.isNotBlank(), onClick = { Core.store.renameDevice(d.id, newName); dialog = "" }) { Text("Rename") } },
            dismissButton = { TextButton(onClick = { dialog = "" }) { Text("Cancel") } })
        "revoke" -> Confirm("Revoke access?", "${d.name} will be refused until you allow it again. Its files stay where they are.", "Revoke", { dialog = "" }) { Core.store.revokeDevice(d.id, true); dialog = "" }
        "reset" -> Confirm("Reset pairing?", "Makes a new key and unbinds the device. The old key stops working and the device must scan the new QR code.", "Reset", { dialog = "" }) { Core.store.resetDevice(d.id); dialog = "" }
        "remove" -> Confirm("Remove ${d.name}?", "The device and its folder entries are removed from RetroSync. Files already received stay on this phone, nothing is deleted. A phone using the shared key would show up again as a new device the next time it connects.",
            "Remove", { dialog = "" }) { Core.store.removeDevice(d.id); dialog = ""; onBack() }
    }
}

@Composable
fun Confirm(title: String, text: String, action: String, onCancel: () -> Unit, onOk: () -> Unit) =
    AlertDialog(onDismissRequest = onCancel, title = { Text(title) }, text = { Text(text) },
        confirmButton = { TextButton(onClick = onOk) { Text(action) } }, dismissButton = { TextButton(onClick = onCancel) { Text("Cancel") } })
