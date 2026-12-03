#!/usr/bin/env python3
"""
Altheon relay — the small cloud hub that ties everything together so Altheon works
from anywhere (hotspot, hotel) with no port-forwarding.

It brokers between three kinds of client, all of which connect OUTBOUND to it:
  * the Altheon device  (altheon_net long-polls /poll, posts results)
  * the phone bridges  (pair, pull /commands, relay /incoming)
  * the home-agent      (long-polls /home/poll, runs LAN commands, posts results)

Everything is a simple per-target queue. Run it on any small VPS with HTTPS
(put it behind a reverse proxy with TLS). This is a reference implementation —
swap the in-memory store for Redis/db and add real auth for production.

Auth: every call needs  Authorization: Bearer <token>.
  * Admin/device/home tokens live in TOKENS.
  * Phones get a per-device token at /pair using a short-lived PAIRING_CODES entry.
"""
import base64
import json
import os
import urllib.parse
import urllib.request
from xml.sax.saxutils import escape as xml_escape
import secrets
import time
from collections import defaultdict, deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

# --- config (env/secret in production) --------------------------------------
DEVICE_TOKEN = os.environ.get("ALTHEON_DEVICE_TOKEN", "device-token")
HOME_TOKEN   = os.environ.get("ALTHEON_HOME_TOKEN", "home-token")
ADMIN_TOKEN  = os.environ.get("ALTHEON_ADMIN_TOKEN", "admin-token")
PORT         = int(os.environ.get("ALTHEON_RELAY_PORT", "8080"))

# Emergency circle telephony (Twilio-compatible REST). Unset -> dry-run mode:
# calls/SMS are recorded in CIRCLE_LOG instead of placed (for tests/demos).
TW_SID       = os.environ.get("TWILIO_ACCOUNT_SID", "")
TW_TOKEN     = os.environ.get("TWILIO_AUTH_TOKEN", "")
TW_FROM      = os.environ.get("TWILIO_FROM_NUMBER", "")
PUBLIC_URL   = os.environ.get("ALTHEON_PUBLIC_URL", "https://relay.yourdomain.com")
CIRCLE_KEY   = os.environ.get("ALTHEON_CIRCLE_KEY", secrets.token_urlsafe(16))  # guards TwiML webhooks
MAX_CIRCLE   = 10
# Short emergency codes in every supported region: the circle may never dial them.
EMERGENCY_CODES = {"112", "911", "999", "000", "110", "119", "120", "122", "118", "113", "115",
                   "15", "17", "18", "061", "091", "080", "166", "100", "199", "190", "192", "193",
                   "107", "101", "131", "132", "133", "123", "105", "106", "116", "114"}

# Circle call modes:
#   conference  — everyone dialed at once into one phone conference (default)
#   individual  — everyone dialed at once, each on a PRIVATE call with Altheon's AI
#   whatsapp    — each person gets a private WhatsApp chat with Altheon (buttons + AI replies)
#   zoom        — an instant Zoom meeting; link (and US phone call-out) sent to each person
CIRCLE_MODES = ("conference", "individual", "whatsapp", "zoom")
LLM_URL      = os.environ.get("ALTHEON_LLM_URL", "")          # OpenAI-compatible /chat/completions
LLM_KEY      = os.environ.get("ALTHEON_LLM_KEY", "")
LLM_MODEL    = os.environ.get("ALTHEON_LLM_MODEL", "gpt-4o-mini")
WA_TOKEN     = os.environ.get("WHATSAPP_TOKEN", "")          # WhatsApp Cloud API
WA_PHONE_ID  = os.environ.get("WHATSAPP_PHONE_NUMBER_ID", "")
WA_TEMPLATE  = os.environ.get("WHATSAPP_ALERT_TEMPLATE", "altheon_emergency_alert")
WA_VERIFY    = os.environ.get("WHATSAPP_VERIFY_TOKEN", secrets.token_urlsafe(12))
WA_SECRET    = os.environ.get("WHATSAPP_APP_SECRET", "")     # verifies webhook signatures
ZOOM_ACCOUNT = os.environ.get("ZOOM_ACCOUNT_ID", "")         # Server-to-Server OAuth app
ZOOM_CLIENT  = os.environ.get("ZOOM_CLIENT_ID", "")
ZOOM_SECRET  = os.environ.get("ZOOM_CLIENT_SECRET", "")
ZOOM_CALLOUT = os.environ.get("ZOOM_PHONE_CALLOUT", "us")    # "us" = only call out to +1, "all", "off"
MAX_TURNS    = 8                                             # private AI exchanges per person

