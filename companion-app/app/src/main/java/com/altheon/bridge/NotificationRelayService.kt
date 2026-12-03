package com.altheon.bridge

import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification
import android.util.Log
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import kotlin.concurrent.thread

/**
 * Relays incoming message notifications (WhatsApp, Instagram, SMS, ...) back to
 * Altheon so it can read them aloud or act on them. The user must grant
 * notification access: Settings > Notifications > Notification access.
 *
 * Set ALTHEON_INGEST_URL to your Altheon backend / the ESP32's ingest endpoint.
 */
class NotificationRelayService : NotificationListenerService() {

    override fun onNotificationPosted(sbn: StatusBarNotification?) {
        sbn ?: return
        val pkg = sbn.packageName ?: return
        val channel = when {
            pkg.contains("whatsapp") -> "whatsapp"
            pkg.contains("instagram") -> "instagram"
            pkg.contains("mms") || pkg.contains("messaging") -> "sms"
            else -> return  // ignore everything else
        }
        val extras = sbn.notification.extras
        val from = extras.getCharSequence("android.title")?.toString() ?: ""
        val text = extras.getCharSequence("android.text")?.toString() ?: ""
        if (text.isBlank()) return

        val body = JSONObject().apply {
            put("channel", channel); put("from", from); put("text", text)
        }.toString()
        post(body)
    }

    private fun post(body: String) = thread {
        if (!AltheonConfig.isLinked(this)) return@thread
        try {
            (URL(AltheonConfig.ingestUrl(this)).openConnection() as HttpURLConnection).apply {
                requestMethod = "POST"
                setRequestProperty("Authorization", AltheonConfig.authHeader(this@NotificationRelayService))
                setRequestProperty("Content-Type", "application/json")
                doOutput = true
                outputStream.use { it.write(body.toByteArray()) }
                Log.i("AltheonRelay", "relayed ($responseCode)")
                disconnect()
            }
        } catch (e: Exception) { Log.e("AltheonRelay", "relay", e) }
    }
}
