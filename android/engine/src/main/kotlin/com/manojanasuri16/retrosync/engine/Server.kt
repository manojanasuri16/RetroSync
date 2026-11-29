package com.manojanasuri16.retrosync.engine

import java.io.BufferedOutputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.io.RandomAccessFile
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketException
import java.net.SocketTimeoutException
import java.security.MessageDigest
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors

/** Buffered line + exact-byte I/O on a socket (same shape as Line in retrosyncd.py). */
class Line(private val ins: InputStream, outs: OutputStream) {
    private val out = BufferedOutputStream(outs, 65536)
    private var buf = ByteArray(65536)
    private var pos = 0
    private var lim = 0

    private fun fill(): Boolean {
        val n = ins.read(buf, 0, buf.size)
        if (n < 0) return false
        pos = 0; lim = n
        return true
    }

    fun readline(limit: Int = 65536): String? {
        val acc = ByteArrayOutputStream()
        while (true) {
            if (pos >= lim && !fill()) {
                if (acc.size() == 0) return null
                throw IOException("connection closed mid-line")
            }
            var i = pos
            while (i < lim && buf[i] != '\n'.code.toByte()) i++
            acc.write(buf, pos, i - pos)
            if (acc.size() > limit) throw IllegalArgumentException("line too long")
            if (i < lim) {
                pos = i + 1
                return String(acc.toByteArray(), Charsets.UTF_8).trimEnd('\r')
            }
            pos = lim
        }
    }

    fun readExact(n: Int): ByteArray {
        val res = ByteArray(n)
        var got = 0
        while (got < n) {
            if (pos >= lim && !fill()) throw IOException("connection closed mid-file")
            val k = minOf(n - got, lim - pos)
            System.arraycopy(buf, pos, res, got, k)
            pos += k; got += k
        }
        return res
    }

    fun send(data: ByteArray) { out.write(data); out.flush() }
    fun line(text: String) = send((text + "\n").toByteArray(Charsets.UTF_8))
}

private class Session(val f: Folder, val c: Line, val host: Host, val device: String) {
    var filesIn = 0; var filesOut = 0; var deleted = 0
    var bytesIn = 0L; var bytesOut = 0L
    var changed = false
    var bye = false

    fun err(code: String, msg: String) = c.line("ERR $code ${msg.replace("\n", " ")}")

    fun run() {
        while (true) {
            val line = c.readline() ?: break
            if (line.isEmpty()) continue
            when (line.substringBefore(' ')) {
                "INDEX" -> opIndex()
                "GET" -> opGet(line)
                "PUT" -> opPut(line)
                "DEL" -> opDel(line)
                "COMMIT" -> opCommit()
                "PING" -> c.line("PONG")
                "BYE" -> { bye = true; return }
                else -> { err("proto", "unknown command"); return }
            }
        }
    }

    fun opIndex() {
        val entries = try { f.index(f.scan()) } catch (e: IOException) {
            host.log("  INDEX refused: ${e.message}")
            return err("io", e.message ?: "cannot read folder")
        }
        val sb = StringBuilder()
        for (e in entries) sb.append("${e.kind} ${Wire.enc(e.rel)} ${e.size} ${e.mtime}\n")
        sb.append("END ${entries.size}\n")
        c.send(sb.toString().toByteArray(Charsets.UTF_8))
        f.noteIndexed(device)
    }

    fun opGet(line: String) {
        val bits = line.split(" ")
        if (bits.size != 4) return err("proto", "GET needs path offset length")
        val rel: String
        val offset: Long; val length: Long
        try {
            rel = Wire.dec(bits[1])
            offset = bits[2].toLong(); length = bits[3].toLong()
        } catch (e: NumberFormatException) { return err("proto", "bad numbers")
        } catch (e: IllegalArgumentException) { return err("proto", "bad path") }
        if (offset < 0 || length <= 0) return err("proto", "bad numbers")
        if (f.mode == "sendonly") return err("denied", "folder is send-only")
        val path: File; val size: Long
        try {
            path = Wire.safeJoin(f.root, rel)
            if (!path.isFile) return err("notfound", "no such file")
            size = path.length()
        } catch (e: IllegalArgumentException) { return err("notfound", "no such file")
        } catch (e: IOException) { return err("notfound", "no such file") }
        if (offset >= size) return err("notfound", "offset past end")
        val n = minOf(length, size - offset, Wire.MAX_GET.toLong()).toInt()
        val data = ByteArray(n)
        RandomAccessFile(path, "r").use { it.seek(offset); it.readFully(data) }
        c.line("DATA $n")
        c.send(data)
        bytesOut += n; filesOut++
    }

