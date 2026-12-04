// altheon_net.c — Wi-Fi manager, captive detection, provisioning, relay link.
#include "altheon_net.h"
#include "altheon_voices.h"   // ElevenLabs voice list for the setup page

#include <string.h>
#include <stdio.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers (OpenAI, relay, Meta…)
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "nvs.h"

#define TAG "altheon_net"
#define NVS_NS "altheon_net"
#define MAX_NETS 8

// NVS key for per-network priority: "pr<index>"
#define NVS_KEY_PRIO_FMT "pr%d"
#define SWITCH_HYSTERESIS 20     // must beat current priority by this much to switch
#define BEACON_TIMEOUT_S  120    // seconds before "phone gone" (we stay put, not disconnect)

static struct {
    altheon_net_config_t cfg;
    altheon_net_state_t  state;
    char ip[16];
    char current_ssid[33];   // SSID we are currently associated with
    int  current_priority;   // priority of current network
    int  try_index;
    int  pending_switch;     // >=0: next reconnect goes straight to this index (beacon switch)
    httpd_handle_t ap_httpd;
    TaskHandle_t relay_task;
    bool started;
    int64_t last_beacon_us;  // esp_timer_get_time() of last beacon from phone
} N;

static void set_state(altheon_net_state_t s) {
    N.state = s;
    if (N.cfg.on_state) N.cfg.on_state(s, N.ip, N.cfg.ctx);
    ESP_LOGI(TAG, "state=%d ip=%s ssid=%s", s, N.ip, N.current_ssid);
}

// ── priority helpers ──────────────────────────────────────────────────────────
static int net_get_priority(int i) {
    nvs_handle_t h; if (nvs_open(NVS_NS, NVS_READONLY, &h)!=ESP_OK) return ALTHEON_NET_PRIO_KNOWN;
    char kp[8]; snprintf(kp, sizeof kp, NVS_KEY_PRIO_FMT, i);
    int32_t prio = ALTHEON_NET_PRIO_KNOWN; nvs_get_i32(h, kp, &prio); nvs_close(h); return (int)prio;
}

static void net_set_priority_index(int i, int prio) {
    nvs_handle_t h; if (nvs_open(NVS_NS, NVS_READWRITE, &h)!=ESP_OK) return;
    char kp[8]; snprintf(kp, sizeof kp, NVS_KEY_PRIO_FMT, i);
    nvs_set_i32(h, kp, (int32_t)prio); nvs_commit(h); nvs_close(h);
}

static int  net_count(void);
static bool net_get(int i, char *ssid, size_t sl, char *pass, size_t pl);

// One-shot task: last-resort open-hotspot attempt (plain C, no lambdas).
static void freespot_task(void *arg) { (void)arg; altheon_freespot_try(); vTaskDelete(NULL); }

static int net_find_by_ssid(const char *ssid) {
    // returns index (0..n-1) or -1 if not found
    int n = net_count();
    for (int i=0; i<n; i++) {
        char s[33]; char p[65];
        if (net_get(i, s, sizeof s, p, sizeof p) && strcmp(s, ssid)==0) return i;
    }
    return -1;
}

// --- NVS network store -------------------------------------------------------
static int net_count(void) {
    nvs_handle_t h; if (nvs_open(NVS_NS, NVS_READONLY, &h)!=ESP_OK) return 0;
    int32_t n=0; nvs_get_i32(h,"n",&n); nvs_close(h); return n;
}
static bool net_get(int i, char *ssid, size_t sl, char *pass, size_t pl) {
    nvs_handle_t h; if (nvs_open(NVS_NS, NVS_READONLY, &h)!=ESP_OK) return false;
    char ks[8], kp[8]; snprintf(ks,sizeof ks,"s%d",i); snprintf(kp,sizeof kp,"p%d",i);
    size_t a=sl,b=pl; bool ok = nvs_get_str(h,ks,ssid,&a)==ESP_OK;
    if (nvs_get_str(h,kp,pass,&b)!=ESP_OK) pass[0]='\0';
    nvs_close(h); return ok;
}

