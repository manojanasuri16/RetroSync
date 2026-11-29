package com.manojanasuri16.retrosync.engine

import org.junit.Assert.*
import org.junit.Test

class QrLayoutTest {
    @Test fun moduleIsWholePixelsAndFits() {
        for (m in listOf(21, 29, 37, 45)) for (w in listOf(100, 320, 1080, 1440)) {
            val c = QrLayout.moduleSize(w, m)
            assertTrue(c >= 1)
            if (w >= (m + 8)) assertTrue(QrLayout.side(m, c) <= w)
        }
    }
    @Test fun exactValues() {
        assertEquals(24, QrLayout.moduleSize(1080, 37))   // 45 modules incl. quiet zone
        assertEquals(1, QrLayout.moduleSize(10, 37))
        assertEquals(1080, QrLayout.side(37, 24))
        assertEquals(20, QrLayout.offset(1120, 1080))
        assertEquals(0, QrLayout.offset(10, 20))
    }
    @Test fun stepsGrow() {
        val w = (0 until 4).map { QrLayout.widthForStep(1000, it, false) }
        assertEquals(w.sorted(), w)
        assertEquals(1000, QrLayout.widthForStep(1000, 0, true))
    }
    @Test fun shortNameKeepsPayloadValid() {
        val n = QrLayout.shortName(PairingCodec.sanitizeName("Galaxy S24 Ultra Long"))
        assertTrue(n.length <= 12)
        val p = PairingCodec.encode("192.168.1.5", 8388, "a".repeat(32), n)!!
        assertEquals(n, PairingCodec.decode(p)!!.name)
        assertEquals("Android", QrLayout.shortName(""))
    }
}
