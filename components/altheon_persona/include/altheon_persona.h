// altheon_persona.h — multi-persona, multi-language AI personality system.
//
// PERSONAS (all original characters — no licensed IP):
//   ALTHEON   — cold, precise, commanding AI sentinel
//   BUDDY    — warm, brotherly, supportive (Altheon's soft register)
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
    ALTHEON_PERSONA_ALTHEON = 0, // cold / precise
    ALTHEON_PERSONA_BUDDY,      // brotherly / warm
    ALTHEON_PERSONA_BOB,        // British butler — formal, dry wit
    ALTHEON_PERSONA_FAYE,       // Irish-warm — quick, cheeky, dependable
    ALTHEON_PERSONA_MAYA,       // tactical ops — threat-focused, cold precision
    ALTHEON_PERSONA_CASSIE,     // oracular — prophetic tone, calm near-certainty
    ALTHEON_PERSONA_MAX
} altheon_persona_id_t;

// ── Language IDs ──────────────────────────────────────────────────────────────

typedef enum {
    ALTHEON_LANG_EN = 0,  // English
    ALTHEON_LANG_IT,      // Italian
    ALTHEON_LANG_FR,      // French
    ALTHEON_LANG_ES,      // Spanish
    ALTHEON_LANG_DE,      // German
    ALTHEON_LANG_EL,      // Greek
    ALTHEON_LANG_AR,      // Arabic
    ALTHEON_LANG_ZH,      // Chinese (Mandarin Simplified)
    ALTHEON_LANG_JA,      // Japanese
    ALTHEON_LANG_PT,      // Portuguese (European)
    ALTHEON_LANG_RU,      // Russian
    ALTHEON_LANG_KO,      // Korean
    ALTHEON_LANG_MAX
} altheon_lang_id_t;

// ── Language descriptor ───────────────────────────────────────────────────────

typedef struct {
    const char *name;         // Human name, e.g. "Italian"
    const char *locale;       // BCP-47, e.g. "it-IT"
    const char *stt_tag;      // language tag, e.g. "it"
    const char *tts_tag;      // TTS engine language param, e.g. "it-IT"
    bool        rtl;          // Right-to-left (Arabic)
    // Native greeting suffix — added after the persona greeting, e.g. "Ciao."
    const char *hello_native;
} altheon_lang_desc_t;

// ── Role system (unchanged) ───────────────────────────────────────────────────

typedef enum {
    ALTHEON_ROLE_PRIMARY = 0,
    ALTHEON_ROLE_PARTNER,
    ALTHEON_ROLE_CHILD,
    ALTHEON_ROLE_ELDER,
    ALTHEON_ROLE_GUEST,
    ALTHEON_ROLE_MAX
} altheon_role_t;

typedef struct {
    char person_id[24];
    char name[32];
    altheon_role_t role;
    altheon_lang_id_t preferred_lang; // override per person; ALTHEON_LANG_MAX = use system default
} altheon_member_t;

// ── Style ─────────────────────────────────────────────────────────────────────

typedef struct {
    const char *skin_key;      // display avatar asset key
    const char *tts_voice_en;  // TTS voice ID for English
    const char *tts_voice_override; // NULL = use language default; set for per-persona voice
    const char *tts_style;     // how the voice speaks (accent, pace, warmth); original, never an impression
    const char *display_name;  // shown on LVGL status bar
} altheon_persona_style_t;

// ── Hooks ─────────────────────────────────────────────────────────────────────

typedef struct {
    const char *(*system_prompt)(altheon_persona_id_t id, void *ctx);
    void (*apply_style)(const altheon_persona_style_t *style, void *ctx);
    void (*speak)(const char *text, const char *tts_lang, void *ctx);
    int  (*enroll_face)(const char *person_id, void *ctx);
    // Called when active language changes — update STT hint, UI locale, TTS tag.
    void (*on_language_change)(altheon_lang_id_t lang, const altheon_lang_desc_t *desc, void *ctx);
    void *ctx;
} altheon_persona_hooks_t;

// ── Config ────────────────────────────────────────────────────────────────────

typedef struct {
    altheon_persona_style_t styles[ALTHEON_PERSONA_MAX];
    altheon_persona_hooks_t hooks;
    bool always_listening;
    altheon_lang_id_t default_lang;  // system-wide language (default: ALTHEON_LANG_EN)
} altheon_persona_config_t;

// ── Init ──────────────────────────────────────────────────────────────────────

esp_err_t altheon_persona_init(const altheon_persona_config_t *cfg);

// ── Persona control ───────────────────────────────────────────────────────────

// Wake-word engine fired — set active persona, greet.
void altheon_persona_on_wake(altheon_persona_id_t which);

// Switch persona at runtime (voice command / UI selector).
esp_err_t altheon_persona_switch(altheon_persona_id_t id);

altheon_persona_id_t  altheon_persona_active(void);
// Change the speaking character (voice, face, name) without a greeting: used
// when another character joins the conversation for a line or two.
esp_err_t altheon_persona_switch_quiet(altheon_persona_id_t id);
// "buddy", "Faye", "bob il maggiordomo"... -> id, or ALTHEON_PERSONA_MAX if none.
altheon_persona_id_t altheon_persona_find(const char *name);
altheon_persona_id_t altheon_persona_called(const char *text);   // ...or MAX if nobody was called
// The system prompt another character would get, joining a conversation the
// host started (copied into out). In character, short, may agree or disagree.
int altheon_persona_guest_prompt(altheon_persona_id_t guest, altheon_persona_id_t host, char *out, size_t n);

