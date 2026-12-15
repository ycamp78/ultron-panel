// altheon_xiaozhi.h — an agent from the owner's xiaozhi.me account on this panel.
//
// Linking: the service gives a 6-digit code; the owner types it at xiaozhi.me
// (their agent > manage devices > add). Talking: one WebSocket per conversation,
// Opus audio both ways; hearing, thinking and voice all happen at xiaozhi.
// Protocol: github.com/78/xiaozhi-esp32, docs/ota.md and docs/websocket.md.
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { ALTHEON_XZ_LISTENING, ALTHEON_XZ_THINKING, ALTHEON_XZ_SPEAKING, ALTHEON_XZ_IDLE } altheon_xz_state_t;
typedef struct {                                   // called from small tasks: return quickly
    void (*on_link)(const char *code, const char *text, bool done);   // code "" = no code now
    void (*on_state)(altheon_xz_state_t s);
    void (*on_text)(const char *text, bool user);  // what was heard / is being said
    void (*on_problem)(const char *text);
    void (*on_emotion)(const char *name);          // "happy", "sad", ... as xiaozhi names them
} altheon_xz_cbs_t;
void altheon_xz_init(const altheon_xz_cbs_t *cbs);
// xiaozhi ties one agent (its voice, character and language) to one device. To give
// every character its own, each slot is a device of its own: 0-5 the six characters,
// 6 (ALTHEON_XZ_MAIN) the extra agent, with the panel's real address.
#define ALTHEON_XZ_SLOTS 7
#define ALTHEON_XZ_MAIN  6
bool altheon_xz_linked(int slot);
int  altheon_xz_slot_for(int slot);                // its own agent, or else the main one, or else -1
void altheon_xz_link_start(int slot);              // returns at once; progress through on_link
void altheon_xz_link_cancel(void);
// One conversation, until nobody speaks for a while. Blocks. heard = words already
// spoken to the agent ("Emily, what time is it?"), or NULL.
// ESP_FAIL: xiaozhi could not be reached.
esp_err_t altheon_xz_talk(int slot, const char *heard);
bool altheon_xz_busy(void);
void altheon_xz_stop(void);
#ifdef __cplusplus
}
#endif
