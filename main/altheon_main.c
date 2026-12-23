// altheon_main.c — wires all Altheon components together.
//
// Glue/example. TTS, LVGL display/touch bring-up, mic/STT and the wake-word
// engine are YOUR platform code, shown here as the hooks each component needs.

#include <string.h>
#include <math.h>
#include "esp_attr.h"
#ifndef EXT_RAM_BSS_ATTR
#define EXT_RAM_BSS_ATTR
#endif
#include <stdint.h>
#include <stdlib.h>
#include <ctype.h>
#include <strings.h>
#include <stdio.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "cJSON.h"
#include "altheon_bsp.h"

#include "altheon_emergency.h"
#include "altheon_notifiers.h"
#include "altheon_vision.h"
#include "altheon_detector_server.h"
#include "altheon_audio.h"
#include "altheon_gemini.h"
#include "altheon_xiaozhi.h"
#include "altheon_speaker.h"
#include "altheon_photo.h"
#include "esp_random.h"
#include "altheon_voices.h"
#include "altheon_flight.h"
#include "altheon_home.h"
#include "altheon_emotion.h"
#include "altheon_persona.h"
#include "altheon_netguard.h"
#include "altheon_router_backends.h"
#include "altheon_agent.h"
#include "altheon_ui.h"
#include "altheon_comms.h"
#include "altheon_comms_channels.h"
#include "altheon_care.h"
#include "altheon_net.h"
#include "altheon_bt.h"
#include "altheon_glasses.h"
#include "altheon_career.h"
#include "altheon_circle.h"
#include "altheon_doorstep.h"
#include "altheon_lesson.h"
#include "altheon_daily.h"
#include "altheon_ruview.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_sntp.h"
#include <time.h>
#include <math.h>
#include "altheon_region.h"
#include "altheon_config.h"
#include "nvs_flash.h"
#include "esp_system.h"
#include "esp_core_dump.h"
#include "esp_heap_caps.h"

#define TAG "altheon_main"

// Sample household (Marco, Giulia, Luca, Nonna + contacts + a pill reminder)
// for demos only. Real installs start empty: introduce people by voice
// ("Altheon, this is Giulia, my partner") and add contacts in the phone app.
#ifndef ALTHEON_DEMO_DATA
#define ALTHEON_DEMO_DATA 0
#endif

// ---- platform hooks (implement with your TTS / audio) -----------------------
static int64_t now_ms(void);
static void growth_after_turn(void);
static bool stage_mirror(const char *text, altheon_emotion_t emo);   // true: the screen speaks, panel stays quiet
static volatile bool s_lesson_on;
static void stage_push(cJSON *ev);
static void duet_end(void);
static const char *el_voice_for(altheon_persona_id_t p);
static void voice_mirror(const char *text);   // Altheon's voice on Bluetooth speakers / cameras
static void my_tts_speak(const char *text, void *ctx) {
    (void)ctx;
    altheon_emotion_t emo = altheon_emotion_take(text, &text);   // [laugh] / [sad] / [concerned] / [sarcastic]
    if (emo == ALTHEON_EMO_FLIRT && !altheon_persona_flirt_allowed()) emo = ALTHEON_EMO_NONE;   // adults of the house only
    if (s_lesson_on && (emo == ALTHEON_EMO_FLIRT || emo == ALTHEON_EMO_SMIRK)) emo = ALTHEON_EMO_NONE;   // students may be children
    {   // never smirk at someone who is down, worried or annoyed; don't repeat faces too often
        altheon_mood_t m = altheon_persona_mood();
        if (emo == ALTHEON_EMO_SMIRK && (m == ALTHEON_MOOD_DOWN || m == ALTHEON_MOOD_WORRIED || m == ALTHEON_MOOD_ANNOYED)) emo = ALTHEON_EMO_NONE;
        if (emo == ALTHEON_EMO_LAUGH && (m == ALTHEON_MOOD_DOWN || m == ALTHEON_MOOD_WORRIED)) emo = ALTHEON_EMO_NONE;
        static int64_t last_face; int64_t t = now_ms();
        if (emo && last_face && t - last_face < 12000 && emo != ALTHEON_EMO_WORRY) emo = ALTHEON_EMO_NONE;
        if (emo) last_face = t;
    }
    if (!text || !*text) return;
    if (emo) altheon_ui_set_feeling((altheon_ui_feeling_t)emo);      // same order
    ESP_LOGI(TAG, "[TTS] %s", text);
    voice_mirror(text);
    altheon_ui_show_message(text);
    if (stage_mirror(text, emo)) return;   // projector / TV / tablets speak it instead
    altheon_audio_speak(text);          // cloud TTS -> I2S (-> BT headset/car if connected)
    altheon_glasses_send_hud(text);     // caption on the glasses lens
}
// Persona hook: speak in the persona's language (tag selects TTS language).
static void persona_speak(const char *text, const char *tts_lang, void *ctx){
    (void)tts_lang; my_tts_speak(text, ctx);  // TTS engine auto-detects; tag kept for engines that need it
}
static altheon_persona_style_t s_style_now;      // our own copy: the caller's is gone when it returns
static const altheon_persona_style_t *s_style;   // last applied style (defined with apply_voice)
static void apply_voice(const altheon_persona_style_t *s);
// Persona hook: language changed -> update STT hint + on-screen locale.
static void on_lang_change(altheon_lang_id_t lang, const altheon_lang_desc_t *d, void *ctx){
    (void)lang; (void)ctx;
    // Auto mode: no hint, so Gemini detects whatever language is spoken.
    // Locked mode: hint the chosen language for better accuracy.
    altheon_audio_set_stt_language(altheon_persona_auto_language() ? NULL : d->stt_tag);
    altheon_ui_set_language(d->name, d->rtl);
    if (s_style) apply_voice(s_style);   // native voice for the new language
}
// STT detected the spoken language -> reply in it (automatic language mode).
static bool s_lang_heard;   // did STT name a language for this utterance?
static void on_stt_language(const char *lang, void *ctx){
    (void)ctx;
    altheon_persona_on_detected_language(lang);
    s_lang_heard = lang && lang[0];   // even outside the 12: trust it, don't guess
}
static int64_t s_turn_end;   // last answer finished: for 6 s no name is needed
// The agent from the owner's xiaozhi account: it hears, thinks and speaks there.
static bool s_xz_on;              // it is the active agent
static bool s_brain_xz;           // xiaozhi hears, thinks and speaks for the other characters too
static int s_link_slot = ALTHEON_XZ_MAIN;
// Which xiaozhi agent answers now; -1 = Gemini does.
static int xz_slot(void){ return s_xz_on ? ALTHEON_XZ_MAIN : s_brain_xz ? altheon_xz_slot_for(altheon_persona_active()) : -1; }
static void xz_select(void);
static void on_turn_done(void *ctx);
static const char *xz_name(void){ return altheon_config_get("xz_name", "Emily"); }
static bool called_word(const char *t, const char *w){
    size_t L = strlen(w);
    for (const char *q = t; L && *q; q++)
        if (!strncasecmp(q, w, L) && (q == t || !isalpha((unsigned char)q[-1])) && !isalpha((unsigned char)q[L])) return true;
    return false;
}
static bool on_overheard(const char *text, void *ctx){
    (void)ctx;
    if (altheon_xz_linked(ALTHEON_XZ_MAIN) && (called_word(text, xz_name()) || (!strcasecmp(xz_name(), "Emily") && (called_word(text, "emilie") || called_word(text, "emili") || called_word(text, "emely"))))) {
        if (!s_xz_on) xz_select();
        altheon_xz_talk(ALTHEON_XZ_MAIN, text);    // a whole conversation; then we listen for names again
        return false;
    }
    altheon_persona_id_t p = altheon_persona_called(text);
    if (p == ALTHEON_PERSONA_MAX) {
        bool follow = !s_xz_on && s_turn_end && now_ms() - s_turn_end < 6000;
        if (follow) altheon_ui_set_status(ALTHEON_UI_THINKING);
        return follow;
    }
    altheon_ui_set_status(ALTHEON_UI_THINKING);
    if (s_xz_on || p != altheon_persona_active()) { s_xz_on = false; altheon_persona_switch_quiet(p); }
    if (xz_slot() >= 0 && (altheon_xz_talk(xz_slot(), text) == ESP_OK || !altheon_config_ready())) return false;   // else Gemini answers
    return true;
}
// STT result -> hand to the agent (blocks on network; fine on the listen task).
static void on_transcript(const char *text, void *ctx){
    (void)ctx;
    // Speech recognition wasn't sure of the language: read it from the words.
    // Still unsure (a lone "ok") -> keep the language of the conversation.
    if (!s_lang_heard && altheon_persona_auto_language()) {
        const char *g = altheon_persona_guess_language(text);
        if (g) { ESP_LOGI(TAG, "language from words: %s", g); altheon_persona_on_detected_language(g); }
    }
    s_lang_heard = false;    // reset for the next utterance
    duet_end();              // the user speaks again: back to one face
    { char said[96]; snprintf(said, sizeof said, "You: %.88s", text); altheon_ui_show_message(said); }
    altheon_persona_observe_user(text);   // their mood (joking, down, worried...) shapes the reply and the face
    altheon_agent_submit_utterance(text);
    s_turn_end = now_ms();
    growth_after_turn();     // every few conversations the character reflects and grows
}
// What the panel is doing, and what went wrong, always visible on screen.
static void on_ai_problem(const char *msg, void *ctx){ (void)ctx; ESP_LOGW(TAG, "%s", msg); altheon_ui_show_message(msg); altheon_ui_set_status(altheon_audio_always() ? ALTHEON_UI_LISTENING : ALTHEON_UI_IDLE); }
static void on_heard(void *ctx){ (void)ctx; altheon_ui_set_status(ALTHEON_UI_THINKING); }
static void on_nothing(void *ctx){ (void)ctx; altheon_ui_show_message("I didn't hear anything. Tap the face, wait for \"Listening\", then speak."); }
static void on_turn_done(void *ctx){ (void)ctx; altheon_ui_set_status(altheon_audio_always() ? ALTHEON_UI_LISTENING : ALTHEON_UI_IDLE); }
// Connectivity status -> on-screen line (works on home Wi-Fi, hotspot, hotel).
static void clock_start(void);
static void on_net_state(altheon_net_state_t s, const char *ip, void *ctx){
    (void)ip; (void)ctx;
    if (s == ALTHEON_NET_ONLINE) clock_start();     // real time for alarms and reminders
    altheon_ui_set_net(
        s==ALTHEON_NET_ONLINE   ? "Online" :
        s==ALTHEON_NET_CAPTIVE  ? "Wi-Fi portal — finish login" :
        s==ALTHEON_NET_CONNECTING ? "Connecting..." : "Offline");
}
// A command pushed from the relay while Altheon is remote-controlled.
static void on_remote_cmd(const char *json, void *ctx){
    (void)ctx; ESP_LOGW(TAG, "[REMOTE] %s", json);
    cJSON *r = cJSON_Parse(json);
    if (!r) return;
    const char *type = cJSON_GetStringValue(cJSON_GetObjectItem(r,"type"));
    if (type && !strcmp(type,"add_wifi")) {
        // A network the user explicitly SHARED from their phone (not scraped).
        // No auto-switch — just saves for future reconnect attempts.
        const char *ssid = cJSON_GetStringValue(cJSON_GetObjectItem(r,"ssid"));
        const char *pass = cJSON_GetStringValue(cJSON_GetObjectItem(r,"pass"));
        if (ssid && *ssid) {
            altheon_net_add_network(ssid, pass?pass:"");
            ESP_LOGW(TAG, "added shared network '%s'", ssid);
        }
    } else if (type && !strcmp(type,"network_beacon")) {
        // Phone says: "I just connected to <ssid> with priority <p>".
        // User already gave consent on the phone. Altheon switches if the
        // network is significantly better than the current one.
        const char *ssid = cJSON_GetStringValue(cJSON_GetObjectItem(r,"ssid"));
        const char *pass = cJSON_GetStringValue(cJSON_GetObjectItem(r,"pass"));
        cJSON *pj = cJSON_GetObjectItem(r,"priority");
        int priority = pj ? (int)pj->valuedouble : ALTHEON_NET_PRIO_KNOWN;
        if (ssid && *ssid) {
            esp_err_t e = altheon_net_on_beacon(ssid, pass, priority);
            ESP_LOGW(TAG, "network_beacon ssid='%s' prio=%d → %s",
                     ssid, priority, e==ESP_OK?"ok":"ignored");
        }
    } else if (type && !strcmp(type,"circle_ack")) {
        // A circle member pressed 1/2 or said yes/no on the group call.
        altheon_circle_on_ack(cJSON_GetStringValue(cJSON_GetObjectItem(r,"member")),
                             cJSON_GetStringValue(cJSON_GetObjectItem(r,"status")));
    } else if (type && !strcmp(type,"circle_consent")) {
        cJSON *y=cJSON_GetObjectItem(r,"yes");
        altheon_circle_on_consent(cJSON_GetStringValue(cJSON_GetObjectItem(r,"phone")), cJSON_IsTrue(y));
    } else if (type && !strcmp(type,"circle_message")) {
        // A member asked something on the call ("Is she conscious?") -> the
        // agent answers everyone with the circle_say tool.
        const char *who=cJSON_GetStringValue(cJSON_GetObjectItem(r,"member"));
        const char *txt=cJSON_GetStringValue(cJSON_GetObjectItem(r,"text"));
        bool priv=cJSON_IsTrue(cJSON_GetObjectItem(r,"private"));
        bool answered=cJSON_IsTrue(cJSON_GetObjectItem(r,"answered_by_relay"));
        if (who && txt && !answered) {
            char u[384];
            if (priv)   // private call/chat: don't broadcast one person's question to everyone
                snprintf(u,sizeof u,"[Private emergency-circle message from %s]: %s. They already got a holding answer. "
                         "Use circle_say ONLY for a fact useful to everyone (e.g. her condition); never repeat their words.",who,txt);
            else
                snprintf(u,sizeof u,"[Emergency circle call — %s asks]: %s. Answer them with circle_say, briefly and factually.",who,txt);
            altheon_agent_submit_utterance(u);
        } else if (who && txt) {
            ESP_LOGI(TAG,"circle: %s asked privately, relay AI answered", who);
        }
    }
    // else: route to agent as if spoken, or handle other structured actions.
    cJSON_Delete(r);
}
// Setup page (http://192.168.4.1 on the "Altheon-Setup" Wi-Fi) -> NVS settings.
static void on_setup_form(const char *body, void *ctx){ (void)ctx; altheon_config_apply_form(body); }
// Settings-derived strings (filled at boot from NVS, must outlive init).
static char s_jobs_url[200];
static const char *cfg_relay(void){ return altheon_config_get("relay_url", ""); }

