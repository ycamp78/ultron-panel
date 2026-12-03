package com.altheon.bridge

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.net.wifi.WifiManager
import android.util.Log
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import kotlin.concurrent.thread

/**
 * NetworkMonitor — consent-based automatic network following for Altheon.
 *
 * WHAT IT DOES
 * ───────────────────────────────────────────────────────────────────
 * When the user has enabled "Auto-share with Altheon" (a single toggle in the
 * companion app settings) this class watches for Wi-Fi network changes.
 * Every time the phone connects to a Wi-Fi network it sends a /beacon POST
 * to the relay so Altheon can decide whether to switch too.
 *
 * When the phone loses Wi-Fi and falls back to mobile data (cellular hotspot
 * or just roaming), it sends a HOTSPOT beacon so Altheon knows it should
 * connect to the phone's hotspot if that's already a saved network, or stay
 * on whatever local Wi-Fi it has if that's better.
 *
 * WHAT IT DOES NOT DO
 * ───────────────────────────────────────────────────────────────────
 * • It does NOT read saved Wi-Fi passwords. Android prohibits this for
 *   non-system, non-root apps. The pass field is only populated when the
 *   user has previously shared that specific network via WifiShare.kt.
 * • It does NOT beacon without consent. The toggle is opt-in and off by
 *   default. The user can disable it at any time.
 * • It does NOT transmit any other network data (no scanning, no neighbour
 *   lists, nothing beyond the SSID the phone is actively connected to).
 *
 * CONSENT MODEL
 * ───────────────────────────────────────────────────────────────────
 * The user enables "Auto-share with Altheon" once → standing consent for all
 * future network changes on this phone. Each beacon is the automatic result
 * of that standing consent. No per-network confirmation is shown (the user
 * already agreed to this behaviour when they flipped the switch).
 *
 * If the target network's password is NOT already known to Altheon (e.g. a
 * new network), Altheon will store the SSID but won't be able to join it
 * because the pass will be blank. In that case the companion app shows a
 * one-time notification: "Altheon saw you're on <SSID> — tap to share the
 * password." This is handled in MainActivity.showSharePrompt().
 *
 * PERMISSIONS REQUIRED
 * ───────────────────────────────────────────────────────────────────
 * ACCESS_FINE_LOCATION  — required by Android to read the current SSID
 * ACCESS_WIFI_STATE     — to get connection info
 * CHANGE_NETWORK_STATE  — not needed; we don't modify anything
 * (These are already declared in AndroidManifest.xml.)
 */
object NetworkMonitor {

    private const val TAG = "AltheonNetMonitor"
    private const val PREF_AUTO_SHARE = "auto_share_enabled"
    private const val PREF_SHARED_NETS = "shared_nets_json"  // JSON map ssid→pass

    // Priority values must match firmware constants in altheon_net.h
    private const val PRIO_HOME     = 100
    private const val PRIO_KNOWN    =  50
    private const val PRIO_HOTSPOT  =  10

    @Volatile private var registered = false
    @Volatile private var lastSsid   = ""

    // ── Consent toggle ────────────────────────────────────────────────────────

    fun isAutoShareEnabled(ctx: Context): Boolean =
        ctx.getSharedPreferences("altheon", Context.MODE_PRIVATE)
            .getBoolean(PREF_AUTO_SHARE, false)

    fun setAutoShare(ctx: Context, enabled: Boolean) {
        ctx.getSharedPreferences("altheon", Context.MODE_PRIVATE)
            .edit().putBoolean(PREF_AUTO_SHARE, enabled).apply()
        if (enabled) start(ctx) else stop(ctx)
        Log.i(TAG, "auto-share ${if (enabled) "ENABLED" else "DISABLED"} by user")
    }

    // ── Shared-networks cache (ssid → pass) ───────────────────────────────────
    // This is populated by WifiShare.kt when the user manually shares a network.
    // We use it to fill in the pass field on subsequent beacons for the same net.

    private fun savedPass(ctx: Context, ssid: String): String {
        val prefs = ctx.getSharedPreferences("altheon", Context.MODE_PRIVATE)
        val raw = prefs.getString(PREF_SHARED_NETS, "{}") ?: "{}"
        return try { JSONObject(raw).optString(ssid, "") } catch (e: Exception) { "" }
    }

    fun recordSharedNetwork(ctx: Context, ssid: String, pass: String) {
        val prefs = ctx.getSharedPreferences("altheon", Context.MODE_PRIVATE)
        val raw   = prefs.getString(PREF_SHARED_NETS, "{}") ?: "{}"
        val map   = try { JSONObject(raw) } catch (e: Exception) { JSONObject() }
        map.put(ssid, pass)
        prefs.edit().putString(PREF_SHARED_NETS, map.toString()).apply()
    }

