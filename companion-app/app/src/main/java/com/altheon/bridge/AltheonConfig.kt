package com.altheon.bridge

import android.content.Context
import java.util.UUID

/**
 * Shared config for the Android bridge. After pairing, `isLinked` is true and
 * the stored token authorizes Altheon to drive this phone.
 *
 * NOTE: for production, store the token with EncryptedSharedPreferences
 * (androidx.security.crypto). Plain SharedPreferences is used here to keep the
 * sample dependency-free.
 */
object AltheonConfig {
    private const val PREFS = "altheon"

    private fun p(ctx: Context) = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    fun relay(ctx: Context): String = p(ctx).getString("relay", "") ?: ""
    fun setRelay(ctx: Context, v: String) = p(ctx).edit().putString("relay", v.trim()).apply()

    fun deviceId(ctx: Context): String {
        val cur = p(ctx).getString("device", null)
        if (cur != null) return cur
        val v = UUID.randomUUID().toString()
        p(ctx).edit().putString("device", v).apply()
        return v
    }

    fun isLinked(ctx: Context): Boolean = p(ctx).getBoolean("linked", false)
    fun token(ctx: Context): String = p(ctx).getString("token", "") ?: ""

    fun saveLink(ctx: Context, token: String) =
        p(ctx).edit().putString("token", token).putBoolean("linked", true).apply()

    fun unlink(ctx: Context) =
        p(ctx).edit().remove("token").putBoolean("linked", false).apply()

    fun authHeader(ctx: Context): String = "Bearer ${token(ctx)}"
    fun ingestUrl(ctx: Context): String = "${relay(ctx)}/incoming"
}