// Bluetooth audio (headset/speaker/car) status.
static char s_bt_dev[32];                 // the panel's own Bluetooth connection (headphones, car...)
static volatile bool s_home_now;          // refresh the home page devices right away
static SemaphoreHandle_t s_home_mx;
static void on_bt_state(altheon_bt_state_t s, const altheon_bt_device_t *d, void *ctx){
    (void)ctx; ESP_LOGI(TAG, "[BT] state=%d dev=%s", s, d?d->name:"");
    if (s == ALTHEON_BT_CONNECTED && d) snprintf(s_bt_dev, sizeof s_bt_dev, "%s", d->name[0] ? d->name : d->addr);
    else if (s == ALTHEON_BT_DISCONNECTED) s_bt_dev[0] = 0;
    s_home_now = true;
}
static void on_bt_found(const altheon_bt_device_t *d, void *ctx){
    (void)ctx; ESP_LOGI(TAG, "[BT] found %s (%s)", d->name, d->addr);
}
// Tap the face on the screen: a beep, then listen.
// (The "Altheon"/"Buddy" voice wake word needs the optional esp-sr models.)
static void talk_task(void *arg){
    (void)arg;
    int slot = xz_slot();
    if (slot >= 0 && altheon_net_is_online()) {
        if (altheon_audio_listening()) { vTaskDelete(NULL); return; }       // one listener at a time
        altheon_audio_chime();
        if (altheon_xz_talk(slot, NULL) != ESP_FAIL || s_xz_on || !altheon_config_ready()) { vTaskDelete(NULL); return; }
        // xiaozhi can't be reached: Gemini helps out
    }
    if (s_brain_xz && slot < 0 && !altheon_config_ready()) { on_ai_problem("Press PWR and tap \"+ xiaozhi\" to link your xiaozhi account.", NULL); vTaskDelete(NULL); return; }
    if (!altheon_config_ready()) {
        on_ai_problem("Add your Gemini key: hold the face for 2 seconds.", NULL); vTaskDelete(NULL); return;
    }
    if (!altheon_net_is_online()) {
        on_ai_problem("No internet. Tap Wi-Fi below to connect.", NULL); vTaskDelete(NULL); return;
    }
    altheon_audio_chime();                               // a beep instead of a spoken greeting: no waiting
    if (altheon_audio_listen() != ESP_OK) { ESP_LOGW(TAG, "already listening"); vTaskDelete(NULL); return; }
    altheon_ui_set_status(ALTHEON_UI_LISTENING);
    altheon_gemini_warm();                               // connect while the user is still speaking
    vTaskDelete(NULL);
}
static void on_tap_to_talk(void *ctx){
    (void)ctx;
    if (altheon_xz_busy()) { altheon_xz_stop(); return; }   // tap during a xiaozhi conversation: end it
    altheon_ui_listen_choice();               // "Tap to listen | Always listen"
    if (altheon_audio_always()) return;                  // already listening
                                             // runs in the LVGL task: hand off at once
    xTaskCreate(talk_task, "tap_talk", 12288, NULL, 5, NULL);
}
static void show_listen_mode(bool always){
    altheon_ui_show_message(always ? "Always listening. Say a name first, for example \"Altheon\" or \"Buddy\"." : "Tap the face to talk.");
    altheon_ui_set_status(always ? ALTHEON_UI_LISTENING : ALTHEON_UI_IDLE);
}
// Settings are written to flash: do it outside the screen's task.
typedef struct { int what, v; } panel_job_t;
static const char *const PID[ALTHEON_PERSONA_MAX];
static int s_volume = 70;
// Bluetooth speaker: a phone or computer opens our page and plays our sound (altheon_speaker).
static void speaker_page(bool open){
    char u[72]; const char *t;
    bool net = altheon_speaker_url(u, sizeof u);
    if (altheon_speaker_connected()) { u[0] = 0; t = "Connected. My voice plays on your phone or computer, and on the speaker it is paired with."; }
    else if (!net) t = "No network. Connect the Wi-Fi first.";
    else t = "1. Pair the speaker with a phone or computer on this Wi-Fi.\n2. Scan the code or type the address. Tap Start.\n3. Keep that page open.";
    altheon_ui_speaker_page(u, t, open);
}
static void speaker_connected(bool yes){ (void)yes; speaker_page(false); }
static bool speaker_start(void){
    static const altheon_speaker_cbs_t cb = { .on_connected = speaker_connected, .on_test = altheon_audio_chime };
    char k[17]; snprintf(k, sizeof k, "%s", altheon_config_get("spk_key", ""));
    if (strlen(k) != 6) {                                // short: a laptop user has to type it
        for (int i = 0; i < 6; i++) k[i] = "abcdefghjkmnpqrstuvwxyz23456789"[esp_random() % 31];
        k[6] = 0; altheon_config_set("spk_key", k);
    }
    return altheon_speaker_start(k, &cb) == ESP_OK;
}
static void speaker_on(int on){
    if (!on) { altheon_speaker_stop(); altheon_config_set("speaker", "off"); altheon_ui_show_message("My voice plays on this panel."); return; }
    if (!speaker_start()) { altheon_ui_speaker_page("", "This could not start. Restart the panel and try again.", true); return; }
    altheon_config_set("speaker", "on"); speaker_page(true);
}
static void panel_job(void *arg){
    panel_job_t j = *(panel_job_t *)arg; free(arg); char b[8];
    if (j.what == 'a' && j.v == ALTHEON_PERSONA_MAX) { altheon_xz_stop(); xz_select(); altheon_config_set("agent", "xiaozhi"); altheon_audio_chime(); }
    else if (j.what == 'a') { altheon_xz_stop(); s_xz_on = false; altheon_persona_switch_quiet((altheon_persona_id_t)j.v); altheon_config_set("agent", PID[j.v]); altheon_audio_chime(); }
    else if (j.what == 'l') {
        altheon_xz_stop(); for (int i = 0; i < 100 && altheon_xz_busy(); i++) vTaskDelay(pdMS_TO_TICKS(50));
        altheon_audio_set_always(j.v); altheon_config_set("listen_mode", j.v ? "always" : "tap"); show_listen_mode(j.v); }
    else if (j.what == 'b') speaker_on(j.v);
    else if (j.what == 'x') { altheon_xz_stop(); s_brain_xz = j.v; altheon_config_set("brain", j.v ? "xiaozhi" : "gemini");
        if (j.v && xz_slot() < 0) altheon_ui_show_message("Now link xiaozhi: tap \"+ xiaozhi\", or hold an agent."); }
    else if (j.what == 'k') altheon_xz_link_start(j.v);
    else if (j.what == 'm') { altheon_audio_set_mic(j.v); snprintf(b, sizeof b, "%d", j.v); altheon_config_set("mic", b); }
    else if (j.what == 'v') { s_volume = j.v; altheon_bsp_set_volume(j.v); snprintf(b, sizeof b, "%d", j.v); altheon_config_set("volume", b); altheon_audio_chime(); }
    vTaskDelete(NULL);
}
static void panel_do(int what, int v){
    panel_job_t *j = malloc(sizeof *j); if (!j) return;
    j->what = what; j->v = v;
    if (xTaskCreate(panel_job, "panel_job", 5120, j, 4, NULL) != pdPASS) free(j);
}
static void xz_select(void){ s_xz_on = true; altheon_ui_set_skin("xiaozhi_pink"); altheon_ui_set_persona_name(xz_name()); }
static void xz_link(const char *code, const char *text, bool done){
    char t[200]; snprintf(t, sizeof t, "%s%s%s", s_link_slot < ALTHEON_PERSONA_MAX ? altheon_persona_display_name(s_link_slot) : "", s_link_slot < ALTHEON_PERSONA_MAX ? "'s own xiaozhi agent.\n" : "", text);
    altheon_ui_link_page(code, t, done);
    if (done && s_link_slot == ALTHEON_XZ_MAIN) altheon_gemini_extra_name(xz_name());
    if (done) { if (s_link_slot != ALTHEON_XZ_MAIN && !s_brain_xz) panel_do('x', 1); panel_do('a', s_link_slot); }
}
static void xz_state(altheon_xz_state_t s){
    if (s == ALTHEON_XZ_IDLE) on_turn_done(NULL);
    else altheon_ui_set_status(s == ALTHEON_XZ_LISTENING ? ALTHEON_UI_LISTENING : s == ALTHEON_XZ_THINKING ? ALTHEON_UI_THINKING : ALTHEON_UI_SPEAKING);
}
static void xz_text(const char *t, bool user){ char m[96]; snprintf(m, sizeof m, "%s%.88s", user ? "You: " : "", t); altheon_ui_show_message(m); }
static void xz_emotion(const char *e){
    static const struct { const char *k; altheon_ui_feeling_t f; } M[] = {
        {"laughing",ALTHEON_FEEL_LAUGH},{"funny",ALTHEON_FEEL_LAUGH},{"silly",ALTHEON_FEEL_LAUGH},
        {"happy",ALTHEON_FEEL_HAPPY},{"loving",ALTHEON_FEEL_HAPPY},{"delicious",ALTHEON_FEEL_HAPPY},{"relaxed",ALTHEON_FEEL_HAPPY},
        {"sad",ALTHEON_FEEL_SAD},{"crying",ALTHEON_FEEL_SAD},{"embarrassed",ALTHEON_FEEL_WORRY},{"confused",ALTHEON_FEEL_WORRY},
        {"angry",ALTHEON_FEEL_ANGRY},{"surprised",ALTHEON_FEEL_SURPRISE},{"shocked",ALTHEON_FEEL_SURPRISE},
        {"winking",ALTHEON_FEEL_WINK},{"kissy",ALTHEON_FEEL_FLIRT},{"cool",ALTHEON_FEEL_SMIRK},{"confident",ALTHEON_FEEL_SMIRK} };
    for (unsigned i = 0; i < sizeof M / sizeof M[0]; i++) if (!strcmp(e, M[i].k)) {
        bool no = M[i].f == ALTHEON_FEEL_FLIRT && !altheon_persona_flirt_allowed();      // adults of the house only
        altheon_ui_set_feeling(no ? ALTHEON_FEEL_HAPPY : M[i].f); return;
    }
}
static void xz_problem(const char *t){ altheon_ui_show_message(t); }
static void panel_held(int i);
static void panel_agent(int i){
    if (i < ALTHEON_PERSONA_MAX || altheon_xz_linked(ALTHEON_XZ_MAIN)) { panel_do('a', i); return; }
    panel_held(i);
}
static void panel_brain(bool on){ panel_do('x', on); }
static void panel_held(int i){
    s_link_slot = i;
    if (altheon_net_is_online()) panel_do('k', i);
    else altheon_ui_link_page("", "No internet. Connect the Wi-Fi first.", false);
}
static void panel_always(bool on){ if (on && !altheon_config_ready()) { on_ai_problem("Add your Gemini key: hold the face for 2 seconds.", NULL); return; } panel_do('l', on); }
static void panel_speaker(bool on){ panel_do('b', on); }
static void panel_mic(int m){ panel_do('m', m); }
static void panel_volume(int v){ panel_do('v', v); }
static void open_setup(void *ctx);
static void panel_phone(void){ open_setup(NULL); }
static char s_fault[96];
static void panel_info(altheon_ui_panel_info_t *o){
    static const char *const NAMES[] = { "Altheon","Buddy","Bob","Faye","Maya","Cassie" };
    for (int i = 0; i < ALTHEON_PERSONA_MAX; i++) o->agents[i] = NAMES[i];
    o->agents[ALTHEON_PERSONA_MAX] = altheon_xz_linked(ALTHEON_XZ_MAIN) ? xz_name() : "+ xiaozhi";
    o->xiaozhi = s_brain_xz; for (int i = 0; i < ALTHEON_UI_AGENTS; i++) o->own[i] = altheon_xz_linked(i);
    o->agent = s_xz_on ? ALTHEON_PERSONA_MAX : (int)altheon_persona_active(); o->volume = s_volume; o->always_listen = altheon_audio_always(); o->mic = altheon_audio_mic();
    int h, t, v; altheon_audio_timing(&h, &t, &v);
    int n = snprintf(o->status, sizeof o->status, "Gemini key: %s.  ", altheon_config_ready() ? "saved" : "missing");
    if (h) n += snprintf(o->status + n, sizeof o->status - n, "Last answer: hearing %d.%d s, thinking %d.%d s, voice %d.%d s.", h/1000, h%1000/100, t/1000, t%1000/100, v/1000, v%1000/100);
    if (altheon_speaker_connected() && n < (int)sizeof o->status) n += snprintf(o->status + n, sizeof o->status - n, " Sound: on your phone or computer.");
    if (s_fault[0] && n < (int)sizeof o->status) snprintf(o->status + n, sizeof o->status - n, "\n%s", s_fault);
    o->ruview_active = altheon_ruview_is_active();
    snprintf(o->ruview_ip, sizeof o->ruview_ip, "%s", altheon_ruview_server_ip());
}
// RuView and Altheon never run at the same time (see altheon_ruview.h for why):
// switching to RuView quiets the mic first; switching back resumes it.
static void panel_ruview_toggle(void){
    if (altheon_ruview_is_active()) {
        altheon_ruview_exit();
        if (!strcmp(altheon_config_get("listen_mode", "tap"), "always")) altheon_audio_set_always(true);
        altheon_ui_show_message("RuView sensing stopped. Altheon is listening again.");
        return;
    }
    if (!altheon_ruview_server_ip()[0]) {
        altheon_ui_show_message("Hold the RuView button first to set its server's address.");
        return;
    }
    altheon_audio_set_always(false);                 // stop the mic from starting a new Gemini exchange
    if (altheon_ruview_enter() != ESP_OK) {
        altheon_ui_show_message("Could not start RuView sensing. Check the server address and that it's running.");
        if (!strcmp(altheon_config_get("listen_mode", "tap"), "always")) altheon_audio_set_always(true);
        return;
    }
    altheon_ui_show_message("RuView sensing on. Altheon's mic and voice are paused until you switch back.");
}
static void panel_ruview_set_ip(const char *ip){ altheon_ruview_set_server_ip(ip); }
// Side buttons: BOOT = next agent, PWR = control panel.
static void on_key(altheon_key_t k){
    if (k == ALTHEON_KEY_PWR) altheon_ui_panel_toggle();
    else {
        int n = ALTHEON_PERSONA_MAX + (altheon_xz_linked(ALTHEON_XZ_MAIN) ? 1 : 0);
        panel_do('a', ((s_xz_on ? ALTHEON_PERSONA_MAX : (int)altheon_persona_active()) + 1) % n);
    }
}
// Reopen the setup page later (long-press the face, or "Altheon, open setup").
static void open_setup(void *ctx){
    (void)ctx;
    altheon_net_setup_invite();
    altheon_ui_setup_show();
}
// ---- Wi-Fi screen (tap the connection line at the bottom) --------------------
static void wifi_found(const altheon_net_ap_t *a, int n, void *ctx) {
    (void)ctx;
    altheon_ui_wifi_ap_t *u = n > 0 ? calloc(n, sizeof *u) : NULL;
    if (n > 0 && !u) n = -1;
    for (int i = 0; i < n; i++) {
        snprintf(u[i].ssid, sizeof u[i].ssid, "%s", a[i].ssid); u[i].rssi = a[i].rssi;
        u[i].secure = a[i].secure; u[i].supported = a[i].supported; u[i].saved = a[i].saved; u[i].current = a[i].current;
    }
    altheon_ui_wifi_list(u, n);
    free(u);
}
static void wifi_joined(altheon_net_join_result_t r, const char *ssid, void *ctx) {
    (void)ctx;
    altheon_ui_wifi_result(r == ALTHEON_JOIN_OK, r == ALTHEON_JOIN_BAD_PASSWORD, ssid,
        r == ALTHEON_JOIN_OK ? "Connected" : r == ALTHEON_JOIN_BAD_PASSWORD ? "Wrong password. Try again." :
        r == ALTHEON_JOIN_NOT_FOUND ? "Network not found. Is it 2.4 GHz?" : "Could not connect. Try again.");
}
static void wifi_qr(const char *text, void *ctx) { (void)ctx; altheon_ui_wifi_qr(text); }
static void wifi_ui_open(bool open) { if (!open) altheon_net_share_stop(); altheon_net_hold(open); }
static void wifi_ui_scan(void) { altheon_net_scan(wifi_found, NULL); }
static void wifi_ui_join(const char *ssid, const char *pass) {
    if (altheon_net_join(ssid, pass, wifi_joined, NULL) != ESP_OK)
        altheon_ui_wifi_result(false, false, ssid, "Could not connect. Try again.");
}
static void wifi_ui_share(bool on) { if (on) altheon_net_share_start(wifi_qr, wifi_joined, NULL); else altheon_net_share_stop(); }
static void wifi_ui_page(void) { altheon_net_setup_invite(); }

// "Volume up" / "volume 80" / "quieter"
static int tool_set_volume(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    cJSON *lv=cJSON_GetObjectItem(a,"level"); cJSON *st=cJSON_GetObjectItem(a,"step");
    if (lv && cJSON_IsNumber(lv)) s_volume = lv->valueint;
    else if (st && cJSON_IsNumber(st)) s_volume += st->valueint;
    if (s_volume < 0) s_volume = 0;
    if (s_volume > 100) s_volume = 100;
    esp_err_t e = altheon_bsp_set_volume(s_volume);
    snprintf(out,n,"{\"ok\":%s,\"volume\":%d}", e==ESP_OK?"true":"false", s_volume);
    cJSON_Delete(a); return 0;
}
static const char *const PID[ALTHEON_PERSONA_MAX] = { "altheon","buddy","bob","faye","maya","cassie" };
static bool ci_has(const char *h, const char *n);
static void on_speaker_level(float lv, void *ctx){ (void)ctx; altheon_ui_set_level(lv); }
// "Where is flight AZ610?" — live position from open ADS-B data (adsb.lol).
static altheon_server_detector_cfg_t s_vision;   // defined with its defaults further down
static char s_door_base[160];                   // home hub address (vision service); defined again below
// Home page devices: heaters + every connected wireless device, from Home
// Assistant (refresh every 30 s; new devices appear by themselves) plus the
// panel's own Bluetooth connection.
static altheon_ha_cfg_t s_ha;           // Home Assistant (filled from settings at boot)
static altheon_home_item_t s_home[ALTHEON_HOME_MAX]; static int s_home_n;
// Occupancy per camera zone (from the vision service) and manual temperature holds.
typedef struct { char zone[24]; int people; int64_t seen_ms; } zone_occ_t;
static zone_occ_t s_occ[ALTHEON_MAX_CAMERAS];
// Is anyone home? 1 yes, 0 nobody, -1 unknown. "Nobody" is only trusted once a
// phone has been seen on the home network before (so a home without phone
// tracking never mistakes a visitor for an intruder).
static volatile int s_anyone_home = -1;
static bool s_phone_ever;
static int64_t s_known_seen_ms;     // a household member recognised by a camera
typedef struct { char entity[48]; int64_t at_ms; float target; } heat_hold_t;
static heat_hold_t s_hold[8];
static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void on_occupancy(const char *zone, int people, void *ctx) {
    (void)ctx; int free_i = -1;
    xSemaphoreTake(s_home_mx, portMAX_DELAY);
    for (int i = 0; i < ALTHEON_MAX_CAMERAS; i++) {
        if (!s_occ[i].zone[0]) { if (free_i < 0) free_i = i; continue; }
        if (!strcmp(s_occ[i].zone, zone)) { free_i = i; break; }
    }
    if (free_i >= 0) {
        zone_occ_t *o = &s_occ[free_i];
        int was = o->zone[0] ? o->people : 0;
        snprintf(o->zone, sizeof o->zone, "%s", zone); o->people = people;
        if (people > 0) o->seen_ms = now_ms();
        if ((was > 0) != (people > 0)) s_home_now = true;          // someone came in / the room emptied
    }
    xSemaphoreGive(s_home_mx);
}
static void heat_hold_set(const char *entity, float t) {
    int k = 0; int64_t oldest = INT64_MAX;
    for (int i = 0; i < 8; i++) {
        if (!strcmp(s_hold[i].entity, entity)) { k = i; break; }
        if (s_hold[i].at_ms < oldest) { oldest = s_hold[i].at_ms; k = i; }
    }
    snprintf(s_hold[k].entity, sizeof s_hold[k].entity, "%s", entity); s_hold[k].at_ms = now_ms(); s_hold[k].target = t;
}
static altheon_heat_cfg_t heat_cfg(void) {
    altheon_heat_cfg_t c = { .on = strcmp(altheon_config_get("heat_auto", "on"), "off") != 0,
        .comfort = strtof(altheon_config_get("heat_comfort", "21"), NULL), .eco = strtof(altheon_config_get("heat_eco", "18"), NULL),
        .away = strtof(altheon_config_get("heat_away", "16"), NULL), .empty_min = 15, .hold_min = 120 };
    return c;
}
// Decide each heater's temperature from who is where; send only real changes.
static void heat_follow_people(altheon_home_item_t *it, int n) {
    altheon_heat_cfg_t c = heat_cfg();
    int64_t t = now_ms(); bool home = false;
    for (int i = 0; i < n; i++) if (it[i].phone) { home = true; s_phone_ever = true; }
    for (int z = 0; z < ALTHEON_MAX_CAMERAS; z++) if (s_occ[z].zone[0] && s_occ[z].seen_ms && t - s_occ[z].seen_ms < 30 * 60000LL) home = true;
    if (s_known_seen_ms && t - s_known_seen_ms < 30 * 60000LL) home = true;
    s_anyone_home = home ? 1 : (s_phone_ever ? 0 : -1);
    for (int i = 0; i < n; i++) {
        altheon_home_item_t *h = &it[i];
        if (h->kind != AH_HEATER || isnan(h->target)) continue;          // thermostats only
        long seen = -1; int people = -1;
        for (int z = 0; z < ALTHEON_MAX_CAMERAS; z++)
            if (s_occ[z].zone[0] && altheon_heat_zone_match(h, s_occ[z].zone)) {
                people = people < 0 ? s_occ[z].people : people + s_occ[z].people;
                if (s_occ[z].seen_ms) { long ago = (long)(t - s_occ[z].seen_ms); if (seen < 0 || ago < seen) seen = s_occ[z].people > 0 ? 0 : ago; }
            }
        h->people = (signed char)(people > 99 ? 99 : people);
        long manual = -1; float mt = NAN;
        for (int k = 0; k < 8; k++) if (!strcmp(s_hold[k].entity, h->entity) && s_hold[k].at_ms) { manual = (long)(t - s_hold[k].at_ms); mt = s_hold[k].target; }
        if (!c.on || people < 0) { h->mode = manual >= 0 && manual < c.hold_min * 60000L ? 'm' : 0; continue; }   // no camera for this room
        float want = altheon_heat_target(&c, seen, home, manual, mt, &h->mode);
        if (h->mode != 'm' && (fabsf(want - h->target) >= 0.25f || !h->on)) {
            if (altheon_home_call(s_ha.base_url, s_ha.token, h, "set", want) == ESP_OK) {
                ESP_LOGI(TAG, "heating %s -> %.1f (%s)", h->name, want, h->mode == 'c' ? "people in the room" : h->mode == 'e' ? "room empty" : "nobody home");
                h->target = want; h->on = true;
            }
        }
    }
}
static void home_publish(void) {
    EXT_RAM_BSS_ATTR static altheon_home_item_t all[ALTHEON_HOME_MAX]; int n = 0;   // home_task only
    xSemaphoreTake(s_home_mx, portMAX_DELAY);
    for (int i = 0; i < s_home_n && n < ALTHEON_HOME_MAX - 1; i++) all[n++] = s_home[i];
    xSemaphoreGive(s_home_mx);
    if (s_bt_dev[0]) {                                     // the panel's own Bluetooth link
        altheon_home_item_t b = { .kind = AH_BT, .on = true, .temp = NAN, .target = NAN };
        snprintf(b.entity, sizeof b.entity, "bt:%s", s_bt_dev); snprintf(b.name, sizeof b.name, "%s", s_bt_dev);
        all[n++] = b;
    }
    altheon_ui_set_devices(all, n);
}
static void home_task(void *arg) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(8000));
    for (;;) {
        EXT_RAM_BSS_ATTR static altheon_home_item_t got[ALTHEON_HOME_MAX]; int n = 0;
        memset(got, 0, sizeof got);
        if (s_ha.token && s_ha.token[0] && altheon_home_refresh(s_ha.base_url, s_ha.token, got, ALTHEON_HOME_MAX, &n) == ESP_OK) {
            heat_follow_people(got, n);
            xSemaphoreTake(s_home_mx, portMAX_DELAY); memcpy(s_home, got, sizeof got); s_home_n = n; xSemaphoreGive(s_home_mx);
        }
        home_publish();
        for (int i = 0; i < 30 && !s_home_now; i++) vTaskDelay(pdMS_TO_TICKS(1000));
        s_home_now = false;
    }
}
static bool home_get(const char *entity, altheon_home_item_t *it) {
    bool ok = false;
    xSemaphoreTake(s_home_mx, portMAX_DELAY);
    for (int i = 0; i < s_home_n; i++) if (!strcmp(s_home[i].entity, entity)) { *it = s_home[i]; ok = true; break; }
    xSemaphoreGive(s_home_mx);
    return ok;
}
typedef struct { altheon_home_item_t it; char action[8]; float v; } home_job_t;
static void home_job(void *arg) {
    home_job_t *j = arg;
    altheon_home_call(s_ha.base_url, s_ha.token, &j->it, j->action, j->v);
    free(j); vTaskDelay(pdMS_TO_TICKS(1500)); s_home_now = true; vTaskDelete(NULL);
}
// A tap on the home page (runs in the UI task: do the network call elsewhere).
static void on_device_tap(const char *entity, const char *action, float v, void *ctx) {
    (void)ctx; home_job_t *j = calloc(1, sizeof *j);
    if (!j || !home_get(entity, &j->it)) { free(j); return; }
    snprintf(j->action, sizeof j->action, "%s", action); j->v = v;
    if (!strcmp(action, "set")) heat_hold_set(entity, v);        // by hand: keep it for 2 hours
    if (xTaskCreate(home_job, "home_job", 6144, j, 4, NULL) != pdPASS) free(j);
}
// "Turn the heating on in the living room" / "set the bathroom heater to 22"
static int tool_control_heater(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *room=cJSON_GetStringValue(cJSON_GetObjectItem(a,"room"));
    const char *act=cJSON_GetStringValue(cJSON_GetObjectItem(a,"action"));
    const cJSON *t=cJSON_GetObjectItem(a,"temperature");
    altheon_home_item_t it; bool found=false;
    xSemaphoreTake(s_home_mx, portMAX_DELAY);
    const altheon_home_item_t *h=altheon_home_find(s_home,s_home_n,room,AH_HEATER);
    if (h) { it=*h; found=true; }
    xSemaphoreGive(s_home_mx);
    if (act && !strncmp(act,"auto_",5)) {
        altheon_config_set("heat_auto", !strcmp(act,"auto_on")?"on":"off"); s_home_now = true;
        snprintf(out,n,"{\"ok\":true,\"heating_follows_people\":%s}", !strcmp(act,"auto_on")?"true":"false");
    }
    else if (!s_ha.token || !s_ha.token[0]) snprintf(out,n,"{\"ok\":false,\"note\":\"connect Home Assistant on the setup page first\"}");
    else if (!found) snprintf(out,n,"{\"ok\":false,\"note\":\"no heater found%s%s\"}",room?" for ":"",room?room:"");
    else {
        bool off = act && !strcmp(act,"off");
        const char *ac = off ? "off" : cJSON_IsNumber(t) ? "set" : "on";
        float v = cJSON_IsNumber(t) ? (float)t->valuedouble : NAN;
        esp_err_t e = altheon_home_call(s_ha.base_url, s_ha.token, &it, ac, v);
        if (e == ESP_OK && !strcmp(ac, "set")) heat_hold_set(it.entity, v);
        s_home_now = true;
        snprintf(out,n,"{\"ok\":%s,\"heater\":\"%s\",\"action\":\"%s\"%s}",e==ESP_OK?"true":"false",it.name,ac,
                 e==ESP_ERR_INVALID_ARG?",\"note\":\"that heater cannot do this (temperatures 5-30 °C)\"":"");
    }
    cJSON_Delete(a); return 0;
}
// "What's connected?" / "Is the heating on?"
static int tool_home_devices(const char *args,char *out,size_t n,void *u){
    (void)u; (void)args;
    int k=snprintf(out,n,"{\"devices\":[");
    xSemaphoreTake(s_home_mx, portMAX_DELAY);
    for (int i=0;i<s_home_n && k<(int)n-120;i++){ char d[112]; altheon_home_describe(&s_home[i],d,sizeof d); k+=snprintf(out+k,n-k,"%s\"%s\"",i?",":"",d); }
    xSemaphoreGive(s_home_mx);
    if (s_bt_dev[0] && k<(int)n-80) k+=snprintf(out+k,n-k,"%s\"%s (Bluetooth, connected to the panel)\"",k>13?",":"",s_bt_dev);
    snprintf(out+k,n-k,"]%s}", (!s_ha.token||!s_ha.token[0])?",\"note\":\"Home Assistant not connected: only the panel's own Bluetooth is known\"":"");
    return 0;
}
// ---- every camera and every Bluetooth speaker (through the home hub) --------
// The panel's chip has Bluetooth Low Energy only (no audio), so speakers are
// driven by the computer that runs the vision service ("home hub").
static int hub_get(const char *path, char *out, size_t n) {
    if (!s_door_base[0]) { snprintf(out, n, "{\"error\":\"no home hub: set the vision service address on the setup page\"}"); return 0; }
    if (altheon_vision_get(s_door_base, s_vision.token, path, out, n) < 0) snprintf(out, n, "{\"error\":\"home hub not reachable\"}");
    return 0;
}
static int hub_post(const char *path, cJSON *body, char *out, size_t n) {
    if (!s_door_base[0]) { snprintf(out, n, "{\"error\":\"no home hub: set the vision service address on the setup page\"}"); return 0; }
    char *js = cJSON_PrintUnformatted(body);
    if (!js || altheon_vision_post(s_door_base, s_vision.token, path, js, out, n) < 0) snprintf(out, n, "{\"error\":\"home hub not reachable\"}");
    cJSON_free(js); return 0;
}
static int tool_cameras(const char *args,char *out,size_t n,void *u){ (void)args; (void)u; return hub_get("/cameras", out, n); }
static int tool_look_camera(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args), *b=cJSON_CreateObject();
    const char *cam=cJSON_GetStringValue(cJSON_GetObjectItem(a,"camera")), *q=cJSON_GetStringValue(cJSON_GetObjectItem(a,"question"));
    cJSON_AddStringToObject(b,"camera",cam&&*cam?cam:"all"); if (q) cJSON_AddStringToObject(b,"question",q);
    hub_post("/camera/look", b, out, n); cJSON_Delete(a); cJSON_Delete(b); return 0;
}
static void speakers_play(const char *clip) {        // smart speakers in Home Assistant
    if (!clip || !s_ha.token || !s_ha.token[0]) return;
    char ent[ALTHEON_HOME_MAX][64]; int m = 0;
    xSemaphoreTake(s_home_mx, portMAX_DELAY);
    for (int i = 0; i < s_home_n && m < ALTHEON_HOME_MAX; i++)
        if (!strncmp(s_home[i].entity, "media_player.", 13)) snprintf(ent[m++], 64, "%s", s_home[i].entity);
    xSemaphoreGive(s_home_mx);
    for (int i = 0; i < m; i++) altheon_home_play_url(s_ha.base_url, s_ha.token, ent[i], clip);
}
static int announce(const char *text, const char *to, char *out, size_t n) {
    cJSON *b=cJSON_CreateObject();
    const altheon_lang_desc_t *d = altheon_persona_lang_desc(altheon_persona_active_lang());
    cJSON_AddStringToObject(b,"text",text); cJSON_AddStringToObject(b,"to",to);
    cJSON_AddStringToObject(b,"lang",d&&d->stt_tag?d->stt_tag:"en");
    hub_post("/announce", b, out, n); cJSON_Delete(b);
    if (!strcmp(to,"all")) {
        cJSON *r=cJSON_Parse(out);
        speakers_play(cJSON_GetStringValue(cJSON_GetObjectItem(r,"clip")));
        cJSON_Delete(r);
    }
    return 0;
}
static int tool_announce(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *t=cJSON_GetStringValue(cJSON_GetObjectItem(a,"text")), *to=cJSON_GetStringValue(cJSON_GetObjectItem(a,"to"));
    if (!t||!*t) snprintf(out,n,"{\"error\":\"what should I say?\"}");
    else announce(t, to&&*to?to:"all", out, n);
    cJSON_Delete(a); return 0;
}
static int tool_bt_audio(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *act=cJSON_GetStringValue(cJSON_GetObjectItem(a,"action")), *mac=cJSON_GetStringValue(cJSON_GetObjectItem(a,"device"));
    if (!act || !strcmp(act,"list")) hub_get("/bt/devices", out, n);
    else if (!strcmp(act,"scan")) hub_get("/bt/devices?scan=1", out, n);
    else if ((!strcmp(act,"connect") || !strcmp(act,"disconnect")) && mac) {
        cJSON *b=cJSON_CreateObject(); cJSON_AddStringToObject(b,"mac",mac);
        hub_post(!strcmp(act,"connect")?"/bt/connect":"/bt/disconnect", b, out, n); cJSON_Delete(b);
        s_home_now = true;
    } else snprintf(out,n,"{\"error\":\"action: list, scan, connect or disconnect (with device = its address)\"}");
    cJSON_Delete(a); return 0;
}
// Mirror everything the panel says onto the Bluetooth speakers (and cameras),
// per the "voice_out" setting: panel (default) / bluetooth / everywhere.
static QueueHandle_t s_mirror_q;
static void mirror_task(void *arg) {
    (void)arg; char *t; static char r[600];
    for (;;) if (xQueueReceive(s_mirror_q, &t, portMAX_DELAY) == pdTRUE) {
        const char *mode = altheon_config_get("voice_out", "panel");
        announce(t, !strcmp(mode, "everywhere") ? "all" : "bluetooth", r, sizeof r);
        free(t);
    }
}
static void voice_mirror(const char *text) {
    const char *mode = altheon_config_get("voice_out", "panel");
    if (!text || !*text || !strcmp(mode, "panel") || !s_door_base[0]) return;
    if (!s_mirror_q) {
        s_mirror_q = xQueueCreate(4, sizeof(char *));
        if (!s_mirror_q || xTaskCreate(mirror_task, "voice_mirror", 6144, NULL, 3, NULL) != pdPASS) return;
    }
    char *c = strdup(text);
    if (c && xQueueSend(s_mirror_q, &c, 0) != pdTRUE) free(c);    // never block the voice
}

