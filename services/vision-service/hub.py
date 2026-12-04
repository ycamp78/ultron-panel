"""
Altheon home hub: every camera and every Bluetooth speaker, from one place.

The panel's chip (ESP32-S3) has Bluetooth Low Energy only, so it cannot send
audio to Bluetooth speakers. The computer that runs this service (a Raspberry Pi
or any Linux PC) can: it pairs with your speakers and plays Altheon's voice on
all of them at once, and on every camera that has a speaker.

  cameras()                 -> every camera, whether it has a speaker
  snapshot(camera)          -> latest picture (JPEG)
  look(cameras, question)   -> what the cameras see, in words (OpenAI vision)
  announce(text, lang, to)  -> Altheon's voice on cameras and Bluetooth speakers
  bt_devices(scan)          -> paired / connected / nearby Bluetooth devices
  bt_connect(mac) / bt_disconnect(mac)

Nearby devices are only listed. Altheon connects to a device only when the
owner asks for that device by name. It never connects to speakers by itself
(nearby speakers may belong to neighbours). Paired, trusted speakers reconnect
on their own.
"""

import base64
import json
import os
import re
import subprocess
import threading
import time
import urllib.request

MAC_RE = re.compile(r"^[0-9A-F]{2}(:[0-9A-F]{2}){5}$")
AUDIO_UUIDS = ("0000110b", "0000110d", "0000111e")  # A2DP sink, A2DP, hands-free


def run(cmd, timeout=20, input_text=None):
    try:
        r = subprocess.run(cmd, input=input_text, capture_output=True, text=True, timeout=timeout)
        return r.returncode, r.stdout + r.stderr
    except (FileNotFoundError, subprocess.TimeoutExpired) as e:
        return -1, str(e)


# ── Bluetooth (BlueZ: bluetoothctl) ─────────────────────────────────────────
def parse_devices(text):
    """'Device AA:BB:CC:DD:EE:FF Name' lines -> {mac: name}."""
    out = {}
    for line in text.splitlines():
        m = re.search(r"Device ([0-9A-F:]{17}) (.*)$", line.strip())
        if m:
            out[m.group(1)] = m.group(2).strip()
    return out


def parse_info(text):
    """bluetoothctl info -> dict(paired, connected, trusted, audio, icon)."""
    def yes(k):
        return bool(re.search(rf"^\s*{k}: yes", text, re.M))
    icon = (re.search(r"^\s*Icon: (\S+)", text, re.M) or [None, ""])[1]
    uuids = text.lower()
    audio = icon.startswith("audio") or any(u in uuids for u in AUDIO_UUIDS)
    return {"paired": yes("Paired"), "connected": yes("Connected"), "trusted": yes("Trusted"),
            "audio": audio, "icon": icon}


class Bluetooth:
    def __init__(self, cfg):
        b = cfg.get("bluetooth", {}) or {}
        self.enabled = b.get("enabled", True)
        self.auto = b.get("auto_reconnect", True)
        self._lock = threading.Lock()
        if self.enabled and self.auto:
            threading.Thread(target=self._keep_connected, daemon=True).start()

    def devices(self, scan=False):
        if not self.enabled:
            return {"error": "bluetooth disabled in config"}
        with self._lock:
            if scan:
                run(["bluetoothctl", "--timeout", "8", "scan", "on"], timeout=15)
            _, paired = run(["bluetoothctl", "devices", "Paired"])
            _, every = run(["bluetoothctl", "devices"])
        paired, every = parse_devices(paired), parse_devices(every)
        out = []
        for mac, name in every.items():
            _, info = run(["bluetoothctl", "info", mac])
            d = parse_info(info)
            d.update({"mac": mac, "name": name})
            d["paired"] = d["paired"] or mac in paired
            out.append(d)
        out.sort(key=lambda d: (not d["connected"], not d["paired"], not d["audio"], d["name"].lower()))
        return {"devices": out}

    def connect(self, mac):
        mac = (mac or "").upper()
        if not MAC_RE.match(mac):
            return {"error": "bad device address"}
        with self._lock:
            _, info = run(["bluetoothctl", "info", mac])
            if not parse_info(info)["paired"]:
                run(["bluetoothctl", "pair", mac], timeout=30)
            run(["bluetoothctl", "trust", mac])
            rc, log = run(["bluetoothctl", "connect", mac], timeout=30)
        ok = "Connection successful" in log or parse_info(run(["bluetoothctl", "info", mac])[1])["connected"]
        return {"ok": ok} if ok else {"error": "could not connect (is the speaker on and in pairing mode?)"}

    def disconnect(self, mac):
        mac = (mac or "").upper()
        if not MAC_RE.match(mac):
            return {"error": "bad device address"}
        with self._lock:
            run(["bluetoothctl", "disconnect", mac])
        return {"ok": True}

    def _keep_connected(self):
        """Every minute, reconnect paired + trusted audio devices that are in range."""
        while True:
            time.sleep(60)
            try:
                for d in self.devices().get("devices", []):
                    if d["paired"] and d["trusted"] and d["audio"] and not d["connected"]:
                        with self._lock:
                            run(["bluetoothctl", "connect", d["mac"]], timeout=15)
            except Exception as e:
                print("[hub] bluetooth reconnect:", e)


