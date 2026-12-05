"""Builds services/vision-service/personas.json from the firmware sources, so the
Windows app speaks with exactly the same characters, temperaments and voices."""
import json, re, pathlib
R = pathlib.Path(__file__).resolve().parents[2]
src = (R / "components/altheon_persona/altheon_persona.c").read_text()
for h in (R / "components/altheon_persona").rglob("*.h"): src += "\n" + h.read_text()

def cstr(block):
    parts = re.findall(r'"((?:[^"\\]|\\.)*)"', block)
    return bytes("".join(parts), "utf-8").decode("unicode_escape").encode("latin-1").decode("utf-8")

WHO = ["ALTHEON", "BUDDY", "BOB", "FAYE", "MAYA", "CASSIE"]
out = {"characters": {}}
for w in WHO:
    m = re.search(r"PROMPT_%s\[\]\s*=\s*((?:\s*\"(?:[^\"\\]|\\.)*\")+)\s*;" % w, src)
    t = re.search(r"\[ALTHEON_PERSONA_%s\]\s*=\s*((?:\s*\"(?:[^\"\\]|\\.)*\")+)\s*,?\s*\n" % w,
                  src[src.index("TEMPERAMENT[ALTHEON_PERSONA_MAX]"):])
    out["characters"][w.lower()] = {"name": w.capitalize(), "prompt": cstr(m.group(1)) if m else "",
                                    "temperament": cstr(t.group(1)) if t else ""}
vh = (R / "components/altheon_audio/include/altheon_voices.h").read_text()
out["voices"] = [{"lang": l, "gender": g, "name": n, "id": i}
                 for l, g, n, i in re.findall(r'V\("([^"]+)",\s*\'(.)\',\s*"([^"]+)",\s*"([^"]+)"\)', vh)]
mc = (R / "main/altheon_main.c").read_text()
gender = {"altheon": "m", "buddy": "m", "bob": "m", "faye": "f", "maya": "f", "cassie": "f"}
slot = {"altheon": 2, "buddy": 0, "bob": 1, "faye": 0, "maya": 1, "cassie": 2}
for w, c in out["characters"].items():
    c["gender"], c["slot"] = gender[w], slot[w]
out["characters"]["altheon"]["voice"] = "JItBv0c3SHGKxlTNEGSy"
out["characters"]["bob"]["voice"] = "4x9rHVmxhXN4vFcpLFYv"
(R / "services/vision-service/personas.json").write_text(json.dumps(out, ensure_ascii=False, indent=1))
print({w: (len(c["prompt"]), len(c["temperament"])) for w, c in out["characters"].items()}, len(out["voices"]), "voices")
