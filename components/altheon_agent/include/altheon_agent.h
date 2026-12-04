// altheon_agent.h — LLM router / brain for Altheon.
//
// Turns a transcribed utterance into either a spoken reply or one or more
// tool calls to Altheon's agents (smart home, network, security, calculations,
// emergency status). Uses an OpenAI-compatible chat-completions endpoint with
// tool calling. The ESP32-S3 cannot host a capable LLM, so inference is in the
// cloud; this component is the on-device orchestration.
//
// Flow: submit_utterance(text)
//        -> build request { persona system prompt + history + user + tools }
//        -> POST to LLM
//        -> if tool_calls: run each handler, append results, loop
//        -> else: speak the assistant message.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ALTHEON_MAX_TOOLS
#define ALTHEON_MAX_TOOLS 48   // every agent the panel registers (was 16: later tools were dropped)
#endif
#ifndef ALTHEON_MAX_TURNS
#define ALTHEON_MAX_TURNS 8   // tool-call loop guard
#endif

// A tool/agent the LLM can call. `run` receives the JSON arguments the model
// produced and writes a short JSON (or plain text) result into `out`.
typedef struct altheon_tool {
    const char *name;         // "pause_device", "set_light", "check_password"...
    const char *description;  // one line the model sees
    const char *params_schema;// JSON-schema string for the arguments object
    int (*run)(const char *args_json, char *out, size_t out_len, void *user);
    void *user;
} altheon_tool_t;

typedef struct {
    // LLM endpoint (OpenAI-compatible).
    const char *api_url;      // "https://api.openai.com/v1/chat/completions"
    const char *api_key;      // bearer token
    const char *model;        // "gpt-4o-mini" / your gateway model id

    // Returns the system prompt for the active persona (wire to
    // altheon_persona_system_prompt).
    const char *(*system_prompt)(void *ctx);
    // Speak the assistant's final reply.
    void (*speak)(const char *text, void *ctx);
    // Optional: notify UI of state ("thinking", "speaking").
    void (*on_state)(const char *state, void *ctx);
    void *ctx;

    uint16_t http_timeout_ms; // default 20000
} altheon_agent_config_t;

esp_err_t altheon_agent_init(const altheon_agent_config_t *cfg);
esp_err_t altheon_agent_register_tool(const altheon_tool_t *tool);

// Feed one transcribed utterance. Runs the full reason/act loop, then speaks.
// Blocking; call from a worker task (not the audio ISR).
esp_err_t altheon_agent_submit_utterance(const char *text);

// One reply from the model with another system prompt and no tools (a second
// character joining the conversation). Writes the text to out. Blocking.
esp_err_t altheon_agent_complete(const char *system, const char *user_msg, char *out, size_t out_len);
esp_err_t altheon_agent_complete_ex(const char *system, const char *user_msg, char *out, size_t out_len, int max_tokens);
// The recent conversation as plain lines ("User: ...", "Assistant: ..."),
// newest last, for giving another character the context.
int altheon_agent_recent(char *out, size_t out_len, int max_lines);

// Clear conversation history (new session / "forget that").
void altheon_agent_reset(void);

#ifdef __cplusplus
}
#endif
