package com.altheon.bridge

import android.Manifest
import android.app.Activity
import android.content.Intent
import android.os.Bundle
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.core.app.ActivityCompat

/** Minimal UI: link to Altheon (one tap), request permissions, start the bridge,
 *  and link to the two system screens that can't be granted programmatically
 *  (notification access + accessibility). */
class MainActivity : Activity() {

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val root = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setPadding(40,80,40,40) }

        root.addView(TextView(this).apply { text = "Altheon Bridge"; textSize = 24f })

        ActivityCompat.requestPermissions(this, arrayOf(
            Manifest.permission.CALL_PHONE, Manifest.permission.SEND_SMS,
            Manifest.permission.READ_CONTACTS, Manifest.permission.POST_NOTIFICATIONS), 1)

        // --- One-tap linking. Altheon shows the relay URL + pairing code. ---
        val status = TextView(this).apply {
            text = if (AltheonConfig.isLinked(this@MainActivity)) "Altheon has access ✓" else "Not linked"
        }
        val relay = EditText(this).apply { hint = "Relay URL (shown on Altheon)"; setText(AltheonConfig.relay(this@MainActivity)) }
        val code = EditText(this).apply { hint = "Pairing code" }
        root.addView(TextView(this).apply { text = "Link this phone to Altheon"; textSize = 16f })
        root.addView(relay); root.addView(code)
        root.addView(Button(this).apply {
            text = "Grant access to Altheon"
            setOnClickListener {
                Pairing.link(this@MainActivity, relay.text.toString(), code.text.toString()) { ok, msg ->
                    runOnUiThread {
                        status.text = msg
                        Toast.makeText(this@MainActivity, msg, Toast.LENGTH_LONG).show()
                        if (ok) startForegroundService(Intent(this@MainActivity, BridgeService::class.java))
                    }
                }
            }
        })
        root.addView(status)

        // --- Share a Wi-Fi network with Altheon (you provide the password). ---
        root.addView(TextView(this).apply { text = "Share Wi-Fi with Altheon"; textSize = 16f })
        val wSsid = EditText(this).apply { hint = "Network name"; setText(WifiShare.currentSsid(this@MainActivity)) }
        val wPass = EditText(this).apply { hint = "Wi-Fi password" }
        root.addView(wSsid); root.addView(wPass)
        root.addView(TextView(this).apply {
            text = "Android can't read saved passwords — enter it once, or scan the phone's own ‘Share Wi-Fi’ QR."
            textSize = 11f
        })
        root.addView(Button(this).apply {
            text = "Share this Wi-Fi to Altheon"
            setOnClickListener {
                WifiShare.share(this@MainActivity, wSsid.text.toString(), wPass.text.toString()) { ok ->
                    runOnUiThread { Toast.makeText(this@MainActivity,
                        if (ok) "Shared — Altheon will remember it" else "Failed", Toast.LENGTH_LONG).show() }
                }
            }
        })

        // --- Auto-switch: follow-the-phone consent toggle --------------------
        // When ON, the companion app sends a /beacon to the relay every time
        // the phone's Wi-Fi network changes. Altheon switches to that network
        // automatically (hysteresis prevents flapping).
        root.addView(TextView(this).apply {
            text = "Auto-follow: Altheon switches network when your phone does"
            textSize = 14f
        })
        val autoSwitch = android.widget.Switch(this).apply {
            text = "Auto-share network with Altheon"
            isChecked = NetworkMonitor.isAutoShareEnabled(this@MainActivity)
            setOnCheckedChangeListener { _, checked ->
                NetworkMonitor.setAutoShare(this@MainActivity, checked)
                Toast.makeText(this@MainActivity,
                    if (checked) "Auto-follow ON — Altheon will follow your phone"
                    else "Auto-follow OFF",
                    Toast.LENGTH_SHORT).show()
                // Also record the current Wi-Fi password while we're here, so the
                // first beacon has something useful to send.
                if (checked) {
                    val ssid = WifiShare.currentSsid(this@MainActivity)
                    if (ssid.isNotBlank() && wPass.text.toString().isNotBlank()) {
                        NetworkMonitor.recordSharedNetwork(
                            this@MainActivity, ssid, wPass.text.toString())
                    }
                }
            }
        }
        root.addView(autoSwitch)

        root.addView(Button(this).apply {
            text = "Start bridge"
            setOnClickListener { startForegroundService(Intent(this@MainActivity, BridgeService::class.java)) }
        })
        root.addView(Button(this).apply {
            text = "Grant notification access"
            setOnClickListener { startActivity(Intent("android.settings.ACTION_NOTIFICATION_LISTENER_SETTINGS")) }
        })
        root.addView(Button(this).apply {
            text = "Enable accessibility (hands-free WhatsApp)"
            setOnClickListener { startActivity(Intent(android.provider.Settings.ACTION_ACCESSIBILITY_SETTINGS)) }
        })
        setContentView(root)
    }

    companion object {
        /**
         * Called by NetworkMonitor when it detects the phone is on a network
         * whose password Altheon doesn't have yet. Shows a persistent notification
         * the user can tap to open the app and enter the password once.
         */
        fun showSharePrompt(ctx: Context, ssid: String) {
            val nm = ctx.getSystemService(Context.NOTIFICATION_SERVICE) as android.app.NotificationManager
            val channelId = "altheon_wifi"
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.O) {
                nm.createNotificationChannel(
                    android.app.NotificationChannel(channelId, "Altheon Wi-Fi",
                        android.app.NotificationManager.IMPORTANCE_DEFAULT))
            }
            val intent  = Intent(ctx, MainActivity::class.java).apply { flags = Intent.FLAG_ACTIVITY_NEW_TASK }
            val pending = android.app.PendingIntent.getActivity(ctx, 0, intent,
                android.app.PendingIntent.FLAG_UPDATE_CURRENT or android.app.PendingIntent.FLAG_IMMUTABLE)
            val notif = android.app.Notification.Builder(ctx, channelId)
                .setSmallIcon(android.R.drawable.ic_dialog_info)
                .setContentTitle("Altheon: share Wi-Fi password?")
                .setContentText("You're on \"$ssid\" — tap to let Altheon join it too.")
                .setContentIntent(pending)
                .setAutoCancel(true)
                .build()
            nm.notify(ssid.hashCode(), notif)
        }
    }
}
