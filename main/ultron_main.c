// ultron_main.c — wires all Ultron components together.
//
// Glue/example. TTS, LVGL display/touch bring-up, mic/STT and the wake-word
// engine are YOUR platform code, shown here as the hooks each component needs.

#include <string.h>
#include <strings.h>
#include <stdio.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cJSON.h"
#include "ultron_bsp.h"

#include "ultron_emergency.h"
#include "ultron_notifiers.h"
#include "ultron_vision.h"
#include "ultron_detector_server.h"
#include "ultron_audio.h"
#include "ultron_rt.h"
#include "ultron_stt.h"
#define ULTRON_AVATAR_NO_LVGL
#include "ultron_avatar.h"
#include "ultron_persona.h"
#include "ultron_netguard.h"
#include "ultron_router_backends.h"
#include "ultron_agent.h"
#include "ultron_ui.h"
#include "ultron_comms.h"
#include "ultron_comms_channels.h"
#include "ultron_care.h"
#include "ultron_net.h"
#include "ultron_bt.h"
#include "ultron_glasses.h"
#include "ultron_career.h"
#include "ultron_circle.h"
#include "ultron_region.h"
#include "ultron_config.h"
#include "nvs_flash.h"

#define TAG "ultron_main"

// Sample household (Marco, Giulia, Luca, Nonna + contacts + a pill reminder)
// for demos only. Real installs start empty: introduce people by voice
// ("Ultron, this is Giulia, my partner") and add contacts in the phone app.
#ifndef ULTRON_DEMO_DATA
#define ULTRON_DEMO_DATA 0
#endif

// ---- platform hooks (implement with your TTS / audio) -----------------------
static void my_tts_speak(const char *text, void *ctx) {
    (void)ctx; ESP_LOGI(TAG, "[TTS] %s", text);
    ultron_ui_show_message(text);
    ultron_audio_speak(text);          // cloud TTS -> I2S (-> BT headset/car if connected)
    ultron_glasses_send_hud(text);     // caption on the glasses lens
}
// Persona hook: speak in the persona's language (tag selects TTS language).
static void persona_speak(const char *text, const char *tts_lang, void *ctx){
    (void)tts_lang; my_tts_speak(text, ctx);  // TTS engine auto-detects; tag kept for engines that need it
}
// Persona hook: language changed -> update STT hint + on-screen locale.
static void on_lang_change(ultron_lang_id_t lang, const ultron_lang_desc_t *d, void *ctx){
    (void)lang; (void)ctx;
    // Auto mode: no hint, so Whisper detects whatever language is spoken.
    // Locked mode: hint the chosen language for better accuracy.
    ultron_audio_set_stt_language(ultron_persona_auto_language() ? NULL : d->stt_tag);
    ultron_ui_set_language(d->name, d->rtl);
}
// STT detected the spoken language -> reply in it (automatic language mode).
static bool s_lang_heard;   // did STT name a language for this utterance?
static void on_stt_language(const char *whisper_lang, void *ctx){
    (void)ctx;
    ultron_persona_on_detected_language(whisper_lang);
    s_lang_heard = whisper_lang && whisper_lang[0];   // even outside the 12: trust it, don't guess
}
// STT result -> hand to the agent (blocks on network; fine on the listen task).
static void on_transcript(const char *text, void *ctx){
    (void)ctx;
    // Speech recognition wasn't sure of the language: read it from the words.
    // Still unsure (a lone "ok") -> keep the language of the conversation.
    if (!s_lang_heard && ultron_persona_auto_language()) {
        const char *g = ultron_persona_guess_language(text);
        if (g) { ESP_LOGI(TAG, "language from words: %s", g); ultron_persona_on_detected_language(g); }
    }
    s_lang_heard = false;    // reset for the next utterance
    ultron_agent_submit_utterance(text);
}
// Connectivity status -> on-screen line (works on home Wi-Fi, hotspot, hotel).
static void on_net_state(ultron_net_state_t s, const char *ip, void *ctx){
    (void)ip; (void)ctx;
    ultron_ui_set_net(
        s==ULTRON_NET_ONLINE   ? "Online" :
        s==ULTRON_NET_CAPTIVE  ? "Wi-Fi portal — finish login" :
        s==ULTRON_NET_CONNECTING ? "Connecting..." : "Offline");
}
// A command pushed from the relay while Ultron is remote-controlled.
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
            ultron_net_add_network(ssid, pass?pass:"");
            ESP_LOGW(TAG, "added shared network '%s'", ssid);
        }
    } else if (type && !strcmp(type,"network_beacon")) {
        // Phone says: "I just connected to <ssid> with priority <p>".
        // User already gave consent on the phone. Ultron switches if the
        // network is significantly better than the current one.
        const char *ssid = cJSON_GetStringValue(cJSON_GetObjectItem(r,"ssid"));
        const char *pass = cJSON_GetStringValue(cJSON_GetObjectItem(r,"pass"));
        cJSON *pj = cJSON_GetObjectItem(r,"priority");
        int priority = pj ? (int)pj->valuedouble : ULTRON_NET_PRIO_KNOWN;
        if (ssid && *ssid) {
            esp_err_t e = ultron_net_on_beacon(ssid, pass, priority);
            ESP_LOGW(TAG, "network_beacon ssid='%s' prio=%d → %s",
                     ssid, priority, e==ESP_OK?"ok":"ignored");
        }
    } else if (type && !strcmp(type,"circle_ack")) {
        // A circle member pressed 1/2 or said yes/no on the group call.
        ultron_circle_on_ack(cJSON_GetStringValue(cJSON_GetObjectItem(r,"member")),
                             cJSON_GetStringValue(cJSON_GetObjectItem(r,"status")));
    } else if (type && !strcmp(type,"circle_consent")) {
        cJSON *y=cJSON_GetObjectItem(r,"yes");
        ultron_circle_on_consent(cJSON_GetStringValue(cJSON_GetObjectItem(r,"phone")), cJSON_IsTrue(y));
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
            ultron_agent_submit_utterance(u);
        } else if (who && txt) {
            ESP_LOGI(TAG,"circle: %s asked privately, relay AI answered", who);
        }
    }
    // else: route to agent as if spoken, or handle other structured actions.
    cJSON_Delete(r);
}
// Setup page (http://192.168.4.1 on the "Ultron-Setup" Wi-Fi) -> NVS settings.
static void on_setup_form(const char *body, void *ctx){ (void)ctx; ultron_config_apply_form(body); }
// Settings-derived strings (filled at boot from NVS, must outlive init).
static char s_ai_chat[160], s_ai_stt[160], s_ai_tts[160], s_ai_rt[200], s_jobs_url[200];
static const char *cfg_relay(void){ return ultron_config_get("relay_url", ""); }

