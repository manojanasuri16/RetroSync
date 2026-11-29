package com.manojanasuri16.retrosync.engine

import java.io.ByteArrayOutputStream
import java.io.File
import java.util.Locale

/** Protocol constants and path helpers: a port of the helpers in pc/retrosyncd.py. No Android imports. */
object Wire {
    const val PROTO = "RETROSYNC/1"
    const val DEFAULT_PORT = 8388
    const val DEFAULT_DISCOVERY_PORT = 8389
    const val CHUNK = 32768
    const val NAME_MAX = 250
    const val MAX_GET = 1 shl 20

    val DEFAULT_IGNORES = listOf(
        ".retrosync", ".stfolder", ".stversions", ".stignore",
        "Thumbs.db", "desktop.ini", ".DS_Store", "*.rssync-part",
        // Android MediaStore: trashed (deleted) and still-being-written files
        ".trashed-*", ".pending-*", ".thumbnails"
    )

    /** Percent-encode a folder-relative path for the wire (UTF-8 bytes). */
    fun enc(path: String): String {
        val sb = StringBuilder()
        for (b in path.toByteArray(Charsets.UTF_8)) {
            val v = b.toInt() and 0xff
            val c = v.toChar()
            if ((v < 128 && c.isLetterOrDigit()) || c == '-' || c == '.' || c == '_' || c == '~' || c == '/') {
                sb.append(c)
            } else {
                sb.append('%').append(String.format(Locale.ROOT, "%02X", v))
            }
        }
        return sb.toString()
    }

    /** Reverse of [enc]. Throws [IllegalArgumentException] on a bad escape. */
    fun dec(text: String): String {
        val out = ByteArrayOutputStream()
        var i = 0
        while (i < text.length) {
            val c = text[i]
            if (c == '%' && i + 2 < text.length + 1) {
                val h = text.substring(i + 1, minOf(i + 3, text.length))
                val v = if (h.length == 2 && isHex(h[0]) && isHex(h[1])) h.toInt(16) else -1
                if (v < 0) throw IllegalArgumentException("bad escape in path")
                out.write(v)
                i += 3
                continue
            }
            val s = if (Character.isHighSurrogate(c) && i + 1 < text.length) text.substring(i, i + 2) else c.toString()
            out.write(s.toByteArray(Charsets.UTF_8))
            i += s.length
        }
        return String(out.toByteArray(), Charsets.UTF_8)
    }

    private fun isHex(c: Char) = c in '0'..'9' || c in 'a'..'f' || c in 'A'..'F'

    /** Validate a wire path; returns its parts. Throws for anything that could escape the folder. */
    fun normRel(relIn: String): List<String> {
        val rel = relIn.replace("\\", "/")
        if (rel.isEmpty() || rel.startsWith("/")) throw IllegalArgumentException("empty or absolute path")
        val bits = ArrayList<String>()
        for (part in rel.split("/")) {
            if (part == "" || part == ".") continue
            if (part == "..") throw IllegalArgumentException("parent path")
            if (part.contains(':') || part.contains('\u0000')) throw IllegalArgumentException("illegal character")
            if (part.toByteArray(Charsets.UTF_8).size > NAME_MAX) throw IllegalArgumentException("name too long")
            bits.add(part)
        }
        if (bits.isEmpty()) throw IllegalArgumentException("empty path")
        return bits
    }

    fun relFile(base: File, rel: String): File = File(base, normRel(rel).joinToString(File.separator))

    /** True for a path that must never be transferred. */
    fun isIgnored(rel: String, ignores: List<String>): Boolean {
        val parts = rel.split("/")
        for (p in parts) if (p == ".retrosync" || p == ".stfolder" || p == ".stversions" || p == ".stignore") return true
        for (p in parts) {
            if (p.contains(".rssync-part")) return true
            for (pat in ignores) if (fnmatch(p, pat)) return true
        }
        val name = parts.last()
        for (pat in ignores) {
            if (fnmatch(name, pat)) return true
            if (fnmatch(rel, pat)) return true
        }
        return false
    }

    /** Resolve rel inside root, refusing anything that ends up outside it (symlinks included). */
    fun safeJoin(root: File, rel: String): File {
        val path = relFile(root, rel)
        val realRoot = root.canonicalFile
        val realParent = (path.parentFile ?: root).canonicalFile
        if (realParent != realRoot && !realParent.path.startsWith(realRoot.path + File.separator)) {
            throw IllegalArgumentException("path escapes the folder")
        }
        return path
    }

    /** Python fnmatch.fnmatchcase. */
    fun fnmatch(name: String, pat: String): Boolean = globRegex(pat).matches(name)

    private val globCache = java.util.concurrent.ConcurrentHashMap<String, Regex>()

    private fun globRegex(pat: String): Regex = globCache.getOrPut(pat) {
        val sb = StringBuilder()
        var i = 0
        while (i < pat.length) {
            val c = pat[i++]
            when (c) {
                '*' -> sb.append(".*")
                '?' -> sb.append('.')
                '[' -> {
                    var j = i
                    if (j < pat.length && pat[j] == '!') j++
                    if (j < pat.length && pat[j] == ']') j++
                    while (j < pat.length && pat[j] != ']') j++
                    if (j >= pat.length) {
                        sb.append("\\[")
                    } else {
                        var stuff = pat.substring(i, j).replace("\\", "\\\\")
                        i = j + 1
                        if (stuff.startsWith("!")) stuff = "^" + stuff.substring(1)
                        else if (stuff.startsWith("^")) stuff = "\\" + stuff
                        sb.append('[').append(stuff).append(']')
                    }
                }
                else -> sb.append(Regex.escape(c.toString()))
            }
        }
        Regex(sb.toString(), RegexOption.DOT_MATCHES_ALL)
    }

    fun humanSize(n: Long): String {
        var v = n.toDouble()
        for (unit in listOf("B", "KB", "MB", "GB", "TB")) {
            if (v < 1024 || unit == "TB") {
                return if (unit == "B") "${v.toLong()} B" else String.format(Locale.ROOT, "%.1f %s", v, unit)
            }
            v /= 1024.0
        }
        return "$n B"
    }
}
