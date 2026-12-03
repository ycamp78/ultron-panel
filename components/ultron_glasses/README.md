# ultron_glasses

Interact with Ultron **directly from smart glasses** — tap to wake, speak, hear the reply, and read it on the lens.

## Two kinds of glasses

| Glasses | How they connect | Component |
|---------|------------------|-----------|
| **Audio** (Ray-Ban Meta, Bose Frames) | as a Bluetooth headset — voice out + mic in | `ultron_bt` (nothing here) |
| **AR / HUD** (with a lens display + touch/gesture) | a BLE data link for HUD text + input events | **this** |

Most smart glasses are "audio + a companion app." Use `ultron_bt` for the voice, and this BLE link for the HUD text and tap/gesture input.

## How it works

Ultron advertises a BLE GATT service (the S3 has BLE). The glasses — or their companion app, or a small custom glasses app — connect to it:

- **RX (write):** glasses → Ultron. Short lines: `wake`, `tap`, `gesture:next`, `say:<dictated text>`.
- **TX (notify):** Ultron → glasses. Text to show on the lens (captions of Ultron's reply, status, short answers).

```c
ultron_glasses_config_t gl = {
    .device_name = "Ultron",
    .on_command = on_glass_cmd,        // tap/gesture/dictation -> wake/agent
    .on_connection = on_glass_conn,
};
ultron_glasses_init(&gl);

// When Ultron speaks, also caption it on the lens:
ultron_glasses_send_hud("Calling Mom...");
```

Typical flow: **tap glasses** (`wake`) → Ultron listens → you speak (mic via `ultron_bt`, or the glasses do their own STT and send `say:<text>`) → Ultron answers → reply is **spoken through the glasses** (BT audio) and **shown on the lens** (`send_hud`).

## Pairing glasses

To connect a new pair, put Ultron in pairing mode:

```c
ultron_glasses_start_pairing(30);   // discoverable + bondable; connect from the glasses
```

Voice: "Ultron, pair my glasses" → `pair_device{kind:"glasses"}`. Ultron advertises as a bondable BLE peripheral; open the glasses' (or their app's) Bluetooth and connect to "Ultron". Audio glasses that are really a BT headset pair through `ultron_bt` instead (`pair_device{kind:"headphones"}`).

## UUIDs

Service and characteristic UUIDs are defined in `ultron_glasses.c` (128-bit, "ULTRON" tail). Point your glasses app at those. If your glasses expose their *own* GATT service instead, flip the roles — run Ultron as a BLE central and connect out; the command/HUD model stays the same.

## Note

Requires NimBLE (ESP-IDF's `bt` component with NimBLE host selected in menuconfig). BLE and the external BT-audio module (`ultron_bt`) coexist — BLE is on the S3, Classic audio is on the external module.
