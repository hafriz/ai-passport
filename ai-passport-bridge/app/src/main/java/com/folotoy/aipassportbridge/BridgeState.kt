package com.folotoy.aipassportbridge

import kotlinx.coroutines.flow.MutableStateFlow

/** Shared, process-wide bridge UI state updated by [BridgeService]. */
object BridgeState {
    val running = MutableStateFlow(false)
    val savingConfig = MutableStateFlow(false)
    val status = MutableStateFlow("Stopped")
    val logs = MutableStateFlow<List<String>>(emptyList())
    val aiBusy = MutableStateFlow(false)
    val aiQuestion = MutableStateFlow("")
    val aiAnswer = MutableStateFlow("")

    @Synchronized
    fun log(message: String) {
        val ts = java.text.SimpleDateFormat("HH:mm:ss", java.util.Locale.US)
            .format(java.util.Date())
        logs.value = (listOf("[$ts] $message") + logs.value).take(120)
    }
}
