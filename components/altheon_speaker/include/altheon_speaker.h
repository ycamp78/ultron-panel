// altheon_speaker.h — the panel's voice on a Bluetooth speaker, through a phone or computer.
//
// The ESP32-S3 has Bluetooth LE only and can't send sound to a speaker. So the panel
// serves a small page; the phone or computer that opens it plays the panel's sound on
// whatever it is paired with. While the page is alive the panel's own speaker is silent;
// when it stops answering (closed, phone asleep) the panel speaks again by itself.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {                       // called from small tasks: return quickly
    void (*on_connected)(bool yes);
    void (*on_test)(void);             // "Test sound" on the page
} altheon_speaker_cbs_t;
// key: short secret in the address, so that only someone who saw the code can listen.
esp_err_t altheon_speaker_start(const char *key, const altheon_speaker_cbs_t *cbs);
void      altheon_speaker_stop(void);
bool      altheon_speaker_running(void);
bool      altheon_speaker_connected(void);
bool      altheon_speaker_url(char *out, size_t n);   // false: not on a network
#ifdef __cplusplus
}
#endif
