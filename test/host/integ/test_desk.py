"""Altheon for Windows / phone app: the desk agent and its routes, offline."""
import json, os, sys, threading, time, urllib.request, urllib.error, tempfile
from datetime import datetime
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "../../../services/vision-service"))
os.environ["ALTHEON_VISION_TOKEN"] = "t0k"
for k in ("OPENAI_API_KEY", "GROQ_API_KEY", "GEMINI_API_KEY", "ELEVENLABS_API_KEY", "HA_TOKEN", "ALTHEON_BRAIN"): os.environ.pop(k, None)
import vision_service as vs, doorstep as ds, stage, desk_agent as da
from http.server import ThreadingHTTPServer

ok = fail = 0
def check(c, what):
    global ok, fail
    if c: ok += 1
    else: fail += 1; print("FAIL", what)

# pure helpers
check(da.take_emotion("[laugh] Ciao") == ("laugh", "Ciao") and da.take_emotion("[sarcastic] sure")[0] == "smirk", "emotion tags")
check(da.mood_of("sono triste oggi") == "down" and da.mood_of("ahahah") == "joking" and da.mood_of("ok") == "neutral", "mood")
now = datetime(2026, 12, 5, 10, 0)                                   # a Saturday
check(da.Daily.next_time(now, "7:30", 0).day == 6, "alarm 7:30 is tomorrow")
check(da.Daily.next_time(now, "7:30", da.Daily.days_mask("weekdays")).weekday() == 0, "weekday alarm skips Sunday")
check(da.Daily.next_time(now, "3pm", 0).hour == 15 and da.Daily.next_time(now, "25:00", 0) is None, "time parsing")
p = json.load(open(os.path.join(HERE, "../../../services/vision-service/personas.json"), encoding="utf-8"))
check(set(p["characters"]) == set(da.WHO) and all(len(c["prompt"]) > 200 for c in p["characters"].values()), "six characters from the firmware")

d = tempfile.mkdtemp()
dsp = ds.Doorstep({"doorstep": {"public_url": "http://pc:8099"}}, [])
said = []
dsp.speech = lambda t, lang="en", voice=None, strict=False, **k: (said.append((t, voice)), ds.wav_from_pcm16(b"\0\0" * 1600))[1]
dsp.transcribe = lambda a, lang="en", mime="audio/wav": "Buddy, che ore sono?"
vs.Handler.bus, vs.Handler.workers, vs.Handler.doorstep, vs.Handler.cameras = vs.EventBus(), {}, dsp, []
vs.Handler.stage_bus, vs.Handler.stage_key = stage.StageBus(), stage.stage_key(d)
vs.Handler.desk_settings = os.path.join(d, "altheon_settings.json")
agent = da.DeskAgent(vs.Handler, {"desk": {"language": "it"}}, d)
vs.Handler.desk = agent
vs.Handler.phone_link = "https://pc.tail.ts.net/stage?k=x&desk=1&phone=1"
check(agent.voice_for("altheon") and agent.voice_for("faye") and agent.voice_for("faye") != agent.voice_for("buddy"), "each character has a voice")

replies = []
def fake_complete(msgs, tools=None, max_tokens=400):
    sysp = msgs[0]["content"]
    if tools and not any(m["role"] == "tool" for m in msgs) and "timer" in msgs[-1]["content"]:
        return {"content": None, "tool_calls": [{"id": "c1", "function": {"name": "timer_alarm_reminder", "arguments": json.dumps({"action": "set", "kind": "timer", "label": "pasta", "in_minutes": 9})}}]}
    if tools and not any(m["role"] == "tool" for m in msgs) and "Buddy" in msgs[-1]["content"] and "agree" in msgs[-1]["content"]:
        return {"content": None, "tool_calls": [{"id": "c2", "function": {"name": "ask_character", "arguments": json.dumps({"character": "Buddy", "question": "do you agree?"})}}]}
    if "Roundtable" in sysp:
        return {"content": "[sarcastic] Of course I agree, for once."}
    return {"content": "[laugh] Fatto!"}
agent.complete = fake_complete