esp_err_t altheon_net_add_network(const char *ssid, const char *pass) {
    if (!ssid) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h; esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (e!=ESP_OK) return e;
    int32_t n=0; nvs_get_i32(h,"n",&n);
    // de-dup by ssid
    for (int i=0;i<n;i++){ char ks[8],es[33]; snprintf(ks,sizeof ks,"s%d",i);
        size_t l=sizeof es; if (nvs_get_str(h,ks,es,&l)==ESP_OK && strcmp(es,ssid)==0){
            char kp[8]; snprintf(kp,sizeof kp,"p%d",i); nvs_set_str(h,kp,pass?pass:"");
            nvs_commit(h); nvs_close(h); return ESP_OK; } }
    if (n>=MAX_NETS){ nvs_close(h); return ESP_ERR_NO_MEM; }
    char ks[8],kp[8]; snprintf(ks,sizeof ks,"s%d",n); snprintf(kp,sizeof kp,"p%d",n);
    nvs_set_str(h,ks,ssid); nvs_set_str(h,kp,pass?pass:"");
    nvs_set_i32(h,"n",n+1); nvs_commit(h); nvs_close(h);
    ESP_LOGI(TAG,"saved network '%s' (%d total)", ssid, n+1);
    return ESP_OK;
}

// --- captive portal detection ------------------------------------------------
static bool internet_reachable(void) {
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url="http://connectivitycheck.gstatic.com/generate_204",
                                   .timeout_ms=5000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return false;
    bool ok=false;
    if (esp_http_client_perform(h)==ESP_OK)
        ok = esp_http_client_get_status_code(h)==204; // portals return 200/redirect
    esp_http_client_cleanup(h);
    return ok;
}

// --- Wi-Fi events ------------------------------------------------------------
static void try_connect(int index) {
    char ssid[33], pass[65];
    if (!net_get(index, ssid, sizeof ssid, pass, sizeof pass)) return;
    wifi_config_t wc = {0};
    strncpy((char*)wc.sta.ssid, ssid, sizeof wc.sta.ssid-1);
    strncpy((char*)wc.sta.password, pass, sizeof wc.sta.password-1);
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    ESP_LOGI(TAG, "connecting to '%s' (prio=%d)", ssid, net_get_priority(index));
    // track the network we are ATTEMPTING (confirmed on GOT_IP)
    strncpy(N.current_ssid, ssid, sizeof N.current_ssid - 1);
    N.current_priority = net_get_priority(index);
    set_state(ALTHEON_NET_CONNECTING);
    esp_wifi_connect();
}

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;(void)data;
    if (base==WIFI_EVENT && id==WIFI_EVENT_STA_START) {
        N.try_index=0; try_connect(0);
    } else if (base==WIFI_EVENT && id==WIFI_EVENT_STA_DISCONNECTED) {
        N.ip[0]='\0';
        N.current_ssid[0]='\0';
        N.current_priority = 0;
        int n = net_count();
        if (N.pending_switch >= 0 && N.pending_switch < n) {
            // Beacon-requested switch: go exactly where the phone is, no round-robin.
            N.try_index = N.pending_switch;
            N.pending_switch = -1;
            try_connect(N.try_index);
            return;
        }
        int next = (N.try_index+1) % (n>0?n:1);
        // When we have wrapped all saved networks and still offline, try free hotspot.
        if (next == 0 && n > 0) {
            // Full rotation complete — try open hotspots as a last resort.
            // altheon_freespot_try() runs its own connect/wait loop;
            // if it succeeds the GOT_IP event fires normally.
            ESP_LOGW(TAG, "all saved networks failed — trying free hotspots");
            // Run in a one-shot task so we don't block the event loop.
            xTaskCreate(freespot_task, "freespot", 8192, NULL, 4, NULL);
        }
        N.try_index = next;
        vTaskDelay(pdMS_TO_TICKS(2000));
        try_connect(N.try_index); // round-robin through stored networks
    } else if (base==IP_EVENT && id==IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e=(ip_event_got_ip_t*)data;
        snprintf(N.ip,sizeof N.ip, IPSTR, IP2STR(&e->ip_info.ip));
        set_state(internet_reachable()?ALTHEON_NET_ONLINE:ALTHEON_NET_CAPTIVE);
    }
}

// --- relay long-poll (outbound; reachable behind NAT) ------------------------
int altheon_net_relay_post(const char *path, const char *json) {
    if (!N.cfg.relay_url) return -1;
    char url[256]; snprintf(url,sizeof url,"%s%s",N.cfg.relay_url,path);
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url=url, .method=HTTP_METHOD_POST, .timeout_ms=10000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    char a[320]; snprintf(a,sizeof a,"Bearer %s",N.cfg.token?N.cfg.token:"");
    esp_http_client_set_header(h,"Authorization",a);
    esp_http_client_set_header(h,"Content-Type","application/json");
    esp_http_client_set_post_field(h,json,strlen(json));
    esp_err_t e=esp_http_client_perform(h);
    int st=esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    return (e==ESP_OK && st<300)?0:-1;
}

