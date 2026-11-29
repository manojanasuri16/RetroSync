package com.manojanasuri16.retrosync.engine

import org.junit.After
import org.junit.Assert.*
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Test
import java.io.File
import java.net.Socket
import java.nio.file.Files

/** Server-side safety: unreadable dirs, missing roots, state persistence, MediaStore trash, tombstone retention. */
class SafetyTest {
    private lateinit var tmp: File
    private lateinit var root: File
    private lateinit var state: File
    private var server: RsServer? = null
    private var blocker: String? = null

    @Before fun setUp() {
        tmp = Files.createTempDirectory("rs-safety").toFile()
        root = File(tmp, "photos").also { it.mkdirs() }
        state = File(tmp, "state")
    }

    @After fun tearDown() {
        server?.stop()
        tmp.walkBottomUp().forEach { it.setReadable(true); it.setExecutable(true); it.setWritable(true) }
        tmp.deleteRecursively()
    }

    private fun folder(retain: Int = 180) = Folder("photos", root, "dev1", "twoway", emptyList(), state, retain)

    private fun startServer(): Int {
        val cfg = ServerConfig("t", 0, -1, 180, mapOf("dev1" to "k".repeat(32)), "", listOf(FolderCfg("photos", root, "dev1", "twoway", emptyList(), state)))
        val s = RsServer(object : Host {
            override fun config() = cfg
            override fun log(msg: String) {}
            override fun blocker() = blocker
        })
        s.start("127.0.0.1"); server = s
        return s.port
    }

    /** Sends the commands, returns all reply lines until the socket closes or BYE. */
    private fun talk(port: Int, vararg cmds: String): List<String> {
        Socket("127.0.0.1", port).use { sock ->
            sock.soTimeout = 5000
            val out = sock.getOutputStream(); val rd = sock.getInputStream().bufferedReader()
            out.write("RETROSYNC/1 photos dev1 ${"k".repeat(32)}\n".toByteArray()); out.flush()
            val lines = ArrayList<String>()
            val first = rd.readLine() ?: return lines
            lines.add(first)
            if (!first.startsWith("OK")) return lines
            for (c in cmds) {
                out.write((c + "\n").toByteArray()); out.flush()
                while (true) {
                    val l = rd.readLine() ?: return lines
                    lines.add(l)
                    if (l.startsWith("END") || l.startsWith("ERR") || l.startsWith("OK") || l == "PONG") break
                }
            }
            return lines
        }
    }

    /** Record what is on disk as known/synced (what uploads do), and persist. */
    private fun seed(f: Folder) { for ((r, sm) in f.scan()) f.setState(r, sm.first, sm.second); f.save() }

    private fun write(rel: String, text: String = "x") { File(root, rel).also { it.parentFile.mkdirs() }.writeText(text) }

    // 1. unreadable directory
    @Test fun unreadableDirFailsScanAndIndex() {
        assumeTrue("running as root: chmod has no effect", System.getProperty("user.name") != "root")
        write("a/one.txt"); write("b/two.txt")
        val f = folder(); seed(f)
        File(root, "a").setReadable(false)
        try {
            f.scan(); fail("scan must throw")
        } catch (e: UnreadableDirException) { assertEquals("a", e.dir) }
        val port = startServer()
        val r = talk(port, "INDEX")
        assertTrue(r.toString(), r.last().startsWith("ERR io"))
        assertFalse(r.any { it.startsWith("X ") || it.startsWith("F ") })
    }

    @Test fun unreadableDirDoesNotCommitDeletions() {
        assumeTrue(System.getProperty("user.name") != "root")
        write("a/one.txt"); write("b/two.txt")
        val f = folder(); seed(f)
        File(root, "a").setReadable(false)
        try { f.commit(); fail() } catch (e: UnreadableDirException) {}
        assertFalse(f.files["a/one.txt"]!!.deleted)
        val port = startServer()
        assertTrue(talk(port, "COMMIT").last().startsWith("ERR io"))
    }

    // 2. missing root
    @Test fun missingRootWithHistoryIsNofolderAndNotRecreated() {
        write("x.txt")
        seed(folder())
        root.deleteRecursively()
        val port = startServer()
        val r = talk(port, "INDEX")
        assertEquals(listOf("ERR nofolder folder missing on Android"), r)
        assertFalse(root.exists())
    }

    @Test fun missingRootWithoutHistoryIsCreated() {
        root.deleteRecursively()
        val port = startServer()
        val r = talk(port, "INDEX")
        assertTrue(r.toString(), r[0].startsWith("OK"))
        assertEquals("END 0", r.last())
        assertTrue(root.isDirectory)
    }

