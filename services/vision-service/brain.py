"""
Which AI does the thinking: Groq (free, no card), OpenAI or Google Gemini.
All three speak the same "chat completions" language, so the rest of Altheon
doesn't care which one is used.

Choice: ALTHEON_BRAIN = auto | groq | openai | gemini (auto = the first key you
have, in that order). Models are picked from what the account can really use.
"""

import json
import os
import threading
import time
import urllib.request

PROVIDERS = {
    "groq": {"key": "GROQ_API_KEY", "base": "https://api.groq.com/openai/v1",
             "models": ["openai/gpt-oss-120b", "llama-3.3-70b-versatile", "openai/gpt-oss-20b", "llama-3.1-8b-instant"],
             "vision": ["meta-llama/llama-4-scout-17b-16e-instruct", "meta-llama/llama-4-maverick-17b-128e-instruct"],
             "vision_hint": ("llama-4", "vision", "scout", "maverick")},
    "openai": {"key": "OPENAI_API_KEY", "base": "https://api.openai.com/v1",
               "models": ["gpt-4o-mini", "gpt-4.1-mini"], "vision": ["gpt-4o-mini"], "vision_hint": ("gpt-4o",)},
    "gemini": {"key": "GEMINI_API_KEY", "base": "https://generativelanguage.googleapis.com/v1beta/openai",
               "models": ["gemini-flash-latest", "gemini-flash-lite-latest", "gemini-2.5-flash", "gemini-2.5-flash-lite"],
               "vision": ["gemini-flash-latest", "gemini-flash-lite-latest", "gemini-2.5-flash"], "vision_hint": ("flash",)},
}
ORDER = ("groq", "openai", "gemini")


def install_user_agent():
    """Some AI services sit behind Cloudflare, which refuses Python's default "Python-urllib" (403, error 1010)."""
    o = urllib.request.build_opener()
    o.addheaders = [("User-Agent", "Altheon/6.6 (+https://github.com/ycamp78/ultron-panel)")]
    urllib.request.install_opener(o)


install_user_agent()
_cache, _lock = {}, threading.Lock()


def provider():
    want = (os.environ.get("ALTHEON_BRAIN") or "auto").lower()
    if want in PROVIDERS and os.environ.get(PROVIDERS[want]["key"]):
        return want
    for p in ORDER:
        if os.environ.get(PROVIDERS[p]["key"]):
            return p
    return None


def _http(url, body=None, key="", timeout=60):
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request(url, data=data, method="POST" if data else "GET",
                                 headers={"Authorization": f"Bearer {key}", "Content-Type": "application/json",
                                          "User-Agent": "Altheon/6.6 (+https://github.com/ycamp78/ultron-panel)"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read() or b"{}")


def model_for(p, vision=False):
    """The first preferred model this account really has (asked once, then remembered)."""
    k = (p, vision)
    with _lock:
        if k in _cache:
            return _cache[k]
    cfg = PROVIDERS[p]
    prefs = cfg["vision" if vision else "models"]
    try:
        ids = [m.get("id", "").removeprefix("models/") for m in _http(cfg["base"] + "/models", key=os.environ[cfg["key"]], timeout=15).get("data", [])]
        pick = next((m for m in prefs if m in ids), None)
        if not pick and vision:
            pick = next((m for m in ids if any(h in m for h in cfg["vision_hint"])), None)
        if not pick and not vision:
            bad = ("whisper", "tts", "guard", "embed", "image", "audio", "live", "orpheus", "playai")
            pick = next((m for m in ids if not any(b in m for b in bad) and ("flash" in m or "gpt" in m or "llama" in m)), None)
    except Exception as e:
        print(f"[brain] couldn't list {p} models ({e}); using {prefs[0]}")
        pick = None
    pick = pick or prefs[0]
    with _lock:
        _cache[k] = pick
    print(f"[brain] {p}: {pick}" + (" (seeing)" if vision else ""))
    return pick


def chat(messages, tools=None, max_tokens=400, vision=False):
    """One chat completion with whichever AI is set up. Returns the reply message."""
    import urllib.error
    p = provider()
    if not p:
        raise RuntimeError("no AI key: open the setup page")
    cfg = PROVIDERS[p]
    model = model_for(p, vision)
    body = {"model": model, "messages": messages, "max_tokens": max_tokens}
    if tools:
        body["tools"] = tools
    if "gpt-oss" in model or p == "gemini":
        body["reasoning_effort"] = "low"       # think a little, answer fast
        body["max_tokens"] = max(max_tokens, 1500) if "gpt-oss" in model else max_tokens
    for attempt in range(3):
        try:
            r = _http(cfg["base"] + "/chat/completions", body, os.environ[cfg["key"]])
            msg = r["choices"][0]["message"]
            msg.pop("reasoning", None)
            msg.pop("reasoning_content", None)
            return msg
        except urllib.error.HTTPError as e:
            if e.code == 404 and attempt == 0:       # model gone: pick again
                with _lock:
                    _cache.pop((p, vision), None)
                body["model"] = model_for(p, vision)
                continue
            if e.code != 429 or attempt == 2:
                raise
            peek = e.read() or b""
            e.read = lambda b=peek: b
            if b"insufficient_quota" in peek:
                raise
            wait = float(e.headers.get("retry-after") or 0) or (4 * (attempt + 1))
            print(f"[brain] {p} busy, retrying in {wait:.0f}s")
            time.sleep(min(wait, 20))


def name():
    return {"groq": "Groq", "openai": "OpenAI", "gemini": "Gemini"}.get(provider() or "", "the AI")
