"""
Altheon for Windows: double-click Altheon.exe.

Starts Altheon on this PC (the characters, voices, webcam, microphone, TV Cube /
projector, lessons) and opens his window. First time: a page asks for the keys.
Closing the window closes Altheon.

Phones: if Tailscale is installed on this PC, Altheon publishes a private https
link on your Tailscale network, so the phone app works at home and away.
"""

import json
import os
import secrets
import shutil
import socket
import subprocess
import sys
import threading
import time
import urllib.request
import webbrowser
import zipfile
from pathlib import Path

APP = "Altheon"
PORT = 8099


def data_dir():
    base = os.environ.get("APPDATA") or str(Path.home() / ".config")
    d = Path(base) / APP
    d.mkdir(parents=True, exist_ok=True)
    return d


def lan_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("192.168.1.1", 9))      # no packet is sent; just picks the Wi-Fi/LAN address
        return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        s.close()


def write_config(d):
    cfg = d / "config.yaml"
    ip = lan_ip()
    text = f"""# Altheon for Windows (rewritten at each start: edit altheon_settings.json via the setup page instead)
port: {PORT}
bind: 0.0.0.0
cameras: []
bluetooth: {{enabled: false}}
doorstep:
  public_url: http://{ip}:{PORT}
stage:
  room_mic: stage
  key_dir: {json.dumps(str(d))}
desk:
  enabled: true
"""
    cfg.write_text(text, encoding="utf-8")
    return cfg


def token(d):
    f = d / "hub_token.txt"
    if not f.exists():
        f.write_text(secrets.token_hex(24))
    return f.read_text().strip()


def ensure_adb(d):
    """adb (for TV Cube / Fire TV / Android projectors): downloaded once from Google."""
    pt = d / "platform-tools"
    os.environ["PATH"] = str(pt) + os.pathsep + os.environ.get("PATH", "")
    if shutil.which("adb") or os.name != "nt":
        return
    try:
        z = d / "platform-tools.zip"
        urllib.request.urlretrieve("https://dl.google.com/android/repository/platform-tools-latest-windows.zip", z)
        with zipfile.ZipFile(z) as f:
            f.extractall(d)
        z.unlink()
        print("[altheon] adb ready")
    except Exception as e:
        print("[altheon] couldn't download adb (TV Cube needs it):", e)


def tailscale_link():
    """https://<pc>.<tailnet>.ts.net when Tailscale is on this PC: the phone link."""
    exe = shutil.which("tailscale") or next((p for p in (r"C:\Program Files\Tailscale\tailscale.exe",
                                                       r"C:\Program Files (x86)\Tailscale\tailscale.exe") if os.path.exists(p)), None)
    if not exe:
        return ""
    try:
        st = json.loads(subprocess.run([exe, "status", "--json"], capture_output=True, text=True, timeout=15).stdout or "{}")
        dns = (st.get("Self") or {}).get("DNSName", "").rstrip(".")
        if not dns:
            return ""
        r = subprocess.run([exe, "serve", "--bg", str(PORT)], capture_output=True, text=True, timeout=30)
        if r.returncode != 0:
            print("[altheon] tailscale serve:", (r.stderr or r.stdout).strip()[:300])
            return ""
        return f"https://{dns}"
    except Exception as e:
        print("[altheon] tailscale:", e)
        return ""


def find_edge():
    for p in (r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
              r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
              shutil.which("msedge") or "", shutil.which("chrome") or "",
              r"C:\Program Files\Google\Chrome\Application\chrome.exe"):
        if p and os.path.exists(p):
            return p
    return None


def wait_port(port, secs=30):
    t = time.time()
    while time.time() - t < secs:
        try:
            socket.create_connection(("127.0.0.1", port), 1).close()
            return True
        except OSError:
            time.sleep(0.3)
    return False


def start_own_voices(d):
    """The own-voice engine (installed with 'bash -s voice'): its own Python, on this computer only."""
    os.environ["ALTHEON_VOICES"] = str(d / "voices")
    (d / "voices").mkdir(exist_ok=True)
    py = d / "voice-venv" / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    srv = Path(__file__).with_name("local_voice_server.py")
    if not py.exists() or not srv.exists() or wait_port(8098, 1):
        return
    log = open(d / "voice.log", "a", encoding="utf-8")
    subprocess.Popen([str(py), str(srv)], stdout=log, stderr=log, env=dict(os.environ),
                     **({"creationflags": 0x08000000} if os.name == "nt" else {"start_new_session": True}))
    print("[altheon] own-voice engine starting")


