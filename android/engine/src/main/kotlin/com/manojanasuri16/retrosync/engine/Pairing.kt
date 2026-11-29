package com.manojanasuri16.retrosync.engine

/** QR pairing payload: RETROSYNC1;h=<ipv4>;p=<port>;k=<32 hex>;n=<name>  (plain ASCII, no newline). */
data class Pairing(val host: String, val port: Int, val key: String, val name: String)

object PairingCodec {
    const val PREFIX = "RETROSYNC1"
    const val MAX_NAME = 24

    /** Keep only [A-Za-z0-9 ._-], trim, max 24 chars; never empty. */
    fun sanitizeName(raw: String): String {
        val s = raw.filter { it in 'A'..'Z' || it in 'a'..'z' || it in '0'..'9' || it == ' ' || it == '.' || it == '_' || it == '-' }
            .trim().take(MAX_NAME).trim()
        return s.ifEmpty { "Android" }
    }

    fun isIpv4(s: String): Boolean {
        val p = s.split('.')
        return p.size == 4 && p.all { it.length in 1..3 && it.all { c -> c in '0'..'9' } && it.toInt() in 0..255 && (it.length == 1 || it[0] != '0') }
    }

    fun isKey(s: String) = s.length == 32 && s.all { it in '0'..'9' || it in 'a'..'f' }

    /** Returns null if host/port/key are invalid. */
    fun encode(host: String, port: Int, key: String, name: String): String? {
        val k = key.lowercase()
        if (!isIpv4(host) || port !in 1..65535 || !isKey(k)) return null
        return "$PREFIX;h=$host;p=$port;k=$k;n=${sanitizeName(name)}"
    }

    /** Returns null for anything not exactly a valid payload. */
    fun decode(text: String): Pairing? {
        if (text.any { it.code !in 32..126 }) return null
        val parts = text.split(';')
        if (parts.size != 5 || parts[0] != PREFIX) return null
        val f = HashMap<String, String>()
        for (i in 1..4) {
            val kv = parts[i]
            if (kv.length < 2 || kv[1] != '=') return null
            if (f.put(kv.substring(0, 1), kv.substring(2)) != null) return null
        }
        val h = f["h"] ?: return null
        val p = f["p"]?.takeIf { it.isNotEmpty() && it.length <= 5 && it.all { c -> c in '0'..'9' } }?.toInt() ?: return null
        val k = f["k"] ?: return null
        val n = f["n"] ?: return null
        if (!isIpv4(h) || p !in 1..65535 || !isKey(k)) return null
        if (n.length > MAX_NAME || n != sanitizeName(n) || n.isEmpty()) return null
        return Pairing(h, p, k, n)
    }
}
