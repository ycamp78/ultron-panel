// altheon_circle.c — emergency circle: member store, multilingual brief,
// relay group call, coordination.
#include "altheon_circle.h"
#include "altheon_region.h"
#include "altheon_notifiers.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers (OpenAI, relay, Meta…)
#include "nvs.h"
#include "cJSON.h"

#define TAG    "altheon_circle"
#define NVS_NS "altheon_cir"

static struct {
    altheon_circle_config_t cfg;
    altheon_circle_member_t m[ALTHEON_CIRCLE_MAX];
    int  n;
    char conf_id[24];
    bool active;
    altheon_circle_mode_t mode;
    SemaphoreHandle_t ack_sem;
} K;

// ── languages ────────────────────────────────────────────────────────────────
static const char *LANGS[]    = {"en","it","fr","es","de","el","ar","zh","ja","pt","ru","ko"};
static const char *TTS_TAGS[] = {"en-US","it-IT","fr-FR","es-ES","de-DE","el-GR","ar-SA","zh-CN","ja-JP","pt-PT","ru-RU","ko-KR"};
#define NL 12
static int lang_idx(const char *l) {
    for (int i = 0; i < NL; i++) if (l && !strncmp(l, LANGS[i], 2)) return i;
    return 0;
}

// Event names per language: fall, medical, intruder, distress, assistance.
static const char *EVT[NL][5] = {
 {"a possible fall","a possible medical emergency","an unknown person in the house","a call for help","a request for assistance"},
 {"una possibile caduta","una possibile emergenza medica","una persona sconosciuta in casa","una richiesta di aiuto urgente","una richiesta di assistenza"},
 {"une chute possible","une possible urgence médicale","une personne inconnue dans la maison","un appel à l'aide","une demande d'assistance"},
 {"una posible caída","una posible emergencia médica","una persona desconocida en la casa","una petición de ayuda","una solicitud de asistencia"},
 {"einen möglichen Sturz","einen möglichen medizinischen Notfall","eine unbekannte Person im Haus","einen Hilferuf","eine Bitte um Unterstützung"},
 {"πιθανή πτώση","πιθανό ιατρικό επείγον","άγνωστο άτομο στο σπίτι","κλήση για βοήθεια","αίτημα για βοήθεια"},
 {"سقوطًا محتملًا","حالة طبية طارئة محتملة","شخصًا غريبًا في المنزل","نداء استغاثة","طلب مساعدة"},
 {"可能跌倒","可能的医疗紧急情况","家中有陌生人","求救","协助请求"},
 {"転倒の可能性","医療緊急事態の可能性","家の中に知らない人","助けを求める声","支援の依頼"},
 {"uma possível queda","uma possível emergência médica","uma pessoa desconhecida em casa","um pedido de socorro","um pedido de assistência"},
 {"возможное падение","возможную экстренную медицинскую ситуацию","незнакомого человека в доме","призыв о помощи","просьбу о помощи"},
 {"낙상 가능성","응급 의료 상황 가능성","집 안의 낯선 사람","도움 요청","지원 요청"},
};
// %1 home name, %2 event, %3 address, %4 detail, %5 emergency number
static const char *BRIEF[NL] = {
 "This is Altheon, %s's home assistant. I detected %s at %s. %s You are in the emergency circle. Press 1 or say yes if you can go now, press 2 if you can't. If someone is in danger, call %s yourself.",
 "Sono Altheon, l'assistente di casa di %s. Ho rilevato %s in %s. %s Fai parte della cerchia di emergenza. Premi 1 o di' sì se puoi andare ora, 2 se non puoi. Se qualcuno è in pericolo, chiama tu il %s.",
 "Ici Altheon, l'assistant de la maison de %s. J'ai détecté %s au %s. %s Vous faites partie du cercle d'urgence. Appuyez sur 1 ou dites oui si vous pouvez y aller, 2 sinon. Si quelqu'un est en danger, appelez vous-même le %s.",
 "Soy Altheon, el asistente del hogar de %s. He detectado %s en %s. %s Formas parte del círculo de emergencia. Pulsa 1 o di sí si puedes ir ahora, 2 si no puedes. Si alguien está en peligro, llama tú al %s.",
 "Hier ist Altheon, der Hausassistent von %s. Ich habe %s erkannt, Adresse %s. %s Sie sind im Notfallkreis. Drücken Sie 1 oder sagen Sie ja, wenn Sie jetzt hinfahren können, sonst 2. Wenn jemand in Gefahr ist, rufen Sie selbst die %s an.",
 "Εδώ Altheon, ο βοηθός του σπιτιού του/της %s. Εντόπισα %s στη διεύθυνση %s. %s Είστε στον κύκλο έκτακτης ανάγκης. Πατήστε 1 ή πείτε ναι αν μπορείτε να πάτε τώρα, 2 αν όχι. Αν κάποιος κινδυνεύει, καλέστε εσείς το %s.",
 "معك أولترون، مساعد منزل %s. رصدتُ %s في %s. %s أنت ضمن دائرة الطوارئ. اضغط 1 أو قل نعم إذا كنت تستطيع الذهاب الآن، و2 إذا لم تستطع. إذا كان أحد في خطر فاتصل بنفسك على %s.",
 "我是 %s 家的助手 Altheon。我检测到%s，地址：%s。%s 你在紧急联系人圈中。如果你现在能过去，请按 1 或说“是”；不能请按 2。如有人身危险，请你亲自拨打 %s。",
 "%sさんの家のアシスタント、Altheonです。%sを検知しました。住所は%sです。%s あなたは緊急連絡サークルのメンバーです。今向かえる場合は1を押すか「はい」と言ってください。無理なら2を。危険な場合はご自身で%sに電話してください。",
 "Fala o Altheon, o assistente da casa de %s. Detetei %s em %s. %s Faz parte do círculo de emergência. Prima 1 ou diga sim se pode ir agora, 2 se não pode. Se alguém estiver em perigo, ligue você para o %s.",
 "Это Ультрон, домашний помощник %s. Я обнаружил %s по адресу %s. %s Вы в кругу экстренной связи. Нажмите 1 или скажите «да», если можете поехать сейчас, 2 — если нет. Если кто-то в опасности, позвоните сами по номеру %s.",
 "%s님 댁의 도우미 Altheon입니다. %s을(를) 감지했습니다. 주소는 %s입니다. %s 귀하는 비상 연락망에 있습니다. 지금 갈 수 있으면 1번을 누르거나 '네'라고 말하고, 어려우면 2번을 누르세요. 위험한 상황이면 직접 %s에 전화하세요.",
};
static const char *GOING[NL] = {
 "%s is on the way.","%s sta arrivando.","%s est en route.","%s va de camino.","%s ist unterwegs.","Ο/Η %s έρχεται.",
 "%s في الطريق.","%s 正在赶来。","%sさんが向かっています。","%s está a caminho.","%s уже едет.","%s님이 가고 있습니다."};

