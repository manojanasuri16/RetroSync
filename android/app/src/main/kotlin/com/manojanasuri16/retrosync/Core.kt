package com.manojanasuri16.retrosync

import android.annotation.SuppressLint
import android.content.Context
import kotlinx.coroutines.flow.MutableStateFlow
import java.text.SimpleDateFormat
import java.util.Date

data class LogLine(val id: Long, val time: String, val text: String)

data class UiState(
    val running: Boolean = false,          // user wants the server on
    val serving: Boolean = false,          // sockets are actually open
    val pausedReason: String? = null,      // why serving is paused
    val error: String? = null,
    val ip: String = "",
    val port: Int = 8388,
    val lastActivity: String = "No sync yet",
    val syncCounter: Int = 0,
    val errorCounter: Int = 0,
    val log: List<LogLine> = emptyList(),
    val devices: Map<String, Long> = emptyMap(),
    val syncing: Set<String> = emptySet(),   // deviceids with a session open
    val devRev: Int = 0                      // bumped whenever device data changes
)

/** Process-wide holders shared by the service and the UI. */
object Core {
    @SuppressLint("StaticFieldLeak")
    lateinit var store: Store
    val state = MutableStateFlow(UiState())
    private var seq = 0L
    private val fmt = ThreadLocal.withInitial { SimpleDateFormat("HH:mm:ss") }

    fun bumpDevices() { state.value = state.value.let { it.copy(devRev = it.devRev + 1) } }
    fun syncing(device: String, on: Boolean) { state.value = state.value.let { it.copy(syncing = if (on) it.syncing + device else it.syncing - device) } }

    fun init(ctx: Context) { if (!::store.isInitialized) store = Store(ctx.applicationContext) }

    @Synchronized fun log(text: String) {
        val l = LogLine(seq++, fmt.get()!!.format(Date()), text.trim())
        state.value = state.value.let { it.copy(log = (listOf(l) + it.log).take(200)) }
    }
}
