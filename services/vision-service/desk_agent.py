"""
Altheon for Windows (and any PC): the panel's brain, running on the computer.

The panel firmware does this on the wall screen; here the same characters,
temperaments and voices (personas.json, generated from the firmware) run on a
PC, with the stage page as the face. You talk with the microphone (hold the
button or the space bar, or hands-free) or type. Everything the hub does is
available too: TV Cube / projectors, cameras, lessons.

Needs one AI key (brain.py: Groq free, OpenAI or Gemini) and, for the characters' own
voices, ELEVENLABS_API_KEY. Home Assistant is optional (ha_url + ha_token).
"""

import json
import os
import random
import re
import threading
import time
import urllib.parse
import urllib.request
from datetime import datetime, timedelta
from pathlib import Path

HERE = Path(__file__).resolve().parent
WHO = ["altheon", "buddy", "bob", "faye", "maya", "cassie"]
EMO_TAGS = {"[laugh]": "laugh", "[laughing]": "laugh", "[sad]": "sad", "[concerned]": "worry", "[worried]": "worry",
            "[sarcastic]": "smirk", "[sarcasm]": "smirk", "[surprised]": "surprise", "[smile]": "smile", "[flirty]": "flirt", "[flirt]": "flirt", "[neutral]": ""}
LANG_NAMES = {"en": "English", "it": "Italian", "fr": "French", "es": "Spanish", "de": "German", "el": "Greek",
              "ar": "Arabic", "zh": "Chinese", "ja": "Japanese", "pt": "Portuguese", "ru": "Russian", "ko": "Korean"}


def take_emotion(text):
    """'[laugh] That's good' -> ('laugh', "That's good")."""
    t = (text or "").lstrip()
    for tag, emo in EMO_TAGS.items():
        if t.lower().startswith(tag):
            return emo, t[len(tag):].lstrip()
    if re.search(r"(ha){2,}|ahah|😂|🤣", t, re.I):
        return "laugh", t
    return "", t


STOP = {
    "en": "the and is are you what how my to of it this that i'm can please do with your for".split(),
    "it": "il la che è sono non per una mi ti come cosa ciao della di un ho hai perché questo".split(),
    "es": "el los las que es por una para cómo qué hola tengo estoy pero muy".split(),
    "fr": "le les est je vous que une pour comment quoi bonjour avec mais très".split(),
    "de": "der die das ist und ich nicht ein wie was hallo mit aber sehr".split(),
    "pt": "o os é que não uma para como você olá com mas muito".split(),
}


# the names as speech recognition tends to write them
NAME_RE = re.compile(r"\b(alth?e?i?on|altion|altean|buddy|buddi|budy|bob|bobby|faye|fay|fey|maya|maia|maja|mia|cassie|cassy|kassie|kasi|cassi)\b", re.I)
NAME_FIX = {"alt": "altheon", "bud": "buddy", "bob": "bob", "fa": "faye", "fe": "faye", "ma": "maya", "mi": "maya", "ca": "cassie", "ka": "cassie"}


def called_name(text):
    """The character called in this sentence (altheon, buddy, ...), or None."""
    m = NAME_RE.search(text or "")
    if not m:
        return None
    w = m.group(1).lower()
    for k, v in NAME_FIX.items():
        if w.startswith(k):
            return v
    return None


def detect_lang(text, default=None):
    """A quick guess of the language of a typed message (en/it/es/fr/de/pt), or default."""
    words = re.findall(r"[a-zà-ÿ']+", (text or "").lower())
    if not words:
        return default
    score = {l: sum(w in ws for w in words) for l, ws in STOP.items()}
    best = max(score, key=score.get)
    return best if score[best] > 0 else default


def mood_of(text):
    t = (text or "").lower()
    if re.search(r"scared|worried|anxious|paura|preoccupat|ansia|emergency", t): return "worried"
    if re.search(r"\bsad\b|tired|lonely|triste|stanc|😢|😭", t): return "down"
    if re.search(r"annoyed|angry|fed up|arrabbiat|che palle|😠|😡", t): return "annoyed"
    if re.search(r"(ha){2,}|ahah|lol|😂|🤣", t): return "joking"
    return "neutral"


def explain_error(e, lang="en"):
    """Turn an AI / network failure into one sentence the user can act on."""
    import urllib.error
    try:
        import brain
        who, prov = brain.name(), brain.provider()
    except Exception:
        who, prov = "OpenAI", "openai"
    code, msg, kind = getattr(e, "code", None), "", ""
    if isinstance(e, urllib.error.HTTPError):
        raw = b""
        try:
            raw = e.read() or b"{}"
            err = json.loads(raw)
            err = (err[0] if isinstance(err, list) else err).get("error", {}) or {}
            msg, kind = (err.get("message") or "")[:200], str(err.get("code") or err.get("type") or err.get("status") or "")
        except Exception:
            msg = raw.decode("utf-8", "replace")[:120].strip()
    it = (lang or "").startswith("it")
    T = lambda i, en: i if it else en
    setup = "localhost:8099/desk/setup"
    if "no AI key" in str(e):
        return T(f"Manca la chiave per pensare: apri {setup} e incolla una chiave Claude, Groq (gratis), DeepSeek, OpenAI o Gemini.",
                 f"There's no AI key: open {setup} and paste a Claude, Groq (free), DeepSeek, OpenAI or Gemini key.")
    if code == 402 or re.search(r"credit balance|insufficient balance|insufficient_quota|billing", (kind + msg).lower()):
        return T(f"{who} non ha più credito: ricaricalo sul suo sito, oppure scegli un'altra AI in {setup}.",
                 f"{who} has no credit left: top it up on its website, or choose another AI at {setup}.")
    if code in (400, 401, 403) and re.search(r"api.?key|invalid|unauthori|permission", (kind + msg).lower()) or code == 401:
        return T(f"{who} rifiuta la chiave: è sbagliata o cancellata. Creane una nuova e incollala in {setup}.",
                 f"{who} refuses the key (wrong or deleted). Make a new one and paste it at {setup}.")
    if code == 429:
        m = re.search(r"(requests|tokens) per (min|day)[^:]*: Limit (\d+)", msg)
        limit = ""
        if m:
            per = {"min": ("al minuto", "per minute"), "day": ("al giorno", "per day")}[m.group(2)]
            what = {"requests": ("richieste", "requests"), "tokens": ("token", "tokens")}[m.group(1)]
            limit = T(f" (limite: {m.group(3)} {what[0]} {per[0]})", f" (limit: {m.group(3)} {what[1]} {per[1]})")
        if prov == "openai":
            return T(f"OpenAI dice troppe richieste{limit}: il conto non ha credito. Usa una chiave Groq gratis, oppure aggiungi 5 dollari su platform.openai.com.",
                     f"OpenAI says too many requests{limit}: the account has no credit. Use a free Groq key, or add $5 at platform.openai.com.")
        return T(f"Ho usato tutto il limite gratuito di {who}{limit}. Riprova tra poco, o domani se è il limite del giorno.",
                 f"I've used up the free {who} limit{limit}. Try again shortly, or tomorrow if it's the daily limit.")
    if code:
        return T(f"{who} ha dato errore {code}: {msg}", f"{who} error {code}: {msg}")
    return T("Non riesco a raggiungere internet: controlla la connessione.", "I can't reach the internet: check the connection.")


def http_json(url, body=None, headers=None, timeout=60):
    data = json.dumps(body).encode() if body is not None else None
    h = {"Content-Type": "application/json", "User-Agent": "Altheon/6.6", **(headers or {})}
    req = urllib.request.Request(url, data=data, headers=h, method="POST" if data is not None else "GET")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read() or b"{}")


