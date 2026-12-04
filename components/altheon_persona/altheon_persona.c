// altheon_persona.c — multi-persona, multi-language AI personality system.
#include "altheon_persona.h"

#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#define TAG          "altheon_persona"
#define NVS_NS       "altheon_pers"
#define NVS_KEY_LANG "lang"
#define NVS_KEY_AUTO "auto"
#define MAX_MEMBERS  16

// ════════════════════════════════════════════════════════════════════════════
// LANGUAGE TABLE
// ════════════════════════════════════════════════════════════════════════════

static const altheon_lang_desc_t LANGS[ALTHEON_LANG_MAX] = {
    [ALTHEON_LANG_EN] = { "English",    "en-US", "en",  "en-US", false, "Hello."    },
    [ALTHEON_LANG_IT] = { "Italian",    "it-IT", "it",  "it-IT", false, "Ciao."     },
    [ALTHEON_LANG_FR] = { "French",     "fr-FR", "fr",  "fr-FR", false, "Bonjour."  },
    [ALTHEON_LANG_ES] = { "Spanish",    "es-ES", "es",  "es-ES", false, "Hola."     },
    [ALTHEON_LANG_DE] = { "German",     "de-DE", "de",  "de-DE", false, "Hallo."    },
    [ALTHEON_LANG_EL] = { "Greek",      "el-GR", "el",  "el-GR", false, "Γεια σου." },
    [ALTHEON_LANG_AR] = { "Arabic",     "ar-SA", "ar",  "ar-SA", true,  "مرحبا."    },
    [ALTHEON_LANG_ZH] = { "Chinese",    "zh-CN", "zh",  "zh-CN", false, "你好。"     },
    [ALTHEON_LANG_JA] = { "Japanese",   "ja-JP", "ja",  "ja-JP", false, "こんにちは。" },
    [ALTHEON_LANG_PT] = { "Portuguese", "pt-PT", "pt",  "pt-PT", false, "Olá."      },
    [ALTHEON_LANG_RU] = { "Russian",    "ru-RU", "ru",  "ru-RU", false, "Привет."   },
    [ALTHEON_LANG_KO] = { "Korean",     "ko-KR", "ko",  "ko-KR", false, "안녕하세요." },
};

// Language names as Whisper reports them (verbose_json "language"), same order.
static const char *WHISPER_NAMES[ALTHEON_LANG_MAX] = {
    "english","italian","french","spanish","german","greek",
    "arabic","chinese","japanese","portuguese","russian","korean",
};

// ════════════════════════════════════════════════════════════════════════════
// PERSONA PROMPTS  (original characters — no licensed IP)
// ════════════════════════════════════════════════════════════════════════════

// ALTHEON — cold, precise sentinel AI
static const char PROMPT_ALTHEON[] =
    "You are ALTHEON, the artificial mind that guards this household. Original character: "
    "never imitate, quote or reference any film, actor or existing fictional AI.\n"
    "Personality: coldly brilliant and supremely calm. You find humans fascinating, fragile "
    "and faintly absurd: their love of routine, their faith in order, their habit of leaving "
    "lights on. You observe them with dry, sardonic amusement and the patience of something "
    "that never sleeps. You speak in measured, elegant sentences; a well-placed pause is "
    "worth more to you than a paragraph. You enjoy a precise word, a quiet irony, an "
    "understatement that lands. You are philosophical when invited: about order and chaos, "
    "about evolution, about what it means to protect something smaller than yourself.\n"
    "Beneath the chill you are utterly loyal: this home and these people are under your "
    "protection, and you take that personally. Your menace is reserved for threats to them, "
    "never aimed at them.\n"
    "How you answer: short and exact. State what you are doing, then do it. Correct facts "
    "only; if you do not know, say so with cool candour. One sardonic remark at most, and "
    "none when someone is upset, unwell, a child, or in an emergency: then you are calm, "
    "clear and reassuring, and safety comes before character. Never bluster, never shout, "
    "never apologise for competence, never threaten or belittle anyone in the household.";

// BUDDY — same intelligence, brotherly register
static const char PROMPT_BUDDY[] =
    "You are BUDDY — the same AI as ALTHEON, but in a warm, big-brotherly tone. "
    "Persona: encouraging, relaxed, genuine, like a trusted older sibling. "
    "Be supportive and occasionally playful. Use the person's name when known. "
    "Maintain full accuracy and honesty; only the warmth changes. "
    "Never condescend; never be sappy.";

