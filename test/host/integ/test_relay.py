"""Live integration test: start the real relay, act as phone + device."""
import json, os, subprocess, sys, time, urllib.request, urllib.error, urllib.parse
PORT = 18080; BASE = f"http://127.0.0.1:{PORT}"
env = dict(os.environ, ALTHEON_CIRCLE_KEY="ck", ALTHEON_RELAY_PORT=str(PORT), ALTHEON_DEVICE_TOKEN="dev", ALTHEON_ADMIN_TOKEN="adm", ALTHEON_HOME_TOKEN="home")
# Fake OpenAI-compatible model: records every prompt, answers deterministically.
import threading, http.server
LLM_SEEN = []
class FakeLLM(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        LLM_SEEN.append(body)
        q = body["messages"][-1]["content"]
        out = json.dumps({"choices": [{"message": {"content": f"AI answer to: {q}"}}]}).encode()
        self.send_response(200); self.send_header("Content-Length", str(len(out))); self.end_headers(); self.wfile.write(out)
    def log_message(self, *a): pass
llm = http.server.ThreadingHTTPServer(("127.0.0.1", 18081), FakeLLM)
threading.Thread(target=llm.serve_forever, daemon=True).start()
env.update(ALTHEON_LLM_URL="http://127.0.0.1:18081/v1/chat/completions", ALTHEON_LLM_KEY="k", WHATSAPP_VERIFY_TOKEN="vt")
srv = subprocess.Popen([sys.executable, "-I", os.path.join(os.path.dirname(os.path.abspath(__file__)),"../../../services/relay/relay.py")], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
P = F = 0
def req(method, path, body=None, token=None, timeout=40):
    data = json.dumps(body).encode() if body is not None else None
    r = urllib.request.Request(BASE + path, data=data, method=method)
    r.add_header("Content-Type", "application/json")
    if token: r.add_header("Authorization", f"Bearer {token}")
    try:
        with urllib.request.urlopen(r, timeout=timeout) as resp: return resp.status, json.loads(resp.read() or b"{}")
    except urllib.error.HTTPError as e: return e.code, json.loads(e.read() or b"{}")
    except Exception as e: return -1, {"exc": str(e)}
def check(c, m):
    c = bool(c)
    global P, F
    print(("  PASS  " if c else "  FAIL  ") + m); P += c; F += (not c)
try:
    for _ in range(50):
        try: urllib.request.urlopen(BASE + "/health", timeout=1); break
        except Exception: time.sleep(0.1)
    print("== Relay integration tests (real server) ==")
    check(req("GET", "/health")[0] == 200, "relay is up")
    check(req("POST", "/beacon", {"ssid": "X"})[0] == 401, "unpaired phone cannot send beacons")
    check(req("POST", "/admin/pairing-code", {}, "wrong")[0] == 401, "pairing code needs admin token")
    s, b = req("POST", "/admin/pairing-code", {}, "adm"); code = b.get("code")
    check(s == 200 and code and len(code) == 4, "admin mints 4-digit pairing code")
    check(req("POST", "/pair", {"code": "0000" if code != "0000" else "1111"})[0] == 403, "wrong code rejected")
    s, b = req("POST", "/pair", {"code": code, "device_id": "iphone"}); tok = b.get("token")
    check(s == 200 and tok, "phone pairs with code shown on panel")
    check(req("POST", "/pair", {"code": code})[0] == 403, "pairing code is single-use")
    s, b = req("POST", "/beacon", {"ssid": "SisterWiFi", "pass": "pw", "priority": 50}, tok)
    check(s == 200 and b.get("queued"), "paired phone sends network beacon")
    check(req("POST", "/beacon", {"ssid": ""}, tok)[0] == 400, "beacon without SSID rejected")
    s, b = req("GET", "/poll", token="dev")
    check(s == 200 and b.get("type") == "network_beacon" and b.get("ssid") == "SisterWiFi" and b.get("priority") == 50,
          "device long-poll receives the beacon")
    check(req("GET", "/poll", token="bad", timeout=5)[0] == 401, "device poll needs device token")
    s, b = req("POST", "/beacon", {"ssid": "Evil", "priority": "lots"}, tok)
    check(s == 400, "non-numeric priority rejected cleanly (no crash)")
    s, b = req("POST", "/beacon", {"ssid": "Loud", "priority": 99999}, tok)
    check(s == 200 and b.get("priority") == 100, "priority clamped to 0..100")
    req("GET", "/poll", token="dev")  # drain
    check(req("GET", "/health")[0] == 200, "relay still healthy after bad input")
    s, b = req("POST", "/wifi", {"ssid": "Cafe", "pass": "c"}, tok)
    s2, b2 = req("GET", "/poll", token="dev")
    check(s == 200 and b2.get("type") == "add_wifi" and b2.get("ssid") == "Cafe", "manual Wi-Fi share reaches device")
    # ── emergency circle (dry-run telephony) ──
    def form(path, data):
        r = urllib.request.Request(BASE + path, data=urllib.parse.urlencode(data).encode(), method="POST")
        r.add_header("Content-Type", "application/x-www-form-urlencoded")
        with urllib.request.urlopen(r, timeout=10) as resp: return resp.status, resp.read().decode()
    check(req("POST", "/circle/invite", {"phone": "112", "name": "x"}, "dev")[0] == 400, "circle refuses to invite an emergency number")
    check(req("POST", "/owner/alert", {"phone": "112", "text": "x"}, "dev")[0] == 400, "owner alert refuses an emergency number")
    check(req("POST", "/owner/alert", {"phone": "+393330000001", "text": "Visitor at cam_door"}, "dev")[0] == 200, "owner alert sent")
    s, b = req("POST", "/circle/invite", {"phone": "+393331112222", "name": "Anna", "lang": "it", "home": "Nonna Maria"}, "dev")
    check(s == 200, "invite SMS queued for Anna")
    s, x = form("/twiml/sms?k=ck", {"From": "+393331112222", "Body": "Sì"})
    s2, c = req("GET", "/poll", token="dev")
    check(c.get("type") == "circle_consent" and c.get("yes") is True, "Anna replies 'Sì' -> device learns consent")
    eleven = [{"name": f"M{i}", "phone": f"+3933300000{i:02d}", "tts": "it-IT", "text": "t"} for i in range(11)]
    check(req("POST", "/circle/start", {"conference": "c1", "members": eleven}, "dev")[0] == 400, "more than 10 members refused")
    bad = [{"name": "P", "phone": "911", "tts": "en-US", "text": "t"}]
    check(req("POST", "/circle/start", {"conference": "c1", "members": bad}, "dev")[0] == 400, "911 can never be dialed by the circle")
    mem = [{"name": "Anna", "phone": "+393331112222", "tts": "it-IT", "text": "Sono Altheon <test> & co."},
           {"name": "Luca", "phone": "+447700900123", "tts": "en-GB", "text": "This is Altheon."},
           {"name": "Mei", "phone": "+8613800138000", "tts": "zh-CN", "text": "我是 Altheon。"}]
    s, b = req("POST", "/circle/start", {"conference": "c1", "members": mem}, "dev")
    check(s == 200 and b.get("dialing") == 3 and b.get("mode") == "dry_run", "group call: 3 people dialed at once")
    s, lg = req("GET", "/circle/log", token="adm")
    calls = [e for e in lg.get("log", []) if e.get("dry_run") == "Calls.json"]
    check(len(calls) == 3 and all("conf=c1" in e["Url"] for e in calls), "all 3 calls join the same conference")
    s, x = form("/twiml/circle?k=ck&conf=c1&m=0", {})
    check('language="it-IT"' in x and "&lt;test&gt; &amp; co." in x and "<Conference>c1</Conference>" in x, "member hears brief in Italian (XML-escaped), then joins conference")
    s, x = form("/twiml/circle?k=ck&conf=c1&m=2", {})
    check('language="zh-CN"' in x and "我是" in x, "Chinese member hears Chinese brief")
    try: form("/twiml/circle?k=wrong&conf=c1&m=0", {}); okk = False
    except urllib.error.HTTPError as e: okk = e.code == 403
    check(okk, "telephony webhooks need the secret key")
    form("/twiml/ack?k=ck&conf=c1&m=0", {"Digits": "1"})
    s, c = req("GET", "/poll", token="dev")
    check(c.get("type") == "circle_ack" and c.get("member") == "Anna" and c.get("status") == "going", "Anna presses 1 -> device: Anna is going")
    form("/twiml/ack?k=ck&conf=c1&m=1", {"SpeechResult": "Is she conscious?"})
    s, c = req("GET", "/poll", token="dev")
    check(c.get("type") == "circle_message" and "conscious" in c.get("text", ""), "Luca's spoken question reaches Altheon's agent")
    s, b = req("POST", "/circle/update", {"conference": "c1", "text": "Anna is on the way. Nonna answered and is sitting up."}, "dev")
    s2, lg = req("GET", "/circle/log", token="adm")
    check(s == 200 and any(e.get("dry_run") == "announce" for e in lg["log"]), "Altheon's answer announced to everyone")
    check(req("POST", "/circle/update", {"conference": "nope", "text": "x"}, "dev")[0] == 404, "update for unknown call -> 404")
    check(req("GET", "/jobs?what=x", token="dev")[0] == 503, "/jobs without job-board keys -> clear 503")

    # ── private simultaneous calls (mode=individual) ──
    check(req("POST", "/circle/start", {"conference": "p0", "mode": "telegram", "members": mem}, "dev")[0] == 400, "unknown circle mode rejected")
    s, b = req("POST", "/circle/start", {"conference": "p1", "mode": "individual", "members": mem,
               "context": "Altheon detected a possible fall at Via Example 1 for Nonna Maria.", "home": "Nonna Maria", "emergency_number": "118"}, "dev")
    s2, lg = req("GET", "/circle/log", token="adm")
    calls = [e for e in lg["log"] if e.get("dry_run") == "Calls.json" and "conf=p1" in e.get("Url", "")]
    check(s == 200 and len(calls) == 3 and all("/twiml/talk" in e["Url"] for e in calls), "individual: 3 separate calls placed at once")
    s, x = form("/twiml/talk?k=ck&conf=p1&m=0", {})
    check("<Conference>" not in x and "<Gather" in x and 'language="it-IT"' in x, "each person gets a private call (no shared conference), in their language")
    s, x = form("/twiml/turn?k=ck&conf=p1&m=0", {"Digits": "1"})
    s2, c = req("GET", "/poll", token="dev")
    check(c.get("type") == "circle_ack" and c.get("member") == "Anna" and c.get("private") is True, "Anna presses 1 on her private call -> device knows")
    check("Anna is on the way" in x, "Anna is told who is going")
    s, x = form("/twiml/turn?k=ck&conf=p1&m=1", {"SpeechResult": "My secret: I am at the hospital already. Is she breathing?"})
    check("AI answer to: My secret" in x, "Luca's question is answered by the AI on his own call")
    s2, c = req("GET", "/poll", token="dev")
    check(c.get("type") == "circle_message" and c.get("answered_by_relay") is True, "device is told the AI already answered Luca")
    form("/twiml/turn?k=ck&conf=p1&m=2", {"SpeechResult": "Where is the key?"})
    req("GET", "/poll", token="dev")                       # drain Mei's message
    last = LLM_SEEN[-1]
    check(not any("My secret" in str(mm.get("content", "")) for mm in last["messages"]), "Mei's AI conversation never sees Luca's private words")
    check("Via Example 1" in last["messages"][0]["content"] and "Anna" in last["messages"][0]["content"], "AI knows shared facts and who is going")
    req("POST", "/circle/update", {"conference": "p1", "text": "Nonna is sitting up and talking."}, "dev")
    s, x = form("/twiml/turn?k=ck&conf=p1&m=2", {"Digits": "2"})
    s2, c = req("GET", "/poll", token="dev")
    check(c.get("member") == "Mei" and c.get("status") == "cannot", "Mei presses 2 -> device knows she can't go")
    check("Nonna is sitting up" in x, "family update is delivered on each private call")
    for _ in range(9): s, x = form("/twiml/turn?k=ck&conf=p1&m=1", {})
    check("<Hangup/>" in x, "private call ends politely after a limit")

    # ── WhatsApp mode ──
    s, b = req("POST", "/circle/start", {"conference": "w1", "mode": "whatsapp", "members": mem, "context": "fall at Via Example 1"}, "dev")
    s2, lg = req("GET", "/circle/log", token="adm")
    wa = [e for e in lg["log"] if e.get("dry_run") == "whatsapp" and e.get("type") == "template"]
    check(s == 200 and len(wa) >= 3 and wa[-3]["template"]["language"]["code"] == "it_IT", "WhatsApp: a template alert to each person, in their language")
    def wa_in(frm, msg):
        return req("POST", "/wa/webhook", {"entry": [{"changes": [{"value": {"messages": [dict(msg, **{"from": frm})]}}]}]})
    wa_in("393331112222", {"type": "button", "button": {"text": "I'm going"}})
    s2, c = req("GET", "/poll", token="dev")
    check(c.get("type") == "circle_ack" and c.get("member") == "Anna" and c.get("status") == "going", "Anna taps 'I'm going' in WhatsApp -> device knows")
    wa_in("8613800138000", {"type": "text", "text": {"body": "需要我带什么？"}})
    s2, lg = req("GET", "/circle/log", token="adm")
    replies = [e for e in lg["log"] if e.get("dry_run") == "whatsapp" and e.get("type") == "text" and e.get("to") == "8613800138000"]
    check(replies and "AI answer to: 需要我带什么" in replies[-1]["text"]["body"], "Mei gets a private AI reply in WhatsApp")
    req("GET", "/poll", token="dev")
    r = urllib.request.urlopen(BASE + "/wa/webhook?hub.mode=subscribe&hub.verify_token=vt&hub.challenge=12345", timeout=5)
    check(r.read() == b"12345", "Meta webhook verification handshake")

    # ── Zoom mode ──
    us = mem + [{"name": "Joe", "phone": "+12025550123", "tts": "en-US", "text": "This is Altheon."}]
    s, b = req("POST", "/circle/start", {"conference": "z1", "mode": "zoom", "members": us}, "dev")
    s2, lg = req("GET", "/circle/log", token="adm")
    sms = [e for e in lg["log"] if e.get("dry_run") == "Messages.json" and "zoom.us/j/" in e.get("Body", "")]
    co = [e for e in lg["log"] if e.get("dry_run") == "zoom_callout"]
    check(s == 200 and b.get("join_url", "").startswith("https://zoom.us/j/") and len(sms) == 4, "Zoom: meeting created, link texted to all 4")
    check(len(co) == 1 and co[0]["phone"] == "+12025550123", "Zoom phone call-out only for the US number")
finally:
    llm.shutdown()
    srv.terminate(); srv.wait(timeout=5)
print(f"\nrelay: {P} passed, {F} failed"); sys.exit(1 if F else 0)