// ---- characters talking to each other ("Buddy, do you agree?") -------------
// The active character (host) brings another one in: that character answers in
// its own voice and face, then the host reacts. discuss_with alternates them.
static volatile int s_duet_host = -1, s_duet_guest = -1;     // two characters on screen, facing each other
static void duet_end(void) {
    if (s_duet_host < 0) return;
    s_duet_host = s_duet_guest = -1;
    cJSON *e = cJSON_CreateObject(); cJSON_AddStringToObject(e, "type", "duet_end"); stage_push(e);
}
static int guest_line(altheon_persona_id_t guest, altheon_persona_id_t host, const char *ask, char *said, size_t n) {
    EXT_RAM_BSS_ATTR static char sys[5200]; EXT_RAM_BSS_ATTR static char ctx[2600];
    char recent[1800];
    altheon_agent_recent(recent, sizeof recent, 8);
    if (altheon_persona_guest_prompt(guest, host, sys, sizeof sys)) return -1;
    snprintf(ctx, sizeof ctx, "The conversation so far:\n%s\n%s, %s",
             recent, altheon_persona_display_name(host), ask);
    if (altheon_agent_complete(sys, ctx, said, n) != ESP_OK) return -1;
    if (s_duet_host < 0 || (s_duet_host != (int)host && s_duet_guest != (int)host)) { s_duet_host = host; s_duet_guest = guest; }
    altheon_persona_switch_quiet(guest);          // its voice and its face on the panel
    my_tts_speak(said, NULL);
    altheon_persona_switch_quiet(host);
    return 0;
}
static int tool_ask_character(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *who=cJSON_GetStringValue(cJSON_GetObjectItem(a,"character")), *q=cJSON_GetStringValue(cJSON_GetObjectItem(a,"question"));
    altheon_persona_id_t host=altheon_persona_active(), g=altheon_persona_find(who);
    char said[700];
    if (g>=ALTHEON_PERSONA_MAX) snprintf(out,n,"{\"error\":\"no character called %s (Altheon, Buddy, Bob, Faye, Maya, Cassie)\"}", who?who:"");
    else if (g==host) snprintf(out,n,"{\"error\":\"that is you\"}");
    else if (guest_line(g, host, q&&*q?q:"what do you think?", said, sizeof said)) snprintf(out,n,"{\"error\":\"%s could not answer right now\"}", altheon_persona_display_name(g));
    else { cJSON *r=cJSON_CreateObject(); cJSON_AddStringToObject(r,"character",altheon_persona_display_name(g)); cJSON_AddStringToObject(r,"said",said);
           cJSON_AddStringToObject(r,"note","already spoken aloud in their voice; react briefly, don't repeat it");
           char *js=cJSON_PrintUnformatted(r); snprintf(out,n,"%s",js?js:"{}"); cJSON_free(js); cJSON_Delete(r); }
    cJSON_Delete(a); return 0;
}
static int tool_discuss(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *who=cJSON_GetStringValue(cJSON_GetObjectItem(a,"character")), *topic=cJSON_GetStringValue(cJSON_GetObjectItem(a,"topic"));
    cJSON *rn=cJSON_GetObjectItem(a,"rounds"); int rounds=cJSON_IsNumber(rn)?rn->valueint:2; if (rounds<1||rounds>3) rounds=2;
    altheon_persona_id_t host=altheon_persona_active(), g=altheon_persona_find(who);
    if (g>=ALTHEON_PERSONA_MAX||g==host||!topic) { snprintf(out,n,"{\"error\":\"name another character and a topic\"}"); cJSON_Delete(a); return 0; }
    EXT_RAM_BSS_ATTR static char log[2000]; EXT_RAM_BSS_ATTR static char said[700]; EXT_RAM_BSS_ATTR static char ask[900]; EXT_RAM_BSS_ATTR static char hsys[5200];
    size_t o=snprintf(log,sizeof log,"Discussion about %s: ", topic);
    snprintf(ask,sizeof ask,"let's discuss this for the user: %s. What's your view?", topic);
    for (int r=0;r<rounds;r++){
        if (guest_line(g, host, ask, said, sizeof said)) break;
        o+=snprintf(log+o,sizeof log>o?sizeof log-o:0,"%s: %s | ", altheon_persona_display_name(g), said); if (o>=sizeof log) o=sizeof log-1;
        if (r==rounds-1) break;                      // the host has the last word through the normal reply
        // host answers back in its own voice
        if (altheon_persona_guest_prompt(host, g, hsys, sizeof hsys)) break;
        char ctx[1200]; snprintf(ctx,sizeof ctx,"Topic: %s\n%s just said: %s\nAnswer %s.", topic, altheon_persona_display_name(g), said, altheon_persona_display_name(g));
        if (altheon_agent_complete(hsys, ctx, said, sizeof said)!=ESP_OK) break;
        my_tts_speak(said, NULL);
        o+=snprintf(log+o,sizeof log>o?sizeof log-o:0,"%s: %s | ", altheon_persona_display_name(host), said); if (o>=sizeof log) o=sizeof log-1;
        snprintf(ask,sizeof ask,"you said earlier on '%s'; %s replied: %s. Your answer?", topic, altheon_persona_display_name(host), said);
    }
    cJSON *rj=cJSON_CreateObject(); cJSON_AddStringToObject(rj,"transcript",log);
    cJSON_AddStringToObject(rj,"note","all lines were spoken aloud; close the discussion in one or two sentences");
    char *js=cJSON_PrintUnformatted(rj); snprintf(out,n,"%s",js?js:"{}"); cJSON_free(js); cJSON_Delete(rj);
    cJSON_Delete(a); return 0;
}
// ---- the stage: Altheon on projectors, smart TVs, PCs, tablets, phones -------
// A web page on the home hub plays the character videos on the screen and gets
// what to say from here (no video stream, so no lag). See services/vision-service.
static volatile bool s_reply_to_room;          // last words came from the stage room: listen there after replying
static int hub_post_str(const char *path, const char *json, char *out, size_t n) {
    if (!s_door_base[0]) return -1;
    return altheon_vision_post(s_door_base, s_vision.token, path, json, out, n);
}
static bool stage_mirror(const char *text, altheon_emotion_t emo) {
    if (strcmp(altheon_config_get("stage", "off"), "on") || !s_door_base[0]) return false;
    const char *mode = altheon_config_get("projector_voice", "both");     // panel | projector | both
    altheon_persona_id_t p = altheon_persona_active();
    const altheon_lang_desc_t *d = altheon_persona_lang_desc(altheon_persona_active_lang());
    const char *sk = altheon_emotion_skin(emo);
    bool screen_speaks = strcmp(mode, "panel") != 0;
    cJSON *b = cJSON_CreateObject();
    cJSON_AddStringToObject(b, "persona", PID[p]);
    cJSON_AddStringToObject(b, "text", text);
    cJSON_AddStringToObject(b, "emotion", sk ? sk + 5 : "");            // "live_laugh" -> "laugh"
    cJSON_AddStringToObject(b, "lang", d && d->stt_tag ? d->stt_tag : "en");
    cJSON_AddBoolToObject(b, "speak", screen_speaks);
    const char *vid = el_voice_for(p);
    if (vid) cJSON_AddStringToObject(b, "voice", vid);
    cJSON_AddBoolToObject(b, "listen", s_reply_to_room && !s_lesson_on);
    if (s_duet_host >= 0 && s_duet_guest >= 0) {          // both on the screens, facing each other
        cJSON *d2 = cJSON_AddObjectToObject(b, "duet");
        cJSON_AddStringToObject(d2, "host", PID[s_duet_host]); cJSON_AddStringToObject(d2, "guest", PID[s_duet_guest]);
    }
    char *js = cJSON_PrintUnformatted(b); cJSON_Delete(b);
    char r[160]; int st = js ? hub_post_str("/stage/say", js, r, sizeof r) : -1;
    cJSON_free(js);
    s_reply_to_room = false;
    if (st != 200 || strcmp(mode, "projector")) return false;            // panel speaks too (or the hub is away)
    cJSON *o = cJSON_Parse(r);
    double secs = o ? cJSON_GetNumberValue(cJSON_GetObjectItem(o, "seconds")) : 0;
    double screens = o ? cJSON_GetNumberValue(cJSON_GetObjectItem(o, "screens")) : 0;
    cJSON_Delete(o);
    if (!(secs > 0) || !(screens > 0)) return false;                    // no screen open or no voice: panel speaks
    vTaskDelay(pdMS_TO_TICKS((int)(secs * 1000) + 300));                 // keep the conversation's pace
    return true;
}
static void stage_push(cJSON *ev) {          // takes ownership
    cJSON *b = cJSON_CreateObject(); cJSON_AddItemToObject(b, "event", ev);
    char *js = cJSON_PrintUnformatted(b); cJSON_Delete(b);
    char r[96]; if (js) hub_post_str("/stage/push", js, r, sizeof r);
    cJSON_free(js);
}
static int tool_projector(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *act=cJSON_GetStringValue(cJSON_GetObjectItem(a,"action")), *dev=cJSON_GetStringValue(cJSON_GetObjectItem(a,"device")),
               *how=cJSON_GetStringValue(cJSON_GetObjectItem(a,"method"));
    if (!act || !strcmp(act,"list")) hub_post_str("/projectors", "{}", out, n);
    else if (!strcmp(act,"show")) {
        cJSON *b=cJSON_CreateObject(); cJSON_AddStringToObject(b,"ip",dev?dev:""); cJSON_AddStringToObject(b,"method",how&&*how?how:"auto");
        char *js=cJSON_PrintUnformatted(b); cJSON_Delete(b);
        if (hub_post_str("/projector/open", js, out, n) == 200) altheon_config_set("stage","on");
        cJSON_free(js);
    } else if (!strcmp(act,"stop")) {
        cJSON *b=cJSON_CreateObject(); cJSON_AddStringToObject(b,"ip",dev?dev:"");
        char *js=cJSON_PrintUnformatted(b); cJSON_Delete(b);
        hub_post_str("/projector/close", js, out, n); cJSON_free(js);
        altheon_config_set("stage","off");
    } else snprintf(out,n,"{\"error\":\"action: list, show or stop\"}");
    if (!s_door_base[0]) snprintf(out,n,"{\"error\":\"no home hub: set the vision service address on the setup page\"}");
    cJSON_Delete(a); return 0;
}

// ---- lessons for students, on every screen at once --------------------------
static QueueHandle_t s_lesson_q;                 // students' spoken questions during a lesson
static volatile int s_answers[ALTHEON_LESSON_QUIZ][4];
typedef struct { char topic[160], audience[80]; int minutes; bool quiz; } lesson_req_t;
static void lesson_answer_questions(const altheon_lesson_t *L, int upto) {
    char *qtext;
    while (s_lesson_q && xQueueReceive(s_lesson_q, &qtext, 0) == pdTRUE) {
        static char sys[1200], ans[700];
        snprintf(sys, sizeof sys, "You are %s, teaching a lesson called '%s'; you just covered: %s. A student asks a question. "
                 "Answer in 1 to 3 short, kind, accurate sentences at the students' level; if it's off topic, answer briefly and come back to the lesson. "
                 "Students may be children: nothing unsafe, no personal questions.",
                 altheon_persona_display_name(altheon_persona_active()), L->title, upto >= 0 ? L->step[upto].title : L->title);
        if (altheon_agent_complete(sys, qtext, ans, sizeof ans) == ESP_OK) my_tts_speak(ans, NULL);
        free(qtext);
    }
}
static void lesson_task(void *arg) {
    lesson_req_t req = *(lesson_req_t *)arg; free(arg);
    EXT_RAM_BSS_ATTR static altheon_lesson_t L; EXT_RAM_BSS_ATTR static char sys[2400]; EXT_RAM_BSS_ATTR static char plan[12000];
    const altheon_lang_desc_t *d = altheon_persona_lang_desc(altheon_persona_active_lang());
    if (altheon_lesson_plan_prompt(sys, sizeof sys, altheon_persona_display_name(altheon_persona_active()), req.topic,
                                   req.audience, req.minutes, req.quiz, d ? d->name : "English")
        || altheon_agent_complete_ex(sys, "Write the lesson now.", plan, sizeof plan, 3000) != ESP_OK
        || !altheon_lesson_parse(plan, &L)) {
        my_tts_speak("[concerned] I couldn't prepare that lesson right now. Shall we try again in a moment?", NULL);
        s_lesson_on = false; vTaskDelete(NULL); return;
    }
    for (int i = 0; i < L.n_steps && s_lesson_on; i++) {
        cJSON *ev = cJSON_CreateObject(); cJSON_AddStringToObject(ev,"type","slide");
        cJSON_AddStringToObject(ev,"title", i == 0 && L.title[0] ? L.title : L.step[i].title);
        cJSON *pts = cJSON_AddArrayToObject(ev,"points");
        for (int k = 0; k < L.step[i].n_points; k++) cJSON_AddItemToArray(pts, cJSON_CreateString(L.step[i].points[k]));
        stage_push(ev);
        my_tts_speak(L.step[i].say, NULL);
        lesson_answer_questions(&L, i);
    }
    int right_total = 0, asked = 0;
    for (int i = 0; i < L.n_quiz && s_lesson_on; i++) {
        memset((void *)s_answers[i], 0, sizeof s_answers[i]);
        cJSON *ev = cJSON_CreateObject(); cJSON_AddStringToObject(ev,"type","quiz"); cJSON_AddNumberToObject(ev,"n",i);
        cJSON_AddStringToObject(ev,"question",L.quiz[i].question); cJSON_AddNumberToObject(ev,"answer",L.quiz[i].answer);
        cJSON *op = cJSON_AddArrayToObject(ev,"options");
        for (int k = 0; k < L.quiz[i].n_options; k++) cJSON_AddItemToArray(op, cJSON_CreateString(L.quiz[i].options[k]));
        stage_push(ev);
        char q[900]; altheon_lesson_quiz_speech(&L.quiz[i], i + 1, q, sizeof q); my_tts_speak(q, NULL);
        vTaskDelay(pdMS_TO_TICKS(15000));                          // time to tap an answer on the screens
        int tot = 0, ok = s_answers[i][L.quiz[i].answer];
        for (int k = 0; k < 4; k++) tot += s_answers[i][k];
        char res[600];
        if (tot) snprintf(res, sizeof res, "%s%d of %d got it right. The answer is %c: %s. %s", ok * 2 >= tot ? "[laugh] " : "",
                          ok, tot, "ABCD"[L.quiz[i].answer], L.quiz[i].options[L.quiz[i].answer], L.quiz[i].explain);
        else snprintf(res, sizeof res, "The answer is %c: %s. %s", "ABCD"[L.quiz[i].answer], L.quiz[i].options[L.quiz[i].answer], L.quiz[i].explain);
        my_tts_speak(res, NULL);
        right_total += ok; asked += tot;
        lesson_answer_questions(&L, L.n_steps - 1);
    }
    if (L.wrap[0]) my_tts_speak(L.wrap, NULL);
    lesson_answer_questions(&L, L.n_steps - 1);
    cJSON *end = cJSON_CreateObject(); cJSON_AddStringToObject(end,"type","lesson_end"); stage_push(end);
    ESP_LOGI(TAG, "lesson '%s' done: %d/%d quiz answers right", L.title, right_total, asked);
    s_lesson_on = false;
    vTaskDelete(NULL);
}
static int tool_teach(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *topic=cJSON_GetStringValue(cJSON_GetObjectItem(a,"topic")), *aud=cJSON_GetStringValue(cJSON_GetObjectItem(a,"audience")),
               *act=cJSON_GetStringValue(cJSON_GetObjectItem(a,"action"));
    cJSON *mi=cJSON_GetObjectItem(a,"minutes"), *qz=cJSON_GetObjectItem(a,"quiz");
    if (act && !strcmp(act,"stop")) { s_lesson_on=false; snprintf(out,n,"{\"stopped\":true}"); cJSON_Delete(a); return 0; }
    if (!topic||!*topic) { snprintf(out,n,"{\"error\":\"what topic?\"}"); cJSON_Delete(a); return 0; }
    if (s_lesson_on) { snprintf(out,n,"{\"error\":\"a lesson is already running\"}"); cJSON_Delete(a); return 0; }
    if (!s_lesson_q) s_lesson_q = xQueueCreate(6, sizeof(char *));
    lesson_req_t *r = calloc(1, sizeof *r);
    if (!r) { cJSON_Delete(a); return 0; }
    snprintf(r->topic,sizeof r->topic,"%s",topic); snprintf(r->audience,sizeof r->audience,"%s",aud?aud:"");
    r->minutes = cJSON_IsNumber(mi) ? mi->valueint : 6; r->quiz = !cJSON_IsFalse(qz);
    s_lesson_on = true;
    if (xTaskCreate(lesson_task, "lesson", 12288, r, 4, NULL) != pdPASS) { free(r); s_lesson_on=false; snprintf(out,n,"{\"error\":\"no memory\"}"); }
    else {
        if (s_door_base[0] && strcmp(altheon_config_get("stage","off"),"on")) altheon_config_set("stage","on");
        snprintf(out,n,"{\"started\":true,\"note\":\"say in one sentence that the lesson is starting on the screens and students can join from a tablet or phone with the link shown on the projector\"}");
    }
    cJSON_Delete(a); return 0;
}
// Words heard in the projector room / on a student's tablet, and quiz taps.
static void on_room(const char *type, const char *text, int qn, int choice, void *ctx) {
    (void)ctx;
    if (!strcmp(type, "answer")) {
        if (qn >= 0 && qn < ALTHEON_LESSON_QUIZ && choice >= 0 && choice < 4) s_answers[qn][choice]++;
        return;
    }
    if (s_lesson_on && s_lesson_q) {                           // a student's question: answered between slides
        char *c = strdup(text);
        if (c && xQueueSend(s_lesson_q, &c, 0) != pdTRUE) free(c);
        return;
    }
    duet_end();
    s_reply_to_room = true;                                     // answer there, then listen there again
    altheon_persona_observe_user(text);
    altheon_agent_submit_utterance(text);
    growth_after_turn();
}