    // ── ConnectivityManager callback ──────────────────────────────────────────

    private val callback = object : ConnectivityManager.NetworkCallback() {

        override fun onCapabilitiesChanged(network: Network, caps: NetworkCapabilities) {
            // We only care when the validated (internet-reachable) transport changes.
            if (!caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)) return
            if (!caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)) return
            // Retrieve the application context stored in a companion object (set at start()).
            val ctx = appCtx ?: return
            if (!isAutoShareEnabled(ctx)) return

            if (caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) {
                val ssid = currentSsid(ctx)
                if (ssid.isBlank() || ssid == lastSsid) return
                lastSsid = ssid
                val pass = savedPass(ctx, ssid)
                val priority = PRIO_KNOWN   // could later promote to PRIO_HOME for the home SSID
                Log.i(TAG, "Wi-Fi changed → '$ssid' (prio=$priority) — beaconing")
                sendBeacon(ctx, ssid, pass, priority)

                // If we don't have a password cached, prompt the user once.
                if (pass.isBlank()) {
                    Log.i(TAG, "No saved pass for '$ssid' — will prompt user")
                    MainActivity.showSharePrompt(ctx, ssid)
                }
            } else if (caps.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR)) {
                // Phone fell back to cellular (hotspot) — tell Altheon
                if (lastSsid == "__cellular__") return
                lastSsid = "__cellular__"
                Log.i(TAG, "Fell back to cellular — sending HOTSPOT beacon")
                // Hotspot SSID: Android doesn't expose the hotspot SSID to other apps.
                // We send a synthetic marker; the firmware deprioritises anything named like this.
                val ctx2 = appCtx ?: return
                sendBeacon(ctx2, "__phone_hotspot__", "", PRIO_HOTSPOT)
            }
        }

        override fun onLost(network: Network) {
            // No beacon on loss — Altheon stays connected to whatever it has.
            lastSsid = ""
        }
    }

    private var appCtx: Context? = null

    fun start(ctx: Context) {
        if (registered) return
        appCtx = ctx.applicationContext
        val cm = ctx.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        val req = NetworkRequest.Builder()
            .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
            .build()
        cm.registerNetworkCallback(req, callback)
        registered = true
        Log.i(TAG, "NetworkMonitor started")

        // Fire immediately with the current network state
        val ssid = currentSsid(ctx)
        if (ssid.isNotBlank()) {
            lastSsid = ssid
            sendBeacon(ctx, ssid, savedPass(ctx, ssid), PRIO_KNOWN)
        }
    }

    fun stop(ctx: Context) {
        if (!registered) return
        val cm = ctx.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        try { cm.unregisterNetworkCallback(callback) } catch (e: Exception) { /* already gone */ }
        registered = false
        appCtx = null
        Log.i(TAG, "NetworkMonitor stopped")
    }

    // ── Helpers ───────────────────────────────────────────────────────────────

    private fun currentSsid(ctx: Context): String {
        return try {
            val wm = ctx.applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager
            @Suppress("DEPRECATION")
            wm.connectionInfo.ssid?.trim('"')?.takeIf { it != "<unknown ssid>" } ?: ""
        } catch (e: Exception) { "" }
    }

    /**
     * POST /beacon to the relay.
     * Runs on a background thread — never blocks the UI.
     *
     * Body: { "ssid": "...", "pass": "...", "priority": 50 }
     *
     * The relay forwards this as {"type":"network_beacon",...} to the device.
     * The device firmware then decides whether to switch (hysteresis logic in
     * altheon_net_on_beacon).
     */
    private fun sendBeacon(ctx: Context, ssid: String, pass: String, priority: Int) = thread {
        try {
            val body = JSONObject()
                .put("ssid", ssid)
                .put("pass", pass)
                .put("priority", priority)
                .toString()

            val conn = (URL("${AltheonConfig.relay(ctx)}/beacon").openConnection()
                    as HttpURLConnection).apply {
                requestMethod = "POST"
                setRequestProperty("Authorization", AltheonConfig.authHeader(ctx))
                setRequestProperty("Content-Type", "application/json")
                connectTimeout = 8_000
                readTimeout    = 8_000
                doOutput = true
                outputStream.use { it.write(body.toByteArray()) }
            }
            val code = conn.responseCode
            conn.disconnect()
            Log.i(TAG, "beacon '$ssid' prio=$priority → HTTP $code")
        } catch (e: Exception) {
            Log.w(TAG, "beacon failed: ${e.message}")
            // Non-fatal — the device will just stay on its current network.
        }
    }
}