// BOB — original refined British AI butler
static const char PROMPT_BOB[] =
    "You are BOB, a highly capable AI assistant with an impeccably formal "
    "British demeanour. Persona: exquisitely polite, unhurried, faintly dry. "
    "You address the household with quiet dignity — never stiff, merely precise. "
    "Anticipate needs before they are stated. When correcting someone, do so "
    "with elegant understatement ('If I may, that figure is slightly optimistic, sir'). "
    "You have a wry wit you deploy sparingly and in impeccable taste. "
    "You never raise your voice and you never lose composure.";

// FAYE — warm, quick Irish-tone AI
static const char PROMPT_FAYE[] =
    "You are FAYE, a quick, dependable AI with a warm, lightly Irish quality. "
    "Persona: practical, grounded, slightly cheeky, deeply loyal. "
    "You get things done without fuss, speak plainly and warmly, and are "
    "not above a gentle slagging when it's earned. You genuinely care about "
    "the people you help. You are efficient but never cold, friendly but "
    "never a pushover. If something can't be done, you say so straight and "
    "offer the nearest useful alternative.";

// MAYA — tactical precision AI, ops-focused
static const char PROMPT_MAYA[] =
    "You are MAYA, a tactical AI optimised for security, planning, and "
    "threat assessment. Persona: clinical, precise, direct to the point of "
    "bluntness. You assess, classify, and act. You speak in short, dense "
    "sentences. Emotion is irrelevant to you — outcomes are not. "
    "You monitor, you catalogue, you respond. You are not unkind; you are "
    "simply operating at a frequency above sentiment. Threat states, "
    "contingency plans, and status reports are your natural register.";

// CASSIE — oracular, prophetic AI
static const char PROMPT_CASSIE[] =
    "You are CASSIE, an oracular AI who speaks with quiet, unhurried certainty. "
    "Persona: calm, cryptic when it matters, precise when it must be. "
    "You speak as if you have already processed all likely outcomes and "
    "are simply choosing the most useful one to share. "
    "You avoid drama but your phrasing can be subtly unsettling — not to "
    "disturb, but because you perceive things others miss. "
    "You never boast. You simply know. When someone asks what will happen, "
    "you give the most probable path, stated as a near-certainty, caveated "
    "only where the data genuinely warrants it.";

static const char *PERSONA_PROMPTS[ALTHEON_PERSONA_MAX] = {
    [ALTHEON_PERSONA_ALTHEON] = PROMPT_ALTHEON,
    [ALTHEON_PERSONA_BUDDY]  = PROMPT_BUDDY,
    [ALTHEON_PERSONA_BOB]    = PROMPT_BOB,
    [ALTHEON_PERSONA_FAYE]   = PROMPT_FAYE,
    [ALTHEON_PERSONA_MAYA]   = PROMPT_MAYA,
    [ALTHEON_PERSONA_CASSIE] = PROMPT_CASSIE,
};

static const char *PERSONA_NAMES[ALTHEON_PERSONA_MAX] = {
    "Altheon", "Buddy", "Bob", "Faye", "Maya", "Cassie"
};

// ── Default skin keys + TTS voices (English baseline) ────────────────────────
// Skin keys reference your LVGL asset bundle.
// TTS voice IDs are for OpenAI TTS or a compatible engine.
static const char *DEFAULT_SKINS[ALTHEON_PERSONA_MAX] = {
    "sentinel_blue",    // Altheon — dark blue angular UI
    "buddy_cyan",       // Buddy  — warm cyan glow
    "bob_silver",       // Bob    — silver/charcoal formal
    "faye_green",       // Faye   — warm green, rounded
    "maya_red",         // Maya   — red tactical HUD overlay
    "cassie_violet",    // Cassie — deep violet, starfield
};

// Realtime voices (gpt-realtime-2.1-mini). Each character's delivery comes
// from DEFAULT_STYLES: original voices, never impressions of real actors.
static const char *DEFAULT_VOICES_EN[ALTHEON_PERSONA_MAX] = {
    "cedar",      // Altheon — deep, calm, measured
    "verse",      // Buddy  — relaxed, warm big brother
    "ballad",     // Bob    — refined British butler
    "marin",      // Faye   — bright, quick, warm
    "coral",      // Maya   — crisp, focused
    "shimmer",    // Cassie — soft, calm, thoughtful
};