srv = ThreadingHTTPServer(("127.0.0.1", 0), vs.Handler); port = srv.server_address[1]
threading.Thread(target=srv.serve_forever, daemon=True).start()
B = f"http://127.0.0.1:{port}"; k = vs.Handler.stage_key
def req(path, data=None, headers=None, method=None):
    try:
        with urllib.request.urlopen(urllib.request.Request(B + path, data=data, headers=headers or {}, method=method), timeout=10) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e: return e.code, e.read()

sub = vs.Handler.stage_bus.subscribe()
def events(wait=3.0):
    out, t = [], time.time()
    while time.time() - t < wait:
        try: out.append(sub.get(timeout=0.2))
        except Exception: pass
    return out

st, body = req("/desk/setup"); check(st == 200 and b"OpenAI" in body and b"<svg" in body or b"Tailscale" in body, "setup page from this PC (with phone link)")
check(req("/desk/setup", headers={"X-Forwarded-For": "8.8.8.8"})[0] == 404, "setup refused through a relay (phone/tailnet)")
st, _ = req("/desk/setup", data=b"OPENAI_API_KEY=sk-abc&owner_name=Yari&language=it&character=faye", method="POST")
s = json.load(open(vs.Handler.desk_settings))
check(s["OPENAI_API_KEY"] == "sk-abc" and os.environ.get("OPENAI_API_KEY") == "sk-abc" and agent.who == "faye" and agent.owner == "Yari", "keys saved on the PC")
if os.name != "nt": check(oct(os.stat(vs.Handler.desk_settings).st_mode)[-3:] == "600", "settings readable only by the user")
req("/desk/setup", data=b"owner_name=Yari", method="POST")
check(json.load(open(vs.Handler.desk_settings))["OPENAI_API_KEY"] == "sk-abc", "empty key field keeps the saved key")

check(req(f"/stage/type", data=b'{"text":"x"}', method="POST")[0] == 403, "typing needs the stage key")
req(f"/stage/type?k={k}", data=json.dumps({"text": "ciao Faye"}).encode(), method="POST")
ev = events()
check(any(e["type"] == "heard" for e in ev) and any(e["type"] == "say" and e["persona"] == "faye" and e["emotion"] == "laugh" and e.get("audio") for e in ev), "typed text: Faye answers with face and voice")
req(f"/stage/type?k={k}", data=json.dumps({"text": "metti un timer per la pasta"}).encode(), method="POST")
events(2.5)
check(any(x["label"] == "pasta" and x["kind"] == "timer" for x in agent.daily.dues), "timer set by voice")
req(f"/stage/type?k={k}", data=json.dumps({"text": "Buddy, do you agree?"}).encode(), method="POST")
ev = events(4)
check(any(e["type"] == "say" and e["persona"] == "buddy" and e.get("duet") == {"host": "faye", "guest": "buddy"} for e in ev), "Buddy joins face to face")

# switching: the new one comes in, the old one jokes in its own voice and leaves
agent.who = "buddy"; agent.mood = "neutral"; said.clear()
req(f"/stage/type?k={k}", data=json.dumps({"text": "Faye, tell me something"}).encode(), method="POST")
ev = events(5)
quip = [e for e in ev if e["type"] == "say" and e["persona"] == "buddy"]
check(quip and quip[0].get("duet") == {"host": "buddy", "guest": "faye"}, "old character jokes, both on screen")
check(any(e["type"] == "duet_exit" and e["leaving"] == "buddy" and e["next"] == "faye" for e in ev), "old character leaves")
check(any(e["type"] == "say" and e["persona"] == "faye" and not e.get("duet") for e in ev) and agent.who == "faye", "new character answers alone")
req("/desk/setup", data=b"handoff=plain", method="POST"); agent.who = "buddy"
req(f"/stage/type?k={k}", data=json.dumps({"text": "Faye, again"}).encode(), method="POST")
ev = events(3)
check(not any(e["type"] == "duet_exit" for e in ev) and any(e["type"] == "persona" and e["persona"] == "faye" for e in ev), "'just switch' option")
req("/desk/setup", data=b"handoff=joke", method="POST")

