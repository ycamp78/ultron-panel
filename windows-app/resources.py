#!/usr/bin/env python3
"""Writes resource_windows_amd64.syso: the program's icon, version and manifest."""
import io, struct, sys
from PIL import Image, ImageDraw
ver = [int(x) for x in (sys.argv[1] + ".0.0.0").split(".")[:4]]

def icon(n):
    k = 4; im = Image.new("RGBA", (n*k, n*k)); d = ImageDraw.Draw(im); u = n*k/64
    d.rounded_rectangle((0, 0, n*k-1, n*k-1), 14*u, fill=(10, 14, 20, 255))
    for x in (21, 43): d.ellipse(((x-9)*u, 13*u, (x+9)*u, 41*u), fill=(79, 143, 247, 255))
    d.arc((20*u, 34*u, 44*u, 53*u), 30, 150, fill=(79, 143, 247, 255), width=max(1, int(4*u)))
    b = io.BytesIO(); im.resize((n, n), Image.LANCZOS).save(b, "PNG"); return b.getvalue()

sizes = [16, 24, 32, 48, 64, 128, 256]; pngs = [icon(n) for n in sizes]
group = struct.pack("<HHH", 0, 1, len(sizes)) + b"".join(struct.pack("<BBBBHHIH", n & 255, n & 255, 0, 0, 1, 32, len(p), i+1) for i, (n, p) in enumerate(zip(sizes, pngs)))
manifest = b'''<?xml version="1.0" encoding="UTF-8" standalone="yes"?><assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0"><trustInfo xmlns="urn:schemas-microsoft-com:asm.v3"><security><requestedPrivileges><requestedExecutionLevel level="asInvoker" uiAccess="false"/></requestedPrivileges></security></trustInfo><application xmlns="urn:schemas-microsoft-com:asm.v3"><windowsSettings><dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2</dpiAwareness></windowsSettings></application></assembly>'''
def node(key, val=b"", typ=1, kids=(), vlen=None):
    b = struct.pack("<HHH", 0, len(val) if vlen is None else vlen, typ) + (key + "\0").encode("utf-16le")
    b += b"\0" * (-len(b) % 4) + val
    for c in kids: b += b"\0" * (-len(b) % 4) + c
    return struct.pack("<H", len(b)) + b[2:]
def s(k, v): return node(k, (v + "\0").encode("utf-16le"), 1, (), len(v) + 1)
v = ".".join(map(str, ver)); ms, ls = ver[0] << 16 | ver[1], ver[2] << 16 | ver[3]
fixed = struct.pack("<13I", 0xFEEF04BD, 0x10000, ms, ls, ms, ls, 0x3F, 0, 0x40004, 1, 0, 0, 0)
info = node("VS_VERSION_INFO", fixed, 0, [node("StringFileInfo", kids=[node("040904B0", kids=[s("FileDescription", "Altheon"), s("ProductName", "Altheon for Windows"), s("FileVersion", v), s("ProductVersion", v), s("OriginalFilename", "Altheon.exe")])]),
                                     node("VarFileInfo", kids=[node("Translation", struct.pack("<HH", 0x409, 1200), 0)])])
res = {3: {i+1: p for i, p in enumerate(pngs)}, 14: {1: group}, 16: {1: info}, 24: {1: manifest}}
# directory tree: type -> id -> language
nt, nn = len(res), sum(map(len, res.values()))
off_id = 16 + 8*nt; off_lang = off_id + sum(16 + 8*len(x) for x in res.values()); off_data = off_lang + 24*nn; off_raw = off_data + 16*nn
hdr = lambda n: struct.pack("<IIHHHH", 0, 0, 0, 0, 0, n)
A = hdr(nt); B = b""; C = b""; D = b""; R = b""; rel = []; k = 0
for t in sorted(res):
    A += struct.pack("<II", t, 0x80000000 | (off_id + len(B))); B += hdr(len(res[t]))
    for i in sorted(res[t]):
        B += struct.pack("<II", i, 0x80000000 | (off_lang + 24*k)); C += hdr(1) + struct.pack("<II", 0x409, off_data + 16*k)
        rel.append(off_data + 16*k); D += struct.pack("<IIII", off_raw + len(R), len(res[t][i]), 0, 0); R += res[t][i]; R += b"\0" * (-len(R) % 8); k += 1
raw = A + B + C + D + R
sec = 20 + 40; relp = sec + len(raw); sym = relp + 10*len(rel)
o = struct.pack("<HHIIIHH", 0x8664, 1, 0, sym, 1, 0, 0) + struct.pack("<8sIIIIIIHHI", b".rsrc", 0, 0, len(raw), sec, relp, 0, len(rel), 0, 0x40000040) + raw
o += b"".join(struct.pack("<IIH", r, 0, 3) for r in rel) + struct.pack("<8sIhHBB", b".rsrc", 0, 1, 0, 3, 0) + struct.pack("<I", 4)
open("resource_windows_amd64.syso", "wb").write(o)