static void relay_task(void *arg) {
    (void)arg;
    char url[256]; snprintf(url,sizeof url,"%s/poll?device_id=%s",
                            N.cfg.relay_url, N.cfg.device_id?N.cfg.device_id:"");
    for (;;) {
        if (N.state!=ALTHEON_NET_ONLINE) { vTaskDelay(pdMS_TO_TICKS(3000)); continue; }
        esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url=url, .method=HTTP_METHOD_GET, .timeout_ms=35000 };
        esp_http_client_handle_t h = esp_http_client_init(&c);
        if (!h) { vTaskDelay(pdMS_TO_TICKS(3000)); continue; }
        char a[320]; snprintf(a,sizeof a,"Bearer %s",N.cfg.token?N.cfg.token:"");
        esp_http_client_set_header(h,"Authorization",a);
        if (esp_http_client_open(h,0)==ESP_OK) {
            esp_http_client_fetch_headers(h);
            char buf[1024]; int r=esp_http_client_read(h,buf,sizeof buf-1);
            if (r>0){ buf[r]='\0';
                if (strstr(buf,"\"type\"") && N.cfg.on_relay_command)
                    N.cfg.on_relay_command(buf, N.cfg.ctx); } // remote command
        }
        esp_http_client_close(h); esp_http_client_cleanup(h);
        vTaskDelay(pdMS_TO_TICKS(500)); // immediately re-poll (long-poll loop)
    }
}

// ── Auto-switch public API ────────────────────────────────────────────────────

const char *altheon_net_current_ssid(void) { return N.current_ssid; }

esp_err_t altheon_net_set_priority(const char *ssid, int priority) {
    int i = net_find_by_ssid(ssid);
    if (i < 0) return ESP_ERR_NOT_FOUND;
    net_set_priority_index(i, priority);
    ESP_LOGI(TAG, "priority of '%s' set to %d", ssid, priority);
    return ESP_OK;
}

// Called from main's on_relay_command when {"type":"network_beacon"} arrives.
// The phone has ALREADY asked the user for consent before sending this beacon.
// We store the network if new, then decide whether to switch.
esp_err_t altheon_net_on_beacon(const char *ssid, const char *pass, int priority) {
    if (!ssid || !ssid[0]) return ESP_ERR_INVALID_ARG;
    if (priority < 0)   priority = 0;      // clamp: a beacon can never outrank
    if (priority > 100) priority = 100;    // the user's home network by spoofing

    N.last_beacon_us = esp_timer_get_time();

    // Save network if not already known (user gave consent on phone side)
    int idx = net_find_by_ssid(ssid);
    if (idx < 0) {
        esp_err_t e = altheon_net_add_network(ssid, pass ? pass : "");
        if (e != ESP_OK) return e;
        idx = net_find_by_ssid(ssid);
    }
    // Update stored priority (phone beacon may carry a higher priority than default)
    if (idx >= 0) net_set_priority_index(idx, priority);

    // Should we switch?
    bool currently_connected = (N.state == ALTHEON_NET_ONLINE || N.state == ALTHEON_NET_CONNECTING);
    bool same_network = (strcmp(N.current_ssid, ssid) == 0);

    if (same_network) {
        ESP_LOGD(TAG, "beacon: already on '%s'", ssid);
        return ESP_OK;
    }

    int gain = priority - N.current_priority;
    if (currently_connected && gain <= SWITCH_HYSTERESIS) {
        ESP_LOGI(TAG, "beacon: '%s' (prio %d) not better enough than current '%s' (prio %d, gain=%d, need>%d)",
                 ssid, priority, N.current_ssid, N.current_priority, gain, SWITCH_HYSTERESIS);
        return ESP_OK;
    }

    // Switch!
    ESP_LOGI(TAG, "auto-switching from '%s' (prio %d) → '%s' (prio %d)",
             N.current_ssid, N.current_priority, ssid, priority);

    // Find index of target network and connect to it
    int target_idx = net_find_by_ssid(ssid);
    if (target_idx < 0) return ESP_ERR_NOT_FOUND;

    // Disconnect first (triggers DISCONNECTED event → try_connect(try_index))
    // We set try_index to point directly at the target so the reconnect loop
    // lands on it immediately instead of round-robining.
    N.pending_switch = target_idx;  // consumed by the DISCONNECTED handler
    if (N.state == ALTHEON_NET_DOWN) {   // not associated: no disconnect event will come
        N.pending_switch = -1; N.try_index = target_idx; try_connect(target_idx);
        return ESP_OK;
    }
    esp_wifi_disconnect(); // triggers WIFI_EVENT_STA_DISCONNECTED → try_connect(target_idx)
    return ESP_OK;
}