// Bluetooth audio (headset/speaker/car) status.
static void on_bt_state(ultron_bt_state_t s, const ultron_bt_device_t *d, void *ctx){
    (void)ctx; ESP_LOGI(TAG, "[BT] state=%d dev=%s", s, d?d->name:"");
}
static void on_bt_found(const ultron_bt_device_t *d, void *ctx){
    (void)ctx; ESP_LOGI(TAG, "[BT] found %s (%s)", d->name, d->addr);
}
// Tap the orb on the screen: greet in the current character, then listen.
// (The "Ultron"/"Buddy" voice wake word needs the optional esp-sr models.)
static void talk_task(void *arg){
    (void)arg;
    ultron_persona_on_wake(ultron_persona_active());     // greeting = network TTS, so not in the LVGL task
    ultron_ui_set_status(ULTRON_UI_LISTENING);
    if (ultron_audio_listen() != ESP_OK) ESP_LOGW(TAG, "already listening");
    vTaskDelete(NULL);
}
static void on_tap_to_talk(void *ctx){
    (void)ctx;                                           // runs in the LVGL task: hand off at once
    xTaskCreate(talk_task, "tap_talk", 6144, NULL, 5, NULL);
}
// Reopen the setup page later (long-press the orb, or "Ultron, open setup").
static void open_setup(void *ctx){
    (void)ctx;
    ultron_net_start_provisioning();
    char m[160];
    snprintf(m, sizeof m, "Setup open: join Wi-Fi \"Ultron-Setup\" (password %s), then open 192.168.4.1",
             ultron_config_get("setup_pass", "ultron1234"));
    ultron_ui_show_message(m);
}
// "Volume up" / "volume 80" / "quieter"
static int s_volume = 70;
static int tool_set_volume(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    cJSON *lv=cJSON_GetObjectItem(a,"level"); cJSON *st=cJSON_GetObjectItem(a,"step");
    if (lv && cJSON_IsNumber(lv)) s_volume = lv->valueint;
    else if (st && cJSON_IsNumber(st)) s_volume += st->valueint;
    if (s_volume < 0) s_volume = 0;
    if (s_volume > 100) s_volume = 100;
    esp_err_t e = ultron_bsp_set_volume(s_volume);
    snprintf(out,n,"{\"ok\":%s,\"volume\":%d}", e==ESP_OK?"true":"false", s_volume);
    cJSON_Delete(a); return 0;
}
// ---- Living avatars: which skin each character wears ------------------------
static const char *const PID[ULTRON_PERSONA_MAX] = { "ultron","buddy","bob","faye","maya","cassie" };
static void show_avatar_for(ultron_persona_id_t p){
    if (p >= ULTRON_PERSONA_MAX) return;
    char key[24]; snprintf(key, sizeof key, "skin_%s", PID[p]);
    const char *sk = ultron_config_get(key, "");
    ultron_ui_set_avatar(sk[0] ? sk : ultron_avatar_default_skin(PID[p]), PID[p]);
}
static void on_speaker_level(float lv, void *ctx){ (void)ctx; ultron_ui_set_mouth_level(lv); }
// "Bob, wear the wireframe skin" / "give Cassie the holo grid" / "back to your own face"
static int tool_set_skin(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *want=cJSON_GetStringValue(cJSON_GetObjectItem(a,"skin"));
    const char *who =cJSON_GetStringValue(cJSON_GetObjectItem(a,"character"));
    ultron_persona_id_t p=ultron_persona_active();
    if (who) for (int i=0;i<ULTRON_PERSONA_MAX;i++) if (!strcasecmp(who,PID[i])) p=(ultron_persona_id_t)i;
    const char *sk = (want && (!strcasecmp(want,"default")||!strcasecmp(want,"own"))) ? ultron_avatar_default_skin(PID[p])
                   : ultron_avatar_skin_lookup(want);
    if (!sk) {
        int k=snprintf(out,n,"{\"ok\":false,\"skins\":[");
        for (int i=0;ULTRON_SKINS[i].key && k<(int)n-24;i++) k+=snprintf(out+k,n-k,"%s\"%s\"",i?",":"",ULTRON_SKINS[i].name);
        snprintf(out+k,n-k,"]}");
    } else {
        char key[24]; snprintf(key,sizeof key,"skin_%s",PID[p]);
        ultron_config_set(key, sk);
        if (p==ultron_persona_active()) show_avatar_for(p);
        snprintf(out,n,"{\"ok\":true,\"character\":\"%s\",\"skin\":\"%s\"}",PID[p],sk);
    }
    cJSON_Delete(a); return 0;
}
static const ultron_persona_style_t *s_style;   // last applied style (defined with apply_voice)
static void apply_voice(const ultron_persona_style_t *s);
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
    ultron_persona_id_t p=ultron_persona_active();
    if (who) for (int i=0;i<ULTRON_PERSONA_MAX;i++) if (!strcasecmp(who,PID[i])) p=(ultron_persona_id_t)i;
    int changed=0; const char *err=NULL;
    bool to_designed = voice && (ci_has(voice,"custom")||ci_has(voice,"design")||ci_has(voice,"eleven")||ci_has(voice,"own")||ci_has(voice,"original"));
    if (to_designed) {
        if (p!=ULTRON_PERSONA_ULTRON) err="only Ultron has a custom voice";
        else if (!ultron_config_get("el_voice_ultron","")[0] || !ultron_config_get("el_key","")[0]) err="no custom voice yet: add the ElevenLabs key and voice ID on the setup page";
        else { ultron_config_set("ultron_engine","designed"); changed++; }
        voice=NULL;
    }
    if (voice) {
        if (p==ULTRON_PERSONA_ULTRON) ultron_config_set("ultron_engine","openai");   // an OpenAI voice by name
        if (!strcasecmp(voice,"default")) voice="";
        else if (!ultron_rt_voice_valid(voice)) err="unknown voice (alloy, ash, ballad, coral, echo, sage, shimmer, verse, marin, cedar)";
        if (!err) { char key[24]; snprintf(key,sizeof key,"voice_%s",PID[p]); ultron_config_set(key, voice); changed++; }
    }
    if (del && !err) {
        if (p!=ULTRON_PERSONA_ULTRON) err="delivery choice is for Ultron";
        else if (strstr(del,"cold")||strstr(del,"command")||strstr(del,"match")||strstr(del,"record")) { ultron_config_set("ultron_style","cold"); changed++; }
        else if (strstr(del,"current")||strstr(del,"calm")||strstr(del,"default")) { ultron_config_set("ultron_style","current"); changed++; }
        else err="delivery is 'matched' or 'current'";
    }
    if (fx && !err) {
        if (p!=ULTRON_PERSONA_ULTRON) err="the chamber effect is for Ultron";
        else { ultron_config_set("fx_ultron", cJSON_IsTrue(fx)?"on":"off"); changed++; }
    }
    if (changed && p==ultron_persona_active()) apply_voice(s_style);
    if (err) snprintf(out,n,"{\"ok\":false,\"error\":\"%s\"}",err);
    else snprintf(out,n,"{\"ok\":true,\"character\":\"%s\",\"changed\":%d}",PID[p],changed);
    cJSON_Delete(a); return 0;
}
static int tool_open_setup(const char *args,char *out,size_t n,void *u){
    (void)args;(void)u; ultron_role_t r=ultron_persona_active_role();
    if (r!=ULTRON_ROLE_PRIMARY && r!=ULTRON_ROLE_PARTNER) { snprintf(out,n,"{\"denied\":true}"); return 0; }
    open_setup(NULL); snprintf(out,n,"{\"ok\":true,\"note\":\"tell the user the Wi-Fi name and address on the screen\"}"); return 0;
}
// Smart-glasses input: tap to wake, or dictation already transcribed by glasses.
static void on_glass_cmd(ultron_glass_cmd_t c, const char *arg, void *ctx){
    (void)ctx;
    switch (c) {
        case ULTRON_GLASS_WAKE:
            ultron_persona_on_wake(ULTRON_PERSONA_ULTRON);
            ultron_audio_listen();
            break;
        case ULTRON_GLASS_DICTATION:
            if (arg && *arg) ultron_agent_submit_utterance(arg);
            break;
        case ULTRON_GLASS_TAP:     ultron_emergency_confirm(); break; // confirm current prompt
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
static void ui_emergency_hook(const char *phase,int secs,void *ctx){ (void)ctx; ultron_ui_emergency(phase,secs); }
// Ultron's earlier, gentler delivery (setup page: "Ultron delivery: Current").
static const char *ULTRON_STYLE_CURRENT =
    "Deep, low, resonant male voice. Calm, measured and unhurried, with precise diction and quiet, "
    "absolute confidence. Cool and composed, a touch of dry irony. Never shouts, never theatrical.";
// Voice, delivery and effect for the active character, read fresh from settings.
static void apply_voice(const ultron_persona_style_t *s){
    if (!s) return;
    ultron_persona_id_t p = ultron_persona_active();
    char key[24]; snprintf(key, sizeof key, "voice_%s", p < ULTRON_PERSONA_MAX ? PID[p] : "x");
    const char *v = ultron_config_get(key, "");
    if (!v[0]) v = (s->tts_voice_override && s->tts_voice_override[0]) ? s->tts_voice_override : s->tts_voice_en;
    const char *style = s->tts_style;
    if (p == ULTRON_PERSONA_ULTRON && !strcmp(ultron_config_get("ultron_style", "cold"), "current")) style = ULTRON_STYLE_CURRENT;
    ultron_audio_set_voice_style(v, style);
    ultron_audio_set_fx(p == ULTRON_PERSONA_ULTRON && !strcmp(ultron_config_get("fx_ultron", "off"), "on"));
    // Ultron's custom voice (ElevenLabs voice ID), unless switched back to OpenAI.
    const char *elv = ultron_config_get("el_voice_ultron", "");
    bool designed = p == ULTRON_PERSONA_ULTRON && elv[0] &&
                    strcmp(ultron_config_get("ultron_engine", "designed"), "openai") != 0;
    ultron_audio_set_designed_voice(designed ? ultron_config_get("el_key", "") : NULL, designed ? elv : NULL);
}
static void ui_apply_style(const ultron_persona_style_t *s,void *ctx){
    (void)ctx; ultron_ui_set_skin(s->skin_key); ultron_ui_set_persona_name(s->display_name);
    s_style = s;
    apply_voice(s);                              // setup-page / voice-command choices win
    show_avatar_for(ultron_persona_active());    // the character's living avatar
}
static void ui_agent_state(const char *state,void *ctx){
    (void)ctx;
    if (!strcmp(state,"thinking")) ultron_ui_set_status(ULTRON_UI_THINKING);
    else if (!strcmp(state,"speaking")) ultron_ui_set_status(ULTRON_UI_SPEAKING);
    else ultron_ui_set_status(ULTRON_UI_IDLE);
}
static const char *persona_prompt(void *ctx){ (void)ctx; return ultron_persona_system_prompt(); }

// Vision recognizes who's present -> persona adapts to that person.
static void on_presence(const char *person_id,const char *camera_id,void *ctx){
    (void)camera_id; (void)ctx; ultron_persona_set_speaker(person_id);
}

// persona.enroll_face hook -> vision enroll on the camera that can see them.
static int my_enroll_face(const char *person_id,void *ctx){
    (void)ctx; return ultron_vision_enroll(person_id,"cam_living");
}
static ultron_role_t role_from_str(const char *s){
    if (s && !strcmp(s,"primary")) return ULTRON_ROLE_PRIMARY;
    if (s && !strcmp(s,"partner")) return ULTRON_ROLE_PARTNER;
    if (s && !strcmp(s,"child"))   return ULTRON_ROLE_CHILD;
    if (s && !strcmp(s,"elder"))   return ULTRON_ROLE_ELDER;
    return ULTRON_ROLE_GUEST;
}
// Voice: "Ultron, this is Giulia, my partner" -> introduce + enroll face.
static int tool_introduce_person(const char *args,char *out,size_t n,void *u){
    (void)u;
    // Only a trusted resident may introduce (and thereby enroll) someone.
    ultron_role_t r = ultron_persona_active_role();
    if (r != ULTRON_ROLE_PRIMARY && r != ULTRON_ROLE_PARTNER) {
        snprintf(out,n,"{\"denied\":\"only a resident can introduce someone\"}"); return 0;
    }
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"name"));
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItem(a,"person_id"));
    const char *role=cJSON_GetStringValue(cJSON_GetObjectItem(a,"role"));
    esp_err_t e=ultron_persona_introduce(id?id:(name?name:""), name?name:"", role_from_str(role));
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
    int e=ultron_netguard_pause_now(name?name:"",mj?mj->valueint:0);
    snprintf(out,n,"{\"ok\":%s}",e==0?"true":"false"); cJSON_Delete(a); return 0;
}
static int tool_send_message(const char *args,char *out,size_t n,void *u){
    (void)u;
    // Capability gate: children and unrecognized guests cannot send messages.
    ultron_role_t role = ultron_persona_active_role();
    if (role == ULTRON_ROLE_CHILD || role == ULTRON_ROLE_GUEST) {
        snprintf(out,n,"{\"denied\":\"not allowed for this user\"}"); return 0;
    }
    cJSON *a=cJSON_Parse(args);
    const char *ch=cJSON_GetStringValue(cJSON_GetObjectItem(a,"channel"));
    const char *to=cJSON_GetStringValue(cJSON_GetObjectItem(a,"to"));
    const char *tx=cJSON_GetStringValue(cJSON_GetObjectItem(a,"text"));
    int r=ultron_comms_send(ch?ch:"",to?to:"",tx?tx:"");
    snprintf(out,n,"{\"sent\":%s}",r==0?"true":"false"); cJSON_Delete(a); return 0;
}
// "Ultron, call Mom" / "video call Marco on Instagram"
static int tool_call_contact(const char *args,char *out,size_t n,void *u){
    (void)u;
    ultron_role_t r=ultron_persona_active_role();
    if (r==ULTRON_ROLE_CHILD || r==ULTRON_ROLE_GUEST) {
        snprintf(out,n,"{\"denied\":\"not allowed for this user\"}"); return 0;
    }
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"contact"));
    const char *plat=cJSON_GetStringValue(cJSON_GetObjectItem(a,"platform"));
    int rc=ultron_comms_call_contact(name?name:"", plat?plat:"cellular");
    const char *why = rc==0?"placed": rc==-3?"not permitted": rc==-4?"no such handle":"failed";
    snprintf(out,n,"{\"result\":\"%s\"}",why); cJSON_Delete(a); return 0;
}
// "Ultron, WhatsApp Marco that I'm on my way"
static int tool_message_contact(const char *args,char *out,size_t n,void *u){
    (void)u;
    ultron_role_t r=ultron_persona_active_role();
    if (r==ULTRON_ROLE_CHILD || r==ULTRON_ROLE_GUEST) {
        snprintf(out,n,"{\"denied\":\"not allowed for this user\"}"); return 0;
    }
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"contact"));
    const char *plat=cJSON_GetStringValue(cJSON_GetObjectItem(a,"platform"));
    const char *tx=cJSON_GetStringValue(cJSON_GetObjectItem(a,"text"));
    int rc=ultron_comms_message_contact(name?name:"", plat?plat:"whatsapp", tx?tx:"");
    snprintf(out,n,"{\"sent\":%s}",rc==0?"true":"false"); cJSON_Delete(a); return 0;
}
// Elder care tools
static ultron_care_signal_t sig_from_str(const char *s){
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
    ultron_care_ack_med(pid?pid:""); snprintf(out,n,"{\"ok\":true}"); cJSON_Delete(a); return 0;
}
static int tool_note_wellbeing(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *pid=cJSON_GetStringValue(cJSON_GetObjectItem(a,"person_id"));
    const char *s=cJSON_GetStringValue(cJSON_GetObjectItem(a,"signal"));
    const char *d=cJSON_GetStringValue(cJSON_GetObjectItem(a,"detail"));
    ultron_care_signal_t sg=sig_from_str(s);
    if (sg<CARE_SIG_MAX) ultron_care_note_signal(pid?pid:"",sg,d?d:"");
    snprintf(out,n,"{\"noted\":true}"); cJSON_Delete(a); return 0;
}
// "Ultron, connect to my car" / "connect my headphones"
static int tool_connect_bluetooth(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *target=cJSON_GetStringValue(cJSON_GetObjectItem(a,"target"));
    esp_err_t e = (target && *target) ? ultron_bt_connect(target) : ultron_bt_connect_last();
    snprintf(out,n,"{\"ok\":%s}",e==ESP_OK?"true":"false"); cJSON_Delete(a); return 0;
}
// "Ultron, pair my headphones" / "pair a speaker" / "pair my glasses"
static int tool_pair_device(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *k=cJSON_GetStringValue(cJSON_GetObjectItem(a,"kind"));
    esp_err_t e=ESP_ERR_INVALID_ARG;
    if (k && !strcmp(k,"headphones")) e=ultron_bt_pair_headphones();
    else if (k && !strcmp(k,"speaker")) e=ultron_bt_pair_speaker();
    else if (k && !strcmp(k,"car"))     e=ultron_bt_pair_car();
    else if (k && !strcmp(k,"glasses")) e=ultron_glasses_start_pairing(30);
    snprintf(out,n,"{\"pairing\":%s}",e==ESP_OK?"true":"false"); cJSON_Delete(a); return 0;
}
// "Switch to Bob" / "activez Jerome" / "passa a Maya" etc.
static int tool_switch_persona(const char *args,char *out,size_t n,void *u){
    (void)u;
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"persona"));
    static const struct { const char *k; ultron_persona_id_t id; } MAP[] = {
        {"ultron",ULTRON_PERSONA_ULTRON},{"buddy",ULTRON_PERSONA_BUDDY},
        {"bob",   ULTRON_PERSONA_BOB},  {"faye", ULTRON_PERSONA_FAYE},
        {"maya",  ULTRON_PERSONA_MAYA}, {"cassie",ULTRON_PERSONA_CASSIE},
    };
    if (!name) { snprintf(out,n,"{\"error\":\"no persona specified\"}"); cJSON_Delete(a); return 0; }
    // case-insensitive match
    char lower[32]; int j=0;
    for (;name[j]&&j<31;j++) { lower[j]=(char)((name[j]>='A'&&name[j]<='Z')?name[j]+32:name[j]); }
    lower[j]='\0';
    for (int i=0;i<6;i++) {
        if (!strcmp(lower,MAP[i].k)) {
            ultron_persona_switch(MAP[i].id); // applies style + greets
            snprintf(out,n,"{\"ok\":true,\"persona\":\"%s\"}",MAP[i].k);
            cJSON_Delete(a); return 0;
        }
    }
    snprintf(out,n,"{\"error\":\"unknown persona\",\"known\":\"ultron|buddy|bob|faye|maya|cassie\"}");
    cJSON_Delete(a); return 0;
}
// "Switch to Italian" / "parla in spagnolo" / "change language to Japanese" etc.
static int tool_switch_language(const char *args,char *out,size_t n,void *u){
    (void)u;
    cJSON *a=cJSON_Parse(args);
    const char *lang=cJSON_GetStringValue(cJSON_GetObjectItem(a,"language"));
    static const struct { const char *k; ultron_lang_id_t id; } LMAP[] = {
        {"english",   ULTRON_LANG_EN},{"en",ULTRON_LANG_EN},
        {"italian",   ULTRON_LANG_IT},{"italiano",ULTRON_LANG_IT},{"it",ULTRON_LANG_IT},
        {"french",    ULTRON_LANG_FR},{"francais",ULTRON_LANG_FR},{"français",ULTRON_LANG_FR},{"fr",ULTRON_LANG_FR},
        {"spanish",   ULTRON_LANG_ES},{"espanol",ULTRON_LANG_ES},{"español",ULTRON_LANG_ES},{"es",ULTRON_LANG_ES},
        {"german",    ULTRON_LANG_DE},{"deutsch",ULTRON_LANG_DE},{"de",ULTRON_LANG_DE},
        {"greek",     ULTRON_LANG_EL},{"el",ULTRON_LANG_EL},
        {"arabic",    ULTRON_LANG_AR},{"ar",ULTRON_LANG_AR},
        {"chinese",   ULTRON_LANG_ZH},{"mandarin",ULTRON_LANG_ZH},{"zh",ULTRON_LANG_ZH},
        {"japanese",  ULTRON_LANG_JA},{"ja",ULTRON_LANG_JA},
        {"portuguese",ULTRON_LANG_PT},{"portugues",ULTRON_LANG_PT},{"português",ULTRON_LANG_PT},{"pt",ULTRON_LANG_PT},
        {"russian",   ULTRON_LANG_RU},{"ru",ULTRON_LANG_RU},
        {"korean",    ULTRON_LANG_KO},{"ko",ULTRON_LANG_KO},
    };
    if (!lang) { snprintf(out,n,"{\"error\":\"no language specified\"}"); cJSON_Delete(a); return 0; }
    char lower[64]; int j=0;
    // "auto" / "detect" -> answer in whatever language each person speaks
    if (!strncmp(lang,"auto",4) || !strcmp(lang,"detect") || !strcmp(lang,"automatic")) {
        ultron_persona_set_auto_language(true);
        snprintf(out,n,"{\"ok\":true,\"language\":\"automatic\"}");
        cJSON_Delete(a); return 0;
    }
    for (;lang[j]&&j<63;j++) { lower[j]=(char)((lang[j]>='A'&&lang[j]<='Z')?lang[j]+32:lang[j]); }
    lower[j]='\0';
    int nmaps=(int)(sizeof(LMAP)/sizeof(LMAP[0]));
    for (int i=0;i<nmaps;i++) {
        if (!strcmp(lower,LMAP[i].k)) {
            esp_err_t e=ultron_persona_set_language(LMAP[i].id);
            const ultron_lang_desc_t *d=ultron_persona_lang_desc(LMAP[i].id);
            snprintf(out,n,"{\"ok\":%s,\"language\":\"%s\"}",e==ESP_OK?"true":"false",d->name);
            cJSON_Delete(a); return 0;
        }
    }
    snprintf(out,n,"{\"error\":\"unknown language\"}");
    cJSON_Delete(a); return 0;
}
// "Ultron, disable free hotspot" / "enable free hotspot"
static int tool_set_freespot(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    cJSON *en=cJSON_GetObjectItem(a,"enabled");
    bool enable = en ? cJSON_IsTrue(en) : true;
    ultron_freespot_set_enabled(enable);
    snprintf(out,n,"{\"ok\":true,\"freespot\":\"%s\"}", enable?"enabled":"disabled");
    cJSON_Delete(a); return 0;
}
// ---- career assistant -------------------------------------------------------
// Adults only (child/guest denied). Data is per recognised person.
static bool career_allowed(char *out, size_t n){
    ultron_role_t r=ultron_persona_active_role();
    if (r==ULTRON_ROLE_CHILD || r==ULTRON_ROLE_GUEST) {
        snprintf(out,n,"{\"denied\":\"career tools need a recognised adult\"}"); return false;
    }
    return true;
}
// "I've been a logistics coordinator for 8 years, I know SAP..." -> saved
static int tool_career_save(const char *args,char *out,size_t n,void *u){
    (void)u; if(!career_allowed(out,n)) return 0;
    esp_err_t e=ultron_career_update_profile(ultron_persona_active_person_id(), args);
    snprintf(out,n,"{\"saved\":%s}",e==ESP_OK?"true":"false"); return 0;
}
// Returns the profile plus the writing rules for a CV or cover letter.
static int tool_career_get(const char *args,char *out,size_t n,void *u){
    (void)u; if(!career_allowed(out,n)) return 0;
    cJSON *a=cJSON_Parse(args);
    const char *kind=cJSON_GetStringValue(cJSON_GetObjectItem(a,"purpose")); // "cv"|"cover_letter"|"search"
    const char *rules = (kind && strcmp(kind,"search")) ? ultron_career_writing_rules(kind) : "";
    // Leave room for the rules + wrapper so the JSON is never cut mid-way.
    size_t room = n > strlen(rules) + 40 ? n - strlen(rules) - 40 : 16;
    char prof[1600]; if (room > sizeof prof) room = sizeof prof;
    ultron_career_profile_json(ultron_persona_active_person_id(), prof, room);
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
    ultron_job_t jobs[ULTRON_CAREER_MAX_JOBS];
    int k=ultron_career_find_jobs(what?what:"", where?where:"", ultron_persona_stt_tag(), jobs, ULTRON_CAREER_MAX_JOBS);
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
    ultron_career_profile_t p; ultron_career_get_profile(ultron_persona_active_person_id(), &p);
    const char *me = ultron_persona_active_member_name();
    if (!text || !*text) { snprintf(out,n,"{\"error\":\"empty document\"}"); cJSON_Delete(a); return 0; }
    // Goes to the user's own phone via the bridge; comms confirm gate asks first.
    int rc=ultron_comms_send("phone", p.contact[0]?p.contact:(me&&*me?me:"owner"), text);
    snprintf(out,n,"{\"delivered_to_user\":%s,\"kind\":\"%s\",\"note\":\"user sends it to employers themselves\"}",
             rc==0?"true":"false", kind?(strcmp(kind,"cover_letter")?"cv":"cover_letter"):"cv");
    cJSON_Delete(a); return 0;
}
static int tool_career_forget(const char *args,char *out,size_t n,void *u){
    (void)u;(void)args; if(!career_allowed(out,n)) return 0;
    ultron_career_forget(ultron_persona_active_person_id());
    snprintf(out,n,"{\"deleted\":true}"); return 0;
}
// ---- emergency circle + assisted emergency calls ---------------------------
// "Add my sister Anna, +39 333 1234567, she speaks Italian, to my emergency circle"
static int tool_circle_add(const char *args,char *out,size_t n,void *u){
    (void)u;
    ultron_role_t r=ultron_persona_active_role();
    if (r!=ULTRON_ROLE_PRIMARY && r!=ULTRON_ROLE_PARTNER) {
        snprintf(out,n,"{\"denied\":\"only a resident can change the emergency circle\"}"); return 0;
    }
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"name"));
    const char *phone=cJSON_GetStringValue(cJSON_GetObjectItem(a,"phone"));
    const char *lang=cJSON_GetStringValue(cJSON_GetObjectItem(a,"language"));
    esp_err_t e=ultron_circle_add(name?name:"", phone?phone:"", lang?lang:ultron_persona_stt_tag());
    snprintf(out,n,"{\"ok\":%s,\"reason\":\"%s\",\"members\":%d,\"max\":%d,\"note\":\"they get an SMS and must reply YES before they can be called\"}",
             e==ESP_OK?"true":"false",
             e==ESP_ERR_NO_MEM?"circle is full (10)":e==ESP_ERR_INVALID_ARG?"invalid or emergency number":"",
             ultron_circle_count(), ULTRON_CIRCLE_MAX);
    cJSON_Delete(a); return 0;
}
static int tool_circle_remove(const char *args,char *out,size_t n,void *u){
    (void)u; ultron_role_t r=ultron_persona_active_role();
    if (r!=ULTRON_ROLE_PRIMARY && r!=ULTRON_ROLE_PARTNER) { snprintf(out,n,"{\"denied\":true}"); return 0; }
    cJSON *a=cJSON_Parse(args);
    esp_err_t e=ultron_circle_remove(cJSON_GetStringValue(cJSON_GetObjectItem(a,"name")));
    snprintf(out,n,"{\"removed\":%s}",e==ESP_OK?"true":"false"); cJSON_Delete(a); return 0;
}
static int tool_circle_list(const char *args,char *out,size_t n,void *u){
    (void)u;(void)args; size_t o=0;
    o+=snprintf(out+o,n-o,"{\"members\":[");
    for (int i=0;i<ultron_circle_count() && o<n-80;i++){ const ultron_circle_member_t *m=ultron_circle_at(i);
        o+=snprintf(out+o,n-o,"%s{\"name\":\"%s\",\"lang\":\"%s\",\"consented\":%s}",i?",":"",m->name,m->lang,m->consented?"true":"false"); }
    snprintf(out+o,n-o,"],\"max\":%d}",ULTRON_CIRCLE_MAX); return 0;
}
// "Use WhatsApp for my emergency circle" / "call them one by one, privately" / "use Zoom"
static int tool_circle_mode(const char *args,char *out,size_t n,void *u){
    (void)u; ultron_role_t r=ultron_persona_active_role();
    if (r!=ULTRON_ROLE_PRIMARY && r!=ULTRON_ROLE_PARTNER) { snprintf(out,n,"{\"denied\":true}"); return 0; }
    cJSON *a=cJSON_Parse(args);
    ultron_circle_mode_t m=ultron_circle_mode_from_str(cJSON_GetStringValue(cJSON_GetObjectItem(a,"mode")));
    esp_err_t e=ultron_circle_set_mode(m);
    snprintf(out,n,"{\"ok\":%s,\"mode\":\"%s\",\"note\":\"%s\"}", e==ESP_OK?"true":"false",
             ultron_circle_mode_name(ultron_circle_get_mode()),
             m==CIRCLE_MODE_WHATSAPP?"WhatsApp chats work everywhere; WhatsApp voice calls are not available from businesses in the US and Canada":
             m==CIRCLE_MODE_ZOOM?"everyone gets a Zoom link; phone call-out works reliably only for US numbers":
             m==CIRCLE_MODE_INDIVIDUAL?"everyone is called at once on separate private calls with Ultron":"everyone joins one phone conference");
    cJSON_Delete(a); return 0;
}
// Agent speaks to everyone on the emergency group call.
static int tool_circle_say(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    esp_err_t e=ultron_circle_say(cJSON_GetStringValue(cJSON_GetObjectItem(a,"text")));
    snprintf(out,n,"{\"said\":%s}",e==ESP_OK?"true":"false"); cJSON_Delete(a); return 0;
}
// "Ultron, call an ambulance" — ANY person may ask (children included).
// Ultron dials on speaker and stays silent; the person talks.
static int tool_call_emergency(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *svc=cJSON_GetStringValue(cJSON_GetObjectItem(a,"service"));
    ultron_service_t s = (svc&&!strcmp(svc,"police"))?ULTRON_SERVICE_POLICE:(svc&&!strcmp(svc,"fire"))?ULTRON_SERVICE_FIRE:ULTRON_SERVICE_MEDICAL;
    ultron_emergency_request_call(s);
    snprintf(out,n,"{\"assisted_call\":true,\"note\":\"tell the person to speak to the operator; the address is on screen\"}");
    cJSON_Delete(a); return 0;
}
static int tool_check_password(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    const char *pw=cJSON_GetStringValue(cJSON_GetObjectItem(a,"password"));
    int c=ultron_netguard_check_password(pw?pw:"");
    snprintf(out,n,"{\"breaches\":%d}",c); cJSON_Delete(a); return 0;
}

