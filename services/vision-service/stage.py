"""
Altheon on a projector, TV or PC screen ("the stage"), and a microphone in that room.

Why not Miracast: the panel's chip can't encode video, and screen mirroring adds
lag. The stage is a web page served by this hub: the projector's own browser
plays the character videos and listens here for what to say. Nothing is
streamed, so there is no lag, and it works the same on:

  * Android projectors and TVs (Wimius, Xgimi, Nebula, Android TV...) and Amazon
    Fire TV Stick / Cube (Fire OS): opened for you over ADB (debugging allowed once
    on the device), in Fully Kiosk, the default browser or Silk.
  * Echo Show (Alexa with a screen): open the stage link once in its Silk browser
    and bookmark it. Echo speakers without a screen can be Altheon's voice as a
    Bluetooth speaker ("Alexa, pair Bluetooth", then pair it from the hub).
  * Google Cast projectors and TVs: opened with the DashCast receiver
    (pip install pychromecast).
  * PCs: open the stage link in a browser, full screen (F11).
  * Plain HDMI projectors: plug this hub (e.g. a Raspberry Pi) into the projector;
    the hub shows the stage full screen itself.

Microphone in that room, so you can answer Altheon there:
  * the projector/PC's own microphone through the stage page (if it has one), or
  * a Blink camera's microphone: after Altheon speaks on the stage, the hub opens
    a short Blink live view and listens for your reply (pip install blinkpy;
    Blink allows no always-on listening, so it's turn by turn).
What is heard is transcribed and sent to the panel as if you'd spoken to it.
"""

import asyncio
import json
import os
import queue
import re
import secrets
import shutil
import socket
import subprocess
import tempfile
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
MEDIA = HERE / "stage" / "media"
PAGE = HERE / "stage" / "stage.html"
WHO = ("altheon", "buddy", "bob", "faye", "maya", "cassie")
MEDIA_RE = re.compile(r"^(altheon|buddy|bob|faye|maya|cassie)(_(idle|talk|laugh|sad|worry|smirk|flirt|tinL|tinR|turnL|turnR|listen|think|surprise|smile|m0|m1|m2|m3))?\.(mp4|jpg)$")
IP_RE = re.compile(r"^\d{1,3}(\.\d{1,3}){3}$")


def stage_key(cfg_dir):
    """A random key for the stage link (a projector's browser can't send the token)."""
    f = Path(cfg_dir) / ".stage_key"
    if f.exists():
        k = f.read_text().strip()
        if len(k) >= 16:
            return k
    k = secrets.token_urlsafe(18)
    f.write_text(k)
    try:
        os.chmod(f, 0o600)
    except OSError:
        pass
    return k


class StageBus:
    """Fan-out of stage events to every open stage page (Server-Sent Events)."""

    def __init__(self):
        self.clients = []
        self.lock = threading.Lock()
        self.last_persona = "altheon"

    def subscribe(self):
        q = queue.Queue(maxsize=64)
        with self.lock:
            self.clients.append(q)
        return q

    def unsubscribe(self, q):
        with self.lock:
            if q in self.clients:
                self.clients.remove(q)

    def push(self, ev):
        if ev.get("persona") in WHO:
            self.last_persona = ev["persona"]
        with self.lock:
            for q in list(self.clients):
                try:
                    q.put_nowait(ev)
                except queue.Full:
                    pass

    def count(self):
        with self.lock:
            return len(self.clients)


# ── Finding projectors on the network ──────────────────────────────────────
def ssdp_search(timeout=2.5):
    """UPnP/DLNA and DIAL devices (most smart projectors and TVs answer)."""
    msg = ("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\n"
           "MX: 2\r\nST: ssdp:all\r\n\r\n").encode()
    found = {}
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    s.settimeout(0.5)
    try:
        s.sendto(msg, ("239.255.255.250", 1900))
        end = time.time() + timeout
        while time.time() < end:
            try:
                data, (ip, _) = s.recvfrom(4096)
            except socket.timeout:
                continue
            text = data.decode(errors="ignore")
            d = found.setdefault(ip, {"ip": ip, "kinds": set(), "server": ""})
            srv = re.search(r"(?im)^server:\s*(.+)$", text)
            if srv:
                d["server"] = srv.group(1).strip()[:80]
            st = (re.search(r"(?im)^st:\s*(.+)$", text) or [None, ""])[1].lower()
            if "mediarenderer" in st:
                d["kinds"].add("dlna")
            if "dial" in st:
                d["kinds"].add("dial")
    except OSError:
        pass
    finally:
        s.close()
    return found


