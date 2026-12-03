package com.altheon.bridge

import android.accessibilityservice.AccessibilityService
import android.view.accessibility.AccessibilityEvent
import android.view.accessibility.AccessibilityNodeInfo
import android.util.Log

/**
 * Optional: makes WhatsApp sends/calls hands-free by tapping the final button
 * after BridgeService opens the pre-filled chat. Android gives no API to send
 * on another app's behalf, so this is the supported way to automate it — and it
 * only acts when the user has explicitly enabled this accessibility service.
 *
 * The user must enable it: Settings > Accessibility > Altheon Bridge.
 */
class AltheonAccessibilityService : AccessibilityService() {

    override fun onAccessibilityEvent(event: AccessibilityEvent?) {
        val action = pendingAction ?: return
        if (event?.packageName != "com.whatsapp") return
        val root = rootInActiveWindow ?: return

        val desc = if (action == "call") "Voice call" else "Send"
        tapByDescription(root, desc)?.let {
            Log.i("AltheonA11y", "tapped '$desc'")
            pendingAction = null
        }
    }

    private fun tapByDescription(node: AccessibilityNodeInfo, desc: String): AccessibilityNodeInfo? {
        val matches = node.findAccessibilityNodeInfosByText(desc)
        for (m in matches) {
            if (m.isClickable) { m.performAction(AccessibilityNodeInfo.ACTION_CLICK); return m }
            m.parent?.let { if (it.isClickable) { it.performAction(AccessibilityNodeInfo.ACTION_CLICK); return it } }
        }
        return null
    }

    override fun onInterrupt() {}

    companion object {
        /** Set by BridgeService before opening WhatsApp: "send" or "call". */
        @Volatile var pendingAction: String? = null
    }
}
