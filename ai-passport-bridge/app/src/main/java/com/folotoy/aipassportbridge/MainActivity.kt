package com.folotoy.aipassportbridge

import android.Manifest
import android.app.Activity
import android.content.ActivityNotFoundException
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.PowerManager
import android.provider.Settings
import android.speech.RecognizerIntent
import android.text.Editable
import android.text.TextWatcher
import android.view.KeyEvent
import android.view.inputmethod.EditorInfo
import android.widget.Button
import android.widget.EditText
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import org.json.JSONObject

class MainActivity : AppCompatActivity() {
    private lateinit var wifiSsidInput: EditText
    private lateinit var wifiPasswordInput: EditText
    private lateinit var urlInput: EditText
    private lateinit var passwordInput: EditText
    private lateinit var prefixInput: EditText
    private lateinit var intervalInput: EditText
    private lateinit var aiKeyInput: EditText
    private lateinit var aiModelInput: EditText
    private lateinit var aiQuestionInput: EditText
    private lateinit var aiAnswerView: TextView
    private lateinit var askAiButton: Button
    private lateinit var voiceAskButton: Button
    private lateinit var uptimeUrlInput: EditText
    private lateinit var uptimeSlugInput: EditText
    private lateinit var uptimeMonitorInput: EditText
    private lateinit var uptimeTokenInput: EditText
    private lateinit var uptimeIntervalInput: EditText
    private lateinit var statusView: TextView
    private lateinit var toggleButton: Button
    private lateinit var saveConfigButton: Button
    private lateinit var batteryButton: Button
    private lateinit var prefs: android.content.SharedPreferences

    private var pendingAction: (() -> Unit)? = null
    private var autoAskJob: Job? = null
    private var programmaticQuestionChange = false
    private var lastAutoAsked = ""

    private val speechLauncher = registerForActivityResult(
        ActivityResultContracts.StartActivityForResult()
    ) { result ->
        if (result.resultCode == Activity.RESULT_OK) {
            val text = result.data
                ?.getStringArrayListExtra(RecognizerIntent.EXTRA_RESULTS)
                ?.firstOrNull()
                .orEmpty()
            if (text.isNotBlank()) {
                autoAskJob?.cancel()
                programmaticQuestionChange = true
                aiQuestionInput.setText(text)
                programmaticQuestionChange = false
                lastAutoAsked = text.trim()
                askAi(text)
            }
        }
    }

