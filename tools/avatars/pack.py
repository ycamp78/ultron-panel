# Render every skin's frames and pack them into avatars.bin for the panel.
import struct, io, json, pathlib
from playwright.sync_api import sync_playwright
from PIL import Image
OWN = {"sentinel":"#3d7bff","companion":"#19c3d6","portrait":"#b9c2cc","lumen":"#2fc36b","vector":"#ff3b30","oracle":"#9a6bff"}
TINT = ["orb","wireframe","holo"]
COL = {"altheon":"#3d7bff","buddy":"#19c3d6","bob":"#b9c2cc","faye":"#2fc36b","maya":"#ff3b30","cassie":"#9a6bff"}
FR = [dict(blink=0,mouth=0),dict(blink=1,mouth=0),dict(blink=0,mouth=.35),dict(blink=0,mouth=.7),dict(blink=0,mouth=1.0)]
jobs=[(k,"*",c) for k,c in OWN.items()]+[(k,w,c) for k in TINT for w,c in COL.items()]
entries=[]; blobs=b""
html='<html><head><meta charset=utf-8></head><body style="margin:0;background:#000"><script src="avatars.js"></script><div id=o style="width:240px;height:240px"></div></body></html>'
open(__import__("pathlib").Path(__file__).parent/"render.html","w").write(html)
with sync_playwright() as p:
    b=p.chromium.launch(); pg=b.new_page(viewport={"width":240,"height":240}); pg.goto((__import__("pathlib").Path(__file__).parent/"render.html").as_uri())
    for skin,who,col in jobs:
        for fi,st in enumerate(FR):
            st=dict(st,t=1.2,glow=.5)
            pg.evaluate("([k,s,c])=>document.getElementById('o').innerHTML=AltheonAvatars.avatarSVG(k,s,c)",[skin,st,col])
            png=pg.screenshot(clip={"x":0,"y":0,"width":240,"height":240})
            im=Image.open(io.BytesIO(png)).convert("RGB")
            bio=io.BytesIO(); im.save(bio,"JPEG",quality=86,optimize=True,progressive=False,subsampling=2)
            data=bio.getvalue()
            entries.append((skin,who,fi,len(blobs),len(data))); blobs+=data
    b.close()
HDR=8; ENT=32
out=b"UAV1"+struct.pack("<HH",len(entries),240)
base=HDR+ENT*len(entries)
for skin,who,fi,off,ln in entries:
    out+=struct.pack("<12s8sB3xII",skin.encode(),who.encode(),fi,base+off,ln)
out+=blobs
pathlib.Path("avatars.bin").write_bytes(out)
print(len(entries),"frames,",len(out)//1024,"KB")
