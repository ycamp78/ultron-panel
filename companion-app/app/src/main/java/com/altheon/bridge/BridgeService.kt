package com.altheon.bridge

import android.app.*
import android.content.Intent
import android.net.Uri
import android.os.IBinder
import android.telephony.SmsManager
import android.util.Log
import org.json.JSONObject
import java.net.ServerSocket
import java.net.Socket
import kotlin.concurrent.thread

/**
 * Foreground service with a tiny HTTP server. Altheon (the ESP32) POSTs commands
 * here and the phone carries them out through its real apps.
 *
 * Request:  POST /  { "action":"send|call", "channel":"whatsapp|instagram|cellular|sms",
 *                     "to":"+39...", "text":"..." }
 * Auth:     Authorization: Bearer <TOKEN>
 *
 * NOTE ON PERSONAL ACCOUNTS: Android + WhatsApp don't allow a 3rd-party app to
 * silently send/call on your behalf. We open the right app pre-filled; the
 * optional AltheonAccessibilityService taps the final Send/Call button so the
 * flow is hands-free. This keeps everything inside your own logged-in apps.
 */
class BridgeService : Service() {

    private val port = 8777
    private fun token() = AltheonConfig.token(this)  // set during pairing
    @Volatile private var running = false

    override fun onBind(i: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        startForeground(1, buildNotification())
        if (!running) { running = true; thread { serve() } }
        // Start network monitor if the user has consent enabled.
        // This is idempotent — NetworkMonitor.start() checks if already registered.
        if (NetworkMonitor.isAutoShareEnabled(this)) {
            NetworkMonitor.start(this)
        }
        return START_STICKY
    }

    override fun onDestroy() {
        super.onDestroy()
        NetworkMonitor.stop(this)
    }

    private fun serve() {
        val server = ServerSocket(port)
        Log.i(TAG, "bridge listening on $port")
        while (running) {
            try { handle(server.accept()) } catch (e: Exception) { Log.e(TAG, "accept", e) }
        }
    }

    private fun handle(sock: Socket) = thread {
        sock.use {
            val input = it.getInputStream().bufferedReader()
            val requestLine = input.readLine() ?: return@thread
            var auth = ""; var contentLength = 0; var line: String?
            while (true) {
                line = input.readLine()
                if (line.isNullOrEmpty()) break
                val lower = line.lowercase()
                if (lower.startsWith("authorization:")) auth = line.substringAfter(":").trim()
                if (lower.startsWith("content-length:")) contentLength = line.substringAfter(":").trim().toInt()
            }
            val out = it.getOutputStream().bufferedWriter()
            val expected = token()
            if (expected.isEmpty() || auth != "Bearer $expected") {
                respond(out, 401, "{\"error\":\"unauthorized\"}"); return@thread
            }

            val bodyChars = CharArray(contentLength); if (contentLength > 0) input.read(bodyChars, 0, contentLength)
            val ok = try { dispatch(JSONObject(String(bodyChars))) } catch (e: Exception) { Log.e(TAG,"dispatch",e); false }
            respond(out, if (ok) 200 else 500, if (ok) "{\"ok\":true}" else "{\"ok\":false}")
        }
    }

    private fun respond(out: java.io.BufferedWriter, code: Int, body: String) {
        out.write("HTTP/1.1 $code OK\r\nContent-Type: application/json\r\n")
        out.write("Content-Length: ${body.toByteArray().size}\r\n\r\n$body")
        out.flush()
    }

    /** Carry out one command via the appropriate app. */
    private fun dispatch(req: JSONObject): Boolean {
        val action = req.optString("action", "send")
        val channel = req.optString("channel")
        val to = req.optString("to")
        val text = req.optString("text")
        Log.i(TAG, "dispatch action=$action channel=$channel to=$to")

        return when (channel) {
            "cellular" -> if (action == "call") placeCall(to) else sendSms(to, text)
            "sms"      -> sendSms(to, text)
            "whatsapp" -> openWhatsApp(to, text, call = action == "call")
            "instagram"-> openInstagram(to)
            else -> false
        }
    }

    private fun placeCall(number: String): Boolean {
        val i = Intent(Intent.ACTION_CALL, Uri.parse("tel:$number"))
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        return try { startActivity(i); true } catch (e: SecurityException) { Log.e(TAG,"CALL_PHONE?",e); false }
    }

    private fun sendSms(number: String, text: String): Boolean = try {
        SmsManager.getDefault().sendTextMessage(number, null, text, null, null); true
    } catch (e: Exception) { Log.e(TAG, "sms", e); false }

    private fun openWhatsApp(number: String, text: String, call: Boolean): Boolean {
        // Pre-fill a chat; AltheonAccessibilityService taps Send/Call if enabled.
        val url = "https://api.whatsapp.com/send?phone=${number.removePrefix("+")}" +
                  if (text.isNotEmpty()) "&text=${Uri.encode(text)}" else ""
        val i = Intent(Intent.ACTION_VIEW, Uri.parse(url))
            .setPackage("com.whatsapp").addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        AltheonAccessibilityService.pendingAction = if (call) "call" else "send"
        return try { startActivity(i); true } catch (e: Exception) { Log.e(TAG,"whatsapp",e); false }
    }

    private fun openInstagram(user: String): Boolean {
        val i = Intent(Intent.ACTION_VIEW, Uri.parse("https://ig.me/m/$user"))
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        return try { startActivity(i); true } catch (e: Exception) { Log.e(TAG,"instagram",e); false }
    }

    private fun buildNotification(): Notification {
        val chan = "altheon_bridge"
        (getSystemService(NotificationManager::class.java)).createNotificationChannel(
            NotificationChannel(chan, "Altheon Bridge", NotificationManager.IMPORTANCE_LOW))
        return Notification.Builder(this, chan)
            .setContentTitle("Altheon Bridge active")
            .setContentText("Listening for Altheon on port $port")
            .setSmallIcon(android.R.drawable.ic_menu_call).build()
    }

    override fun onDestroy() { running = false; super.onDestroy() }

    companion object { const val TAG = "AltheonBridge" }
}