    fun opPut(line: String) {
        val bits = line.split(" ")
        if (bits.size != 4) return err("proto", "PUT needs path size mtime")
        val rel: String; val size: Long; val mtime: Long
        try {
            rel = Wire.dec(bits[1]); size = bits[2].toLong(); mtime = bits[3].toLong()
        } catch (e: NumberFormatException) { return err("proto", "bad numbers")
        } catch (e: IllegalArgumentException) { return err("proto", "bad path") }
        if (f.mode == "receiveonly") return err("denied", "folder is receive-only")
        try { Wire.safeJoin(f.root, rel) } catch (e: IllegalArgumentException) { return err("badpath", e.message ?: "bad path") }
        if (Wire.isIgnored(rel, f.ignores)) return err("denied", "ignored path")
        val part = f.partPath(rel)
        val meta = File(part.path + ".meta")
        var offset = 0L
        try {
            if (part.length() > 0) {
                val want = meta.readText().split(" ")
                if (want[0].toLong() == size && want[1].toLong() == mtime) offset = part.length()
            }
        } catch (e: Exception) { offset = 0 }
        if (offset == 0L) {
            part.writeBytes(ByteArray(0))
            meta.writeText("$size $mtime")
        }
        c.line("GO ${Wire.CHUNK} $offset")
        var got = offset
        java.io.FileOutputStream(part, true).use { fh ->
            while (true) {
                val head = c.readline() ?: throw IOException("phone went away")
                if (!head.startsWith("CHUNK")) throw IllegalArgumentException("expected CHUNK")
                val n = head.split(" ")[1].toInt()
                if (n == 0) break
                if (n < 0 || n > Wire.CHUNK) throw IllegalArgumentException("chunk too big")
                if (got + n > size) throw IllegalArgumentException("more data than announced")
                fh.write(c.readExact(n))
                got += n
            }
        }
        if (got != size) return err("short", "got $got of $size bytes")
        val final: File
        try {
            f.finishPut(rel, size, mtime, part)
            meta.delete()
            final = Wire.safeJoin(f.root, rel)
        } catch (e: IOException) { return err("io", e.message ?: "io error") }
        filesIn++; bytesIn += size; changed = true
        host.log("  put $rel ${Wire.humanSize(size)}")
        host.onStored(final)
        c.line("STORED $size")
    }

    fun opDel(line: String) {
        val bits = line.split(" ")
        if (bits.size != 2) return err("proto", "DEL needs path")
        val rel = try { Wire.dec(bits[1]) } catch (e: IllegalArgumentException) { return err("proto", "bad path") }
        if (f.mode == "receiveonly") return err("denied", "folder is receive-only")
        val path = try { Wire.safeJoin(f.root, rel) } catch (e: IllegalArgumentException) {
            return err("badpath", e.message ?: "bad path") }
        if (path.exists()) {
            try { f.trash(rel, path) } catch (e: IOException) { return err("io", e.message ?: "io error") }
            val realRoot = f.root.canonicalFile
            var d = path.parentFile
            while (d != null && d.canonicalFile != realRoot) {
                if (!d.delete()) break
                d = d.parentFile
            }
        }
        f.markDeleted(rel)
        try { f.save() } catch (e: IOException) { return err("io", e.message ?: "io error") }
        deleted++; changed = true
        host.log("  del $rel (kept in trash)")
        c.line("DELETED")
    }

    fun opCommit() {
        val pruned = try { f.commit().second } catch (e: IOException) {
            host.log("  COMMIT refused: ${e.message}")
            return err("io", e.message ?: "cannot read folder")
        }
        c.line("OK $filesIn $filesOut $deleted $bytesIn $bytesOut")
        if (pruned > 0) host.log("  forgot $pruned old deletions")
    }
}