// ---- everyday assistant: clock, timers, alarms, reminders, lists, routines --
// Everything people ask Alexa for, kept on the panel (NVS) and rung by the panel,
// with the voice mirrored to the screens and speakers chosen in the settings.
static void door_notify(const char *text);
EXT_RAM_BSS_ATTR static altheon_dues_t s_dues; EXT_RAM_BSS_ATTR static altheon_lists_t s_lists; EXT_RAM_BSS_ATTR static altheon_routines_t s_routines;   // in PSRAM
static SemaphoreHandle_t s_daily_mx;
static bool clock_ok(void) { time_t t = time(NULL); struct tm lt; localtime_r(&t, &lt); return lt.tm_year >= 124; }
static void clock_start(void) {
    static bool started;
    setenv("TZ", altheon_config_get("tz", "CET-1CEST,M3.5.0,M10.5.0/3"), 1); tzset();
    if (started) return;
    started = true;
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org"); esp_sntp_setservername(1, "time.google.com");
    esp_sntp_init();
}
static void daily_save(void) {
    EXT_RAM_BSS_ATTR static char buf[6000]; nvs_handle_t h;
    if (nvs_open("daily", NVS_READWRITE, &h) != ESP_OK) return;
    if (!altheon_dues_to_json(&s_dues, buf, sizeof buf)) nvs_set_str(h, "dues", buf);
    if (!altheon_lists_to_json(&s_lists, buf, sizeof buf)) nvs_set_str(h, "lists", buf);
    if (!altheon_routines_to_json(&s_routines, buf, sizeof buf)) nvs_set_str(h, "routines", buf);
    nvs_commit(h); nvs_close(h);
}
static void daily_load(void) {
    EXT_RAM_BSS_ATTR static char buf[6000]; nvs_handle_t h; size_t len;
    if (nvs_open("daily", NVS_READONLY, &h) != ESP_OK) return;
    len = sizeof buf; if (nvs_get_str(h, "dues", buf, &len) == ESP_OK) altheon_dues_from_json(&s_dues, buf);
    len = sizeof buf; if (nvs_get_str(h, "lists", buf, &len) == ESP_OK) altheon_lists_from_json(&s_lists, buf);
    len = sizeof buf; if (nvs_get_str(h, "routines", buf, &len) == ESP_OK) altheon_routines_from_json(&s_routines, buf);
    nvs_close(h);
}
static void daily_task(void *arg) {
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (!clock_ok()) continue;
        time_t now = time(NULL); int ids[6], n;
        char say[6][220]; int ns = 0; char run[3][40]; int nr = 0; bool changed = false;
        xSemaphoreTake(s_daily_mx, portMAX_DELAY);
        n = altheon_dues_fire(&s_dues, now, ids, 6);
        for (int i = 0; i < n; i++) {
            altheon_due_t *x = altheon_dues_get(&s_dues, ids[i]); if (!x) continue;
            changed = true;
            if (x->kind == AD_ROUTINE) { if (nr < 3) snprintf(run[nr++], 40, "%s", x->label); if (!x->days) altheon_dues_remove(&s_dues, x->id); continue; }
            struct tm lt; localtime_r(&now, &lt);
            if (x->kind == AD_TIMER) snprintf(say[ns++], 220, "Your %s timer is done.", x->label[0] ? x->label : "");
            else if (x->kind == AD_ALARM) snprintf(say[ns++], 220, "It's %02d:%02d. %s Time to get up.", lt.tm_hour, lt.tm_min, x->label);
            else snprintf(say[ns++], 220, "Reminder: %s.", x->label);
        }
        for (int i = 0; i < s_dues.n && ns < 6; i++) {      // still ringing: again every 30 s, up to 6 times
            altheon_due_t *x = &s_dues.item[i];
            if (!x->ringing || x->kind == AD_REMINDER) continue;
            if ((now - x->at) % 30 == 0 && ++x->rings <= 6 && x->rings > 1)
                snprintf(say[ns++], 220, x->kind == AD_TIMER ? "The %s timer is still ringing. Say stop." : "Wake up! It's time. Say stop or snooze.", x->label);
            if (x->rings > 6) { x->ringing = false; if (!x->days) { altheon_dues_remove(&s_dues, x->id); i--; } changed = true; }
        }
        if (changed) daily_save();
        xSemaphoreGive(s_daily_mx);
        for (int i = 0; i < ns; i++) {
            my_tts_speak(say[i], NULL);
            if (s_anyone_home == 0 && !strncmp(say[i], "Reminder", 8)) door_notify(say[i]);   // nobody home: text it
        }
        for (int i = 0; i < nr; i++) { char u[80]; snprintf(u, sizeof u, "Run my routine \"%s\" now.", run[i]); altheon_agent_submit_utterance(u); }
    }
}
static int tool_now(const char *args,char *out,size_t n,void *u){
    (void)args; (void)u;
    if (!clock_ok()) { snprintf(out,n,"{\"error\":\"the clock isn't set yet (no internet time)\"}"); return 0; }
    time_t t=time(NULL); struct tm lt; localtime_r(&t,&lt); char b[64]; strftime(b,sizeof b,"%A %d %B %Y, %H:%M",&lt);
    snprintf(out,n,"{\"local_time\":\"%s\"}",b); return 0;
}
static int tool_timer(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *act=cJSON_GetStringValue(cJSON_GetObjectItem(a,"action")), *kind=cJSON_GetStringValue(cJSON_GetObjectItem(a,"kind")),
               *label=cJSON_GetStringValue(cJSON_GetObjectItem(a,"label")), *at=cJSON_GetStringValue(cJSON_GetObjectItem(a,"time")),
               *days=cJSON_GetStringValue(cJSON_GetObjectItem(a,"repeat"));
    cJSON *mi=cJSON_GetObjectItem(a,"in_minutes"); cJSON *id=cJSON_GetObjectItem(a,"id");
    altheon_due_kind_t k = kind&&!strcmp(kind,"alarm")?AD_ALARM:kind&&!strcmp(kind,"reminder")?AD_REMINDER:AD_TIMER;
    time_t now=time(NULL);
    xSemaphoreTake(s_daily_mx, portMAX_DELAY);
    if (!act||!strcmp(act,"list")) altheon_dues_describe(&s_dues, now, out, n);
    else if (!strcmp(act,"stop")) snprintf(out,n,"{\"stopped\":%d}", altheon_dues_stop_ringing(&s_dues));
    else if (!strcmp(act,"snooze")) { cJSON *sm=cJSON_GetObjectItem(a,"in_minutes"); snprintf(out,n,"{\"snoozed\":%s}", altheon_dues_snooze(&s_dues,now,cJSON_IsNumber(sm)?sm->valueint:9)?"true":"false"); }
    else if (!strcmp(act,"cancel")) {
        int i = cJSON_IsNumber(id) ? id->valueint : altheon_dues_find(&s_dues, k, label);
        snprintf(out,n,"{\"cancelled\":%s}", i && altheon_dues_remove(&s_dues, i) ? "true" : "false");
    } else if (!strcmp(act,"set")) {
        time_t when = 0; uint8_t dm = altheon_daily_days(days);
        if (!clock_ok() && !cJSON_IsNumber(mi)) snprintf(out,n,"{\"error\":\"the clock isn't set yet\"}");
        else {
            if (cJSON_IsNumber(mi) && mi->valuedouble > 0 && mi->valuedouble <= 24*60*7) when = now + (time_t)(mi->valuedouble * 60);
            else if (at) when = altheon_daily_next(now, altheon_daily_hhmm(at), dm);
            int got = when ? altheon_dues_add(&s_dues, k, when, cJSON_IsNumber(mi) ? 0 : dm, label ? label : "") : -1;
            if (got > 0) { struct tm lt; char hm[24]; localtime_r(&when,&lt); strftime(hm,sizeof hm,"%a %H:%M",&lt);
                           snprintf(out,n,"{\"set\":true,\"id\":%d,\"goes_off\":\"%s\",\"in_minutes\":%d}", got, hm, (int)((when-now+59)/60)); }
            else snprintf(out,n,"{\"error\":\"give a time (e.g. 7:30) or in_minutes; at most %d at once\"}", ALTHEON_DAILY_ITEMS);
        }
    } else snprintf(out,n,"{\"error\":\"action: set, cancel, list, stop or snooze\"}");
    daily_save();
    xSemaphoreGive(s_daily_mx);
    cJSON_Delete(a); return 0;
}
static int tool_list(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *act=cJSON_GetStringValue(cJSON_GetObjectItem(a,"action")), *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"list"));
    cJSON *items=cJSON_GetObjectItem(a,"items");
    xSemaphoreTake(s_daily_mx, portMAX_DELAY);
    altheon_list_t *l = altheon_lists_get(&s_lists, name, act && !strcmp(act,"add"));
    int changed = 0;
    if (!l) snprintf(out,n,"{\"list\":\"%s\",\"items\":[]}", name?name:"shopping");
    else if (act && (!strcmp(act,"add") || !strcmp(act,"remove"))) {
        cJSON *it; cJSON_ArrayForEach(it, items) if (cJSON_IsString(it)) changed += !strcmp(act,"add") ? (altheon_list_add(l, it->valuestring) > 0) : altheon_list_remove(l, it->valuestring);
        snprintf(out,n,"{\"list\":\"%s\",\"changed\":%d,\"now_has\":%d}", l->name, changed, l->n);
    } else if (act && !strcmp(act,"clear")) { l->n = 0; changed = 1; snprintf(out,n,"{\"cleared\":\"%s\"}", l->name); }
    else {
        cJSON *r=cJSON_CreateObject(); cJSON_AddStringToObject(r,"list",l->name); cJSON *arr=cJSON_AddArrayToObject(r,"items");
        for (int i=0;i<l->n;i++) cJSON_AddItemToArray(arr, cJSON_CreateString(l->item[i]));
        if (act && !strcmp(act,"send")) {                    // to the owner's phone
            char msg[700]; int k = snprintf(msg, sizeof msg, "%s list:", l->name);
            for (int i=0;i<l->n && k < (int)sizeof msg - 70;i++) k += snprintf(msg+k, sizeof msg-k, "\n- %s", l->item[i]);
            const char *own = altheon_config_get("owner_phone","");
            cJSON_AddBoolToObject(r,"sent", own[0] && altheon_circle_alert(own, msg) == ESP_OK);
        }
        char *js=cJSON_PrintUnformatted(r); snprintf(out,n,"%s",js?js:"{}"); cJSON_free(js); cJSON_Delete(r);
    }
    if (changed) daily_save();
    xSemaphoreGive(s_daily_mx);
    cJSON_Delete(a); return 0;
}
static int tool_routine(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *act=cJSON_GetStringValue(cJSON_GetObjectItem(a,"action")), *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"name")),
               *steps=cJSON_GetStringValue(cJSON_GetObjectItem(a,"steps")), *at=cJSON_GetStringValue(cJSON_GetObjectItem(a,"time")),
               *days=cJSON_GetStringValue(cJSON_GetObjectItem(a,"repeat"));
    xSemaphoreTake(s_daily_mx, portMAX_DELAY);
    altheon_routine_t *r = name ? altheon_routine_find(&s_routines, name) : NULL;
    if (act && !strcmp(act,"save")) snprintf(out,n,"{\"saved\":%s}", altheon_routine_save(&s_routines,name,steps)>=0?"true":"false");
    else if (act && !strcmp(act,"delete")) snprintf(out,n,"{\"deleted\":%s}", altheon_routine_delete(&s_routines,name)?"true":"false");
    else if (act && !strcmp(act,"run")) {
        if (!r) snprintf(out,n,"{\"error\":\"no routine called %s\"}", name?name:"");
        else snprintf(out,n,"{\"do_these_steps_now_with_your_tools\":\"%s\"}", r->steps);
    } else if (act && !strcmp(act,"schedule")) {
        int mod = altheon_daily_hhmm(at); time_t when = r && clock_ok() ? altheon_daily_next(time(NULL), mod, altheon_daily_days(days)) : 0;
        int id = when ? altheon_dues_add(&s_dues, AD_ROUTINE, when, altheon_daily_days(days), r->name) : -1;
        snprintf(out,n, id > 0 ? "{\"scheduled\":true,\"id\":%d}" : "{\"error\":\"save the routine first and give a time like 22:30\"}", id);
    } else { altheon_routines_to_json(&s_routines, out, n); }
    daily_save();
    xSemaphoreGive(s_daily_mx);
    cJSON_Delete(a); return 0;
}
static int tool_home_control(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *dev=cJSON_GetStringValue(cJSON_GetObjectItem(a,"device")), *act=cJSON_GetStringValue(cJSON_GetObjectItem(a,"action"));
    cJSON *v=cJSON_GetObjectItem(a,"value");
    char ent[96] = "";
    if (dev && strchr(dev,'.') && !strchr(dev,' ')) snprintf(ent,sizeof ent,"%s",dev);           // an entity id
    else if (dev) {                                                                     // a name: look it up
        xSemaphoreTake(s_home_mx, portMAX_DELAY);
        const altheon_home_item_t *it = altheon_home_find(s_home, s_home_n, dev, (altheon_home_kind_t)-1);
        if (it) snprintf(ent,sizeof ent,"%s",it->entity);
        xSemaphoreGive(s_home_mx);
    }
    char path[96], body[200];
    if (!s_ha.token || !s_ha.token[0]) snprintf(out,n,"{\"error\":\"Home Assistant isn't connected (setup page)\"}");
    else if (!ent[0]) snprintf(out,n,"{\"error\":\"no device called %s; use home_devices to see names, or give its entity id (e.g. scene.good_night)\"}", dev?dev:"");
    else if (altheon_home_control_body(ent, act?act:"", cJSON_IsNumber(v)?(float)v->valuedouble:NAN, path,sizeof path, body,sizeof body))
        snprintf(out,n,"{\"error\":\"%s can't do '%s'%s\"}", ent, act?act:"", !strncmp(ent,"lock.",5)?" (doors are only locked by voice, never unlocked)":"");
    else { esp_err_t e = altheon_home_post(s_ha.base_url, s_ha.token, path, body); s_home_now = true;
           snprintf(out,n,"{\"done\":%s,\"device\":\"%s\"}", e==ESP_OK?"true":"false", ent); }
    cJSON_Delete(a); return 0;
}
static int https_get(const char *url, char *buf, size_t n) {
    esp_http_client_config_t c = { .url = url, .timeout_ms = 10000, .crt_bundle_attach = esp_crt_bundle_attach };
    esp_http_client_handle_t h = esp_http_client_init(&c); if (!h) return -1;
    int got = 0, st = -1;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h); st = esp_http_client_get_status_code(h);
        int r; while (got < (int)n - 1 && (r = esp_http_client_read(h, buf + got, (int)n - 1 - got)) > 0) got += r;
    }
    buf[got] = 0; esp_http_client_close(h); esp_http_client_cleanup(h);
    return st == 200 ? got : -1;
}
static void url_enc(const char *s, char *o, size_t n) {
    size_t k = 0;
    for (; s && *s && k + 4 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if (isalnum(c) || c == '-' || c == '_' || c == '.') o[k++] = (char)c; else k += (size_t)snprintf(o + k, n - k, "%%%02X", c);
    }
    o[k] = 0;
}
// What the task window on the screen says, from the forecast that was just fetched.
static const char *wmo_text(int c) {
    return c == 0 ? "clear" : c <= 2 ? "partly cloudy" : c == 3 ? "overcast" : c <= 48 ? "fog" : c <= 57 ? "drizzle" : c <= 67 ? "rain" : c <= 77 ? "snow" : c <= 82 ? "showers" : c <= 86 ? "snow" : "storm";
}
static void weather_window(const char *name, const char *json) {
    cJSON *f = cJSON_Parse(json); if (!f) return;
    cJSON *cur = cJSON_GetObjectItem(f, "current"), *d = cJSON_GetObjectItem(f, "daily");
    char body[200]; int k = 0; body[0] = 0;
    if (cur) k += snprintf(body + k, sizeof body - k, "Now %.0fC, %s, wind %.0f km/h",
                           cJSON_GetNumberValue(cJSON_GetObjectItem(cur, "temperature_2m")), wmo_text((int)cJSON_GetNumberValue(cJSON_GetObjectItem(cur, "weather_code"))),
                           cJSON_GetNumberValue(cJSON_GetObjectItem(cur, "wind_speed_10m")));
    cJSON *tm = cJSON_GetObjectItem(d, "time"), *mx = cJSON_GetObjectItem(d, "temperature_2m_max"), *mn = cJSON_GetObjectItem(d, "temperature_2m_min"),
          *wc = cJSON_GetObjectItem(d, "weather_code"), *pr = cJSON_GetObjectItem(d, "precipitation_probability_max");
    for (int i = 0; i < 4 && i < cJSON_GetArraySize(tm) && k < (int)sizeof body - 44; i++) {
        const char *day = cJSON_GetStringValue(cJSON_GetArrayItem(tm, i)); if (!day || strlen(day) < 10) continue;
        k += snprintf(body + k, sizeof body - k, "\n%s: %.0f to %.0fC, %s, rain %.0f%%", day + 5, cJSON_GetNumberValue(cJSON_GetArrayItem(mn, i)), cJSON_GetNumberValue(cJSON_GetArrayItem(mx, i)),
                      wmo_text((int)cJSON_GetNumberValue(cJSON_GetArrayItem(wc, i))), cJSON_GetNumberValue(cJSON_GetArrayItem(pr, i)));
    }
    char title[48]; snprintf(title, sizeof title, "Weather: %s", name);
    altheon_ui_task_page(title, body, NULL);
    cJSON_Delete(f);
}
static int tool_weather(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *place=cJSON_GetStringValue(cJSON_GetObjectItem(a,"place")); cJSON *dd=cJSON_GetObjectItem(a,"days");
    if (!place||!*place) place = altheon_config_get("address","");
    if (!place[0]) place = altheon_config_get("region","Rome");
    EXT_RAM_BSS_ATTR static char buf[6000]; char q[160], url[400];
    url_enc(place, q, sizeof q);
    snprintf(url, sizeof url, "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=1&format=json", q);
    cJSON *g = https_get(url, buf, sizeof buf) > 0 ? cJSON_Parse(buf) : NULL;
    cJSON *r0 = g ? cJSON_GetArrayItem(cJSON_GetObjectItem(g,"results"),0) : NULL;
    if (!r0) { snprintf(out,n,"{\"error\":\"couldn't find %s\"}", place); cJSON_Delete(g); cJSON_Delete(a); return 0; }
    double lat = cJSON_GetNumberValue(cJSON_GetObjectItem(r0,"latitude")), lon = cJSON_GetNumberValue(cJSON_GetObjectItem(r0,"longitude"));
    char name[80]; snprintf(name, sizeof name, "%s", cJSON_GetStringValue(cJSON_GetObjectItem(r0,"name")) ?: place);
    cJSON_Delete(g);
    int days = cJSON_IsNumber(dd) ? dd->valueint : 3; if (days < 1) days = 1; if (days > 7) days = 7;
    snprintf(url, sizeof url, "https://api.open-meteo.com/v1/forecast?latitude=%.3f&longitude=%.3f&current=temperature_2m,apparent_temperature,weather_code,wind_speed_10m,precipitation"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max&timezone=auto&forecast_days=%d", lat, lon, days);
    if (https_get(url, buf, sizeof buf) <= 0) { snprintf(out,n,"{\"error\":\"weather service not reachable\"}"); cJSON_Delete(a); return 0; }
    weather_window(name, buf);
    snprintf(out, n, "{\"place\":\"%s\",\"note\":\"weather_code is WMO (0 clear, 1-3 cloudy, 45 fog, 51-67 rain, 71-77 snow, 80-82 showers, 95-99 storm)\",\"forecast\":%.*s}",
             name, (int)(n > 300 ? n - 300 : 0), buf);
    cJSON_Delete(a); return 0;
}
// Amazon, eBay, Deliveroo: the panel cannot browse, so it shows a code; the phone opens the store's page.
// Nothing is bought here: the owner chooses and pays on the phone.
static int tool_shop(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *store=cJSON_GetStringValue(cJSON_GetObjectItem(a,"store")), *query=cJSON_GetStringValue(cJSON_GetObjectItem(a,"query")),
               *country=cJSON_GetStringValue(cJSON_GetObjectItem(a,"country"));
    if (!store || !query || !*query) { snprintf(out,n,"{\"error\":\"which store and what to look for?\"}"); cJSON_Delete(a); return 0; }
    const char *tz = altheon_config_get("tz", "CET-1CEST,M3.5.0,M10.5.0/3");
    const char *c = (country && *country) ? country : !strncmp(tz, "GMT0", 4) ? "uk" : "it";
    const char *tld = !strcmp(c,"uk") ? "co.uk" : !strcmp(c,"de") ? "de" : !strcmp(c,"fr") ? "fr" : !strcmp(c,"es") ? "es" : !strcmp(c,"com") ? "com" : "it";
    char q[128], url[176], q40[41]; snprintf(q40, sizeof q40, "%s", query); url_enc(q40, q, sizeof q);
    bool searched = true;
    if (!strcmp(store, "amazon")) snprintf(url, sizeof url, "https://www.amazon.%s/s?k=%s", tld, q);
    else if (!strcmp(store, "ebay")) snprintf(url, sizeof url, "https://www.ebay.%s/sch/i.html?_nkw=%s", tld, q);
    else if (!strcmp(store, "deliveroo")) { snprintf(url, sizeof url, "https://deliveroo.%s/", !strcmp(c,"uk") ? "co.uk" : !strcmp(c,"fr") ? "fr" : "it"); searched = false; }
    else { snprintf(out,n,"{\"error\":\"only amazon, ebay and deliveroo\"}"); cJSON_Delete(a); return 0; }
    char title[48], body[160];
    snprintf(title, sizeof title, "%s: %.20s", store, q40);
    snprintf(body, sizeof body, searched ? "Scan this with your phone camera to open the search. You choose and pay on the phone." : "Scan this with your phone, then type what you want in Deliveroo. You order on the phone.");
    altheon_ui_task_page(title, body, url);
    snprintf(out, n, "{\"shown\":true,\"note\":\"A code is on the screen for the owner's phone. You cannot buy or order anything yourself: they must choose and pay on their phone.\"}");
    cJSON_Delete(a); return 0;
}
static int tool_music(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *act=cJSON_GetStringValue(cJSON_GetObjectItem(a,"action")), *what=cJSON_GetStringValue(cJSON_GetObjectItem(a,"query")),
               *where=cJSON_GetStringValue(cJSON_GetObjectItem(a,"where"));
    if (act && !strcmp(act,"stop")) {
        hub_post_str("/music/stop", "{}", out, n);
        xSemaphoreTake(s_home_mx, portMAX_DELAY);
        for (int i=0;i<s_home_n;i++) if (!strncmp(s_home[i].entity,"media_player.",13) && s_ha.token) {
            char p[96], b[160]; if (!altheon_home_control_body(s_home[i].entity,"stop",NAN,p,sizeof p,b,sizeof b)) altheon_home_post(s_ha.base_url,s_ha.token,p,b); }
        xSemaphoreGive(s_home_mx);
        snprintf(out,n,"{\"stopped\":true}"); cJSON_Delete(a); return 0;
    }
    // Internet radio: a station by name or genre, from the free radio-browser.info directory
    EXT_RAM_BSS_ATTR static char buf[8000]; char q[120], url[300];
    url_enc(what?what:"radio", q, sizeof q);
    snprintf(url, sizeof url, "https://de1.api.radio-browser.info/json/stations/search?name=%s&limit=3&hidebroken=true&order=clickcount&reverse=true", q);
    cJSON *s = https_get(url, buf, sizeof buf) > 0 ? cJSON_Parse(buf) : NULL;
    if (!cJSON_GetArraySize(s)) { cJSON_Delete(s); snprintf(url, sizeof url, "https://de1.api.radio-browser.info/json/stations/search?tag=%s&limit=3&hidebroken=true&order=clickcount&reverse=true", q);
                                 s = https_get(url, buf, sizeof buf) > 0 ? cJSON_Parse(buf) : NULL; }
    cJSON *st = cJSON_GetArrayItem(s, 0);
    const char *stream = st ? cJSON_GetStringValue(cJSON_GetObjectItem(st,"url_resolved")) : NULL, *sname = st ? cJSON_GetStringValue(cJSON_GetObjectItem(st,"name")) : NULL;
    if (!stream || strncmp(stream,"http",4)) { snprintf(out,n,"{\"error\":\"no radio station found for '%s'\"}", what?what:""); cJSON_Delete(s); cJSON_Delete(a); return 0; }
    char played[200] = ""; int pk = 0;
    cJSON *b = cJSON_CreateObject(); cJSON_AddStringToObject(b,"url",stream); cJSON_AddStringToObject(b,"to", where&&*where?where:"all");
    char r[300]; if (hub_post("/music/play", b, r, sizeof r) == 0 && strstr(r,"\"played\"")) pk += snprintf(played+pk, sizeof played-pk, "hub speakers and screens; ");
    cJSON_Delete(b);
    if (s_ha.token && s_ha.token[0]) {                                   // and Home Assistant speakers (Sonos, Google, Echo via HA...)
        xSemaphoreTake(s_home_mx, portMAX_DELAY);
        for (int i=0;i<s_home_n;i++) if (!strncmp(s_home[i].entity,"media_player.",13) && (!where || !strcmp(where,"all") || strcasestr(s_home[i].name, where))) {
            altheon_home_play_media(s_ha.base_url, s_ha.token, s_home[i].entity, stream);
            if (pk < (int)sizeof played - 40) pk += snprintf(played+pk, sizeof played-pk, "%s; ", s_home[i].name);
        }
        xSemaphoreGive(s_home_mx);
    }
    snprintf(out,n,"{\"station\":\"%s\",\"playing_on\":\"%s\"}", sname?sname:"radio", played[0]?played:"nothing: connect the home hub or Home Assistant speakers");
    cJSON_Delete(s); cJSON_Delete(a); return 0;
}

// ---- growth: each character's own personality, built over time -------------
static void growth_after_turn(void) {
    if (strcmp(altheon_config_get("growth", "on"), "on")) return;
    if (!altheon_persona_growth_turn()) return;
    altheon_persona_id_t id = altheon_persona_active();
    EXT_RAM_BSS_ATTR static char sys[1400]; EXT_RAM_BSS_ATTR static char user[2600]; EXT_RAM_BSS_ATTR static char notes[900];
    char recent[1800];
    altheon_agent_recent(recent, sizeof recent, 16);
    if (altheon_persona_growth_reflect_prompt(id, sys, sizeof sys)) return;
    snprintf(user, sizeof user, "Current notes:\n%s\n\nRecent conversation:\n%s",
             altheon_persona_growth_notes(id)[0] ? altheon_persona_growth_notes(id) : "(none yet)", recent);
    if (altheon_agent_complete(sys, user, notes, sizeof notes) == ESP_OK) {
        altheon_persona_growth_set(id, notes);
        ESP_LOGI(TAG, "%s grew: %s", altheon_persona_display_name(id), altheon_persona_growth_notes(id));
    }
}
static int tool_personality(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *act=cJSON_GetStringValue(cJSON_GetObjectItem(a,"action")), *who=cJSON_GetStringValue(cJSON_GetObjectItem(a,"character"));
    altheon_persona_id_t id = who && *who ? altheon_persona_find(who) : altheon_persona_active();
    if (who && !strcasecmp(who,"all") && act && !strcmp(act,"reset")) { altheon_persona_growth_reset(ALTHEON_PERSONA_MAX); snprintf(out,n,"{\"reset\":\"everyone\"}"); }
    else if (id>=ALTHEON_PERSONA_MAX) snprintf(out,n,"{\"error\":\"which character?\"}");
    else if (act && !strcmp(act,"reset")) { altheon_persona_growth_reset(id); snprintf(out,n,"{\"reset\":\"%s\"}", altheon_persona_display_name(id)); }
    else { cJSON *r=cJSON_CreateObject(); cJSON_AddStringToObject(r,"character",altheon_persona_display_name(id));
           cJSON_AddNumberToObject(r,"conversations",altheon_persona_growth_turns(id)); cJSON_AddStringToObject(r,"notes",altheon_persona_growth_notes(id));
           char *js=cJSON_PrintUnformatted(r); snprintf(out,n,"%s",js?js:"{}"); cJSON_free(js); cJSON_Delete(r); }
    cJSON_Delete(a); return 0;
}

static int tool_track_flight(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *f=cJSON_GetStringValue(cJSON_GetObjectItem(a,"flight"));
    if (!f||!*f) snprintf(out,n,"{\"found\":false,\"note\":\"which flight? e.g. AZ610\"}");
    else altheon_flight_track(f,out,n);
    cJSON_Delete(a); return 0;
}
// The owner's own cloned voice in ElevenLabs ("Altheon"). A voice ID is not a
// secret; the ElevenLabs key is still entered only on the setup page (NVS).
// Another ID typed on the setup page overrides this.
#define ALTHEON_DEFAULT_EL_VOICE "JItBv0c3SHGKxlTNEGSy"
#define ALTHEON_DEFAULT_BOB_VOICE "4x9rHVmxhXN4vFcpLFYv"   // the owner's own "bob" voice (ElevenLabs)
static bool ci_has(const char *h, const char *n){            // case-insensitive "contains" (portable)
    size_t L=strlen(n);
    for (; *h; h++) if (!strncasecmp(h,n,L)) return true;
    return false;
}
// "Use the ash voice, cold command delivery, chamber effect on"
static int tool_set_voice(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *who=cJSON_GetStringValue(cJSON_GetObjectItem(a,"character"));
    const char *voice=cJSON_GetStringValue(cJSON_GetObjectItem(a,"voice"));
    const char *del=cJSON_GetStringValue(cJSON_GetObjectItem(a,"delivery"));
    const cJSON *fx=cJSON_GetObjectItem(a,"chamber_effect");
    altheon_persona_id_t p=altheon_persona_active();
    if (who) for (int i=0;i<ALTHEON_PERSONA_MAX;i++) if (!strcasecmp(who,PID[i])) p=(altheon_persona_id_t)i;
    int changed=0; const char *err=NULL;
    bool to_designed = voice && (ci_has(voice,"custom")||ci_has(voice,"design")||!strcasecmp(voice,"own")||ci_has(voice,"your own")||ci_has(voice,"his own")||ci_has(voice,"original"));
    if (to_designed) {
        if (p!=ALTHEON_PERSONA_ALTHEON) err="only Altheon has a custom voice";
        else if (!altheon_config_get("el_voice",ALTHEON_DEFAULT_EL_VOICE)[0] || !altheon_config_get("el_key","")[0]) err="no custom voice yet: add the ElevenLabs key on the setup page";
        else { altheon_config_set("altheon_engine","designed"); changed++; }
        voice=NULL;
    }
    // ElevenLabs: "native"/"auto" = a native voice per language; a voice's name or ID = that voice
    if (voice && !altheon_gemini_voice_find(voice) && strcasecmp(voice,"default")) {
        const char *id = (ci_has(voice,"native")||ci_has(voice,"auto")||ci_has(voice,"language")) ? "auto" : altheon_voices_find(voice);
        if (!id) err="unknown voice: a Gemini voice (Algenib, Charon, Puck, Kore, Zephyr...), 'native', or an ElevenLabs voice name";
        else if (!altheon_config_get("el_key","")[0]) err="add the ElevenLabs key on the setup page first";
        else {
            if (p==ALTHEON_PERSONA_ALTHEON) { altheon_config_set("el_voice",id); altheon_config_set("altheon_engine","designed"); }
            else { char key[16]; snprintf(key,sizeof key,"el_%s",PID[p]); altheon_config_set(key,id); }
            changed++;
        }
        voice=NULL;
    }
    if (voice) {
        if (p==ALTHEON_PERSONA_ALTHEON) altheon_config_set("altheon_engine","gemini");   // a Gemini voice by name
        else { char key[16]; snprintf(key,sizeof key,"el_%s",PID[p]); altheon_config_set(key,"gemini"); }
        if (!strcasecmp(voice,"default")) voice="";
        else if (!altheon_gemini_voice_find(voice)) err="unknown Gemini voice";
        if (!err) { char key[24]; snprintf(key,sizeof key,"voice_%s",PID[p]); altheon_config_set(key, voice[0] ? altheon_gemini_voice_find(voice) : ""); changed++; }
    }
    if (del && !err) {
        if (p!=ALTHEON_PERSONA_ALTHEON) err="delivery choice is for Altheon";
        else if (strstr(del,"cold")||strstr(del,"command")||strstr(del,"match")||strstr(del,"record")) { altheon_config_set("altheon_style","cold"); changed++; }
        else if (strstr(del,"current")||strstr(del,"calm")||strstr(del,"default")) { altheon_config_set("altheon_style","current"); changed++; }
        else err="delivery is 'matched' or 'current'";
    }
    if (fx && !err) {
        if (p!=ALTHEON_PERSONA_ALTHEON) err="the chamber effect is for Altheon";
        else { altheon_config_set("fx_altheon", cJSON_IsTrue(fx)?"on":"off"); changed++; }
    }
    if (changed && p==altheon_persona_active()) apply_voice(s_style);
    if (err) snprintf(out,n,"{\"ok\":false,\"error\":\"%s\"}",err);
    else snprintf(out,n,"{\"ok\":true,\"character\":\"%s\",\"changed\":%d}",PID[p],changed);
    cJSON_Delete(a); return 0;
}
static int tool_open_setup(const char *args,char *out,size_t n,void *u){
    (void)args;(void)u; altheon_role_t r=altheon_persona_active_role();
    if (r!=ALTHEON_ROLE_PRIMARY && r!=ALTHEON_ROLE_PARTNER) { snprintf(out,n,"{\"denied\":true}"); return 0; }
    open_setup(NULL); snprintf(out,n,"{\"ok\":true,\"note\":\"tell the user the Wi-Fi name and address on the screen\"}"); return 0;
}
// Smart-glasses input: tap to wake, or dictation already transcribed by glasses.
static void on_glass_cmd(altheon_glass_cmd_t c, const char *arg, void *ctx){
    (void)ctx;
    switch (c) {
        case ALTHEON_GLASS_WAKE:
            altheon_persona_on_wake(ALTHEON_PERSONA_ALTHEON);
            altheon_audio_listen();
            break;
        case ALTHEON_GLASS_DICTATION:
            if (arg && *arg) altheon_agent_submit_utterance(arg);
            break;
        case ALTHEON_GLASS_TAP:     altheon_emergency_confirm(); break; // confirm current prompt
        default: break;
    }
}
static void on_glass_conn(bool connected, void *ctx){
    (void)ctx; ESP_LOGI(TAG, "[GLASSES] %s", connected?"connected":"disconnected");
}
static void my_siren(bool on, void *ctx){ (void)ctx; ESP_LOGI(TAG,"[SIREN] %d",on); }
static void my_push_alert(const char *t,const char *b,void *ctx){ (void)ctx; ESP_LOGW(TAG,"[ALERT] %s: %s",t,b); }
static void my_tts_to_call(const char *text,void *ctx){ (void)ctx; ESP_LOGW(TAG,"[CALL] %s",text); }

// ---- UI adapters ------------------------------------------------------------
static void ui_emergency_hook(const char *phase,int secs,void *ctx){ (void)ctx; altheon_ui_emergency(phase,secs); }
// Altheon's earlier, gentler delivery (setup page: "Altheon delivery: Current").
static const char *ALTHEON_STYLE_CURRENT =
    "Deep, low, resonant male voice. Calm, measured and unhurried, with precise diction and quiet, "
    "absolute confidence. Cool and composed, a touch of dry irony. Never shouts, never theatrical.";
// ElevenLabs voice for a character in the language being spoken, or NULL for its
// Gemini voice. Default: Altheon speaks with his own custom voice in every
// language; the others take a native voice for each language ("auto"): the first
// of their gender, the next for the next character, so no two sound alike.
static const char EL_GENDER[ALTHEON_PERSONA_MAX] = { 'm', 'm', 'm', 'f', 'f', 'f' };
static const int  EL_SLOT[ALTHEON_PERSONA_MAX]   = {  2,   0,   1,   0,   1,   2  };
// ("openai" = saved by an older version: now means the Gemini voice)
static bool builtin_voice(const char *v) { return !strcmp(v, "gemini") || !strcmp(v, "openai"); }
static const char *el_voice_for(altheon_persona_id_t p) {
    if (p >= ALTHEON_PERSONA_MAX) return NULL;
    const char *set;
    if (p == ALTHEON_PERSONA_ALTHEON) {
        if (builtin_voice(altheon_config_get("altheon_engine", "designed"))) return NULL;
        set = altheon_config_get("el_voice", ALTHEON_DEFAULT_EL_VOICE);
    } else {
        char key[16]; snprintf(key, sizeof key, "el_%s", PID[p]);
        set = altheon_config_get(key, p == ALTHEON_PERSONA_BOB ? ALTHEON_DEFAULT_BOB_VOICE : "auto");
    }
    if (!set[0] || builtin_voice(set)) return NULL;
    if (strcmp(set, "auto")) return altheon_voices_find(set);
    const altheon_lang_desc_t *d = altheon_persona_lang_desc(altheon_persona_active_lang());
    return altheon_voices_pick(d && d->stt_tag ? d->stt_tag : "en", EL_GENDER[p], EL_SLOT[p]);
}
// Voice, delivery and effect for the active character, read fresh from settings.
static void apply_voice(const altheon_persona_style_t *s){
    if (!s) return;
    altheon_persona_id_t p = altheon_persona_active();
    char key[24]; snprintf(key, sizeof key, "voice_%s", p < ALTHEON_PERSONA_MAX ? PID[p] : "x");
    const char *v = altheon_config_get(key, "");
    if (!v[0]) v = (s->tts_voice_override && s->tts_voice_override[0]) ? s->tts_voice_override : s->tts_voice_en;
    const char *style = s->tts_style;
    if (p == ALTHEON_PERSONA_ALTHEON && !strcmp(altheon_config_get("altheon_style", "cold"), "current")) style = ALTHEON_STYLE_CURRENT;
    altheon_audio_set_voice_style(v, style);
    altheon_audio_set_fx(p == ALTHEON_PERSONA_ALTHEON && !strcmp(altheon_config_get("fx_altheon", "off"), "on"));
    // Altheon's custom voice (ElevenLabs voice ID), unless switched to Gemini.
    const char *id = el_voice_for(p);
    altheon_audio_set_el_voice(id ? altheon_config_get("el_key", "") : NULL, id,
                               p == ALTHEON_PERSONA_ALTHEON && id && !strcmp(id, altheon_config_get("el_voice", ALTHEON_DEFAULT_EL_VOICE)));
}
static void ui_apply_style(const altheon_persona_style_t *s,void *ctx){
    (void)ctx; altheon_ui_set_skin(s->skin_key); altheon_ui_set_persona_name(s->display_name);
    s_style_now = *s; s_style = &s_style_now;
    apply_voice(s);                              // setup-page / voice-command choices win
}
static void ui_agent_state(const char *state,void *ctx){
    (void)ctx;
    if (!strcmp(state,"thinking")) altheon_ui_set_status(ALTHEON_UI_THINKING);
    else if (!strcmp(state,"speaking")) altheon_ui_set_status(ALTHEON_UI_SPEAKING);
    else altheon_ui_set_status(ALTHEON_UI_IDLE);
}
static const char *persona_prompt(void *ctx){ (void)ctx; return altheon_persona_system_prompt(); }

// Vision recognizes who's present -> persona adapts to that person.
static void on_presence(const char *person_id,const char *camera_id,void *ctx){
    (void)camera_id; (void)ctx; altheon_persona_set_speaker(person_id);
    if (person_id && *person_id) { s_known_seen_ms = now_ms(); s_anyone_home = 1; }
}

// ---- doorstep: warn intruders, greet visitors through the cameras ----------
// The vision service speaks through the camera's speaker (go2rtc) and listens
// through its microphone; the panel decides what to say and tells the owner.
static char s_door_base[160];
static volatile int s_door_busy;
static int64_t s_warned_ms[ALTHEON_MAX_CAMERAS]; static char s_warned_cam[ALTHEON_MAX_CAMERAS][24];

static const char *door_lang(void) {
    const altheon_lang_desc_t *d = altheon_persona_lang_desc(altheon_persona_active_lang());
    return d && d->stt_tag ? d->stt_tag : "en";
}
static int door_post(const char *path, const char *cam, const char *text, int listen_s, char *resp, size_t n) {
    if (!s_door_base[0]) return -1;
    char body[1400];
    if (altheon_door_say_body(body, sizeof body, cam, text, door_lang(), listen_s)) return -1;
    return altheon_vision_post(s_door_base, s_vision.token, path, body, resp, n);
}
static void door_notify(const char *text) {     // owner, and security when set
    const char *own = altheon_config_get("owner_phone", ""), *sec = altheon_config_get("security_phone", "");
    if (own[0]) altheon_circle_alert(own, text);
    if (sec[0] && strcmp(sec, own)) altheon_circle_alert(sec, text);
    my_push_alert("Altheon", text, NULL);
}
static void door_say_wait(const char *cam, const char *text) {
    char r[160]; int st = door_post("/camera/say", cam, text, 0, r, sizeof r);
    cJSON *j = st == 200 ? cJSON_Parse(r) : NULL;
    double secs = j ? cJSON_GetNumberValue(cJSON_GetObjectItem(j, "seconds")) : 0;
    cJSON_Delete(j);
    if (secs > 0 && secs < 60) vTaskDelay(pdMS_TO_TICKS((int)(secs * 1000) + 800));
}

static void intruder_warn_task(void *arg) {
    char cam[24]; snprintf(cam, sizeof cam, "%s", (const char *)arg); free(arg);
    bool sec = altheon_config_get("security_phone", "")[0] != 0;
    char warn[900], msg[400];
    if (!altheon_door_warning(warn, sizeof warn, door_lang(), sec)) {
        door_say_wait(cam, warn);
        door_say_wait(cam, warn);                                  // twice, so it is heard
    }
    altheon_door_owner_msg(msg, sizeof msg, altheon_config_get("home_lang", "en"), ALTHEON_DT_OWNER_INTRUDER, cam, "");
    door_notify(msg);
    altheon_ui_show_message(msg);
    vTaskDelete(NULL);
}
static void on_intruder(const char *camera_id, void *ctx) {
    (void)ctx;
    if (!camera_id || !*camera_id || altheon_door_mode_from_str(altheon_config_get("door_mode", "auto")) == ALTHEON_DOOR_OFF) return;
    int64_t t = now_ms(); int slot = 0;
    for (int i = 0; i < ALTHEON_MAX_CAMERAS; i++) {
        if (!strcmp(s_warned_cam[i], camera_id)) { if (t - s_warned_ms[i] < 60000) return; slot = i; break; }
        if (s_warned_ms[i] < s_warned_ms[slot]) slot = i;
    }
    snprintf(s_warned_cam[slot], sizeof s_warned_cam[slot], "%s", camera_id); s_warned_ms[slot] = t;
    char *c = strdup(camera_id);
    if (c && xTaskCreate(intruder_warn_task, "door_warn", 6144, c, 4, NULL) != pdPASS) free(c);
}

typedef struct { int kind; char cam[24]; } door_job_t;
static void visitor_task(void *arg) {
    door_job_t j = *(door_job_t *)arg; free(arg);
    const char *lang = door_lang(), *home = altheon_config_get("home_lang", "en");
    char r[700], heard[520] = "", msg[700];
    const char *q = altheon_door_text(lang, j.kind ? ALTHEON_DT_GREET_RANG : ALTHEON_DT_GREET_SEEN);
    for (int turn = 0; turn < 2 && !heard[0]; turn++) {      // greeting, then one "sorry, again?"
        int st = door_post("/camera/converse", j.cam, q, 8, r, sizeof r);
        if (st != 200) { ESP_LOGW(TAG, "doorstep: camera voice unavailable (%d)", st); break; }
        cJSON *o = cJSON_Parse(r);
        const char *h = o ? cJSON_GetStringValue(cJSON_GetObjectItem(o, "heard")) : NULL;
        if (h) snprintf(heard, sizeof heard, "%s", h);
        cJSON_Delete(o);
        q = altheon_door_text(lang, ALTHEON_DT_RETRY);
    }
    door_say_wait(j.cam, altheon_door_text(lang, heard[0] ? ALTHEON_DT_THANKS : ALTHEON_DT_THANKS_SILENT));
    altheon_door_owner_msg(msg, sizeof msg, home, heard[0] ? ALTHEON_DT_OWNER_VISITOR : ALTHEON_DT_OWNER_SILENT, j.cam, heard);
    door_notify(msg);
    altheon_ui_show_message(msg);
    s_door_busy = 0;
    vTaskDelete(NULL);
}
static void on_visitor(int kind, const char *camera_id, void *ctx) {
    (void)ctx;
    if (!camera_id || !*camera_id) return;
    altheon_door_mode_t mode = altheon_door_mode_from_str(altheon_config_get("door_mode", "auto"));
    altheon_door_action_t a = altheon_door_decide(kind ? ALTHEON_DOOR_DOORBELL : ALTHEON_DOOR_STRANGER, mode, s_anyone_home);
    if (a == ALTHEON_DOOR_WARN) {             // goes through emergency (owner + circle) and the warning
        altheon_vision_event_t ev = { .type = ALTHEON_EVT_INTRUDER, .confidence = 0.95f };
        snprintf(ev.camera_id, sizeof ev.camera_id, "%s", camera_id);
        snprintf(ev.detail, sizeof ev.detail, "unknown person at the door while nobody is home");
        altheon_vision_submit(&ev);
        return;
    }
    if (a != ALTHEON_DOOR_GREET || s_door_busy) return;
    door_job_t *j = malloc(sizeof *j);
    if (!j) return;
    j->kind = kind; snprintf(j->cam, sizeof j->cam, "%s", camera_id);
    s_door_busy = 1;
    if (xTaskCreate(visitor_task, "door_visit", 8192, j, 4, NULL) != pdPASS) { free(j); s_door_busy = 0; }
}

// persona.enroll_face hook -> vision enroll on the camera that can see them.
static int my_enroll_face(const char *person_id,void *ctx){
    (void)ctx; return altheon_vision_enroll(person_id,"cam_living");
}
static altheon_role_t role_from_str(const char *s){
    if (s && !strcmp(s,"primary")) return ALTHEON_ROLE_PRIMARY;
    if (s && !strcmp(s,"partner")) return ALTHEON_ROLE_PARTNER;
    if (s && !strcmp(s,"child"))   return ALTHEON_ROLE_CHILD;
    if (s && !strcmp(s,"elder"))   return ALTHEON_ROLE_ELDER;
    return ALTHEON_ROLE_GUEST;
}
// Voice: "Altheon, this is Giulia, my partner" -> introduce + enroll face.
static int tool_introduce_person(const char *args,char *out,size_t n,void *u){
    (void)u;
    // Only a trusted resident may introduce (and thereby enroll) someone.
    altheon_role_t r = altheon_persona_active_role();
    if (r != ALTHEON_ROLE_PRIMARY && r != ALTHEON_ROLE_PARTNER) {
        snprintf(out,n,"{\"denied\":\"only a resident can introduce someone\"}"); return 0;
    }
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"name"));
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItem(a,"person_id"));
    const char *role=cJSON_GetStringValue(cJSON_GetObjectItem(a,"role"));
    esp_err_t e=altheon_persona_introduce(id?id:(name?name:""), name?name:"", role_from_str(role));
    snprintf(out,n,"{\"ok\":%s}",e==ESP_OK?"true":"false"); cJSON_Delete(a); return 0;
}

