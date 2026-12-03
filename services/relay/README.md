# Altheon relay

The small cloud hub that makes Altheon work from anywhere with no port-forwarding. Every client — the Altheon device, the phone bridges, the home-agent — connects **outbound** to the relay, so none of them needs a public IP or open ports.

```
 Altheon device ──/poll (long-poll)──┐
                 ──/send, /home──────┤
 Phone bridge  ──/pair, /commands────┤   RELAY (this service, behind HTTPS)
                 ──/incoming─────────┤
 Home-agent    ──/home/poll──────────┘
```

## Run

```bash
export ALTHEON_DEVICE_TOKEN=... ALTHEON_HOME_TOKEN=... ALTHEON_ADMIN_TOKEN=...
python relay.py            # put behind a reverse proxy with TLS (nginx/caddy)
```

Reference implementation: in-memory queues, simple bearer auth. For production swap the store for Redis/db and harden auth. Deploy on any small VPS with a real HTTPS cert.

## Endpoints

| Who | Method / path | Purpose |
|-----|---------------|---------|
| Admin | `POST /admin/pairing-code` | mint a 4-digit code (show on Altheon's panel) |
| Phone | `POST /pair` | exchange code → per-device token |
| Phone | `GET /commands` · `/commands/next` | pull queued send/call commands |
| Phone | `POST /incoming` | relay an inbound message to Altheon |
| Phone | `POST /commands/<id>/ack` | ack (iOS Shortcut flow) |
| Device | `POST /send` | queue a phone command |
| Device | `POST /home` | queue a LAN action for the home-agent |
| Device | `GET /poll` | long-poll for remote commands |
| Home-agent | `GET /home/poll` | long-poll for LAN actions |
| Device/home | `POST /result` | post a result back |

## Pairing a phone (how "grant access" works end-to-end)

1. Altheon (or you) calls `POST /admin/pairing-code` → a 4-digit code, shown on the 480×480 panel with the relay URL.
2. In the phone app the user enters them and taps **Grant access** → `POST /pair` → a per-device token stored on the phone.
3. From then on the phone pulls `/commands` with that token; Altheon pushes sends/calls via `/send`.