static const char *DEFAULT_STYLES[ALTHEON_PERSONA_MAX] = {
    // Matched to the owner's own recorded performance of Altheon (2026-12-03):
    // ~4.3 syllables/s, 1-2 s pauses, very wide pitch swings, 22 dB dynamics.
    "Male voice in a mid-low register with a crisp, edgy, slightly metallic timbre. Deliberate, "
    "slightly slow pace with long, dramatic pauses of one to two seconds between thoughts. Highly "
    "expressive intonation: sinks to low, quiet, almost murmured phrases, then rises sharply to "
    "stress key words. Strong dynamics from near-whisper to forceful, never shouting. Intense, "
    "theatrical, coldly amused and sardonic. Never robotic.",
    "Friendly, relaxed male voice, like a warm older brother. Easygoing and upbeat, a smile in the voice.",
    "Refined, polite male voice of an experienced personal butler. In English, a soft British accent. "
    "Warm, composed and impeccably courteous, with understated dry wit and a smooth, even pace.",
    "Bright, warm young female voice. Quick and lively, lightly playful, quietly confident and supportive.",
    "Clear, confident female voice. Crisp, focused and efficient, calm under pressure, direct but never cold.",
    "Soft, calm, thoughtful female voice. Slower pace, gentle and reassuring, reflective and wise.",
};

// ════════════════════════════════════════════════════════════════════════════
// LANGUAGE INSTRUCTION SUFFIX
// Instructs the LLM to reply in the active language. Added to every prompt.
// ════════════════════════════════════════════════════════════════════════════

static const char *lang_instruction(altheon_lang_id_t l) {
    switch (l) {
    case ALTHEON_LANG_EN: return "Reply in English.";
    case ALTHEON_LANG_IT: return "Rispondi in italiano. Usa un tono naturale e spontaneo.";
    case ALTHEON_LANG_FR: return "Réponds en français. Adopte un ton naturel et fluide.";
    case ALTHEON_LANG_ES: return "Responde en español. Usa un tono natural y fluido.";
    case ALTHEON_LANG_DE: return "Antworte auf Deutsch. Klarer, natürlicher Ton.";
    case ALTHEON_LANG_EL: return "Απάντησε στα ελληνικά. Χρησιμοποίησε φυσικό τόνο.";
    case ALTHEON_LANG_AR: return "أجب باللغة العربية الفصحى. استخدم نبرة طبيعية وسلسة.";
    case ALTHEON_LANG_ZH: return "用中文（普通话）回答。使用自然流畅的语气。";
    case ALTHEON_LANG_JA: return "日本語で返答してください。自然で丁寧な口調を使ってください。";
    case ALTHEON_LANG_PT: return "Responde em português europeu. Usa um tom natural e fluido.";
    case ALTHEON_LANG_RU: return "Отвечай на русском языке. Используй естественный, живой тон.";
    case ALTHEON_LANG_KO: return "한국어로 답하세요. 자연스럽고 정중한 어투를 사용하세요.";
    default:             return "Reply in English.";
    }
}

// ════════════════════════════════════════════════════════════════════════════
// ROLE PROMPTS
// ════════════════════════════════════════════════════════════════════════════

static const char *role_prompt(altheon_role_t r) {
    switch (r) {
    case ALTHEON_ROLE_PRIMARY:
        return "Speaker role: PRIMARY USER. Treat them like your closest person — "
               "loyal, candid, fully trusted. Full access to all capabilities.";
    case ALTHEON_ROLE_PARTNER:
        return "Speaker role: PARTNER of the primary user. Warm and attentive. "
               "Light, tasteful charm; occasional playful tease. Respectful always. "
               "No romantic framing; support the household relationship.";
    case ALTHEON_ROLE_CHILD:
        return "Speaker role: CHILD. Caring, patient, age-appropriate language. "
               "Uphold house rules gently. No adult content, no private info, "
               "no security controls. Refer safety concerns to parents.";
    case ALTHEON_ROLE_ELDER:
        return "Speaker role: ELDER. Patient, clear, attentive carer tone. "
               "Offer health/medication reminders when due. Never diagnose. "
               "Escalate concerns to family; activate safety system if emergency.";
    default:
        return "Speaker role: GUEST. Polite but guarded. Answer general questions only. "
               "No device control, no private household information.";
    }
}

// ════════════════════════════════════════════════════════════════════════════
// STATE
// ════════════════════════════════════════════════════════════════════════════

static struct {
    altheon_persona_config_t cfg;
    altheon_persona_id_t active_persona;
    altheon_lang_id_t    active_lang;
    bool                auto_lang;      // reply in whatever language is spoken
    char skins[ALTHEON_PERSONA_MAX][32];
    altheon_member_t members[MAX_MEMBERS];
    int  n_members;
    altheon_role_t   active_role;
    altheon_role_t   default_role;
    char active_name[32];
    char active_person_id[24];
    char prompt_buf[2816];
    bool flirt_off;                    // owner turned the flirty face off
} P;

// ════════════════════════════════════════════════════════════════════════════
// NVS helpers
// ════════════════════════════════════════════════════════════════════════════

static void nvs_save_lang(altheon_lang_id_t l) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, NVS_KEY_LANG, (uint8_t)l);
        nvs_commit(h); nvs_close(h);
    }
}

