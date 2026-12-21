package com.folotoy.aipassportbridge

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import androidx.core.content.ContextCompat

/** Restarts the bridge foreground service after reboot or app update if it was running. */
class BootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent?) {
        val action = intent?.action ?: return
        if (action != Intent.ACTION_BOOT_COMPLETED && action != Intent.ACTION_MY_PACKAGE_REPLACED) {
            return
        }
        val prefs = context.getSharedPreferences("bridge", Context.MODE_PRIVATE)
        if (!prefs.getBoolean("bridge_running", false)) return
        try {
            val service = Intent(context, BridgeService::class.java)
                .setAction(BridgeService.ACTION_START)
            ContextCompat.startForegroundService(context, service)
        } catch (_: Exception) {
        }
    }
}