// ---- comms confirm gate -----------------------------------------------------
static bool comms_confirm(const char *channel,const char *to,const char *text,void *ctx){
    (void)ctx;
    char q[256];
    snprintf(q,sizeof(q),"Send \"%s\" to %s on %s?",text,to,channel);
    my_tts_speak(q,NULL);
    return true; // TODO: return true only on a spoken/tapped "yes"
}

// ---- agent tools ------------------------------------------------------------
static int tool_pause_device(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"name"));
    cJSON *mj=cJSON_GetObjectItem(a,"minutes");
    int e=altheon_netguard_pause_now(name?name:"",mj?mj->valueint:0);
    snprintf(out,n,"{\"ok\":%s}",e==0?"true":"false"); cJSON_Delete(a); return 0;
}
static int tool_send_message(const char *args,char *out,size_t n,void *u){
    (void)u;
    // Capability gate: children and unrecognized guests cannot send messages.
    altheon_role_t role = altheon_persona_active_role();
    if (role == ALTHEON_ROLE_CHILD || role == ALTHEON_ROLE_GUEST) {
        snprintf(out,n,"{\"denied\":\"not allowed for this user\"}"); return 0;
    }
    cJSON *a=cJSON_Parse(args);
    const char *ch=cJSON_GetStringValue(cJSON_GetObjectItem(a,"channel"));
    const char *to=cJSON_GetStringValue(cJSON_GetObjectItem(a,"to"));
    const char *tx=cJSON_GetStringValue(cJSON_GetObjectItem(a,"text"));
    int r=altheon_comms_send(ch?ch:"",to?to:"",tx?tx:"");
    snprintf(out,n,"{\"sent\":%s}",r==0?"true":"false"); cJSON_Delete(a); return 0;
}
// "Altheon, call Mom" / "video call Marco on Instagram"
static int tool_call_contact(const char *args,char *out,size_t n,void *u){
    (void)u;
    altheon_role_t r=altheon_persona_active_role();
    if (r==ALTHEON_ROLE_CHILD || r==ALTHEON_ROLE_GUEST) {
        snprintf(out,n,"{\"denied\":\"not allowed for this user\"}"); return 0;
    }
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"contact"));
    const char *plat=cJSON_GetStringValue(cJSON_GetObjectItem(a,"platform"));
    int rc=altheon_comms_call_contact(name?name:"", plat?plat:"cellular");
    const char *why = rc==0?"placed": rc==-3?"not permitted": rc==-4?"no such handle":"failed";
    snprintf(out,n,"{\"result\":\"%s\"}",why); cJSON_Delete(a); return 0;
}
// "Altheon, WhatsApp Marco that I'm on my way"
static int tool_message_contact(const char *args,char *out,size_t n,void *u){
    (void)u;
    altheon_role_t r=altheon_persona_active_role();
    if (r==ALTHEON_ROLE_CHILD || r==ALTHEON_ROLE_GUEST) {
        snprintf(out,n,"{\"denied\":\"not allowed for this user\"}"); return 0;
    }
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"contact"));
    const char *plat=cJSON_GetStringValue(cJSON_GetObjectItem(a,"platform"));
    const char *tx=cJSON_GetStringValue(cJSON_GetObjectItem(a,"text"));
    int rc=altheon_comms_message_contact(name?name:"", plat?plat:"whatsapp", tx?tx:"");
    snprintf(out,n,"{\"sent\":%s}",rc==0?"true":"false"); cJSON_Delete(a); return 0;
}
// Elder care tools
static altheon_care_signal_t sig_from_str(const char *s){
    if (s && !strcmp(s,"confusion"))   return CARE_SIG_CONFUSION;
    if (s && !strcmp(s,"no_response")) return CARE_SIG_NO_RESPONSE;
    if (s && !strcmp(s,"no_activity")) return CARE_SIG_NO_ACTIVITY;
    if (s && !strcmp(s,"fall"))        return CARE_SIG_FALL;
    if (s && !strcmp(s,"distress"))    return CARE_SIG_DISTRESS;
    return CARE_SIG_MAX;
}
static int tool_took_meds(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *pid=cJSON_GetStringValue(cJSON_GetObjectItem(a,"person_id"));
    altheon_care_ack_med(pid?pid:""); snprintf(out,n,"{\"ok\":true}"); cJSON_Delete(a); return 0;
}
static int tool_note_wellbeing(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *pid=cJSON_GetStringValue(cJSON_GetObjectItem(a,"person_id"));
    const char *s=cJSON_GetStringValue(cJSON_GetObjectItem(a,"signal"));
    const char *d=cJSON_GetStringValue(cJSON_GetObjectItem(a,"detail"));
    altheon_care_signal_t sg=sig_from_str(s);
    if (sg<CARE_SIG_MAX) altheon_care_note_signal(pid?pid:"",sg,d?d:"");
    snprintf(out,n,"{\"noted\":true}"); cJSON_Delete(a); return 0;
}
// "Altheon, connect to my car" / "connect my headphones"
static int tool_connect_bluetooth(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *target=cJSON_GetStringValue(cJSON_GetObjectItem(a,"target"));
    esp_err_t e = (target && *target) ? altheon_bt_connect(target) : altheon_bt_connect_last();
    snprintf(out,n,"{\"ok\":%s}",e==ESP_OK?"true":"false"); cJSON_Delete(a); return 0;
}
// "Altheon, pair my headphones" / "pair a speaker" / "pair my glasses"
static int tool_pair_device(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *k=cJSON_GetStringValue(cJSON_GetObjectItem(a,"kind"));
    esp_err_t e=ESP_ERR_INVALID_ARG;
    if (k && !strcmp(k,"headphones")) e=altheon_bt_pair_headphones();
    else if (k && !strcmp(k,"speaker")) e=altheon_bt_pair_speaker();
    else if (k && !strcmp(k,"car"))     e=altheon_bt_pair_car();
    else if (k && !strcmp(k,"glasses")) e=altheon_glasses_start_pairing(30);
    snprintf(out,n,"{\"pairing\":%s}",e==ESP_OK?"true":"false"); cJSON_Delete(a); return 0;
}
// "Switch to Bob" / "activez Jerome" / "passa a Maya" etc.
static int tool_switch_persona(const char *args,char *out,size_t n,void *u){
    (void)u;
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"persona"));
    static const struct { const char *k; altheon_persona_id_t id; } MAP[] = {
        {"altheon",ALTHEON_PERSONA_ALTHEON},{"buddy",ALTHEON_PERSONA_BUDDY},
        {"bob",   ALTHEON_PERSONA_BOB},  {"faye", ALTHEON_PERSONA_FAYE},
        {"maya",  ALTHEON_PERSONA_MAYA}, {"cassie",ALTHEON_PERSONA_CASSIE},
    };
    if (!name) { snprintf(out,n,"{\"error\":\"no persona specified\"}"); cJSON_Delete(a); return 0; }
    // case-insensitive match
    char lower[32]; int j=0;
    for (;name[j]&&j<31;j++) { lower[j]=(char)((name[j]>='A'&&name[j]<='Z')?name[j]+32:name[j]); }
    lower[j]='\0';
    for (int i=0;i<6;i++) {
        if (!strcmp(lower,MAP[i].k)) {
            altheon_persona_switch(MAP[i].id); // applies style + greets
            snprintf(out,n,"{\"ok\":true,\"persona\":\"%s\"}",MAP[i].k);
            cJSON_Delete(a); return 0;
        }
    }
    snprintf(out,n,"{\"error\":\"unknown persona\",\"known\":\"altheon|buddy|bob|faye|maya|cassie\"}");
    cJSON_Delete(a); return 0;
}
// "Switch to Italian" / "parla in spagnolo" / "change language to Japanese" etc.
static int tool_switch_language(const char *args,char *out,size_t n,void *u){
    (void)u;
    cJSON *a=cJSON_Parse(args);
    const char *lang=cJSON_GetStringValue(cJSON_GetObjectItem(a,"language"));
    static const struct { const char *k; altheon_lang_id_t id; } LMAP[] = {
        {"english",   ALTHEON_LANG_EN},{"en",ALTHEON_LANG_EN},
        {"italian",   ALTHEON_LANG_IT},{"italiano",ALTHEON_LANG_IT},{"it",ALTHEON_LANG_IT},
        {"french",    ALTHEON_LANG_FR},{"francais",ALTHEON_LANG_FR},{"français",ALTHEON_LANG_FR},{"fr",ALTHEON_LANG_FR},
        {"spanish",   ALTHEON_LANG_ES},{"espanol",ALTHEON_LANG_ES},{"español",ALTHEON_LANG_ES},{"es",ALTHEON_LANG_ES},
        {"german",    ALTHEON_LANG_DE},{"deutsch",ALTHEON_LANG_DE},{"de",ALTHEON_LANG_DE},
        {"greek",     ALTHEON_LANG_EL},{"el",ALTHEON_LANG_EL},
        {"arabic",    ALTHEON_LANG_AR},{"ar",ALTHEON_LANG_AR},
        {"chinese",   ALTHEON_LANG_ZH},{"mandarin",ALTHEON_LANG_ZH},{"zh",ALTHEON_LANG_ZH},
        {"japanese",  ALTHEON_LANG_JA},{"ja",ALTHEON_LANG_JA},
        {"portuguese",ALTHEON_LANG_PT},{"portugues",ALTHEON_LANG_PT},{"português",ALTHEON_LANG_PT},{"pt",ALTHEON_LANG_PT},
        {"russian",   ALTHEON_LANG_RU},{"ru",ALTHEON_LANG_RU},
        {"korean",    ALTHEON_LANG_KO},{"ko",ALTHEON_LANG_KO},
    };
    if (!lang) { snprintf(out,n,"{\"error\":\"no language specified\"}"); cJSON_Delete(a); return 0; }
    char lower[64]; int j=0;
    // "auto" / "detect" -> answer in whatever language each person speaks
    if (!strncmp(lang,"auto",4) || !strcmp(lang,"detect") || !strcmp(lang,"automatic")) {
        altheon_persona_set_auto_language(true);
        snprintf(out,n,"{\"ok\":true,\"language\":\"automatic\"}");
        cJSON_Delete(a); return 0;
    }
    for (;lang[j]&&j<63;j++) { lower[j]=(char)((lang[j]>='A'&&lang[j]<='Z')?lang[j]+32:lang[j]); }
    lower[j]='\0';
    int nmaps=(int)(sizeof(LMAP)/sizeof(LMAP[0]));
    for (int i=0;i<nmaps;i++) {
        if (!strcmp(lower,LMAP[i].k)) {
            esp_err_t e=altheon_persona_set_language(LMAP[i].id);
            const altheon_lang_desc_t *d=altheon_persona_lang_desc(LMAP[i].id);
            snprintf(out,n,"{\"ok\":%s,\"language\":\"%s\"}",e==ESP_OK?"true":"false",d->name);
            cJSON_Delete(a); return 0;
        }
    }
    snprintf(out,n,"{\"error\":\"unknown language\"}");
    cJSON_Delete(a); return 0;
}
// "Altheon, disable free hotspot" / "enable free hotspot"
static int tool_set_freespot(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    cJSON *en=cJSON_GetObjectItem(a,"enabled");
    bool enable = en ? cJSON_IsTrue(en) : true;
    altheon_freespot_set_enabled(enable);
    snprintf(out,n,"{\"ok\":true,\"freespot\":\"%s\"}", enable?"enabled":"disabled");
    cJSON_Delete(a); return 0;
}
// ---- career assistant -------------------------------------------------------
// Adults only (child/guest denied). Data is per recognised person.
static bool career_allowed(char *out, size_t n){
    altheon_role_t r=altheon_persona_active_role();
    if (r==ALTHEON_ROLE_CHILD || r==ALTHEON_ROLE_GUEST) {
        snprintf(out,n,"{\"denied\":\"career tools need a recognised adult\"}"); return false;
    }
    return true;
}
// "I've been a logistics coordinator for 8 years, I know SAP..." -> saved
static int tool_career_save(const char *args,char *out,size_t n,void *u){
    (void)u; if(!career_allowed(out,n)) return 0;
    esp_err_t e=altheon_career_update_profile(altheon_persona_active_person_id(), args);
    snprintf(out,n,"{\"saved\":%s}",e==ESP_OK?"true":"false"); return 0;
}
// Returns the profile plus the writing rules for a CV or cover letter.
static int tool_career_get(const char *args,char *out,size_t n,void *u){
    (void)u; if(!career_allowed(out,n)) return 0;
    cJSON *a=cJSON_Parse(args);
    const char *kind=cJSON_GetStringValue(cJSON_GetObjectItem(a,"purpose")); // "cv"|"cover_letter"|"search"
    const char *rules = (kind && strcmp(kind,"search")) ? altheon_career_writing_rules(kind) : "";
    // Leave room for the rules + wrapper so the JSON is never cut mid-way.
    size_t room = n > strlen(rules) + 40 ? n - strlen(rules) - 40 : 16;
    char prof[1600]; if (room > sizeof prof) room = sizeof prof;
    altheon_career_profile_json(altheon_persona_active_person_id(), prof, room);
    // rules are fixed ASCII text without quotes, safe to embed
    snprintf(out,n,"{\"profile\":%s,\"rules\":\"%s\"}", prof, rules);
    cJSON_Delete(a); return 0;
}
// "find me jobs as a warehouse manager near Milan"
static int tool_find_jobs(const char *args,char *out,size_t n,void *u){
    (void)u; if(!career_allowed(out,n)) return 0;
    cJSON *a=cJSON_Parse(args);
    const char *what=cJSON_GetStringValue(cJSON_GetObjectItem(a,"role"));
    const char *where=cJSON_GetStringValue(cJSON_GetObjectItem(a,"location"));
    altheon_job_t jobs[ALTHEON_CAREER_MAX_JOBS];
    int k=altheon_career_find_jobs(what?what:"", where?where:"", altheon_persona_stt_tag(), jobs, ALTHEON_CAREER_MAX_JOBS);
    if (k<0) { snprintf(out,n,"{\"error\":\"job search unavailable\"}"); cJSON_Delete(a); return 0; }
    cJSON *r=cJSON_CreateObject(); cJSON *arr=cJSON_AddArrayToObject(r,"jobs");
    for (int i=0;i<k;i++){ cJSON *o=cJSON_CreateObject();
        cJSON_AddStringToObject(o,"title",jobs[i].title); cJSON_AddStringToObject(o,"company",jobs[i].company);
        cJSON_AddStringToObject(o,"location",jobs[i].location); cJSON_AddStringToObject(o,"salary",jobs[i].salary);
        cJSON_AddStringToObject(o,"url",jobs[i].url); cJSON_AddItemToArray(arr,o); }
    char *js=cJSON_PrintUnformatted(r);
    snprintf(out,n,"%s",js?js:"{\"jobs\":[]}");
    cJSON_free(js); cJSON_Delete(r); cJSON_Delete(a); return 0;
}
// Deliver a finished CV / cover letter to the USER (never to an employer).
static int tool_send_career_doc(const char *args,char *out,size_t n,void *u){
    (void)u; if(!career_allowed(out,n)) return 0;
    cJSON *a=cJSON_Parse(args);
    const char *kind=cJSON_GetStringValue(cJSON_GetObjectItem(a,"kind"));
    const char *text=cJSON_GetStringValue(cJSON_GetObjectItem(a,"text"));
    altheon_career_profile_t p; altheon_career_get_profile(altheon_persona_active_person_id(), &p);
    const char *me = altheon_persona_active_member_name();
    if (!text || !*text) { snprintf(out,n,"{\"error\":\"empty document\"}"); cJSON_Delete(a); return 0; }
    // Goes to the user's own phone via the bridge; comms confirm gate asks first.
    int rc=altheon_comms_send("phone", p.contact[0]?p.contact:(me&&*me?me:"owner"), text);
    snprintf(out,n,"{\"delivered_to_user\":%s,\"kind\":\"%s\",\"note\":\"user sends it to employers themselves\"}",
             rc==0?"true":"false", kind?(strcmp(kind,"cover_letter")?"cv":"cover_letter"):"cv");
    cJSON_Delete(a); return 0;
}
static int tool_career_forget(const char *args,char *out,size_t n,void *u){
    (void)u;(void)args; if(!career_allowed(out,n)) return 0;
    altheon_career_forget(altheon_persona_active_person_id());
    snprintf(out,n,"{\"deleted\":true}"); return 0;
}
// ---- emergency circle + assisted emergency calls ---------------------------
// "Add my sister Anna, +39 333 1234567, she speaks Italian, to my emergency circle"
static int tool_circle_add(const char *args,char *out,size_t n,void *u){
    (void)u;
    altheon_role_t r=altheon_persona_active_role();
    if (r!=ALTHEON_ROLE_PRIMARY && r!=ALTHEON_ROLE_PARTNER) {
        snprintf(out,n,"{\"denied\":\"only a resident can change the emergency circle\"}"); return 0;
    }
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"name"));
    const char *phone=cJSON_GetStringValue(cJSON_GetObjectItem(a,"phone"));
    const char *lang=cJSON_GetStringValue(cJSON_GetObjectItem(a,"language"));
    esp_err_t e=altheon_circle_add(name?name:"", phone?phone:"", lang?lang:altheon_persona_stt_tag());
    snprintf(out,n,"{\"ok\":%s,\"reason\":\"%s\",\"members\":%d,\"max\":%d,\"note\":\"they get an SMS and must reply YES before they can be called\"}",
             e==ESP_OK?"true":"false",
             e==ESP_ERR_NO_MEM?"circle is full (10)":e==ESP_ERR_INVALID_ARG?"invalid or emergency number":"",
             altheon_circle_count(), ALTHEON_CIRCLE_MAX);
    cJSON_Delete(a); return 0;
}
static int tool_circle_remove(const char *args,char *out,size_t n,void *u){
    (void)u; altheon_role_t r=altheon_persona_active_role();
    if (r!=ALTHEON_ROLE_PRIMARY && r!=ALTHEON_ROLE_PARTNER) { snprintf(out,n,"{\"denied\":true}"); return 0; }
    cJSON *a=cJSON_Parse(args);
    esp_err_t e=altheon_circle_remove(cJSON_GetStringValue(cJSON_GetObjectItem(a,"name")));
    snprintf(out,n,"{\"removed\":%s}",e==ESP_OK?"true":"false"); cJSON_Delete(a); return 0;
}
static int tool_circle_list(const char *args,char *out,size_t n,void *u){
    (void)u;(void)args; size_t o=0;
    o+=snprintf(out+o,n-o,"{\"members\":[");
    for (int i=0;i<altheon_circle_count() && o<n-80;i++){ const altheon_circle_member_t *m=altheon_circle_at(i);
        o+=snprintf(out+o,n-o,"%s{\"name\":\"%s\",\"lang\":\"%s\",\"consented\":%s}",i?",":"",m->name,m->lang,m->consented?"true":"false"); }
    snprintf(out+o,n-o,"],\"max\":%d}",ALTHEON_CIRCLE_MAX); return 0;
}
// "Use WhatsApp for my emergency circle" / "call them one by one, privately" / "use Zoom"
static int tool_circle_mode(const char *args,char *out,size_t n,void *u){
    (void)u; altheon_role_t r=altheon_persona_active_role();
    if (r!=ALTHEON_ROLE_PRIMARY && r!=ALTHEON_ROLE_PARTNER) { snprintf(out,n,"{\"denied\":true}"); return 0; }
    cJSON *a=cJSON_Parse(args);
    altheon_circle_mode_t m=altheon_circle_mode_from_str(cJSON_GetStringValue(cJSON_GetObjectItem(a,"mode")));
    esp_err_t e=altheon_circle_set_mode(m);
    snprintf(out,n,"{\"ok\":%s,\"mode\":\"%s\",\"note\":\"%s\"}", e==ESP_OK?"true":"false",
             altheon_circle_mode_name(altheon_circle_get_mode()),
             m==CIRCLE_MODE_WHATSAPP?"WhatsApp chats work everywhere; WhatsApp voice calls are not available from businesses in the US and Canada":
             m==CIRCLE_MODE_ZOOM?"everyone gets a Zoom link; phone call-out works reliably only for US numbers":
             m==CIRCLE_MODE_INDIVIDUAL?"everyone is called at once on separate private calls with Altheon":"everyone joins one phone conference");
    cJSON_Delete(a); return 0;
}
// Agent speaks to everyone on the emergency group call.
static int tool_circle_say(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    esp_err_t e=altheon_circle_say(cJSON_GetStringValue(cJSON_GetObjectItem(a,"text")));
    snprintf(out,n,"{\"said\":%s}",e==ESP_OK?"true":"false"); cJSON_Delete(a); return 0;
}
// "Altheon, call an ambulance" — ANY person may ask (children included).
// Altheon dials on speaker and stays silent; the person talks.
static int tool_call_emergency(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *svc=cJSON_GetStringValue(cJSON_GetObjectItem(a,"service"));
    altheon_service_t s = (svc&&!strcmp(svc,"police"))?ALTHEON_SERVICE_POLICE:(svc&&!strcmp(svc,"fire"))?ALTHEON_SERVICE_FIRE:ALTHEON_SERVICE_MEDICAL;
    altheon_emergency_request_call(s);
    snprintf(out,n,"{\"assisted_call\":true,\"note\":\"tell the person to speak to the operator; the address is on screen\"}");
    cJSON_Delete(a); return 0;
}
static int tool_check_password(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *pw=cJSON_GetStringValue(cJSON_GetObjectItem(a,"password"));
    int c=altheon_netguard_check_password(pw?pw:"");
    snprintf(out,n,"{\"breaches\":%d}",c); cJSON_Delete(a); return 0;
}

