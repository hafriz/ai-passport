package com.folotoy.aipassportbridge

import okhttp3.Credentials
import okhttp3.OkHttpClient
import okhttp3.Request
import org.json.JSONArray
import org.json.JSONObject
import java.net.Socket
import java.util.concurrent.TimeUnit

data class Snapshot(
    val seq: Int,
    val overall: Int,
    val total: Int,
    val json: JSONObject
)

object SnapshotBuilder {
    private const val V = 1
    private const val MAX_LINE = 3072

    fun encode(snapshot: Snapshot): String {
        val line = snapshot.json.toString()
        val bytes = (line + "\n").toByteArray(Charsets.UTF_8)
        require(bytes.size <= MAX_LINE) { "snapshot too large: ${bytes.size}" }
        return line
    }
}

class OpenCodeClient(baseUrl: String, password: String) {
    private val base = baseUrl.trimEnd('/')
    private val auth = Credentials.basic("opencode", password)
    private val http = OkHttpClient.Builder()
        .callTimeout(8, TimeUnit.SECONDS)
        .build()

    fun collect(seq: Int, host: String, uptime: UptimeResult? = null): Snapshot {
        val sessions = getArray("/session")
        val statuses = getObjectOrEmpty("/session/status")
        val permissions = getArrayOrEmpty("/permission")
        val questions = getArrayOrEmpty("/question")

        val sessionList = mutableListOf<JSONObject>()
        for (i in 0 until sessions.length()) sessionList += sessions.optJSONObject(i) ?: continue
        sessionList.sortByDescending { updated(it) }
        val top = sessionList.take(3)

        var busy = 0
        var totalTokens = 0
        val sessionEntries = JSONArray()
        for (s in sessionList) {
            val id = s.optString("id")
            val state = statusCode(statuses.opt(id))
            if (state == 1 || state == 2) busy++
        }
        for (s in top) {
            val id = s.optString("id")
            val detail = detailFor(id, s)
            totalTokens += detail.tokens
            val state = statusCode(statuses.opt(id))
            val upd = updated(s)
            val age = if (upd > 0) ((System.currentTimeMillis() / 1000) - upd).coerceAtLeast(0) else 0
            sessionEntries.put(JSONObject().apply {
                put("id", sanitize(id, 27))
                put("title", sanitize(s.optString("title").ifBlank { s.optString("slug").ifBlank { id } }, 39))
                put("agent", sanitize(detail.agent, 15))
                put("model", sanitize(detail.model, 23))
                put("tool", sanitize(detail.tool, 15))
                put("tokens", detail.tokens)
                put("updated", upd)
                put("age", age)
                put("state", state)
            })
        }
        // total tokens across all sessions (best effort)
        var allTokens = 0
        for (s in sessionList) { allTokens += detailFor(s.optString("id"), s).tokens }
        if (allTokens == 0) allTokens = totalTokens

        val prompts = JSONArray()
        if (uptime != null && uptime.down) {
            prompts.put(JSONObject().apply {
                put("id", "uptime")
                put("session_id", sanitize(uptime.monitorId, 27))
                put("title", sanitize("UPTIME DOWN: ${uptime.monitorName}", 47))
                put("kind", 2)
            })
        }
        for (i in 0 until permissions.length()) {
            if (prompts.length() >= 3) break
            val p = permissions.optJSONObject(i) ?: continue
            val patterns = p.optJSONArray("patterns")
            val first = if (patterns != null && patterns.length() > 0) patterns.optString(0) else ""
            val title = (p.optString("permission", "permission") + " " + first).trim()
            prompts.put(JSONObject().apply {
                put("id", sanitize(p.optString("id", "per$i"), 27))
                put("session_id", sanitize(p.optString("sessionID"), 27))
                put("title", sanitize(title.ifBlank { "Permission request" }, 47))
                put("kind", 0)
            })
        }
        for (i in 0 until questions.length()) {
            if (prompts.length() >= 3) break
            val q = questions.optJSONObject(i) ?: continue
            val qs = q.optJSONArray("questions")
            val first = qs?.optJSONObject(0)
            val title = first?.optString("question")?.ifBlank { first.optString("header") } ?: "Question"
            prompts.put(JSONObject().apply {
                put("id", sanitize(q.optString("id", "que$i"), 27))
                put("session_id", sanitize(q.optString("sessionID"), 27))
                put("title", sanitize(title.ifBlank { "Question" }, 47))
                put("kind", 1)
            })
        }

        val overall = when {
            prompts.length() > 0 -> 3
            busy > 0 -> 2
            else -> 1
        }

        val root = JSONObject().apply {
            put("type", "snapshot")
            put("v", 1)
            put("seq", seq)
            put("host", sanitize(host, 23))
            put("oc", "")
            put("time", System.currentTimeMillis() / 1000)
            put("overall", overall)
            put("busy", busy)
            put("idle", (sessionList.size - busy).coerceAtLeast(0))
            put("total", sessionList.size)
            put("tokens", allTokens)
            put("sessions", sessionEntries)
            put("prompts", prompts)
        }
        return Snapshot(seq, overall, sessionList.size, root)
    }

