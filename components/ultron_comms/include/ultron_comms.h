// ultron_comms.h — messaging layer: WhatsApp, Instagram, email, phone sync.
//
// These connect YOUR OWN accounts via official APIs or a companion phone app.
// Important scope notes:
//   * WhatsApp  -> WhatsApp Business Cloud API (Meta). Automating a *personal*
//                  WhatsApp via unofficial libraries violates WhatsApp's terms
//                  and risks a ban, so this uses the official API or the phone
//                  bridge (your phone's own app sends).
//   * Instagram -> Instagram Graph messaging API (business/creator accounts).
//   * Email     -> IMAP/SMTP with an app-specific password.
//   * Phone sync-> a companion app on your phone relays notifications/contacts
//                  and can send through the phone's own apps.
//
// Safety: an always-listening assistant with access to send on your accounts is
// powerful. Outbound sends go through an optional confirm() gate so Ultron asks
// before it speaks for you. Store tokens in NVS/secure storage, never in source.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ULTRON_MAX_CHANNELS
#define ULTRON_MAX_CHANNELS 8
#endif

// A messaging/calling channel (whatsapp, instagram, email, telegram, cellular...).
typedef struct ultron_channel {
    const char *name;
    // Send `text` to `to` (phone/id/email). Return 0 on success.
    int (*send)(const struct ultron_channel *self, const char *to, const char *text);
    // Optional: place a voice/video call to `to`. Return 0 on success.
    int (*call)(const struct ultron_channel *self, const char *to);
    // Optional: write a short summary of recent messages into `out`. Return count.
    int (*read_recent)(const struct ultron_channel *self, char *out, size_t out_len);
    void *user;
} ultron_channel_t;

// A contact the user has granted Ultron access to. Only `allowed` contacts can
// be reached. Fields left empty mean that platform isn't available for them.
typedef struct {
    char name[32];
    char phone[20];     // E.164, used for cellular + WhatsApp by default
    char whatsapp[24];  // override if the WhatsApp handle differs from phone
    char instagram[32]; // IG user id / handle
    char email[48];
    char telegram[32];
    bool allowed;       // user explicitly granted access to contact this person
} ultron_contact_t;

typedef struct {
    bool confirm_sends;  // if true, call confirm() before every send
    bool (*confirm)(const char *channel, const char *to, const char *text, void *ctx);
    void (*speak)(const char *text, void *ctx);
    void *ctx;
} ultron_comms_config_t;

esp_err_t ultron_comms_init(const ultron_comms_config_t *cfg);
esp_err_t ultron_comms_add_channel(const ultron_channel_t *ch);

// Send via a named channel. Honors the confirm gate. Returns 0 on success.
int ultron_comms_send(const char *channel, const char *to, const char *text);
// Read recent messages summary from a channel. Returns count, or -1.
int ultron_comms_read(const char *channel, char *out, size_t out_len);

// --- Contacts + calling ------------------------------------------------------
esp_err_t ultron_comms_add_contact(const ultron_contact_t *c);
const ultron_contact_t *ultron_comms_find_contact(const char *name);

// Place a call to a contact over a platform ("cellular","whatsapp","instagram"...).
// Resolves the contact's handle for that platform, honors the confirm gate and
// the contact's `allowed` flag. Returns 0 on success, negative on error.
int ultron_comms_call_contact(const char *contact_name, const char *platform);

// Message a contact by name over a platform (resolves the handle for you).
int ultron_comms_message_contact(const char *contact_name, const char *platform,
                                 const char *text);

#ifdef __cplusplus
}
#endif
