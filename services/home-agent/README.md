# Altheon home-agent

Runs on an always-on box **at home** (the vision-service host, a Raspberry Pi, a NAS) so that a **remote** Altheon — on a hotel Wi-Fi or your hotspot — can still control the home LAN: pause a device, toggle Home Assistant entities, snapshot a camera. No port-forwarding; it connects outbound to the relay.

```
remote Altheon --/home--> relay --/home/poll--> home-agent --> Home Assistant (LAN)
```

## Run

```bash
export ALTHEON_RELAY=https://relay.yourdomain.com ALTHEON_HOME_TOKEN=home-token
export HA_URL=http://homeassistant.local:8123 HA_TOKEN=...
python home_agent.py
```

(Requires only Python's stdlib. Run it under systemd so it restarts on boot.)

## Commands it runs

```json
{"type":"ha_service","domain":"switch","service":"turn_off","entity_id":"switch.x"}
{"type":"pause_device","entity_id":"switch.ipad_internet_access"}
{"type":"resume_device","entity_id":"switch.ipad_internet_access"}
{"type":"camera_snapshot","entity_id":"camera.front_door"}
```

Everything goes through **Home Assistant** as the universal LAN hub, so whatever HA integrates (FRITZ!Box, MikroTik, UniFi, cameras, plugs) is reachable. Extend `run()` to add direct integrations if you prefer.

## Home vs away

- **Home network:** the firmware talks to HA directly on the LAN (fast path).
- **Away:** `altheon_netguard`/control commands are sent to the relay's `/home` queue; this agent executes them. The device chooses automatically by whether it's on the home network.