# hands-free: only when a name is said (or a follow-up)
heard = []
orig = agent.handle; agent.handle = lambda t, silent_user=False: heard.append(t)
agent.last_talk = 0
agent.on_heard("the dishwasher is noisy", "desk-auto"); agent.on_heard("Maya, are you there?", "desk-auto")
agent.last_talk = time.time(); agent.on_heard("and tomorrow?", "desk-auto"); agent.on_heard("Alteon what time is it", "desk-auto")
time.sleep(0.5)
check(heard == ["Maya, are you there?", "Alteon what time is it"], "hands-free answers only when a character is called (no follow-ups)")
check([da.called_name(t) for t in ("Alteon, ciao", "hey Fay", "Maia dimmi", "Kassie?", "the bobcat")] == ["altheon", "faye", "maya", "cassie", None], "names understood even when misspelled")
req(f"/stage/hear?k={k}&auto=1", data=b"RIFF", headers={"Content-Type": "audio/webm"}, method="POST"); time.sleep(0.5)
check("Buddy, che ore sono?" in heard, "microphone audio reaches the agent")
agent.handle = orig

# webcam
check(agent.t_look_webcam()["error"], "no webcam picture yet")
req(f"/stage/see?k={k}", data=b"\xff\xd8\xff\xe0fakejpeg", headers={"Content-Type": "image/jpeg"}, method="POST")
check(agent.eye and time.time() - agent.eye_at < 5, "webcam picture kept")
req(f"/stage/see?k={k}", data=b"notajpeg", method="POST")
check(agent.eye.startswith(b"\xff\xd8"), "non-pictures ignored")

# phone app
st, m = req(f"/stage/manifest.json?k={k}"); m = json.loads(m)
check(st == 200 and m["display"] == "standalone" and "desk=1" in m["start_url"] and m["icons"], "installable phone app")
check(req(f"/stage/icon.png?k={k}")[0] == 200 and req("/stage/manifest.json")[0] == 403, "icon served; manifest needs the key")
st, page = req(f"/stage?k={k}&desk=1&phone=1")
check(b"apple-mobile-web-app-capable" in page and b"deskbar" in page and b"PHONE" in page, "page has phone + PC modes")

check(agent.t_home_control("light.kitchen", "on").get("error") is not None, "no Home Assistant: clear error")
agent.ha_url, agent.ha_token = "http://ha", "t"
agent._ha = lambda path, body=None: [] if body is None else {}
check("never unlocked" in agent.t_home_control("lock.front", "unlock")["error"], "doors never unlocked by voice")

# language follows the user; voices follow the language unless picked on the setup page
check(da.detect_lang("what is the weather like today?") == "en" and da.detect_lang("che tempo fa oggi?") == "it", "typed language guessed")
agent.reply_lang = None; agent.on_heard.__func__  # noqa
agent.lesson = None
orig_handle = agent.handle; agent.handle = lambda t, silent_user=False: None
agent.on_heard("Faye, what time is it?", "stage", "en")
check(agent.reply_lang == "en" and "answer in English" in agent.system_prompt(), "answers in the language just spoken")
en_voice = agent.voice_for("faye"); agent.reply_lang = "it"; it_voice = agent.voice_for("faye")
check(en_voice != it_voice, "Faye's voice follows the language (like the panel)")
req("/desk/setup", data=b"voice_maya=I4sNkypeJT2BEJ9vU2QH", method="POST")
check(agent.voice_for("maya") == "I4sNkypeJT2BEJ9vU2QH", "voice picked on the setup page")
req("/desk/setup", data=b"voice_faye=auto", method="POST")
check(agent.voice_for("faye") == it_voice, "back to automatic voice")
agent.handle = orig_handle
req("/desk/setup", data=b"this_ip=192.168.1.23&tv_ip=192.168.1.40", method="POST")
check(dsp.public == "http://192.168.1.23:8099" and agent.tv_ip == "192.168.1.40", "Chromebook address and TV Cube saved")
import stage as _st
_st.open_adb = lambda dev, url: {"ok": True, "dev": dev, "url": url}
r = agent.t_projector("show")
check(r.get("dev") == "192.168.1.40" and r["url"].startswith("http://192.168.1.23:8099/stage"), "'show yourself on the TV Cube' uses the saved TV and this computer's address")
dsp.speech_error = ""
check(ds.lang_code("english") == "en" and ds.lang_code("ita") == "it" and ds.el_reason(401, "") .startswith("ElevenLabs refuses"), "language names and voice errors")