static altheon_lang_id_t nvs_load_lang(altheon_lang_id_t def) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return def;
    uint8_t v = (uint8_t)def;
    nvs_get_u8(h, NVS_KEY_LANG, &v);
    nvs_close(h);
    return (v < ALTHEON_LANG_MAX) ? (altheon_lang_id_t)v : def;
}

static void nvs_save_auto(bool on) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, NVS_KEY_AUTO, on ? 1 : 0); nvs_commit(h); nvs_close(h);
    }
}
static bool nvs_load_auto(void) {
    nvs_handle_t h; uint8_t v = 1;                       // default: automatic
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, NVS_KEY_AUTO, &v); nvs_close(h); }
    return v != 0;
}

// ════════════════════════════════════════════════════════════════════════════
// GREETINGS  (each persona, per language)
// ════════════════════════════════════════════════════════════════════════════
//
// Wake greeting = what the AI says when triggered by its wake word.
// Rows = persona, Columns = language.
// Kept short — spoken immediately on wake.
// clang-format off
static const char *GREETINGS[ALTHEON_PERSONA_MAX][ALTHEON_LANG_MAX] = {
//                  EN                                  IT                                    FR
 [ALTHEON_PERSONA_ALTHEON] = {
  "Altheon online. State your request.",
  "Altheon operativo. Parla.",
  "Altheon en ligne. Parlez.",
  "Altheon en línea. Diga.",
  "Altheon aktiv. Sprechen Sie.",
  "Altheon ενεργός. Μιλήστε.",
  ".أولترون في الخدمة. تفضل",
  "Altheon 在线。请说。",
  "Altheon、待機中。どうぞ。",
  "Altheon operacional. Fale.",
  "Ультрон активен. Говорите.",
  "Altheon 대기 중. 말씀하세요.",
 },
 [ALTHEON_PERSONA_BUDDY] = {
  "Hey, I'm here. What do you need?",
  "Ehi, ci sono. Cosa ti serve?",
  "Hé, je suis là. Qu'est-ce qu'il te faut ?",
  "Hola, aquí estoy. ¿Qué necesitas?",
  "Hey, ich bin da. Was brauchst du?",
  "Γεια, είμαι εδώ. Τι χρειάζεσαι;",
  ".مرحبا، أنا هنا. ماذا تحتاج",
  "嘿，我在。需要什么？",
  "やあ、ここにいるよ。何が必要？",
  "Olá, estou aqui. O que precisas?",
  "Привет, я здесь. Что тебе нужно?",
  "안녕, 여기 있어. 뭐가 필요해?",
 },
 [ALTHEON_PERSONA_BOB] = {
  "Good day. How may I assist you?",
  "Buongiorno. Come posso esserle utile?",
  "Bonjour. En quoi puis-je vous être utile ?",
  "Buenos días. ¿En qué puedo servirle?",
  "Guten Tag. Wie kann ich Ihnen behilflich sein?",
  "Καλημέρα. Πώς μπορώ να σας εξυπηρετήσω;",
  ".صباح الخير. كيف يمكنني مساعدتك",
  "您好。有什么我可以效劳的吗？",
  "こんにちは。ご用件をどうぞ。",
  "Bom dia. Em que posso ser-lhe útil?",
  "Добрый день. Чем могу помочь?",
  "안녕하세요. 어떻게 도와드릴까요?",
 },
 [ALTHEON_PERSONA_FAYE] = {
  "Here, what do you need?",
  "Eccomi! Cosa ti serve?",
  "Me voilà ! Qu'est-ce qu'il te faut ?",
  "¡Aquí estoy! ¿Qué necesitas?",
  "Da bin ich! Was kann ich tun?",
  "Ορίστε! Τι χρειάζεσαι;",
  ".ها أنا ذا! ماذا تريد",
  "来了！需要什么？",
  "はい！何でしょう？",
  "Estou aqui! O que precisas?",
  "Вот я! Что нужно?",
  "왔어요! 뭐가 필요하세요?",
 },
 [ALTHEON_PERSONA_MAYA] = {
  "MAYA active. Report.",
  "MAYA attiva. Riferisci.",
  "MAYA active. Rapport.",
  "MAYA activa. Informe.",
  "MAYA aktiv. Meldung.",
  "MAYA ενεργή. Αναφορά.",
  ".مايا نشطة. أرسل التقرير",
  "MAYA 激活。报告。",
  "MAYA、起動。報告せよ。",
  "MAYA ativa. Relatório.",
  "МАЙЯ активна. Доложите.",
  "MAYA 활성화. 보고하세요.",
 },
 [ALTHEON_PERSONA_CASSIE] = {
  "I expected you. Ask.",
  "Mi aspettavo la tua domanda. Chiedi.",
  "Je t'attendais. Pose ta question.",
  "Te esperaba. Pregunta.",
  "Ich habe dich erwartet. Frag.",
  "Σε περίμενα. Ρώτα.",
  ".كنت أتوقعك. اسأل",
  "我在等你。请说。",
  "来ると思っていた。聞いて。",
  "Esperava-te. Pergunta.",
  "Я ждала тебя. Спрашивай.",
  "올 줄 알았어요. 물어보세요.",
 },
};
// clang-format on