# Job search (Adzuna-compatible). Unset -> /jobs answers 503 "not configured".
JOBS_APP_ID  = os.environ.get("ADZUNA_APP_ID", "")
JOBS_APP_KEY = os.environ.get("ADZUNA_APP_KEY", "")
JOBS_COUNTRY = os.environ.get("ALTHEON_JOBS_COUNTRY", "it")

# --- state (in-memory; replace with Redis for real use) ----------------------
phone_cmds   = defaultdict(deque)   # device_id -> commands for the phone bridge
device_inbox = deque()              # commands pushed to the Altheon device
home_inbox   = deque()             # commands for the home-agent
results      = deque(maxlen=500)    # results posted back (device/home)
incoming     = deque(maxlen=500)    # inbound messages relayed from phones
phone_tokens = {}                   # device_id -> token (set at /pair)
PAIRING_CODES = {}                  # code -> expiry (admin creates these)
circles      = {}                   # conference id -> {"members":[...], "started":t}
circle_invites = {}                 # phone -> {"name":..,"lang":..}
CIRCLE_LOG   = deque(maxlen=200)    # dry-run record of calls/SMS/announcements


def _digits(phone):
    return "".join(ch for ch in str(phone) if ch.isdigit())


def is_emergency_number(phone):
    d = _digits(phone)
    return 0 < len(d) <= 4 and d in EMERGENCY_CODES


def telephony(path, form):
    """POST to the telephony provider, or record it in dry-run mode."""
    if not (TW_SID and TW_TOKEN and TW_FROM):
        CIRCLE_LOG.append({"dry_run": path, **form})
        return {"dry_run": True}
    url = f"https://api.twilio.com/2010-04-01/Accounts/{TW_SID}/{path}"
    req = urllib.request.Request(url, data=urllib.parse.urlencode(form).encode(), method="POST")
    auth = base64.b64encode(f"{TW_SID}:{TW_TOKEN}".encode()).decode()
    req.add_header("Authorization", f"Basic {auth}")
    with urllib.request.urlopen(req, timeout=10) as r:
        return json.loads(r.read() or b"{}")


YES_WORDS = ("yes", "yeah", "si", "sì", "oui", "sí", "ja", "sim", "да", "是", "はい", "네", "ναι", "نعم", "ok i'm going", "i'm going", "on my way")
NO_WORDS = ("no", "non", "nein", "não", "nao", "нет", "不", "いいえ", "아니", "όχι", "لا", "can't", "cannot")


def classify(digits, text):
    t = (text or "").strip().lower()
    if digits == "1" or t.startswith(YES_WORDS) or t in ("going", "i'm going"):
        return "going"
    if digits == "2" or t.startswith(NO_WORDS):
        return "cannot"
    return None


def http_json(url, data=None, headers=None, method=None, form=False):
    body = None
    if data is not None:
        body = urllib.parse.urlencode(data).encode() if form else json.dumps(data).encode()
    req = urllib.request.Request(url, data=body, method=method or ("POST" if body else "GET"))
    req.add_header("Content-Type", "application/x-www-form-urlencoded" if form else "application/json")
    for k, v in (headers or {}).items():
        req.add_header(k, v)
    with urllib.request.urlopen(req, timeout=12) as r:
        raw = r.read()
        return json.loads(raw) if raw else {}


def ask_ai(circle, member, question):
    """Private answer for ONE person. Sees the shared facts, never other
    people's private messages. Returns None if no model is configured."""
    going = [m.get("name") for m in circle["members"] if m.get("status") == "going"]
    facts = circle.get("context", "")
    updates = " ".join(circle.get("updates", [])[-5:])
    system = (f"You are Altheon, a home assistant coordinating an emergency for {circle.get('home','the resident')}. "
              f"You are on a PRIVATE call or chat with {member.get('name')} only. Facts: {facts} {updates} "
              f"People on their way: {', '.join(going) or 'nobody yet'}. "
              "Answer briefly and factually in the person's language. Never invent medical facts. "
              "Never reveal what other people said to you privately. If someone is in danger, tell them to call "
              f"the local emergency number ({circle.get('emergency_number','112')}) themselves.")
    hist = member.setdefault("talk", [])
    hist.append({"role": "user", "content": question[:400]})
    if not (LLM_URL and LLM_KEY):
        return None
    try:
        out = http_json(LLM_URL, {"model": LLM_MODEL, "max_tokens": 160,
                                  "messages": [{"role": "system", "content": system}] + hist[-8:]},
                        {"Authorization": f"Bearer {LLM_KEY}"})
        ans = out["choices"][0]["message"]["content"].strip()
    except Exception:
        return None
    hist.append({"role": "assistant", "content": ans})
    return ans