// ── persistence ──────────────────────────────────────────────────────────────
static void save(void) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "members", K.m, sizeof K.m);
    nvs_set_i32(h, "n", K.n);
    nvs_commit(h); nvs_close(h);
}
static const char *MODE_NAMES[CIRCLE_MODE_MAX] = {"conference","individual","whatsapp","zoom"};
const char *altheon_circle_mode_name(altheon_circle_mode_t m) { return m < CIRCLE_MODE_MAX ? MODE_NAMES[m] : "conference"; }
altheon_circle_mode_t altheon_circle_mode_from_str(const char *s) {
    if (!s) return CIRCLE_MODE_MAX;
    char l[24]; int j = 0;
    for (; s[j] && j < 23; j++) l[j] = (char)((s[j] >= 'A' && s[j] <= 'Z') ? s[j] + 32 : s[j]);
    l[j] = '\0';
    if (strstr(l, "whatsapp")) return CIRCLE_MODE_WHATSAPP;
    if (strstr(l, "zoom"))     return CIRCLE_MODE_ZOOM;
    if (strstr(l, "privat") || strstr(l, "individ") || strstr(l, "separat") || strstr(l, "one by one") || strstr(l, "singol"))
        return CIRCLE_MODE_INDIVIDUAL;
    if (strstr(l, "conference") || strstr(l, "group") || strstr(l, "together") || strstr(l, "gruppo"))
        return CIRCLE_MODE_CONFERENCE;
    return CIRCLE_MODE_MAX;
}
esp_err_t altheon_circle_set_mode(altheon_circle_mode_t m) {
    if (m >= CIRCLE_MODE_MAX) return ESP_ERR_INVALID_ARG;
    K.mode = m;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) { nvs_set_i32(h, "mode", (int32_t)m); nvs_commit(h); nvs_close(h); }
    ESP_LOGI(TAG, "circle mode -> %s", MODE_NAMES[m]);
    return ESP_OK;
}
altheon_circle_mode_t altheon_circle_get_mode(void) { return K.mode; }