/** TCP server (8388) plus UDP discovery (8389). Start/stop at will. */
class RsServer(private val host: Host) {
    private var tcp: ServerSocket? = null
    private var udp: DatagramSocket? = null
    private val pool = Executors.newCachedThreadPool { r -> Thread(r, "rs-session").also { it.isDaemon = true } }
    private val folders = ConcurrentHashMap<String, Folder>()
    @Volatile private var running = false

    val port: Int get() = tcp?.localPort ?: 0

    fun start(bind: String = "0.0.0.0") {
        val cfg = host.config()
        val ss = ServerSocket()
        ss.reuseAddress = true
        ss.bind(InetSocketAddress(bind, cfg.port))
        tcp = ss
        running = true
        host.log("listening on $bind:${ss.localPort}")
        Thread({ acceptLoop(ss) }, "rs-accept").also { it.isDaemon = true }.start()
        if (cfg.discoveryPort >= 0) startDiscovery(if (bind == "0.0.0.0") null else bind, cfg.discoveryPort, ss.localPort)
    }

    fun stop() {
        running = false
        try { tcp?.close() } catch (_: IOException) {}
        try { udp?.close() } catch (_: Exception) {}
        pool.shutdownNow()
    }

    private fun acceptLoop(ss: ServerSocket) {
        while (running) {
            val s = try { ss.accept() } catch (e: IOException) { break }
            try { pool.execute { handle(s) } } catch (e: Exception) { s.close() }
        }
    }

    private fun startDiscovery(bind: String?, dport: Int, tport: Int) {
        val sock = try {
            DatagramSocket(null).also {
                it.reuseAddress = true
                it.bind(if (bind == null) InetSocketAddress(dport) else InetSocketAddress(bind, dport))
            }
        } catch (e: Exception) { host.log("discovery disabled: ${e.message}"); return }
        udp = sock
        host.log("discovery on udp/${sock.localPort}")
        Thread({
            val buf = ByteArray(512)
            while (running) {
                try {
                    val p = DatagramPacket(buf, buf.size)
                    sock.receive(p)
                    val msg = String(p.data, 0, p.length, Charsets.UTF_8).trim()
                    if (msg.startsWith(Wire.PROTO + " DISCOVER")) {
                        val reply = "${Wire.PROTO} ${Wire.enc(host.config().name)} $tport".toByteArray()
                        sock.send(DatagramPacket(reply, reply.size, p.socketAddress))
                        host.log("discovery: answered ${p.address.hostAddress}")
                    }
                } catch (e: SocketException) { break } catch (e: IOException) { }
            }
        }, "rs-discovery").also { it.isDaemon = true }.start()
    }

    private fun folderFor(cfg: FolderCfg): Folder {
        val key = cfg.name + "\u0000" + cfg.device
        val f = folders.getOrPut(key) { Folder(cfg.name, cfg.root, cfg.device, cfg.mode, cfg.ignores, cfg.stateDir, host.config().retainDays) }
        f.root = cfg.root; f.mode = cfg.mode; f.ignores = Wire.DEFAULT_IGNORES + cfg.ignores
        return f
    }

    private fun keyOk(given: String, want: String?): Boolean =
        want != null && want.isNotEmpty() &&
            MessageDigest.isEqual(given.toByteArray(), want.toByteArray())

