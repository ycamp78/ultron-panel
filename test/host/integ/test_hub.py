"""Home hub: cameras, announcements, Bluetooth speakers (offline, faked)."""
import json, os, sys, threading, urllib.request, urllib.error
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "../../../services/vision-service"))
os.environ["ALTHEON_VISION_TOKEN"] = "t0k"
import vision_service as vs, doorstep as ds, hub
from http.server import ThreadingHTTPServer

ok = fail = 0
def check(c, what):
    global ok, fail
    if c: ok += 1
    else: fail += 1; print("FAIL", what)

check(hub.parse_devices("Device AA:BB:CC:DD:EE:01 JBL Flip 5\nnoise\nDevice AA:BB:CC:DD:EE:02 Kitchen\n") ==
      {"AA:BB:CC:DD:EE:01": "JBL Flip 5", "AA:BB:CC:DD:EE:02": "Kitchen"}, "parse devices")
info = "\tPaired: yes\n\tTrusted: yes\n\tConnected: no\n\tIcon: audio-card\n\tUUID: Audio Sink (0000110b-0000-1000-8000-00805f9b34fb)\n"
check(hub.parse_info(info) == {"paired": True, "connected": False, "trusted": True, "audio": True, "icon": "audio-card"}, "parse info")
check(hub.parse_info("\tPaired: no\n\tIcon: phone\n")["audio"] is False, "phone is not a speaker")
cams = [{"id": "cam_door", "go2rtc_stream": "cam_door"}, {"id": "cam_garden", "go2rtc_stream": "g"}, {"id": "cam_hall"}]
check(hub.announce_targets("all", cams) == (["cam_door", "cam_garden"], True), "all = speaking cameras + bluetooth")
check(hub.announce_targets("cameras", cams) == (["cam_door", "cam_garden"], False), "cameras only")
check(hub.announce_targets("bluetooth", cams) == ([], True), "bluetooth only")
check(hub.announce_targets("cam_garden", cams) == (["cam_garden"], False), "one camera")
check(hub.announce_targets("nope", cams) == ([], False), "unknown target")
check(hub.MAC_RE.match("AA:BB:CC:DD:EE:01") and not hub.MAC_RE.match("AA:BB;rm -rf"), "mac check")

d = ds.Doorstep({"doorstep": {"public_url": "http://hub:8099"}}, cams)
d.speech = lambda t, lang="en": ds.wav_from_pcm16(b"\0\0" * 1600)
played = []
d.play = lambda cam, wav: played.append(cam) or 0.1
hub.bt_sinks = lambda: ["bluez_output.AA_BB.1", "bluez_output.CC_DD.1"]
hub.play_on_sinks = lambda wav, sinks: list(sinks)
class FakeBT:
    def devices(self, scan=False): return {"devices": [{"mac": "AA:BB:CC:DD:EE:01", "name": "JBL", "connected": True, "audio": True}], "scanned": scan}
    def connect(self, mac): return {"ok": True} if hub.MAC_RE.match(mac) else {"error": "bad device address"}
    def disconnect(self, mac): return {"ok": True}
vs.Handler.bus, vs.Handler.workers, vs.Handler.doorstep = vs.EventBus(), {}, d
vs.Handler.cameras, vs.Handler.bt = cams, FakeBT()
srv = ThreadingHTTPServer(("127.0.0.1", 0), vs.Handler); port = srv.server_address[1]
threading.Thread(target=srv.serve_forever, daemon=True).start()
def call(path, obj=None):
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=None if obj is None else json.dumps(obj).encode(),
                                 headers={"Authorization": "Bearer t0k"})
    try:
        with urllib.request.urlopen(req, timeout=10) as r: return r.status, json.loads(r.read())
    except urllib.error.HTTPError as e: return e.code, json.loads(e.read())

st, b = call("/cameras"); check(st == 200 and [c["speaker"] for c in b["cameras"]] == [True, True, False], "camera list")
st, b = call("/announce", {"text": "Dinner is ready", "to": "all"})
check(st == 200 and b["played"] == ["cam_door", "cam_garden", "bluez_output.AA_BB.1", "bluez_output.CC_DD.1"], "announce everywhere")
check(b["clip"].startswith("http://hub:8099/clip/") and b["clip"].endswith(".wav"), "clip for smart speakers")
played.clear(); st, b = call("/announce", {"text": "Hi", "to": "bluetooth"}); check(played == [] and len(b["played"]) == 2, "bluetooth only")
st, _ = call("/announce", {"text": ""}); check(st == 400, "empty announce")
st, b = call("/bt/devices?scan=1"); check(st == 200 and b["scanned"] is True and b["devices"][0]["name"] == "JBL", "bt list + scan")
st, b = call("/bt/connect", {"mac": "AA:BB:CC:DD:EE:01"}); check(st == 200 and b["ok"], "bt connect")
st, _ = call("/bt/connect", {"mac": "x; reboot"}); check(st == 400, "bt bad mac")
st, _ = call("/camera/look", {"camera": "all"}); check(st == 404, "look without live cameras")
st, _ = call("/camera/snapshot?camera=cam_door"); check(st == 404, "snapshot without picture")
srv.shutdown()
print(f"hub: {ok} passed, {fail} failed"); sys.exit(1 if fail else 0)
