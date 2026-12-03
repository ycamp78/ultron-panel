// ultron_persona.h — multi-persona, multi-language AI personality system.
//
// PERSONAS (all original characters — no licensed IP):
//   ULTRON   — cold, precise, commanding AI sentinel
//   BUDDY    — warm, brotherly, supportive (Ultron's soft register)
//   BOB      — refined British-butler AI: impeccably formal, dry wit, unflappable
//   FAYE     — warm Irish-tone AI: quick, practical, slightly cheeky, dependable
//   MAYA     — tactical AI: threat-assessment mindset, cold precision, ops-focused
//   CASSIE   — oracular AI: speaks in near-certainties, calm prophecy, unsettling poise
//
// LANGUAGES (12):
//   English, Italian, French, Spanish, German, Greek,
//   Arabic, Chinese (Mandarin), Japanese, Portuguese, Russian, Korean
//
// Each persona has: system prompt, greeting, wake word hint, TTS voice ID, skin key.
// Each language has: locale code, STT language tag, TTS language tag, RTL flag.
//
// The active persona + language together shape the LLM system prompt, the TTS
// voice, the wake phrase displayed on screen, and the STT decode hint.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// ── Persona IDs ───────────────────────────────────────────────────────────────

typedef enum {
    ULTRON_PERSONA_ULTRON = 0, // cold / precise
    ULTRON_PERSONA_BUDDY,      // brotherly / warm
    ULTRON_PERSONA_BOB,        // British butler — formal, dry wit
    ULTRON_PERSONA_FAYE,       // Irish-warm — quick, cheeky, dependable
    ULTRON_PERSONA_MAYA,       // tactical ops — threat-focused, cold precision
    ULTRON_PERSONA_CASSIE,     // oracular — prophetic tone, calm near-certainty
    ULTRON_PERSONA_MAX
} ultron_persona_id_t;

// ── Language IDs ──────────────────────────────────────────────────────────────

typedef enum {
    ULTRON_LANG_EN = 0,  // English
    ULTRON_LANG_IT,      // Italian
    ULTRON_LANG_FR,      // French
    ULTRON_LANG_ES,      // Spanish
    ULTRON_LANG_DE,      // German
    ULTRON_LANG_EL,      // Greek
    ULTRON_LANG_AR,      // Arabic
    ULTRON_LANG_ZH,      // Chinese (Mandarin Simplified)
    ULTRON_LANG_JA,      // Japanese
    ULTRON_LANG_PT,      // Portuguese (European)
    ULTRON_LANG_RU,      // Russian
    ULTRON_LANG_KO,      // Korean
    ULTRON_LANG_MAX
} ultron_lang_id_t;

// ── Language descriptor ───────────────────────────────────────────────────────

typedef struct {
    const char *name;         // Human name, e.g. "Italian"
    const char *locale;       // BCP-47, e.g. "it-IT"
    const char *stt_tag;      // Whisper language tag, e.g. "it"
    const char *tts_tag;      // TTS engine language param, e.g. "it-IT"
    bool        rtl;          // Right-to-left (Arabic)
    // Native greeting suffix — added after the persona greeting, e.g. "Ciao."
    const char *hello_native;
} ultron_lang_desc_t;

// ── Role system (unchanged) ───────────────────────────────────────────────────

typedef enum {
    ULTRON_ROLE_PRIMARY = 0,
    ULTRON_ROLE_PARTNER,
    ULTRON_ROLE_CHILD,
    ULTRON_ROLE_ELDER,
    ULTRON_ROLE_GUEST,
    ULTRON_ROLE_MAX
} ultron_role_t;

typedef struct {
    char person_id[24];
    char name[32];
    ultron_role_t role;
    ultron_lang_id_t preferred_lang; // override per person; ULTRON_LANG_MAX = use system default
} ultron_member_t;

// ── Style ─────────────────────────────────────────────────────────────────────

typedef struct {
    const char *skin_key;      // display avatar asset key
    const char *tts_voice_en;  // TTS voice ID for English
    const char *tts_voice_override; // NULL = use language default; set for per-persona voice
    const char *tts_style;     // how the voice speaks (accent, pace, warmth); original, never an impression
    const char *display_name;  // shown on LVGL status bar
} ultron_persona_style_t;

// ── Hooks ─────────────────────────────────────────────────────────────────────

