// altheon_netguard_hibp.c — check YOUR OWN password against HIBP Pwned Passwords.
//
// Uses k-anonymity: we SHA-1 the password locally, send only the first 5 hex
// chars of the hash to the range API, and match the rest locally. The plaintext
// password is never transmitted.

#include "altheon_netguard.h"
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers (OpenAI, relay, Meta…)
#include "mbedtls/sha1.h"

#define TAG "altheon_hibp"

static void sha1_hex_upper(const char *in, char out[41]) {
    unsigned char dig[20];
    mbedtls_sha1((const unsigned char *)in, strlen(in), dig);
    for (int i = 0; i < 20; i++) sprintf(out + i*2, "%02X", dig[i]);
    out[40] = '\0';
}

int altheon_netguard_check_password(const char *password) {
    if (!password || !*password) return -1;

    char hash[41];
    sha1_hex_upper(password, hash);
    char prefix[6]; memcpy(prefix, hash, 5); prefix[5] = '\0';
    const char *suffix = hash + 5; // 35 chars

    char url[64];
    snprintf(url, sizeof(url), "https://api.pwnedpasswords.com/range/%s", prefix);

    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = url, .method = HTTP_METHOD_GET, .timeout_ms = 8000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;

    int found = -1;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h);
        // Stream the response line by line; each line is "SUFFIX:count".
        char buf[512];
        char line[128]; int li = 0;
        int r;
        found = 0;
        while ((r = esp_http_client_read(h, buf, sizeof(buf))) > 0) {
            for (int i = 0; i < r; i++) {
                char ch = buf[i];
                if (ch == '\n' || li >= (int)sizeof(line)-1) {
                    line[li] = '\0';
                    if (strncasecmp(line, suffix, 35) == 0) {
                        char *colon = strchr(line, ':');
                        if (colon) found = atoi(colon + 1);
                    }
                    li = 0;
                } else if (ch != '\r') {
                    line[li++] = ch;
                }
            }
            if (found > 0) break;
        }
    }
    esp_http_client_close(h);
    esp_http_client_cleanup(h);

    if (found > 0) ESP_LOGW(TAG, "password found in %d breaches — change it", found);
    else if (found == 0) ESP_LOGI(TAG, "password not in breach corpus");
    return found;
}