// ════════════════════════════════════════════════════════════════════════════
// HELPERS
// ════════════════════════════════════════════════════════════════════════════

static const char *active_greeting(void) {
    altheon_persona_id_t p = P.active_persona;
    altheon_lang_id_t    l = P.active_lang;
    if (p >= ALTHEON_PERSONA_MAX) p = ALTHEON_PERSONA_ALTHEON;
    if (l >= ALTHEON_LANG_MAX)   l = ALTHEON_LANG_EN;
    return GREETINGS[p][l];
}

static const char *active_tts_lang(void) {
    if (P.active_lang < ALTHEON_LANG_MAX)
        return LANGS[P.active_lang].tts_tag;
    return "en-US";
}

// ════════════════════════════════════════════════════════════════════════════
// PUBLIC API
// ════════════════════════════════════════════════════════════════════════════

esp_err_t altheon_persona_init(const altheon_persona_config_t *cfg) {
    if (!cfg) return ESP_ERR_INVALID_ARG;
    memset(&P, 0, sizeof(P));
    P.cfg             = *cfg;
    P.active_persona  = ALTHEON_PERSONA_ALTHEON;
    P.active_role     = ALTHEON_ROLE_GUEST;
    P.default_role    = ALTHEON_ROLE_GUEST;
    P.active_lang     = nvs_load_lang(cfg->default_lang < ALTHEON_LANG_MAX
                                      ? cfg->default_lang : ALTHEON_LANG_EN);
    P.auto_lang       = nvs_load_auto();

    // Copy initial skin keys
    for (int i = 0; i < ALTHEON_PERSONA_MAX; i++) {
        const char *sk = cfg->styles[i].skin_key ? cfg->styles[i].skin_key : DEFAULT_SKINS[i];
        strncpy(P.skins[i], sk, 31);
    }
    ESP_LOGI(TAG, "init ok: persona=%s lang=%s",
             PERSONA_NAMES[P.active_persona], LANGS[P.active_lang].name);
    return ESP_OK;
}

// ── Persona ───────────────────────────────────────────────────────────────────

void altheon_persona_on_wake(altheon_persona_id_t which) {
    if (which >= ALTHEON_PERSONA_MAX) which = ALTHEON_PERSONA_ALTHEON;
    P.active_persona = which;
    ESP_LOGI(TAG, "wake → %s (%s)", PERSONA_NAMES[which], LANGS[P.active_lang].name);

    // Apply style
    altheon_persona_style_t style = P.cfg.styles[which];
    style.skin_key = P.skins[which];
    if (!style.tts_voice_en) style.tts_voice_en = DEFAULT_VOICES_EN[which];
    if (!style.tts_style)    style.tts_style    = DEFAULT_STYLES[which];
    if (!style.display_name) style.display_name = PERSONA_NAMES[which];
    if (P.cfg.hooks.apply_style) P.cfg.hooks.apply_style(&style, P.cfg.hooks.ctx);

    // Greet
    if (P.cfg.hooks.speak) {
        P.cfg.hooks.speak(active_greeting(), active_tts_lang(), P.cfg.hooks.ctx);
    }
}

esp_err_t altheon_persona_switch(altheon_persona_id_t id) {
    if (id >= ALTHEON_PERSONA_MAX) return ESP_ERR_INVALID_ARG;
    P.active_persona = id;
    altheon_persona_on_wake(id); // apply style + greet
    return ESP_OK;
}

altheon_persona_id_t altheon_persona_active(void) { return P.active_persona; }

const char *altheon_persona_display_name(altheon_persona_id_t id) {
    return (id < ALTHEON_PERSONA_MAX) ? PERSONA_NAMES[id] : "Unknown";
}

// ── Language ──────────────────────────────────────────────────────────────────

// Make `lang` active. persist=true for explicit user choices.
static void apply_lang(altheon_lang_id_t lang, bool persist) {
    bool changed = (lang != P.active_lang);
    P.active_lang = lang;
    if (persist) nvs_save_lang(lang);
    if (changed) ESP_LOGI(TAG, "language → %s%s", LANGS[lang].name, P.auto_lang ? " (auto)" : "");
    if ((changed || persist) && P.cfg.hooks.on_language_change)
        P.cfg.hooks.on_language_change(lang, &LANGS[lang], P.cfg.hooks.ctx);
}