def main():
    d = data_dir()
    if (getattr(sys, "frozen", False) or sys.stdout is None) and os.environ.get("ALTHEON_SMOKE") != "1":             # the .exe: log to a file next to the settings
        log = open(d / "altheon.log", "a", encoding="utf-8", buffering=1)
        sys.stdout = sys.stderr = log
    if os.environ.get("ALTHEON_SMOKE") == "1" and sys.stdout is None:
        sys.stdout = sys.stderr = open(os.environ.get("ALTHEON_SMOKE_OUT", d / "smoke.txt"), "w", encoding="utf-8")
    print(f"[altheon] starting {time.ctime()}")
    os.environ["ALTHEON_VISION_CONFIG"] = str(write_config(d))
    os.environ["ALTHEON_GALLERY"] = str(d / "gallery.pkl")
    os.environ["ALTHEON_VISION_TOKEN"] = token(d)
    os.environ["ALTHEON_DESK"] = "1"
    threading.Thread(target=ensure_adb, args=(d,), daemon=True).start()
    phone = tailscale_link()
    if phone:
        os.environ["ALTHEON_PHONE_BASE"] = phone
        print("[altheon] phone link via Tailscale:", phone)

    if wait_port(PORT, 1):                     # already running (opened twice): just show the window again
        import stage
        webbrowser.open(f"http://localhost:{PORT}/stage?k={stage.stage_key(str(d))}&desk=1")
        return
    start_own_voices(d)
    import vision_service                      # after the environment is set: it reads it at import
    threading.Thread(target=vision_service.main, daemon=True).start()
    if not wait_port(PORT):
        print("[altheon] the service didn't start (is another Altheon already open?)")
        webbrowser.open(f"http://localhost:{PORT}/desk/setup")
        return

    import desk_agent
    if os.environ.get("ALTHEON_SMOKE") == "1":          # the build checks the packaged app starts and serves its pages
        sys.stdout = sys.stderr = open(os.environ.get("ALTHEON_SMOKE_OUT", d / "smoke.txt"), "a", encoding="utf-8")
        k = vision_service.Handler.stage_key
        try:
            for path in ("/desk/setup", f"/stage?k={k}&desk=1", f"/stage/manifest.json?k={k}",
                         f"/stage/media/altheon_talk.mp4?k={k}", f"/stage/media/faye.jpg?k={k}", f"/stage/icon.png?k={k}"):
                with urllib.request.urlopen(f"http://127.0.0.1:{PORT}{path}", timeout=10) as r:
                    print("[smoke]", path.split("?")[0], r.status, len(r.read()))
            assert vision_service.Handler.desk and len(vision_service.Handler.desk.chars) == 6
            import qrcode.image.svg  # noqa: F401  (the phone QR code)
            print("[smoke] OK")
        except Exception as e:
            print("[smoke] FAILED", repr(e))
        sys.stdout.flush()
        os._exit(0)
    settings = desk_agent.load_settings(d / "altheon_settings.json")
    host = "127.0.0.1" if os.name == "nt" else "localhost"
    page = f"http://{host}:{PORT}/stage?k={vision_service.Handler.stage_key}&desk=1"
    if not any(settings.get(k) for k in ("GROQ_API_KEY", "OPENAI_API_KEY", "GEMINI_API_KEY")):
        page = f"http://{host}:{PORT}/desk/setup"
    edge = find_edge() if os.name == "nt" else None
    if not edge:
        webbrowser.open(page)
        while True:
            time.sleep(3600)
    # its own window and profile (camera/microphone permission is asked once and remembered)
    p = subprocess.Popen([edge, f"--app={page}", f"--user-data-dir={d / 'window'}", "--window-size=1100,820",
                          "--autoplay-policy=no-user-gesture-required", "--no-first-run"])
    p.wait()
    print("[altheon] window closed: bye")
    os._exit(0)


if __name__ == "__main__":
    main()