# live faces (Simli): portraits -> avatars, token only for ready faces, key never sent to the page
import simli, stage as _stg
os.environ["SIMLI_API_KEY"] = "sk-simli"
vs.Handler.simli = simli.FaceBuilder(_stg.MEDIA, vs.Handler.desk_settings, da.WHO)
calls = []
def fake_req(method, path, body=None, headers=None, timeout=60):
    calls.append((method, path))
    if path == "/faces/trinity/preprocess": return 200, {"target-ratio": "0.75"}, b"PNG"
    if path.startswith("/faces/trinity?face_name="): return 200, {}, json.dumps({"face_id": "f-" + path.split("_")[-1]}).encode()
    if path.startswith("/faces/trinity/generation_status"): return 200, {}, b'{"status":"completed"}'
    if path == "/compose/token": return 200, {}, json.dumps({"session_token": "tok-" + json.loads(body)["faceId"]}).encode()
    raise AssertionError(path)
simli._req = fake_req
_sleep = simli.time.sleep; simli.time.sleep = lambda s: None
vs.Handler.simli._run()
simli.time.sleep = _sleep
check(set(vs.Handler.simli.ready_faces()) == set(da.WHO) and sum(1 for c in calls if c[1].startswith("/faces/trinity?")) == 6, "six avatars built from the portraits")
st, faces = req(f"/stage/simli-faces?k={k}"); faces = json.loads(faces)
check(faces.get("faye") is True and "f-faye" not in json.dumps(faces), "page learns which faces are ready (no ids, no key)")
st, tok = req(f"/stage/simli?k={k}&persona=faye", data=b"", method="POST")
check(st == 200 and json.loads(tok)["session_token"] == "tok-f-faye", "session token for Faye's live face")
check(req(f"/stage/simli?persona=faye", data=b"", method="POST")[0] == 403, "token needs the stage key")
time.sleep(2.1)
check(req(f"/stage/simli?k={k}&persona=nobody", data=b"", method="POST")[0] == 404, "unknown character: no token")
st, page = req("/desk/setup"); check(b"Live faces (Simli)" in page and b"ready" in page and b"sk-simli" not in page, "setup shows avatar status, never the key")
os.environ.pop("SIMLI_API_KEY")

# brain: Groq (free) first, model picked from what the account has, gpt-oss thinks "low"
import brain, io, urllib.error
for k in ("OPENAI_API_KEY",): os.environ.pop(k, None)
os.environ["GROQ_API_KEY"] = "gsk"; os.environ["OPENAI_API_KEY"] = "sk"
check(brain.provider() == "groq", "Groq preferred when its key is set")
os.environ["ALTHEON_BRAIN"] = "openai"; check(brain.provider() == "openai", "choice of brain respected"); os.environ["ALTHEON_BRAIN"] = "auto"
seen = []
def fake_http(url, body=None, key="", timeout=60):
    seen.append((url, body))
    if url.endswith("/models"):
        return {"data": [{"id": "whisper-large-v3"}, {"id": "llama-3.3-70b-versatile"}, {"id": "openai/gpt-oss-120b"}, {"id": "meta-llama/llama-4-scout-17b-16e-instruct"}]}
    if len([x for x in seen if x[0].endswith("/chat/completions")]) == 1:
        raise urllib.error.HTTPError(url, 429, "busy", {"retry-after": "0.05"}, io.BytesIO(b'{"error":{"code":"rate_limit_exceeded"}}'))
    return {"choices": [{"message": {"content": "ciao", "reasoning": "hmm"}}]}