def bt_sinks():
    """Bluetooth audio outputs known to PulseAudio / PipeWire."""
    _, out = run(["pactl", "list", "short", "sinks"])
    return [line.split("\t")[1] for line in out.splitlines()
            if "\t" in line and line.split("\t")[1].startswith(("bluez_output", "bluez_sink"))]


def play_on_sinks(wav, sinks):
    """Play the same WAV on every sink at once."""
    path = f"/tmp/altheon_announce_{os.getpid()}_{int(time.time() * 1000)}.wav"
    with open(path, "wb") as f:
        f.write(wav)
    procs = []
    for s in sinks:
        try:
            procs.append((s, subprocess.Popen(["paplay", f"--device={s}", path])))
        except FileNotFoundError:
            break
    played = []
    for s, p in procs:
        try:
            if p.wait(timeout=120) == 0:
                played.append(s)
        except subprocess.TimeoutExpired:
            p.kill()
    try:
        os.remove(path)
    except OSError:
        pass
    return played


# ── Cameras: look ───────────────────────────────────────────────────────────
def describe(jpegs, question):
    """jpegs: [(camera_id, bytes)] -> {camera_id: text}. Needs OPENAI_API_KEY."""
    key = os.environ.get("OPENAI_API_KEY")
    if not key or not jpegs:
        return {}
    content = [{"type": "text", "text":
                "These are live pictures from the owner's own home cameras, one per camera, in order: "
                + ", ".join(c for c, _ in jpegs) + ". Answer briefly for each camera, as "
                "'camera_id: answer' lines. Describe people by what they do and wear, never guess identities. "
                "Question: " + (question or "What do you see?")}]
    for _, j in jpegs:
        content.append({"type": "image_url", "image_url": {
            "url": "data:image/jpeg;base64," + base64.b64encode(j).decode(), "detail": "low"}})
    body = json.dumps({"model": "gpt-4o-mini", "max_tokens": 400,
                       "messages": [{"role": "user", "content": content}]}).encode()
    req = urllib.request.Request("https://api.openai.com/v1/chat/completions", data=body,
                                 headers={"Authorization": f"Bearer {key}", "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            text = json.loads(r.read())["choices"][0]["message"]["content"]
    except Exception as e:
        print("[hub] look failed:", e)
        return {}
    out = {}
    for line in text.splitlines():
        m = re.match(r"\s*[-*]?\s*\**([\w-]+)\**\s*:\s*(.+)", line)
        if m and any(m.group(1) == c for c, _ in jpegs):
            out[m.group(1)] = m.group(2).strip()
    if not out and len(jpegs) == 1:
        out[jpegs[0][0]] = text.strip()
    return out


def announce_targets(to, cameras):
    """to: all | cameras | bluetooth | <camera id> -> (camera ids, use bluetooth)."""
    to = (to or "all").strip()
    speaking = [c["id"] for c in cameras if c.get("go2rtc_stream") or c.get("speaker")]
    if to == "all":
        return speaking, True
    if to == "cameras":
        return speaking, False
    if to == "bluetooth":
        return [], True
    return ([to] if any(c["id"] == to for c in cameras) else []), False
