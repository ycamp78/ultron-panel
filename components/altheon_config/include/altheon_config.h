// altheon_config.h — the device's own settings and API keys, kept in NVS.
//
// Nothing secret lives in source code. Values are entered once on the
// "Altheon-Setup" page (join the panel's Wi-Fi, open http://192.168.4.1), or
// changed later the same way, and stored in the device's NVS partition.
#pragma once
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Keys this firmware uses (all optional except openai_key for voice):
//   openai_key    API key for the language model, speech-to-text and text-to-speech
//   ai_base       API base URL (default https://api.openai.com/v1)
//   ai_model      chat model (default gpt-4o-mini)
//   relay_url     your relay, e.g. https://relay.example.com
//   device_token  token shared with the relay
//   device_id     name of this panel on the relay (default altheon-01)
//   home_name     who the panel looks after, e.g. "Nonna Maria"
//   address       home address read to the emergency circle
//   region        country code for emergency numbers: IT, US, CA, CN, BR...
//   home_lang     main language of the home, e.g. it
//   ha_url        Home Assistant URL, e.g. http://homeassistant.local:8123
//   ha_token      Home Assistant long-lived token
//   setup_pass    password of the Altheon-Setup Wi-Fi (min 8 chars)
esp_err_t   altheon_config_init(void);
const char *altheon_config_get(const char *key, const char *fallback);   // never NULL
esp_err_t   altheon_config_set(const char *key, const char *value);
// Apply an application/x-www-form-urlencoded body from the setup page.
// Returns how many known keys were saved.
int         altheon_config_apply_form(const char *body);
// True when the minimum for a talking Altheon is present (an AI key).
bool        altheon_config_ready(void);
// Masked copy for logs/UI: "sk-…a1b2".
void        altheon_config_masked(const char *key, char *out, int n);

#ifdef __cplusplus
}
#endif
