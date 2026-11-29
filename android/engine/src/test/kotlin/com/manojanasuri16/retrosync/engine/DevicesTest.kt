package com.manojanasuri16.retrosync.engine

import org.junit.After
import org.junit.Assert.*
import org.junit.Test
import java.io.File
import java.net.Socket
import java.nio.file.Files

class DevicesTest {
    private val base = File("/sdcard/Pictures/RetroSync")

    // ---- layout
    @Test fun layoutUnderDeviceNameWithPrefixStripped() {
        assertEquals(File(base, "Nokia N82/Images"), DeviceBook.folderDir(base, "Nokia N82", "phone-aaaa0001", "N82-Images", emptyList()))
        assertEquals(File(base, "Nokia N79/DCIM"), DeviceBook.folderDir(base, "Nokia N79", "phone-1", "DCIM", emptyList()))
        assertEquals(File(base, "Nokia N82/Images"), DeviceBook.folderDir(base, "Nokia N82", "phone-aaaa0001", "phone-aaaa0001-Images", emptyList()))
    }
    @Test fun prefixKeptWhenStrippedWouldCollide() {
        val used = listOf(File(base, "Nokia N82/Images").path to "phone-aaaa0001")
        assertEquals(File(base, "Nokia N82/N82-Images"), DeviceBook.folderDir(base, "Nokia N82", "phone-aaaa0001", "N82-Images", used))
    }
    @Test fun twoDevicesNeverShareADirectory() {
        val used = listOf(File(base, "Nokia").path + "/Images" to "dev-a")
        val d = DeviceBook.folderDir(base, "Nokia", "dev-b1234", "Images", used)
        assertNotEquals(File(base, "Nokia/Images"), d)
        assertFalse(d.path.startsWith(File(base, "Nokia").path + "/"))
        assertEquals("Images", d.name)
    }
    @Test fun nameIsSanitised() {
        assertEquals(File(base, "a_b_c/x_y"), DeviceBook.folderDir(base, "a/b\\c", "d1", "x:y", emptyList()))
        assertEquals("device", DeviceBook.sanitizeDir(".."))
    }

    // ---- book
    @Test fun addBindRevokeReset() {
        val b = DeviceBook(); val r = b.add("Nokia N79", 1)
        assertEquals(32, r.key.length); assertEquals("", r.boundId)
        assertTrue(b.bind(r.id, "n79-1")); assertTrue(b.bind(r.id, "n79-1")); assertFalse(b.bind(r.id, "other"))
        b.revoke(r.id); assertTrue(b.byId(r.id)!!.revoked)
        val old = b.byId(r.id)!!.key
        b.resetPairing(r.id)
        assertNotEquals(old, b.byId(r.id)!!.key); assertEquals("", b.byId(r.id)!!.boundId); assertFalse(b.byId(r.id)!!.revoked)
        assertTrue(b.bind(r.id, "other"))
    }
    @Test fun sharedDeviceNamedAndRenamedAndMerged() {
        val b = DeviceBook(); val s = b.noteShared("phone-1", 5)
        assertEquals("New device (phone-1)", s.name); assertSame(s, b.noteShared("phone-1", 6))
        b.rename(s.id, "Nokia N82"); assertEquals("Nokia N82", b.displayName("phone-1"))
        val own = b.add("N82 own", 1); b.bind(own.id, "phone-1")
        assertEquals(1, b.recs.size)     // shared record merged into the keyed one
    }
    @Test fun jsonRoundTripAndSessionAccounting() {
        val b = DeviceBook(); val r = b.add("A", 7); b.bind(r.id, "d"); b.noteSession("d", 99, 3, 1000)
        val c = DeviceBook.fromJson(b.toJson()).byId(r.id)!!
        assertEquals(listOf(99L, 3L, 1000L), listOf(c.lastSeen, c.filesIn, c.bytesIn)); assertEquals("d", c.boundId)
        assertTrue(DeviceBook.fromJson("garbage").recs.isEmpty())
    }
    @Test fun migrationKeepsExistingDevicesAndIsIdempotent() {
        val b = DeviceBook()
        b.migrate(mapOf("phone-aaaa0001" to 1700000000L), listOf("phone-aaaa0001", "", "n79-x"))
        assertEquals(2, b.recs.size)
        val n82 = b.byDeviceId("phone-aaaa0001")!!
        assertEquals("", n82.key); assertEquals(1700000000L, n82.lastSeen); assertFalse(n82.revoked)
        b.migrate(mapOf("phone-aaaa0001" to 1700000000L), listOf("phone-aaaa0001"))
        assertEquals(2, b.recs.size)
        // entries from the migrated book: shared-key devices have no key, so the shared key still works for them
        assertTrue(b.entries().all { it.key.isEmpty() })
    }