def port_open(ip, port, timeout=0.4):
    try:
        with socket.create_connection((ip, port), timeout=timeout):
            return True
    except OSError:
        return False


def discover():
    found = ssdp_search()
    try:  # Google Cast (optional)
        import pychromecast
        casts, browser = pychromecast.get_chromecasts(timeout=3)
        for c in casts:
            ip = str(c.cast_info.host)
            d = found.setdefault(ip, {"ip": ip, "kinds": set(), "server": ""})
            d["kinds"].add("cast")
            d["name"] = c.cast_info.friendly_name
        pychromecast.discovery.stop_discovery(browser)
    except Exception:
        pass
    out = []
    for ip, d in found.items():
        if port_open(ip, 5555):
            d["kinds"].add("adb")           # Android with network debugging on
        srv = (d.get("server", "") + " " + d.get("name", "")).lower()
        if any(w in srv for w in ("amazon", "fire tv", "firetv", "aft", "echo show")):
            d["kinds"].add("firetv")         # Fire TV Stick / Cube / Echo Show (Fire OS, Silk browser)
        kinds = sorted(d["kinds"])
        method = "adb" if "adb" in kinds else "cast" if "cast" in kinds else "browser"
        out.append({"ip": ip, "name": d.get("name") or d["server"] or ip, "can": kinds, "best": method})
    out.sort(key=lambda d: ({"adb": 0, "cast": 1}.get(d["best"], 2), d["ip"]))
    return out


# ── Opening the stage on a screen ───────────────────────────────────────────
def open_adb(ip, url):
    if not shutil.which("adb"):
        return {"error": "adb is not installed on the hub (sudo apt install adb)"}
    if not IP_RE.match(ip or ""):
        return {"error": "bad address"}
    target = f"{ip}:5555"
    subprocess.run(["adb", "connect", target], capture_output=True, text=True, timeout=15)
    st = subprocess.run(["adb", "-s", target, "get-state"], capture_output=True, text=True, timeout=10)
    if "device" not in st.stdout:
        return {"error": "the projector didn't allow it yet: accept 'Allow network debugging' on the projector screen, then try again"}
    subprocess.run(["adb", "-s", target, "shell", "input", "keyevent", "KEYCODE_WAKEUP"], capture_output=True, timeout=10)
    # Fully Kiosk first if installed (full screen, sound without a tap), then the default
    # browser, then Amazon Silk (Fire TV Stick / Cube).
    tries = [["-n", "de.ozerov.fully/.MainActivity", "-a", "android.intent.action.VIEW", "-d", url],
             ["-a", "android.intent.action.VIEW", "-d", url],
             ["-a", "android.intent.action.VIEW", "-d", url, "-p", "com.amazon.cloud9"]]
    for t in tries:
        r = subprocess.run(["adb", "-s", target, "shell", "am", "start"] + t, capture_output=True, text=True, timeout=15)
        if "Error" not in r.stdout + r.stderr:
            return {"ok": True, "how": "adb", "note": "press OK on the remote once so the page may play sound"}
    return {"error": "no web browser on that device: install Silk, TV Bro or Fully Kiosk Browser from its app store"}


def open_cast(ip, url):
    try:
        import pychromecast
        from pychromecast.controllers.dashcast import DashCastController
    except Exception:
        return {"error": "Google Cast needs pychromecast on the hub (pip install pychromecast)"}
    try:
        casts, browser = pychromecast.get_listed_chromecasts(known_hosts=[ip], timeout=5)
        pychromecast.discovery.stop_discovery(browser)
        if not casts:
            return {"error": "no Google Cast device at that address"}
        c = casts[0]
        c.wait(timeout=10)
        d = DashCastController()
        c.register_handler(d)
        d.load_url(url, force=True)
        return {"ok": True, "how": "cast"}
    except Exception as e:
        return {"error": f"cast failed: {e}"}


