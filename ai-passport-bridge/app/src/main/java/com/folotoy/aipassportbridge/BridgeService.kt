package com.folotoy.aipassportbridge

import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.bluetooth.BluetoothManager
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

class BridgeService : Service() {
    companion object {
        const val ACTION_START = "com.folotoy.aipassportbridge.action.START"
        const val ACTION_STOP = "com.folotoy.aipassportbridge.action.STOP"
        const val ACTION_SAVE_CONFIG = "com.folotoy.aipassportbridge.action.SAVE_CONFIG"
        const val EXTRA_CONFIG_LINE = "config_line"
        private const val CHANNEL_ID = "bridge_status"
        private const val NOTIFICATION_ID = 1001
        private const val UPTIME_CHANNEL_ID = "uptime_alerts"
        private const val UPTIME_NOTIFICATION_ID = 1002
        private const val PREFS = "bridge"
        private const val PREF_RUNNING = "bridge_running"
    }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val configMutex = Mutex()
    private lateinit var prefs: android.content.SharedPreferences
    private var bridgeJob: Job? = null
    private var uptimeJob: Job? = null
    @Volatile private var lastUptime: UptimeResult? = null
    private var ble: BleBridge? = null
    private var wakeLock: PowerManager.WakeLock? = null
    @Volatile private var foregroundStarted = false
    private var lastNotificationText = ""

