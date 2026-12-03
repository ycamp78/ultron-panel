// altheon_comms.c — channel registry + confirm gate.
#include "altheon_comms.h"

#include <string.h>
#include "esp_log.h"

#define TAG "altheon_comms"

#ifndef ALTHEON_MAX_CONTACTS
#define ALTHEON_MAX_CONTACTS 64
#endif

static struct {
    altheon_comms_config_t cfg;
    altheon_channel_t ch[ALTHEON_MAX_CHANNELS];
    int n;
    altheon_contact_t contacts[ALTHEON_MAX_CONTACTS];
    int n_contacts;
} C;

static altheon_channel_t *find(const char *name) {
    for (int i = 0; i < C.n; i++)
        if (strcmp(C.ch[i].name, name) == 0) return &C.ch[i];
    return NULL;
}

esp_err_t altheon_comms_init(const altheon_comms_config_t *cfg) {
    memset(&C, 0, sizeof(C));
    if (cfg) C.cfg = *cfg;
    ESP_LOGI(TAG, "init ok (confirm_sends=%d)", C.cfg.confirm_sends);
    return ESP_OK;
}

esp_err_t altheon_comms_add_channel(const altheon_channel_t *ch) {
    if (!ch || !ch->name || C.n >= ALTHEON_MAX_CHANNELS) return ESP_ERR_NO_MEM;
    C.ch[C.n++] = *ch;
    ESP_LOGI(TAG, "channel '%s' added", ch->name);
    return ESP_OK;
}

int altheon_comms_send(const char *channel, const char *to, const char *text) {
    altheon_channel_t * c = channel ? find(channel) : NULL;
    if (!c || !c->send) { ESP_LOGE(TAG, "no channel '%s'", channel ? channel : "?"); return -1; }

    // Safety gate: ask before sending on the user's behalf.
    if (C.cfg.confirm_sends && C.cfg.confirm) {
        if (!C.cfg.confirm(channel, to, text, C.cfg.ctx)) {
            ESP_LOGW(TAG, "send to %s on %s not confirmed — aborted", to, channel);
            if (C.cfg.speak) C.cfg.speak("Okay, I won't send it.", C.cfg.ctx);
            return -2;
        }
    }
    int r = c->send(c, to, text);
    ESP_LOGI(TAG, "send via %s -> %s : %s", channel, to, r == 0 ? "ok" : "FAILED");
    return r;
}

int altheon_comms_read(const char *channel, char *out, size_t out_len) {
    altheon_channel_t *c = channel ? find(channel) : NULL;
    if (!c || !c->read_recent) return -1;
    return c->read_recent(c, out, out_len);
}

// --- contacts ----------------------------------------------------------------
esp_err_t altheon_comms_add_contact(const altheon_contact_t *c) {
    if (!c || !c->name[0] || C.n_contacts >= ALTHEON_MAX_CONTACTS) return ESP_ERR_NO_MEM;
    C.contacts[C.n_contacts++] = *c;
    ESP_LOGI(TAG, "contact '%s' added (allowed=%d)", c->name, c->allowed);
    return ESP_OK;
}

const altheon_contact_t *altheon_comms_find_contact(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < C.n_contacts; i++)
        if (strcasecmp(C.contacts[i].name, name) == 0) return &C.contacts[i];
    return NULL;
}

// Pick the contact's handle for a given platform.
static const char *resolve_handle(const altheon_contact_t *ct, const char *platform) {
    if (!ct || !platform) return NULL;
    if (!strcmp(platform, "cellular") || !strcmp(platform, "phone"))
        return ct->phone[0] ? ct->phone : NULL;
    if (!strcmp(platform, "whatsapp"))
        return ct->whatsapp[0] ? ct->whatsapp : (ct->phone[0] ? ct->phone : NULL);
    if (!strcmp(platform, "instagram")) return ct->instagram[0] ? ct->instagram : NULL;
    if (!strcmp(platform, "email"))     return ct->email[0] ? ct->email : NULL;
    if (!strcmp(platform, "telegram"))  return ct->telegram[0] ? ct->telegram : NULL;
    return NULL;
}

int altheon_comms_call_contact(const char *contact_name, const char *platform) {
    const altheon_contact_t *ct = altheon_comms_find_contact(contact_name);
    if (!ct) { ESP_LOGE(TAG, "no contact '%s'", contact_name ? contact_name : "?"); return -1; }
    if (!ct->allowed) { ESP_LOGW(TAG, "contact '%s' not allowed", ct->name); return -3; }
    const char *to = resolve_handle(ct, platform);
    if (!to) { ESP_LOGW(TAG, "no %s handle for %s", platform, ct->name); return -4; }

    altheon_channel_t *c = find(platform);
    if (!c || !c->call) { ESP_LOGE(TAG, "channel '%s' cannot call", platform ? platform : "?"); return -1; }

    if (C.cfg.confirm_sends && C.cfg.confirm) {
        char what[96]; snprintf(what, sizeof(what), "call %s", ct->name);
        if (!C.cfg.confirm(platform, ct->name, what, C.cfg.ctx)) {
            if (C.cfg.speak) C.cfg.speak("Okay, I won't place the call.", C.cfg.ctx);
            return -2;
        }
    }
    int r = c->call(c, to);
    ESP_LOGW(TAG, "call %s via %s : %s", ct->name, platform, r == 0 ? "placed" : "FAILED");
    return r;
}

int altheon_comms_message_contact(const char *contact_name, const char *platform,
                                 const char *text) {
    const altheon_contact_t *ct = altheon_comms_find_contact(contact_name);
    if (!ct) return -1;
    if (!ct->allowed) return -3;
    const char *to = resolve_handle(ct, platform);
    if (!to) return -4;
    return altheon_comms_send(platform, to, text);
}
