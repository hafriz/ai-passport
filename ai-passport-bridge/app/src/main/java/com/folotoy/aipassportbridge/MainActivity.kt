package com.folotoy.aipassportbridge

import android.Manifest
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothManager
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.widget.Button
import android.widget.EditText
import android.widget.TextView
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject

class MainActivity : AppCompatActivity() {
    private lateinit var wifiSsidInput: EditText
    private lateinit var wifiPasswordInput: EditText
    private lateinit var urlInput: EditText
    private lateinit var passwordInput: EditText
    private lateinit var prefixInput: EditText
    private lateinit var intervalInput: EditText
    private lateinit var statusView: TextView
    private lateinit var toggleButton: Button
    private lateinit var saveConfigButton: Button
    private lateinit var prefs: android.content.SharedPreferences

    private var bridgeJob: Job? = null
    private var ble: BleBridge? = null
    private var seq: Int = 1
    private var pendingAction: (() -> Unit)? = null

    private val permissionLauncher = registerForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) { pendingAction?.invoke(); pendingAction = null }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        prefs = getSharedPreferences("bridge", MODE_PRIVATE)
        wifiSsidInput = findViewById(R.id.wifiSsidInput)
        wifiPasswordInput = findViewById(R.id.wifiPasswordInput)
        urlInput = findViewById(R.id.urlInput)
        passwordInput = findViewById(R.id.passwordInput)
        prefixInput = findViewById(R.id.prefixInput)
        intervalInput = findViewById(R.id.intervalInput)
        statusView = findViewById(R.id.statusView)
        toggleButton = findViewById(R.id.toggleButton)
        saveConfigButton = findViewById(R.id.saveConfigButton)

        wifiSsidInput.setText(prefs.getString("wifi_ssid", ""))
        wifiPasswordInput.setText(prefs.getString("wifi_password", ""))
        urlInput.setText(prefs.getString("url", "http://127.0.0.1:4096"))
        passwordInput.setText(prefs.getString("password", ""))
        prefixInput.setText(prefs.getString("prefix", "OpenCode-"))
        intervalInput.setText(prefs.getString("interval", "2"))

        saveConfigButton.setOnClickListener { ensurePermissionsThen { saveConfigToBadge() } }
        toggleButton.setOnClickListener {
            if (bridgeJob?.isActive == true) stopBridge() else ensurePermissionsThen { startBridge() }
        }
    }

    override fun onDestroy() {
        stopBridge()
        super.onDestroy()
    }

    private fun ensurePermissionsThen(action: () -> Unit) {
        val needed = mutableListOf<String>()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            needed += Manifest.permission.BLUETOOTH_SCAN
            needed += Manifest.permission.BLUETOOTH_CONNECT
        } else {
            needed += Manifest.permission.ACCESS_FINE_LOCATION
        }
        val missing = needed.filter {
            ContextCompat.checkSelfPermission(this, it) != PackageManager.PERMISSION_GRANTED
        }
        if (missing.isNotEmpty()) {
            pendingAction = action
            permissionLauncher.launch(missing.toTypedArray())
        } else {
            action()
        }
    }

    private fun adapterOrNull(): BluetoothAdapter? {
        val manager = getSystemService(BluetoothManager::class.java)
        val adapter: BluetoothAdapter? = manager?.adapter
        if (adapter == null || !adapter.isEnabled) {
            log("Enable Bluetooth first.")
            return null
        }
        return adapter
    }

    private fun savePrefs() {
        prefs.edit()
            .putString("wifi_ssid", wifiSsidInput.text.toString())
            .putString("wifi_password", wifiPasswordInput.text.toString())
            .putString("url", urlInput.text.toString().trim().trimEnd('/'))
            .putString("password", passwordInput.text.toString())
            .putString("prefix", prefixInput.text.toString().ifBlank { "OpenCode-" })
            .putString("interval", intervalInput.text.toString())
            .apply()
    }

    private fun buildConfigLine(): String {
        val payload = JSONObject()
        payload.put("type", "config")
        payload.put("v", 1)
        val wifiSsid = wifiSsidInput.text.toString()
        val wifiPassword = wifiPasswordInput.text.toString()
        val url = urlInput.text.toString().trim().trimEnd('/')
        val password = passwordInput.text.toString()
        val interval = intervalInput.text.toString().toIntOrNull()?.coerceIn(1, 3600) ?: 2

        if (wifiSsid.isNotBlank()) {
            payload.put("wifi_ssid", wifiSsid)
            payload.put("wifi_password", wifiPassword)
        }
        if (url.isNotBlank()) {
            require(url.startsWith("http://")) { "OpenCode URL must start with http://" }
            payload.put("opencode_url", url)
        }
        payload.put("opencode_password", password)
        payload.put("interval", interval)
        require(payload.length() > 2) { "No settings to send" }
        val line = payload.toString()
        require((line + "\n").toByteArray(Charsets.UTF_8).size <= 3072) { "Config too large" }
        return line
    }

    private fun saveConfigToBadge() {
        val adapter = adapterOrNull() ?: return
        val prefix = prefixInput.text.toString().ifBlank { "OpenCode-" }
        val line = try { buildConfigLine() } catch (e: Exception) { log("Config error: ${e.message}"); return }
        savePrefs()
        log("Saving config to badge...")
        lifecycleScope.launch(Dispatchers.IO) {
            val tmpBle = BleBridge(this@MainActivity, adapter, prefix) { msg -> runOnUiThread { log(msg) } }
            try {
                tmpBle.connect()
                val ack = tmpBle.sendConfigAndWaitAck(line)
                withContext(Dispatchers.Main) {
                    if (ack.optBoolean("ok", false)) log("Saved config to badge.") else log("Badge rejected config: ${ack.optString("error")}")
                }
            } catch (e: Exception) {
                withContext(Dispatchers.Main) { log("Config failed: ${e.message}") }
            } finally {
                try { tmpBle.close() } catch (_: Exception) {}
            }
        }
    }

    private fun startBridge() {
        val adapter = adapterOrNull() ?: return
        val url = urlInput.text.toString().trim().trimEnd('/')
        val password = passwordInput.text.toString()
        val prefix = prefixInput.text.toString().ifBlank { "OpenCode-" }
        val interval = intervalInput.text.toString().toDoubleOrNull()?.coerceAtLeast(1.0) ?: 2.0
        if (url.isBlank()) { log("Set OpenCode URL."); return }
        savePrefs()

        val client = OpenCodeClient(url, password)
        ble = BleBridge(this, adapter, prefix) { msg -> runOnUiThread { log(msg) } }
        toggleButton.text = "Stop bridge"
        log("Starting bridge -> $url")

        bridgeJob = lifecycleScope.launch(Dispatchers.IO) {
            try {
                ble?.connect()
                while (isActive) {
                    try {
                        val snapshot = client.collect(seq, Build.MODEL ?: "android")
                        seq = if (seq == Int.MAX_VALUE) 1 else seq + 1
                        val line = SnapshotBuilder.encode(snapshot)
                        ble?.sendLine(line)
                        withContext(Dispatchers.Main) { log("Sent seq=${snapshot.seq} overall=${snapshot.overall} sessions=${snapshot.total}") }
                    } catch (e: Exception) {
                        withContext(Dispatchers.Main) { log("Error: ${e.message}") }
                        try { ble?.close() } catch (_: Exception) {}
                        delay(1500)
                        try { ble?.connect() } catch (e2: Exception) {
                            withContext(Dispatchers.Main) { log("Reconnect: ${e2.message}") }
                        }
                    }
                    delay((interval * 1000).toLong())
                }
            } catch (e: Exception) {
                withContext(Dispatchers.Main) { log("Bridge stopped: ${e.message}") }
            } finally {
                try { ble?.close() } catch (_: Exception) {}
                withContext(Dispatchers.Main) { toggleButton.text = "Start bridge" }
            }
        }
    }

    private fun stopBridge() {
        bridgeJob?.cancel()
        bridgeJob = null
        try { ble?.close() } catch (_: Exception) {}
        ble = null
        toggleButton.text = "Start bridge"
        log("Stopped.")
    }

    private fun log(message: String) {
        val ts = java.text.SimpleDateFormat("HH:mm:ss", java.util.Locale.US).format(java.util.Date())
        val old = statusView.text.toString().lineSequence().take(120).joinToString("\n")
        statusView.text = "[$ts] $message\n$old"
    }
}