    private fun handle(sock: Socket) {
        val peer = sock.inetAddress?.hostAddress ?: "?"
        try {
            sock.soTimeout = 60000
            sock.tcpNoDelay = true
            val c = Line(sock.getInputStream(), sock.getOutputStream())
            val line = c.readline() ?: return
            val bits = line.split(" ")
            if (bits.size != 4 || bits[0] != Wire.PROTO) { c.line("ERR proto bad greeting"); return }
            val folderName = try { Wire.dec(bits[1]) } catch (e: IllegalArgumentException) {
                c.line("ERR proto bad folder name"); return }
            val device = bits[2]; val key = bits[3]
            host.blocker()?.let { c.line("ERR nofolder ${it.replace("\n", " ")}"); host.log("REFUSED $peer: $it"); return }
            val cfg = host.config()
            // 1. who is this? an entry with its own key, a per-device key from the config, or the shared key
            val entry = cfg.entries.firstOrNull { it.key.isNotEmpty() && keyOk(key, it.key) }
            if (entry != null) {
                if (entry.revoked) { c.line("ERR denied access revoked"); host.log("REFUSED $peer from $device: revoked"); return }
                if (entry.boundId.isNotEmpty() && entry.boundId != device) {
                    c.line("ERR denied wrong device"); host.log("REFUSED $peer: key of ${entry.id} used by $device"); return
                }
                if (entry.boundId.isEmpty()) host.onBind(entry.id, device)
            } else if (keyOk(key, cfg.devices[device])) {
                // per-device key from the config file
            } else if (keyOk(key, cfg.pairingKey)) {
                if (!cfg.allowShared) { c.line("ERR denied shared key not allowed"); host.log("REFUSED $peer from $device: shared key off"); return }
                if (cfg.entries.any { it.boundId == device && it.revoked }) { c.line("ERR denied access revoked"); host.log("REFUSED $peer from $device: revoked"); return }
                if (cfg.entries.any { it.boundId == device && it.key.isNotEmpty() }) {
                    c.line("ERR denied wrong key"); host.log("REFUSED $peer from $device: has its own key"); return
                }
                host.onSharedDevice(device)
            } else {
                c.line("ERR denied wrong key"); host.log("REFUSED $peer for $folderName from $device: wrong key"); return
            }
            // 2. which folder?
            var fc = cfg.folders.firstOrNull { it.name == folderName && it.device == device }
                ?: cfg.folders.firstOrNull { it.name == folderName && it.device.isEmpty() }
            if (fc == null) {
                fc = host.autoCreate(folderName, device)
                if (fc == null) {
                    c.line("ERR nofolder no such folder")
                    host.log("REFUSED $peer: no folder '$folderName'"); return
                }
                host.log("new folder '$folderName' for $device -> ${fc.root}")
            } else if (fc.device.isNotEmpty() && device != fc.device) {
                c.line("ERR denied wrong device"); host.log("REFUSED $peer for $folderName: wrong device"); return
            }
            val folder = folderFor(fc)
            if (!folder.lock.tryLock(3, java.util.concurrent.TimeUnit.SECONDS)) { c.line("ERR busy already syncing"); host.log("BUSY $peer for $folderName"); return }
            var s: Session? = null
            var started = false
            try {
                if (!fc.root.isDirectory) {
                    if (folder.hasHistory()) {
                        c.line("ERR nofolder folder missing on Android")
                        host.log("REFUSED $peer: folder '${folder.name}' root ${fc.root} is missing but has history")
                        return
                    }
                    if (!fc.root.mkdirs() && !fc.root.isDirectory) {
                        c.line("ERR io cannot create folder")
                        host.log("REFUSED $peer: cannot create ${fc.root}"); return
                    }
                }
                c.line("OK ${Wire.enc(folder.name)} ${folder.mode} ${cfg.name}")
                host.log("session $peer device=$device folder=${folder.name} mode=${folder.mode}")
                host.onSessionStart(device, folder.name)
                started = true
                val sess = Session(folder, c, host, device)
                s = sess
                sess.run()
                host.log("session $peer folder=${folder.name} done: ${sess.filesIn} in, ${sess.filesOut} out, ${sess.deleted} deleted")
                host.onSession(device, folder.name, sess.filesIn, sess.filesOut, sess.deleted, sess.bytesIn, sess.bytesOut)
            } finally { if (started) host.onSessionEnd(device, folder.name); folder.lock.unlock() }
            // reply BYE only after the folder is free, so an immediate next session is not 'busy'
            if (s?.bye == true) c.line("BYE")
        } catch (e: SocketTimeoutException) { host.log("session $peer error: timeout")
        } catch (e: IOException) { host.log("session $peer error: ${e.message}")
        } catch (e: IllegalArgumentException) { host.log("session $peer error: ${e.message}")
        } catch (e: Exception) { host.log("session $peer crashed: $e")
        } finally { try { sock.close() } catch (_: Exception) {} }
    }
}
