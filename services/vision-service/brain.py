"""
Which AI does the thinking: Claude (Anthropic), Groq (free, no card), DeepSeek, OpenAI or Google Gemini.
They all answer in the same "chat completions" shape here (Claude is translated from its own
Messages API), so the rest of Altheon doesn't care which one is used.

Choice: ALTHEON_BRAIN = auto | claude | claude-sonnet | groq | deepseek | openai | gemini
(auto = the first key you have, in the order below). If the chosen one fails (no credit, key
refused, down), the next AI you have a key for answers instead.
"""

import json
import os
import threading
import time
import urllib.request

PROVIDERS = {
    "claude": {"key": "ANTHROPIC_API_KEY", "base": "https://api.anthropic.com/v1", "native": "anthropic",
               "models": ["claude-haiku-5-5"], "vision": ["claude-haiku-5-5"], "vision_hint": ("claude",)},
    "claude-sonnet": {"key": "ANTHROPIC_API_KEY", "base": "https://api.anthropic.com/v1", "native": "anthropic",
                      "models": ["claude-sonnet-5-5"], "vision": ["claude-sonnet-5-5"], "vision_hint": ("claude",)},
    "deepseek": {"key": "DEEPSEEK_API_KEY", "base": "https://api.deepseek.com",
                 "models": ["deepseek-flash", "deepseek-v4-pro"], "vision": [], "vision_hint": ()},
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
ORDER = ("claude", "groq", "deepseek", "openai", "gemini")
NAMES = {"claude": "Claude", "claude-sonnet": "Claude", "groq": "Groq", "deepseek": "DeepSeek", "openai": "OpenAI", "gemini": "Gemini"}


def install_user_agent():
    """Some AI services sit behind Cloudflare, which refuses Python's default "Python-urllib" (403, error 1010)."""
    o = urllib.request.build_opener()
    o.addheaders = [("User-Agent", "Altheon/6.6 (+https://github.com/ycamp78/ultron-panel)")]
    urllib.request.install_opener(o)


install_user_agent()
_cache, _lock = {}, threading.Lock()


def candidates(vision=False):
    """The AIs to try, best first: the chosen one, then every other one with a key."""
    want = (os.environ.get("ALTHEON_BRAIN") or "auto").lower()
    out = [want] if want in PROVIDERS else []
    out += [p for p in ORDER if p not in out and not (p == "claude" and "claude-sonnet" in out)]
    out = [p for p in out if os.environ.get(PROVIDERS[p]["key"])]
    if vision:
        out = [p for p in out if PROVIDERS[p]["vision"]]
    return out


def provider(vision=False):
    c = candidates(vision)
    return c[0] if c else None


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
    if cfg.get("native") == "anthropic":           # fixed choice: the newest Haiku (fast, cheap) or Sonnet
        with _lock:
            _cache[k] = prefs[0]
        return prefs[0]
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


def _to_anthropic(messages, tools, model, max_tokens):
    """OpenAI-style messages and tools -> a Claude Messages API request."""
    system, out = [], []

    def add(role, blocks):
        if out and out[-1]["role"] == role:
            out[-1]["content"] += blocks
        else:
            out.append({"role": role, "content": blocks})

    for m in messages:
        role, c = m.get("role"), m.get("content")
        if role in ("system", "developer"):
            system.append(c if isinstance(c, str) else " ".join(x.get("text", "") for x in c or []))
            continue
        blocks = []
        if isinstance(c, str) and c:
            blocks.append({"type": "text", "text": c})
        elif isinstance(c, list):
            for x in c:
                if x.get("type") == "text" and x.get("text"):
                    blocks.append({"type": "text", "text": x["text"]})
                elif x.get("type") == "image_url":
                    url = (x.get("image_url") or {}).get("url", "")
                    if url.startswith("data:"):
                        head, data = url.split(",", 1)
                        blocks.append({"type": "image", "source": {"type": "base64", "media_type": head[5:].split(";")[0], "data": data}})
                    elif url:
                        blocks.append({"type": "image", "source": {"type": "url", "url": url}})
        if role == "assistant":
            for tc in m.get("tool_calls") or []:
                try:
                    args = json.loads(tc["function"].get("arguments") or "{}")
                except ValueError:
                    args = {}
                blocks.append({"type": "tool_use", "id": tc["id"], "name": tc["function"]["name"], "input": args})
            if blocks:
                add("assistant", blocks)
        elif role == "tool":
            add("user", [{"type": "tool_result", "tool_use_id": m.get("tool_call_id", ""),
                          "content": c if isinstance(c, str) else json.dumps(c)}])
        elif blocks:
            add("user", blocks)
    if not out or out[0]["role"] != "user":
        out.insert(0, {"role": "user", "content": [{"type": "text", "text": "(start)"}]})
    body = {"model": model, "max_tokens": max(max_tokens, 300), "messages": out}
    if system:
        body["system"] = "\n\n".join(system)
    if tools:
        body["tools"] = [{"name": t["function"]["name"], "description": t["function"].get("description", ""),
                          "input_schema": t["function"].get("parameters") or {"type": "object", "properties": {}}} for t in tools]
    return body


def _from_anthropic(r):
    text = "".join(b.get("text", "") for b in r.get("content", []) if b.get("type") == "text").strip()
    calls = [{"id": b["id"], "type": "function", "function": {"name": b["name"], "arguments": json.dumps(b.get("input") or {})}}
             for b in r.get("content", []) if b.get("type") == "tool_use"]
    msg = {"role": "assistant", "content": text or None}
    if calls:
        msg["tool_calls"] = calls
    return msg


def _anthropic(body, key, timeout=60):
    req = urllib.request.Request("https://api.anthropic.com/v1/messages", data=json.dumps(body).encode(), method="POST",
                                 headers={"x-api-key": key, "anthropic-version": "2023-06-01", "Content-Type": "application/json",
                                          "User-Agent": "Altheon/6.7 (+https://github.com/ycamp78/ultron-panel)"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read() or b"{}")


def _chat_one(p, messages, tools, max_tokens, vision):
    import urllib.error
    cfg = PROVIDERS[p]
    model = model_for(p, vision)
    if cfg.get("native") == "anthropic":
        body = _to_anthropic(messages, tools, model, max_tokens)
    else:
        body = {"model": model, "messages": messages, "max_tokens": max_tokens}
        if tools:
            body["tools"] = tools
        if "gpt-oss" in model or p == "gemini":
            body["reasoning_effort"] = "low"       # think a little, answer fast
            body["max_tokens"] = max(max_tokens, 1500) if "gpt-oss" in model else max_tokens
    for attempt in range(3):
        try:
            if cfg.get("native") == "anthropic":
                return _from_anthropic(_anthropic(body, os.environ[cfg["key"]]))
            r = _http(cfg["base"] + "/chat/completions", body, os.environ[cfg["key"]])
            msg = r["choices"][0]["message"]
            msg.pop("reasoning", None)
            msg.pop("reasoning_content", None)
            return msg
        except urllib.error.HTTPError as e:
            if e.code == 404 and attempt == 0 and not cfg.get("native"):   # model gone: pick again
                with _lock:
                    _cache.pop((p, vision), None)
                body["model"] = model_for(p, vision)
                continue
            if e.code not in (429, 529) or attempt == 2:
                raise
            peek = e.read() or b""
            e.read = lambda b=peek: b
            if b"insufficient_quota" in peek:
                raise
            wait = float(e.headers.get("retry-after") or 0) or (4 * (attempt + 1))
            print(f"[brain] {p} busy, retrying in {wait:.0f}s")
            time.sleep(min(wait, 20))


def chat(messages, tools=None, max_tokens=400, vision=False):
    """One chat completion with whichever AI is set up (the next one if it fails). Returns the reply message."""
    c = candidates(vision)
    if not c:
        raise RuntimeError("no AI key: open the setup page")
    first_err = None
    for p in c:
        try:
            msg = _chat_one(p, messages, tools, max_tokens, vision)
            if first_err is not None:
                print(f"[brain] {NAMES[c[0]]} failed, {NAMES[p]} answered")
            return msg
        except Exception as e:
            print(f"[brain] {p} failed: {e}")
            if first_err is None:
                first_err = e
                try:                                  # keep the body readable for the error message
                    peek = e.read() or b""
                    e.read = lambda b=peek: b
                except Exception:
                    pass
    raise first_err


def name():
    return NAMES.get(provider() or "", "the AI")