_kiosk = {"p": None}


def open_hdmi(url):
    """Show the stage on the hub's own screen (hub plugged into the projector by HDMI)."""
    exe = shutil.which("chromium") or shutil.which("chromium-browser") or shutil.which("google-chrome")
    if not exe:
        return {"error": "no Chromium on the hub (sudo apt install chromium)"}
    close_hdmi()
    env = dict(os.environ, DISPLAY=os.environ.get("DISPLAY", ":0"))
    _kiosk["p"] = subprocess.Popen([exe, "--kiosk", "--noerrdialogs", "--disable-infobars", "--autoplay-policy=no-user-gesture-required",
                                    "--check-for-update-interval=31536000", url], env=env,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return {"ok": True, "how": "hdmi"}


def close_hdmi():
    p = _kiosk.get("p")
    if p and p.poll() is None:
        p.terminate()
    _kiosk["p"] = None


def close_adb(ip):
    if shutil.which("adb") and IP_RE.match(ip or ""):
        subprocess.run(["adb", "-s", f"{ip}:5555", "shell", "input", "keyevent", "KEYCODE_HOME"], capture_output=True, timeout=10)
    return {"ok": True}


# ── Blink camera microphone (turn by turn) ──────────────────────────────────
class BlinkEar:
    """Listens through a Blink camera for a few seconds via its live view.

    Needs `pip install blinkpy` and a one-time sign-in: run
    `python3 stage.py blink-login` on the hub (it asks for the 2-step code).
    """

    def __init__(self, cfg_dir, camera_name):
        self.cred = Path(cfg_dir) / ".blink.json"
        self.camera = camera_name
        self.busy = threading.Lock()

    def available(self):
        try:
            import blinkpy  # noqa: F401
            return self.cred.exists() and bool(self.camera)
        except Exception:
            return False

    async def _record(self, seconds, out_path):
        from aiohttp import ClientSession
        from blinkpy.auth import Auth
        from blinkpy.blinkpy import Blink
        from blinkpy.helpers.util import json_load
        async with ClientSession() as session:
            blink = Blink(session=session)
            blink.auth = Auth(await json_load(str(self.cred)), no_prompt=True, session=session)
            await blink.start()
            cam = blink.cameras.get(self.camera)
            if cam is None:
                raise RuntimeError(f"no Blink camera called {self.camera}")
            live = await cam.init_livestream()
            await live.start()
            task = asyncio.create_task(live.feed())
            try:
                proc = await asyncio.create_subprocess_exec(
                    "ffmpeg", "-loglevel", "error", "-y", "-i", live.url, "-t", str(seconds),
                    "-vn", "-ac", "1", "-ar", "16000", out_path)
                await asyncio.wait_for(proc.wait(), timeout=seconds + 25)
            finally:
                live.stop()
                task.cancel()
            await blink.save(str(self.cred))

    def record(self, seconds=8):
        if not self.busy.acquire(blocking=False):
            return None
        try:
            with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as f:
                path = f.name
            asyncio.run(self._record(seconds, path))
            data = open(path, "rb").read()
            os.remove(path)
            return data
        except Exception as e:
            print("[stage] blink listen failed:", e)
            return None
        finally:
            self.busy.release()


def blink_login(cfg_dir):
    """One-time Blink sign-in, run by hand on the hub: python3 stage.py blink-login"""
    from aiohttp import ClientSession
    from blinkpy.blinkpy import Blink

    async def go():
        async with ClientSession() as session:
            blink = Blink(session=session)
            await blink.start()          # asks for e-mail, password and the code Blink sends
            await blink.save(str(Path(cfg_dir) / ".blink.json"))
            print("Blink cameras:", ", ".join(blink.cameras.keys()))
    asyncio.run(go())


if __name__ == "__main__":
    import sys
    if len(sys.argv) > 1 and sys.argv[1] == "blink-login":
        blink_login(os.path.dirname(os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else "config.yaml")))
    else:
        for d in discover():
            print(d)