    private data class Detail(val agent: String, val model: String, val tool: String, val tokens: Int)

    private fun detailFor(sessionId: String, session: JSONObject): Detail {
        if (sessionId.isBlank()) return Detail("", "", "", 0)
        val messages = try { getArray("/session/$sessionId/message") } catch (_: Exception) { JSONArray() }
        var agent = ""; var model = ""; var tool = ""; var tokens = 0; var latest = -1L
        for (i in 0 until messages.length()) {
            val item = messages.optJSONObject(i) ?: continue
            val info = item.optJSONObject("info") ?: item
            val role = info.optString("role").ifBlank { info.optString("type") }
            if (role != "assistant") continue
            val timeObj = info.optJSONObject("time")
            val created = ts(timeObj?.opt("completed") ?: timeObj?.opt("created") ?: info.opt("created"))
            if (created >= latest) {
                latest = created
                agent = info.optString("agent").ifBlank { info.optString("mode") }
                model = modelName(info)
                tokens = tokenCount(info.optJSONObject("tokens"))
                tool = ""
                val parts = item.optJSONArray("parts") ?: JSONArray()
                for (j in 0 until parts.length()) {
                    val p = parts.optJSONObject(j) ?: continue
                    val t = p.optString("type")
                    if (t == "tool" || t == "tool-invocation" || t == "tool-call") {
                        val n = p.optString("name").ifBlank { p.optString("tool").ifBlank { p.optString("toolName") } }
                        if (n.isNotBlank()) tool = n
                    }
                }
            }
        }
        if (agent.isBlank()) agent = session.optString("agent")
        if (model.isBlank()) model = modelName(session)
        if (tokens == 0) tokens = tokenCount(session.optJSONObject("tokens"))
        return Detail(agent, model, tool, tokens)
    }

    private fun modelName(obj: JSONObject): String {
        val m = obj.opt("model")
        if (m is JSONObject) return m.optString("id").ifBlank { m.optString("modelID").ifBlank { m.optString("name") } }
        if (m is String) return m
        return obj.optString("modelID").ifBlank { obj.optString("modelId") }
    }

    private fun tokenCount(tokens: JSONObject?): Int {
        if (tokens == null) return 0
        var total = 0
        for (k in listOf("input", "output", "reasoning")) {
            val v = tokens.optInt(k, 0)
            if (v > 0) total += v
        }
        return total
    }

    private fun statusCode(value: Any?): Int {
        val type = when (value) {
            is JSONObject -> value.optString("type")
            is String -> value
            else -> ""
        }
        return when (type) { "busy" -> 1; "retry" -> 2; else -> 0 }
    }

    private fun updated(session: JSONObject): Long {
        val t = session.optJSONObject("time") ?: return 0
        return ts(t.opt("updated") ?: t.opt("created"))
    }

    private fun ts(value: Any?): Long {
        val n = when (value) {
            is Number -> value.toLong()
            is String -> value.toLongOrNull() ?: return 0
            else -> return 0
        }
        if (n <= 0) return 0
        return if (n > 100_000_000_000L) n / 1000 else n
    }

    private fun sanitize(value: String, max: Int): String {
        val out = StringBuilder()
        for (ch in value) {
            val c = if (ch == '\n' || ch == '\r' || ch == '\t') ' ' else if (ch.code in 0x20..0x7E) ch else '?'
            out.append(c)
        }
        return out.toString().trim().take(max)
    }

    private fun getArray(path: String): JSONArray {
        val body = get(path)
        return JSONArray(body)
    }
    private fun getArrayOrEmpty(path: String): JSONArray = try { getArray(path) } catch (_: Exception) { JSONArray() }
    private fun getObjectOrEmpty(path: String): JSONObject = try { JSONObject(get(path)) } catch (_: Exception) { JSONObject() }

    private fun get(path: String): String {
        val req = Request.Builder()
            .url("$base$path")
            .header("Authorization", auth)
            .header("Accept", "application/json")
            .get().build()
        http.newCall(req).execute().use { resp ->
            val body = resp.body?.string() ?: ""
            if (!resp.isSuccessful) throw RuntimeException("HTTP ${resp.code} $path")
            return body
        }
    }
}
