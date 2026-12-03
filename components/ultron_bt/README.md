# ultron_bt

Bluetooth audio out to **headphones, speakers, and the car** — and mic back from a headset/car.

## Read this first (hardware)

The **ESP32-S3 has BLE only — no Classic Bluetooth**. A2DP (music) and HFP (hands-free) are Classic profiles, so the S3 **cannot** stream to BT headphones/speakers/car stereos on its own.

The supported path is a small **external BT-audio transmitter module** (BM83 / KCX-BT-EMITTER / BK3266-class):

```
ultron_audio  --I2S PCM-->  BT transmitter module  --A2DP-->  headphones / speaker / car
   (Ultron)                   (controlled by S3 over UART)
S3  --UART AT commands-->  module   (scan / pair / connect)
headset mic  --HFP-->  module  --I2S-->  ultron_audio capture   (talk to Ultron)
```

`ultron_bt` drives the module's control link; the audio itself rides the I2S lines you already use for the speaker.

## Wiring

```c
ultron_bt_config_t bt = {
    .uart=1, .tx_gpio=38, .rx_gpio=39, .baud=115200,
    .auto_reconnect=true,                 // grabs the car automatically
    .on_state=on_bt_state, .on_device_found=on_bt_found,
};
ultron_bt_init(&bt);

ultron_bt_scan(8);                        // list nearby devices
ultron_bt_connect("car");                 // by name substring...
ultron_bt_connect("AA:BB:CC:DD:EE:FF");   // ...or MAC
ultron_bt_connect_last();                 // reconnect the last one
```

Voice: "Ultron, connect to my car speakers" → the agent calls a `connect_bluetooth` tool → `ultron_bt_connect("car")`. The last device is saved to NVS, so with `auto_reconnect` Ultron re-grabs the car when you get in.

## Pair one kind only

To pair *just* headphones (or a speaker, or the car) without grabbing whatever else is nearby, pair by **kind** — Ultron classifies each scan result from its Bluetooth Class of Device and only connects a match:

```c
ultron_bt_pair_headphones();   // scans, connects the first headphones found
ultron_bt_pair_speaker();
ultron_bt_pair_car();
ultron_bt_pair_kind(ULTRON_BT_KIND_HEADPHONES, 10);  // custom scan window
```

Voice: "Ultron, pair my headphones" → `pair_device{kind:"headphones"}`. Classification uses the device class when the module reports it, with a name-keyword fallback (AirPods/WH-/QC → headphones, Flip/soundbar → speaker, car/VW/BMW → car). Set `headphones_only=true` in the config to make *every* scan headphones-only.

## Notes

- The AT strings in `ultron_bt.c` follow a common transmitter convention — **swap them for your module's exact command set** (datasheet). The response parser expects `+DEV=name,addr` / `+STATUS=CONNECTED`.
- For car **phone calls** through Ultron, the module needs HFP; route its mic path into `ultron_audio`'s capture.
- If you ever move to a **Classic-BT ESP32** (not S3), native A2DP-source is possible and this component's API can wrap that instead.