// --- SoftAP provisioning page ------------------------------------------------
#define SKIN_OPTS "<option value=''>keep current</option><option value=live>Living video (default)</option><option value=real>Real face (photo)</option><option value=sentinel>Sentinel</option><option value=companion>Companion</option><option value=portrait>Portrait</option><option value=lumen>Lumen</option><option value=vector>Vector</option><option value=oracle>Oracle</option><option value=orb>Orb</option><option value=wireframe>Wireframe</option><option value=holo>Holo grid</option></select>"
// ElevenLabs voices: one hidden list, copied into each character's menu by a line of script.
#define EL_G(label) "</optgroup><optgroup label='" label "'>"
#define EL_V(lang, g, name, id) "<option value=" id ">" name "</option>"
#define EL_OPTS "<option value=''>keep current</option><option value=auto>Native voice for each language (default)</option>" \
  "<option value=openai>OpenAI voice (below)</option>" ALTHEON_VOICE_LIST(EL_G, EL_V) "</optgroup>"
#define EL_SEL(Name, who) "<label>" Name "</label><select class=el name=el_" who "></select>"
#define VOICE_OPTS "<option value=''>keep current</option><option value=default>character default</option><option>cedar</option><option>marin</option><option>ballad</option><option>verse</option><option>coral</option><option>shimmer</option><option>sage</option><option>ash</option><option>echo</option><option>alloy</option></select>"
static const char *FORM =
  "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
  "<title>Altheon setup</title><style>body{font:16px system-ui;margin:0;background:#0e1116;color:#eef1f4}"
  "main{max-width:520px;margin:auto;padding:20px}h1{font-size:26px}h2{font-size:18px;margin:22px 0 6px;color:#86a8ff}"
  "label{display:block;margin:10px 0 4px;color:#b9c2cc}input,select{width:100%;box-sizing:border-box;font:16px system-ui;"
  "padding:11px;border-radius:10px;border:1px solid #2a303a;background:#171b22;color:#fff}"
  "button{margin:24px 0;width:100%;padding:14px;font:600 17px system-ui;border:0;border-radius:12px;background:#3d7bff;color:#fff}"
  "small{color:#8c94a0}</style><main><h1>Altheon setup</h1>"
  "<small>Fields left empty keep their current value. Keys are stored only on this panel.</small>"
  "<form method=POST action=/save>"
  "<h2>Wi-Fi</h2><label>Network name</label><input name=ssid autocomplete=off>"
  "<label>Password</label><input name=pass type=password>"
  "<h2>AI service</h2><label>OpenAI API key (or compatible)</label><input name=openai_key type=password placeholder='sk-...'>"
  "<label>API base URL (optional)</label><input name=ai_base placeholder='https://api.openai.com/v1'>"
  "<h2>Relay (remote control, circle, jobs)</h2><label>Relay URL</label><input name=relay_url placeholder='https://relay.example.com'>"
  "<label>Device token</label><input name=device_token type=password>"
  "<h2>Home</h2><label>Who Altheon looks after</label><input name=home_name placeholder='Nonna Maria'>"
  "<label>Address (read to your emergency circle)</label><input name=address>"
  "<label>Country (emergency numbers)</label><select name=region><option value=''>keep current</option>"
  "<option>IT</option><option>DE</option><option>FR</option><option>ES</option><option>PT</option><option>GR</option>"
  "<option>GB</option><option>US</option><option>CA</option><option>MX</option><option>CN</option><option>BR</option>"
  "<option>AR</option><option>CL</option><option>CO</option><option>PE</option><option value=EU>Other EU</option></select>"
  "<label>Main language</label><select name=home_lang><option value=''>keep current</option><option value=en>English</option>"
  "<option value=it>Italiano</option><option value=fr>Français</option><option value=es>Español</option><option value=de>Deutsch</option>"
  "<option value=el>Ελληνικά</option><option value=ar>العربية</option><option value=zh>中文</option><option value=ja>日本語</option>"
  "<option value=pt>Português</option><option value=ru>Русский</option><option value=ko>한국어</option></select>"
  "<h2>Voices</h2><small>Natural voices, each with its own speaking style.</small>"
  "<label>Voice engine</label><select name=voice_engine><option value=''>keep current</option>"
  "<option value=realtime>OpenAI Realtime (recommended)</option><option value=speech>/audio/speech server</option></select>"
  "<label>Altheon</label><select name=voice_altheon>" VOICE_OPTS
  "<label>ElevenLabs key (for ElevenLabs voices, optional)</label><input name=el_key type=password autocomplete=off placeholder='sk_...'>"
  "<label>Altheon custom voice (any ElevenLabs voice ID)</label><input name=el_voice autocomplete=off placeholder='default: your Altheon voice (JItBv0c3SHGKxlTNEGSy)'>"
  "<label>Altheon speaks with</label><select name=altheon_engine><option value=''>keep current</option><option value=designed>His custom voice (ElevenLabs)</option><option value=openai>The OpenAI voice chosen above</option></select>"
  "<label>Altheon delivery</label><select name=altheon_style><option value=''>keep current</option><option value=cold>Matched to your recording</option><option value=current>Current (calmer)</option></select>"
  "<label>Altheon chamber effect</label><select name=fx_altheon><option value=''>keep current</option><option value=off>Off</option><option value=on>On (depth + faint metallic room)</option></select>"
  "<h2>ElevenLabs voices</h2><small>With an ElevenLabs key, each character answers in a native voice for whatever language you speak: "
  "3 male and 3 female voices for each of the 12 languages, plus your own voices. Or pick one voice to keep in every language. "
  "Without a key, or if ElevenLabs fails, the OpenAI voice is used.</small>"
  "<select id=elsrc hidden>" EL_OPTS "</select>"
  EL_SEL("Buddy","buddy") EL_SEL("Bob","bob") EL_SEL("Faye","faye") EL_SEL("Maya","maya") EL_SEL("Cassie","cassie")
  "<label>Altheon (ElevenLabs)</label><select class=el name=el_voice></select>"
  "<script>var t=document.getElementById('elsrc').innerHTML;document.querySelectorAll('select.el').forEach(function(s){s.innerHTML=t;"
  "if(s.name=='el_voice'){s.options[1].text='Native voice for each language';s.options[2].remove()}})</script>"
  "<h2>OpenAI voices</h2><small>Used when a character is set to the OpenAI voice, and as the backup.</small>"
  "<label>Buddy</label><select name=voice_buddy>" VOICE_OPTS
  "<label>Bob</label><select name=voice_bob>" VOICE_OPTS
  "<label>Faye</label><select name=voice_faye>" VOICE_OPTS
  "<label>Maya</label><select name=voice_maya>" VOICE_OPTS
  "<label>Cassie</label><select name=voice_cassie>" VOICE_OPTS
  "<label>Speech recognition model</label><select name=stt_model><option value=''>keep current</option>"
  "<option value=gpt-transcribe>gpt-transcribe (recommended)</option><option value=whisper-1>whisper-1 (retires 26 Feb 2027)</option></select>"
  "<h2>Home cameras</h2><small>Your own camera service (services/vision-service). When it is connected, a blurred picture of your home, "
  "taken only when nobody is in view, appears behind the avatar. It stays on your home network.</small>"
  "<label>Camera service address</label><input name=vision_url placeholder='http://192.168.1.10:8099'>"
  "<label>Camera service token</label><input name=vision_token type=password autocomplete=off>"
  "<label>Home behind the avatar</label><select name=backdrop><option value=''>keep current</option><option value=on>On (default)</option><option value=off>Off</option></select>"
  "<label>Take it from camera (id, optional)</label><input name=backdrop_cam placeholder='cam_living'>"
  "<h2>Heating</h2><small>The heaters follow the people your cameras see: comfort when someone is in the room, "
  "eco when the room is empty, away when nobody is home. A temperature you set by hand is kept for 2 hours.</small>"
  "<label>Heating follows people</label><select name=heat_auto><option value=''>keep current</option><option value=on>On (default)</option><option value=off>Off</option></select>"
  "<label>Comfort (someone in the room) °C</label><input name=heat_comfort inputmode=decimal placeholder='21'>"
  "<label>Eco (room empty) °C</label><input name=heat_eco inputmode=decimal placeholder='18'>"
  "<label>Away (nobody home) °C</label><input name=heat_away inputmode=decimal placeholder='16'>"
  "<h2>Front door &amp; security</h2><small>Altheon talks through cameras that have a speaker. A visitor or someone who rings: "
  "Altheon introduces itself, asks why they came and texts you their answer. An unknown person in a secured area, or at the "
  "door while nobody is home: a spoken warning, and a text to you (and your security contact). Altheon never calls the police by itself.</small>"
  "<label>At the door</label><select name=door_mode><option value=''>keep current</option>"
  "<option value=auto>Greet visitors, warn when nobody is home (default)</option><option value=greet>Always greet</option>"
  "<option value=guard>Warn every unknown person</option><option value=off>Stay silent</option></select>"
  "<label>Altheon's voice plays on</label><select name=voice_out><option value=''>keep current</option>"
  "<option value=panel>This panel only (default)</option><option value=bluetooth>Panel + every connected Bluetooth speaker</option>"
  "<option value=everywhere>Panel + Bluetooth speakers + camera speakers + smart speakers</option></select>"
  "<label>Your mobile number (for alerts)</label><input name=owner_phone type=tel placeholder='+39 333 1234567'>"
  "<label>Security contact (neighbour, security company)</label><input name=security_phone type=tel placeholder='optional'>"
  "<h2>Projector, TV &amp; lessons</h2><small>Altheon appears on projectors, smart TVs, PCs, tablets and phones through a page on the home hub "
  "(no screen mirroring, so no lag). Say \"show yourself on the projector\" or \"give a lesson on volcanoes for 10-year-olds\". "
  "The link for any browser is printed by the hub and shown in lessons.</small>"
  "<label>On screens</label><select name=stage><option value=''>keep current</option><option value=on>On</option><option value=off>Off</option></select>"
  "<label>Voice when a screen is on</label><select name=projector_voice><option value=''>keep current</option>"
  "<option value=both>Panel and screen (default)</option><option value=projector>Screen only</option><option value=panel>Panel only</option></select>"
  "<h2>Personalities that grow</h2><small>Every few conversations each character reflects and keeps short notes: running jokes, what you enjoy, "
  "the tone that works. Its core self and every safety rule stay. Ask \"what have you learned about me?\" or \"reset your personality\".</small>"
  "<label>Personality growth</label><select name=growth><option value=''>keep current</option><option value=on>On (default)</option><option value=off>Off</option></select>"
  "<h2>Flirty mood</h2><small>The characters may tease you with a playful, charming compliment and a matching face. "
  "Only with the household's recognised adults (you and your partner), never with children, guests or unknown voices.</small>"
  "<label>Flirty mood</label><select name=flirt><option value=''>keep current</option><option value=on>On (default)</option><option value=off>Off</option></select>"
  "<h2>Avatars</h2><small>Each character's living face. Any character can wear any skin.</small>"
  "<label>Altheon</label><select name=skin_altheon>" SKIN_OPTS
  "<label>Buddy</label><select name=skin_buddy>" SKIN_OPTS
  "<label>Bob</label><select name=skin_bob>" SKIN_OPTS
  "<label>Faye</label><select name=skin_faye>" SKIN_OPTS
  "<label>Maya</label><select name=skin_maya>" SKIN_OPTS
  "<label>Cassie</label><select name=skin_cassie>" SKIN_OPTS
  "<h2>Home Assistant (optional)</h2><label>URL</label><input name=ha_url placeholder='http://homeassistant.local:8123'>"
  "<label>Long-lived token</label><input name=ha_token type=password>"
  "<h2>This setup page</h2><label>New setup Wi-Fi password (8+ characters)</label><input name=setup_pass type=password>"
  "<button>Save and restart</button></form></main>";