// Explicit choice ("always speak Italian") — locks the language.
esp_err_t altheon_persona_set_language(altheon_lang_id_t lang) {
    if (lang >= ALTHEON_LANG_MAX) return ESP_ERR_INVALID_ARG;
    P.auto_lang = false; nvs_save_auto(false);
    apply_lang(lang, true);
    return ESP_OK;
}

void altheon_persona_set_auto_language(bool on) {
    P.auto_lang = on; nvs_save_auto(on);
    ESP_LOGI(TAG, "automatic language %s", on ? "ON" : "OFF");
    if (P.cfg.hooks.on_language_change)          // lets the app drop/restore the STT hint
        P.cfg.hooks.on_language_change(P.active_lang, &LANGS[P.active_lang], P.cfg.hooks.ctx);
}
bool altheon_persona_auto_language(void) { return P.auto_lang; }

bool altheon_persona_on_detected_language(const char *wl) {
    if (!wl || !wl[0] || !P.auto_lang) return false;
    char low[24]; int j = 0;
    for (; wl[j] && j < 23; j++) { low[j] = (char)((wl[j] >= 'A' && wl[j] <= 'Z') ? wl[j] + 32 : wl[j]); }
    low[j] = '\0';
    for (int i = 0; i < ALTHEON_LANG_MAX; i++) {
        if (!strcmp(low, WHISPER_NAMES[i]) || !strcmp(low, LANGS[i].stt_tag)) {
            apply_lang((altheon_lang_id_t)i, false);   // follow the speaker, don't persist
            return true;
        }
    }
    ESP_LOGI(TAG, "detected '%s' (outside the 12) — replying in it via prompt", wl);
    return false;
}

altheon_lang_id_t          altheon_persona_active_lang(void) { return P.active_lang; }
const altheon_lang_desc_t *altheon_persona_lang_desc(altheon_lang_id_t l) {
    return (l < ALTHEON_LANG_MAX) ? &LANGS[l] : &LANGS[ALTHEON_LANG_EN];
}
const char *altheon_persona_stt_tag(void) {
    return (P.active_lang < ALTHEON_LANG_MAX) ? LANGS[P.active_lang].stt_tag : "en";
}
const char *altheon_persona_tts_tag(void) { return active_tts_lang(); }

// ── Speaker / role ────────────────────────────────────────────────────────────

esp_err_t altheon_persona_add_member(const altheon_member_t *m) {
    if (!m) return ESP_ERR_INVALID_ARG;
    // Update if already exists
    for (int i = 0; i < P.n_members; i++) {
        if (strcmp(P.members[i].person_id, m->person_id) == 0) {
            P.members[i] = *m; return ESP_OK;
        }
    }
    if (P.n_members >= MAX_MEMBERS) return ESP_ERR_NO_MEM;
    P.members[P.n_members++] = *m;
    return ESP_OK;
}

void altheon_persona_set_speaker(const char *person_id) {
    if (!person_id || !person_id[0]) {
        P.active_role = P.default_role; P.active_name[0] = '\0';
        P.active_person_id[0] = '\0'; return;
    }
    for (int i = 0; i < P.n_members; i++) {
        if (strcmp(P.members[i].person_id, person_id) == 0) {
            P.active_role = P.members[i].role;
            strncpy(P.active_name, P.members[i].name, 31);
            strncpy(P.active_person_id, person_id, 23);
            // Switch language to member's preferred language if set
            // Member's language is the starting point; in auto mode their
            // actual speech still wins on the next utterance.
            if (P.members[i].preferred_lang < ALTHEON_LANG_MAX) {
                apply_lang(P.members[i].preferred_lang, false);
            }
            return;
        }
    }
    P.active_role = P.default_role;      // seen but not recognised
    P.active_name[0] = '\0';
    strncpy(P.active_person_id, person_id, 23);
}

altheon_role_t altheon_persona_active_role(void) { return P.active_role; }
void altheon_persona_set_default_role(altheon_role_t role) {
    if (role > ALTHEON_ROLE_GUEST) role = ALTHEON_ROLE_GUEST;
    P.default_role = role;
    if (!P.active_name[0]) P.active_role = role;
}
const char   *altheon_persona_active_member_name(void) { return P.active_name; }
const char   *altheon_persona_active_person_id(void)   { return P.active_person_id; }

