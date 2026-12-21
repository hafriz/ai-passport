package com.folotoy.aipassportbridge

import okhttp3.OkHttpClient
import okhttp3.Request
import org.json.JSONObject
import java.net.URLEncoder
import java.util.concurrent.TimeUnit

data class UptimeResult(
    val monitorId: String,
    val monitorName: String,
    val status: Int,
    val message: String,
    val pingMs: Double?,
    val uptime24: Double?,
) {
    val down: Boolean get() = status == 0
    val up: Boolean get() = status == 1
    val label: String
        get() = when (status) {
            0 -> "DOWN"
            1 -> "UP"
            2 -> "PENDING"
            3 -> "MAINTENANCE"
            else -> "UNKNOWN"
        }
}

/** Reads a specific monitor from a published Uptime Kuma status page. */
class UptimeKumaClient(
    baseUrl: String,
    private val slug: String,
    private val monitorQuery: String,
    private val token: String,
) {
    private val base = baseUrl.trim().trimEnd('/')
    private val http = OkHttpClient.Builder()
        .callTimeout(10, TimeUnit.SECONDS)
        .build()

    fun fetch(): UptimeResult {
        val encodedSlug = URLEncoder.encode(slug.trim(), "UTF-8")
        val page = getJson("$base/api/status-page/$encodedSlug")
        val monitor = findMonitor(page, monitorQuery.trim())
            ?: throw RuntimeException("Uptime Kuma monitor not found: $monitorQuery")
        val monitorId = monitor.optInt("id").toString()
        val monitorName = monitor.optString("name", "Monitor $monitorId")

        val heartbeat = getJson("$base/api/status-page/heartbeat/$encodedSlug")
        val beats = heartbeat.optJSONObject("heartbeatList")?.optJSONArray(monitorId)
        val latest = if (beats != null && beats.length() > 0) {
            beats.optJSONObject(beats.length() - 1)
        } else {
            null
        }
        val status = latest?.optInt("status", -1) ?: -1
        val message = latest?.optString("msg", "") ?: ""
        val ping = (latest?.opt("ping") as? Number)?.toDouble()
        val uptime24 = heartbeat.optJSONObject("uptimeList")
            ?.optDouble("${monitorId}_24", -1.0)
            ?.takeIf { it >= 0.0 }
        return UptimeResult(monitorId, monitorName, status, message, ping, uptime24)
    }

    private fun findMonitor(page: JSONObject, query: String): JSONObject? {
        val groups = page.optJSONArray("publicGroupList") ?: return null
        val candidates = mutableListOf<JSONObject>()
        for (i in 0 until groups.length()) {
            val group = groups.optJSONObject(i) ?: continue
            val list = group.optJSONArray("monitorList") ?: continue
            for (j in 0 until list.length()) {
                list.optJSONObject(j)?.let { candidates += it }
            }
        }
        if (candidates.isEmpty()) return null
        if (query.isEmpty()) return candidates.first()
        query.toIntOrNull()?.let { id ->
            candidates.firstOrNull { it.optInt("id") == id }?.let { return it }
        }
        return candidates.firstOrNull { it.optString("name").equals(query, ignoreCase = true) }
            ?: candidates.firstOrNull { it.optString("name").contains(query, ignoreCase = true) }
            ?: candidates.firstOrNull { it.optInt("id").toString() == query }
    }

    private fun getJson(url: String): JSONObject {
        val builder = Request.Builder()
            .url(url)
            .header("Accept", "application/json")
            .get()
        if (token.isNotBlank()) {
            builder.header("Authorization", "Bearer ${token.trim()}")
        }
        http.newCall(builder.build()).execute().use { response ->
            val body = response.body?.string() ?: ""
            if (!response.isSuccessful) {
                throw RuntimeException("HTTP ${response.code} $url")
            }
            return JSONObject(body)
        }
    }
}