    override fun onCreate() {
        super.onCreate()
        prefs = getSharedPreferences(PREFS, MODE_PRIVATE)
        createChannel()
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_START -> {
                prefs.edit().putBoolean(PREF_RUNNING, true).apply()
                ensureForeground("Starting bridge...")
                acquireWakeLock()
                startBridgeLoop()
                startUptimeLoop()
            }
            ACTION_STOP -> {
                prefs.edit().putBoolean(PREF_RUNNING, false).apply()
                stopUptimeLoop()
                stopBridgeLoop("Stopped.")
                stopForegroundCompat()
                stopSelf()
                return START_NOT_STICKY
            }
            ACTION_SAVE_CONFIG -> {
                val line = intent.getStringExtra(EXTRA_CONFIG_LINE)
                ensureForeground("Saving config to badge...")
                scope.launch { saveConfig(line) }
            }
            null -> {
                if (prefs.getBoolean(PREF_RUNNING, false)) {
                    ensureForeground("Resuming bridge...")
                    acquireWakeLock()
                    startBridgeLoop()
                    startUptimeLoop()
                } else {
                    stopSelf()
                    return START_NOT_STICKY
                }
            }
            else -> {
                if (prefs.getBoolean(PREF_RUNNING, false) && bridgeJob?.isActive != true) {
                    ensureForeground("Resuming bridge...")
                    acquireWakeLock()
                    startBridgeLoop()
                    startUptimeLoop()
                } else if (bridgeJob?.isActive != true) {
                    stopSelf()
                    return START_NOT_STICKY
                }
            }
        }
        return START_STICKY
    }

    override fun onDestroy() {
        bridgeJob?.cancel()
        bridgeJob = null
        uptimeJob?.cancel()
        uptimeJob = null
        scope.cancel()
        try { ble?.close() } catch (_: Exception) {}
        ble = null
        releaseWakeLock()
        BridgeState.running.value = false
        BridgeState.status.value = "Stopped"
        super.onDestroy()
    }

    private fun createChannel() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        val manager = getSystemService(NotificationManager::class.java) ?: return
        val channel = NotificationChannel(
            CHANNEL_ID,
            "Bridge status",
            NotificationManager.IMPORTANCE_LOW
        ).apply {
            description = "Keeps the AI Passport bridge running in the background"
            setShowBadge(false)
        }
        manager.createNotificationChannel(channel)
        val uptimeChannel = NotificationChannel(
            UPTIME_CHANNEL_ID,
            "Uptime alerts",
            NotificationManager.IMPORTANCE_HIGH
        ).apply {
            description = "Alerts when the configured Uptime Kuma monitor goes down or recovers"
        }
        manager.createNotificationChannel(uptimeChannel)
    }

    private fun buildNotification(text: String): android.app.Notification {
        val openIntent = Intent(this, MainActivity::class.java).apply {
            flags = Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP
        }
        val contentPending = PendingIntent.getActivity(
            this, 0, openIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )
        val stopIntent = Intent(this, BridgeService::class.java).setAction(ACTION_STOP)
        val stopPending = PendingIntent.getService(
            this, 1, stopIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_stat_bridge)
            .setContentTitle("AI Passport Bridge")
            .setContentText(text)
            .setStyle(NotificationCompat.BigTextStyle().bigText(text))
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setCategory(NotificationCompat.CATEGORY_SERVICE)
            .setPriority(NotificationCompat.PRIORITY_LOW)
            .setContentIntent(contentPending)
            .addAction(0, "Stop", stopPending)
            .build()
    }

    private fun ensureForeground(text: String) {
        val type = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
        } else {
            0
        }
        ServiceCompat.startForeground(this, NOTIFICATION_ID, buildNotification(text), type)
        foregroundStarted = true
        lastNotificationText = text
    }

    private fun updateNotification(text: String) {
        if (!foregroundStarted) return
        if (text == lastNotificationText && BridgeState.running.value) return
        lastNotificationText = text
        val manager = getSystemService(NotificationManager::class.java) ?: return
        manager.notify(NOTIFICATION_ID, buildNotification(text))
    }

    private fun stopForegroundCompat() {
        if (!foregroundStarted) return
        ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
        foregroundStarted = false
        lastNotificationText = ""
    }

    private fun acquireWakeLock() {
        if (wakeLock?.isHeld == true) return
        val pm = getSystemService(PowerManager::class.java) ?: return
        wakeLock = pm.newWakeLock(
            PowerManager.PARTIAL_WAKE_LOCK,
            "AiPassportBridge:bridge"
        ).apply {
            setReferenceCounted(false)
            acquire()
        }
    }

    private fun releaseWakeLock() {
        try {
            if (wakeLock?.isHeld == true) wakeLock?.release()
        } catch (_: Exception) {
        }
        wakeLock = null
    }

    private fun log(message: String) {
        BridgeState.log(message)
    }

    private fun startBridgeLoop() {
        if (bridgeJob?.isActive == true) {
            BridgeState.running.value = true
            return
        }
        BridgeState.running.value = true
        BridgeState.status.value = "Starting bridge..."
        bridgeJob = scope.launch {
            try {
                runBridge()
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                log("Bridge stopped: ${e.message}")
            } finally {
                try { ble?.close() } catch (_: Exception) {}
                ble = null
                if (!prefs.getBoolean(PREF_RUNNING, false)) {
                    BridgeState.running.value = false
                    BridgeState.status.value = "Stopped"
                }
            }
        }
    }

    private suspend fun runBridge() {
        val url = prefs.getString("url", "http://127.0.0.1:4096")?.trim()?.trimEnd('/') ?: ""
        val password = prefs.getString("password", "") ?: ""
        val prefix = prefs.getString("prefix", "OpenCode-")?.ifBlank { "OpenCode-" }
            ?: "OpenCode-"
        val interval = prefs.getString("interval", "2")?.toDoubleOrNull()
            ?.coerceAtLeast(1.0) ?: 2.0
        if (url.isBlank()) {
            log("Set OpenCode URL.")
            updateNotification("Set OpenCode URL")
            BridgeState.status.value = "Stopped: no OpenCode URL"
            return
        }

        val client = OpenCodeClient(url, password)
        val bluetooth = getSystemService(BluetoothManager::class.java)
        var seq = 1
        log("Starting bridge -> $url")
        updateNotification("Starting bridge...")

        while (currentCoroutineContext().isActive) {
            try {
                val adapter = bluetooth?.adapter
                if (adapter == null || !adapter.isEnabled) {
                    log("Enable Bluetooth first.")
                    updateNotification("Waiting for Bluetooth...")
                    delay(3000)
                    continue
                }
                val b = ble ?: BleBridge(this, adapter, prefix) { msg -> log(msg) }
                    .also { ble = it }
                if (!b.isConnected()) {
                    b.connect()
                    updateNotification("Connected · polling OpenCode")
                }
                val snapshot = client.collect(seq, Build.MODEL ?: "android", lastUptime)
                seq = if (seq == Int.MAX_VALUE) 1 else seq + 1
                val line = SnapshotBuilder.encode(snapshot)
                b.sendLine(line)
                val statusText =
                    "Running · seq=${snapshot.seq} · overall=${snapshot.overall} · sessions=${snapshot.total}"
                log("Sent seq=${snapshot.seq} overall=${snapshot.overall} sessions=${snapshot.total}")
                BridgeState.status.value = statusText
                updateNotification(statusText)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                log("Error: ${e.message}")
                BridgeState.status.value = "Reconnecting: ${e.message}"
                updateNotification("Reconnecting: ${e.message}")
                try { ble?.close() } catch (_: Exception) {}
                delay(2000)
            }
            delay((interval * 1000).toLong())
        }
    }

    private fun startUptimeLoop() {
        if (uptimeJob?.isActive == true) return
        uptimeJob = scope.launch {
            while (currentCoroutineContext().isActive) {
                val url = prefs.getString("uptime_url", "https://uptime.epembelajaran.umt.edu.my")
                    ?.trim() ?: ""
                val slug = prefs.getString("uptime_slug", "elearning")?.trim() ?: ""
                val monitor = prefs.getString("uptime_monitor", "Application e-Learning")
                    ?.trim() ?: ""
                val token = prefs.getString("uptime_token", "") ?: ""
                val interval = prefs.getString("uptime_interval", "60")
                    ?.toLongOrNull()?.coerceIn(15L, 3600L) ?: 60L
                if (url.isBlank() || slug.isBlank() || monitor.isBlank()) {
                    delay(5000)
                    continue
                }
                try {
                    val result = UptimeKumaClient(url, slug, monitor, token).fetch()
                    lastUptime = result
                    handleUptimeResult(result)
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    log("Uptime check failed: ${e.message}")
                }
                delay(interval * 1000L)
            }
        }
    }

    private fun stopUptimeLoop() {
        uptimeJob?.cancel()
        uptimeJob = null
        lastUptime = null
        val manager = getSystemService(NotificationManager::class.java)
        manager?.cancel(UPTIME_NOTIFICATION_ID)
    }

    private fun handleUptimeResult(result: UptimeResult) {
        val wasDown = prefs.getBoolean("uptime_was_down", false)
        if (result.down) {
            if (!wasDown) {
                log("Uptime DOWN: ${result.monitorName}${if (result.message.isNotBlank()) " (${result.message})" else ""}")
                notifyUptime(result, recovered = false)
            }
            prefs.edit().putBoolean("uptime_was_down", true).apply()
        } else if (result.up) {
            if (wasDown) {
                log("Uptime UP: ${result.monitorName}")
                notifyUptime(result, recovered = true)
            }
            prefs.edit().putBoolean("uptime_was_down", false).apply()
        }
    }

    private fun notifyUptime(result: UptimeResult, recovered: Boolean) {
        val manager = getSystemService(NotificationManager::class.java) ?: return
        val openIntent = Intent(this, MainActivity::class.java).apply {
            flags = Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP
        }
        val pending = PendingIntent.getActivity(
            this, 2, openIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )
        val detail = buildString {
            append(result.monitorName)
            append(": ")
            append(result.message.ifBlank { result.label })
            result.pingMs?.let { append(" (${it.toInt()} ms)") }
        }
        val notification = NotificationCompat.Builder(this, UPTIME_CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_stat_bridge)
            .setContentTitle(if (recovered) "Uptime monitor recovered" else "Uptime monitor DOWN")
            .setContentText(detail)
            .setStyle(NotificationCompat.BigTextStyle().bigText(detail))
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .setCategory(NotificationCompat.CATEGORY_ALARM)
            .setAutoCancel(true)
            .setContentIntent(pending)
            .build()
        manager.notify(UPTIME_NOTIFICATION_ID, notification)
    }

    private fun stopBridgeLoop(message: String?) {
        bridgeJob?.cancel()
        bridgeJob = null
        try { ble?.close() } catch (_: Exception) {}
        ble = null
        releaseWakeLock()
        BridgeState.running.value = false
        BridgeState.status.value = message ?: "Stopped"
        if (message != null) {
            log(message)
            updateNotification(message)
        }
    }

    private suspend fun pauseBridgeForConfig() {
        val job = bridgeJob
        bridgeJob = null
        job?.cancel()
        job?.join()
        try { ble?.close() } catch (_: Exception) {}
        ble = null
    }

    private suspend fun saveConfig(line: String?) {
        configMutex.withLock {
            val wasRunning = prefs.getBoolean(PREF_RUNNING, false)
            BridgeState.savingConfig.value = true
            updateNotification("Saving config to badge...")
            try {
                if (line == null) {
                    log("Config error: empty config")
                    return@withLock
                }
                if (wasRunning) pauseBridgeForConfig()
                val adapter = getSystemService(BluetoothManager::class.java)?.adapter
                if (adapter == null || !adapter.isEnabled) {
                    log("Enable Bluetooth first.")
                    return@withLock
                }
                val prefix = prefs.getString("prefix", "OpenCode-")?.ifBlank { "OpenCode-" }
                    ?: "OpenCode-"
                val tmpBle = BleBridge(this, adapter, prefix) { msg -> log(msg) }
                log("Saving config to badge...")
                try {
                    tmpBle.connect()
                    val ack = tmpBle.sendConfigAndWaitAck(line)
                    if (ack.optBoolean("ok", false)) {
                        log("Saved config to badge.")
                        updateNotification("Config saved")
                    } else {
                        log("Badge rejected config: ${ack.optString("error")}")
                        updateNotification("Config rejected: ${ack.optString("error")}")
                    }
                } catch (e: Exception) {
                    log("Config failed: ${e.message}")
                    updateNotification("Config failed: ${e.message}")
                } finally {
                    try { tmpBle.close() } catch (_: Exception) {}
                }
            } finally {
                BridgeState.savingConfig.value = false
                val shouldResume = wasRunning && prefs.getBoolean(PREF_RUNNING, false)
                if (shouldResume) {
                    if (!foregroundStarted) ensureForeground("Resuming bridge...")
                    acquireWakeLock()
                    startBridgeLoop()
                } else if (!prefs.getBoolean(PREF_RUNNING, false)) {
                    stopForegroundCompat()
                    stopSelf()
                }
            }
        }
    }
}
