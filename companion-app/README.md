# Altheon companion phone bridge

Lets Altheon act through your phone's *own* apps — place WhatsApp/Instagram/cellular calls, send messages, and (Android) relay incoming messages back. This is how personal-account messaging stays inside your real, logged-in apps instead of breaking their terms with unofficial automation.

Two apps: **Android** (`app/`) and **iOS** (`ios/`). They differ a lot because the platforms do.

## Linking (one tap, no token copying)

Both apps pair the same way. Altheon shows a **relay URL** and a short **pairing code** on its 480×480 panel. In the app, the user enters them once and taps **Grant access to Altheon**. The app then:

1. registers the device with the relay (`POST /pair` with the code, a device id, and its capabilities),
2. receives a device **token**, stored in the Keychain (iOS) / SharedPreferences (Android),
3. reports what the phone can do, and
4. marks itself **linked** — from then on Altheon is automatically authorized. No tokens to copy.

```
POST <relay>/pair   { "code":"4821", "device_id":"...", "platform":"ios|android",
                      "capabilities":{...} }      ->  { "token":"..." }
```

Capabilities tell Altheon what each phone can actually do (they differ — see the table below), so it only sends supported commands. Unlinking clears the token.

## Sharing Wi-Fi with Altheon (so it joins your networks anywhere)

**Neither Android nor iOS lets an app read saved Wi-Fi passwords** — that's a hard OS security boundary (root/system only). So the apps never scrape them. Instead, each app has a **"Share Wi-Fi with Altheon"** box: it auto-fills the current SSID (Android), you enter the password once (or scan the phone's own *Share Wi-Fi* QR, which encodes it), and it's sent to the relay. Altheon saves it and auto-joins next time. Consent-based, per network — not a bulk dump of every password.

## Protocol

Altheon's `altheon_comms` webhook channel sends the bridge:

```json
POST /            Authorization: Bearer <token>
{ "action": "send" | "call", "channel": "whatsapp|instagram|cellular|sms",
  "to": "+39333...", "text": "optional message" }
```

Incoming messages (Android) are relayed back:

```json
POST <ingest>/altheon/incoming
{ "channel": "whatsapp", "from": "Marco", "text": "on my way" }
```

## Android (`app/`)

Most capable. A foreground service runs a small HTTP server that receives commands and carries them out:

- **Cellular call** → `ACTION_CALL` (needs CALL_PHONE). **SMS** → `SmsManager`.
- **WhatsApp / Instagram** → opens the app pre-filled via its URL scheme. An optional **AccessibilityService** taps the final Send/Call so it's hands-free.
- **Incoming messages** → a **NotificationListenerService** forwards WhatsApp/Instagram/SMS notifications back to Altheon.

User must grant, in system settings: runtime permissions, **Notification access**, and (for hands-free) **Accessibility**. Set the `token` in `BridgeService.kt` to match the firmware, and `ingestUrl` in `NotificationRelayService.kt`.

Build: open `companion-app/` in Android Studio (it's a standard Gradle app module).

## iOS (`ios/`)

Apple's sandbox is much stricter — **be realistic about what's possible**:

- ❌ No background HTTP server, ❌ no auto-tap, ❌ no reading other apps' notifications.
- ✅ The app **polls** Altheon for queued commands and **opens the target app pre-filled** via URL scheme (`tel://`, `sms:`, `whatsapp://send`, `instagram://`). **The user taps the final Send/Call** — iOS gives no way around that.
- ✅ A **silent push** (APNs `content-available`) from your relay can wake the app to poll promptly; otherwise it polls while foregrounded / on background refresh.
- For more automation, pair with **Shortcuts personal automations** (below).

Add the keys from `ios/AltheonBridge/Info.plist.additions.xml` to the app's Info.plist. Build in Xcode.

### More iOS automation — App Intents + the Dispatcher Shortcut

The real hands-free lever on iOS is the **Shortcuts app**: its *Send Message* and *Call* actions run without a per-message tap (an app can't). `AltheonIntents.swift` exposes Altheon's queue as App Intents, so a Shortcut can pull a command and run the native action.

Build a **"Altheon Dispatcher"** Shortcut once:

1. **Next Altheon Command** (App Intent) → returns the next queued command as JSON.
2. **Get Dictionary from Input** → read `action`, `channel`, `to`, `text`, `id`.
3. **If** `channel` is `imessage`/`sms` → **Send Message** (runs hands-free). If `whatsapp` → WhatsApp's *Send Message* action (or *Call*). If `action` is `call` → **Call**.
4. **Mark Altheon Command Done** (App Intent) with `id`.

Trigger it unattended with a **Personal Automation** set to **Run Immediately** (no prompt): a time/alarm automation, arriving home, a Focus change, or an NFC tag — or on demand with "**Hey Siri, Altheon dispatch**". A silent push from the relay can also wake the app to prompt a run. Latency is bounded by how often the automation runs.

> This is as close to hands-free as iOS allows. Fully silent, zero-interaction sending on an unmodified iPhone is not possible — Apple reserves that for the Shortcuts actions themselves, which is exactly what this routes through.

### Relay endpoints the iOS automation uses

```
GET  <relay>/commands/next        -> {"id","action","channel","to","text"}  (or {})
POST <relay>/commands/<id>/ack    -> {}        (mark handled)
POST <relay>/push-token           -> {}        (register APNs token, optional)
```

## Honest summary

| Capability | Android | iOS |
|-----------|---------|-----|
| Place cellular call | ✅ (auto) | ✅ (user confirms) |
| WhatsApp/IG message | ✅ hands-free* | ⚠️ opens pre-filled, user sends |
| WhatsApp/IG call | ✅ hands-free* | ⚠️ opens app, user taps |
| Relay incoming messages | ✅ | ❌ (not permitted) |
| Background operation | ✅ foreground service | ⚠️ push/refresh only |

\* with the Accessibility service enabled. Everything stays within your own logged-in apps; no unofficial WhatsApp automation. Keep the bridge token secret and run it only on your own phone.