# ── timers, alarms, reminders, lists, routines (same behaviour as the panel) ──
class Daily:
    def __init__(self, path):
        self.path = Path(path)
        self.lock = threading.Lock()
        self.dues, self.lists, self.routines, self.next_id = [], {}, {}, 1
        try:
            d = json.loads(self.path.read_text())
            self.dues, self.lists, self.routines = d.get("dues", []), d.get("lists", {}), d.get("routines", {})
            self.next_id = 1 + max([x["id"] for x in self.dues] or [0])
        except Exception:
            pass

    def save(self):
        self.path.write_text(json.dumps({"dues": self.dues, "lists": self.lists, "routines": self.routines}, ensure_ascii=False))

    @staticmethod
    def days_mask(s):
        s = (s or "").lower()
        if any(w in s for w in ("every day", "daily", "ogni giorno", "tutti i giorni")): return 127
        if any(w in s for w in ("weekday", "feriali", "lavorativ")): return 0b0111110
        if "weekend" in s: return 0b1000001
        m = 0
        for i, keys in enumerate((("sun", "dom"), ("mon", "lun"), ("tue", "mar"), ("wed", "mer"), ("thu", "gio"), ("fri", "ven"), ("sat", "sab"))):
            if any(k in s for k in keys): m |= 1 << i
        return m

    @staticmethod
    def next_time(now, hhmm, mask):
        m = re.match(r"^\s*(\d{1,2})(?:[:.h](\d{2}))?\s*(am|pm)?", hhmm or "", re.I)
        if not m: return None
        h, mi = int(m.group(1)), int(m.group(2) or 0)
        if m.group(3) and m.group(3).lower() == "pm" and h < 12: h += 12
        if m.group(3) and m.group(3).lower() == "am" and h == 12: h = 0
        if h > 23 or mi > 59: return None
        for add in range(8):
            t = (now + timedelta(days=add)).replace(hour=h, minute=mi, second=0, microsecond=0)
            wd = (t.weekday() + 1) % 7          # Sunday = 0, like the panel
            if t > now and (not mask or mask & (1 << wd)): return t
        return None

    def add(self, kind, when, mask, label):
        with self.lock:
            x = {"id": self.next_id, "kind": kind, "at": when.timestamp(), "days": mask, "label": label or "", "ringing": False, "rings": 0}
            self.next_id += 1
            self.dues.append(x); self.save()
            return x

    def fire(self, now):
        out = []
        with self.lock:
            for x in list(self.dues):
                if x["ringing"] or x["at"] > now.timestamp(): continue
                out.append(dict(x))
                x["ringing"], x["rings"] = x["kind"] != "routine", 0
                if x["days"]:
                    at = datetime.fromtimestamp(x["at"])
                    nt = self.next_time(now, f"{at.hour}:{at.minute:02d}", x["days"])
                    x["at"] = nt.timestamp() if nt else x["at"] + 86400
                if x["kind"] == "routine" and not x["days"]:
                    self.dues.remove(x)
            if out: self.save()
        return out

    def stop(self):
        with self.lock:
            n = 0
            for x in list(self.dues):
                if x["ringing"]:
                    n += 1; x["ringing"] = False
                    if not x["days"]: self.dues.remove(x)
            self.save()
            return n


# characters that only ever speak with their own (the owner's) ElevenLabs voice: never a stand-in
OWN_VOICE = {"altheon", "bob"}


