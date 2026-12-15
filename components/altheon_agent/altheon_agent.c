// altheon_agent.c — LLM orchestration with tool calling (Gemini).
#include "altheon_agent.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "esp_log.h"
#include "altheon_gemini.h"
#include "cJSON.h"

#define TAG "altheon_agent"

typedef struct {
    char  role[12];      // "user" | "assistant" | "tool"
    char *content;       // nullable
    char *tool_calls;    // serialized tool_calls array (assistant), nullable
    char *tool_call_id;  // for role "tool", nullable
} hist_t;

static struct {
    altheon_agent_config_t cfg;
    altheon_tool_t tools[ALTHEON_MAX_TOOLS];
    int n_tools;
    hist_t hist[ALTHEON_MAX_TURNS * 3];
    int n_hist;
} A;

static void state(const char *s) {
    if (A.cfg.on_state) A.cfg.on_state(s, A.cfg.ctx);
}

// --- history helpers ---------------------------------------------------------
static void hist_free(hist_t *h) {
    free(h->content); free(h->tool_calls); free(h->tool_call_id);
    memset(h, 0, sizeof(*h));
}
static char *dup_or_null(const char *s) { return s ? strdup(s) : NULL; }

static void hist_push(const char *role, const char *content,
                      const char *tool_calls, const char *tool_call_id) {
    if (A.n_hist >= (int)(sizeof(A.hist)/sizeof(A.hist[0]))) {
        // drop oldest two to keep assistant/tool pairing roughly intact
        // and go on to the next thing the user said: a history that starts with
        // half a tool call is refused by the model.
        int k = 2;
        while (k < A.n_hist && strcmp(A.hist[k].role, "user")) k++;
        for (int i = 0; i < k; i++) hist_free(&A.hist[i]);
        memmove(&A.hist[0], &A.hist[k], (A.n_hist - k) * sizeof(hist_t));
        A.n_hist -= k;
    }
    hist_t *h = &A.hist[A.n_hist++];
    memset(h, 0, sizeof(*h));
    strncpy(h->role, role, sizeof(h->role)-1);
    h->content = dup_or_null(content);
    h->tool_calls = dup_or_null(tool_calls);
    h->tool_call_id = dup_or_null(tool_call_id);
}

void altheon_agent_reset(void) {
    for (int i = 0; i < A.n_hist; i++) hist_free(&A.hist[i]);
    A.n_hist = 0;
}

// --- request building --------------------------------------------------------
static cJSON *build_tools_array(void) {
    cJSON *arr = cJSON_CreateArray();
    for (int i = 0; i < A.n_tools; i++) {
        cJSON *t = cJSON_CreateObject();
        cJSON_AddStringToObject(t, "type", "function");
        cJSON *fn = cJSON_AddObjectToObject(t, "function");
        cJSON_AddStringToObject(fn, "name", A.tools[i].name);
        if (A.tools[i].description)
            cJSON_AddStringToObject(fn, "description", A.tools[i].description);
        cJSON *params = A.tools[i].params_schema
            ? cJSON_Parse(A.tools[i].params_schema) : NULL;
        if (!params) { params = cJSON_CreateObject();
                       cJSON_AddStringToObject(params, "type", "object"); }
        cJSON_AddItemToObject(fn, "parameters", params);
        cJSON_AddItemToArray(arr, t);
    }
    return arr;
}

static cJSON *build_messages(void) {
    cJSON *msgs = cJSON_CreateArray();
    // system (persona) prompt, refreshed each call
    const char *sys = A.cfg.system_prompt ? A.cfg.system_prompt(A.cfg.ctx) : NULL;
    if (sys) {
        cJSON *m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "role", "system");
        cJSON_AddStringToObject(m, "content", sys);
        cJSON_AddItemToArray(msgs, m);
    }
    for (int i = 0; i < A.n_hist; i++) {
        hist_t *h = &A.hist[i];
        cJSON *m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "role", h->role);
        if (h->content) cJSON_AddStringToObject(m, "content", h->content);
        else            cJSON_AddNullToObject(m, "content");
        if (h->tool_calls) {
            cJSON *tc = cJSON_Parse(h->tool_calls);
            if (tc) cJSON_AddItemToObject(m, "tool_calls", tc);
        }
        if (h->tool_call_id)
            cJSON_AddStringToObject(m, "tool_call_id", h->tool_call_id);
        cJSON_AddItemToArray(msgs, m);
    }
    return msgs;
}