static esp_err_t h_root(httpd_req_t *r){ httpd_resp_send(r,FORM,HTTPD_RESP_USE_STRLEN); return ESP_OK; }

static void urldecode(char *s){ char *o=s; for(char *p=s;*p;p++){
    if(*p=='+')*o++=' '; else if(*p=='%'&&p[1]&&p[2]){int v; sscanf(p+1,"%2x",&v);*o++=v;p+=2;} else *o++=*p; } *o=0; }

static esp_err_t h_save(httpd_req_t *r){
    // API keys + URLs make this form ~1-2 KB: read it all (static: httpd stack is small).
    static char buf[3072];
    size_t want = r->content_len < sizeof buf - 1 ? r->content_len : sizeof buf - 1, got = 0;
    while (got < want) {
        int n = httpd_req_recv(r, buf + got, want - got);
        if (n <= 0) return ESP_FAIL;
        got += (size_t)n;
    }
    buf[got] = 0;
    char ssid[64]="",pass[64]="";
    char *s=strstr(buf,"ssid="); char *p=strstr(buf,"pass=");
    if (s && (s==buf || s[-1]=='&')) { s+=5; char *e=strchr(s,'&'); size_t l=e?(size_t)(e-s):strlen(s); if(l<sizeof ssid){memcpy(ssid,s,l);ssid[l]=0;} }
    if (p && (p==buf || p[-1]=='&')) { p+=5; char *e=strchr(p,'&'); size_t l=e?(size_t)(e-p):strlen(p); if(l<sizeof pass){memcpy(pass,p,l);pass[l]=0;} }
    urldecode(ssid); urldecode(pass);
    if (N.cfg.on_setup_form) N.cfg.on_setup_form(buf, N.cfg.ctx);   // keys, relay, home -> NVS
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_send(r,"<meta name=viewport content='width=device-width'><body style='font:18px system-ui;padding:24px'>"
                      "Saved. Altheon is restarting and will connect to your Wi-Fi.</body>",HTTPD_RESP_USE_STRLEN);
    if(ssid[0]) altheon_net_add_network(ssid,pass);
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();                                                   // come back up with the new settings
    return ESP_OK;
}