class DeskAgent:
    def __init__(self, handler_cls, cfg, cfg_dir):
        self.H = handler_cls                     # the hub's request handler class (stage bus, doorstep, ...)
        d = cfg.get("desk", {}) or {}
        self.model = d.get("model", "gpt-4o-mini")
        self.lang = d.get("language", "it")
        self.owner = d.get("owner_name", "")
        self.home_city = d.get("home_city", "")
        self.ha_url = (d.get("ha_url") or "").rstrip("/")
        self.ha_token = os.environ.get("HA_TOKEN") or d.get("ha_token", "")
        self.owner_phone = d.get("owner_phone", "")
        self.who = d.get("character", "altheon")
        p = json.loads((HERE / "personas.json").read_text(encoding="utf-8"))
        self.chars, self.voices = p["characters"], p["voices"]
        self.daily = Daily(Path(cfg_dir) / "desk_state.json")
        self.history = []
        self.mood, self.mood_turns = "neutral", 0
        self.duet = None
        self.lesson = None
        self.answers = {}
        self.busy = threading.Lock()
        self.last_talk = 0.0              # when the last exchange ended (hands-free follow-ups)
        self.failed = False
        self.reply_lang = None             # the language the user last spoke (answers follow it)
        self.voice_choice = {}             # voices picked on the setup page
        self.gemini_choice = {}            # Gemini voices picked on the setup page
        self.voice_engine = "auto"         # auto: own recording if there is one, else Gemini; local; gemini
        self.voices_dir = None             # the owner's recordings (<who>.wav)
        self.voice_warned = ""
        self.tv_ip = ""
        self.handoff_jokes = True          # the old character jokes and leaves when you switch
        self.eye, self.eye_at = None, 0.0  # latest picture from the PC's webcam
        self.last_greet = 0.0
        threading.Thread(target=self._ticker, daemon=True).start()

    # ── the PC's webcam (always on while the app is open; the page shows a light) ──
    def on_seen(self, jpeg):
        if jpeg and jpeg[:2] == b"\xff\xd8" and len(jpeg) < 2_000_000:
            self.eye, self.eye_at = jpeg, time.time()

    def on_arrived(self):
        """Someone sat down / came in front of the PC after a quiet while: a short hello."""
        if time.time() - self.last_greet < 1800 or self.busy.locked() or self.lesson is not None:
            return
        self.last_greet = time.time()
        threading.Thread(target=self.handle, args=("(You just saw the user arrive in front of the computer. Greet them in one short sentence; you may glance at what you see.)",), kwargs={"silent_user": True}, daemon=True).start()

    def t_look_webcam(self, question=""):
        if not self.eye or time.time() - self.eye_at > 30:
            return {"error": "the webcam is off or blocked (allow the camera in the app window)"}
        import hub
        return {"seen": hub.describe([("webcam", self.eye)], question or "Describe briefly what you see in front of the computer.")}

    # ── voice and face ────────────────────────────────────────────────────
    def voice_for(self, who, lang=None):
        c = self.chars[who]
        lang = (lang or self.reply_lang or self.lang or "en")[:2]
        by_lang = c.get("voices_by_lang") or {}
        if lang in by_lang: return by_lang[lang]       # e.g. Faye speaks Italian with Chiara
        chosen = (self.voice_choice or {}).get(who)
        if chosen and not by_lang: return chosen       # picked on the setup page
        if c.get("voice"): return c["voice"]
        # any other language: a native voice of that language and the character's gender
        pool = [v["id"] for v in self.voices if v["lang"] == lang and v["gender"] == c["gender"]]
        if not pool: pool = [v["id"] for v in self.voices if v["lang"] == "*" and v["gender"] == c["gender"]]
        if not pool: pool = [v["id"] for v in self.voices if v["lang"] == "en" and v["gender"] == c["gender"]]
        return pool[min(c.get("slot", 0), len(pool) - 1)] if pool else None

    def own_voice(self, who):
        """The owner's recording for this character, when the own-voice engine is chosen."""
        if self.voice_engine == "gemini" or not self.voices_dir:
            return None
        have = any(os.path.isfile(os.path.join(self.voices_dir, f"{who}{s}.wav")) for s in [""] + [f"_{l}" for l in OWN_LANGS])
        return who if have else None

    def gemini_voice(self, who):
        import voices
        names = {n for n, _, _ in voices.GEMINI_VOICES}
        v = (self.gemini_choice or {}).get(who)
        if v and re.match(r"^voice(key)?_[A-Za-z0-9_-]{4,120}$", v):
            return v                                   # the owner's own voice, made in Google AI Studio
        return v if v in names else voices.GEMINI_VOICE.get(who, "Kore")

    def say(self, text, who=None, wait=True):
        who = who or self.who
        emo, text = take_emotion(text)
        if not text: return 0
        ds = self.H.doorstep
        ev = {"type": "say", "persona": who, "text": text, "emotion": emo}
        if self.duet: ev["duet"] = dict(self.duet)
        secs = 0
        if ds:
            own = self.own_voice(who)
            if own:
                lang = self.reply_lang or detect_lang(text) or self.lang
                wav = ds.speech(text, lang, local=own)
            elif self.voice_engine == "local":
                wav = None
                ds.speech_error = f"{who.title()} has no voice yet: record it on the setup page (Your own voices)"
            else:
                wav = ds.speech(text, "auto", gemini=self.gemini_voice(who))
            if wav:
                from doorstep import wav_seconds
                ev["audio"] = f"/stage/clip?id={ds.clips.put(wav)}&k={self.H.stage_key}"
                secs = wav_seconds(wav)
            why = getattr(ds, "speech_error", "")
            if why and why != self.voice_warned:              # say once what's wrong with the voice
                self.voice_warned = why
                self.push({"type": "heard", "text": "⚠ " + why})
        self.H.stage_bus.push(ev)
        print(f"[{who}] {text}")
        if wait: time.sleep((secs or min(20, 1 + len(text) * 0.06)) + 0.4)
        return secs

    def push(self, ev):
        self.H.stage_bus.push(ev)

    # ── the prompt ────────────────────────────────────────────────────────
    def system_prompt(self, who=None, guest_of=None):
        who = who or self.who
        c = self.chars[who]
        hints = {"joking": "They are joking: laugh along or banter back, in your own way.",
                 "down": "They seem down: be gentle and warm; no sarcasm or flirting.",
                 "worried": "They seem worried: calm, clear help; no jokes.",
                 "annoyed": "They seem annoyed: brief and useful; no sarcasm.",
                 "neutral": "Answer naturally."}
        now = datetime.now().strftime("%A %d %B %Y, %H:%M")
        s = (f"{c['prompt']}\n\nYou are running on the user's computer and on the home's screens. Keep replies short and spoken "
             f"(1-3 sentences), no lists or markdown. "
             + (f"The user is speaking {LANG_NAMES.get(self.reply_lang, self.reply_lang)}: answer in {LANG_NAMES.get(self.reply_lang, self.reply_lang)}. "
                if self.reply_lang else f"Answer in the language of the user's last message (default {LANG_NAMES.get(self.lang, 'English')}). ") +
             f"Local time: {now}." + (f" The user's name is {self.owner}." if self.owner else "") +
             "\nFace: when an emotion truly fits, start with ONE silent tag: [laugh], [smile], [surprised], [sad], [concerned], [sarcastic]. "
             "Otherwise none; at most one reply in three.\n" + c.get("temperament", "") +
             f"\nThe user's mood: {self.mood}. {hints.get(self.mood, '')}\n"
             "Other characters live here too (Altheon, Buddy, Bob, Faye, Maya, Cassie): when the user asks one to join in "
             "(\"Buddy, do you agree?\", \"discuss it with Faye\") use ask_character or discuss_with; then react briefly. "
             "Never call emergency services yourself; for an emergency tell the user to call 112 and offer to alert their contacts.")
        if guest_of:
            s += (f"\n\nRoundtable: you are joining a conversation between the user and {self.chars[guest_of]['name']}. "
                  f"Speak as yourself in 1-3 sentences to {self.chars[guest_of]['name']} or the user. Agree or disagree honestly, "
                  "kindly. No tools, no lists.")
        return s

    def complete(self, messages, tools=None, max_tokens=400):
        import brain
        return brain.chat(messages, tools, max_tokens)

    # ── a turn ────────────────────────────────────────────────────────────
    def on_heard(self, text, room="desk", lang=None):
        text = (text or "").strip()
        if not text: return
        lang = lang or detect_lang(text)
        if lang: self.reply_lang = lang
        if room == "desk-auto":
            # hands-free: answer ONLY when a character is called by name; everything else is ignored
            if not called_name(text):
                return
        if self.lesson is not None:
            self.lesson["questions"].append(text); return
        threading.Thread(target=self.handle, args=(text,), daemon=True).start()

    def handle(self, text, silent_user=False):
        with self.busy:
            self.failed = False
            self._handle(text, silent_user)
            # after a failure, hands-free waits for a name again (no loops on background noise)
            self.last_talk = 0.0 if self.failed else time.time()

    def _handle(self, text, silent_user=False):
        if True:
            self.duet = None; self.push({"type": "duet_end"})
            if not silent_user: self.push({"type": "heard", "text": text[:300]})
            m = mood_of(text)
            if m != "neutral": self.mood, self.mood_turns = m, 3
            elif self.mood_turns: self.mood_turns -= 1; self.mood = self.mood if self.mood_turns else "neutral"
            # "Faye, ..." / "switch to Faye": the named character answers
            first = re.match(r"^\s*(?:hey\s+|ciao\s+|ok\s+|ehi\s+)?(\w+)", text, re.I)
            first_who = called_name(first.group(1)) if first else None
            if first_who and first_who != self.who and not re.search(r"agree|d'accordo|ask|chiedi|discuss", text, re.I):
                self.handoff(first_who, text)
            self.history.append({"role": "user", "content": text})
            self.history = self.history[-16:]
            msgs = [{"role": "system", "content": self.system_prompt()}] + self.history
            try:
                for _ in range(6):
                    msg = self.complete(msgs, TOOLS)
                    calls = msg.get("tool_calls") or []
                    if not calls:
                        reply = msg.get("content") or ""
                        self.history.append({"role": "assistant", "content": reply})
                        self.say(reply)
                        return
                    msgs.append({"role": "assistant", "content": msg.get("content"), "tool_calls": calls})
                    for c in calls:
                        try:
                            args = json.loads(c["function"].get("arguments") or "{}")
                            res = getattr(self, "t_" + c["function"]["name"])(**args)
                        except Exception as e:
                            res = {"error": str(e)[:200]}
                        msgs.append({"role": "tool", "tool_call_id": c["id"], "content": json.dumps(res, ensure_ascii=False)[:6000]})
                self.say("[concerned] That took too many steps. Can you say it more simply?")
            except Exception as e:
                self.failed = True
                why = explain_error(e, self.lang)
                print("[desk] turn failed:", why, "|", repr(e)[:300])
                self.push({"type": "heard", "text": "⚠ " + why})
                self.say("[concerned] " + why)

    # ── tools ─────────────────────────────────────────────────────────────
    def t_switch_character(self, character):
        c = character.lower()
        if c not in WHO: return {"error": "unknown character"}
        if c != self.who:
            self.handoff(c)
        return {"now_speaking": self.chars[c]["name"], "note": "the previous character already said goodbye and left; the next reply is in the new voice"}

    def handoff(self, new, said=""):
        """Switching character: the new one comes in, the old one makes one parting joke in their own voice, then leaves."""
        old = self.who
        self.who = new
        quip = ""
        if self.handoff_jokes:
            tone = ("The user seems down or worried: no joke, just one warm, kind goodbye line."
                    if self.mood in ("down", "worried", "annoyed") else
                    f"Make ONE short, playful parting joke in your own style, to the user or teasing {self.chars[new]['name']} kindly.")
            lang = LANG_NAMES.get(self.reply_lang or self.lang, "English")
            try:
                quip = self.complete([{"role": "system", "content": self.chars[old]["prompt"] + "\n\n" + self.chars[old].get("temperament", "")},
                                      {"role": "user", "content": f"The user just switched from you to {self.chars[new]['name']}"
                                       + (f" (they said: \"{said[:200]}\")" if said else "") +
                                       f". {tone} Max 15 words, in {lang}, spoken, no emojis, no tags. Then you leave the screen."}],
                                     max_tokens=80).get("content") or ""
            except Exception as e:
                print("[desk] handoff joke skipped:", e)
            quip = re.sub(r"^\s*\[[a-z]+\]\s*", "", quip).strip().strip('"')
        if quip:
            self.duet = {"host": old, "guest": new}          # both on screen: the old one (left) talks to the new one
            self.say(("[laugh] " if self.mood not in ("down", "worried", "annoyed") else "") + quip, who=old)
            self.push({"type": "duet_exit", "leaving": old, "next": new})
            time.sleep(0.8)
            self.duet = None
        else:
            self.push({"type": "persona", "persona": new})

    def _guest(self, guest, ask):
        recent = "\n".join(f"{m['role']}: {m['content']}" for m in self.history[-8:] if m.get("content"))
        sysp = self.system_prompt(guest, guest_of=self.who)
        said = self.complete([{"role": "system", "content": sysp},
                              {"role": "user", "content": f"The conversation so far:\n{recent}\n{self.chars[self.who]['name']}: {ask}"}], max_tokens=220)["content"] or ""
        self.duet = {"host": self.who, "guest": guest}
        self.say(said, who=guest)
        return said

    def t_ask_character(self, character, question):
        g = character.lower()
        if g not in WHO or g == self.who: return {"error": "name another character"}
        said = self._guest(g, question)
        return {"character": self.chars[g]["name"], "said": said, "note": "already spoken aloud; react briefly"}

    def t_discuss_with(self, character, topic, rounds=2):
        g = character.lower()
        if g not in WHO or g == self.who: return {"error": "name another character"}
        log, ask = [], f"let's discuss this for the user: {topic}. What's your view?"
        for r in range(max(1, min(3, int(rounds)))):
            said = self._guest(g, ask); log.append(f"{self.chars[g]['name']}: {said}")
            if r == rounds - 1: break
            mine = self.complete([{"role": "system", "content": self.system_prompt(self.who, guest_of=g)},
                                  {"role": "user", "content": f"Topic: {topic}\n{self.chars[g]['name']} said: {said}\nAnswer them."}], max_tokens=220)["content"] or ""
            self.say(mine); log.append(f"{self.chars[self.who]['name']}: {mine}")
            ask = f"you replied about '{topic}'; {self.chars[self.who]['name']} answered: {mine}. Your answer?"
        return {"transcript": " | ".join(log), "note": "all spoken aloud; close in one or two sentences"}

    def t_clock(self):
        return {"local_time": datetime.now().strftime("%A %d %B %Y, %H:%M")}

    def t_timer_alarm_reminder(self, action, kind="timer", label="", time=None, in_minutes=None, repeat=None, id=None):
        now = datetime.now()
        if action == "list":
            return [{"id": x["id"], "kind": x["kind"], "label": x["label"], "at": datetime.fromtimestamp(x["at"]).strftime("%a %H:%M")} for x in self.daily.dues]
        if action == "stop": return {"stopped": self.daily.stop()}
        if action == "snooze":
            for x in self.daily.dues:
                if x["ringing"]:
                    x["ringing"] = False; self.daily.add(x["kind"], now + timedelta(minutes=in_minutes or 9), 0, x["label"])
                    return {"snoozed": True}
            return {"snoozed": False}
        if action == "cancel":
            with self.daily.lock:
                for x in list(self.daily.dues):
                    if (id and x["id"] == id) or (label and x["label"].lower() == label.lower() and x["kind"] == kind):
                        self.daily.dues.remove(x); self.daily.save(); return {"cancelled": True}
            return {"cancelled": False}
        mask = Daily.days_mask(repeat)
        when = now + timedelta(minutes=float(in_minutes)) if in_minutes else Daily.next_time(now, time, mask)
        if not when: return {"error": "give a time like 7:30 or in_minutes"}
        x = self.daily.add(kind, when, 0 if in_minutes else mask, label)
        return {"set": True, "id": x["id"], "goes_off": when.strftime("%a %H:%M")}

    def t_lists(self, action, list="shopping", items=None):
        name = {"spesa": "shopping", "groceries": "shopping", "todo": "to-do", "to do": "to-do"}.get((list or "shopping").lower(), (list or "shopping").lower())
        with self.daily.lock:
            l = self.daily.lists.setdefault(name, []) if action == "add" else self.daily.lists.get(name, [])
            if action == "add":
                for i in items or []:
                    if i.strip() and i.strip().lower() not in [x.lower() for x in l]: l.append(i.strip())
            elif action == "remove":
                for i in items or []:
                    for x in list(l) if False else l[:]:
                        if i.lower() in x.lower(): l.remove(x); break
            elif action == "clear":
                l.clear()
            self.daily.save()
            return {"list": name, "items": l}

    def t_routine(self, action, name="", steps="", time=None, repeat=None):
        r = self.daily.routines
        if action == "save": r[name.lower()] = steps; self.daily.save(); return {"saved": True}
        if action == "delete": return {"deleted": r.pop(name.lower(), None) is not None}
        if action == "run":
            return {"do_these_steps_now_with_your_tools": r[name.lower()]} if name.lower() in r else {"error": "no such routine"}
        if action == "schedule":
            when = Daily.next_time(datetime.now(), time, Daily.days_mask(repeat))
            if not when or name.lower() not in r: return {"error": "save it first, and give a time"}
            self.daily.add("routine", when, Daily.days_mask(repeat), name.lower()); return {"scheduled": when.strftime("%a %H:%M")}
        return r

    def _ha(self, path, body=None):
        if not (self.ha_url and self.ha_token): raise RuntimeError("Home Assistant isn't set up (setup page)")
        return http_json(self.ha_url + path, body, {"Authorization": f"Bearer {self.ha_token}"}, timeout=10)

    def t_home_devices(self):
        st = self._ha("/api/states")
        keep = ("light.", "switch.", "climate.", "cover.", "media_player.", "scene.", "script.", "fan.", "lock.", "sensor.")
        return [{"id": s["entity_id"], "name": s["attributes"].get("friendly_name", ""), "state": s["state"]}
                for s in st if s["entity_id"].startswith(keep) and (not s["entity_id"].startswith("sensor.") or "temperature" in s["entity_id"])][:80]

    def t_home_control(self, device, action, value=None):
        if not (self.ha_url and self.ha_token):
            return {"error": "Home Assistant isn't set up yet (add its address and token on the setup page)"}
        ent = device if re.match(r"^[a-z_]+\.[a-z0-9_]+$", device or "") else None
        if not ent:
            for s in self.t_home_devices():
                if device.lower() in s["name"].lower(): ent = s["id"]; break
        if not ent: return {"error": f"no device called {device}"}
        dom = ent.split(".")[0]
        svc, extra = None, {}
        if dom in ("scene", "script") and action in ("activate", "on"): svc = "turn_on"
        elif dom == "cover": svc = {"open": "open_cover", "close": "close_cover", "stop": "stop_cover"}.get(action)
        elif dom == "lock" and action == "lock": svc = "lock"
        elif dom == "media_player":
            svc = {"play": "media_play", "pause": "media_pause", "stop": "media_stop", "next": "media_next_track", "on": "turn_on", "off": "turn_off"}.get(action)
            if action == "volume" and value is not None: svc, extra = "volume_set", {"volume_level": max(0, min(100, value)) / 100}
        elif dom == "climate" and action == "temperature" and value is not None: svc, extra = "set_temperature", {"temperature": value}
        elif dom in ("light", "switch", "fan", "input_boolean", "climate"):
            svc = {"on": "turn_on", "off": "turn_off", "toggle": "toggle"}.get(action)
            if dom == "light" and action == "brightness" and value is not None: svc, extra = "turn_on", {"brightness_pct": max(0, min(100, int(value)))}
        if not svc: return {"error": f"{ent} can't do {action}" + (" (doors are never unlocked by voice)" if dom == "lock" else "")}
        self._ha(f"/api/services/{dom}/{svc}", {"entity_id": ent, **extra})
        return {"done": True, "device": ent}

    def t_weather(self, place=None, days=3):
        place = place or self.home_city or "Rome"
        g = http_json("https://geocoding-api.open-meteo.com/v1/search?" + urllib.parse.urlencode({"name": place, "count": 1}))
        r0 = (g.get("results") or [None])[0]
        if not r0: return {"error": f"couldn't find {place}"}
        q = urllib.parse.urlencode({"latitude": r0["latitude"], "longitude": r0["longitude"], "timezone": "auto",
                                    "current": "temperature_2m,apparent_temperature,weather_code,wind_speed_10m",
                                    "daily": "weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max",
                                    "forecast_days": max(1, min(7, int(days)))})
        return {"place": r0["name"], "note": "WMO weather codes", "forecast": http_json("https://api.open-meteo.com/v1/forecast?" + q)}

    def t_music(self, action="play", query="", where="all"):
        if action == "stop": self.push({"type": "music_stop"}); return {"stopped": True}
        def find(field):
            u = "https://de1.api.radio-browser.info/json/stations/search?" + urllib.parse.urlencode(
                {field: query or "radio", "limit": 3, "hidebroken": "true", "order": "clickcount", "reverse": "true"})
            return http_json(u, timeout=15)
        st = find("name") or find("tag")
        if not st: return {"error": f"no radio station for {query}"}
        url = st[0].get("url_resolved", "")
        if not url.startswith("http"): return {"error": "station has no stream"}
        self.push({"type": "music", "url": url, "name": st[0].get("name", "")})
        return {"playing": st[0].get("name", ""), "on": "this PC and every open screen"}

    def t_projector(self, action="list", device="", method="auto", video=None):
        import stage
        if not device and action in ("show", "stop") and self.tv_ip:
            device = self.tv_ip
        # the saved TV (TV Cube / Fire TV) is voice only; a projector shows the character's face, full size
        if video is None:
            video = not (device and device == self.tv_ip)
        url = f"{self.H.doorstep.public}/stage?k={self.H.stage_key}" + ("" if video else "&voice=1")
        if action == "list": return {"screens": stage.discover(), "stage_link": url}
        if action == "stop":
            stage.close_hdmi()
            if device: stage.close_adb(device)
            return {"ok": True}
        if method == "auto":
            hit = next((d for d in stage.discover() if d["ip"] == device), None) if device else None
            method = hit["best"] if hit else ("adb" if device else "browser")
        r = stage.open_adb(device, url) if method == "adb" else stage.open_cast(device, url) if method == "cast" else {"ok": True, "how": "browser"}
        r["stage_link"] = url
        return r

    def t_phone_video(self, on=True):
        self.push({"type": "video", "on": bool(on)})
        return {"ok": True, "video": bool(on), "note": "only phones change: the TV stays voice only"}

    def t_teach(self, topic, audience="", minutes=6, quiz=True, action="start"):
        if action == "stop": self.lesson = None; return {"stopped": True}
        if self.lesson is not None: return {"error": "a lesson is already running"}
        self.lesson = {"questions": []}
        threading.Thread(target=self._lesson, args=(topic, audience, int(minutes), bool(quiz)), daemon=True).start()
        return {"started": True, "note": "say in one sentence the lesson is starting on the screens; students can join with the link on the screen"}

    def _lesson(self, topic, audience, minutes, quiz):
        try:
            steps = max(3, min(10, minutes // 2))
            sysp = (f"You are {self.chars[self.who]['name']}, a warm, clear, accurate teacher. Topic: {topic}. Students: {audience or 'general'}. "
                    f"Language: {LANG_NAMES.get(self.lang, 'English')}. Return ONLY JSON: {{\"title\":..,\"steps\":[{{\"title\":..,\"points\":[..],\"say\":..}}],"
                    f"\"quiz\":[{{\"question\":..,\"options\":[4],\"answer\":0,\"explain\":..}}],\"wrap\":..}}. {steps} steps, 2-4 short points, 'say' 3-5 sentences "
                    f"with an example. {'3 quiz questions.' if quiz else 'quiz: [].'} Students may be children: age-appropriate, kind.")
            raw = self.complete([{"role": "system", "content": sysp}, {"role": "user", "content": "Write the lesson now."}], max_tokens=3000)["content"]
            plan = json.loads(raw[raw.index("{"):raw.rindex("}") + 1])
            for i, st in enumerate(plan.get("steps", [])):
                if self.lesson is None: return
                self.push({"type": "slide", "title": plan.get("title") if i == 0 else st.get("title", ""), "points": st.get("points", [])[:5]})
                self.say(st.get("say", ""))
                self._questions(plan)
            for n, q in enumerate(plan.get("quiz", [])[:5]):
                if self.lesson is None: return
                self.answers = {}
                self.push({"type": "quiz", "n": n, "question": q["question"], "options": q["options"][:4], "answer": q["answer"]})
                self.say(f"{n + 1}. {q['question']} " + " ".join(f"{'ABCD'[i]}: {o}." for i, o in enumerate(q["options"][:4])))
                time.sleep(15)
                tot, ok = sum(self.answers.values()), self.answers.get(q["answer"], 0)
                right = f"{'ABCD'[q['answer']]}: {q['options'][q['answer']]}"
                self.say(("[laugh] " if tot and ok * 2 >= tot else "") + (f"{ok} of {tot} got it right. " if tot else "") + f"The answer is {right}. {q.get('explain', '')}")
                self._questions(plan)
            self.say(plan.get("wrap", ""))
        except Exception as e:
            print("[desk] lesson failed:", e)
            self.say("[concerned] I couldn't prepare that lesson right now.")
        finally:
            self.lesson = None
            self.push({"type": "lesson_end"})

    def _questions(self, plan):
        while self.lesson and self.lesson["questions"]:
            q = self.lesson["questions"].pop(0)
            a = self.complete([{"role": "system", "content": f"You are {self.chars[self.who]['name']}, teaching '{plan.get('title', '')}'. "
                                "A student asks: answer in 1-3 short, kind, accurate sentences at their level."},
                               {"role": "user", "content": q}], max_tokens=200)["content"]
            self.say(a)

    def on_answer(self, q, choice):
        self.answers[choice] = self.answers.get(choice, 0) + 1

    def t_look_camera(self, camera="all", question=""):
        import hub
        from vision_service import snapshot_jpeg
        ids = [c["id"] for c in self.H.cameras] if camera == "all" else [camera]
        shots = []
        for i in ids:
            w = self.H.workers.get(i); f = w.grab() if w else None
            j = snapshot_jpeg(f) if f is not None else None
            if j: shots.append((i, j))
        return {"seen": hub.describe(shots, question)} if shots else {"error": "no live camera"}

    # ── ringing ───────────────────────────────────────────────────────────
    def _ticker(self):
        while True:
            time.sleep(1)
            now = datetime.now()
            for x in self.daily.fire(now):
                if x["kind"] == "routine":
                    self.on_heard(f"Run my routine \"{x['label']}\" now."); continue
                msg = {"timer": f"Your {x['label']} timer is done.", "alarm": f"It's {now:%H:%M}. {x['label']} Time to get up.",
                       "reminder": f"Reminder: {x['label']}."}[x["kind"]]
                threading.Thread(target=self.say, args=(msg,), daemon=True).start()
            for x in self.daily.dues:
                if x["ringing"] and x["kind"] != "reminder" and int(now.timestamp() - x["at"]) % 30 == 0:
                    x["rings"] += 1
                    if 1 < x["rings"] <= 6:
                        threading.Thread(target=self.say, args=("Still ringing: say stop or snooze.",), daemon=True).start()
                    if x["rings"] > 6: self.daily.stop()


def _tool(name, desc, props, req=()):
    return {"type": "function", "function": {"name": name, "description": desc,
            "parameters": {"type": "object", "properties": props, "required": list(req)}}}

S, N, I, B = {"type": "string"}, {"type": "number"}, {"type": "integer"}, {"type": "boolean"}
CH = {"type": "string", "enum": ["Altheon", "Buddy", "Bob", "Faye", "Maya", "Cassie"]}
TOOLS = [
    _tool("switch_character", "Change who is speaking (the user asks for another character).", {"character": CH}, ["character"]),
    _tool("ask_character", "Bring another character in for one reply in their voice and face (\"Buddy, do you agree?\").", {"character": CH, "question": S}, ["character", "question"]),
    _tool("discuss_with", "A short back-and-forth with another character on a topic, both speaking (rounds 1-3).", {"character": CH, "topic": S, "rounds": I}, ["character", "topic"]),
    _tool("clock", "Current local date and time.", {}),
    _tool("timer_alarm_reminder", "Timers, alarms, reminders. action set (kind timer|alarm|reminder, label, time 'HH:MM' or in_minutes, repeat e.g. 'weekdays'), list, cancel (id or label), stop, snooze.",
          {"action": {"type": "string", "enum": ["set", "list", "cancel", "stop", "snooze"]}, "kind": {"type": "string", "enum": ["timer", "alarm", "reminder"]},
           "label": S, "time": S, "in_minutes": N, "repeat": S, "id": I}, ["action"]),
    _tool("lists", "Shopping list, to-do list or any named list: add/remove items, read, clear.",
          {"action": {"type": "string", "enum": ["add", "remove", "read", "clear"]}, "list": S, "items": {"type": "array", "items": S}}, ["action"]),
    _tool("routine", "Routines like 'good night': save (name + steps), run (then do the steps with your tools), schedule (time, repeat), list, delete.",
          {"action": {"type": "string", "enum": ["save", "run", "schedule", "list", "delete"]}, "name": S, "steps": S, "time": S, "repeat": S}, ["action"]),
    _tool("home_devices", "List the Home Assistant devices with their names and states.", {}),
    _tool("home_control", "Control a Home Assistant device by name or id: lights (on/off/toggle/brightness 0-100), switches, fans, climate (temperature), covers (open/close/stop), scenes/scripts (activate), media (play/pause/stop/next/volume), locks (lock only).",
          {"device": S, "action": S, "value": N}, ["device", "action"]),
    _tool("weather", "Weather now and forecast for a place (default home).", {"place": S, "days": I}),
    _tool("music", "Play internet radio (station name or genre) on this PC and the open screens; action stop.", {"action": {"type": "string", "enum": ["play", "stop"]}, "query": S}),
    _tool("phone_video", "Turn the face video on or off on the phone (the phone is voice only unless the user asks to see you). on = true/false.",
          {"on": {"type": "boolean"}}, ["on"]),
    _tool("projector", "Show yourself on an Android projector, TV Cube, Fire TV, Google Cast device or any browser: list, show (device = IP, method auto|adb|cast|browser), stop. "
          "The saved TV is voice only; a projector shows your face. video = true/false overrides.",
          {"action": {"type": "string", "enum": ["list", "show", "stop"]}, "device": S, "method": S, "video": B}),
    _tool("teach", "Give a lesson with slides, spoken explanations, students' questions and a quiz on every open screen. topic, audience, minutes 2-20, quiz.",
          {"topic": S, "audience": S, "minutes": I, "quiz": B, "action": {"type": "string", "enum": ["start", "stop"]}}),
    _tool("look_webcam", "Look through this computer's webcam (what's in front of the PC, the user's face, an object they hold up).", {"question": S}),
    _tool("look_camera", "Look through the home cameras and say what's there.", {"camera": S, "question": S}),
]


# ── first-run settings (keys stay on this PC, in the user's own folder) ──────
SETTING_KEYS = ("HF_TOKEN", "ANTHROPIC_API_KEY", "GROQ_API_KEY", "DEEPSEEK_API_KEY", "OPENAI_API_KEY", "GEMINI_API_KEY", "ELEVENLABS_API_KEY", "HA_TOKEN", "SIMLI_API_KEY")
SETTING_FIELDS = ("voice_engine", "language", "owner_name", "home_city", "ha_url", "character", "brain", "this_ip", "tv_ip", "handoff") + tuple(f"simli_face_{w}" for w in WHO) + tuple(f"voice_{w}" for w in WHO) + tuple(f"gvoice_{w}" for w in WHO) + tuple(f"gid_{w}" for w in WHO)


def load_settings(path):
    try:
        d = json.loads(Path(path).read_text(encoding="utf-8"))
    except Exception:
        d = {}
    for k in SETTING_KEYS:
        if d.get(k) and not os.environ.get(k):
            os.environ[k] = d[k]
    if d.get("brain"):
        os.environ["ALTHEON_BRAIN"] = d["brain"]
    return d


def save_settings(path, form, agent=None):
    d = load_settings(path)
    for k in SETTING_KEYS + SETTING_FIELDS:
        v = (form.get(k) or "").strip()
        if k.startswith("simli_face_") and v:
            d[k.replace("simli_face_", "simli_state_")] = "manual"      # an avatar id pasted from the Simli dashboard
        if k.startswith("gid_") and (form.get(k) or "") != "" and not v:
            d.pop(k, None)                           # a space clears the own-voice ID
            continue
        if k.startswith("voice_") and v == "auto":
            d.pop(k, None)
            continue
        if v:
            d[k] = v[:300]
            if k in SETTING_KEYS:
                os.environ[k] = d[k]
            if k == "brain":
                os.environ["ALTHEON_BRAIN"] = d[k]
    Path(path).write_text(json.dumps(d), encoding="utf-8")
    try:
        os.chmod(path, 0o600)
    except OSError:
        pass
    if agent:
        agent.lang = d.get("language", agent.lang)
        agent.owner = d.get("owner_name", agent.owner)
        agent.home_city = d.get("home_city", agent.home_city)
        agent.ha_url = d.get("ha_url", agent.ha_url).rstrip("/")
        agent.ha_token = d.get("HA_TOKEN", agent.ha_token)
        if d.get("character", "").lower() in WHO:
            agent.who = d["character"].lower()
        agent.voice_choice = voice_choices(d)
        agent.gemini_choice = gemini_choices(d)
        agent.voice_engine = d.get("voice_engine") if d.get("voice_engine") in ("auto", "local", "gemini") else "auto"
        if public_url(d) and agent.H.doorstep:
            agent.H.doorstep.public = public_url(d)
        agent.tv_ip = d.get("tv_ip", "")
        agent.handoff_jokes = d.get("handoff", "joke") != "plain"
        agent.voice_warned = ""
    return d


def public_url(d):
    """The address TVs/projectors use to reach this computer (a Chromebook's Wi-Fi address, given on the setup page)."""
    ip = (d.get("this_ip") or "").strip()
    return f"http://{ip}:8099" if re.match(r"^(\d{1,3}\.){3}\d{1,3}$", ip) else ""


def gemini_choices(d):
    out = {w: d[f"gvoice_{w}"] for w in WHO if d.get(f"gvoice_{w}")}
    out.update({w: d[f"gid_{w}"] for w in WHO if re.match(r"^voice(key)?_[A-Za-z0-9_-]{4,120}$", d.get(f"gid_{w}") or "")})
    return out


def voice_choices(d):
    return {w: d[f"voice_{w}"] for w in WHO if re.match(r"^[A-Za-z0-9]{10,40}$", d.get(f"voice_{w}") or "")}


def qr_svg(text):
    try:
        import qrcode, qrcode.image.svg, io
        buf = io.BytesIO()
        qrcode.make(text, image_factory=qrcode.image.svg.SvgPathImage, box_size=8, border=2).save(buf)
        return buf.getvalue().decode()
    except Exception:
        return ""


# the extra languages Altheon and Buddy can have their own recording for (the plain one is English, the default)
OWN_LANGS = ("it", "fr", "es", "de")
OWN_LANG_CHARS = ("altheon", "buddy")
OWN_LANG_NAMES = {"": "English (default: used for every language without its own recording)", "it": "Italiano",
                  "fr": "Français", "es": "Español", "de": "Deutsch"}


def setup_page(d, stage_link, phone_link="", simli_status=None, simli_msg="", own=None):
    def has(k):
        return "saved ✓ (leave empty to keep)" if d.get(k) else ""
    opts = "".join(f'<option value="{c}"{" selected" if d.get("character", "altheon") == c else ""}>{c.title()}</option>' for c in WHO)
    langs = "".join(f'<option value="{k}"{" selected" if d.get("language", "it") == k else ""}>{v}</option>' for k, v in LANG_NAMES.items())
    brains = "".join(f'<option value="{k}"{" selected" if d.get("brain", "auto") == k else ""}>{v}</option>' for k, v in
                     (("auto", "Automatic (the first key I have: Claude, Groq, DeepSeek, OpenAI, Gemini)"), ("claude", "Claude Haiku (fast, cheap)"),
                      ("claude-sonnet", "Claude Sonnet (smarter, costs more)"), ("groq", "Groq (free)"), ("deepseek", "DeepSeek"),
                      ("openai", "OpenAI"), ("gemini", "Gemini")))
    voices = []
    try:
        voices = json.loads((HERE / "personas.json").read_text(encoding="utf-8"))["voices"]
    except Exception:
        pass
    def vrow(w):
        cur = d.get(f"voice_{w}", "auto")
        o = f'<option value="auto">Automatic</option>' + "".join(
            f'<option value="{v["id"]}"{" selected" if cur == v["id"] else ""}>{v["name"]} ({"any language" if v["lang"] == "*" else v["lang"]}, {"man" if v["gender"] == "m" else "woman"})</option>' for v in voices)
        return f'<label>{w.title()}</label><select name=voice_{w}>{o}</select>'
    import voices as _gv
    def vrow(w):
        cur = d.get(f"gvoice_{w}") or _gv.GEMINI_VOICE.get(w)
        o = "".join(f'<option value="{n}"{" selected" if cur == n else ""}>{n} ({style}, {"man" if g == "m" else "woman"})</option>' for n, style, g in _gv.GEMINI_VOICES)
        own = d.get(f"gid_{w}", "")
        return (f'<label>{w.title()}</label><select name=gvoice_{w}>{o}</select>'
                f'<input name=gid_{w} value="{own.replace(chr(34), "").replace("<", "")}" placeholder="or your own voice: paste its ID (voice_...)" style="margin-top:6px">')
    voice_rows = "".join(vrow(w) for w in WHO)
    own = own or {"engine": False, "have": []}
    eng = d.get("voice_engine") or "auto"
    eopts = "".join(f'<option value="{v}"{" selected" if eng == v else ""}>{t}</option>' for v, t in (
        ("auto", "My own voices when recorded, otherwise Gemini"),
        ("local", "Only my own voices (nothing leaves this computer)"),
        ("gemini", "Only Google Gemini voices")))
    def orow(w, label=""):
        ok = w in own["have"]
        return (f'<div class=own><b>{label or w.title()}</b> <small id=st_{w}>{"✓ recorded" if ok else "no recording yet"}</small><br>'
                f'<button type=button onclick="rec(\'{w}\',this)">● Record 20 seconds</button> '
                f'<label class=up>or upload a file <input type=file accept="audio/*" onchange="upVoice(\'{w}\',this.files[0])"></label> '
                f'<button type=button onclick="tryVoice(\'{w}\')">▶ Try</button> '
                f'<button type=button onclick="delVoice(\'{w}\')">✕</button></div>')
    status = ("✓ The own-voice engine is running on this computer." if own["engine"] else
              "⚠ The own-voice engine isn't installed yet. In the Terminal run the update line with <b>-s voice</b> at the end (see the guide), then restart Altheon.")
    own_html = f"""<h2>Your own voices (on this computer, no internet)</h2>
<p><small>{status}<br>Record 10–30 seconds of clear speech for each character, in a quiet room, close to the microphone: read anything, with the tone you want for that character.
Use only your own voice or the voice of someone who agrees. They speak Italian, English, Spanish, French, German, Portuguese and Dutch.</small></p>
<label>Hugging Face token (needed once, to unlock voice copying)</label><input name=HF_TOKEN type=password placeholder="{has('HF_TOKEN')}">
<small>1) Make a free account on huggingface.co. 2) Open huggingface.co/kyutai/pocket-tts and accept the terms. 3) Settings → Access Tokens → Create new token → type "Read" → copy it here and Save.</small>
<label>Which voices</label><select name=voice_engine>{eopts}</select>
{"".join("".join(orow(w + (f"_{l}" if l else ""), f"{w.title()} — {OWN_LANG_NAMES[l]}") for l in ("",) + OWN_LANGS)
          if w in OWN_LANG_CHARS else orow(w) for w in WHO)}
<script>
let recBusy=false;
async function sendVoice(w,blob){{const s=document.getElementById('st_'+w);s.textContent=' saving…';
 try{{const r=await fetch('/desk/voice/upload?who='+w,{{method:'POST',headers:{{'Content-Type':blob.type||'audio/wav'}},body:blob}});const j=await r.json();
 s.textContent=j.ok?' ✓ recorded':' ⚠ '+(j.error||'failed')}}catch(e){{s.textContent=' ⚠ '+e}}}}
function upVoice(w,f){{if(f)sendVoice(w,f)}}
function wavOf(chunks,rate){{let n=chunks.reduce((a,c)=>a+c.length,0),b=new DataView(new ArrayBuffer(44+n*2)),o=44;
 const t=(p,x)=>{{for(let i=0;i<x.length;i++)b.setUint8(p+i,x.charCodeAt(i))}};
 t(0,'RIFF');b.setUint32(4,36+n*2,true);t(8,'WAVE');t(12,'fmt ');b.setUint32(16,16,true);b.setUint16(20,1,true);b.setUint16(22,1,true);
 b.setUint32(24,rate,true);b.setUint32(28,rate*2,true);b.setUint16(32,2,true);b.setUint16(34,16,true);t(36,'data');b.setUint32(40,n*2,true);
 for(const c of chunks)for(let i=0;i<c.length;i++){{const v=Math.max(-1,Math.min(1,c[i]));b.setInt16(o,v*32767,true);o+=2}}
 return new Blob([b],{{type:'audio/wav'}})}}
async function rec(w,btn){{if(recBusy)return;recBusy=true;const s=document.getElementById('st_'+w);
 try{{const st=await navigator.mediaDevices.getUserMedia({{audio:{{echoCancellation:false,noiseSuppression:true,autoGainControl:true}}}});
  const ac=new AudioContext(),src=ac.createMediaStreamSource(st),pr=ac.createScriptProcessor(4096,1,1),chunks=[];
  pr.onaudioprocess=e=>chunks.push(new Float32Array(e.inputBuffer.getChannelData(0)));src.connect(pr);pr.connect(ac.destination);
  for(let i=20;i>0;i--){{btn.textContent='■ Recording… '+i;await new Promise(r=>setTimeout(r,1000))}}
  pr.disconnect();src.disconnect();st.getTracks().forEach(t=>t.stop());const rate=ac.sampleRate;ac.close();
  btn.textContent='● Record 20 seconds';await sendVoice(w,wavOf(chunks,rate))}}
 catch(e){{s.textContent=' ⚠ microphone: '+e.message;btn.textContent='● Record 20 seconds'}}recBusy=false}}
async function tryVoice(w){{const s=document.getElementById('st_'+w);s.textContent=' speaking… (the first time can take a minute)';
 const lang=w.includes('_')?w.split('_')[1]:'en';
 try{{const r=await fetch('/desk/voice/test?who='+w+'&lang='+lang,{{method:'POST'}});
  if((r.headers.get('Content-Type')||'').includes('audio')){{new Audio(URL.createObjectURL(await r.blob())).play();s.textContent=' ✓ recorded'}}
  else{{const j=await r.json();s.textContent=' ⚠ '+(j.error||'failed')}}}}catch(e){{s.textContent=' ⚠ '+e}}}}
async function delVoice(w){{await fetch('/desk/voice/delete?who='+w,{{method:'POST'}});document.getElementById('st_'+w).textContent=' no recording yet'}}
</script>"""
    esc = lambda v: (v or "").replace("&", "&amp;").replace('"', "&quot;").replace("<", "&lt;")
    names = {"completed": "ready ✓", "building": "being built (about 4 hours)", "failed": "failed", "manual": "set by hand ✓", "": "not built"}
    simli_rows = ""
    if d.get("SIMLI_API_KEY") or os.environ.get("SIMLI_API_KEY"):
        st = simli_status or {}
        simli_rows = "<p>" + " · ".join(f"<b>{w.title()}</b>: {names.get((st.get(w) or {}).get('state', ''), '?')}" for w in WHO) + "</p>"
        if simli_msg:
            simli_rows += f"<p><small>{esc(simli_msg)}</small></p>"
        simli_rows += ('<button formaction="/desk/simli/build" formmethod="post" type="submit">Build the avatars</button>'
                       '<details><summary><small>Already made avatars on app.simli.com? Paste their face IDs</small></summary>' +
                       "".join(f'<label>{w.title()}</label><input name=simli_face_{w} value="{esc(d.get("simli_face_" + w, ""))}">' for w in WHO) +
                       "</details>")
    return f"""<!doctype html><meta charset=utf-8><title>Altheon setup</title>
<style>.own{{margin:10px 0;padding:10px;border:1px solid #2a3550;border-radius:10px}}.own button{{width:auto;margin:4px 4px 0 0;padding:6px 10px}}.up input{{display:inline;width:auto}}body{{font:16px system-ui;background:#0b0f17;color:#e8eefc;max-width:620px;margin:30px auto;padding:0 16px}}
label{{display:block;margin:14px 0 4px;font-weight:600}}input,select{{width:100%;padding:10px;border-radius:8px;border:1px solid #334;background:#121a28;color:#fff}}
small{{color:#8fa3c4}}button{{margin-top:22px;padding:12px 22px;border:0;border-radius:10px;background:#3b82f6;color:#fff;font-size:17px}}a{{color:#7fb0ff}}</style>
<h1>Altheon for Windows</h1><p>Paste your keys once. They stay on this computer only.</p>
<form method=post action="/desk/setup">
<p><b>Thinking and hearing:</b> one key is enough. Groq is free (no card).</p>
<label>Claude key (Anthropic)</label><input name=ANTHROPIC_API_KEY type=password placeholder="{has('ANTHROPIC_API_KEY')}"><small>console.anthropic.com → API Keys → Create Key (pay as you go: add credit under Billing)</small>
<label>DeepSeek key</label><input name=DEEPSEEK_API_KEY type=password placeholder="{has('DEEPSEEK_API_KEY')}"><small>platform.deepseek.com → API keys (pay as you go, very cheap; can't look through the camera, another AI does that)</small>
<label>Groq key (free)</label><input name=GROQ_API_KEY type=password placeholder="{has('GROQ_API_KEY')}"><small>console.groq.com → API Keys → Create API Key</small>
<label>OpenAI key (paid, optional)</label><input name=OPENAI_API_KEY type=password placeholder="{has('OPENAI_API_KEY')}"><small>platform.openai.com → API keys</small>
<label>Google Gemini key (the voices)</label><input name=GEMINI_API_KEY type=password placeholder="{has('GEMINI_API_KEY')}"><small>aistudio.google.com → Get API key. All the characters speak with Gemini voices, in the language you speak.</small>
<label>Who does the thinking</label><select name=brain>{brains}</select>
<label>Language</label><select name=language>{langs}</select>
<label>Your name</label><input name=owner_name value="{esc(d.get('owner_name'))}">
<label>Your city (weather)</label><input name=home_city value="{esc(d.get('home_city'))}">
<label>Who greets you</label><select name=character>{opts}</select>
<label>When you switch character</label><select name=handoff>
<option value="joke"{" selected" if d.get("handoff", "joke") == "joke" else ""}>The old one makes a joke and leaves</option>
<option value="plain"{" selected" if d.get("handoff") == "plain" else ""}>Just switch</option></select>
<h2>Live faces (Simli)</h2>
<p><small>The most realistic option: the whole face moves with the voice, live. Free plan: 50 minutes a month. Create an account at app.simli.com, copy the API key here, Save, then press "Build the avatars" (Simli takes about 4 hours).</small></p>
<label>Simli API key</label><input name=SIMLI_API_KEY type=password placeholder="{has('SIMLI_API_KEY')}">
{simli_rows}
{own_html}
<h2>Voices (Google Gemini)</h2><p><small>Each character's voice. Every voice speaks Italian, English and many other languages: it answers in the language you speak.<br>
Your own voice: in aistudio.google.com/generate-speech make a voice (Voice replication from a recording, or Voice design from a description), copy its ID (starts with voice_) and paste it under the character. Use the same Google account as your Gemini key. To go back to a ready-made voice, clear the ID field (type a space) and Save.</small></p>
{voice_rows}
<h2>TV Cube / projector</h2>
<label>This computer's Wi-Fi address (Chromebook only)</label><input name=this_ip value="{esc(d.get('this_ip'))}" placeholder="e.g. 192.168.1.23">
<label>TV Cube / Fire TV / Android projector address</label><input name=tv_ip value="{esc(d.get('tv_ip'))}" placeholder="e.g. 192.168.1.40">
<small>On the TV Cube: Settings → My Fire TV → About → Network. The first time, accept "Allow USB debugging" on the TV.</small>
<small><br>Chromebook: Settings → Network → Wi-Fi → your network → IP address. Then Settings → About ChromeOS → Developers → Linux → Port forwarding → Add: port 8099, TCP, turn it on.</small>
<label>Home Assistant address (optional)</label><input name=ha_url value="{esc(d.get('ha_url'))}" placeholder="http://homeassistant.local:8123">
<label>Home Assistant token (optional)</label><input name=HA_TOKEN type=password placeholder="{has('HA_TOKEN')}">
<button>Save and start</button></form>
<h2 id=phone>📱 Altheon on your phone</h2>
{('<p>Scan with the phone camera (works at home and away, through Tailscale). Then: <b>iPhone</b> Safari → Share → <i>Add to Home Screen</i>; <b>Android</b> Chrome → ⋮ → <i>Install app</i>.</p><div style="background:#fff;display:inline-block;padding:10px;border-radius:10px">' + qr_svg(phone_link) + '</div><p><small>' + esc(phone_link) + '</small></p>') if phone_link else '<p>To use Altheon from your phone, at home and away: install <b>Tailscale</b> (free) on this PC and on the phone, sign in with the same account on both, then restart Altheon. A QR code appears here.</p>'}
<p><small>Link for other screens on your Wi-Fi (TV, projector): <a href="{esc(stage_link)}&voice=1">{esc(stage_link)}&voice=1</a> (voice only, no video)</small></p>"""
