package com.manojanasuri16.retrosync.engine

import java.io.File

/**
 * Headless runner used by the Python end-to-end tests. Config file (one setting per line, tab separated):
 *   name<TAB>test-pc | port<TAB>0 | discovery<TAB>-1 | pairing<TAB>key
 *   device<TAB>id<TAB>key | folder<TAB>name<TAB>device<TAB>mode<TAB>root<TAB>stateDir
 * Prints "LISTENING <port>" on stdout once ready.
 */
fun main(args: Array<String>) {
    var name = "retrosync"; var port = Wire.DEFAULT_PORT; var disc = Wire.DEFAULT_DISCOVERY_PORT
    var pairing = ""
    val devices = LinkedHashMap<String, String>(); val folders = ArrayList<FolderCfg>()
    for (l in File(args[0]).readLines()) {
        val p = l.split("\t")
        when (p[0]) {
            "name" -> name = p[1]; "port" -> port = p[1].toInt(); "discovery" -> disc = p[1].toInt()
            "pairing" -> pairing = p[1]
            "device" -> devices[p[1]] = p[2]
            "folder" -> folders.add(FolderCfg(p[1], File(p[4]), p[2], p[3], emptyList(), File(p[5])))
        }
    }
    val cfg = ServerConfig(name, port, disc, Folder.DEFAULT_RETAIN_DAYS, devices, pairing, folders)
    val host = object : Host {
        override fun config() = cfg
        override fun log(msg: String) { System.err.println(msg) }
    }
    val srv = RsServer(host)
    srv.start("127.0.0.1")
    println("LISTENING ${srv.port}")
    System.out.flush()
    Thread.currentThread().join()
}