esp_err_t altheon_net_start_provisioning(void) {
    wifi_config_t ap = {0};
    strncpy((char*)ap.ap.ssid, N.cfg.ap_ssid?N.cfg.ap_ssid:"Altheon-Setup", sizeof ap.ap.ssid-1);
    if (N.cfg.ap_pass && strlen(N.cfg.ap_pass)>=8){
        strncpy((char*)ap.ap.password,N.cfg.ap_pass,sizeof ap.ap.password-1);
        ap.ap.authmode=WIFI_AUTH_WPA2_PSK;
    } else ap.ap.authmode=WIFI_AUTH_OPEN;
    ap.ap.max_connection=2;
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP,&ap);

    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    if (httpd_start(&N.ap_httpd,&hc)==ESP_OK){
        httpd_uri_t root={.uri="/",.method=HTTP_GET,.handler=h_root};
        httpd_uri_t save={.uri="/save",.method=HTTP_POST,.handler=h_save};
        httpd_register_uri_handler(N.ap_httpd,&root);
        httpd_register_uri_handler(N.ap_httpd,&save);
    }
    ESP_LOGW(TAG,"provisioning AP '%s' up — join it and open http://192.168.4.1",
             N.cfg.ap_ssid?N.cfg.ap_ssid:"Altheon-Setup");
    return ESP_OK;
}

