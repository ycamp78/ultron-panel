package com.altheon.bridge

import android.content.Context
import android.net.wifi.WifiManager
import android.util.Log
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import kotlin.concurrent.thread

/**
 * Share a Wi-Fi network with Altheon — WITH THE USER'S CONSENT.
 *
 * Android does not let an app read saved Wi-Fi passwords (that needs root/system
 * privileges), so we never scrape them. The user picks a network and supplies
 * the password once (or scans the phone's own "Share Wi-Fi" QR, which encodes
 * `WIFI:S:<ssid>;T:<auth>;P:<pass>;;`). We can auto-fill the SSID of the network
 * the phone is on. The shared network is sent to the relay; Altheon saves it and
 * auto-joins next time.
 */
object WifiShare {

    /** The SSID the phone is currently on (needs location permission). */
    fun currentSsid(ctx: Context): String {
        return try {
            val wm = ctx.applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager
            @Suppress("DEPRECATION")
            wm.connectionInfo.ssid?.trim('"')?.takeIf { it != "<unknown ssid>" } ?: ""
        } catch (e: Exception) { "" }
    }

    /** Parse a WIFI: QR payload (from the system "Share" QR) into ssid/pass. */
    fun parseWifiQr(payload: String): Pair<String, String>? {
        if (!payload.startsWith("WIFI:")) return null
        fun field(tag: String) = Regex("$tag:([^;]*)").find(payload)?.groupValues?.get(1)
        val ssid = field("S") ?: return null
        return ssid to (field("P") ?: "")
    }

    fun share(ctx: Context, ssid: String, pass: String, cb: (Boolean) -> Unit) = thread {
        try {
            val body = JSONObject().put("ssid", ssid).put("pass", pass).toString()
            val conn = (URL("${AltheonConfig.relay(ctx)}/wifi").openConnection() as HttpURLConnection).apply {
                requestMethod = "POST"
                setRequestProperty("Authorization", AltheonConfig.authHeader(ctx))
                setRequestProperty("Content-Type", "application/json")
                doOutput = true
                outputStream.use { it.write(body.toByteArray()) }
            }
            val ok = conn.responseCode == 200
            conn.disconnect()
            if (ok) {
                // Cache the password locally so future auto-beacons for this SSID
                // can include it without asking the user again.
                NetworkMonitor.recordSharedNetwork(ctx, ssid, pass)
                Log.i("AltheonWifi", "cached '$ssid' for auto-beacons")
            }
            cb(ok)
        } catch (e: Exception) { Log.e("AltheonWifi", "share", e); cb(false) }
    }
}
