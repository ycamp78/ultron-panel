# altheon_bt

Bluetooth audio out to **headphones, speakers, and the car** — and mic back from a headset/car.

## Read this first (hardware)

The **ESP32-S3 has BLE only — no Classic Bluetooth**. A2DP (music) and HFP (hands-free) are Classic profiles, so the S3 **cannot** stream to BT headphones/speakers/car stereos on its own.

The supported path is a small **external BT-audio transmitter module** (BM83 / KCX-BT-EMITTER / BK3266-class):

```
altheon_audio  --I2S PCM-->  BT transmitter module  --A2DP-->  headphones / speaker / car
   (Altheon)                   (controlled by S3 over UART)
S3  --UART AT commands-->  module   (scan / pair / connect)
headset mic  --HFP-->  module  --I2S-->  altheon_audio capture   (talk to Altheon)
```

`altheon_bt` drives the module's control link; the audio itself rides the I2S lines you already use for the speaker.

## Wiring

```c
altheon_bt_config_t bt = {
    .uart=1, .tx_gpio=38, .rx_gpio=39, .baud=115200,
    .auto_reconnect=true,                 // grabs the car automatically
    .on_state=on_bt_state, .on_device_found=on_bt_found,
};
altheon_bt_init(&bt);

altheon_bt_scan(8);                        // list nearby devices
altheon_bt_connect("car");                 // by name substring...
altheon_bt_connect("AA:BB:CC:DD:EE:FF");   // ...or MAC
altheon_bt_connect_last();                 // reconnect the last one
```

Voice: "Altheon, connect to my car speakers" → the agent calls a `connect_bluetooth` tool → `altheon_bt_connect("car")`. The last device is saved to NVS, so with `auto_reconnect` Altheon re-grabs the car when you get in.

## Pair one kind only

To pair *just* headphones (or a speaker, or the car) without grabbing whatever else is nearby, pair by **kind** — Altheon classifies each scan result from its Bluetooth Class of Device and only connects a match:

```c
altheon_bt_pair_headphones();   // scans, connects the first headphones found
altheon_bt_pair_speaker();
altheon_bt_pair_car();
altheon_bt_pair_kind(ALTHEON_BT_KIND_HEADPHONES, 10);  // custom scan window
```

Voice: "Altheon, pair my headphones" → `pair_device{kind:"headphones"}`. Classification uses the device class when the module reports it, with a name-keyword fallback (AirPods/WH-/QC → headphones, Flip/soundbar → speaker, car/VW/BMW → car). Set `headphones_only=true` in the config to make *every* scan headphones-only.

## Notes

- The AT strings in `altheon_bt.c` follow a common transmitter convention — **swap them for your module's exact command set** (datasheet). The response parser expects `+DEV=name,addr` / `+STATUS=CONNECTED`.
- For car **phone calls** through Altheon, the module needs HFP; route its mic path into `altheon_audio`'s capture.
- If you ever move to a **Classic-BT ESP32** (not S3), native A2DP-source is possible and this component's API can wrap that instead.
