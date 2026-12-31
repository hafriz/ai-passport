package com.folotoy.aipassportbridge

import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import org.json.JSONArray
import org.json.JSONObject
import java.util.concurrent.TimeUnit

/** OpenCode Go OpenAI-compatible Chat Completions client. */
class OpenCodeGoClient(
    private val apiKey: String,
    private val model: String,
) {
    private val http = OkHttpClient.Builder()
        .connectTimeout(15, TimeUnit.SECONDS)
        .readTimeout(90, TimeUnit.SECONDS)
        .callTimeout(100, TimeUnit.SECONDS)
        .build()

    fun ask(question: String): String {
        val payload = JSONObject().apply {
            put("model", model)
            put("messages", JSONArray().apply {
                put(JSONObject().apply {
                    put("role", "system")
                    put(
                        "content",
                        "You are a concise helpful assistant on a tiny badge screen. " +
                            "Reply in plain ASCII text only, no markdown, no emojis, " +
                            "at most 180 words."
                    )
                })
                put(JSONObject().apply {
                    put("role", "user")
                    put("content", question)
                })
            })
            put("max_tokens", 450)
            put("temperature", 0.7)
        }
        val request = Request.Builder()
            .url(ENDPOINT)
            .header("Authorization", "Bearer $apiKey")
            .header("Content-Type", "application/json")
            .header("Accept", "application/json")
            .post(payload.toString().toRequestBody(JSON))
            .build()

        http.newCall(request).execute().use { response ->
            val body = response.body?.string().orEmpty()
            if (!response.isSuccessful) {
                val detail = try {
                    JSONObject(body).optJSONObject("error")?.optString("message")
                        ?.takeIf { it.isNotBlank() }
                } catch (_: Exception) {
                    null
                }
                throw RuntimeException(
                    "OpenCode Go HTTP ${response.code}: " +
                        (detail ?: body.take(140).ifBlank { response.message })
                )
            }
            val root = JSONObject(body)
            val choice = root.optJSONArray("choices")?.optJSONObject(0)
            val message = choice?.optJSONObject("message")
            val content = message?.optString("content")?.trim().orEmpty()
            if (content.isNotBlank()) return content
            val reasoning = message?.optString("reasoning_content")?.trim().orEmpty()
            if (reasoning.isNotBlank()) return reasoning.take(900)
            throw RuntimeException("OpenCode Go returned an empty answer")
        }
    }

    companion object {
        const val DEFAULT_MODEL = "deepseek-v4.1-flash"
        private const val ENDPOINT =
            "https://opencode.ai/inference/go/openai/v1/chat/completions"
        private val JSON = "application/json; charset=utf-8".toMediaType()
    }
}
