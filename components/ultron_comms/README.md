# ultron_comms

Connects Ultron to **your own** messaging: WhatsApp, Instagram, email, and your phone. Each is a pluggable channel; the agent calls them as tools ("Ultron, message Marco on WhatsApp that I'm running late").

## Two ways to connect

**1. Official APIs (direct)**
- **WhatsApp** → WhatsApp Business Cloud API (Meta token + phone-number id).
- **Instagram** → Instagram Graph messaging (professional account id + token).

```c
static ultron_wa_cfg_t wa = { .graph_version="v20.0", .access_token=TOKEN,
                              .phone_number_id="1234567890" };
ultron_channel_t c_wa = ultron_channel_whatsapp(&wa);
ultron_comms_add_channel(&c_wa);
```

**2. Companion phone app / webhook (universal — recommended for "all of it")**

Ultron POSTs `{channel,to,text}` to your backend or a small app on your phone, which fans out to email/SMS or sends through the **phone's own** WhatsApp/Instagram and syncs contacts/notifications back. One channel reaches everything, and personal-account messaging stays inside the phone's real apps.

```c
static ultron_webhook_cfg_t phone = { .post_url="https://your-bridge/send",
                                      .read_url="https://your-bridge/recent",
                                      .token=SECRET, .channel_tag="phone" };
ultron_channel_t c_phone = ultron_channel_webhook("phone", &phone);
ultron_comms_add_channel(&c_phone);
```

> **Why the bridge for personal accounts:** automating a *personal* WhatsApp with unofficial libraries violates WhatsApp's terms and risks a ban. The Cloud API is for business numbers; to act on your personal account, let your phone's real app send — the companion app is the clean path. (Email uses IMAP/SMTP with an app-specific password, easily handled by the same bridge or the `esp-mail-client` component.)

## Contacts + calling

Give Ultron a contact list (people you grant access to), then call or message them by name — Ultron picks the handle for the platform you ask for.

```c
ultron_contact_t mom = { .name="Mom", .phone="+39333...", .allowed=true };
ultron_comms_add_contact(&mom);

ultron_comms_call_contact("Mom", "cellular");     // real voice call via SIM module
ultron_comms_call_contact("Marco", "whatsapp");   // WhatsApp call via phone bridge
ultron_comms_message_contact("Mom", "whatsapp", "on my way");
```

- **Only `allowed` contacts** can be reached (returns −3 otherwise); unknown names return −1.
- **Platforms**: `cellular` (SIM module dials; the panel becomes a speakerphone), `whatsapp` / `instagram` / `telegram` (the companion phone app places the call in the real app), `email` (message only).
- The handle is resolved per platform: `cellular`/`whatsapp` use the contact's phone (or a WhatsApp override), `instagram` uses the IG id, etc.
- WhatsApp and social **calls go through the phone bridge** — there's no official API to place a personal WhatsApp call from a device, so your phone's own app does it.

Register as agent tools so voice works ("Ultron, call Mom" / "WhatsApp Marco that I'm late"): `call_contact{contact,platform}` and `message_contact{contact,platform,text}`. Gate them by role with `ultron_persona_active_role()` — the examples refuse for Child and Guest.

## Safety gate

An always-listening assistant that can message as you is powerful. Turn on confirmation so Ultron asks first:

```c
ultron_comms_config_t cfg = {
    .confirm_sends = true,
    .confirm = my_confirm,   // speak the message back, wait for "yes"
    .speak = my_tts_speak,
};
ultron_comms_init(&cfg);
```

`my_confirm` can read the message aloud ("Send 'running late' to Marco on WhatsApp?") and return true only on a spoken/tapped yes. Store all tokens in NVS/secure storage — never in source.

## As agent tools

Register thin tools so the LLM can route:

```c
// send_message{channel, to, text} -> ultron_comms_send(channel, to, text)
// read_messages{channel}         -> ultron_comms_read(channel, out, n)
```

The model picks the channel from what you say; `ultron_comms` enforces the confirm gate and dispatches.