// ---- static configs (must outlive init) -------------------------------------
static caregiver_cfg_t s_caregiver = { .alert_url="https://your-backend/alert",
    .ack_url="https://your-backend/ack", .ack_wait_s=30 };
static cellular_cfg_t s_cell = { .uart=1,.tx_gpio=17,.rx_gpio=18,.baud=115200,
    .test_mode=true,.test_number="",   // set test_mode=false only after testing with your own phone
    .speak_to_call=my_tts_to_call };   // location_text/owner_name filled from settings at boot
static ultron_ha_cfg_t s_ha;           // filled from settings at boot
static ultron_webhook_cfg_t s_phone = { .post_url="https://your-bridge/send",
    .read_url="https://your-bridge/recent",.token="SECRET",.channel_tag="phone" };
static ultron_webhook_cfg_t s_wa_bridge = { .post_url="https://your-bridge/send",
    .token="SECRET",.channel_tag="whatsapp" };
static ultron_webhook_cfg_t s_ig_bridge = { .post_url="https://your-bridge/send",
    .token="SECRET",.channel_tag="instagram" };
static ultron_cellular_cfg_t s_dialer = { .uart=2,.tx_gpio=21,.rx_gpio=22,.baud=115200 };
static ultron_server_detector_cfg_t s_vision = {
    .events_url="http://192.168.1.10:8099/events",
    .enroll_url="http://192.168.1.10:8099/enroll", .token="change-me" };

