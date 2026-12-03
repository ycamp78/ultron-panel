# altheon_netguard

Defensive network agent — **your own network only.** No deauth, no cracking, no scanning other networks. Everything goes through your router's own admin interface.

## Features

- **Scheduled device pause** — e.g. a kid's iPad or an elderly relative's tablet goes offline at bedtime, with Altheon announcing it first: *"Bedtime. iPad going offline in 2 minutes. Wrap it up."*
- **On-command pause/resume** — "disconnect the iPad for an hour" → `altheon_netguard_pause_now("iPad", 60)`.
- **Unknown-device alerts** — Altheon tells you when a device it doesn't recognize joins.
- **Breach check** — test your own passwords against HIBP without ever sending the plaintext (SHA-1 k-anonymity).

## Router support — "works for all known routers"

Control goes through a pluggable backend. The **Home Assistant** backend is the universal path: HA already integrates FRITZ!Box, MikroTik, OpenWRT, ASUS, UniFi and more, so one backend reaches essentially any router.

```c
static altheon_ha_cfg_t ha = {
    .base_url = "http://homeassistant.local:8123",
    .token = "LONG_LIVED_TOKEN",
};
altheon_router_backend_t be = altheon_router_homeassistant(&ha);
altheon_netguard_set_backend(&be);

// Register the device using its HA switch entity as the "mac":
altheon_netguard_add_device("iPad", "switch.ipad_internet_access");
// Bedtime: 21:30 -> 07:00, every day
altheon_netguard_add_pause_window("iPad", ALTHEON_EVERYDAY, 21*60+30, 7*60);
```

Prefer talking to the router directly? Implement `pause/resume/list_clients` against its admin API:

| Router | How to pause a device by MAC |
|--------|------------------------------|
| FRITZ!Box | TR-064 SOAP — `X_AVM-DE_HostFilter`, set internet access off |
| MikroTik | RouterOS REST/API — add MAC to a blocked address-list / firewall rule |
| OpenWRT | ubus / LuCI RPC — nftables set or firewall rule by MAC |

Each is a drop-in `altheon_router_backend_t`; the scheduler, reminders, and alerts stay the same.

## Breach check

```c
int n = altheon_netguard_check_password("hunter2");
// n > 0  -> appeared in n breaches, change it
// n == 0 -> not found
// n < 0  -> network/error
```

The password is SHA-1'd locally; only the first 5 hash chars go to the API.

## Config

```c
altheon_netguard_config_t cfg = {
    .scan_interval_s = 60,     // unknown-device scan cadence
    .pause_grace_s   = 120,    // spoken warning before a scheduled pause
    .speak = my_tts_speak,
    .alert = my_push_alert,    // push / caregiver notification
};
altheon_netguard_init(&cfg);
altheon_netguard_add_known_mac("AA:BB:CC:DD:EE:FF"); // your devices
```
