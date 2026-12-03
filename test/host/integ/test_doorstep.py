"""Doorstep voice routes of the vision service, offline (speech/camera faked)."""
import json, os, sys, threading, time, urllib.request, urllib.error
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "../../../services/vision-service"))
os.environ["ALTHEON_VISION_TOKEN"] = "t0k"
import vision_service as vs, doorstep as ds
from http.server import ThreadingHTTPServer

ok = fail = 0
def check(c, what):
    global ok, fail
    if c: ok += 1
    else: fail += 1; print("FAIL", what)

# pure helpers
w = ds.wav_from_pcm16(b"\0\0" * 16000)
check(abs(ds.wav_seconds(w) - 1.0) < 1e-6, "wav length")
check(len(ds.resample_24k_to_16k(b"\1\0" * 2400)) // 2 == 1600, "24k->16k")
body, ct = ds.multipart({"model": "m"}, {"file": ("a.wav", b"RIFF", "audio/wav")})
check(b'name="model"' in body and b"RIFF" in body and ct.startswith("multipart/form-data; boundary="), "multipart")
cs = ds.ClipStore(ttl=0.2); n = cs.put(b"x")
check(len(n) == 32 and cs.get(n) == b"x", "clip store"); time.sleep(0.3); check(cs.get(n) is None, "clip expiry")
vw = ds.VisitorWatch(90)
check(vw.should_fire("d", 1000) and not vw.should_fire("d", 1050) and vw.should_fire("d", 1100), "visitor hold-off")

# service routes with faked speech/camera
cfg = {"port": 0, "doorstep": {"public_url": "http://x"}}
cams = [{"id": "cam_door", "entrance": True}]
d = ds.Doorstep(cfg, cams)
played = []
d.speech = lambda text, lang="en": ds.wav_from_pcm16(b"\0\0" * 8000)
d.play = lambda cam, wav: (played.append(cam), ds.wav_seconds(wav))[1]
d.record = lambda cam, s: ds.wav_from_pcm16(b"\0\0" * 1600)
d.transcribe = lambda wav, lang="en": "I have a parcel for Marco"
bus = vs.EventBus()
class W: cam = cams[0]
vs.Handler.bus, vs.Handler.workers, vs.Handler.doorstep = bus, {"cam_door": W()}, d
srv = ThreadingHTTPServer(("127.0.0.1", 0), vs.Handler); port = srv.server_address[1]
threading.Thread(target=srv.serve_forever, daemon=True).start()

def call(path, obj=None, tok="t0k"):
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=None if obj is None else json.dumps(obj).encode(),
                                 headers={"Authorization": f"Bearer {tok}"} if tok else {})
    try:
        with urllib.request.urlopen(req, timeout=10) as r: return r.status, r.read()
    except urllib.error.HTTPError as e: return e.code, e.read()

st, b = call("/camera/say", {"camera": "cam_door", "text": "Hello", "lang": "it"})
check(st == 200 and json.loads(b)["seconds"] == 0.5 and played == ["cam_door"], "say")
st, _ = call("/camera/say", {"camera": "nope", "text": "x"}); check(st == 400, "unknown camera")
st, _ = call("/camera/say", {"camera": "cam_door", "text": "x"}, tok="bad"); check(st == 401, "auth")
st, b = call("/camera/converse", {"camera": "cam_door", "text": "Who are you?", "listen_s": 3})
check(st == 200 and json.loads(b)["heard"] == "I have a parcel for Marco", "converse")
st, b = call("/doorbell", {}); check(st == 200 and json.loads(b)["camera"] == "cam_door", "doorbell")
ev = bus.drain(); check(any(e.get("type") == "doorbell" and e["camera_id"] == "cam_door" for e in ev), "doorbell event")
name = d.clips.put(b"RIFFdata")
st, b = call(f"/clip/{name}.wav", tok=None); check(st == 200 and b == b"RIFFdata", "clip served without token")
st, _ = call("/clip/" + "0" * 32 + ".wav", tok=None); check(st == 404, "unknown clip")
srv.shutdown()
print(f"doorstep: {ok} passed, {fail} failed"); sys.exit(1 if fail else 0)