// ---- static configs (must outlive init) -------------------------------------
static caregiver_cfg_t s_caregiver = { .alert_url="https://your-backend/alert",
    .ack_url="https://your-backend/ack", .ack_wait_s=30 };
// Every free-looking GPIO on this board belongs to the screen, sound or touch
// (17 = picture enable, 18/21/38/39 = picture data). Optional phone and Bluetooth
// modules are therefore off (-1) and must never be given one of those pins.
static cellular_cfg_t s_cell = { .uart=1,.tx_gpio=-1,.rx_gpio=-1,.baud=115200,
    .test_mode=true,.test_number="",   // set test_mode=false only after testing with your own phone
    .speak_to_call=my_tts_to_call };   // location_text/owner_name filled from settings at boot
static altheon_webhook_cfg_t s_phone = { .post_url="https://your-bridge/send",
    .read_url="https://your-bridge/recent",.token="SECRET",.channel_tag="phone" };
static altheon_webhook_cfg_t s_wa_bridge = { .post_url="https://your-bridge/send",
    .token="SECRET",.channel_tag="whatsapp" };
static altheon_webhook_cfg_t s_ig_bridge = { .post_url="https://your-bridge/send",
    .token="SECRET",.channel_tag="instagram" };
static altheon_cellular_cfg_t s_dialer = { .uart=2,.tx_gpio=-1,.rx_gpio=-1,.baud=115200 };
static altheon_server_detector_cfg_t s_vision = {
    .events_url="http://192.168.1.10:8099/events",
    .enroll_url="http://192.168.1.10:8099/enroll", .token="change-me" };

