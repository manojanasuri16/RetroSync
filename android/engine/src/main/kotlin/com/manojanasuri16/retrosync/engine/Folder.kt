package com.manojanasuri16.retrosync.engine

import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.MessageDigest
import java.text.SimpleDateFormat
import java.util.Date
import java.util.concurrent.locks.ReentrantLock

/** A directory could not be listed (I/O error, permission revoked, storage gone). Never treat its files as deleted. */
class UnreadableDirException(val dir: String) : IOException("cannot read $dir")

class FileState(val size: Long, val mtime: Long, val deleted: Boolean = false, val deletedAt: Long = 0)

data class Entry(val kind: String, val rel: String, val size: Long, val mtime: Long)

/** One synced folder plus its state (tombstones), trash, versions and part files. Port of retrosyncd.Folder. */
class Folder(
    val name: String,
    @Volatile var root: File,
    val device: String,
    @Volatile var mode: String,
    ignoresIn: List<String>,
    val stateDir: File,
    retainDays: Int = DEFAULT_RETAIN_DAYS
) {
    /** Tombstones are kept at least this long (never below [MIN_RETAIN_DAYS]). */
    val retainDays: Int = maxOf(retainDays, MIN_RETAIN_DAYS)
    /** deviceid -> epoch seconds of the last INDEX served to it; a tombstone is only pruned once all of them saw it. */
    val seenBy = LinkedHashMap<String, Long>()

    @Volatile var ignores: List<String> = Wire.DEFAULT_IGNORES + ignoresIn
    val lock = ReentrantLock()
    private val statePath = File(stateDir, "state.json")
    val files = LinkedHashMap<String, FileState>()

    init { load() }

    fun load() {
        files.clear(); seenBy.clear()
        try {
            val data = Json.parse(statePath.readText(Charsets.UTF_8)) as? Map<*, *> ?: return
            (data["seen"] as? Map<*, *>)?.forEach { (k, v) -> if (k is String && v is Long) seenBy[k] = v }
            val f = data["files"] as? Map<*, *> ?: return
            for ((k, v) in f) {
                val m = v as? Map<*, *> ?: continue
                files[k as String] = FileState(
                    (m["size"] as? Long) ?: 0, (m["mtime"] as? Long) ?: 0,
                    m["deleted"] == true, (m["deleted_at"] as? Long) ?: 0
                )
            }
        } catch (e: Exception) {
            files.clear()
        }
    }

    fun save() {
        stateDir.mkdirs()
        val m = java.util.TreeMap<String, Any?>()
        for ((k, st) in files) {
            val e = java.util.TreeMap<String, Any?>()
            e["size"] = st.size; e["mtime"] = st.mtime
            if (st.deleted) { e["deleted"] = true; e["deleted_at"] = st.deletedAt }
            m[k] = e
        }
        val body = LinkedHashMap<String, Any?>()
        body["version"] = 1; body["files"] = m
        if (seenBy.isNotEmpty()) body["seen"] = java.util.TreeMap<String, Any?>(seenBy)
        // atomic: write + fsync a temp file, then rename over state.json
        val tmp = File(stateDir, "state.json.tmp")
        java.io.FileOutputStream(tmp).use { o ->
            o.write(Json.write(body).toString().toByteArray(Charsets.UTF_8))
            o.flush(); o.fd.sync()
        }
        try {
            Files.move(tmp.toPath(), statePath.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
        } catch (e: IOException) { moveFile(tmp, statePath) }
    }

    fun setState(rel: String, size: Long, mtime: Long) { files[rel] = FileState(size, mtime) }
    fun markDeleted(rel: String) { files[rel] = FileState(0, 0, true, System.currentTimeMillis() / 1000) }

    /** True when this folder has a recorded history, so a missing root is a problem and not a new folder. */
    fun hasHistory(): Boolean = files.isNotEmpty()

    fun noteIndexed(device: String) { if (device.isNotEmpty()) seenBy[device] = System.currentTimeMillis() / 1000 }

    private fun seenByAll(deletedAt: Long): Boolean {
        val need = if (device.isNotEmpty()) listOf(device) else seenBy.keys.toList()
        if (need.isEmpty()) return false
        return need.all { (seenBy[it] ?: -1L) > deletedAt }
    }

    /**
     * Forget tombstones older than [retainDays] (180 by default) that every known device has been told about.
     * A tombstone a device has not seen yet is kept, up to [MAX_RETAIN_DAYS] (2 years) so that state cannot grow forever.
     */
    fun prune(): Int {
        val now = System.currentTimeMillis() / 1000
        val cutoff = now - retainDays * 86400L
        val hard = now - MAX_RETAIN_DAYS * 86400L
        val gone = files.filter { it.value.deleted && it.value.deletedAt < cutoff &&
            (it.value.deletedAt < hard || seenByAll(it.value.deletedAt)) }.keys.toList()
        gone.forEach { files.remove(it) }
        return gone.size
    }

    fun relOf(f: File): String = f.relativeTo(root).path.replace(File.separatorChar, '/')

    /** {relpath: (size, mtime)} for every file in the folder. Throws [UnreadableDirException] if any directory cannot be listed. */
    fun scan(): Map<String, Pair<Long, Long>> {
        val out = LinkedHashMap<String, Pair<Long, Long>>()
        walk(root, out)
        return out
    }

    private fun walk(dir: File, out: MutableMap<String, Pair<Long, Long>>) {
        val kids = dir.listFiles() ?: throw UnreadableDirException(if (dir == root) "." else relOf(dir))
        for (k in kids) {
            val rel = relOf(k)
            if (Files.isSymbolicLink(k.toPath()) && k.isDirectory) continue
            if (k.isDirectory) {
                if (k.name == ".retrosync" || k.name == ".stfolder" || k.name == ".stversions" ||
                    Wire.isIgnored(rel, ignores)) continue
                walk(k, out)
            } else if (k.isFile) {
                if (Wire.isIgnored(rel, ignores)) continue
                out[rel] = Pair(k.length(), k.lastModified() / 1000)
            }
        }
    }

    /** The list for the phone: files, plus deletions since last sync (only for paths we knew). */
    fun index(scanned: Map<String, Pair<Long, Long>>): List<Entry> {
        val entries = ArrayList<Entry>()
        for ((rel, sm) in scanned) entries.add(Entry("F", rel, sm.first, sm.second))
        for ((rel, st) in files) {
            if (!scanned.containsKey(rel)) entries.add(Entry("X", rel, 0, 0))
        }
        entries.sortBy { it.rel }
        return entries
    }

    private fun stamp() = SimpleDateFormat("yyyyMMdd-HHmmss").format(Date())

    fun backup(rel: String, path: File) {
        if (!path.isFile) return
        val dest = File(File(File(stateDir, "versions"), stamp()), Wire.normRel(rel).joinToString(File.separator))
        try {
            dest.parentFile.mkdirs()
            Files.copy(path.toPath(), dest.toPath(), StandardCopyOption.COPY_ATTRIBUTES, StandardCopyOption.REPLACE_EXISTING)
        } catch (e: IOException) { throw IOException("versioning $rel: ${e.message}") }
    }

    fun trash(rel: String, path: File) {
        val dest = File(File(File(stateDir, "trash"), stamp()), Wire.normRel(rel).joinToString(File.separator))
        try {
            dest.parentFile.mkdirs()
            moveFile(path, dest)
        } catch (e: IOException) { throw IOException("trashing $rel: ${e.message}") }
    }

    fun partPath(rel: String): File {
        var key = Wire.enc(rel).replace("/", "_")
        if (key.length > 180) {
            val h = MessageDigest.getInstance("SHA-1").digest(key.toByteArray()).joinToString("") { "%02x".format(it) }
            key = key.take(100) + "-" + h
        }
        val d = File(stateDir, "parts")
        d.mkdirs()
        return File(d, "$key.part")
    }

    /** Move a completed part file into place, keeping the old version. Returns the final size. */
    fun finishPut(rel: String, size: Long, mtime: Long, part: File): Long {
        val final = Wire.safeJoin(root, rel)
        (final.parentFile ?: root).mkdirs()
        if (final.exists()) {
            if (final.length() != size || final.lastModified() / 1000 != mtime) backup(rel, final)
        }
        moveFile(part, final)
        final.setLastModified(mtime * 1000)
        setState(rel, final.length(), final.lastModified() / 1000)
        save()
        return final.length()
    }

    /** Persist what happened in this session, and notice deletes made on this side. */
    fun commit(): Pair<Int, Int> {
        val now = scan()
        var added = 0
        for (rel in files.keys.toList()) {
            val st = files[rel]!!
            if (st.deleted) {
                val f = now[rel]
                if (f != null) { setState(rel, f.first, f.second); added++ }
                continue
            }
            if (!now.containsKey(rel)) { markDeleted(rel); added++ }
        }
        val pruned = prune()
        save()
        return Pair(added, pruned)
    }

    companion object {
        const val DEFAULT_RETAIN_DAYS = 180
        const val MIN_RETAIN_DAYS = 180
        const val MAX_RETAIN_DAYS = 730

        /** rename, falling back to copy+delete across file systems. */
        fun moveFile(src: File, dst: File) {
            try {
                Files.move(src.toPath(), dst.toPath(), StandardCopyOption.REPLACE_EXISTING)
            } catch (e: IOException) {
                Files.copy(src.toPath(), dst.toPath(), StandardCopyOption.REPLACE_EXISTING)
                if (!src.delete()) throw e
            }
        }
    }
}