static void load(void) {
    nvs_handle_t h; K.n = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t len = sizeof K.m; int32_t n = 0;
    if (nvs_get_blob(h, "members", K.m, &len) == ESP_OK && nvs_get_i32(h, "n", &n) == ESP_OK &&
        n >= 0 && n <= ALTHEON_CIRCLE_MAX) K.n = (int)n;
    int32_t md = 0;
    if (nvs_get_i32(h, "mode", &md) == ESP_OK && md >= 0 && md < CIRCLE_MODE_MAX) K.mode = (altheon_circle_mode_t)md;
    nvs_close(h);
}

esp_err_t altheon_circle_init(const altheon_circle_config_t *cfg) {
    if (!cfg) return ESP_ERR_INVALID_ARG;
    memset(&K, 0, sizeof K);
    K.cfg = *cfg;
    if (!K.cfg.ack_wait_s) K.cfg.ack_wait_s = 90;
    K.ack_sem = xSemaphoreCreateBinary();
    load();
    ESP_LOGI(TAG, "emergency circle: %d member(s)", K.n);
    return ESP_OK;
}

// ── relay helper ─────────────────────────────────────────────────────────────
static int relay_post(const char *path, const char *body) {
    if (!K.cfg.relay_url) return -1;
    char url[256]; snprintf(url, sizeof url, "%s%s", K.cfg.relay_url, path);
    esp_http_client_config_t hc = { .crt_bundle_attach = esp_crt_bundle_attach, .url = url, .method = HTTP_METHOD_POST, .timeout_ms = 10000 };
    esp_http_client_handle_t h = esp_http_client_init(&hc);
    if (!h) return -1;
    char auth[160]; snprintf(auth, sizeof auth, "Bearer %s", K.cfg.token ? K.cfg.token : "");
    esp_http_client_set_header(h, "Authorization", auth);
    esp_http_client_set_header(h, "Content-Type", "application/json");
    esp_http_client_set_post_field(h, body, (int)strlen(body));
    int status = -1;
    if (esp_http_client_perform(h) == ESP_OK) status = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    return status;
}

// ── members ──────────────────────────────────────────────────────────────────
static bool valid_phone(const char *p) {
    int digits = 0;
    for (const char *c = p; *c; c++) {
        if (isdigit((unsigned char)*c)) digits++;
        else if (*c != '+' && *c != ' ' && *c != '-') return false;
    }
    return digits >= 6 && digits <= 15;
}

esp_err_t altheon_circle_add(const char *name, const char *phone, const char *lang) {
    if (!name || !*name || !phone) return ESP_ERR_INVALID_ARG;
    if (altheon_is_emergency_number(phone)) {
        ESP_LOGW(TAG, "refused: %s is an emergency number — the circle is for people", phone);
        return ESP_ERR_INVALID_ARG;
    }
    if (!valid_phone(phone)) return ESP_ERR_INVALID_ARG;
    for (int i = 0; i < K.n; i++)                         // update existing
        if (!strcmp(K.m[i].name, name) || !strcmp(K.m[i].phone, phone)) {
            snprintf(K.m[i].phone, sizeof K.m[i].phone, "%s", phone);
            snprintf(K.m[i].lang, sizeof K.m[i].lang, "%s", LANGS[lang_idx(lang)]);
            save(); return ESP_OK;
        }
    if (K.n >= ALTHEON_CIRCLE_MAX) return ESP_ERR_NO_MEM;
    altheon_circle_member_t *m = &K.m[K.n++];
    memset(m, 0, sizeof *m);
    snprintf(m->name, sizeof m->name, "%s", name);
    snprintf(m->phone, sizeof m->phone, "%s", phone);
    snprintf(m->lang, sizeof m->lang, "%s", LANGS[lang_idx(lang)]);
    m->consented = false;                                  // until they reply YES
    save();
    char body[256];
    snprintf(body, sizeof body, "{\"phone\":\"%s\",\"name\":\"%s\",\"lang\":\"%s\",\"home\":\"%s\"}",
             m->phone, m->name, m->lang, K.cfg.home_name ? K.cfg.home_name : "");
    relay_post("/circle/invite", body);                    // SMS: "reply YES to join"
    ESP_LOGI(TAG, "added %s (%s) — waiting for consent", m->name, m->lang);
    return ESP_OK;
}