brain._http, brain._cache = fake_http, {}
m = brain.chat([{"role": "user", "content": "x"}], max_tokens=300)
last = [b for u, b in seen if u.endswith("/chat/completions")][-1]
check(m == {"content": "ciao"} and last["model"] == "openai/gpt-oss-120b" and last["reasoning_effort"] == "low" and last["max_tokens"] >= 1500, "Groq gpt-oss chat, retried after 'busy'")
check(brain.model_for("groq", vision=True).startswith("meta-llama/llama-4"), "Groq vision model for the webcam")
e = urllib.error.HTTPError("u", 429, "x", {}, io.BytesIO(json.dumps({"error": {"message": "Rate limit reached for model on tokens per day (TPD): Limit 200000, Used 199000"}}).encode()))
check("limite gratuito di Groq" in da.explain_error(e, "it") and "200000" in da.explain_error(
    urllib.error.HTTPError("u", 429, "x", {}, io.BytesIO(json.dumps({"error": {"message": "on tokens per day (TPD): Limit 200000"}}).encode())), "en"), "free-limit message names Groq")
os.environ.pop("GROQ_API_KEY"); os.environ.pop("OPENAI_API_KEY")
check(brain.provider() is None and "Groq" in da.explain_error(RuntimeError("no AI key: x"), "en"), "no key: tells where to get one")

# Altheon's own voice only: no stand-in voice, no OpenAI, and a clear reason
import doorstep as dsm
calls = []
def fake_tts(url, body, hdr, timeout=60):
    calls.append(url)
    raise urllib.error.HTTPError(url, 401, "x", {}, io.BytesIO(b'{"detail":{"status":"quota_exceeded","message":"You have 128 credits remaining"}}'))
real_http = dsm._http; dsm._http = fake_tts
os.environ["ELEVENLABS_API_KEY"] = "k"; os.environ["OPENAI_API_KEY"] = "k"
d0 = dsm.Doorstep.__new__(dsm.Doorstep); d0.tts, d0.el_voice, d0.oa_voice = "auto", "JItBv0c3SHGKxlTNEGSy", "onyx"
w = d0.speech("hello", "auto", "JItBv0c3SHGKxlTNEGSy", strict=True)
check(w is None and len(calls) == 1 and "JItBv0c3SHGKxlTNEGSy" in calls[0] and d0.speech_error, "Altheon: only his own voice, never a stand-in")
dsm._http = real_http; os.environ.pop("ELEVENLABS_API_KEY"); os.environ.pop("OPENAI_API_KEY")
check(da.OWN_VOICE >= {"altheon", "bob"}, "Altheon and Bob are own-voice characters")

# Faye: Chiara for Italian, a native female voice for every other language
fa = da.DeskAgent.__new__(da.DeskAgent); fa.chars, fa.voices = p["characters"], p["voices"]
fa.voice_choice, fa.reply_lang, fa.lang = {"faye": "someOtherVoice123"}, None, "it"
vf = {l: fa.voice_for("faye", l) for l in ("it", "en", "fr", "ja")}
native = lambda l, v: any(x["id"] == v and x["lang"] == l and x["gender"] == "f" for x in p["voices"])
check(vf["it"] == "Dzlw1nIlAqiOOW6J7qo1" and all(native(l, vf[l]) for l in ("en", "fr", "ja")), "Faye: Chiara in Italian, native voice in other languages")

# Gemini only: every character speaks with a Gemini voice
import voices as vo, base64 as b64
sent = []
def fake_req(url, data=None, headers=None, timeout=60):
    sent.append((url, headers or {}, json.loads(data) if data else None))
    return json.dumps({"steps": [{"content": [{"type": "audio", "mime_type": "audio/wav", "data": b64.b64encode(dsm.wav_from_pcm16(b"\x01\x00" * 2400, 24000)).decode()}]}]}).encode()
real_req = vo._req; vo._req = fake_req
os.environ["GEMINI_API_KEY"] = "g"; os.environ["ELEVENLABS_API_KEY"] = "e"
d1 = dsm.Doorstep.__new__(dsm.Doorstep); d1.tts, d1.el_voice, d1.oa_voice = "auto", "JItBv0c3SHGKxlTNEGSy", "onyx"
w = d1.speech("ciao", "auto", gemini="Charon")
check(w and abs(dsm.wav_seconds(w) - 0.1) < 0.01 and len(sent) == 1 and "interactions" in sent[0][0]
      and sent[0][2]["generation_config"]["speech_config"][0]["voice"] == "Charon" and sent[0][1]["x-goog-api-key"] == "g", "Altheon speaks with a Gemini voice (no ElevenLabs call)")