    @Test fun blockerRefusesEverythingWithReason() {
        blocker = "All files access is not granted"
        val port = startServer()
        assertEquals(listOf("ERR nofolder All files access is not granted"), talk(port, "INDEX"))
    }

    // 3. persistence
    @Test fun stateSavedAfterUploadAndDeleteWithoutCommit() {
        val port = startServer()
        val data = "hello"
        Socket("127.0.0.1", port).use { s ->
            val out = s.getOutputStream(); val rd = s.getInputStream().bufferedReader()
            out.write("RETROSYNC/1 photos dev1 ${"k".repeat(32)}\n".toByteArray())
            assertTrue(rd.readLine().startsWith("OK"))
            out.write("PUT up.txt ${data.length} 1700000000\n".toByteArray()); out.flush()
            assertTrue(rd.readLine().startsWith("GO"))
            out.write("CHUNK ${data.length}\n$data".toByteArray())
            out.write("CHUNK 0\n".toByteArray()); out.flush()
            assertTrue(rd.readLine().startsWith("STORED"))
            // no COMMIT: state.json already has it
            assertTrue(File(state, "state.json").readText().contains("up.txt"))
            out.write("DEL up.txt\n".toByteArray()); out.flush()
            assertEquals("DELETED", rd.readLine())
            assertTrue(File(state, "state.json").readText().contains("\"deleted\""))
        }
        assertTrue(Folder("photos", root, "dev1", "twoway", emptyList(), state).files["up.txt"]!!.deleted)
        assertFalse(File(state, "state.json.tmp").exists())
    }

    @Test fun saveIsAtomicNoTempLeft() {
        val f = folder(); f.setState("a", 1, 2); f.save()
        assertTrue(File(state, "state.json").isFile)
        assertFalse(File(state, "state.json.tmp").exists())
    }

    // 4. MediaStore trash / pending
    @Test fun trashedAndPendingNeverListedAndOriginalBecomesOneDeletion() {
        write("IMG_1.jpg"); write("IMG_2.jpg")
        val f = folder(); seed(f)
        File(root, "IMG_1.jpg").renameTo(File(root, ".trashed-1799999999-IMG_1.jpg"))
        write(".pending-1799999999-IMG_3.jpg")
        val idx = f.index(f.scan())
        assertEquals(setOf("F IMG_2.jpg", "X IMG_1.jpg"), idx.map { it.kind + " " + it.rel }.toSet())
        f.commit()
        val at = f.files["IMG_1.jpg"]!!.deletedAt
        assertTrue(f.files["IMG_1.jpg"]!!.deleted)
        f.commit(); f.commit()
        assertEquals(at, f.files["IMG_1.jpg"]!!.deletedAt)
        assertFalse(f.files.keys.any { it.contains(".trashed") || it.contains(".pending") })
    }

    @Test fun trashedFileCannotBeUploaded() {
        val port = startServer()
        Socket("127.0.0.1", port).use { s ->
            val out = s.getOutputStream(); val rd = s.getInputStream().bufferedReader()
            out.write("RETROSYNC/1 photos dev1 ${"k".repeat(32)}\n".toByteArray()); rd.readLine()
            out.write("PUT .trashed-1-a.jpg 1 1\n".toByteArray()); out.flush()
            assertTrue(rd.readLine().startsWith("ERR denied"))
        }
    }

    // retention
    @Test fun retentionAtLeast180Days() {
        assertEquals(180, Folder.DEFAULT_RETAIN_DAYS)
        assertEquals(180, folder(30).retainDays)
        assertEquals(365, folder(365).retainDays)
        assertEquals(180, ServerConfig().retainDays)
    }

    @Test fun tombstonePrunedOnlyAfterAgeAndAfterDeviceSawIt() {
        val f = folder()
        val now = System.currentTimeMillis() / 1000
        fun tomb(rel: String, ageDays: Long) { f.files[rel] = FileState(0, 0, true, now - ageDays * 86400) }
        tomb("young", 100); tomb("old", 200); tomb("ancient", 800)
        // device never synced since: old kept, ancient dropped by the hard cap
        assertEquals(1, f.prune())
        assertTrue(f.files.containsKey("old")); assertFalse(f.files.containsKey("ancient"))
        f.noteIndexed("dev1")                    // device saw an index after the deletion
        assertEquals(1, f.prune())
        assertFalse(f.files.containsKey("old")); assertTrue(f.files.containsKey("young"))
    }

    @Test fun seenByIsPersisted() {
        val f = folder(); f.noteIndexed("dev1"); f.save()
        assertTrue(folder().seenBy.containsKey("dev1"))
    }
}