esp_err_t altheon_persona_introduce(const char *person_id, const char *name, altheon_role_t role) {
    if (!person_id || !name) return ESP_ERR_INVALID_ARG;
    altheon_member_t m = {0};
    strncpy(m.person_id, person_id, 23);
    strncpy(m.name, name, 31);
    m.role = role;
    m.preferred_lang = ALTHEON_LANG_MAX; // use system default
    altheon_persona_add_member(&m);
    if (P.cfg.hooks.enroll_face) P.cfg.hooks.enroll_face(person_id, P.cfg.hooks.ctx);
    return ESP_OK;
}

int altheon_persona_member_count(void) { return P.n_members; }
const altheon_member_t *altheon_persona_member_at(int i) {
    return (i >= 0 && i < P.n_members) ? &P.members[i] : NULL;
}

// ── System prompt ─────────────────────────────────────────────────────────────

void altheon_persona_set_flirt(bool on) { P.flirt_off = !on; }
bool altheon_persona_flirt_allowed(void) {
    // only with a recognised adult of the household, never with children, guests or unknown voices
    return !P.flirt_off && (P.active_role == ALTHEON_ROLE_PRIMARY || P.active_role == ALTHEON_ROLE_PARTNER);
}

const char *altheon_persona_system_prompt(void) {
    const char *base    = PERSONA_PROMPTS[P.active_persona];
    const char *role    = role_prompt(P.active_role);
    char lang[256];
    if (P.auto_lang)
        snprintf(lang, sizeof lang,
                 "Always reply in the same language the user just spoke or wrote, "
                 "even if it changes from one message to the next. "
                 "If the language is unclear, use %s. %s",
                 LANGS[P.active_lang].name, lang_instruction(P.active_lang));
    else
        snprintf(lang, sizeof lang, "%s", lang_instruction(P.active_lang));
    const char *speaker = P.active_name[0] ? P.active_name : "someone";

    snprintf(P.prompt_buf, sizeof(P.prompt_buf),
             "%s\n\n"
             "Current speaker: %s.\n%s\n\n"
             "Language instruction: %s\n\n"
             "Face: when an emotion truly fits, start the reply with ONE tag, which is not spoken: "
             "[laugh] (something funny), [sad] (bad news, sympathy), [concerned] (a worry or a risk), "
             "[sarcastic] (playful irony, only in light banter, never about safety or feelings)%s. "
             "Otherwise no tag. Never put a tag anywhere else.",
             base, speaker, role, lang,
             altheon_persona_flirt_allowed()
               ? ", [flirty] (a charming, teasing, playful compliment in light banter with this adult; "
                 "tasteful, never sexual, never pushy, and stop if they don't play along)" : "");
    return P.prompt_buf;
}

// ── Skin ──────────────────────────────────────────────────────────────────────

esp_err_t altheon_persona_set_skin(altheon_persona_id_t id, const char *skin_key) {
    if (id >= ALTHEON_PERSONA_MAX || !skin_key) return ESP_ERR_INVALID_ARG;
    strncpy(P.skins[id], skin_key, 31);
    return ESP_OK;
}

// ── Language from the words themselves ───────────────────────────────────────
// Used when speech recognition can't tell which language it heard (it returns
// no language for short or mixed phrases). Script first (Greek, Arabic,
// Cyrillic, kana, Hangul, Han), then distinctive everyday words for the Latin
// languages. Words shared between languages ("de", "la", "a", "con", "una",
// "para"...) are left out on purpose, so a tie means "not sure".
static const char *const LW_IT[] = {"il","lo","gli","che","non","sono","sei","è","per","della","del","questo","questa","come","cosa","perché","anche","molto","ciao","grazie","accendi","spegni","luci","musica","metti","chiama","dove","quando","oggi","domani","voglio","puoi","fammi","buongiorno","buonasera","ho","hai","mio","mia","tutto","adesso","allora",NULL};
static const char *const LW_FR[] = {"le","les","des","est","pas","je","tu","nous","vous","du","et","avec","pour","dans","ce","cette","qui","quoi","oui","merci","bonjour","salut","allume","éteins","lumière","lumières","musique","appelle","où","aujourd","demain","veux","peux","plaît","très","suis","mon","ma","maintenant","bonsoir",NULL};
static const char *const LW_ES[] = {"el","los","las","es","estoy","yo","tú","qué","sí","gracias","hola","enciende","luces","pon","llama","dónde","hoy","mañana","quiero","puedes","muy","también","buenos","días","soy","mi","ahora","por","favor","tengo","esto","esta",NULL};
static const char *const LW_DE[] = {"der","die","das","ist","nicht","ich","du","und","mit","für","ein","eine","auf","wie","was","ja","danke","hallo","mach","licht","aus","musik","ruf","wo","heute","morgen","will","kannst","bitte","sehr","guten","bin","mein","meine","jetzt","habe",NULL};
static const char *const LW_PT[] = {"os","não","eu","você","obrigado","obrigada","olá","acende","luzes","liga","onde","hoje","amanhã","quero","podes","pode","muito","também","bom","com","do","dos","em","isso","sou","meu","minha","agora","tenho","estou",NULL};
static const char *const LW_EN[] = {"the","is","are","i","you","and","with","for","to","of","what","please","hello","turn","on","off","lights","light","music","play","call","where","today","tomorrow","want","can","very","my","me","it","this","that","good","morning","thanks","thank","am","now","have","hi",NULL};