esp_err_t altheon_circle_remove(const char *name) {
    for (int i = 0; i < K.n; i++) if (!strcmp(K.m[i].name, name)) {
        memmove(&K.m[i], &K.m[i + 1], (size_t)(K.n - i - 1) * sizeof K.m[0]);
        K.n--; save(); return ESP_OK;
    }
    return ESP_ERR_NOT_FOUND;
}
int altheon_circle_count(void) { return K.n; }
const altheon_circle_member_t *altheon_circle_at(int i) { return (i >= 0 && i < K.n) ? &K.m[i] : NULL; }

void altheon_circle_on_consent(const char *phone, bool yes) {
    for (int i = 0; i < K.n; i++) if (phone && !strcmp(K.m[i].phone, phone)) {
        K.m[i].consented = yes; save();
        ESP_LOGI(TAG, "%s %s the circle", K.m[i].name, yes ? "joined" : "declined");
    }
}

// ── brief ────────────────────────────────────────────────────────────────────
int altheon_circle_build_brief(int i, altheon_event_type_t ev, const char *detail, char *out, size_t n) {
    if (i < 0 || i >= K.n || !out) return -1;
    int L = lang_idx(K.m[i].lang);
    int e = (ev >= 0 && ev < ALTHEON_EVT_TYPE_MAX) ? (int)ev : (int)ALTHEON_EVT_DISTRESS;
    const altheon_region_policy_t *rp = altheon_region_policy(altheon_emergency_region_code());
    const char *num = (ev == ALTHEON_EVT_INTRUDER) ? rp->numbers.police : rp->numbers.medical;
    return snprintf(out, n, BRIEF[L], K.cfg.home_name ? K.cfg.home_name : "",
                    EVT[L][e], K.cfg.address ? K.cfg.address : "", detail ? detail : "", num);
}

// ── group call ───────────────────────────────────────────────────────────────
int altheon_circle_start(altheon_event_type_t ev, const char *detail) {
    cJSON *root = cJSON_CreateObject();
    snprintf(K.conf_id, sizeof K.conf_id, "altheon-%lld", (long long)(esp_timer_get_time() / 1000000));
    cJSON_AddStringToObject(root, "conference", K.conf_id);
    cJSON_AddStringToObject(root, "mode", MODE_NAMES[K.mode]);
    // Shared facts the relay's private AI conversations may use (never more).
    {
        int e = (ev >= 0 && ev < ALTHEON_EVT_TYPE_MAX) ? (int)ev : (int)ALTHEON_EVT_DISTRESS;
        const altheon_region_policy_t *rp = altheon_region_policy(altheon_emergency_region_code());
        char ctx[400];
        snprintf(ctx, sizeof ctx, "Altheon detected %s at %s for %s. %s", EVT[0][e],
                 K.cfg.address ? K.cfg.address : "the home", K.cfg.home_name ? K.cfg.home_name : "the resident",
                 detail ? detail : "");
        cJSON_AddStringToObject(root, "context", ctx);
        cJSON_AddStringToObject(root, "home", K.cfg.home_name ? K.cfg.home_name : "");
        cJSON_AddStringToObject(root, "emergency_number",
                                ev == ALTHEON_EVT_INTRUDER ? rp->numbers.police : rp->numbers.medical);
    }
    cJSON *arr = cJSON_AddArrayToObject(root, "members");
    int dialed = 0;
    for (int i = 0; i < K.n; i++) {
        K.m[i].status = CIRCLE_PENDING;
        if (!K.m[i].consented) continue;                   // never call without consent
        char brief[700];
        altheon_circle_build_brief(i, ev, detail, brief, sizeof brief);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", K.m[i].name);
        cJSON_AddStringToObject(o, "phone", K.m[i].phone);
        cJSON_AddStringToObject(o, "tts", TTS_TAGS[lang_idx(K.m[i].lang)]);
        cJSON_AddStringToObject(o, "text", brief);
        cJSON_AddItemToArray(arr, o);
        dialed++;
    }
    if (dialed == 0) {
        cJSON_Delete(root);
        ESP_LOGW(TAG, "no consented members — nobody to call");
        return 0;
    }
    char *js = cJSON_PrintUnformatted(root);
    int st = js ? relay_post("/circle/start", js) : -1;
    cJSON_free(js); cJSON_Delete(root);
    if (st != 200) { ESP_LOGE(TAG, "relay /circle/start failed (%d)", st); return -1; }
    K.active = true;
    ESP_LOGW(TAG, "circle %s (%s): reaching %d member(s) at once", K.conf_id, MODE_NAMES[K.mode], dialed);
    return dialed;
}

