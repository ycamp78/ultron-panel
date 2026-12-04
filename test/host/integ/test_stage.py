"""The stage (projectors, TVs, tablets), room microphone and lessons, offline."""
import json, os, sys, threading, time, urllib.request, urllib.error, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "../../../services/vision-service"))
os.environ["ALTHEON_VISION_TOKEN"] = "t0k"
import vision_service as vs, doorstep as ds, stage
from http.server import ThreadingHTTPServer

ok = fail = 0
def check(c, what):
    global ok, fail
    if c: ok += 1
    else: fail += 1; print("FAIL", what)

d = tempfile.mkdtemp()
k1 = stage.stage_key(d); check(len(k1) >= 16 and stage.stage_key(d) == k1, "stage key made once and kept")
check(stage.MEDIA_RE.match("faye_laugh.mp4") and stage.MEDIA_RE.match("bob.jpg") and not stage.MEDIA_RE.match("../x.mp4")
      and not stage.MEDIA_RE.match("faye_evil.mp4"), "media names checked")
check(sum(1 for f in os.listdir(stage.MEDIA) if f.endswith(".mp4")) >= 40, "character clips shipped for the stage")
check(stage.open_adb("1.2.3.4; reboot", "http://x").get("error") is not None, "adb refuses a bad address")

dsp = ds.Doorstep({"doorstep": {"public_url": "http://hub:8099"}}, [])
dsp.speech = lambda t, lang="en", voice=None: ds.wav_from_pcm16(b"\0\0" * 16000)
dsp.transcribe = lambda a, lang="en", mime="audio/wav": "why is the sky blue?"
bus = vs.EventBus()
vs.Handler.bus, vs.Handler.workers, vs.Handler.doorstep, vs.Handler.cameras = bus, {}, dsp, []
vs.Handler.stage_bus, vs.Handler.stage_key, vs.Handler.room_mic = stage.StageBus(), k1, "stage"
srv = ThreadingHTTPServer(("127.0.0.1", 0), vs.Handler); port = srv.server_address[1]
threading.Thread(target=srv.serve_forever, daemon=True).start()
B = f"http://127.0.0.1:{port}"
def get(path):
    try:
        with urllib.request.urlopen(B + path, timeout=5) as r: return r.status, r.read()
    except urllib.error.HTTPError as e: return e.code, e.read()
def post(path, obj=None, raw=None, tok="t0k", ctype="application/json"):
    data = raw if raw is not None else json.dumps(obj or {}).encode()
    h = {"Content-Type": ctype}
    if tok: h["Authorization"] = f"Bearer {tok}"
    try:
        with urllib.request.urlopen(urllib.request.Request(B + path, data=data, headers=h), timeout=10) as r: return r.status, json.loads(r.read())
    except urllib.error.HTTPError as e: return e.code, json.loads(e.read())

check(get("/stage")[0] == 403 and get("/stage?k=wrong")[0] == 403, "stage needs its key")
st, page = get(f"/stage?k={k1}"); check(st == 200 and b"EventSource" in page, "stage page served")
st, mp4 = get(f"/stage/media/faye_talk.mp4?k={k1}"); check(st == 200 and len(mp4) > 1000, "clip served")
check(get(f"/stage/media/..%2Fstage.py?k={k1}")[0] == 404, "no path escape")

# a screen connects and receives what the character says
got = []
def listen():
    with urllib.request.urlopen(B + f"/stage/events?k={k1}", timeout=10) as r:
        for line in r:
            if line.startswith(b"data: "):
                got.append(json.loads(line[6:]))
                if len(got) >= 4: return
threading.Thread(target=listen, daemon=True).start(); time.sleep(0.4)
st, r = post("/stage/say", {"persona": "faye", "text": "Ciao a tutti!", "emotion": "laugh", "speak": True, "lang": "it", "listen": True, "listen_s": 5})
check(st == 200 and r["seconds"] == 1.0 and r["screens"] == 1, "say: voice made, one screen")
st, r = post("/stage/push", {"event": {"type": "slide", "title": "Volcanoes", "points": ["Magma"]}}); check(st == 200, "slide pushed")
check(post("/stage/push", {"event": {"type": "evil"}})[0] == 400, "unknown screen events refused")
time.sleep(1.8)
types = [e["type"] for e in got]
check(types[0] == "hello" and "join" in got[0] and "student=1" in got[0]["join"], "hello with the students' join link")
say = next((e for e in got if e["type"] == "say"), {})
check(say.get("persona") == "faye" and say.get("emotion") == "laugh" and "/stage/clip?id=" in say.get("audio", ""), "say reaches the screen with audio")
check("slide" in types and "listen" in types, "slide shown, then the screen is asked to listen")
st, wav = get(say["audio"]); check(st == 200 and wav[:4] == b"RIFF", "voice clip playable by the screen")
check(post("/stage/say", {"text": "x"}, tok="bad")[0] == 401, "only the panel can make it speak")

# a tablet microphone and quiz taps
st, r = post(f"/stage/hear?k={k1}&student=1&lang=en", raw=b"\x1aE" * 3000, tok=None, ctype="audio/webm")
check(st == 200 and r["heard"] == "why is the sky blue?", "student's question transcribed")
st, _ = post(f"/stage/answer?k={k1}", {"q": 0, "choice": 2}, tok=None)
check(post(f"/stage/answer?k=nope", {"q": 0, "choice": 2}, tok=None)[0] == 403, "answers need the key")
ev = bus.drain()
check(any(e["type"] == "utterance" and e["room"] == "student" and "sky" in e["text"] for e in ev), "question goes to the panel")
check(any(e["type"] == "lesson_answer" and e["q"] == 0 and e["choice"] == 2 for e in ev), "quiz answer goes to the panel")
st, r = post("/projector/open", {"method": "browser"}); check(st == 200 and r["stage_link"].endswith(k1), "browser method gives the link")
srv.shutdown()
print(f"stage: {ok} passed, {fail} failed"); sys.exit(1 if fail else 0)