os.environ.pop("GEMINI_API_KEY"); sent.clear()
check(d1.speech("ciao", "auto", gemini="Charon") is None and not sent and "Gemini key" in d1.speech_error, "no Gemini key: says where to get it")
vo._req = real_req; os.environ.pop("ELEVENLABS_API_KEY")
ga = da.DeskAgent.__new__(da.DeskAgent); ga.gemini_choice = {"faye": "Sulafat", "maya": "nonsense"}
check(ga.gemini_voice("faye") == "Sulafat" and ga.gemini_voice("maya") == "Kore" and ga.gemini_voice("altheon") == "Charon", "Gemini voice per character, picked on the setup page")
pg = da.setup_page({}, "x")
check("gvoice_faye" in pg and "ELEVENLABS_API_KEY" not in pg and "Fish" not in pg, "setup page: Gemini voices only")

ga.gemini_choice = da.gemini_choices({"gvoice_bob": "Puck", "gid_bob": "voice_abc123XYZ", "gid_faye": "bad id"})
check(ga.gemini_voice("bob") == "voice_abc123XYZ" and ga.gemini_voice("faye") == "Aoede", "own Gemini voice ID (voice_...) per character")
check("gid_altheon" in da.setup_page({"gid_altheon": "voice_x1"}, "x"), "setup page: field for your own voice ID")

# Own voices on this computer: the local engine (Pocket TTS stood in for), recordings, setup page
import types, importlib, numpy as np
class FakeT:
    def __init__(s, a): s.a = a
    def detach(s): return s
    def cpu(s): return s
    def numpy(s): return s.a
class FakeTTS:
    sample_rate = 24000
    loaded = []
    @classmethod
    def load_model(cls, language=None):
        cls.loaded.append(language); return cls()
    def get_state_for_audio_prompt(s, p, truncate=False): return {"voice": p}
    def generate_audio(s, st, text): return FakeT(np.zeros(2400, dtype="float32") + 0.1)
sys.modules["pocket_tts"] = types.SimpleNamespace(TTSModel=FakeTTS)
vdir = os.path.join(d, "voices"); os.makedirs(vdir, exist_ok=True)
os.environ["ALTHEON_VOICES"] = vdir; os.environ["ALTHEON_VOICE_PORT"] = "18098"
import local_voice_server as lvs
lvs = importlib.reload(lvs)
from http.server import ThreadingHTTPServer
srv = ThreadingHTTPServer(("127.0.0.1", 18098), lvs.H); threading.Thread(target=srv.serve_forever, daemon=True).start()
vo.LOCAL_URL = "http://127.0.0.1:18098"
check(vo.local_ok(), "own-voice engine answers on this computer")
agent = vs.Handler.desk; agent.voices_dir = vdir; agent.voice_engine = "auto"
check(agent.own_voice("altheon") is None, "no recording yet: no own voice")
wav = dsm.wav_from_pcm16(b"\1\0" * 16000, 16000)
code, out = req("/desk/voice/upload?who=altheon", data=wav, headers={"Content-Type": "audio/wav"}, method="POST")
check(code == 200 and json.loads(out)["ok"] and os.path.isfile(os.path.join(vdir, "altheon.wav")), "recording saved for Altheon")
check(agent.own_voice("altheon") == "altheon", "Altheon now has his own voice")
d2 = dsm.Doorstep.__new__(dsm.Doorstep)
w = d2.speech("Ciao a tutti", "it", local="altheon")
check(w and abs(dsm.wav_seconds(w) - 0.1) < 0.01 and FakeTTS.loaded[-1] == "italian", "own voice speaks Italian with the Italian model, no internet")
d2.speech("Hello there", "en", local="altheon")
check(FakeTTS.loaded[-1] == "english", "own voice switches model with the language spoken")
check(d2.speech("x", "it", local="faye") is None and "record it" in d2.speech_error, "a character with no recording says to record it")
code, out = req("/desk/voice/test?who=altheon&lang=it", method="POST")
check(code == 200 and out[:4] == b"RIFF", "setup page ▶ Try plays the own voice")
agent.voice_engine = "gemini"
check(agent.own_voice("altheon") is None, "'Only Gemini' ignores the recordings")
agent.voice_engine = "auto"
code, out = req("/desk/voice/delete?who=altheon", method="POST")
check(not os.path.exists(os.path.join(vdir, "altheon.wav")), "recording removed")
pg = da.setup_page({}, "x", own={"engine": True, "have": ["bob"]})
check("Record 20 seconds" in pg and "voice_engine" in pg and "✓ recorded" in pg, "setup page: record your own voices")
# Altheon: English recording by default, his Italian one when he speaks Italian
code, out = req("/desk/voice/upload?who=altheon", data=wav, headers={"Content-Type": "audio/wav"}, method="POST")
code, out = req("/desk/voice/upload?who=altheon_it", data=wav, headers={"Content-Type": "audio/wav"}, method="POST")
check(json.loads(out)["ok"] and os.path.isfile(os.path.join(vdir, "altheon_it.wav")), "Italian slot for Altheon saved")
check(lvs.voice_path("altheon", "it").endswith("altheon_it.wav") and lvs.voice_path("altheon", "fr").endswith("altheon.wav")
      and lvs.voice_path("altheon", "en").endswith("altheon.wav"), "Italian uses his Italian recording; other languages his English default")