esp_err_t altheon_circle_say(const char *text) {
    if (!K.active || !text) return ESP_ERR_INVALID_STATE;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "conference", K.conf_id);
    cJSON_AddStringToObject(o, "text", text);
    char *js = cJSON_PrintUnformatted(o);
    int st = js ? relay_post("/circle/update", js) : -1;
    cJSON_free(js); cJSON_Delete(o);
    return st == 200 ? ESP_OK : ESP_FAIL;
}

int altheon_circle_going_count(void) {
    int g = 0; for (int i = 0; i < K.n; i++) if (K.m[i].status == CIRCLE_GOING) g++;
    return g;
}

void altheon_circle_on_ack(const char *name, const char *status) {
    for (int i = 0; i < K.n; i++) if (name && !strcmp(K.m[i].name, name)) {
        altheon_circle_member_t *m = &K.m[i];
        m->status = !strcmp(status, "going") ? CIRCLE_GOING :
                    !strcmp(status, "cannot") ? CIRCLE_CANNOT : CIRCLE_NO_ANSWER;
        ESP_LOGW(TAG, "%s: %s", m->name, status);
        if (m->status == CIRCLE_GOING) {
            char home[96], all[96];
            // The person at home hears it in their language; the conference in
            // the member's own language (they share a call, so use theirs).
            snprintf(home, sizeof home, GOING[lang_idx(K.cfg.home_lang)], m->name);
            snprintf(all, sizeof all, GOING[lang_idx(m->lang)], m->name);
            if (K.cfg.speak) K.cfg.speak(home, K.cfg.ctx);
            altheon_circle_say(all);
            if (K.ack_sem) xSemaphoreGive(K.ack_sem);
        }
    }
}

// ── emergency-pipeline notifier ──────────────────────────────────────────────
static altheon_notify_result_t circle_notify(const altheon_notifier_t *self, altheon_event_type_t type,
                                            altheon_service_t service, const char *message) {
    (void)self; (void)service;
    if (service != ALTHEON_SERVICE_CAREGIVER_ONLY) return ALTHEON_NOTIFY_SENT;  // people stage only
    int n = altheon_circle_start(type, message);
    if (n <= 0) return ALTHEON_NOTIFY_FAILED;
    if (K.ack_sem && xSemaphoreTake(K.ack_sem, pdMS_TO_TICKS(K.cfg.ack_wait_s * 1000)) == pdTRUE)
        return ALTHEON_NOTIFY_ACKED;                         // someone is going
    return ALTHEON_NOTIFY_SENT;
}

altheon_notifier_t altheon_make_circle_notifier(void) {
    altheon_notifier_t n = { .name = "circle", .priority = 5, .notify = circle_notify, .user = NULL };
    return n;
}

esp_err_t altheon_circle_alert(const char *phone, const char *text) {
    if (!phone || !*phone || !text || !*text) return ESP_ERR_INVALID_ARG;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "phone", phone);
    cJSON_AddStringToObject(o, "text", text);
    char *js = cJSON_PrintUnformatted(o); cJSON_Delete(o);
    int st = js ? relay_post("/owner/alert", js) : -1;
    cJSON_free(js);
    return st == 200 ? ESP_OK : ESP_FAIL;
}