def fallback_answer(circle):
    return ("I've passed your question to the family. What I know: " +
            (circle.get("context") or "an alert at the home") +
            (" " + circle["updates"][-1] if circle.get("updates") else ""))


def wa_send(to, payload):
    """WhatsApp Cloud API message, or dry-run record."""
    body = {"messaging_product": "whatsapp", "to": _digits(to), **payload}
    if not (WA_TOKEN and WA_PHONE_ID):
        CIRCLE_LOG.append({"dry_run": "whatsapp", **body})
        return {"dry_run": True}
    return http_json(f"https://graph.facebook.com/v21.0/{WA_PHONE_ID}/messages", body,
                     {"Authorization": f"Bearer {WA_TOKEN}"})


def zoom_token():
    auth = base64.b64encode(f"{ZOOM_CLIENT}:{ZOOM_SECRET}".encode()).decode()
    return http_json(f"https://zoom.us/oauth/token?grant_type=account_credentials&account_id={ZOOM_ACCOUNT}",
                     {}, {"Authorization": f"Basic {auth}"}, form=True)["access_token"]


def start_zoom(conf, circle):
    if not (ZOOM_ACCOUNT and ZOOM_CLIENT and ZOOM_SECRET):
        meeting = {"id": f"dry-{conf}", "join_url": f"https://zoom.us/j/dry-run-{conf}"}
        CIRCLE_LOG.append({"dry_run": "zoom_meeting", "topic": f"Altheon emergency: {circle.get('home','')}"})
    else:
        tok = zoom_token()
        meeting = http_json("https://api.zoom.us/v2/users/me/meetings",
                            {"topic": f"Altheon emergency: {circle.get('home','')}", "type": 1,
                             "settings": {"join_before_host": True, "waiting_room": False}},
                            {"Authorization": f"Bearer {tok}"})
    circle["zoom"] = {"id": meeting.get("id"), "join_url": meeting.get("join_url")}
    for m in circle["members"]:
        text = f"{m.get('text','')} Join the family call now: {meeting.get('join_url')}"
        telephony("Messages.json", {"To": m.get("phone", ""), "From": TW_FROM or "dry-run", "Body": text[:1500]})
        # Zoom phone call-out: Zoom's API invites a phone number into the meeting.
        # Developers report it working reliably only for US numbers, so by default
        # only +1 numbers get a call; others rely on the link.
        if ZOOM_CALLOUT != "off" and (ZOOM_CALLOUT == "all" or _digits(m.get("phone", "")).startswith("1")):
            ev = {"method": "participant.invite.callout",
                  "params": {"invitee_name": m.get("name", ""), "phone_number": m.get("phone", ""),
                             "invite_options": {"require_greeting": False, "require_pressing_one": True}}}
            if ZOOM_ACCOUNT:
                try:
                    http_json(f"https://api.zoom.us/v2/live_meetings/{meeting['id']}/events", ev,
                              {"Authorization": f"Bearer {tok}"}, method="PATCH")
                except Exception:
                    pass
            else:
                CIRCLE_LOG.append({"dry_run": "zoom_callout", "phone": m.get("phone", "")})
    return meeting.get("join_url")


def normalize_jobs(raw):
    """Adzuna-style results -> the flat shape the firmware parses."""
    out = []
    for r in (raw or {}).get("results", [])[:5]:
        sal = ""
        if r.get("salary_min"):
            sal = f"{int(r['salary_min'])}" + (f"-{int(r['salary_max'])}" if r.get("salary_max") else "")
        out.append({"title": r.get("title", ""), "company": (r.get("company") or {}).get("display_name", ""),
                    "location": (r.get("location") or {}).get("display_name", ""),
                    "salary": sal, "url": r.get("redirect_url", "")})
    return out


def twiml(*parts):
    return '<?xml version="1.0" encoding="UTF-8"?><Response>' + "".join(parts) + "</Response>"


def valid_pairing(code):
    exp = PAIRING_CODES.get(code)
    return exp is not None and exp > time.time()