void app_main(void) {
    // Settings first (API keys, relay, home details live in NVS, not in code).
    esp_err_t nv = nvs_flash_init();
    if (nv == ESP_ERR_NVS_NO_FREE_PAGES || nv == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    ultron_config_init();
    const char *ai = ultron_config_get("ai_base", "https://api.openai.com/v1");
    snprintf(s_ai_chat, sizeof s_ai_chat, "%s/chat/completions", ai);
    snprintf(s_ai_stt,  sizeof s_ai_stt,  "%s/audio/transcriptions", ai);
    snprintf(s_ai_tts,  sizeof s_ai_tts,  "%s/audio/speech", ai);
    // Voices: OpenAI Realtime (natural, per-character style) unless the setup
    // page picked "speech" (an OpenAI-compatible /audio/speech server).
    if (strcmp(ultron_config_get("voice_engine", "realtime"), "speech") != 0)
        ultron_rt_url(ai, ULTRON_RT_DEFAULT_MODEL, s_ai_rt, sizeof s_ai_rt);
    snprintf(s_jobs_url, sizeof s_jobs_url, "%s/jobs", cfg_relay());
    const char *ai_key = ultron_config_get("openai_key", "");
    const char *dev_token = ultron_config_get("device_token", "");
    s_ha.base_url = ultron_config_get("ha_url", "http://homeassistant.local:8123");
    s_ha.token    = ultron_config_get("ha_token", "");
    s_cell.location_text = ultron_config_get("address", "");
    s_cell.owner_name    = ultron_config_get("home_name", "");

    // Board bring-up: display + touch + LVGL + audio codecs (Waveshare BSP).
    ultron_bsp_init();

    // UI (draws on the LVGL screen the BSP set up). Tap the orb to talk.
    ultron_ui_init();
    ultron_ui_set_talk_cb(on_tap_to_talk, NULL);
    ultron_ui_set_setup_cb(open_setup, NULL);

    // Audio: mic -> STT -> agent, and TTS -> speaker. (Codec bring-up is BSP.)
    ultron_audio_config_t au = {
        // audio pins/codecs come from the Waveshare BSP (ultron_bsp)
        .stt_url=s_ai_stt,.stt_key=ai_key,
        .stt_model=ultron_config_get("stt_model", ULTRON_STT_DEFAULT_MODEL),
        .stt_fallback_model=ULTRON_STT_LEGACY_MODEL,   // until OpenAI retires it (2027-02-26)
        .tts_rt_url=s_ai_rt,
        .tts_url=s_ai_tts,.tts_key=ai_key,.tts_model="gpt-4o-mini-tts",.tts_voice="cedar",
        .vad_silence_ms=800,.vad_max_ms=10000,.vad_threshold=0.02f,
        .on_transcript=on_transcript, .on_language=on_stt_language };
    ultron_audio_init(&au);
    ultron_audio_set_level_cb(on_speaker_level, NULL);   // speaker loudness moves the avatar's mouth

    // Connectivity: portable — joins any Wi-Fi, survives hotel portals, and
    // stays reachable from anywhere via an outbound relay link.
    static ultron_net_config_t netc = {
        .ap_ssid="Ultron-Setup",
        .on_state=on_net_state, .on_relay_command=on_remote_cmd, .on_setup_form=on_setup_form };
    netc.relay_url = cfg_relay()[0] ? cfg_relay() : NULL;     // relay is optional
    netc.device_id = ultron_config_get("device_id", "ultron-01");
    netc.token     = dev_token;
    netc.ap_pass   = ultron_config_get("setup_pass", "ultron1234");
    ultron_net_init(&netc);
    ultron_net_start();                 // no saved Wi-Fi yet -> opens the setup Wi-Fi itself
    if (!ultron_config_ready()) {
        // First boot: no AI key yet. Keep the setup page open alongside Wi-Fi.
        ultron_net_start_provisioning();
        char m[160];
        snprintf(m, sizeof m, "Setup: on your phone join Wi-Fi \"Ultron-Setup\" (password %s), then open 192.168.4.1",
                 netc.ap_pass);
        ultron_ui_show_message(m);
        ESP_LOGW(TAG, "%s", m);
    }
    // Phone pairing code: fetch a fresh one from the relay's /admin/pairing-code.
    if (netc.relay_url) ultron_ui_show_pairing(netc.relay_url, "----");

    // Bluetooth audio out (headphones / speaker / car) via an external A2DP
    // transmitter module — the S3 has no Classic BT of its own.
    static ultron_bt_config_t bt = { .uart=1,.tx_gpio=38,.rx_gpio=39,.baud=115200,
        .auto_reconnect=true, .on_state=on_bt_state, .on_device_found=on_bt_found };
    ultron_bt_init(&bt);

    // Smart-glasses interaction (AR/HUD) over BLE.
    static ultron_glasses_config_t gl = { .device_name="Ultron",
        .on_command=on_glass_cmd, .on_connection=on_glass_conn };
    ultron_glasses_init(&gl);

    // 1. Emergency
    // Region decides the numbers; no region allows Ultron to call 112/911 by
    // itself, so escalation = emergency circle + person-confirmed calls.
    ultron_emergency_config_t emg = { .region_code=ultron_config_get("region", "EU"),
        .caregiver_ack_wait_s=30,
        .max_escalations_per_hour=4, .cooldown_s=120,
        .hooks={ .speak=my_tts_speak, .ui_update=ui_emergency_hook, .local_alarm=my_siren } };
    ultron_emergency_init(&emg);
    ultron_notifier_t cg=ultron_make_caregiver_notifier(&s_caregiver);
    ultron_notifier_t ce=ultron_make_cellular_notifier(&s_cell);
    // Emergency circle: up to 10 chosen people, called together (tried first).
    static ultron_circle_config_t circ = { .ack_wait_s=90, .speak=my_tts_speak };
    circ.relay_url = netc.relay_url;  circ.token = dev_token;
    circ.home_name = ultron_config_get("home_name", "");
    circ.address   = ultron_config_get("address", "");
    circ.home_lang = ultron_config_get("home_lang", "en");
    ultron_circle_init(&circ);
    ultron_notifier_t circle=ultron_make_circle_notifier();
    ultron_emergency_add_notifier(&circle);
    ultron_emergency_add_notifier(&cg); ultron_emergency_add_notifier(&ce);

    // 2. Vision -> emergency
    ultron_vision_config_t vis={ .poll_interval_ms=300 };
    ultron_vision_init(&vis);
#if ULTRON_DEMO_DATA
    ultron_camera_t cam={ .id="cam_living",.url="rtsp://user:pass@192.168.1.50/live",
        .zone="living",.care_zone=true };
    ultron_vision_add_camera(&cam);
#endif
    // known persons / members are registered with the persona block below

    // 3. Persona (wake words) -> UI  — 6 personas, 12 languages
    ultron_persona_config_t per = {
        .always_listening = true,
        .default_lang     = ULTRON_LANG_EN,   // change to ULTRON_LANG_IT etc. for your household
        .styles = {
            [ULTRON_PERSONA_ULTRON] = { .skin_key="sentinel_blue",  .tts_voice_override=ultron_config_get("voice_ultron",""), .display_name="Ultron" },
            [ULTRON_PERSONA_BUDDY]  = { .skin_key="buddy_cyan",     .tts_voice_override=ultron_config_get("voice_buddy",""), .display_name="Buddy"  },
            [ULTRON_PERSONA_BOB]    = { .skin_key="bob_silver",     .tts_voice_override=ultron_config_get("voice_bob",""), .display_name="Bob"    },
            [ULTRON_PERSONA_FAYE]   = { .skin_key="faye_green",     .tts_voice_override=ultron_config_get("voice_faye",""), .display_name="Faye"   },
            [ULTRON_PERSONA_MAYA]   = { .skin_key="maya_red",       .tts_voice_override=ultron_config_get("voice_maya",""), .display_name="Maya"   },
            [ULTRON_PERSONA_CASSIE] = { .skin_key="cassie_violet",  .tts_voice_override=ultron_config_get("voice_cassie",""), .display_name="Cassie" },
        },
        .hooks = { .apply_style=ui_apply_style, .speak=persona_speak, .enroll_face=my_enroll_face,
                   .on_language_change=on_lang_change },
    };
    ultron_persona_init(&per);

    // Household recognition: register members, each with a relationship role.
#if ULTRON_DEMO_DATA
    ultron_member_t members[] = {
        { .person_id="marco",  .name="Marco",  .role=ULTRON_ROLE_PRIMARY }, // brother/best friend
        { .person_id="giulia", .name="Giulia", .role=ULTRON_ROLE_PARTNER }, // charming secondary
        { .person_id="luca",   .name="Luca",   .role=ULTRON_ROLE_CHILD   }, // parent tone
        { .person_id="nonna",  .name="Nonna",  .role=ULTRON_ROLE_ELDER   }, // nurse/carer tone
    };
    for (int i=0;i<4;i++) {
        ultron_persona_add_member(&members[i]);
        ultron_vision_add_known_person(members[i].person_id); // not intruders
    }
#endif
    // No camera service configured -> nobody can be recognised by face, so the
    // person at the panel is the owner. With cameras, strangers stay guests.
    bool have_cameras = ULTRON_DEMO_DATA;   // set true once your vision service + cameras run
    ultron_persona_set_default_role(have_cameras ? ULTRON_ROLE_GUEST : ULTRON_ROLE_PRIMARY);
    ultron_vision_set_presence_cb(on_presence, NULL); // face recog -> speaker
    // Face recognition + enrollment run in the Python vision service:
    ultron_detector_t vdet = ultron_detector_server(&s_vision);
    ultron_face_enroller_t venr = ultron_enroller_server(&s_vision);
    ultron_vision_set_detector(&vdet);
    ultron_vision_set_enroller(&venr);

    // 4. Netguard
    ultron_netguard_config_t ng={ .scan_interval_s=60,.pause_grace_s=120,
        .speak=my_tts_speak,.alert=my_push_alert };
    ultron_netguard_init(&ng);
    ultron_router_backend_t be=ultron_router_homeassistant(&s_ha);
    ultron_netguard_set_backend(&be);
#if ULTRON_DEMO_DATA
    ultron_netguard_add_device("iPad","switch.ipad_internet_access");
    ultron_netguard_add_pause_window("iPad",ULTRON_EVERYDAY,21*60+30,7*60);
#endif

    // 4b. Elder care: medication reminders + wellbeing monitoring
    ultron_care_config_t care={ .ack_window_s=600, .window_hours=24,
        .speak=my_tts_speak, .alert=my_push_alert };
    ultron_care_init(&care);
#if ULTRON_DEMO_DATA
    ultron_med_t med_nonna={ .id="bp_am", .person_id="nonna",
        .label="morning blood-pressure pill", .times={8*60}, .n_times=1, .days_mask=0x7F };
    ultron_care_add_med(&med_nonna);
#endif

    // 5. Comms (your accounts) with confirm gate
    ultron_comms_config_t cm={ .confirm_sends=true,.confirm=comms_confirm,.speak=my_tts_speak };
    ultron_comms_init(&cm);
    ultron_channel_t c_phone=ultron_channel_webhook("phone",&s_phone);   // universal bridge
    ultron_channel_t c_wa=ultron_channel_webhook("whatsapp",&s_wa_bridge); // WA calls/msgs via phone
    ultron_channel_t c_ig=ultron_channel_webhook("instagram",&s_ig_bridge);
    ultron_channel_t c_cell=ultron_channel_cellular(&s_dialer);          // real voice calls
    ultron_comms_add_channel(&c_phone);
    ultron_comms_add_channel(&c_wa);
    ultron_comms_add_channel(&c_ig);
    ultron_comms_add_channel(&c_cell);
    // Contacts the user grants access to (allowed=true). Load from NVS in practice.
#if ULTRON_DEMO_DATA
    ultron_contact_t ct_mom   = { .name="Mom",   .phone="+393331112222", .allowed=true };
    ultron_contact_t ct_marco = { .name="Marco", .phone="+393334445555",
                                  .instagram="marco.ig", .allowed=true };
    ultron_comms_add_contact(&ct_mom);
    ultron_comms_add_contact(&ct_marco);
#endif

    // 6. Agent (brain) + tools
    ultron_agent_config_t ag={ .api_url=s_ai_chat,
        .api_key=ai_key, .model=ultron_config_get("ai_model", "gpt-4o-mini"),
        .system_prompt=persona_prompt, .speak=my_tts_speak, .on_state=ui_agent_state };
    ultron_agent_init(&ag);
    ultron_tool_t t_pause={ .name="pause_device",
        .description="Pause a household device's internet for N minutes",
        .params_schema="{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"},\"minutes\":{\"type\":\"integer\"}},\"required\":[\"name\"]}",
        .run=tool_pause_device };
    ultron_tool_t t_send={ .name="send_message",
        .description="Send a message on a channel (phone/whatsapp/instagram/email)",
        .params_schema="{\"type\":\"object\",\"properties\":{\"channel\":{\"type\":\"string\"},\"to\":{\"type\":\"string\"},\"text\":{\"type\":\"string\"}},\"required\":[\"channel\",\"to\",\"text\"]}",
        .run=tool_send_message };
    ultron_tool_t t_pw={ .name="check_password",
        .description="Check if one of the user's passwords appears in breaches",
        .params_schema="{\"type\":\"object\",\"properties\":{\"password\":{\"type\":\"string\"}},\"required\":[\"password\"]}",
        .run=tool_check_password };
    ultron_tool_t t_intro={ .name="introduce_person",
        .description="Introduce/enroll a new person so Ultron recognizes them by camera next time",
        .params_schema="{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"},\"person_id\":{\"type\":\"string\"},\"role\":{\"type\":\"string\",\"enum\":[\"primary\",\"partner\",\"child\",\"elder\",\"guest\"]}},\"required\":[\"name\",\"role\"]}",
        .run=tool_introduce_person };
    ultron_tool_t t_call={ .name="call_contact",
        .description="Place a call to a saved contact over a platform",
        .params_schema="{\"type\":\"object\",\"properties\":{\"contact\":{\"type\":\"string\"},\"platform\":{\"type\":\"string\",\"enum\":[\"cellular\",\"whatsapp\",\"instagram\",\"telegram\"]}},\"required\":[\"contact\"]}",
        .run=tool_call_contact };
    ultron_tool_t t_msg={ .name="message_contact",
        .description="Send a message to a saved contact over a platform",
        .params_schema="{\"type\":\"object\",\"properties\":{\"contact\":{\"type\":\"string\"},\"platform\":{\"type\":\"string\",\"enum\":[\"whatsapp\",\"instagram\",\"telegram\",\"cellular\",\"email\"]},\"text\":{\"type\":\"string\"}},\"required\":[\"contact\",\"text\"]}",
        .run=tool_message_contact };
    ultron_agent_register_tool(&t_pause);
    ultron_agent_register_tool(&t_send);
    ultron_agent_register_tool(&t_pw);
    ultron_agent_register_tool(&t_intro);
    ultron_tool_t t_meds={ .name="took_medication",
        .description="Mark that a person acknowledged taking their medication",
        .params_schema="{\"type\":\"object\",\"properties\":{\"person_id\":{\"type\":\"string\"}},\"required\":[\"person_id\"]}",
        .run=tool_took_meds };
    ultron_tool_t t_well={ .name="note_wellbeing_signal",
        .description="Record an observed wellbeing signal (confusion, no_response, no_activity, fall, distress). Observation only, never a diagnosis.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"person_id\":{\"type\":\"string\"},\"signal\":{\"type\":\"string\",\"enum\":[\"confusion\",\"no_response\",\"no_activity\",\"fall\",\"distress\"]},\"detail\":{\"type\":\"string\"}},\"required\":[\"person_id\",\"signal\"]}",
        .run=tool_note_wellbeing };
    ultron_agent_register_tool(&t_call);
    ultron_agent_register_tool(&t_msg);
    ultron_tool_t t_bt={ .name="connect_bluetooth",
        .description="Connect Ultron's audio to a Bluetooth device (headphones, speaker, car) by name; omit target to reconnect the last one",
        .params_schema="{\"type\":\"object\",\"properties\":{\"target\":{\"type\":\"string\"}}}",
        .run=tool_connect_bluetooth };
    ultron_tool_t t_pair={ .name="pair_device",
        .description="Enter pairing for one kind of device only: headphones, speaker, car, or glasses",
        .params_schema="{\"type\":\"object\",\"properties\":{\"kind\":{\"type\":\"string\",\"enum\":[\"headphones\",\"speaker\",\"car\",\"glasses\"]}},\"required\":[\"kind\"]}",
        .run=tool_pair_device };
    ultron_agent_register_tool(&t_meds);
    ultron_agent_register_tool(&t_well);
    ultron_agent_register_tool(&t_bt);
    ultron_agent_register_tool(&t_pair);

    // Tool: toggle free-hotspot fallback
    // "Ultron, disable free hotspot" / "Ultron, enable free hotspot"
    static ultron_tool_t t_freespot = {
        .name = "set_freespot",
        .description = "Enable or disable automatic connection to free/open Wi-Fi hotspots "
                       "when no saved networks are available.",
        .params_schema = "{\"type\":\"object\",\"properties\":{\"enabled\":{\"type\":\"boolean\"}},\"required\":[\"enabled\"]}",
        .run = tool_set_freespot };
    ultron_agent_register_tool(&t_freespot);

    // Tool: switch persona voice
    // "Switch to Bob" / "activez Maya" / "passa a Cassie"
    static ultron_tool_t t_persona = {
        .name = "switch_persona",
        .description = "Switch to a different AI persona. "
                       "Options: ultron, buddy, bob, faye, maya, cassie. "
                       "Args: {\"persona\": \"<name>\"}",
        .params_schema = "{\"type\":\"object\","
                         "\"properties\":{\"persona\":{\"type\":\"string\","
                         "\"enum\":[\"ultron\",\"buddy\",\"bob\",\"faye\",\"maya\",\"cassie\"]}},"
                         "\"required\":[\"persona\"]}",
        .run = tool_switch_persona };
    ultron_agent_register_tool(&t_persona);

    // Tool: switch language
    // "Switch to Italian" / "parla spagnolo" / "change to Japanese"
    static ultron_tool_t t_lang = {
        .name = "switch_language",
        .description = "Ultron already replies in whatever language the user speaks (automatic). "
                       "Call this ONLY when the user explicitly asks to lock one language "
                       "(e.g. 'always speak Italian') or to go back to automatic ('auto'). "
                       "Accepts language names (Italian, Greek...), ISO codes (it, el...) or 'auto'.",
        .params_schema = "{\"type\":\"object\","
                         "\"properties\":{\"language\":{\"type\":\"string\"}},"
                         "\"required\":[\"language\"]}",
        .run = tool_switch_language };
    ultron_agent_register_tool(&t_lang);

    static ultron_tool_t t_ca={ .name="circle_add",
        .description="Add a person (max 10) to the emergency circle: they are called together if something happens. They must reply YES to an SMS first.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"},\"phone\":{\"type\":\"string\"},\"language\":{\"type\":\"string\"}},\"required\":[\"name\",\"phone\"]}",
        .run=tool_circle_add };
    static ultron_tool_t t_cr={ .name="circle_remove", .description="Remove a person from the emergency circle.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"}},\"required\":[\"name\"]}", .run=tool_circle_remove };
    static ultron_tool_t t_cl={ .name="circle_list", .description="List the emergency circle and who has confirmed.",
        .params_schema="{\"type\":\"object\",\"properties\":{}}", .run=tool_circle_list };
    static ultron_tool_t t_cs={ .name="circle_say", .description="Speak to everyone on the active emergency group call (answer their questions, give updates).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"}},\"required\":[\"text\"]}", .run=tool_circle_say };
    static ultron_tool_t t_ce={ .name="call_emergency",
        .description="Only when a person present ASKS for an ambulance/police/fire: dial the local emergency number on speaker so THEY can talk. Never call on your own.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"service\":{\"type\":\"string\",\"enum\":[\"medical\",\"police\",\"fire\"]}},\"required\":[\"service\"]}",
        .run=tool_call_emergency };
    ultron_agent_register_tool(&t_ca); ultron_agent_register_tool(&t_cr); ultron_agent_register_tool(&t_cl);
    static ultron_tool_t t_cm={ .name="circle_set_mode",
        .description="Choose how the emergency circle is reached: conference (one group phone call), individual (simultaneous private calls, Ultron talks to each person separately), whatsapp (private WhatsApp chats), zoom (Zoom meeting link).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"mode\":{\"type\":\"string\",\"enum\":[\"conference\",\"individual\",\"whatsapp\",\"zoom\"]}},\"required\":[\"mode\"]}",
        .run=tool_circle_mode };
    ultron_agent_register_tool(&t_cs); ultron_agent_register_tool(&t_ce); ultron_agent_register_tool(&t_cm);
    static ultron_tool_t t_setup={ .name="open_setup",
        .description="Reopen the Ultron-Setup Wi-Fi page to change Wi-Fi, keys, address or country.",
        .params_schema="{\"type\":\"object\",\"properties\":{}}", .run=tool_open_setup };
    ultron_agent_register_tool(&t_setup);
    static ultron_tool_t t_vol={ .name="set_volume",
        .description="Change the speaker volume: level 0-100, or step (+15 for 'volume up', -15 for 'quieter').",
        .params_schema="{\"type\":\"object\",\"properties\":{\"level\":{\"type\":\"integer\"},\"step\":{\"type\":\"integer\"}}}",
        .run=tool_set_volume };
    ultron_agent_register_tool(&t_vol);
    static ultron_tool_t t_skin={ .name="set_skin",
        .description="Change how a character looks on screen (its living avatar). Skins: Sentinel, Companion, Portrait, Lumen, Vector, Oracle (each character's own), Orb, Wireframe, Holo grid. 'default' = the character's own face.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"skin\":{\"type\":\"string\"},\"character\":{\"type\":\"string\",\"enum\":[\"ultron\",\"buddy\",\"bob\",\"faye\",\"maya\",\"cassie\"]}},\"required\":[\"skin\"]}",
        .run=tool_set_skin };
    ultron_agent_register_tool(&t_skin);
    static ultron_tool_t t_voice={ .name="set_voice",
        .description="Change a character's voice. voice: alloy, ash, ballad, coral, echo, sage, shimmer, verse, marin, cedar, 'default', or for Ultron 'custom' (his custom ElevenLabs voice). For Ultron only: delivery 'matched' (to the owner's recording, default) or 'current', and chamber_effect true/false (extra depth and a faint metallic room).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"character\":{\"type\":\"string\",\"enum\":[\"ultron\",\"buddy\",\"bob\",\"faye\",\"maya\",\"cassie\"]},\"voice\":{\"type\":\"string\"},\"delivery\":{\"type\":\"string\"},\"chamber_effect\":{\"type\":\"boolean\"}}}",
        .run=tool_set_voice };
    ultron_agent_register_tool(&t_voice);

    // ---- Career assistant: job search, CV, cover letter ----------------------
    static ultron_career_config_t car;
    car.jobs_url = netc.relay_url ? s_jobs_url : NULL;  car.token = dev_token;
    ultron_career_init(&car);
    static ultron_tool_t t_car_save = { .name="career_save_profile",
        .description="Save facts the user states about their work experience (title, years, skills, experience, education, languages, location, target_role, contact). Only what the user said.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"},\"title\":{\"type\":\"string\"},\"years\":{\"type\":\"integer\"},\"skills\":{\"type\":\"string\"},\"experience\":{\"type\":\"string\"},\"education\":{\"type\":\"string\"},\"languages\":{\"type\":\"string\"},\"location\":{\"type\":\"string\"},\"target_role\":{\"type\":\"string\"},\"contact\":{\"type\":\"string\"}}}",
        .run=tool_career_save };
    static ultron_tool_t t_car_get = { .name="career_get_profile",
        .description="Get the speaker's saved career profile and the rules for writing a CV or cover letter. Call before writing either.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"purpose\":{\"type\":\"string\",\"enum\":[\"search\",\"cv\",\"cover_letter\"]}},\"required\":[\"purpose\"]}",
        .run=tool_career_get };
    static ultron_tool_t t_jobs = { .name="find_jobs",
        .description="Search current job listings matching the user's experience. Read the top 3 aloud briefly (title, company, place).",
        .params_schema="{\"type\":\"object\",\"properties\":{\"role\":{\"type\":\"string\"},\"location\":{\"type\":\"string\"}},\"required\":[\"role\"]}",
        .run=tool_find_jobs };
    static ultron_tool_t t_doc = { .name="send_career_document",
        .description="Send a finished CV or cover letter to the USER's own phone/email for review. Never to an employer.",
        .params_schema="{\"type\":\"object\",\"properties\":{\"kind\":{\"type\":\"string\",\"enum\":[\"cv\",\"cover_letter\"]},\"text\":{\"type\":\"string\"}},\"required\":[\"kind\",\"text\"]}",
        .run=tool_send_career_doc };
    static ultron_tool_t t_car_del = { .name="career_forget",
        .description="Delete the speaker's saved career data when they ask.",
        .params_schema="{\"type\":\"object\",\"properties\":{}}", .run=tool_career_forget };
    ultron_agent_register_tool(&t_car_save);
    ultron_agent_register_tool(&t_car_get);
    ultron_agent_register_tool(&t_jobs);
    ultron_agent_register_tool(&t_doc);
    ultron_agent_register_tool(&t_car_del);

    ESP_LOGI(TAG,"Ultron online. All subsystems initialized.");

    // In your WakeNet callback:
    //   ultron_persona_on_wake(ULTRON_PERSONA_ULTRON);  // or BUDDY/BOB/FAYE/MAYA/CASSIE
    //   ultron_audio_listen();   // capture the utterance -> STT -> on_transcript -> agent
    // User can say "Switch to Bob" / "Switch to Italian" at any time — handled by agent tools.
    // In your LVGL task loop: lv_timer_handler(); ultron_ui_tick();
}