// ── Growth: each character builds its own personality with this household ──
// Every few conversations the character reflects on recent exchanges and
// updates short notes (running jokes, what the user enjoys, the tone that
// works, small opinions of its own). The notes shape style only: its core
// identity and every safety rule stay. Stored on the panel; resettable.
#define ALTHEON_GROWTH_MAX 600
#define ALTHEON_GROWTH_EVERY 8                       // reflect every 8 conversations
typedef enum { ALTHEON_BOND_NEW = 0, ALTHEON_BOND_FAMILIAR, ALTHEON_BOND_CLOSE } altheon_bond_t;
altheon_bond_t altheon_growth_bond(uint32_t turns);              // pure
int  altheon_growth_sanitize(const char *in, char *out, size_t n);   // pure: keeps safe style lines only
void altheon_persona_set_growth_enabled(bool on);
bool altheon_persona_growth_turn(void);              // count a conversation; true = time to reflect
const char *altheon_persona_growth_notes(altheon_persona_id_t id);
uint32_t    altheon_persona_growth_turns(altheon_persona_id_t id);
int  altheon_persona_growth_reflect_prompt(altheon_persona_id_t id, char *sys, size_t sn);
void altheon_persona_growth_set(altheon_persona_id_t id, const char *notes);
void altheon_persona_growth_reset(altheon_persona_id_t id);   // ALTHEON_PERSONA_MAX = everyone
const char          *altheon_persona_display_name(altheon_persona_id_t id);

// ── Language control ──────────────────────────────────────────────────────────

// Switch system language (persisted to NVS).
esp_err_t altheon_persona_set_language(altheon_lang_id_t lang);

altheon_lang_id_t          altheon_persona_active_lang(void);
const altheon_lang_desc_t *altheon_persona_lang_desc(altheon_lang_id_t lang);

// Returns the STT language tag for the current active language (recognition hint).
const char *altheon_persona_stt_tag(void);

// ── Automatic language (default ON) ──────────────────────────────────────────
// Altheon listens in any language and answers in the language it was spoken to.
// No switching needed: speak Italian -> Italian reply; Greek next -> Greek reply.
// An explicit altheon_persona_set_language() LOCKS the language (auto off);
// altheon_persona_set_auto_language(true) returns to auto. Persisted in NVS.
void altheon_persona_set_auto_language(bool on);
bool altheon_persona_auto_language(void);
// Feed the language STT detected for the utterance ("italian" or "it").
// Returns true if it is one of the 12 supported languages (TTS tag follows it).
// Unknown languages still get a same-language reply via the prompt.
bool altheon_persona_on_detected_language(const char *heard_lang);
// Guess the language from the transcript itself (used when speech recognition
// couldn't tell). Returns an ISO code ("it", "ja"...) or NULL when unsure.
const char *altheon_persona_guess_language(const char *text);

// ── The user's mood, read from their words (laughter, sadness, worry, anger,
// affection) in all 12 languages. It shapes the reply and which faces fit:
// each character reacts in its own temperament.
typedef enum { ALTHEON_MOOD_NEUTRAL = 0, ALTHEON_MOOD_JOKING, ALTHEON_MOOD_DOWN,
               ALTHEON_MOOD_WORRIED, ALTHEON_MOOD_ANNOYED, ALTHEON_MOOD_PLAYFUL } altheon_mood_t;
altheon_mood_t altheon_mood_read(const char *text);      // pure: one utterance -> mood
void           altheon_persona_observe_user(const char *text);   // call with each transcript
altheon_mood_t altheon_persona_mood(void);                // current mood (fades after 3 neutral turns)
const char    *altheon_mood_name(altheon_mood_t m);

// Returns the TTS language tag for the current language + persona combination.
const char *altheon_persona_tts_tag(void);

// ── Speaker / role ────────────────────────────────────────────────────────────

esp_err_t       altheon_persona_add_member(const altheon_member_t *m);
void            altheon_persona_set_speaker(const char *person_id);
altheon_role_t   altheon_persona_active_role(void);
// The flirty face/tone: owner setting, and only ever with a recognised adult of
// the household (primary or partner), never with a child, guest or unknown voice.
void altheon_persona_set_flirt(bool on);
bool altheon_persona_flirt_allowed(void);
const char     *altheon_persona_active_person_id(void);   // "" if unrecognised
// Role for a speaker nobody recognised. GUEST with cameras (default); a panel
// with no camera service has no way to recognise anyone, so main sets PRIMARY:
// whoever stands at the panel in their own home is treated as the owner.
void            altheon_persona_set_default_role(altheon_role_t role);
const char     *altheon_persona_active_member_name(void);
esp_err_t       altheon_persona_introduce(const char *person_id, const char *name,
                                         altheon_role_t role);
int                      altheon_persona_member_count(void);
const altheon_member_t   *altheon_persona_member_at(int index);

// ── LLM prompt ───────────────────────────────────────────────────────────────

// Returns the composed system prompt for the active persona + speaker role +
// active language. The agent layer calls this before every LLM turn.
const char *altheon_persona_system_prompt(void);

// ── Skin ─────────────────────────────────────────────────────────────────────

esp_err_t altheon_persona_set_skin(altheon_persona_id_t id, const char *skin_key);

#ifdef __cplusplus
}
#endif