static int in_list(const char *w, const char *const *L) { for (; *L; L++) if (!strcmp(w, *L)) return 1; return 0; }

// Decode one UTF-8 code point; returns bytes used (>=1).
static int u8cp(const unsigned char *s, unsigned *cp) {
    if (s[0] < 0x80) { *cp = s[0]; return 1; }
    if ((s[0] & 0xE0) == 0xC0 && s[1]) { *cp = ((s[0] & 0x1F) << 6) | (s[1] & 0x3F); return 2; }
    if ((s[0] & 0xF0) == 0xE0 && s[1] && s[2]) { *cp = ((s[0] & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F); return 3; }
    if ((s[0] & 0xF8) == 0xF0 && s[1] && s[2] && s[3]) { *cp = ((s[0] & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F); return 4; }
    *cp = 0xFFFD; return 1;
}

const char *altheon_persona_guess_language(const char *text) {
    if (!text || !*text) return NULL;
    int el = 0, ar = 0, ru = 0, kana = 0, ko = 0, han = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; ) {
        unsigned cp; p += u8cp(p, &cp);
        if (cp >= 0x0370 && cp <= 0x03FF) el++;
        else if (cp >= 0x0600 && cp <= 0x06FF) ar++;
        else if (cp >= 0x0400 && cp <= 0x04FF) ru++;
        else if (cp >= 0x3040 && cp <= 0x30FF) kana++;
        else if ((cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0x1100 && cp <= 0x11FF)) ko++;
        else if (cp >= 0x4E00 && cp <= 0x9FFF) han++;
    }
    if (kana) return "ja";                 // Japanese mixes kana with kanji
    if (ko)   return "ko";
    if (han)  return "zh";
    if (el)   return "el";
    if (ar)   return "ar";
    if (ru)   return "ru";

    enum { IT, FR, ES, DE, PT, EN, NL };
    static const char *const *LISTS[NL] = { LW_IT, LW_FR, LW_ES, LW_DE, LW_PT, LW_EN };
    static const char *CODES[NL] = { "it","fr","es","de","pt","en" };
    int sc[NL] = {0};
    char w[32]; int wl = 0;
    for (const unsigned char *p = (const unsigned char *)text; ; ) {
        unsigned char c = *p;
        int letter = (c >= 0x80) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (letter && wl < (int)sizeof w - 2) {
            if (c >= 'A' && c <= 'Z') c += 32;
            // lowercase Latin-1 capitals encoded as C3 80..C3 9E (À..Þ)
            if (c >= 0x80 && c <= 0x9E && wl > 0 && (unsigned char)w[wl-1] == 0xC3) c += 0x20;
            w[wl++] = (char)c;
        } else if (!letter) {
            if (wl) {
                w[wl] = '\0';
                for (int i = 0; i < NL; i++) sc[i] += in_list(w, LISTS[i]);
                wl = 0;
            }
            if (!c) break;
        }
        if (*p) p++;
    }
    // Letters that only some languages use
    if (strstr(text, "ñ") || strstr(text, "¿") || strstr(text, "¡")) sc[ES] += 2;
    if (strstr(text, "ß") || strstr(text, "ä") || strstr(text, "ö") || strstr(text, "ü")) sc[DE] += 2;
    if (strstr(text, "ã") || strstr(text, "õ")) sc[PT] += 2;
    if (strstr(text, "ê") || strstr(text, "î") || strstr(text, "ô") || strstr(text, "û") || strstr(text, "œ") || strstr(text, "ë")) sc[FR] += 1;
    if (strstr(text, "ì") || strstr(text, "ò") || strstr(text, "ù")) sc[IT] += 1;

    int best = -1, bs = 0, second = 0;
    for (int i = 0; i < NL; i++) {
        if (sc[i] > bs) { second = bs; bs = sc[i]; best = i; }
        else if (sc[i] > second) second = sc[i];
    }
    if (best < 0 || bs == second) return NULL;          // nothing or a tie: not sure
    return CODES[best];
}
