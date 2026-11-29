package com.manojanasuri16.retrosync.engine

import java.io.File
import java.security.SecureRandom

/** A folder the server serves. [device] blank = any paired phone. [mode] is the server's view. */
data class FolderCfg(
    val name: String,
    val root: File,
    val device: String = "",
    val mode: String = "twoway",
    val ignores: List<String> = emptyList(),
    val stateDir: File
)

/** Snapshot of the server settings. [devices] maps deviceid -> key; [pairingKey] is accepted from any device. */
data class ServerConfig(
    val name: String = "retrosync",
    val port: Int = Wire.DEFAULT_PORT,
    val discoveryPort: Int = Wire.DEFAULT_DISCOVERY_PORT,
    val retainDays: Int = Folder.DEFAULT_RETAIN_DAYS,
    val devices: Map<String, String> = emptyMap(),
    val pairingKey: String = "",
    val folders: List<FolderCfg> = emptyList(),
    /** Per-device keys and bindings (see [DeviceEntry]). */
    val entries: List<DeviceEntry> = emptyList(),
    /** May a phone that only knows the shared [pairingKey] connect? */
    val allowShared: Boolean = true
)

/** What the server needs from its host (the Android app, or the test harness). */
interface Host {
    fun config(): ServerConfig
    fun log(msg: String)
    /** An authenticated phone asked for a folder that does not exist; return a new one to create it, or null to refuse. */
    fun autoCreate(name: String, device: String): FolderCfg? = null
    /** Non-null = the server must not serve any folder right now, and this says why (sent to the phone as ERR nofolder). */
    fun blocker(): String? = null
    /** An entry's key was used by [deviceId] for the first time: bind them (the host persists it). */
    fun onBind(entryId: String, deviceId: String) {}
    /** A phone connected with the shared key. */
    fun onSharedDevice(deviceId: String) {}
    fun onSessionStart(device: String, folder: String) {}
    fun onSessionEnd(device: String, folder: String) {}
    fun onStored(file: File) {}
    fun onSession(device: String, folder: String, filesIn: Int, filesOut: Int, deleted: Int, bytesIn: Long, bytesOut: Long) {}
}

object Keys {
    /** Same scheme as `retrosyncd.py key`: 16 random bytes as 32 hex characters. */
    fun newKey(): String {
        val b = ByteArray(16)
        SecureRandom().nextBytes(b)
        return b.joinToString("") { "%02x".format(it) }
    }
}