code, out = req("/desk/voice/upload?who=maya_it", data=wav, headers={"Content-Type": "audio/wav"}, method="POST")
check(code == 400, "language slots only for Altheon and Buddy")
pg = da.setup_page({}, "x", own={"engine": True, "have": ["buddy_de"]})
check(all(f"st_{w}_{l}" in pg for w in ("altheon", "buddy") for l in ("it", "fr", "es", "de")) and "Buddy — Deutsch" in pg, "setup page: Italian, French, Spanish, German slots for Altheon and Buddy")
# voice copying locked (Hugging Face terms not accepted): a clear message, and it retries after the token is saved
_g = FakeTTS.get_state_for_audio_prompt
FakeTTS.get_state_for_audio_prompt = lambda s, p, truncate=False: (_ for _ in ()).throw(ValueError("We could not download the weights for the model with voice cloning"))
lvs._states.clear(); lvs._models.clear(); lvs.SETTINGS = os.path.join(d, "nosuch.json")
d3 = dsm.Doorstep.__new__(dsm.Doorstep)
check(d3.speech("ciao", "it", local="altheon") is None and "huggingface.co" in d3.speech_error and "accept the terms" in d3.speech_error, "locked voice copying: says how to unlock it")
FakeTTS.get_state_for_audio_prompt = _g
json.dump({"HF_TOKEN": "hf_test"}, open(lvs.SETTINGS, "w"))
check(d3.speech("ciao", "it", local="altheon") and os.environ.get("HF_TOKEN") == "hf_test", "after the token is saved it works without restarting")
os.environ.pop("HF_TOKEN", None)
check("HF_TOKEN" in da.setup_page({}, "x", own={"engine": True, "have": []}), "setup page: Hugging Face token field")
srv.shutdown()

# TV Cube voice only; phone video only on request
agent.H.doorstep.public = "http://192.168.1.5:8099"
import stage as stg
_o = stg.open_adb; stg.open_adb = lambda dev, url: {"ok": True, "url": url}
agent.tv_ip = "192.168.1.40"
r = agent.t_projector("show", "192.168.1.40", "adb")
check(r["url"].endswith("&voice=1"), "TV Cube opens voice only (no video)")
r = agent.t_projector("show", "192.168.1.77", "adb"); stg.open_adb = _o
check("voice=1" not in r["url"], "an Android projector shows the character's face")
agent.t_phone_video(True); evs = events(1.0)
check(any(e.get("type") == "video" and e.get("on") is True for e in evs), "'show me your face' turns the video on for the phone")
html = open(os.path.join(os.path.dirname(vs.__file__), "stage", "stage.html")).read()
check("VOICE_ONLY" in html and 'id="swVid"' in html and 'get("voice") === "1"' in html, "stage page: voice-only mode and the phone video button")

