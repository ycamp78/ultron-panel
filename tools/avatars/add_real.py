# Add the "real" (photographic) faces to avatars.bin.
# usage: python3 add_real.py <frames_dir> <avatars.bin in> <avatars.bin out>
# frames_dir holds <who>_<0..4>.jpg (240x240): 0 open, 1 blink, 2..4 mouth small/medium/wide.
import struct, sys, pathlib
src, pin, pout = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])
b = pin.read_bytes(); assert b[:4] == b"UAV1"
n, size = struct.unpack("<HH", b[4:8]); HDR, ENT = 8, 32
old = []
for i in range(n):
    skin, who, fi, off, ln = struct.unpack("<12s8sB3xII", b[HDR+ENT*i:HDR+ENT*(i+1)])
    skin = skin.rstrip(b"\0")
    if skin == b"real": continue                       # replace earlier real faces
    old.append((skin, who.rstrip(b"\0"), fi, b[off:off+ln]))
new = []
for who in ["altheon","buddy","bob","faye","maya","cassie"]:
    for fi in range(5):
        f = src / f"{who}_{fi}.jpg"
        if f.exists(): new.append((b"real", who.encode(), fi, f.read_bytes()))
allf = old + new
out = b"UAV1" + struct.pack("<HH", len(allf), size)
base = HDR + ENT*len(allf); blob = b""
for skin, who, fi, data in allf:
    out += struct.pack("<12s8sB3xII", skin, who, fi, base+len(blob), len(data)); blob += data
pout.write_bytes(out + blob)
print(len(new), "real frames added,", len(allf), "frames,", len(out+blob)//1024, "KB")