// --- tool dispatch -----------------------------------------------------------
static altheon_tool_t *find_tool(const char *name) {
    for (int i = 0; i < A.n_tools; i++)
        if (strcmp(A.tools[i].name, name) == 0) return &A.tools[i];
    return NULL;
}

// Returns true if the loop should continue (tools were called).
static bool handle_assistant(cJSON *message) {
    cJSON *tool_calls = cJSON_GetObjectItem(message, "tool_calls");
    cJSON *content = cJSON_GetObjectItem(message, "content");

    if (cJSON_IsArray(tool_calls) && cJSON_GetArraySize(tool_calls) > 0) {
        char *tc_str = cJSON_PrintUnformatted(tool_calls);
        hist_push("assistant",
                  cJSON_IsString(content) ? content->valuestring : NULL,
                  tc_str, NULL);
        free(tc_str);

        cJSON *call;
        cJSON_ArrayForEach(call, tool_calls) {
            cJSON *id = cJSON_GetObjectItem(call, "id");
            cJSON *fn = cJSON_GetObjectItem(call, "function");
            cJSON *nm = fn ? cJSON_GetObjectItem(fn, "name") : NULL;
            cJSON *ar = fn ? cJSON_GetObjectItem(fn, "arguments") : NULL;
            const char *name = cJSON_IsString(nm) ? nm->valuestring : "";
            const char *args = cJSON_IsString(ar) ? ar->valuestring : "{}";

            static char out[2048];      // one tool at a time; job lists need room
            strcpy(out, "null");
            altheon_tool_t *t = find_tool(name);
            if (t && t->run) {
                ESP_LOGI(TAG, "tool -> %s(%s)", name, args);
                t->run(args, out, sizeof(out), t->user);
            } else {
                snprintf(out, sizeof(out), "{\"error\":\"unknown tool %s\"}", name);
            }
            hist_push("tool", out, NULL,
                      cJSON_IsString(id) ? id->valuestring : NULL);
        }
        return true; // call the model again with tool results
    }

    // Final spoken answer.
    if (cJSON_IsString(content) && content->valuestring[0]) {
        hist_push("assistant", content->valuestring, NULL, NULL);
        state("speaking");
        if (A.cfg.speak) A.cfg.speak(content->valuestring, A.cfg.ctx);
    }
    return false;
}

// run_once result: 0 done, 1 continue (tools ran), -1 error.
enum { RUN_DONE = 0, RUN_CONTINUE = 1, RUN_ERROR = -1 };

static int run_once(void) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "messages", build_messages());
    if (A.n_tools > 0) {
        cJSON_AddItemToObject(root, "tools", build_tools_array());
        cJSON_AddStringToObject(root, "tool_choice", "auto");
    }
    char *resp = altheon_gemini_chat(root, true);
    cJSON_Delete(root);
    if (!resp) { ESP_LOGE(TAG, "no LLM response"); return RUN_ERROR; }

    cJSON *rj = cJSON_Parse(resp);
    free(resp);
    if (!rj) { ESP_LOGE(TAG, "bad LLM JSON"); return RUN_ERROR; }

    cJSON *choices = cJSON_GetObjectItem(rj, "choices");
    cJSON *first = choices ? cJSON_GetArrayItem(choices, 0) : NULL;
    cJSON *message = first ? cJSON_GetObjectItem(first, "message") : NULL;
    int ret;
    if (message) {
        ret = handle_assistant(message) ? RUN_CONTINUE : RUN_DONE;
    } else {
        cJSON *err = cJSON_GetObjectItem(rj, "error");
        ESP_LOGE(TAG, "LLM error: %s", err ? "see reply" : "no message");
        ret = RUN_ERROR;
    }
    cJSON_Delete(rj);
    return ret;
}

