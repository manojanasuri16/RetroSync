package com.manojanasuri16.retrosync

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.ServiceInfo
import android.media.MediaScannerConnection
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.wifi.WifiManager
import android.os.BatteryManager
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.PowerManager
import com.manojanasuri16.retrosync.engine.FolderCfg
import com.manojanasuri16.retrosync.engine.Host
import com.manojanasuri16.retrosync.engine.RsServer
import com.manojanasuri16.retrosync.engine.ServerConfig
import java.io.File
import java.net.Inet4Address
import java.net.NetworkInterface
import java.text.SimpleDateFormat
import java.util.Date

/** Foreground service hosting the RS/1 server, with run conditions (Wi-Fi only, charging only). */
class ServerService : Service(), Host {
    private val main = Handler(Looper.getMainLooper())
    private var server: RsServer? = null
    private var wifiLock: WifiManager.WifiLock? = null
    private var mcLock: WifiManager.MulticastLock? = null
    private var wake: PowerManager.WakeLock? = null
    private var netCb: ConnectivityManager.NetworkCallback? = null
    private var batRx: BroadcastReceiver? = null
    private var started = false
    private lateinit var logFile: File

    override fun onBind(i: Intent?): IBinder? = null

    override fun onCreate() {
        super.onCreate()
        Core.init(this)
        logFile = File(filesDir, "retrosync.log")
        val nm = getSystemService(NotificationManager::class.java)
        if (Build.VERSION.SDK_INT >= 26) {
            nm.createNotificationChannel(NotificationChannel(CH, "RetroSync server", NotificationManager.IMPORTANCE_LOW))
        }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == ACTION_STOP) {
            Core.store.wasRunning = false
            shutdown()
            stopSelf()
            return START_NOT_STICKY
        }
        Core.store.wasRunning = true
        enterForeground(notification("Starting…"))
        if (!started) { started = true; begin() }
        return START_STICKY
    }

    private fun enterForeground(n: Notification) {
        if (Build.VERSION.SDK_INT >= 34) startForeground(1, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE)
        else startForeground(1, n)
    }

    private fun notification(text: String): Notification {
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val stop = PendingIntent.getService(this, 1, Intent(this, ServerService::class.java).setAction(ACTION_STOP), PendingIntent.FLAG_IMMUTABLE)
        val b = if (Build.VERSION.SDK_INT >= 26) Notification.Builder(this, CH) else Notification.Builder(this)
        return b.setContentTitle("RetroSync").setContentText(text)
            .setSmallIcon(android.R.drawable.stat_notify_sync).setOngoing(true)
            .setContentIntent(open).addAction(Notification.Action.Builder(null, "Stop", stop).build()).build()
    }

    private fun begin() {
        val wm = applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager
        @Suppress("DEPRECATION")
        wifiLock = wm.createWifiLock(if (Build.VERSION.SDK_INT >= 29) WifiManager.WIFI_MODE_FULL_LOW_LATENCY else WifiManager.WIFI_MODE_FULL_HIGH_PERF, "retrosync:wifi").also { it.acquire() }
        mcLock = wm.createMulticastLock("retrosync:mc").also { it.acquire() }
        wake = (getSystemService(Context.POWER_SERVICE) as PowerManager).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "retrosync:serve").also { it.acquire() }
        val cm = getSystemService(ConnectivityManager::class.java)
        val cb = object : ConnectivityManager.NetworkCallback() {
            override fun onAvailable(n: Network) = post()
            override fun onLost(n: Network) = post()
            override fun onCapabilitiesChanged(n: Network, c: NetworkCapabilities) = post()
        }
        netCb = cb
        cm.registerDefaultNetworkCallback(cb)
        batRx = object : BroadcastReceiver() { override fun onReceive(c: Context?, i: Intent?) = post() }
        registerReceiver(batRx, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        Core.state.value = Core.state.value.copy(running = true, error = null)
        post()
    }

    private fun post() { main.removeCallbacks(eval); main.postDelayed(eval, 300) }
    private val eval = Runnable { evaluate() }

    private fun unmet(): String? {
        val st = Core.store
        if (st.chargingOnly) {
            val b = registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
            val status = b?.getIntExtra(BatteryManager.EXTRA_STATUS, -1) ?: -1
            val plugged = (b?.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) ?: 0) != 0
            if (!plugged && status != BatteryManager.BATTERY_STATUS_CHARGING) return "Paused: waiting for the charger"
        }
        val cm = getSystemService(ConnectivityManager::class.java)
        val caps = cm.getNetworkCapabilities(cm.activeNetwork)
        if (st.wifiOnly) {
            val ok = caps != null && (caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) || caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET))
            if (!ok) return "Paused: waiting for Wi-Fi"
        } else if (caps == null) return "Paused: no network"
        return null
    }

    @Synchronized private fun evaluate() {
        if (!started) return
        val why = unmet()
        val blocked = blocker()
        if (why == null && server == null) {
            try {
                val s = RsServer(this)
                s.start()
                server = s
                val ip = localIp()
                Core.state.value = Core.state.value.copy(serving = true, pausedReason = null, error = blocked, ip = ip, port = s.port)
                Core.log("Serving on $ip:${s.port}")
                update(blocked ?: "Serving on $ip:${s.port}")
            } catch (e: Exception) {
                Core.state.value = Core.state.value.copy(serving = false, error = "Cannot start: ${e.message}")
                Core.log("Cannot start: ${e.message}")
                update("Cannot start: ${e.message}")
            }
        } else if (why != null) {
            if (server != null) { server?.stop(); server = null; Core.log(why) }
            Core.state.value = Core.state.value.copy(serving = false, pausedReason = why)
            update(why)
        } else if (server != null) {
            val ip = localIp()
            Core.state.value = Core.state.value.copy(ip = ip, error = blocked)
            update(blocked ?: "Serving on $ip:${server!!.port}")
        }
    }

    private fun update(text: String) =
        getSystemService(NotificationManager::class.java).notify(1, notification(text))

    private fun localIp(): String {
        try {
            val all = NetworkInterface.getNetworkInterfaces().toList().filter { it.isUp && !it.isLoopback }
            val pref = all.sortedBy { if (it.name.startsWith("wlan") || it.name.startsWith("eth")) 0 else 1 }
            for (i in pref) for (a in i.inetAddresses) if (a is Inet4Address && !a.isLoopbackAddress) return a.hostAddress ?: ""
        } catch (_: Exception) {}
        return ""
    }

    private fun shutdown() {
        main.removeCallbacks(eval)
        started = false
        server?.stop(); server = null
        netCb?.let { try { getSystemService(ConnectivityManager::class.java).unregisterNetworkCallback(it) } catch (_: Exception) {} }
        netCb = null
        batRx?.let { try { unregisterReceiver(it) } catch (_: Exception) {} }
        batRx = null
        wifiLock?.takeIf { it.isHeld }?.release(); mcLock?.takeIf { it.isHeld }?.release(); wake?.takeIf { it.isHeld }?.release()
        Core.state.value = Core.state.value.copy(running = false, serving = false, pausedReason = null)
        Core.log("Stopped")
    }

    override fun onDestroy() { if (started) shutdown(); super.onDestroy() }

    // ---- Host

    override fun config(): ServerConfig = Core.store.config()

    override fun blocker(): String? =
        if (hasAllFiles()) null else "All files access is not granted on Android, so no folder is served. Allow it in RetroSync settings."

    override fun log(msg: String) {
        Core.log(msg)
        try {
            if (logFile.exists() && logFile.length() > 1_000_000) logFile.renameTo(File(logFile.path + ".1"))
            logFile.appendText(SimpleDateFormat("yyyy-MM-dd HH:mm:ss").format(Date()) + " " + msg + "\n")
        } catch (_: Exception) {}
    }

    override fun autoCreate(name: String, device: String): FolderCfg? {
        val r = Core.store.autoCreate(name, device) ?: return null
        return FolderCfg(r.name, File(r.root), r.device, r.mode, listOf(".trashed-*", ".pending-*", ".thumbnails"), Core.store.stateDirFor(r.name, r.device))
    }

    override fun onBind(entryId: String, deviceId: String) { Core.store.bindDevice(entryId, deviceId) }
    override fun onSharedDevice(deviceId: String) { Core.store.noteSharedDevice(deviceId) }
    override fun onSessionStart(device: String, folder: String) { Core.syncing(device, true) }
    override fun onSessionEnd(device: String, folder: String) { Core.syncing(device, false) }

    override fun onStored(file: File) {
        MediaScannerConnection.scanFile(applicationContext, arrayOf(file.path), null, null)
    }

    override fun onSession(device: String, folder: String, filesIn: Int, filesOut: Int, deleted: Int, bytesIn: Long, bytesOut: Long) {
        Core.store.seen(device)
        Core.store.noteSession(device, folder, filesIn.toLong(), bytesIn)
        val t = SimpleDateFormat("HH:mm").format(Date())
        val s = Core.state.value
        Core.state.value = s.copy(
            lastActivity = "$device · $folder · $filesIn in, $filesOut out, $deleted deleted ($t)",
            syncCounter = s.syncCounter + 1, devices = Core.store.seenDevices()
        )
    }

    companion object {
        const val CH = "server"
        const val ACTION_STOP = "com.manojanasuri16.retrosync.STOP"
    }
}