static void *json_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
void app_main(void) {
    // Settings first (API keys, relay, home details live in NVS, not in code).
    esp_err_t nv = nvs_flash_init();
    if (nv == ESP_ERR_NVS_NO_FREE_PAGES || nv == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    // JSON (the tools list alone is thousands of small pieces) lives in PSRAM.
    cJSON_Hooks jh = { .malloc_fn = json_malloc, .free_fn = heap_caps_free };
    cJSON_InitHooks(&jh);
    altheon_config_init();
    altheon_ruview_init();
    snprintf(s_jobs_url, sizeof s_jobs_url, "%s/jobs", cfg_relay());
    altheon_gemini_init(altheon_config_get("gemini_key", ""), on_ai_problem, NULL);
    const char *dev_token = altheon_config_get("device_token", "");
    s_ha.base_url = altheon_config_get("ha_url", "http://homeassistant.local:8123");
    s_ha.token    = altheon_config_get("ha_token", "");
    s_home_mx = xSemaphoreCreateMutex();
    altheon_ui_set_device_cb(on_device_tap, NULL);
    xTaskCreate(home_task, "home", 8192, NULL, 3, NULL);   // heaters + wireless devices on the home page
    s_cell.location_text = altheon_config_get("address", "");
    s_cell.owner_name    = altheon_config_get("home_name", "");

    // Board bring-up: display + touch + LVGL + audio codecs (Waveshare BSP).
    altheon_bsp_init();

    // UI (draws on the LVGL screen the BSP set up). Tap the face to talk.
    altheon_ui_init();
    altheon_ui_set_talk_cb(on_tap_to_talk, NULL);
    altheon_ui_set_setup_cb(open_setup, NULL);
    static const altheon_ui_wifi_cbs_t wcb = { .open=wifi_ui_open, .scan=wifi_ui_scan, .join=wifi_ui_join,
                                               .share=wifi_ui_share, .setup_page=wifi_ui_page };
    static const altheon_ui_panel_cbs_t pcb = { .info=panel_info, .agent=panel_agent, .always_listen=panel_always,
                                                .volume=panel_volume, .mic=panel_mic, .brain=panel_brain, .agent_held=panel_held, .phone_setup=panel_phone, .speaker=panel_speaker, .link_closed=altheon_xz_link_cancel,
                                                .ruview_toggle=panel_ruview_toggle, .ruview_set_ip=panel_ruview_set_ip };
    altheon_ui_panel_set_cbs(&pcb);
    s_volume = atoi(altheon_config_get("volume", "70")); altheon_bsp_set_volume(s_volume);
    altheon_ui_wifi_set_cbs(&wcb, "Altheon-Setup", altheon_config_get("setup_pass", "altheon1234"));
    esp_reset_reason_t why = esp_reset_reason();
    if (why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT || why == ESP_RST_BROWNOUT) {
        char rm[96]; snprintf(rm, sizeof rm, why == ESP_RST_BROWNOUT ? "Restarted: not enough power. Try another charger or cable."
                                                                  : "Restarted after a fault (code %d).", (int)why);
        esp_core_dump_summary_t *cd = why == ESP_RST_PANIC ? malloc(sizeof *cd) : NULL;      // where did it happen?
        if (cd && esp_core_dump_get_summary(cd) == ESP_OK) {
            int n = snprintf(rm, sizeof rm, "Fault in %s: %x", cd->exc_task, (unsigned)cd->exc_pc);
            for (int i = 1; i < 4 && i < (int)cd->exc_bt_info.depth; i++) n += snprintf(rm + n, sizeof rm - n, " %x", (unsigned)cd->exc_bt_info.bt[i]);
            esp_core_dump_image_erase();
        }
        free(cd); snprintf(s_fault, sizeof s_fault, "%s", rm);
        ESP_LOGE(TAG, "%s", rm); altheon_ui_show_message(rm);
    }

    // Audio: mic -> STT -> agent, and TTS -> speaker. (Codec bring-up is BSP.)
    altheon_audio_config_t au = {
        // audio pins/codecs come from the Waveshare BSP (altheon_bsp)
        .vad_silence_ms=600,.vad_max_ms=10000,.vad_threshold=0.02f,
        .on_transcript=on_transcript, .on_language=on_stt_language,
        .on_heard=on_heard, .on_overheard=on_overheard, .on_nothing=on_nothing, .on_done=on_turn_done };
    altheon_audio_init(&au);
    altheon_audio_set_mic(atoi(altheon_config_get("mic", "1")));
    altheon_audio_set_level_cb(on_speaker_level, NULL);   // speaker loudness moves the mouth

    // Connectivity: portable — joins any Wi-Fi, survives hotel portals, and
    // stays reachable from anywhere via an outbound relay link.
    static altheon_net_config_t netc = {
        .ap_ssid="Altheon-Setup",
        .on_state=on_net_state, .on_relay_command=on_remote_cmd, .on_setup_form=on_setup_form };
    netc.relay_url = cfg_relay()[0] ? cfg_relay() : NULL;     // relay is optional
    netc.device_id = altheon_config_get("device_id", "altheon-01");
    netc.token     = dev_token;
    netc.ap_pass   = altheon_config_get("setup_pass", "altheon1234");
    if (altheon_net_init(&netc) != ESP_OK) altheon_ui_show_message("Wi-Fi could not start. Unplug the panel and plug it in again.");
    altheon_net_start();                 // no saved Wi-Fi yet -> opens the setup Wi-Fi itself
    altheon_photo_start(altheon_ui_photo_changed);   // photos for the faces, sent from Altheon for Windows
    if (!altheon_net_has_saved()) altheon_ui_wifi_show();     // nothing saved: show the networks around
    if (!altheon_config_ready()) {
        // First boot: no AI key yet. Keep the setup page open alongside Wi-Fi.
        altheon_net_start_provisioning();
        char m[160];
        snprintf(m, sizeof m, "Setup: on your phone join Wi-Fi \"Altheon-Setup\" (password %s), then open 192.168.4.1",
                 netc.ap_pass);
        altheon_ui_show_message(m);
        ESP_LOGW(TAG, "%s", m);
    }
    // Phone pairing code: fetch a fresh one from the relay's /admin/pairing-code.
    // (Not shown until there is a real code: the overlay covers the whole screen.)

    // Bluetooth audio out (headphones / speaker / car) via an external A2DP
    // transmitter module — the S3 has no Classic BT of its own.
    static altheon_bt_config_t bt = { .uart=1,.tx_gpio=-1,.rx_gpio=-1,.baud=115200,
        .auto_reconnect=true, .on_state=on_bt_state, .on_device_found=on_bt_found };
    altheon_bt_init(&bt);

    // Smart-glasses interaction (AR/HUD) over BLE.
    static altheon_glasses_config_t gl = { .device_name="Altheon",
        .on_command=on_glass_cmd, .on_connection=on_glass_conn };
    if (!strcmp(altheon_config_get("glasses", "off"), "on")) altheon_glasses_init(&gl);
    else altheon_net_full_speed();                  // Bluetooth off: more memory, and the radio is all Wi-Fi's

    // 1. Emergency
    // Region decides the numbers; no region allows Altheon to call 112/911 by
    // itself, so escalation = emergency circle + person-confirmed calls.
    altheon_emergency_config_t emg = { .region_code=altheon_config_get("region", "EU"),
        .caregiver_ack_wait_s=30,
        .max_escalations_per_hour=4, .cooldown_s=120,
        .hooks={ .speak=my_tts_speak, .ui_update=ui_emergency_hook, .local_alarm=my_siren } };
    altheon_emergency_init(&emg);
    altheon_notifier_t cg=altheon_make_caregiver_notifier(&s_caregiver);
    altheon_notifier_t ce=altheon_make_cellular_notifier(&s_cell);
    // Emergency circle: up to 10 chosen people, called together (tried first).
    static altheon_circle_config_t circ = { .ack_wait_s=90, .speak=my_tts_speak };
    circ.relay_url = netc.relay_url;  circ.token = dev_token;
    circ.home_name = altheon_config_get("home_name", "");
    circ.address   = altheon_config_get("address", "");
    circ.home_lang = altheon_config_get("home_lang", "en");
    altheon_circle_init(&circ);
    altheon_notifier_t circle=altheon_make_circle_notifier();
    altheon_emergency_add_notifier(&circle);
    altheon_emergency_add_notifier(&cg); altheon_emergency_add_notifier(&ce);

    // 2. Vision -> emergency
    altheon_vision_config_t vis={ .poll_interval_ms=300 };
    altheon_vision_init(&vis);
#if ALTHEON_DEMO_DATA
    altheon_camera_t cam={ .id="cam_living",.url="rtsp://user:pass@192.168.1.50/live",
        .zone="living",.care_zone=true };
    altheon_vision_add_camera(&cam);
#endif
    // known persons / members are registered with the persona block below

    // 3. Persona (wake words) -> UI  — 6 personas, 12 languages
    altheon_persona_config_t per = {
        .always_listening = true,
        .default_lang     = ALTHEON_LANG_EN,   // change to ALTHEON_LANG_IT etc. for your household
        .styles = {
            [ALTHEON_PERSONA_ALTHEON] = { .skin_key="sentinel_blue",  .tts_voice_override=altheon_config_get("voice_altheon",""), .display_name="Altheon" },
            [ALTHEON_PERSONA_BUDDY]  = { .skin_key="buddy_cyan",     .tts_voice_override=altheon_config_get("voice_buddy",""), .display_name="Buddy"  },
            [ALTHEON_PERSONA_BOB]    = { .skin_key="bob_silver",     .tts_voice_override=altheon_config_get("voice_bob",""), .display_name="Bob"    },
            [ALTHEON_PERSONA_FAYE]   = { .skin_key="faye_green",     .tts_voice_override=altheon_config_get("voice_faye",""), .display_name="Faye"   },
            [ALTHEON_PERSONA_MAYA]   = { .skin_key="maya_red",       .tts_voice_override=altheon_config_get("voice_maya",""), .display_name="Maya"   },
            [ALTHEON_PERSONA_CASSIE] = { .skin_key="cassie_violet",  .tts_voice_override=altheon_config_get("voice_cassie",""), .display_name="Cassie" },
        },
        .hooks = { .apply_style=ui_apply_style, .speak=persona_speak, .enroll_face=my_enroll_face,
                   .on_language_change=on_lang_change },
    };
    altheon_persona_init(&per);
    {   // name, colour and voice from the start: the agent used last
        altheon_persona_id_t first = altheon_persona_find(altheon_config_get("agent", "altheon"));
        altheon_persona_switch_quiet(first < ALTHEON_PERSONA_MAX ? first : ALTHEON_PERSONA_ALTHEON);
        static const altheon_xz_cbs_t xcb = { .on_link=xz_link, .on_state=xz_state, .on_text=xz_text, .on_problem=xz_problem, .on_emotion=xz_emotion };
        altheon_xz_init(&xcb);
        if (!strcmp(altheon_config_get("speaker", ""), "on")) speaker_start();
        s_brain_xz = !strcmp(altheon_config_get("brain", ""), "xiaozhi");
        if (altheon_xz_linked(ALTHEON_XZ_MAIN)) { altheon_gemini_extra_name(xz_name()); if (!strcmp(altheon_config_get("agent", ""), "xiaozhi")) xz_select(); }
    }
    altheon_persona_set_flirt(strcmp(altheon_config_get("flirt", "on"), "off") != 0);   // setup page
    altheon_persona_set_growth_enabled(strcmp(altheon_config_get("growth", "on"), "off") != 0);

    // Household recognition: register members, each with a relationship role.
#if ALTHEON_DEMO_DATA
    altheon_member_t members[] = {
        { .person_id="marco",  .name="Marco",  .role=ALTHEON_ROLE_PRIMARY }, // brother/best friend
        { .person_id="giulia", .name="Giulia", .role=ALTHEON_ROLE_PARTNER }, // charming secondary
        { .person_id="luca",   .name="Luca",   .role=ALTHEON_ROLE_CHILD   }, // parent tone
        { .person_id="nonna",  .name="Nonna",  .role=ALTHEON_ROLE_ELDER   }, // nurse/carer tone
    };
    for (int i=0;i<4;i++) {
        altheon_persona_add_member(&members[i]);
        altheon_vision_add_known_person(members[i].person_id); // not intruders
    }
#endif
    // No camera service configured -> nobody can be recognised by face, so the
    // person at the panel is the owner. With cameras, strangers stay guests.
    bool have_cameras = ALTHEON_DEMO_DATA;   // set true once your vision service + cameras run
    altheon_persona_set_default_role(have_cameras ? ALTHEON_ROLE_GUEST : ALTHEON_ROLE_PRIMARY);
    altheon_vision_set_presence_cb(on_presence, NULL); // face recog -> speaker
    altheon_vision_set_occupancy_cb(on_occupancy, NULL); // people per room -> heating
    altheon_vision_set_visitor_cb(on_visitor, NULL);     // greet visitors at the door
    altheon_vision_set_intruder_cb(on_intruder, NULL);   // warning through the camera
    altheon_vision_set_room_cb(on_room, NULL);           // projector-room mic, students' tablets, quiz taps
    // Face recognition + enrollment run in the Python vision service:
    {   // vision service address + token from the setup page (defaults: the example values)
        static char ev[160], en[160];
        const char *vb = altheon_config_get("vision_url", "");
        if (vb[0]) { snprintf(ev, sizeof ev, "%s/events", vb); snprintf(en, sizeof en, "%s/enroll", vb);
                     s_vision.events_url = ev; s_vision.enroll_url = en; have_cameras = true;
                     snprintf(s_door_base, sizeof s_door_base, "%s", vb);
                     altheon_persona_set_default_role(ALTHEON_ROLE_GUEST); }
        const char *vt = altheon_config_get("vision_token", ""); if (vt[0]) s_vision.token = vt;
    }
    if (s_door_base[0]) {     // only when a camera service is set up: asking an address that isn't there slows everything
        altheon_detector_t vdet = altheon_detector_server(&s_vision);
        altheon_face_enroller_t venr = altheon_enroller_server(&s_vision);
        altheon_vision_set_detector(&vdet);
        altheon_vision_set_enroller(&venr);
    }

    // 4. Netguard
    altheon_netguard_config_t ng={ .scan_interval_s=60,.pause_grace_s=120,
        .speak=my_tts_speak,.alert=my_push_alert };
    altheon_netguard_init(&ng);
    altheon_router_backend_t be=altheon_router_homeassistant(&s_ha);
    if (s_ha.token[0]) altheon_netguard_set_backend(&be);      // only with Home Assistant set up
#if ALTHEON_DEMO_DATA
    altheon_netguard_add_device("iPad","switch.ipad_internet_access");
    altheon_netguard_add_pause_window("iPad",ALTHEON_EVERYDAY,21*60+30,7*60);
#endif

    // 4b. Elder care: medication reminders + wellbeing monitoring
    altheon_care_config_t care={ .ack_window_s=600, .window_hours=24,
        .speak=my_tts_speak, .alert=my_push_alert };
    altheon_care_init(&care);
#if ALTHEON_DEMO_DATA
    altheon_med_t med_nonna={ .id="bp_am", .person_id="nonna",
        .label="morning blood-pressure pill", .times={8*60}, .n_times=1, .days_mask=0x7F };
    altheon_care_add_med(&med_nonna);
#endif

    // 5. Comms (your accounts) with confirm gate
    altheon_comms_config_t cm={ .confirm_sends=true,.confirm=comms_confirm,.speak=my_tts_speak };
    altheon_comms_init(&cm);
    altheon_channel_t c_phone=altheon_channel_webhook("phone",&s_phone);   // universal bridge
    altheon_channel_t c_wa=altheon_channel_webhook("whatsapp",&s_wa_bridge); // WA calls/msgs via phone
    altheon_channel_t c_ig=altheon_channel_webhook("instagram",&s_ig_bridge);
    altheon_channel_t c_cell=altheon_channel_cellular(&s_dialer);          // real voice calls
    altheon_comms_add_channel(&c_phone);
    altheon_comms_add_channel(&c_wa);
    altheon_comms_add_channel(&c_ig);
    altheon_comms_add_channel(&c_cell);
    // Contacts the user grants access to (allowed=true). Load from NVS in practice.
#if ALTHEON_DEMO_DATA
    altheon_contact_t ct_mom   = { .name="Mom",   .phone="+393331112222", .allowed=true };
    altheon_contact_t ct_marco = { .name="Marco", .phone="+393334445555",
                                  .instagram="marco.ig", .allowed=true };
    altheon_comms_add_contact(&ct_mom);
    altheon_comms_add_contact(&ct_marco);
#endif

    // 6. Agent (brain) + tools
    altheon_agent_config_t ag={ .system_prompt=persona_prompt, .speak=my_tts_speak, .on_state=ui_agent_state };
    altheon_agent_init(&ag);
    altheon_tool_t t_pause={ .name="pause_device",
        .description="Pause a household device's internet for N minutes",
        .params_schema="{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"},\"minutes\":{\"type\":\"integer\"}},\"required\":[\"name\"]}",
        .run=tool_pause_device };
    altheon_tool_t t_send={ .name="send_message",
        .description="Send a message on a channel (phone/whatsapp/instagram/email)",
        .params_schema="{\"type\":\"object\",\"properties\":{\"channel\":{\"type\":\"string\"},\"to\":{\"type\":\"string\"},\"text\":{\"type\":\"string\"}},\"required\":[\"channel\",\"to\",\"text\"]}",
        .run=tool_send_message };
    altheon_tool_t t_pw={ .name="check_password",
        .description="Check if one of the user's passwords appears in breaches",
        .params_schema="{\"type\":\"object\",\"properties\":{\"password\":{\"type\":\"string\"}},\"required\":[\"password\"]}",
        .run=tool_check_password };
    altheon_tool_t t_intro={ .name="introduce_person",
        .description="Introduce/enroll a new person so Altheon recognizes them by camera next time",
        .params_schema="{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"},\"person_id\":{\"type\":\"string\"},\"role\":{\"type\":\"string\",\"enum\":[\"primary\",\"partner\",\"child\",\"elder\",\"guest\"]}},\"required\":[\"name\",\"role\"]}",
        .run=tool_introduce_person };
    altheon_tool_t t_call={ .name="call_contact",
        .description="Place a call to a saved contact over a platform",
        .params_schema="{\"type\":\"object\",\"properties\":{\"contact\":{\"type\":\"string\"},\"platform\":{\"type\":\"string\",\"enum\":[\"cellular\",\"whatsapp\",\"instagram\",\"telegram\"]}},\"required\":[\"contact\"]}",
        .run=tool_call_contact };
    altheon_tool_t t_msg={ .name="message_contact",
        .description="Send a message to a saved contact over a platform",
        .params_schema="{\"type\":\"object\",\"properties\":{\"contact\":{\"type\":\"string\"},\"platform\":{\"type\":\"string\",\"enum\":[\"whatsapp\",\"instagram\",\"telegram\",\"cellular\",\"email\"]},\"text\":{\"type\":\"string\"}},\"required\":[\"contact\",\"text\"]}",
        .run=tool_message_contact };
    altheon_agent_register_tool(&t_pause);
    altheon_agent_register_tool(&t_send);
    altheon_agent_register_tool(&t_pw);
    altheon_agent_register_tool(&t_intro);
    altheon_tool_t t_meds={ .name="took_medication",
        .description="Mark that a person acknowledged taking their medication",
        .params_schema="{\"type\":\"object\",\"properties\":{\"person_id\":{\"type\":\"string\"}},\"required\":[\"person_id\"]}",
        .run=tool_took_meds };
    altheon_tool_t t_well={ .name="note_wellbeing_signal",
        .description="Record an observed wellbeing signal (confusion, no_response, no_activity, fall, distress). Observation only, never a diagnosis.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"person_id\":{\"type\":\"string\"},\"signal\":{\"type\":\"string\",\"enum\":[\"confusion\",\"no_response\",\"no_activity\",\"fall\",\"distress\"]},\"detail\":{\"type\":\"string\"}},\"required\":[\"person_id\",\"signal\"]}",
        .run=tool_note_wellbeing };
    altheon_agent_register_tool(&t_call);
    altheon_agent_register_tool(&t_msg);
    altheon_tool_t t_bt={ .name="connect_bluetooth",
        .description="Connect Altheon's audio to a Bluetooth device (headphones, speaker, car) by name; omit target to reconnect the last one",
        .params_schema="{\"type\":\"object\",\"properties\":{\"target\":{\"type\":\"string\"}}}",
        .run=tool_connect_bluetooth };
    altheon_tool_t t_pair={ .name="pair_device",
        .description="Enter pairing for one kind of device only: headphones, speaker, car, or glasses",
        .params_schema="{\"type\":\"object\",\"properties\":{\"kind\":{\"type\":\"string\",\"enum\":[\"headphones\",\"speaker\",\"car\",\"glasses\"]}},\"required\":[\"kind\"]}",
        .run=tool_pair_device };
    altheon_agent_register_tool(&t_meds);
    altheon_agent_register_tool(&t_well);
    altheon_agent_register_tool(&t_bt);
    altheon_agent_register_tool(&t_pair);

    // Tool: toggle free-hotspot fallback
    // "Altheon, disable free hotspot" / "Altheon, enable free hotspot"
    static altheon_tool_t t_freespot = {
        .name = "set_freespot",
        .description = "Enable or disable automatic connection to free/open Wi-Fi hotspots "
                       "when no saved networks are available.",
        .params_schema = "{\"type\":\"object\",\"properties\":{\"enabled\":{\"type\":\"boolean\"}},\"required\":[\"enabled\"]}",
        .run = tool_set_freespot };
    altheon_agent_register_tool(&t_freespot);

    // Tool: switch persona voice
    // "Switch to Bob" / "activez Maya" / "passa a Cassie"
    static altheon_tool_t t_persona = {
        .name = "switch_persona",
        .description = "Switch to a different AI persona. "
                       "Options: altheon, buddy, bob, faye, maya, cassie. "
                       "Args: {\"persona\": \"<name>\"}",
        .params_schema = "{\"type\":\"object\","
                         "\"properties\":{\"persona\":{\"type\":\"string\","
                         "\"enum\":[\"altheon\",\"buddy\",\"bob\",\"faye\",\"maya\",\"cassie\"]}},"
                         "\"required\":[\"persona\"]}",
        .run = tool_switch_persona };
    altheon_agent_register_tool(&t_persona);

    // Tool: switch language
    // "Switch to Italian" / "parla spagnolo" / "change to Japanese"
    static altheon_tool_t t_lang = {
        .name = "switch_language",
        .description = "Altheon already replies in whatever language the user speaks (automatic). "
                       "Call this ONLY when the user explicitly asks to lock one language "
                       "(e.g. 'always speak Italian') or to go back to automatic ('auto'). "
                       "Accepts language names (Italian, Greek...), ISO codes (it, el...) or 'auto'.",
        .params_schema = "{\"type\":\"object\","
                         "\"properties\":{\"language\":{\"type\":\"string\"}},"
                         "\"required\":[\"language\"]}",
        .run = tool_switch_language };
    altheon_agent_register_tool(&t_lang);

    static altheon_tool_t t_ca={ .name="circle_add",
        .description="Add a person (max 10) to the emergency circle: they are called together if something happens. They must reply YES to an SMS first.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"},\"phone\":{\"type\":\"string\"},\"language\":{\"type\":\"string\"}},\"required\":[\"name\",\"phone\"]}",
        .run=tool_circle_add };
    static altheon_tool_t t_cr={ .name="circle_remove", .description="Remove a person from the emergency circle.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"}},\"required\":[\"name\"]}", .run=tool_circle_remove };
    static altheon_tool_t t_cl={ .name="circle_list", .description="List the emergency circle and who has confirmed.",
        .params_schema="{\"type\":\"object\",\"properties\":{}}", .run=tool_circle_list };
    static altheon_tool_t t_cs={ .name="circle_say", .description="Speak to everyone on the active emergency group call (answer their questions, give updates).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"}},\"required\":[\"text\"]}", .run=tool_circle_say };
    static altheon_tool_t t_ce={ .name="call_emergency",
        .description="Only when a person present ASKS for an ambulance/police/fire: dial the local emergency number on speaker so THEY can talk. Never call on your own.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"service\":{\"type\":\"string\",\"enum\":[\"medical\",\"police\",\"fire\"]}},\"required\":[\"service\"]}",
        .run=tool_call_emergency };
    altheon_agent_register_tool(&t_ca); altheon_agent_register_tool(&t_cr); altheon_agent_register_tool(&t_cl);
    static altheon_tool_t t_cm={ .name="circle_set_mode",
        .description="Choose how the emergency circle is reached: conference (one group phone call), individual (simultaneous private calls, Altheon talks to each person separately), whatsapp (private WhatsApp chats), zoom (Zoom meeting link).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"mode\":{\"type\":\"string\",\"enum\":[\"conference\",\"individual\",\"whatsapp\",\"zoom\"]}},\"required\":[\"mode\"]}",
        .run=tool_circle_mode };
    altheon_agent_register_tool(&t_cs); altheon_agent_register_tool(&t_ce); altheon_agent_register_tool(&t_cm);
    static altheon_tool_t t_setup={ .name="open_setup",
        .description="Reopen the Altheon-Setup Wi-Fi page to change Wi-Fi, keys, address or country.",
        .params_schema="{\"type\":\"object\",\"properties\":{}}", .run=tool_open_setup };
    altheon_agent_register_tool(&t_setup);
    static altheon_tool_t t_vol={ .name="set_volume",
        .description="Change the speaker volume: level 0-100, or step (+15 for 'volume up', -15 for 'quieter').",
        .params_schema="{\"type\":\"object\",\"properties\":{\"level\":{\"type\":\"integer\"},\"step\":{\"type\":\"integer\"}}}",
        .run=tool_set_volume };
    altheon_agent_register_tool(&t_vol);
    static altheon_tool_t t_heat={ .name="control_heater",
        .description="Control the home heating (thermostats via Home Assistant). By default heating follows people: comfort temperature when the cameras see someone in the room, eco when it is empty, away when nobody is home; a temperature set here is kept for 2 hours. room: words naming the room (e.g. 'living room', 'salotto'); omit for the main one. action: on/off, or auto_on/auto_off to switch following people. temperature: target in °C (5-30).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"room\":{\"type\":\"string\"},\"action\":{\"type\":\"string\",\"enum\":[\"on\",\"off\",\"auto_on\",\"auto_off\"]},\"temperature\":{\"type\":\"number\"}}}",
        .run=tool_control_heater };
    static altheon_tool_t t_devs={ .name="home_devices",
        .description="List what is on the home page: heaters with temperatures, lights, switches, media players, and every wireless device connected (Wi-Fi or Bluetooth).",
        .params_schema="{\"type\":\"object\",\"properties\":{}}", .run=tool_home_devices };
    altheon_agent_register_tool(&t_heat); altheon_agent_register_tool(&t_devs);
    static altheon_tool_t t_flight={ .name="track_flight",
        .description="Track a flight live: where it is now, altitude, speed, heading, and its route (from/to). flight: a flight number as on the ticket (AZ610, FR 1234, U2 8123), a radio callsign (ITY610) or an aircraft registration (EI-DTB). Answer in plain words, describing the position by the nearest country/region/city you can infer from lat/lon. Data from the open adsb.lol network; if not found, the plane may be on the ground or over the ocean.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"flight\":{\"type\":\"string\"}},\"required\":[\"flight\"]}",
        .run=tool_track_flight };
    altheon_agent_register_tool(&t_flight);
    static altheon_tool_t t_cams={ .name="cameras",
        .description="List every home camera: id, area, whether it is live and whether it has a speaker Altheon can talk through.",
        .params_schema="{\"type\":\"object\",\"properties\":{}}", .run=tool_cameras };
    static altheon_tool_t t_look={ .name="look_camera",
        .description="Look through the owner's own home cameras right now and say what is there. camera: a camera id, or 'all'. question: what to look for (e.g. 'is anyone in the garden?', 'is the gate closed?'). Describe people by what they do and wear; don't guess who strangers are.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"camera\":{\"type\":\"string\"},\"question\":{\"type\":\"string\"}}}", .run=tool_look_camera };
    static altheon_tool_t t_ann={ .name="announce",
        .description="Say something out loud in Altheon's voice through the home: to = 'all' (every camera speaker, every connected Bluetooth speaker and the smart speakers), 'cameras', 'bluetooth', or one camera id. Use when the owner asks to call someone, make an announcement, or talk to someone outside.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"},\"to\":{\"type\":\"string\"}},\"required\":[\"text\"]}", .run=tool_announce };
    static altheon_tool_t t_bta={ .name="bluetooth_speakers",
        .description="Bluetooth speakers of the home hub. action: list (paired and connected), scan (also nearby ones), connect or disconnect (device = its address from the list). Connect a new nearby device ONLY when the owner names that device and asks for it: nearby speakers may belong to neighbours. Paired speakers reconnect by themselves.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"list\",\"scan\",\"connect\",\"disconnect\"]},\"device\":{\"type\":\"string\"}}}", .run=tool_bt_audio };
    altheon_agent_register_tool(&t_cams); altheon_agent_register_tool(&t_look);
    altheon_agent_register_tool(&t_ann);  altheon_agent_register_tool(&t_bta);
    static altheon_tool_t t_askc={ .name="ask_character",
        .description="Bring another character on this panel into the conversation for one reply, in their own voice and face: e.g. the user says 'Buddy, do you agree with Altheon?' or 'ask Faye what she thinks'. question = what you (the host) ask them, with the context they need.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"character\":{\"type\":\"string\",\"enum\":[\"Altheon\",\"Buddy\",\"Bob\",\"Faye\",\"Maya\",\"Cassie\"]},\"question\":{\"type\":\"string\"}},\"required\":[\"character\",\"question\"]}", .run=tool_ask_character };
    static altheon_tool_t t_disc={ .name="discuss_with",
        .description="Have a short back-and-forth discussion with another character on a topic, both speaking aloud in turn (rounds 1-3, default 2), when the user asks you to discuss, debate or talk it over with them. Then close it in one or two sentences.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"character\":{\"type\":\"string\",\"enum\":[\"Altheon\",\"Buddy\",\"Bob\",\"Faye\",\"Maya\",\"Cassie\"]},\"topic\":{\"type\":\"string\"},\"rounds\":{\"type\":\"integer\"}},\"required\":[\"character\",\"topic\"]}", .run=tool_discuss };
    static altheon_tool_t t_pers={ .name="personality",
        .description="Each character's own personality notes, grown over time with this household. action: show (what you've become / learned), reset (start fresh; character = a name or 'all'). Only reset when the owner asks.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"show\",\"reset\"]},\"character\":{\"type\":\"string\"}}}", .run=tool_personality };
    altheon_agent_register_tool(&t_askc); altheon_agent_register_tool(&t_disc); altheon_agent_register_tool(&t_pers);
    static altheon_tool_t t_proj={ .name="projector",
        .description="Show yourself on a projector, smart TV, Fire TV Stick, Echo Show, PC or tablet (no screen mirroring: a page plays your face there, no lag). action: list (screens found on the network + the link for any browser), show (device = its address from the list; method: auto, adb for Android projectors/TVs and Fire TV Stick/Cube, cast for Google Cast, hdmi when the hub is plugged into the projector, browser to just give the link, e.g. for an Echo Show: open it in Silk once and bookmark), stop.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"list\",\"show\",\"stop\"]},\"device\":{\"type\":\"string\"},\"method\":{\"type\":\"string\",\"enum\":[\"auto\",\"adb\",\"cast\",\"hdmi\",\"browser\"]}}}", .run=tool_projector };
    static altheon_tool_t t_teach={ .name="teach",
        .description="Give a lesson to students on every open screen (projector, smart TV, tablets, phones): slides with your face, spoken explanations, students' spoken questions answered between slides, and a tap-to-answer quiz. topic, audience (e.g. '10-year-olds', 'high school', 'adults'), minutes (2-20, default 6), quiz (default true). action stop ends it.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"topic\":{\"type\":\"string\"},\"audience\":{\"type\":\"string\"},\"minutes\":{\"type\":\"integer\"},\"quiz\":{\"type\":\"boolean\"},\"action\":{\"type\":\"string\",\"enum\":[\"start\",\"stop\"]}}}", .run=tool_teach };
    altheon_agent_register_tool(&t_proj); altheon_agent_register_tool(&t_teach);
    static altheon_tool_t t_now={ .name="clock", .description="The current local date and time.", .params_schema="{\"type\":\"object\",\"properties\":{}}", .run=tool_now };
    static altheon_tool_t t_tmr={ .name="timer_alarm_reminder",
        .description="Timers, alarms and reminders, rung by the panel (and on screens/speakers). action set: kind timer (in_minutes), alarm (time like 7:30, repeat e.g. 'weekdays', 'every day', 'mon,wed') or reminder (label = what to remind; time or in_minutes; repeat). action list, cancel (id or label), stop (the ringing one), snooze (in_minutes, default 9).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"set\",\"list\",\"cancel\",\"stop\",\"snooze\"]},\"kind\":{\"type\":\"string\",\"enum\":[\"timer\",\"alarm\",\"reminder\"]},\"label\":{\"type\":\"string\"},\"time\":{\"type\":\"string\"},\"in_minutes\":{\"type\":\"number\"},\"repeat\":{\"type\":\"string\"},\"id\":{\"type\":\"integer\"}},\"required\":[\"action\"]}", .run=tool_timer };
    static altheon_tool_t t_lst={ .name="lists",
        .description="Shopping list, to-do list or any named list. action add/remove (items[]), read, clear, send (texts it to the owner's phone). list defaults to shopping.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"add\",\"remove\",\"read\",\"clear\",\"send\"]},\"list\":{\"type\":\"string\"},\"items\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}},\"required\":[\"action\"]}", .run=tool_list };
    static altheon_tool_t t_rtn={ .name="routine",
        .description="Routines like 'good night' or 'I'm home': save (name + steps in plain words), run (returns the steps: then do each with your tools), schedule (time like 22:30, repeat), list, delete. Run a routine when the user says its name.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"save\",\"run\",\"schedule\",\"list\",\"delete\"]},\"name\":{\"type\":\"string\"},\"steps\":{\"type\":\"string\"},\"time\":{\"type\":\"string\"},\"repeat\":{\"type\":\"string\"}},\"required\":[\"action\"]}", .run=tool_routine };
    static altheon_tool_t t_hc={ .name="home_control",
        .description="Control any Home Assistant device by name or entity id: lights (on/off/toggle, brightness 0-100, warmth 2000-6500 K), switches/plugs/fans, covers and blinds (open/close/stop/position 0-100), scenes and scripts (activate), media players (play/pause/stop/next/previous/volume 0-100/on/off), locks (lock only; never unlock).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"device\":{\"type\":\"string\"},\"action\":{\"type\":\"string\"},\"value\":{\"type\":\"number\"}},\"required\":[\"device\",\"action\"]}", .run=tool_home_control };
    static altheon_tool_t t_wx={ .name="weather", .description="Current weather and forecast (1-7 days) for a place (default: home).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"place\":{\"type\":\"string\"},\"days\":{\"type\":\"integer\"}}}", .run=tool_weather };
    static altheon_tool_t t_mu={ .name="music",
        .description="Play internet radio (a station name or a genre like 'jazz', 'RTL 102.5', 'classical') on the home's speakers: the hub's Bluetooth speakers, open screens and Home Assistant speakers. where = 'all' or a speaker name. action stop.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"play\",\"stop\"]},\"query\":{\"type\":\"string\"},\"where\":{\"type\":\"string\"}}}", .run=tool_music };
    altheon_agent_register_tool(&t_now); altheon_agent_register_tool(&t_tmr); altheon_agent_register_tool(&t_lst);
    static altheon_tool_t t_shop={ .name="shop",
        .description="Amazon, eBay or Deliveroo: shows a code on the screen that opens the store's search on the owner's phone. You can never buy or order for them; never ask for passwords or cards.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"store\":{\"type\":\"string\",\"enum\":[\"amazon\",\"ebay\",\"deliveroo\"]},\"query\":{\"type\":\"string\"},\"country\":{\"type\":\"string\",\"description\":\"it, uk, de, fr, es or com; default it\"}},\"required\":[\"store\",\"query\"]}", .run=tool_shop };
    altheon_agent_register_tool(&t_shop);
    altheon_agent_register_tool(&t_rtn); altheon_agent_register_tool(&t_hc);  altheon_agent_register_tool(&t_wx); altheon_agent_register_tool(&t_mu);
    s_daily_mx = xSemaphoreCreateMutex();
    daily_load();
    setenv("TZ", altheon_config_get("tz", "CET-1CEST,M3.5.0,M10.5.0/3"), 1); tzset();
    xTaskCreate(daily_task, "daily", 6144, NULL, 3, NULL);
    static altheon_tool_t t_voice={ .name="set_voice",
        .description="Change a character's voice. voice: 'native' (a native ElevenLabs voice for whichever language is spoken; the default for all but Altheon), an ElevenLabs voice by name (e.g. Chiara, Donovan, Otto, Kyoko, or the owner's own voices Altheon and Denisa), an OpenAI voice (alloy, ash, ballad, coral, echo, sage, shimmer, verse, marin, cedar), 'default', or for Altheon 'custom' (his own voice). For Altheon only: delivery 'matched' (to the owner's recording, default) or 'current', and chamber_effect true/false (extra depth and a faint metallic room).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"character\":{\"type\":\"string\",\"enum\":[\"altheon\",\"buddy\",\"bob\",\"faye\",\"maya\",\"cassie\"]},\"voice\":{\"type\":\"string\"},\"delivery\":{\"type\":\"string\"},\"chamber_effect\":{\"type\":\"boolean\"}}}",
        .run=tool_set_voice };
    altheon_agent_register_tool(&t_voice);

    // ---- Career assistant: job search, CV, cover letter ----------------------
    static altheon_career_config_t car;
    car.jobs_url = netc.relay_url ? s_jobs_url : NULL;  car.token = dev_token;
    altheon_career_init(&car);
    static altheon_tool_t t_car_save = { .name="career_save_profile",
        .description="Save facts the user states about their work experience (title, years, skills, experience, education, languages, location, target_role, contact). Only what the user said.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"},\"title\":{\"type\":\"string\"},\"years\":{\"type\":\"integer\"},\"skills\":{\"type\":\"string\"},\"experience\":{\"type\":\"string\"},\"education\":{\"type\":\"string\"},\"languages\":{\"type\":\"string\"},\"location\":{\"type\":\"string\"},\"target_role\":{\"type\":\"string\"},\"contact\":{\"type\":\"string\"}}}",
        .run=tool_career_save };
    static altheon_tool_t t_car_get = { .name="career_get_profile",
        .description="Get the speaker's saved career profile and the rules for writing a CV or cover letter. Call before writing either.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"purpose\":{\"type\":\"string\",\"enum\":[\"search\",\"cv\",\"cover_letter\"]}},\"required\":[\"purpose\"]}",
        .run=tool_career_get };
    static altheon_tool_t t_jobs = { .name="find_jobs",
        .description="Search current job listings matching the user's experience. Read the top 3 aloud briefly (title, company, place).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"role\":{\"type\":\"string\"},\"location\":{\"type\":\"string\"}},\"required\":[\"role\"]}",
        .run=tool_find_jobs };
    static altheon_tool_t t_doc = { .name="send_career_document",
        .description="Send a finished CV or cover letter to the USER's own phone/email for review. Never to an employer.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"kind\":{\"type\":\"string\",\"enum\":[\"cv\",\"cover_letter\"]},\"text\":{\"type\":\"string\"}},\"required\":[\"kind\",\"text\"]}",
        .run=tool_send_career_doc };
    static altheon_tool_t t_car_del = { .name="career_forget",
        .description="Delete the speaker's saved career data when they ask.",
        .params_schema="{\"type\":\"object\",\"properties\":{}}", .run=tool_career_forget };
    altheon_agent_register_tool(&t_car_save);
    altheon_agent_register_tool(&t_car_get);
    altheon_agent_register_tool(&t_jobs);
    altheon_agent_register_tool(&t_doc);
    altheon_agent_register_tool(&t_car_del);

    altheon_bsp_keys(on_key);
    if (!strcmp(altheon_config_get("listen_mode", "tap"), "always") && altheon_config_ready()) { altheon_audio_set_always(true); show_listen_mode(true); }
    ESP_LOGI(TAG,"Altheon online. All subsystems initialized.");

    // In your WakeNet callback:
    //   altheon_persona_on_wake(ALTHEON_PERSONA_ALTHEON);  // or BUDDY/BOB/FAYE/MAYA/CASSIE
    //   altheon_audio_listen();   // capture the utterance -> STT -> on_transcript -> agent
    // User can say "Switch to Bob" / "Switch to Italian" at any time — handled by agent tools.
    // In your LVGL task loop: lv_timer_handler(); altheon_ui_tick();
}
