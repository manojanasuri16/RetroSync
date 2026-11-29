package com.manojanasuri16.retrosync

import android.content.Context
import android.content.SharedPreferences
import android.os.Build
import android.os.Environment
import com.manojanasuri16.retrosync.engine.DeviceBook
import com.manojanasuri16.retrosync.engine.DeviceRec
import com.manojanasuri16.retrosync.engine.FolderCfg
import com.manojanasuri16.retrosync.engine.Json
import com.manojanasuri16.retrosync.engine.Keys
import com.manojanasuri16.retrosync.engine.ServerConfig
import com.manojanasuri16.retrosync.engine.Wire
import java.io.File

data class FolderRow(val name: String, val root: String, val device: String, val mode: String)

/** Settings in SharedPreferences. The pairing key is the app-wide key every paired phone presents. */
class Store(ctx: Context) {
    private val p: SharedPreferences = ctx.applicationContext.getSharedPreferences("retrosync", Context.MODE_PRIVATE)

    val baseDir: File get() = File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_PICTURES), "RetroSync")
    private val stateBase: File get() = File(Environment.getExternalStorageDirectory(), "RetroSync/.state")

    @Synchronized fun pairingKey(): String {
        var k = p.getString("key", null)
        if (k == null) { k = Keys.newKey(); p.edit().putString("key", k).apply() }
        return k
    }
    @Synchronized fun regenerateKey(): String { val k = Keys.newKey(); p.edit().putString("key", k).apply(); return k }

    var serverName: String
        get() = p.getString("name", null) ?: Build.MODEL.ifBlank { "android" }
        set(v) { p.edit().putString("name", v).apply() }
    var matchNokia: Boolean
        get() = p.getBoolean("matchNokia", true)
        set(v) { p.edit().putBoolean("matchNokia", v).apply() }
    var qrStep: Int
        get() = p.getInt("qrStep", 2)
        set(v) { p.edit().putInt("qrStep", v).apply() }
    var wifiOnly: Boolean
        get() = p.getBoolean("wifiOnly", true)
        set(v) { p.edit().putBoolean("wifiOnly", v).apply() }
    var chargingOnly: Boolean
        get() = p.getBoolean("chargingOnly", false)
        set(v) { p.edit().putBoolean("chargingOnly", v).apply() }
    var firstRunDone: Boolean
        get() = p.getBoolean("firstRun", false)
        set(v) { p.edit().putBoolean("firstRun", v).apply() }
    var wasRunning: Boolean
        get() = p.getBoolean("running", false)
        set(v) { p.edit().putBoolean("running", v).apply() }

    @Synchronized fun folders(): List<FolderRow> {
        val s = p.getString("folders", "[]") ?: "[]"
        return try {
            (Json.parse(s) as List<*>).map {
                val m = it as Map<*, *>
                FolderRow(m["name"] as String, m["root"] as String, m["device"] as? String ?: "", m["mode"] as? String ?: "twoway")
            }
        } catch (e: Exception) { emptyList() }
    }

    @Synchronized fun saveFolders(list: List<FolderRow>) {
        val j = list.map { mapOf("name" to it.name, "root" to it.root, "device" to it.device, "mode" to it.mode) }
        p.edit().putString("folders", Json.write(j).toString()).apply()
    }

    @Synchronized fun addFolder(f: FolderRow) = saveFolders(folders().filterNot { it.name == f.name && it.device == f.device } + f)
    @Synchronized fun removeFolder(f: FolderRow) = saveFolders(folders().filterNot { it == f })

    @Synchronized fun seenDevices(): Map<String, Long> = try {
        (Json.parse(p.getString("seen", "{}")!!) as Map<*, *>).entries.associate { it.key as String to (it.value as Long) }
    } catch (e: Exception) { emptyMap() }

    @Synchronized fun seen(device: String) {
        val m = LinkedHashMap(seenDevices()); m[device] = System.currentTimeMillis()
        p.edit().putString("seen", Json.write(m).toString()).apply()
    }

    fun stateDirFor(name: String, device: String) = File(File(stateBase, if (device.isEmpty()) "_any" else Wire.enc(device)), Wire.enc(name))

    // ---- devices (1.0.3). Persisted as JSON; the first run after an upgrade migrates the old single-key setup.

    private var bookCache: DeviceBook? = null

    @Synchronized private fun book(): DeviceBook {
        bookCache?.let { return it }
        val b = DeviceBook.fromJson(p.getString("devices", null))
        if (!p.getBoolean("devmig", false)) {
            b.migrate(seenDevices(), folders().map { it.device })
            p.edit().putString("devices", b.toJson()).putBoolean("devmig", true).apply()
        }
        bookCache = b
        return b
    }
    private fun persist() { p.edit().putString("devices", book().toJson()).apply(); Core.bumpDevices() }

    var allowShared: Boolean
        get() = p.getBoolean("allowShared", true)
        set(v) { p.edit().putBoolean("allowShared", v).apply() }

    @Synchronized fun devices(): List<DeviceRec> = book().recs.toList()
    @Synchronized fun device(id: String): DeviceRec? = book().byId(id)
    @Synchronized fun deviceName(deviceId: String): String = if (deviceId.isEmpty()) "Any device" else book().displayName(deviceId)
    @Synchronized fun addDevice(name: String): DeviceRec = book().add(name, System.currentTimeMillis()).also { persist() }
    @Synchronized fun renameDevice(id: String, name: String) { book().rename(id, name); persist() }
    @Synchronized fun revokeDevice(id: String, on: Boolean) { book().revoke(id, on); persist() }
    @Synchronized fun resetDevice(id: String) { book().resetPairing(id); persist() }
    /** Removes the device and its folder entries; files and state on disk stay. */
    @Synchronized fun removeDevice(id: String) {
        val d = book().byId(id) ?: return
        if (d.boundId.isNotEmpty()) saveFolders(folders().filterNot { it.device == d.boundId })
        book().remove(id); persist()
    }
    @Synchronized fun bindDevice(entryId: String, deviceId: String) { book().bind(entryId, deviceId); persist() }
    @Synchronized fun noteSharedDevice(deviceId: String) { if (book().byDeviceId(deviceId) == null) { book().noteShared(deviceId, System.currentTimeMillis()); persist() } }
    @Synchronized fun noteSession(deviceId: String, folder: String, files: Long, bytes: Long) {
        val now = System.currentTimeMillis()
        book().noteSession(deviceId, now, files, bytes)
        val m = LinkedHashMap(folderSeen()); m[folder + "\u0000" + deviceId] = now
        p.edit().putString("flast", Json.write(m).toString()).apply()
        persist()
    }
    @Synchronized fun folderSeen(): Map<String, Long> = try {
        (Json.parse(p.getString("flast", "{}")!!) as Map<*, *>).entries.associate { it.key as String to (it.value as Long) }
    } catch (e: Exception) { emptyMap() }

    fun config(): ServerConfig = ServerConfig(
        name = serverName.replace(Regex("\\s+"), "-"),
        pairingKey = pairingKey(),
        folders = folders().map {
            FolderCfg(it.name, File(it.root), it.device, it.mode,
                listOf(".trashed-*", ".pending-*", ".thumbnails"), stateDirFor(it.name, it.device))
        },
        entries = synchronized(this) { book().entries() },
        allowShared = allowShared
    )

    /**
     * A phone with a valid key asked for a folder we do not have. Layout: <base>/<device name>/<folder>, decided now
     * and stored with the folder, so renaming the device later moves nothing.
     */
    @Synchronized fun autoCreate(name: String, device: String): FolderRow? {
        val dir = DeviceBook.folderDir(baseDir, if (device.isEmpty()) "Any device" else book().displayName(device), device, name,
            folders().map { it.root to it.device })
        val row = FolderRow(name, dir.path, device, "twoway")
        addFolder(row)
        return row
    }
}
