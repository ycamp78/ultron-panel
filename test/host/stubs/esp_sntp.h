#pragma once
// host stub
#define SNTP_OPMODE_POLL 0
static inline void esp_sntp_setoperatingmode(int m) { (void)m; }
static inline void esp_sntp_setservername(int i, const char *s) { (void)i; (void)s; }
static inline void esp_sntp_init(void) {}
