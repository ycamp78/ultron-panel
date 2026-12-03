# altheon_net

Makes Altheon **portable**: install it anywhere with internet — your phone hotspot, a hotel, a friend's place — and keep full control of home.

## How it stays reachable from anywhere

- **Join any Wi-Fi.** Credentials for several networks are stored in NVS; the device auto-connects and round-robins/falls back if one is gone.
- **Hotel captive portals.** After joining, it checks `generate_204`; if a login page is in the way it reports `CAPTIVE` so the UI can prompt you to finish the portal.
- **No port-forwarding.** A single **outbound** long-poll to your relay keeps the device reachable behind any NAT — the relay pushes commands down, the device posts results up. Works identically on home Wi-Fi, a hotspot, or hotel internet.
- **First-run / new-network setup.** With no stored network it hosts a `Altheon-Setup` Wi-Fi with a small web form (also doable from the touch UI).

## Wiring

```c
altheon_net_config_t net = {
    .relay_url = "https://relay.yourdomain.com",
    .device_id = "altheon-01", .token = "device-token",
    .ap_ssid = "Altheon-Setup", .ap_pass = "altheon1234",
    .on_state = on_net_state,            // -> show status/captive on the panel
    .on_relay_command = on_remote_cmd,   // remote control pushed from the relay
};
altheon_net_init(&net);
altheon_net_add_network("MyHomeWiFi", "....");
altheon_net_add_network("MyPhoneHotspot", "....");
altheon_net_start();                      // connect + start the relay link
```

## Controlling home while away — two paths (use either or both)

1. **Relay + home-agent (recommended, zero home setup beyond one service).**
   Home-LAN things (router pause, cameras, Home Assistant) are reached by sending the command to the relay; the always-at-home **home-agent** (`services/home-agent/`) picks it up over its own outbound link and runs it on your LAN. Nothing at home needs a public IP or open ports.

2. **Direct remote endpoints (VPN / HA remote).**
   Point the home integrations at remotely reachable URLs: Home Assistant via **Nabu Casa** or a **WireGuard/Tailscale** mesh, and `altheon_netguard`'s backend `base_url` at that address. Then Altheon talks to home directly whether it's on the home LAN or a hotel.

The firmware picks LAN vs. relay automatically by whether it's on the home network; set both so it "just works" either way.

## Notes

- Captive portals that need a tap: Altheon shows the portal state; finish the login on the panel (or a quick phone-hotspot avoids portals entirely).
- Keep the device token in NVS/secure storage.