class Handler(BaseHTTPRequestHandler):
    # -- helpers --
    def _auth(self, *, allow_phone_device=None):
        got = self.headers.get("Authorization", "")
        if got in (f"Bearer {DEVICE_TOKEN}", f"Bearer {HOME_TOKEN}", f"Bearer {ADMIN_TOKEN}"):
            return True
        if allow_phone_device and got == f"Bearer {phone_tokens.get(allow_phone_device)}":
            return True
        return False

    def _is_paired_phone(self):
        got = self.headers.get("Authorization", "")
        return any(got == f"Bearer {t}" for t in phone_tokens.values())

    def _body(self):
        n = int(self.headers.get("Content-Length", 0))
        raw = self.rfile.read(n) if n else b""
        self._raw = raw
        self._raw_form = ""
        if "application/x-www-form-urlencoded" in self.headers.get("Content-Type", ""):
            self._raw_form = raw.decode("utf-8", "replace")
            return {}
        try:
            return json.loads(raw or b"{}")
        except Exception:
            return {}

    def _send(self, code, obj):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def _q(self):
        return parse_qs(urlparse(self.path).query)

    # -- routes --
    def do_POST(self):
        path = urlparse(self.path).path
        body = self._body()

        # Admin: mint a short-lived pairing code to show on Altheon's screen.
        if path == "/admin/pairing-code":
            if self.headers.get("Authorization") != f"Bearer {ADMIN_TOKEN}":
                return self._send(401, {"error": "unauthorized"})
            code = f"{secrets.randbelow(10000):04d}"
            PAIRING_CODES[code] = time.time() + 300
            return self._send(200, {"code": code, "expires_in": 300})

        # Phone pairing: exchange a valid code for a per-device token.
        if path == "/pair":
            if not valid_pairing(body.get("code", "")):
                return self._send(403, {"error": "bad or expired code"})
            dev = body.get("device_id") or secrets.token_hex(8)
            tok = secrets.token_urlsafe(24)
            phone_tokens[dev] = tok
            PAIRING_CODES.pop(body["code"], None)
            return self._send(200, {"token": tok, "device_id": dev})

        # A paired phone SHARES a Wi-Fi network (user-entered password, not
        # scraped — no OS allows reading saved passwords). Queued for the device.
        if path == "/wifi":
            if not (self._auth() or self._is_paired_phone()):
                return self._send(401, {"error": "unauthorized"})
            if not body.get("ssid"):
                return self._send(400, {"error": "ssid required"})
            device_inbox.append({"type": "add_wifi", "ssid": body["ssid"],
                                 "pass": body.get("pass", "")})
            return self._send(200, {"queued": True})

        # ── Auto-switch beacon ────────────────────────────────────────────────
        # Phone sends this automatically whenever its Wi-Fi network changes AND
        # the user has enabled "Auto-share with Altheon" in the companion app.
        # The user gave consent at the time they enabled that setting — the
        # beacon itself is NOT an additional consent prompt; it's the automatic
        # follow-through of a standing consent.
        #
        # POST /beacon  { "ssid":"...", "pass":"...", "priority":50 }
        #   • ssid     — network the phone just joined
        #   • pass     — password (blank string if the phone has consent-share enabled
        #                but no password was stored from a prior manual share)
        #   • priority — ALTHEON_NET_PRIO_HOME(100) / KNOWN(50) / HOTSPOT(10)
        #                the phone sets HOTSPOT when tethering, KNOWN otherwise.
        #
        # The relay simply forwards it as {"type":"network_beacon",...} to the
        # device inbox. The firmware decides whether to actually switch.
        if path == "/beacon":
            if not self._is_paired_phone():
                return self._send(401, {"error": "unauthorized"})
            ssid = body.get("ssid", "").strip()
            if not ssid:
                return self._send(400, {"error": "ssid required"})
            try:
                priority = int(body.get("priority", 50))
            except (TypeError, ValueError):
                return self._send(400, {"error": "priority must be a number 0-100"})
            priority = max(0, min(100, priority))  # can't outrank home Wi-Fi by spoofing
            device_inbox.append({
                "type":     "network_beacon",
                "ssid":     ssid,
                "pass":     body.get("pass", ""),
                "priority": priority,
            })
            return self._send(200, {"queued": True, "ssid": ssid, "priority": priority})

        # ── WhatsApp Cloud API webhook (Meta calls this; signature-checked) ──
        if path == "/wa/webhook":
            if WA_SECRET:
                import hmac, hashlib
                sig = self.headers.get("X-Hub-Signature-256", "")
                good = "sha256=" + hmac.new(WA_SECRET.encode(), getattr(self, "_raw", b""), hashlib.sha256).hexdigest()
                if not hmac.compare_digest(sig, good):
                    return self._send(403, {"error": "bad signature"})
            return self._wa_event(body)

        # ── Emergency circle webhooks (called by the telephony provider) ─────
        if path.startswith("/twiml/"):
            q = self._q()
            if q.get("k", [""])[0] != CIRCLE_KEY:
                return self._send(403, {"error": "bad key"})
            return self._twiml(path, q, body)

        if not self._auth():
            return self._send(401, {"error": "unauthorized"})

        # ── Emergency circle (device -> relay) ──────────────────────────────
        # Invite: SMS asking the person to reply YES (prior consent).
        if path == "/circle/invite":
            phone = body.get("phone", "")
            if not phone or is_emergency_number(phone):
                return self._send(400, {"error": "a person's phone number is required"})
            circle_invites[_digits(phone)] = {"name": body.get("name", ""), "lang": body.get("lang", "en"),
                                              "phone": phone}
            text = (f"{body.get('home') or 'Someone'} added you to their Altheon emergency circle. "
                    f"If something happens you'll get a group call. Reply YES to agree, NO to decline.")
            telephony("Messages.json", {"To": phone, "From": TW_FROM or "dry-run", "Body": text})
            return self._send(200, {"invited": True})

        # Owner / security alert: a text message to a person the owner chose
        # (doorstep visitor, intruder warning). Never to an emergency number.
        if path == "/owner/alert":
            phone, text = body.get("phone", ""), (body.get("text") or "")[:600]
            if not phone or not text or is_emergency_number(phone):
                return self._send(400, {"error": "a person's phone number and a text are required"})
            try:
                telephony("Messages.json", {"To": phone, "From": TW_FROM or "dry-run", "Body": text})
            except Exception as e:  # the phone bridge below still gets it
                print("owner alert SMS failed:", e)
            phone_cmds[body.get("device_id", "default")].append({"type": "notify", "to": phone, "text": text})
            return self._send(200, {"sent": True})

        # Start: reach every member at once, by the chosen mode.
        if path == "/circle/start":
            members = body.get("members") or []
            conf = str(body.get("conference") or f"altheon-{int(time.time())}")
            mode = body.get("mode", "conference")
            if mode not in CIRCLE_MODES:
                return self._send(400, {"error": f"mode must be one of {', '.join(CIRCLE_MODES)}"})
            if not isinstance(members, list) or not members:
                return self._send(400, {"error": "members required"})
            if len(members) > MAX_CIRCLE:
                return self._send(400, {"error": f"at most {MAX_CIRCLE} members"})
            if any(is_emergency_number(m.get("phone", "")) for m in members):
                return self._send(400, {"error": "emergency numbers cannot be in a circle"})
            circle = {"members": [dict(m, status="pending", talk=[], turns=0) for m in members],
                      "started": time.time(), "mode": mode, "context": str(body.get("context", ""))[:800],
                      "home": str(body.get("home", ""))[:60], "emergency_number": str(body.get("emergency_number", "112"))[:6]}
            circles[conf] = circle
            q = lambda i: f"k={CIRCLE_KEY}&conf={urllib.parse.quote(conf)}&m={i}"
            extra = {}
            if mode in ("conference", "individual"):
                hook = "circle" if mode == "conference" else "talk"
                for i, m in enumerate(members):
                    telephony("Calls.json", {"To": m.get("phone", ""), "From": TW_FROM or "dry-run",
                                             "Url": f"{PUBLIC_URL}/twiml/{hook}?{q(i)}"})
            elif mode == "whatsapp":
                for m in members:
                    # A template is required to start a conversation; its quick-reply
                    # buttons are "I'm going" / "I can't". Replies come to /wa/webhook.
                    wa_send(m.get("phone", ""), {"type": "template", "template": {
                        "name": WA_TEMPLATE, "language": {"code": m.get("tts", "en-US").replace("-", "_")},
                        "components": [{"type": "body", "parameters": [{"type": "text", "text": m.get("text", "")[:900]}]}]}})
            elif mode == "zoom":
                extra["join_url"] = start_zoom(conf, circle)
            return self._send(200, {"conference": conf, "dialing": len(members), "circle_mode": mode,
                                    "mode": "live" if (TW_SID or WA_TOKEN or ZOOM_ACCOUNT) else "dry_run", **extra})

        # Update: Altheon speaks to everyone on the call.
        if path == "/circle/update":
            conf = body.get("conference", "")
            if conf not in circles:
                return self._send(404, {"error": "no such call"})
            text = str(body.get("text", ""))[:600]
            c = circles[conf]
            c.setdefault("updates", []).append(text)
            if c.get("mode") == "individual":
                # Private calls: each person hears the update on their next turn.
                for m in c["members"]:
                    m.setdefault("pending", []).append(text)
                return self._send(200, {"queued_for_private_calls": True})
            if c.get("mode") == "whatsapp":
                for m in c["members"]:
                    if m.get("replied"):          # inside WhatsApp's 24-hour reply window
                        wa_send(m.get("phone", ""), {"type": "text", "text": {"body": text}})
                return self._send(200, {"sent": True})
            if c.get("mode") == "zoom":
                for m in c["members"]:
                    telephony("Messages.json", {"To": m.get("phone", ""), "From": TW_FROM or "dry-run", "Body": text})
                return self._send(200, {"sent": True})
            url = (f"{PUBLIC_URL}/twiml/say?k={CIRCLE_KEY}&conf={urllib.parse.quote(conf)}"
                   f"&t={urllib.parse.quote(text)}")
            if TW_SID:
                q = urllib.parse.urlencode({"FriendlyName": conf, "Status": "in-progress"})
                try:
                    # find the live conference and announce into it
                    req = urllib.request.Request(
                        f"https://api.twilio.com/2010-04-01/Accounts/{TW_SID}/Conferences.json?{q}")
                    req.add_header("Authorization", "Basic " + base64.b64encode(f"{TW_SID}:{TW_TOKEN}".encode()).decode())
                    with urllib.request.urlopen(req, timeout=10) as r:
                        confs = json.loads(r.read()).get("conferences", [])
                    if confs:
                        telephony(f"Conferences/{confs[0]['sid']}.json", {"AnnounceUrl": url})
                except Exception as e:  # keep the call going even if announce fails
                    return self._send(502, {"error": f"announce failed: {e}"})
            else:
                CIRCLE_LOG.append({"dry_run": "announce", "conference": conf, "text": text})
            return self._send(200, {"announced": True})

        # Altheon device -> queue a command for the phone bridge (send/call).
        if path == "/send":
            dev = body.get("device_id", "default")
            phone_cmds[dev].append(body)
            return self._send(200, {"queued": True})

        # Altheon device -> ask home-agent to run a LAN action (pause/camera/HA).
        if path == "/home":
            home_inbox.append(body)
            return self._send(200, {"queued": True})

        # Device/home-agent -> post a result back.
        if path == "/result":
            results.append({"at": time.time(), **body})
            return self._send(200, {"ok": True})

        # Phone -> relay an inbound message to Altheon.
        if path == "/incoming":
            incoming.append({"at": time.time(), **body})
            device_inbox.append({"type": "incoming_message", **body})
            return self._send(200, {"ok": True})

        # Phone acks a handled command (iOS Shortcut flow).
        if path.startswith("/commands/") and path.endswith("/ack"):
            return self._send(200, {"ok": True})

        self._send(404, {"error": "not found"})

    def do_GET(self):
        path = urlparse(self.path).path

        # Altheon device long-poll for remote commands.
        if path == "/poll":
            if self.headers.get("Authorization") != f"Bearer {DEVICE_TOKEN}":
                return self._send(401, {"error": "unauthorized"})
            cmd = self._long_poll(device_inbox)
            return self._send(200, cmd or {})

        # home-agent long-poll for LAN commands.
        if path == "/home/poll":
            if self.headers.get("Authorization") != f"Bearer {HOME_TOKEN}":
                return self._send(401, {"error": "unauthorized"})
            cmd = self._long_poll(home_inbox)
            return self._send(200, cmd or {})

        # Phone bridge pulls queued send/call commands.
        if path in ("/commands", "/commands/next"):
            dev = self._q().get("device_id", ["default"])[0]
            if not self._auth(allow_phone_device=dev):
                return self._send(401, {"error": "unauthorized"})
            q = phone_cmds[dev]
            if path == "/commands/next":
                return self._send(200, q.popleft() if q else {})
            out = list(q); q.clear()
            return self._send(200, out)

        # Job search proxy: keeps job-board API keys off the device.
        if path == "/jobs":
            if self.headers.get("Authorization") != f"Bearer {DEVICE_TOKEN}":
                return self._send(401, {"error": "unauthorized"})
            if not (JOBS_APP_ID and JOBS_APP_KEY):
                return self._send(503, {"error": "job search not configured on the relay"})
            q = self._q()
            params = urllib.parse.urlencode({
                "app_id": JOBS_APP_ID, "app_key": JOBS_APP_KEY, "results_per_page": 5,
                "what": q.get("what", [""])[0], "where": q.get("where", [""])[0]})
            try:
                with urllib.request.urlopen(
                        f"https://api.adzuna.com/v1/api/jobs/{JOBS_COUNTRY}/search/1?{params}", timeout=12) as r:
                    raw = json.loads(r.read())
            except Exception as e:
                return self._send(502, {"error": f"job board unreachable: {e}"})
            return self._send(200, {"results": normalize_jobs(raw)})

        if path.startswith("/twiml/"):
            q = self._q()
            if q.get("k", [""])[0] != CIRCLE_KEY:
                return self._send(403, {"error": "bad key"})
            return self._twiml(path, q, {})

        # Meta's webhook verification handshake.
        if path == "/wa/webhook":
            q = self._q()
            if q.get("hub.mode", [""])[0] == "subscribe" and q.get("hub.verify_token", [""])[0] == WA_VERIFY:
                b = q.get("hub.challenge", [""])[0].encode()
                self.send_response(200); self.send_header("Content-Length", str(len(b))); self.end_headers()
                self.wfile.write(b); return
            return self._send(403, {"error": "verification failed"})

        if path == "/circle/log":           # admin: dry-run record (tests/demo)
            if self.headers.get("Authorization") != f"Bearer {ADMIN_TOKEN}":
                return self._send(401, {"error": "unauthorized"})
            return self._send(200, {"log": list(CIRCLE_LOG)})

        if path == "/health":
            return self._send(200, {"ok": True})

        self._send(404, {"error": "not found"})

    def _send_xml(self, xml):
        b = xml.encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/xml; charset=utf-8")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def _twiml(self, path, q, body):
        """Telephony webhooks. Form bodies arrive urlencoded; JSON also accepted."""
        form = body if isinstance(body, dict) else {}
        if not form and getattr(self, "_raw_form", None):
            form = {k: v[0] for k, v in parse_qs(self._raw_form).items()}
        conf = q.get("conf", [""])[0]
        c = circles.get(conf)

        # SMS reply to an invite: YES / NO -> device learns consent.
        if path == "/twiml/sms":
            phone = form.get("From", "")
            ans = str(form.get("Body", "")).strip().lower()
            yes = ans.split()[0] in ("yes", "si", "sì", "oui", "sí", "ja", "sim", "да", "是", "はい", "네", "ναι", "نعم") if ans else False
            device_inbox.append({"type": "circle_consent", "phone": circle_invites.get(_digits(phone), {}).get("phone", phone), "yes": yes})
            return self._send_xml(twiml(f"<Message>{'Thank you, you are in the circle.' if yes else 'OK, you will not be called.'}</Message>"))

        if path == "/twiml/say":
            t = xml_escape(q.get("t", [""])[0])
            return self._send_xml(twiml(f"<Say>{t}</Say>"))
        if not c:
            return self._send_xml(twiml("<Say>This call has ended.</Say><Hangup/>"))
        try:
            i = int(q.get("m", ["0"])[0]); m = c["members"][i]
        except (ValueError, IndexError):
            return self._send_xml(twiml("<Hangup/>"))
        lang = xml_escape(m.get("tts", "en-US"))
        conf_x = xml_escape(conf)
        ack = xml_escape(f"{PUBLIC_URL}/twiml/ack?k={CIRCLE_KEY}&conf={urllib.parse.quote(conf)}&m={i}")

        turn = xml_escape(f"{PUBLIC_URL}/twiml/turn?k={CIRCLE_KEY}&conf={urllib.parse.quote(conf)}&m={i}")

        # PRIVATE mode, 1: the person answers -> brief, then listen.
        if path == "/twiml/talk":
            return self._send_xml(twiml(
                f'<Say language="{lang}">{xml_escape(m.get("text", ""))}</Say>',
                f'<Gather input="dtmf speech" numDigits="1" timeout="8" speechTimeout="auto" language="{lang}" action="{turn}">'
                f'<Say language="{lang}">1 / 2</Say></Gather>',
                f'<Redirect>{turn}</Redirect>'))

        # PRIVATE mode, 2: one exchange of a private conversation with this person.
        if path == "/twiml/turn":
            digits = str(form.get("Digits", ""))
            speech = str(form.get("SpeechResult", "")).strip()
            m["turns"] = m.get("turns", 0) + 1
            status = classify(digits, speech)
            parts = []
            for upd in m.pop("pending", []):                       # news since their last turn
                parts.append(f'<Say language="{lang}">{xml_escape(upd)}</Say>')
            if status:
                m["status"] = status
                device_inbox.append({"type": "circle_ack", "conference": conf, "member": m.get("name", ""),
                                     "status": status, "private": True})
                going = [x.get("name") for x in c["members"] if x.get("status") == "going"]
                say = ("Thank you. " + (f"{', '.join(going)} " + ("is" if len(going) == 1 else "are") + " on the way. ")
                       if status == "going" else "Understood, thank you. ") + "You can ask me anything, or hang up."
                parts.append(f'<Say language="{lang}">{xml_escape(say)}</Say>')
            elif speech:
                ans = ask_ai(c, m, speech)
                device_inbox.append({"type": "circle_message", "conference": conf, "member": m.get("name", ""),
                                     "text": speech[:300], "private": True, "answered_by_relay": bool(ans)})
                parts.append(f'<Say language="{lang}">{xml_escape(ans or fallback_answer(c))}</Say>')
            elif m["turns"] > 1:
                parts.append(f'<Say language="{lang}">Are you still there? Press 1 if you can go, 2 if you cannot.</Say>')
            if m["turns"] >= MAX_TURNS:
                parts.append(f'<Say language="{lang}">I will text you any news. Goodbye.</Say><Hangup/>')
                return self._send_xml(twiml(*parts))
            parts.append(f'<Gather input="dtmf speech" numDigits="1" timeout="10" speechTimeout="auto" language="{lang}" action="{turn}"></Gather>')
            parts.append(f'<Redirect>{turn}</Redirect>')
            return self._send_xml(twiml(*parts))

        # 1. Member answers: Altheon's brief in their language, then a choice.
        if path == "/twiml/circle":
            return self._send_xml(twiml(
                f'<Say language="{lang}">{xml_escape(m.get("text", ""))}</Say>',
                f'<Gather input="dtmf speech" numDigits="1" timeout="8" language="{lang}" action="{ack}">'
                f'<Say language="{lang}">1 / 2</Say></Gather>',
                f"<Dial><Conference>{conf_x}</Conference></Dial>"))

        # 2. Their answer: 1/yes = going, 2/no = cannot, anything else = a
        #    question for Altheon's agent. Then everyone is in one conference.
        if path == "/twiml/ack":
            digits = str(form.get("Digits", ""))
            speech = str(form.get("SpeechResult", "")).strip()
            low = speech.lower()
            if digits == "1" or low.startswith(("yes", "si", "sì", "oui", "sí", "ja", "sim", "да", "是", "はい", "네", "ναι", "نعم")):
                status = "going"
            elif digits == "2" or low.startswith(("no", "non", "nein", "não", "нет", "不", "いいえ", "아니", "όχι", "لا")):
                status = "cannot"
            else:
                status = None
            if status:
                device_inbox.append({"type": "circle_ack", "conference": conf, "member": m.get("name", ""), "status": status})
            elif speech:
                device_inbox.append({"type": "circle_message", "conference": conf, "member": m.get("name", ""), "text": speech[:300]})
            return self._send_xml(twiml(f"<Dial><Conference>{conf_x}</Conference></Dial>"))
        return self._send_xml(twiml("<Hangup/>"))

    def _wa_event(self, body):
        """WhatsApp replies: buttons = going / can't, text = private AI chat."""
        try:
            value = body["entry"][0]["changes"][0]["value"]
            msg = value["messages"][0]
        except (KeyError, IndexError, TypeError):
            return self._send(200, {"ignored": True})             # status callbacks etc.
        sender = _digits(msg.get("from", ""))
        for conf, c in reversed(list(circles.items())):
            if c.get("mode") != "whatsapp":
                continue
            m = next((x for x in c["members"] if _digits(x.get("phone", "")) == sender), None)
            if not m:
                continue
            m["replied"] = True
            text = (msg.get("button", {}).get("text") or msg.get("text", {}).get("body") or
                    msg.get("interactive", {}).get("button_reply", {}).get("title") or "")
            status = classify("", text) or ("going" if "going" in text.lower() else None)
            if status:
                m["status"] = status
                device_inbox.append({"type": "circle_ack", "conference": conf, "member": m.get("name", ""),
                                     "status": status, "private": True})
                going = [x.get("name") for x in c["members"] if x.get("status") == "going"]
                wa_send(m["phone"], {"type": "text", "text": {"body":
                    ("Thank you. On the way: " + ", ".join(going)) if status == "going" else "Understood, thank you."}})
            elif text:
                ans = ask_ai(c, m, text)
                device_inbox.append({"type": "circle_message", "conference": conf, "member": m.get("name", ""),
                                     "text": text[:300], "private": True, "answered_by_relay": bool(ans)})
                wa_send(m["phone"], {"type": "text", "text": {"body": ans or fallback_answer(c)}})
            return self._send(200, {"handled": True})
        return self._send(200, {"ignored": True})

    def _long_poll(self, q, timeout=30):
        end = time.time() + timeout
        while time.time() < end:
            if q:
                return q.popleft()
            time.sleep(0.4)
        return None

    def log_message(self, *a):
        pass


def main():
    print(f"Altheon relay on :{PORT}")
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()


if __name__ == "__main__":
    main()
