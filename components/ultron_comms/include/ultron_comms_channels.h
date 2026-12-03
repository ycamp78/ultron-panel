// ultron_comms_channels.h — ready-made channel builders.
#pragma once

#include "ultron_comms.h"

#ifdef __cplusplus
extern "C" {
#endif

// --- Meta Graph: WhatsApp Business Cloud API ---------------------------------
typedef struct {
    const char *graph_version;     // "v20.0"
    const char *access_token;      // Meta token (store in NVS)
    const char *phone_number_id;   // WhatsApp Business phone number id
} ultron_wa_cfg_t;
ultron_channel_t ultron_channel_whatsapp(ultron_wa_cfg_t *cfg);

// --- Meta Graph: Instagram messaging -----------------------------------------
typedef struct {
    const char *graph_version;     // "v20.0"
    const char *access_token;
    const char *ig_user_id;        // Instagram professional account id
} ultron_ig_cfg_t;
ultron_channel_t ultron_channel_instagram(ultron_ig_cfg_t *cfg);

// --- Cellular voice calls (SIM module over UART) -----------------------------
// Places real phone calls through a SIM7600/A7670-class module, turning the
// panel into a speakerphone (audio routing is your board's job). Distinct from
// the emergency dialer; this is for ordinary "call Mom" requests.
typedef struct {
    int  uart;      // uart_port_t
    int  tx_gpio;
    int  rx_gpio;
    int  baud;
    bool _inited;
} ultron_cellular_cfg_t;
ultron_channel_t ultron_channel_cellular(ultron_cellular_cfg_t *cfg);

// --- Universal webhook / phone bridge ----------------------------------------
// The portable path: Ultron POSTs {channel,to,text} to YOUR backend or a
// companion app on your phone, which fans out to email, SMS, or sends through
// the phone's own WhatsApp/Instagram apps and syncs contacts/notifications
// back. One channel reaches everything, and keeps personal-account messaging
// inside the phone's real apps (within their terms).
typedef struct {
    const char *post_url;   // POST send here: {"channel","to","text"}
    const char *read_url;   // GET recent summary (optional)
    const char *token;      // shared secret (Bearer)
    const char *channel_tag;// how this instance identifies ("phone","email"...)
} ultron_webhook_cfg_t;
ultron_channel_t ultron_channel_webhook(const char *name, ultron_webhook_cfg_t *cfg);

#ifdef __cplusplus
}
#endif