// --- a second voice ------------------------------------------------------------
int altheon_agent_recent(char *out, size_t out_len, int max_lines) {
    if (!out || !out_len) return 0;
    out[0] = 0;
    int start = A.n_hist, lines = 0;
    while (start > 0 && lines < max_lines) {             // walk back over user/assistant text
        hist_t *h = &A.hist[start - 1];
        if (h->content && (!strcmp(h->role, "user") || !strcmp(h->role, "assistant"))) lines++;
        start--;
    }
    size_t o = 0;
    for (int i = start; i < A.n_hist && o + 1 < out_len; i++) {
        hist_t *h = &A.hist[i];
        if (!h->content || (strcmp(h->role, "user") && strcmp(h->role, "assistant"))) continue;
        int w = snprintf(out + o, out_len - o, "%s: %.400s\n", !strcmp(h->role, "user") ? "User" : "Assistant", h->content);
        if (w < 0) break;
        o += (size_t)w;
        if (o >= out_len) { o = out_len - 1; break; }
    }
    out[o] = 0;
    return lines;
}

esp_err_t altheon_agent_complete(const char *system, const char *user_msg, char *out, size_t out_len) {
    return altheon_agent_complete_ex(system, user_msg, out, out_len, 220);
}
esp_err_t altheon_agent_complete_ex(const char *system, const char *user_msg, char *out, size_t out_len, int max_tokens) {
    if (!system || !user_msg || !out || !out_len) return ESP_ERR_INVALID_ARG;
    out[0] = 0;
    cJSON *root = cJSON_CreateObject();
    cJSON *msgs = cJSON_AddArrayToObject(root, "messages");
    cJSON *m = cJSON_CreateObject(); cJSON_AddStringToObject(m, "role", "system"); cJSON_AddStringToObject(m, "content", system); cJSON_AddItemToArray(msgs, m);
    m = cJSON_CreateObject(); cJSON_AddStringToObject(m, "role", "user"); cJSON_AddStringToObject(m, "content", user_msg); cJSON_AddItemToArray(msgs, m);
    cJSON_AddNumberToObject(root, "max_tokens", (max_tokens > 0 ? max_tokens : 220) + 2000);   // its silent thinking counts too
    char *resp = altheon_gemini_chat(root, false);
    cJSON_Delete(root);
    if (!resp) return ESP_FAIL;
    cJSON *rj = cJSON_Parse(resp); free(resp);
    cJSON *msg = rj ? cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(rj, "choices"), 0), "message") : NULL;
    const char *txt = msg ? cJSON_GetStringValue(cJSON_GetObjectItem(msg, "content")) : NULL;
    if (txt) snprintf(out, out_len, "%s", txt);
    cJSON_Delete(rj);
    return out[0] ? ESP_OK : ESP_FAIL;
}

// --- public ------------------------------------------------------------------
esp_err_t altheon_agent_init(const altheon_agent_config_t *cfg) {
    if (!cfg) return ESP_ERR_INVALID_ARG;
    memset(&A, 0, sizeof(A));
    A.cfg = *cfg;
    ESP_LOGI(TAG, "init ok (Gemini)");
    return ESP_OK;
}

esp_err_t altheon_agent_register_tool(const altheon_tool_t *tool) {
    if (!tool || A.n_tools >= ALTHEON_MAX_TOOLS) return ESP_ERR_NO_MEM;
    A.tools[A.n_tools++] = *tool;
    ESP_LOGI(TAG, "tool registered: %s", tool->name);
    return ESP_OK;
}

esp_err_t altheon_agent_submit_utterance(const char *text) {
    if (!text || !*text) return ESP_ERR_INVALID_ARG;
    hist_push("user", text, NULL, NULL);
    state("thinking");

    for (int turn = 0; turn < ALTHEON_MAX_TURNS; turn++) {
        int e = run_once();
        if (e == RUN_DONE) { state("idle"); return ESP_OK; }
        if (e == RUN_CONTINUE) continue; // tools ran; loop again
        // Forget the failed turn, or its half-finished tool calls would spoil the next one.
        while (A.n_hist > 0) {
            bool user = !strcmp(A.hist[A.n_hist - 1].role, "user");
            hist_free(&A.hist[--A.n_hist]);
            if (user) break;
        }
        state("idle");
        return ESP_FAIL; // hard error (the screen already says why)
    }
    ESP_LOGW(TAG, "tool loop guard hit");
    if (A.cfg.speak) A.cfg.speak("I wasn't able to finish that request.", A.cfg.ctx);
    state("idle");
    return ESP_ERR_TIMEOUT;
}
