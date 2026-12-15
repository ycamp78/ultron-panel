#pragma once
#include <stdint.h>
typedef struct OpusEncoder OpusEncoder; typedef struct OpusDecoder OpusDecoder;
#define OPUS_OK 0
#define OPUS_APPLICATION_VOIP 2048
#define OPUS_SET_COMPLEXITY(x) 4010, (int)(x)
#define OPUS_SET_BITRATE(x) 4002, (int)(x)
#define OPUS_SET_DTX(x) 4016, (int)(x)
int opus_encoder_get_size(int ch); int opus_decoder_get_size(int ch);
int opus_encoder_init(OpusEncoder *e, int32_t fs, int ch, int app); int opus_decoder_init(OpusDecoder *d, int32_t fs, int ch);
int opus_encoder_ctl(OpusEncoder *e, int req, ...);
int32_t opus_encode(OpusEncoder *e, const int16_t *pcm, int n, unsigned char *out, int32_t max);
int opus_decode(OpusDecoder *d, const unsigned char *in, int32_t len, int16_t *pcm, int n, int fec);
