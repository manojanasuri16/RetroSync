package com.manojanasuri16.retrosync.engine

import java.io.File
import java.security.SecureRandom

/**
 * What the server needs to authenticate one device entry. [key] blank = the device uses the shared key (it is
 * identified by [boundId] only). [boundId] blank = the key has not been used yet: the first deviceid that
 * presents it is bound to this entry.
 */
data class DeviceEntry(val id: String, val key: String = "", val boundId: String = "", val revoked: Boolean = false)

/** One device as the owner sees it (persisted by the app). */
data class DeviceRec(
    val id: String,
    val name: String,
    val key: String = "",          // own pairing key, "" = uses the shared key
    val boundId: String = "",      // the phone's deviceid, "" until the first connection
    val revoked: Boolean = false,
    val createdAt: Long = 0,
    val lastSeen: Long = 0,
    val filesIn: Long = 0,
    val bytesIn: Long = 0
)

/** Device list logic with no Android in it: naming, binding, revoke, migration, folder layout, JSON. */
class DeviceBook(val recs: MutableList<DeviceRec> = ArrayList()) {
    private val rnd = SecureRandom()

    fun byId(id: String) = recs.firstOrNull { it.id == id }
    fun byDeviceId(deviceId: String) = recs.firstOrNull { it.boundId == deviceId && deviceId.isNotEmpty() }
    private fun replace(r: DeviceRec) { val i = recs.indexOfFirst { it.id == r.id }; if (i >= 0) recs[i] = r }
    private fun newId() = ByteArray(5).also { rnd.nextBytes(it) }.joinToString("") { "%02x".format(it) }

    fun entries(): List<DeviceEntry> = recs.map { DeviceEntry(it.id, it.key, it.boundId, it.revoked) }

    fun displayName(deviceId: String): String = byDeviceId(deviceId)?.name ?: sharedName(deviceId)

    /** A new device with its own key (shown as a QR). */
    fun add(name: String, now: Long): DeviceRec {
        val r = DeviceRec(newId(), name.trim().ifEmpty { "Device" }, Keys.newKey(), "", false, now)
        recs.add(r); return r
    }

    /** A phone connected with the shared key: make sure it is listed. */
    fun noteShared(deviceId: String, now: Long): DeviceRec {
        byDeviceId(deviceId)?.let { return it }
        val r = DeviceRec(newId(), sharedName(deviceId), "", deviceId, false, now)
        recs.add(r); return r
    }

    /** The first deviceid to present an entry's key is bound to it. Returns false if already bound to another. */
    fun bind(entryId: String, deviceId: String): Boolean {
        val r = byId(entryId) ?: return false
        if (r.boundId.isNotEmpty()) return r.boundId == deviceId
        // a shared-key record of the same phone is merged into this one
        byDeviceId(deviceId)?.takeIf { it.id != r.id && it.key.isEmpty() }?.let { recs.remove(it) }
        replace(r.copy(boundId = deviceId)); return true
    }

    fun rename(id: String, name: String) { byId(id)?.let { replace(it.copy(name = name.trim().ifEmpty { it.name })) } }
    fun revoke(id: String, on: Boolean = true) { byId(id)?.let { replace(it.copy(revoked = on)) } }
    /** Unbind and give a new key: the old key stops working, the device must be paired again. */
    fun resetPairing(id: String) { byId(id)?.let { if (it.key.isNotEmpty()) replace(it.copy(key = Keys.newKey(), boundId = "", revoked = false)) } }
    fun remove(id: String) { recs.removeAll { it.id == id } }

    fun noteSession(deviceId: String, now: Long, files: Long, bytes: Long) {
        val r = byDeviceId(deviceId) ?: return
        replace(r.copy(lastSeen = now, filesIn = r.filesIn + files, bytesIn = r.bytesIn + bytes))
    }

    /**
     * Upgrade from the single shared key: every deviceid seen before (sync history or an existing folder) becomes
     * a shared-key device, so nothing is lost and the old pairing keeps working. Idempotent.
     */
    fun migrate(seen: Map<String, Long>, folderDevices: Collection<String>) {
        for (d in (seen.keys + folderDevices).filter { it.isNotEmpty() }.distinct()) {
            val r = noteShared(d, seen[d] ?: 0)
            if (r.lastSeen == 0L && (seen[d] ?: 0) > 0) replace(r.copy(lastSeen = seen[d]!!))
        }
    }

    fun toJson(): String = Json.write(recs.map {
        mapOf("id" to it.id, "name" to it.name, "key" to it.key, "bound" to it.boundId, "revoked" to it.revoked,
            "created" to it.createdAt, "seen" to it.lastSeen, "files" to it.filesIn, "bytes" to it.bytesIn)
    }).toString()

    companion object {
        fun sharedName(deviceId: String) = "New device ($deviceId)"

        fun fromJson(text: String?): DeviceBook {
            val b = DeviceBook()
            try {
                for (m in Json.parse(text ?: "[]") as List<*>) {
                    m as Map<*, *>
                    b.recs.add(DeviceRec(m["id"] as String, m["name"] as String, m["key"] as? String ?: "", m["bound"] as? String ?: "",
                        m["revoked"] == true, (m["created"] as? Long) ?: 0, (m["seen"] as? Long) ?: 0,
                        (m["files"] as? Long) ?: 0, (m["bytes"] as? Long) ?: 0))
                }
            } catch (_: Exception) {}
            return b
        }

        /** A name that is safe as one directory component. */
        fun sanitizeDir(name: String): String =
            name.replace(Regex("[^A-Za-z0-9._ ()-]"), "_").trim('.', ' ').ifEmpty { "device" }

        /**
         * Directory for a NEW auto-created folder: base/<device name>/<folder>. The result is stored with the folder
         * and never recomputed, so renaming a device moves nothing. [used] = (directory, owner deviceId) of every
         * folder that exists; the result never lies in or equals a directory of another device, and never equals one
         * of this device's folders. A redundant device prefix of the folder name ("N82-Images" for "Nokia N82") is
         * dropped only when that cannot collide.
         */
        fun folderDir(base: File, deviceName: String, deviceId: String, folderName: String, used: List<Pair<String, String>>): File {
            fun norm(p: String) = p.trimEnd('/').lowercase()
            val usedMap = used.map { norm(it.first) to it.second }
            var dev = sanitizeDir(deviceName)
            fun foreign(d: String) = usedMap.any { (p, o) -> o != deviceId && (p == norm(File(base, d).path) || p.startsWith(norm(File(base, d).path) + "/")) }
            if (foreign(dev)) dev = dev + " (" + deviceId.filter { it.isLetterOrDigit() }.takeLast(4).ifEmpty { "2" } + ")"
            val full = sanitizeDir(folderName)
            val words = (deviceName.split(Regex("[^A-Za-z0-9]+")) + listOf(deviceId, deviceId.take(8))).filter { it.length >= 2 }.map { it.lowercase() }
            val fn = folderName.trim()
            val w = words.sortedByDescending { it.length }.firstOrNull { fn.lowercase().startsWith(it) && fn.length > it.length + 1 && fn[it.length] in "-_ " }
            val short = if (w != null) sanitizeDir(fn.substring(w.length + 1).trimStart('-', '_', ' ')) else null
            fun free(leaf: String) = usedMap.none { it.first == norm(File(File(base, dev), leaf).path) }
            val leaf = when {
                short != null && short != "device" && free(short) -> short
                free(full) -> full
                else -> full + " (" + deviceId.filter { it.isLetterOrDigit() }.takeLast(4).ifEmpty { "2" } + ")"
            }
            return File(File(base, dev), leaf)
        }
    }
}
