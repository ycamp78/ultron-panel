# Add living-video clips to avatars.bin.
# usage: python3 add_live.py <clips.json> <avatars.bin in> <avatars.bin out> <work_dir>
# clips.json: {"altheon": {"idle": "a.mp4", "talk": "b.mp4", "crop": [x, y, side]}, ...}
#   crop = square (in the video's own pixels) around the face, same for both clips.
# Optional "mouth": per talking frame, how open the mouth is (0..1), for lip sync.
# Optional emotions: "laugh", "sad", "worry" (concerned), "smirk" (sarcastic), "flirt":
#   a short clip played once when the reply carries that emotion.
#   Stored as skins live_laugh / live_sad / live_worry / live_smirk.
# Each clip -> 240x240 JPEG frames at 10 fps, the end cross-faded into the start
# so it loops without a jump. Stored as skins "live_idle" / "live_talk".
import json, struct, subprocess, sys, pathlib, io
from PIL import Image
FPS, SECS, FADE, Q = 10, {"idle": 4.0, "talk": 5.0, "laugh": 2.4, "sad": 2.4, "worry": 2.4, "smirk": 2.4, "flirt": 2.4}, 6, 74
EMOTIONS = ("laugh", "sad", "worry", "smirk", "flirt")
EMO_FPS, EMO_SECS, EMO_Q = 8, 3.0, 68     # emotion clips: 3 s sampled at 8 fps (played at 10), smaller files
for e in EMOTIONS: SECS[e] = EMO_SECS
# "turn": turned toward the other character (looking to the left of the frame), a seamless
# loop used when two characters talk to each other. Usually the 540 px stage clip <who>_turnL.mp4
# with "turn_crop": [0, 0, 540]. Stored as skin live_turn.
SECS["turn"] = 4.0
cfg = json.load(open(sys.argv[1])); pin, pout = pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])
work = pathlib.Path(sys.argv[4]); work.mkdir(parents=True, exist_ok=True)

def frames(src, crop, secs, tag, loop=True, lean=False):
    x, y, s = crop; d = work / tag; d.mkdir(exist_ok=True)
    for f in d.glob("*.png"): f.unlink()
    fps, q = (FPS, Q) if loop and not lean else (EMO_FPS, EMO_Q)
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-ss", "0" if loop else "0.3", "-i", src, "-t", str(secs),
                    "-vf", f"fps={fps},crop={s}:{s}:{x}:{y},scale=240:240:flags=lanczos", str(d / "%03d.png")], check=True)
    ims = [Image.open(f).convert("RGB") for f in sorted(d.glob("*.png"))]
    if not loop:                                   # played once: last frames ease back to the first (neutral)
        n = len(ims)
        for k in range(4):
            ims[n - 4 + k] = Image.blend(ims[n - 4 + k], ims[0], (k + 1) / 5)
    n = len(ims)
    for k in range(FADE if loop else 0):           # loop seam: last frames fade into the first
        a = (k + 1) / (FADE + 1)
        ims[n - FADE + k] = Image.blend(ims[n - FADE + k], ims[k], a)
    out = []
    for im in ims:
        b = io.BytesIO(); im.save(b, "JPEG", quality=q, optimize=True, subsampling=2); out.append(b.getvalue())
    return out

b = pin.read_bytes(); assert b[:4] == b"UAV1"
n, size = struct.unpack("<HH", b[4:8]); HDR, ENT = 8, 32
ents = []
for i in range(n):
    skin, who, fi, off, ln = struct.unpack("<12s8sB3xII", b[HDR+ENT*i:HDR+ENT*(i+1)])
    if skin.rstrip(b"\0").startswith(b"live_"): continue
    ents.append((skin.rstrip(b"\0"), who.rstrip(b"\0"), fi, b[off:off+ln]))
added = 0
for who, c in cfg.items():
    for clip in ("idle", "talk") + EMOTIONS + ("turn",):
        if not c.get(clip): continue
        for fi, data in enumerate(frames(c[clip], c.get(clip + "_crop", c["crop"]), SECS[clip], f"{who}_{clip}",
                                         loop=clip not in EMOTIONS, lean=clip == "turn")):
            ents.append((f"live_{clip}".encode(), who.encode(), fi, data)); added += 1
    if c.get("mouth") and c.get("talk"):          # lip sync: how open the mouth is in each talking frame (0..255)
        ents.append((b"live_mouth", who.encode(), 0, bytes(max(0, min(255, round(v * 255))) for v in c["mouth"])))
out = b"UAV1" + struct.pack("<HH", len(ents), size)
base = HDR + ENT * len(ents); blob = b""
for skin, who, fi, data in ents:
    out += struct.pack("<12s8sB3xII", skin, who, fi, base + len(blob), len(data)); blob += data
pout.write_bytes(out + blob)
print(added, "video frames added,", len(ents), "frames in all,", len(out + blob) // 1024, "KB")