    private val permissionLauncher = registerForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) { result ->
        val bluetoothDenied = result.any { (permission, granted) ->
            !granted && (permission == Manifest.permission.BLUETOOTH_SCAN ||
                permission == Manifest.permission.BLUETOOTH_CONNECT ||
                permission == Manifest.permission.ACCESS_FINE_LOCATION)
        }
        if (bluetoothDenied) {
            BridgeState.log("Bluetooth permission denied.")
            pendingAction = null
        } else {
            pendingAction?.invoke()
            pendingAction = null
        }
    }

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
        aiKeyInput = findViewById(R.id.aiKeyInput)
        aiModelInput = findViewById(R.id.aiModelInput)
        aiQuestionInput = findViewById(R.id.aiQuestionInput)
        aiAnswerView = findViewById(R.id.aiAnswerView)
        askAiButton = findViewById(R.id.askAiButton)
        voiceAskButton = findViewById(R.id.voiceAskButton)
        uptimeUrlInput = findViewById(R.id.uptimeUrlInput)
        uptimeSlugInput = findViewById(R.id.uptimeSlugInput)
        uptimeMonitorInput = findViewById(R.id.uptimeMonitorInput)
        uptimeTokenInput = findViewById(R.id.uptimeTokenInput)
        uptimeIntervalInput = findViewById(R.id.uptimeIntervalInput)
        statusView = findViewById(R.id.statusView)
        toggleButton = findViewById(R.id.toggleButton)
        saveConfigButton = findViewById(R.id.saveConfigButton)
        batteryButton = findViewById(R.id.batteryButton)

        wifiSsidInput.setText(prefs.getString("wifi_ssid", ""))
        wifiPasswordInput.setText(prefs.getString("wifi_password", ""))
        urlInput.setText(prefs.getString("url", "http://127.0.0.1:4096"))
        passwordInput.setText(prefs.getString("password", ""))
        prefixInput.setText(prefs.getString("prefix", "OpenCode-"))
        intervalInput.setText(prefs.getString("interval", "2"))
        aiKeyInput.setText(prefs.getString("ai_key", ""))
        aiModelInput.setText(prefs.getString("ai_model", OpenCodeGoClient.DEFAULT_MODEL))
        uptimeUrlInput.setText(prefs.getString("uptime_url", "https://uptime.epembelajaran.umt.edu.my"))
        uptimeSlugInput.setText(prefs.getString("uptime_slug", "elearning"))
        uptimeMonitorInput.setText(prefs.getString("uptime_monitor", "Application e-Learning"))
        uptimeTokenInput.setText(prefs.getString("uptime_token", ""))
        uptimeIntervalInput.setText(prefs.getString("uptime_interval", "60"))
        statusView.text = BridgeState.logs.value.joinToString("\n")

        saveConfigButton.setOnClickListener { ensurePermissionsThen { saveConfigToBadge() } }
        toggleButton.setOnClickListener {
            if (BridgeState.running.value) {
                stopBridge()
            } else {
                ensurePermissionsThen { startBridge() }
            }
        }
        batteryButton.setOnClickListener { requestBatteryExemption() }
        askAiButton.setOnClickListener {
            autoAskJob?.cancel()
            askAi(aiQuestionInput.text.toString())
        }
        voiceAskButton.setOnClickListener { startVoiceAsk() }
        aiQuestionInput.addTextChangedListener(object : TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {}
            override fun afterTextChanged(s: Editable?) {
                if (programmaticQuestionChange) return
                autoAskJob?.cancel()
                val text = s?.toString()?.trim().orEmpty()
                if (text != lastAutoAsked) lastAutoAsked = ""
                if (text.length < 3) return
                autoAskJob = lifecycleScope.launch {
                    delay(1800)
                    if (aiQuestionInput.text.toString().trim() == text &&
                        !BridgeState.aiBusy.value
                    ) {
                        lastAutoAsked = text
                        askAi(text)
                    }
                }
            }
        })
        aiQuestionInput.setOnEditorActionListener { _, actionId, event ->
            val enter = event != null && event.keyCode == KeyEvent.KEYCODE_ENTER &&
                event.action == KeyEvent.ACTION_DOWN
            if (actionId == EditorInfo.IME_ACTION_SEND ||
                actionId == EditorInfo.IME_ACTION_DONE || enter
            ) {
                autoAskJob?.cancel()
                val text = aiQuestionInput.text.toString().trim()
                if (text.isNotEmpty()) {
                    lastAutoAsked = text
                    askAi(text)
                }
                true
            } else {
                false
            }
        }

        lifecycleScope.launch {
            repeatOnLifecycle(Lifecycle.State.STARTED) {
                launch {
                    BridgeState.running.collect { running ->
                        toggleButton.text = if (running) "Stop bridge" else "Start bridge"
                    }
                }
                launch {
                    BridgeState.savingConfig.collect { saving ->
                        saveConfigButton.isEnabled = !saving
                    }
                }
                launch {
                    BridgeState.logs.collect { lines ->
                        statusView.text = lines.joinToString("\n")
                    }
                }
                launch {
                    BridgeState.aiBusy.collect { busy ->
                        askAiButton.isEnabled = !busy
                        voiceAskButton.isEnabled = !busy
                    }
                }
                launch {
                    BridgeState.aiQuestion.collect { renderAiAnswer() }
                }
                launch {
                    BridgeState.aiAnswer.collect { renderAiAnswer() }
                }
            }
        }

        // If the service was killed with the process, resume it when the app opens.
        if (prefs.getBoolean("bridge_running", false) && !BridgeState.running.value) {
            try {
                val service = Intent(this, BridgeService::class.java)
                    .setAction(BridgeService.ACTION_START)
                ContextCompat.startForegroundService(this, service)
            } catch (_: Exception) {
            }
        }
    }

    private fun ensurePermissionsThen(action: () -> Unit) {
        val needed = mutableListOf<String>()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            needed += Manifest.permission.BLUETOOTH_SCAN
            needed += Manifest.permission.BLUETOOTH_CONNECT
        } else {
            needed += Manifest.permission.ACCESS_FINE_LOCATION
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            needed += Manifest.permission.POST_NOTIFICATIONS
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

    private fun savePrefs() {
        prefs.edit()
            .putString("wifi_ssid", wifiSsidInput.text.toString())
            .putString("wifi_password", wifiPasswordInput.text.toString())
            .putString("url", urlInput.text.toString().trim().trimEnd('/'))
            .putString("password", passwordInput.text.toString())
            .putString("prefix", prefixInput.text.toString().ifBlank { "OpenCode-" })
            .putString("interval", intervalInput.text.toString())
            .putString("ai_key", aiKeyInput.text.toString().trim())
            .putString("ai_model", aiModelInput.text.toString().trim().ifBlank { OpenCodeGoClient.DEFAULT_MODEL })
            .putString("uptime_url", uptimeUrlInput.text.toString().trim())
            .putString("uptime_slug", uptimeSlugInput.text.toString().trim().ifBlank { "elearning" })
            .putString("uptime_monitor", uptimeMonitorInput.text.toString().trim())
            .putString("uptime_token", uptimeTokenInput.text.toString())
            .putString("uptime_interval", uptimeIntervalInput.text.toString().trim().ifBlank { "60" })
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
        val line = try {
            buildConfigLine()
        } catch (e: Exception) {
            BridgeState.log("Config error: ${e.message}")
            return
        }
        savePrefs()
        val service = Intent(this, BridgeService::class.java)
            .setAction(BridgeService.ACTION_SAVE_CONFIG)
            .putExtra(BridgeService.EXTRA_CONFIG_LINE, line)
        try {
            ContextCompat.startForegroundService(this, service)
        } catch (e: Exception) {
            BridgeState.log("Could not start config service: ${e.message}")
        }
    }

    private fun startBridge() {
        val url = urlInput.text.toString().trim().trimEnd('/')
        val interval = intervalInput.text.toString().toDoubleOrNull()?.coerceAtLeast(1.0) ?: 2.0
        if (url.isBlank()) {
            BridgeState.log("Set OpenCode URL.")
            return
        }
        if (!url.startsWith("http://")) {
            BridgeState.log("OpenCode URL must start with http://")
            return
        }
        savePrefs()
        val service = Intent(this, BridgeService::class.java)
            .setAction(BridgeService.ACTION_START)
        try {
            ContextCompat.startForegroundService(this, service)
            BridgeState.running.value = true
            BridgeState.log("Starting bridge -> $url (interval ${interval}s)")
        } catch (e: Exception) {
            BridgeState.log("Could not start bridge service: ${e.message}")
        }
    }

    private fun stopBridge() {
        val service = Intent(this, BridgeService::class.java)
            .setAction(BridgeService.ACTION_STOP)
        try {
            startService(service)
            BridgeState.running.value = false
        } catch (e: Exception) {
            BridgeState.log("Could not stop bridge service: ${e.message}")
        }
    }

    private fun renderAiAnswer() {
        val q = BridgeState.aiQuestion.value
        val a = BridgeState.aiAnswer.value
        aiAnswerView.text = when {
            q.isBlank() && a.isBlank() -> ""
            a.isBlank() -> "You: $q"
            else -> "You: $q\n\nAI: $a"
        }
    }

    private fun startVoiceAsk() {
        val intent = Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH).apply {
            putExtra(
                RecognizerIntent.EXTRA_LANGUAGE_MODEL,
                RecognizerIntent.LANGUAGE_MODEL_FREE_FORM
            )
            putExtra(RecognizerIntent.EXTRA_PROMPT, "Ask AI Bot...")
            putExtra(RecognizerIntent.EXTRA_LANGUAGE, java.util.Locale.getDefault().toLanguageTag())
        }
        try {
            speechLauncher.launch(intent)
        } catch (e: ActivityNotFoundException) {
            BridgeState.log("Voice input unavailable on this phone.")
            Toast.makeText(this, "Voice input unavailable", Toast.LENGTH_SHORT).show()
        } catch (e: Exception) {
            BridgeState.log("Voice input error: ${e.message}")
        }
    }

    private fun askAi(rawQuestion: String) {
        val question = rawQuestion.trim()
        if (question.isBlank()) {
            BridgeState.log("AI: type a question first.")
            return
        }
        if (aiKeyInput.text.toString().trim().isBlank()) {
            BridgeState.log("AI: set the OpenCode Go API key first.")
            Toast.makeText(this, "Set OpenCode Go API key", Toast.LENGTH_SHORT).show()
            return
        }
        savePrefs()
        lastAutoAsked = question
        BridgeState.aiQuestion.value = question
        BridgeState.aiAnswer.value = "Thinking..."
        val service = Intent(this, BridgeService::class.java)
            .setAction(BridgeService.ACTION_ASK_AI)
            .putExtra(BridgeService.EXTRA_AI_QUESTION, question)
        try {
            ContextCompat.startForegroundService(this, service)
        } catch (e: Exception) {
            BridgeState.aiAnswer.value = "Error: ${e.message}"
            BridgeState.log("Could not start AI request: ${e.message}")
        }
    }

    private fun requestBatteryExemption() {
        val pm = getSystemService(PowerManager::class.java)
        if (pm?.isIgnoringBatteryOptimizations(packageName) == true) {
            Toast.makeText(this, "Battery optimization is already off for this app.", Toast.LENGTH_SHORT).show()
            return
        }
        try {
            startActivity(
                Intent(
                    Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS,
                    Uri.parse("package:$packageName")
                )
            )
        } catch (_: Exception) {
            try {
                startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS))
            } catch (_: Exception) {
                Toast.makeText(this, "Open battery settings and allow unrestricted background use.", Toast.LENGTH_LONG).show()
            }
        }
    }
}
