package com.ultron.bridge

import android.content.Context
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import kotlin.concurrent.thread

/**
 * One-tap linking. Ultron shows a pairing code (on the 480x480 panel) and a
 * relay URL; the user enters them once. The app registers with the relay,
 * receives a token, stores it, reports what Android can do, and marks itself
 * linked — after which Ultron is automatically authorized. No token copying.
 */
object Pairing {

    fun link(ctx: Context, relay: String, code: String, cb: (Boolean, String) -> Unit) = thread {
        UltronConfig.setRelay(ctx, relay)
        try {
            val body = JSONObject().apply {
                put("code", code)
                put("device_id", UltronConfig.deviceId(ctx))
                put("platform", "android")
                put("capabilities", capabilities())
            }.toString()

            val conn = (URL("${UltronConfig.relay(ctx)}/pair").openConnection() as HttpURLConnection).apply {
                requestMethod = "POST"
                setRequestProperty("Content-Type", "application/json")
                doOutput = true
                outputStream.use { it.write(body.toByteArray()) }
            }
            val ok = conn.responseCode == 200
            val resp = (if (ok) conn.inputStream else conn.errorStream)
                ?.bufferedReader()?.readText() ?: ""
            conn.disconnect()

            if (ok) {
                val token = JSONObject(resp).optString("token")
                if (token.isNotEmpty()) {
                    UltronConfig.saveLink(ctx, token)
                    cb(true, "Linked to Ultron ✓")
                    return@thread
                }
            }
            cb(false, "Pairing failed — check the code")
        } catch (e: Exception) {
            Log.e("UltronPairing", "link", e)
            cb(false, "Network error: ${e.message}")
        }
    }

    // Android can do more than iOS: silent SMS, hands-free WhatsApp via
    // accessibility, and inbound message relay via the notification listener.
    private fun capabilities(): JSONObject = JSONObject().apply {
        put("push", false)
        put("send", JSONArray(listOf("whatsapp", "instagram", "sms")))
        put("call", JSONArray(listOf("cellular", "whatsapp")))
        put("inbound_relay", true)                 // notification listener
        put("mechanism", "foreground_service")
    }
}
