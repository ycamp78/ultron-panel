# altheon_glasses

Interact with Altheon **directly from smart glasses** — tap to wake, speak, hear the reply, and read it on the lens.

## Two kinds of glasses

| Glasses | How they connect | Component |
|---------|------------------|-----------|
| **Audio** (Ray-Ban Meta, Bose Frames) | as a Bluetooth headset — voice out + mic in | `altheon_bt` (nothing here) |
| **AR / HUD** (with a lens display + touch/gesture) | a BLE data link for HUD text + input events | **this** |

Most smart glasses are "audio + a companion app." Use `altheon_bt` for the voice, and this BLE link for the HUD text and tap/gesture input.

## How it works

Altheon advertises a BLE GATT service (the S3 has BLE). The glasses — or their companion app, or a small custom glasses app — connect to it:

- **RX (write):** glasses → Altheon. Short lines: `wake`, `tap`, `gesture:next`, `say:<dictated text>`.
- **TX (notify):** Altheon → glasses. Text to show on the lens (captions of Altheon's reply, status, short answers).

```c
altheon_glasses_config_t gl = {
    .device_name = "Altheon",
    .on_command = on_glass_cmd,        // tap/gesture/dictation -> wake/agent
    .on_connection = on_glass_conn,
};
altheon_glasses_init(&gl);

// When Altheon speaks, also caption it on the lens:
altheon_glasses_send_hud("Calling Mom...");
```

Typical flow: **tap glasses** (`wake`) → Altheon listens → you speak (mic via `altheon_bt`, or the glasses do their own STT and send `say:<text>`) → Altheon answers → reply is **spoken through the glasses** (BT audio) and **shown on the lens** (`send_hud`).

## Pairing glasses

To connect a new pair, put Altheon in pairing mode:

```c
altheon_glasses_start_pairing(30);   // discoverable + bondable; connect from the glasses
```

Voice: "Altheon, pair my glasses" → `pair_device{kind:"glasses"}`. Altheon advertises as a bondable BLE peripheral; open the glasses' (or their app's) Bluetooth and connect to "Altheon". Audio glasses that are really a BT headset pair through `altheon_bt` instead (`pair_device{kind:"headphones"}`).

## UUIDs

Service and characteristic UUIDs are defined in `altheon_glasses.c` (128-bit, "ALTHEON" tail). Point your glasses app at those. If your glasses expose their *own* GATT service instead, flip the roles — run Altheon as a BLE central and connect out; the command/HUD model stays the same.

## Note

Requires NimBLE (ESP-IDF's `bt` component with NimBLE host selected in menuconfig). BLE and the external BT-audio module (`altheon_bt`) coexist — BLE is on the S3, Classic audio is on the external module.
