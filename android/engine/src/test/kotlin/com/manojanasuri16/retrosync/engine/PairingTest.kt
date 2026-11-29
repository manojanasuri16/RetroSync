package com.manojanasuri16.retrosync.engine

import org.junit.Assert.*
import org.junit.Test

class PairingTest {
    private val key = "0123456789abcdef0123456789abcdef"

    @Test fun encodesExample() {
        assertEquals("RETROSYNC1;h=192.168.1.23;p=8388;k=$key;n=Pixel", PairingCodec.encode("192.168.1.23", 8388, key, "Pixel"))
    }
    @Test fun roundTrip() {
        val p = PairingCodec.decode(PairingCodec.encode("10.0.0.5", 1, key.uppercase(), "My Phone_2.0-x")!!)!!
        assertEquals(Pairing("10.0.0.5", 1, key, "My Phone_2.0-x"), p)
    }
    @Test fun sanitisesName() {
        assertEquals("Pixel 8", PairingCodec.sanitizeName("Pixel; 8\n"))
        assertEquals("a".repeat(24), PairingCodec.sanitizeName("a".repeat(40)))
        assertEquals("Android", PairingCodec.sanitizeName("éè;=;"))
        assertFalse(PairingCodec.encode("1.2.3.4", 80, key, "a;h=9.9.9.9")!!.contains(";h=9"))
    }
    @Test fun rejectsBadEncodeInput() {
        assertNull(PairingCodec.encode("", 8388, key, "x"))
        assertNull(PairingCodec.encode("300.1.1.1", 8388, key, "x"))
        assertNull(PairingCodec.encode("1.2.3.4", 0, key, "x"))
        assertNull(PairingCodec.encode("1.2.3.4", 70000, key, "x"))
        assertNull(PairingCodec.encode("1.2.3.4", 80, "abc", "x"))
        assertNull(PairingCodec.encode("1.2.3.4", 80, "z".repeat(32), "x"))
    }
    @Test fun rejectsBadDecodeInput() {
        val ok = "RETROSYNC1;h=192.168.1.23;p=8388;k=$key;n=Pixel"
        assertNotNull(PairingCodec.decode(ok))
        assertNull(PairingCodec.decode(""))
        assertNull(PairingCodec.decode("RETROSYNC2;h=192.168.1.23;p=8388;k=$key;n=Pixel"))
        assertNull(PairingCodec.decode(ok + "\n"))
        assertNull(PairingCodec.decode(ok + ";x=1"))
        assertNull(PairingCodec.decode(ok.replace("p=8388", "p=99999")))
        assertNull(PairingCodec.decode(ok.replace("h=192.168.1.23", "h=example.com")))
        assertNull(PairingCodec.decode(ok.replace(key, key.take(31))))
        assertNull(PairingCodec.decode(ok.replace("n=Pixel", "n=Pié")))
        assertNull(PairingCodec.decode(ok.replace("n=Pixel", "n=" + "a".repeat(25))))
        assertNull(PairingCodec.decode("RETROSYNC1;p=8388;h=1.2.3.4;k=$key"))
    }
}