// --- init / start ------------------------------------------------------------
esp_err_t altheon_net_init(const altheon_net_config_t *cfg) {
    if (!cfg) return ESP_ERR_INVALID_ARG;
    memset(&N,0,sizeof N); N.cfg=*cfg; N.pending_switch = -1;
    if (nvs_flash_init()==ESP_ERR_NVS_NO_FREE_PAGES){ nvs_flash_erase(); nvs_flash_init(); }
    esp_netif_init(); esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta(); esp_netif_create_default_wifi_ap();
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&ic);
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi, NULL, NULL);
    ESP_LOGI(TAG,"init ok (relay=%s)", cfg->relay_url?cfg->relay_url:"none");
    return ESP_OK;
}

esp_err_t altheon_net_start(void) {
    if (N.started) return ESP_OK;
    N.started = true;
    if (net_count()==0) {
        ESP_LOGW(TAG,"no stored networks — starting provisioning");
        esp_wifi_set_mode(WIFI_MODE_APSTA); esp_wifi_start();
        return altheon_net_start_provisioning();
    }
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start(); // triggers STA_START -> connect
    xTaskCreate(relay_task,"altheon_relay",6144,NULL,5,&N.relay_task);
    return ESP_OK;
}

altheon_net_state_t altheon_net_state(void){ return N.state; }
bool altheon_net_is_online(void){ return N.state==ALTHEON_NET_ONLINE; }
