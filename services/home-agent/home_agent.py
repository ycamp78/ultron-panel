#!/usr/bin/env python3
"""
Altheon home-agent.

Runs on an always-on box AT HOME (the vision-service host, a Raspberry Pi, a
NAS). It keeps an OUTBOUND long-poll to the relay, so when Altheon is away (hotel,
hotspot) it can still control the home LAN — router device-pause, cameras, Home
Assistant — with no port-forwarding or public IP at home.

Flow:  remote Altheon --/home--> relay --/home/poll--> home-agent --> LAN action
       home-agent --/result--> relay --> (device result)

Supported command types (extend freely):
  {"type":"ha_service","domain":"switch","service":"turn_off","entity_id":"..."}
  {"type":"pause_device","entity_id":"switch.ipad_internet_access"}
  {"type":"camera_snapshot","entity_id":"camera.front_door"}
"""
import json
import os
import time
import urllib.request

RELAY = os.environ.get("ALTHEON_RELAY", "https://relay.yourdomain.com")
HOME_TOKEN = os.environ.get("ALTHEON_HOME_TOKEN", "home-token")

# Home Assistant (the universal LAN hub). Point at your local HA.
HA_URL = os.environ.get("HA_URL", "http://homeassistant.local:8123")
HA_TOKEN = os.environ.get("HA_TOKEN", "ha-long-lived-token")


def _req(url, method="GET", token=None, body=None, timeout=35):
    data = json.dumps(body).encode() if body is not None else None
    r = urllib.request.Request(url, data=data, method=method)
    if token:
        r.add_header("Authorization", f"Bearer {token}")
    if data is not None:
        r.add_header("Content-Type", "application/json")
    try:
        with urllib.request.urlopen(r, timeout=timeout) as resp:
            raw = resp.read().decode()
            return resp.status, (json.loads(raw) if raw.strip().startswith(("{", "[")) else raw)
    except Exception as e:
        return 0, str(e)


def ha_service(domain, service, entity_id):
    status, _ = _req(f"{HA_URL}/api/services/{domain}/{service}", "POST", HA_TOKEN,
                     {"entity_id": entity_id})
    return status and status < 300


def run(cmd):
    t = cmd.get("type")
    if t == "ha_service":
        ok = ha_service(cmd["domain"], cmd["service"], cmd["entity_id"])
    elif t == "pause_device":
        ok = ha_service("switch", "turn_off", cmd["entity_id"])
    elif t == "resume_device":
        ok = ha_service("switch", "turn_on", cmd["entity_id"])
    elif t == "camera_snapshot":
        # Trigger HA to snapshot; delivery of the image is left to your setup.
        ok = ha_service("camera", "snapshot", cmd["entity_id"])
    else:
        print("unknown command", t)
        return
    post_result({"type": "home_result", "cmd": t, "ok": bool(ok)})


def post_result(obj):
    _req(f"{RELAY}/result", "POST", HOME_TOKEN, obj, timeout=10)


def main():
    print(f"Altheon home-agent -> relay {RELAY} (HA {HA_URL})")
    while True:
        status, cmd = _req(f"{RELAY}/home/poll", "GET", HOME_TOKEN, timeout=40)
        if status == 200 and isinstance(cmd, dict) and cmd.get("type"):
            print("run:", cmd)
            try:
                run(cmd)
            except Exception as e:
                print("error running cmd:", e)
        elif status == 0:
            time.sleep(3)  # relay unreachable; back off


if __name__ == "__main__":
    main()
