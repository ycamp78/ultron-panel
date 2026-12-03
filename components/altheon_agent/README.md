# altheon_agent

Altheon's brain: turns what you say into actions. A transcribed utterance goes to a cloud LLM (OpenAI-compatible, tool-calling) with the active persona's system prompt; the model either replies in words or calls one of Altheon's tools, which this component executes and feeds back until the task is done.

```
"Altheon, disconnect the iPad for an hour"
   -> STT -> altheon_agent_submit_utterance("disconnect the iPad for an hour")
   -> LLM: tool_call pause_device{name:"iPad", minutes:60}
   -> run tool -> altheon_netguard_pause_now("iPad", 60)
   -> LLM: "Done. The iPad is offline for an hour."  -> speak()
```

The ESP32-S3 can't host a capable LLM, so inference is in the cloud; the orchestration, tool dispatch, and conversation state run on-device.

## Register tools (your agents)

Each tool is a name + JSON-schema + handler. The handler receives the model's JSON arguments and writes a short result.

```c
static int tool_pause_device(const char *args, char *out, size_t n, void *u) {
    cJSON *a = cJSON_Parse(args);
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(a, "name"));
    int minutes = cJSON_GetObjectItem(a, "minutes")
                  ? cJSON_GetObjectItem(a, "minutes")->valueint : 0;
    esp_err_t e = altheon_netguard_pause_now(name, minutes);
    snprintf(out, n, "{\"ok\":%s}", e == ESP_OK ? "true" : "false");
    cJSON_Delete(a);
    return 0;
}

altheon_tool_t t = {
    .name = "pause_device",
    .description = "Pause a household device's internet for N minutes",
    .params_schema =
      "{\"type\":\"object\",\"properties\":{"
      "\"name\":{\"type\":\"string\"},"
      "\"minutes\":{\"type\":\"integer\"}},\"required\":[\"name\"]}",
    .run = tool_pause_device,
};
altheon_agent_register_tool(&t);
```

Wire as many as you like — smart-home control, `check_password`, emergency status, calculations, Modbus/MQTT for industrial IoT. The LLM picks the right one.

## Init

```c
altheon_agent_config_t cfg = {
    .api_url = "https://api.openai.com/v1/chat/completions",
    .api_key = "sk-...",
    .model   = "gpt-4o-mini",
    .system_prompt = my_persona_prompt,   // -> altheon_persona_system_prompt()
    .speak   = my_tts_speak,
    .on_state = my_ui_state,              // "thinking"/"speaking" -> UI
};
altheon_agent_init(&cfg);
```

Persona ties in automatically: because `system_prompt` returns the active persona's prompt, saying "Buddy" vs "Altheon" changes the tone of every reply.

## Notes

- `submit_utterance` blocks through the full reason/act loop — call it from a worker task, not the audio callback.
- History is capped (`ALTHEON_MAX_TURNS`) and the tool loop is guarded against runaways.
- Keep API keys out of source; load from NVS / secure storage.