typedef struct {
    const char *(*system_prompt)(ultron_persona_id_t id, void *ctx);
    void (*apply_style)(const ultron_persona_style_t *style, void *ctx);
    void (*speak)(const char *text, const char *tts_lang, void *ctx);
    int  (*enroll_face)(const char *person_id, void *ctx);
    // Called when active language changes — update STT hint, UI locale, TTS tag.
    void (*on_language_change)(ultron_lang_id_t lang, const ultron_lang_desc_t *desc, void *ctx);
    void *ctx;
} ultron_persona_hooks_t;

// ── Config ────────────────────────────────────────────────────────────────────

typedef struct {
    ultron_persona_style_t styles[ULTRON_PERSONA_MAX];
    ultron_persona_hooks_t hooks;
    bool always_listening;
    ultron_lang_id_t default_lang;  // system-wide language (default: ULTRON_LANG_EN)
} ultron_persona_config_t;

// ── Init ──────────────────────────────────────────────────────────────────────

esp_err_t ultron_persona_init(const ultron_persona_config_t *cfg);

// ── Persona control ───────────────────────────────────────────────────────────

// Wake-word engine fired — set active persona, greet.
void ultron_persona_on_wake(ultron_persona_id_t which);

// Switch persona at runtime (voice command / UI selector).
esp_err_t ultron_persona_switch(ultron_persona_id_t id);

ultron_persona_id_t  ultron_persona_active(void);
const char          *ultron_persona_display_name(ultron_persona_id_t id);

// ── Language control ──────────────────────────────────────────────────────────

// Switch system language (persisted to NVS).
esp_err_t ultron_persona_set_language(ultron_lang_id_t lang);

ultron_lang_id_t          ultron_persona_active_lang(void);
const ultron_lang_desc_t *ultron_persona_lang_desc(ultron_lang_id_t lang);

// Returns the STT language tag for the current active language (pass to Whisper).
const char *ultron_persona_stt_tag(void);

// ── Automatic language (default ON) ──────────────────────────────────────────
// Ultron listens in any language and answers in the language it was spoken to.
// No switching needed: speak Italian -> Italian reply; Greek next -> Greek reply.
// An explicit ultron_persona_set_language() LOCKS the language (auto off);
// ultron_persona_set_auto_language(true) returns to auto. Persisted in NVS.
void ultron_persona_set_auto_language(bool on);
bool ultron_persona_auto_language(void);
// Feed the language STT detected for the utterance ("italian" or "it").
// Returns true if it is one of the 12 supported languages (TTS tag follows it).
// Unknown languages still get a same-language reply via the prompt.
bool ultron_persona_on_detected_language(const char *whisper_lang);
// Guess the language from the transcript itself (used when speech recognition
// couldn't tell). Returns an ISO code ("it", "ja"...) or NULL when unsure.
const char *ultron_persona_guess_language(const char *text);

// Returns the TTS language tag for the current language + persona combination.
const char *ultron_persona_tts_tag(void);

// ── Speaker / role ────────────────────────────────────────────────────────────

esp_err_t       ultron_persona_add_member(const ultron_member_t *m);
void            ultron_persona_set_speaker(const char *person_id);
ultron_role_t   ultron_persona_active_role(void);
const char     *ultron_persona_active_person_id(void);   // "" if unrecognised
// Role for a speaker nobody recognised. GUEST with cameras (default); a panel
// with no camera service has no way to recognise anyone, so main sets PRIMARY:
// whoever stands at the panel in their own home is treated as the owner.
void            ultron_persona_set_default_role(ultron_role_t role);
const char     *ultron_persona_active_member_name(void);
esp_err_t       ultron_persona_introduce(const char *person_id, const char *name,
                                         ultron_role_t role);
int                      ultron_persona_member_count(void);
const ultron_member_t   *ultron_persona_member_at(int index);

// ── LLM prompt ───────────────────────────────────────────────────────────────

// Returns the composed system prompt for the active persona + speaker role +
// active language. The agent layer calls this before every LLM turn.
const char *ultron_persona_system_prompt(void);

// ── Skin ─────────────────────────────────────────────────────────────────────

esp_err_t ultron_persona_set_skin(ultron_persona_id_t id, const char *skin_key);

#ifdef __cplusplus
}
#endif
