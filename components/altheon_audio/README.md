# altheon_audio

The voice I/O: microphone → speech-to-text → agent, and text → speech → speaker.

```
wake word ──▶ altheon_audio_listen() ──▶ capture + VAD ──▶ cloud STT ──▶ text
                                                                         │
                                        altheon_agent_submit_utterance() ◀┘
reply text ──▶ altheon_audio_speak() ──▶ cloud TTS (PCM) ──▶ I2S speaker
```

## Wiring

```c
altheon_audio_config_t au = {
    .stt_url = "https://api.openai.com/v1/audio/transcriptions", .stt_key = key, .stt_model = "whisper-1",
    .tts_url = "https://api.openai.com/v1/audio/speech", .tts_key = key, .tts_model = "tts-1",
    .vad_silence_ms = 800, .vad_max_ms = 10000, .vad_threshold = 0.02f,
    .on_transcript = on_transcript };
altheon_audio_init(&au);   // after altheon_bsp_init(): audio runs through the board's codecs at 24 kHz
```

`on_transcript` should hand the text to a worker task that calls `altheon_agent_submit_utterance()` (the agent loop blocks on network).

## What's yours (BSP)

- **Codec bring-up.** The 86-box typically uses an **ES8311** codec (I2C control + power/clocks). Initialize it with `esp_codec_dev` before `altheon_audio_init`; this component only drives the I2S data path.
- **AEC/denoise** (optional): for barge-in while Altheon is speaking, add ESP-SR's AFE (AEC) ahead of capture.

## Notes

- STT uploads a WAV built in-place; TTS requests raw **PCM16** at `sample_rate` so it streams straight to I2S with no decoder.
- Keep API keys in NVS/secure storage.
- Energy VAD is simple and robust; swap in ESP-SR VAD if you want tighter endpointing.