    // ---- server
    private val tmp = Files.createTempDirectory("rs-dev").toFile()
    private var srv: RsServer? = null
    private var cfg = ServerConfig()
    private val binds = ArrayList<Pair<String, String>>(); private val shared = ArrayList<String>()
    private val sessions = ArrayList<String>()

    @After fun done() { srv?.stop(); tmp.deleteRecursively() }

    private fun start(c: ServerConfig): Int {
        cfg = c
        val s = RsServer(object : Host {
            override fun config() = cfg
            override fun log(msg: String) {}
            override fun onBind(entryId: String, deviceId: String) { binds.add(entryId to deviceId); cfg = cfg.copy(entries = cfg.entries.map { if (it.id == entryId) it.copy(boundId = deviceId) else it }) }
            override fun onSharedDevice(deviceId: String) { shared.add(deviceId) }
            override fun onSessionStart(device: String, folder: String) { sessions.add("start $device") }
            override fun onSessionEnd(device: String, folder: String) { sessions.add("end $device") }
            override fun autoCreate(name: String, device: String) = FolderCfg(name, File(tmp, "r/$device/$name"), device, "twoway", emptyList(), File(tmp, "s/$device/$name"))
        })
        s.start("127.0.0.1"); srv = s; return s.port
    }
    private fun hello(port: Int, device: String, key: String): String {
        Socket("127.0.0.1", port).use { s ->
            s.soTimeout = 5000
            s.getOutputStream().write("RETROSYNC/1 photos $device $key\n".toByteArray())
            return s.getInputStream().bufferedReader().readLine() ?: ""
        }
    }
    private val k1 = "a".repeat(32); private val k2 = "b".repeat(32); private val shk = "c".repeat(32)

    @Test fun perDeviceKeyBindsToFirstDeviceThenRefusesOthers() {
        val p = start(ServerConfig("t", 0, -1, 180, emptyMap(), shk, emptyList(), listOf(DeviceEntry("e1", k1))))
        assertTrue(hello(p, "n79-1", k1).startsWith("OK"))
        assertEquals(listOf("e1" to "n79-1"), binds)
        assertTrue(hello(p, "n79-1", k1).startsWith("OK"))
        assertTrue(hello(p, "n82-2", k1).startsWith("ERR denied"))
        assertEquals(1, binds.size)
    }
    @Test fun revokedKeyRefusedAndResetAllowsNewDevice() {
        val p = start(ServerConfig("t", 0, -1, 180, emptyMap(), shk, emptyList(), listOf(DeviceEntry("e1", k1, "n79-1", true))))
        assertTrue(hello(p, "n79-1", k1).startsWith("ERR denied"))
        cfg = cfg.copy(entries = listOf(DeviceEntry("e1", k2)))      // after Reset pairing
        assertTrue(hello(p, "n79-1", k1).startsWith("ERR denied"))
        assertTrue(hello(p, "other", k2).startsWith("OK"))
    }
    @Test fun sharedKeyToggleAndNewDeviceAndMigratedKeepWorking() {
        val p = start(ServerConfig("t", 0, -1, 180, emptyMap(), shk, emptyList(), emptyList(), true))
        assertTrue(hello(p, "phone-aaaa0001", shk).startsWith("OK"))
        assertEquals(listOf("phone-aaaa0001"), shared)
        cfg = cfg.copy(allowShared = false)
        assertTrue(hello(p, "phone-aaaa0001", shk).startsWith("ERR denied"))
        assertTrue(hello(p, "x", "z".repeat(32)).startsWith("ERR denied"))
    }
    @Test fun sharedKeyRefusedForRevokedSharedDeviceAndForDeviceWithOwnKey() {
        val p = start(ServerConfig("t", 0, -1, 180, emptyMap(), shk, emptyList(),
            listOf(DeviceEntry("s1", "", "bad", true), DeviceEntry("e1", k1, "n79"))))
        assertTrue(hello(p, "bad", shk).startsWith("ERR denied"))
        assertTrue(hello(p, "n79", shk).startsWith("ERR denied"))
        assertTrue(hello(p, "fresh", shk).startsWith("OK"))
    }
    @Test fun sessionHooksFire() {
        val p = start(ServerConfig("t", 0, -1, 180, emptyMap(), shk))
        hello(p, "d9", shk); Thread.sleep(300)
        assertEquals(listOf("start d9", "end d9"), sessions)
    }
}