# Claude (Anthropic Messages API) and DeepSeek as the brain, with fallback
import brain as br
seen = []
def fake_anth(body, key, timeout=60):
    seen.append(body)
    return {"content": [{"type": "text", "text": "Sto controllando."}, {"type": "tool_use", "id": "tu1", "name": "clock", "input": {"action": "now"}}]}
_oa = br._anthropic; br._anthropic = fake_anth
for k in ("GROQ_API_KEY", "OPENAI_API_KEY", "GEMINI_API_KEY", "DEEPSEEK_API_KEY"): os.environ.pop(k, None)
os.environ["ANTHROPIC_API_KEY"] = "a"; os.environ["ALTHEON_BRAIN"] = "claude"
msgs = [{"role": "system", "content": "You are Altheon."}, {"role": "user", "content": "che ore sono?"},
        {"role": "assistant", "content": None, "tool_calls": [{"id": "c0", "type": "function", "function": {"name": "clock", "arguments": "{}"}}]},
        {"role": "tool", "tool_call_id": "c0", "content": "{\"time\": \"20:45\"}"},
        {"role": "user", "content": [{"type": "text", "text": "guarda"}, {"type": "image_url", "image_url": {"url": "data:image/jpeg;base64,AAAA"}}]}]
m = br.chat(msgs, da.TOOLS[:3])
b = seen[0]
check(b["model"] == "claude-haiku-5-5" and b["system"] == "You are Altheon." and [x["role"] for x in b["messages"]] == ["user", "assistant", "user"]
      and b["messages"][2]["content"][0]["type"] == "tool_result" and b["messages"][2]["content"][2]["type"] == "image"
      and b["tools"][0]["input_schema"]["type"] == "object", "Claude: messages, tools, tool results and pictures translated")
check(m["content"] == "Sto controllando." and m["tool_calls"][0]["function"]["name"] == "clock" and json.loads(m["tool_calls"][0]["function"]["arguments"]) == {"action": "now"}, "Claude's answer and tool calls come back in the usual shape")
os.environ["ALTHEON_BRAIN"] = "claude-sonnet"; seen.clear(); br.chat(msgs[:2])
check(seen[0]["model"] == "claude-sonnet-5-5", "Claude Sonnet when chosen")
def broke(body, key, timeout=60):
    raise urllib.error.HTTPError("u", 400, "x", {}, io.BytesIO(b'{"error":{"type":"invalid_request_error","message":"Your credit balance is too low"}}'))
br._anthropic = broke
calls = []
_oh = br._http; br._http = lambda url, body=None, key="", timeout=60: calls.append((url, body)) or ({"data": []} if url.endswith("/models") else {"choices": [{"message": {"role": "assistant", "content": "ciao"}}]})
os.environ["DEEPSEEK_API_KEY"] = "d"; os.environ["ALTHEON_BRAIN"] = "claude"
m = br.chat(msgs[:2])
check(m["content"] == "ciao" and any("api.deepseek.com/chat/completions" in u for u, _ in calls), "Claude out of credit: DeepSeek answers instead")
check(br.candidates(vision=True) == ["claude"], "DeepSeek isn't asked to look at pictures")
os.environ.pop("ANTHROPIC_API_KEY")
try:
    br.chat(msgs[:2]); ok_err = False
except Exception: ok_err = True
os.environ["ANTHROPIC_API_KEY"] = "a"; br._anthropic = broke; os.environ.pop("DEEPSEEK_API_KEY")
try: br.chat(msgs[:2])
except Exception as e: why = da.explain_error(e, "it")
check("credito" in why and "Claude" in why, "no Claude credit: says so in plain words")
br._anthropic = _oa; br._http = _oh
for k in ("ANTHROPIC_API_KEY", "ALTHEON_BRAIN"): os.environ.pop(k, None)
pg = da.setup_page({}, "x")
check("ANTHROPIC_API_KEY" in pg and "DEEPSEEK_API_KEY" in pg and "claude-sonnet" in pg, "setup page: Claude and DeepSeek")

print(f"desk: {ok} passed, {fail} failed")
sys.exit(1 if fail else 0)
