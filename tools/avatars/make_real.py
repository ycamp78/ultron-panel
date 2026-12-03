# Turn one photographic portrait into the 5 avatar frames (240x240 JPEG):
# 0 eyes open, 1 blink, 2..4 mouth open small/medium/wide.
# usage: python3 make_real.py <portrait> <who> <out_dir> ex1 ey1 ex2 ey2 mx my mw
#   (ex,ey) eye centres, (mx,my) centre of the closed lips, mw mouth width — in portrait pixels.
import sys, pathlib, numpy as np
from PIL import Image, ImageFilter, ImageDraw
src, who, out = sys.argv[1], sys.argv[2], pathlib.Path(sys.argv[3]); out.mkdir(parents=True, exist_ok=True)
ex1, ey1, ex2, ey2, mx, my, mw = map(float, sys.argv[4:11])
im = Image.open(src).convert("RGB")
ed = ((ex2-ex1)**2 + (ey2-ey1)**2) ** .5
cx, cy = (ex1+ex2)/2*.6 + mx*.4, (ey1+ey2)/2*.55 + my*.45
side = ed * 4.3
box = (cx-side/2, cy-side/2 - ed*.15, cx+side/2, cy+side/2 - ed*.15)
S = 480                                                    # work at 2x, save at 240
k = S/side
base = im.crop(tuple(int(round(v)) for v in box)).resize((S, S), Image.LANCZOS)
def P(x, y): return ((x-box[0])*k, (y-box[1])*k)
E1, E2, M = P(ex1, ey1), P(ex2, ey2), P(mx, my); EW = ed*k*.42; MW = mw*k
A = np.asarray(base).astype(np.float32)

def feather(w, h, cxx, cyy, rx, ry, soft):
    yy, xx = np.mgrid[0:h, 0:w]
    d = ((xx-cxx)/rx)**2 + ((yy-cyy)/ry)**2
    return np.clip((1.15 - d) / soft, 0, 1)

def blink(a):
    a = a.copy(); H, W = a.shape[:2]
    for (x, y) in (E1, E2):
        rx, ry = EW*.52, EW*.27
        # eyelid skin: the band just above the eye, stretched down over it
        y0 = int(y - ry*2.6); y1 = int(y - ry*1.15)
        x0, x1 = int(x - rx*1.2), int(x + rx*1.2)
        band = a[y0:y1, x0:x1]
        lid = np.asarray(Image.fromarray(band.astype(np.uint8)).resize((x1-x0, int(ry*2.6)), Image.BICUBIC)).astype(np.float32)*0.93
        ly0 = int(y - ry*1.3)
        m = feather(x1-x0, lid.shape[0], (x1-x0)/2, ry*1.35, rx*1.0, ry*1.05, .22)[..., None]
        reg = a[ly0:ly0+lid.shape[0], x0:x1]
        a[ly0:ly0+lid.shape[0], x0:x1] = reg*(1-m) + lid*m
        # lash line where the lids meet
        L = Image.new("L", (W, H), 0); d = ImageDraw.Draw(L)
        d.arc((x-rx*.92, y-ry*1.0, x+rx*.92, y+ry*.55), 15, 165, fill=255, width=max(2, int(ry*.22)))
        L = np.asarray(L.filter(ImageFilter.GaussianBlur(max(.8, ry*.07)))).astype(np.float32)[..., None]/255*.85
        a = a*(1-L) + np.array([35, 25, 22], np.float32)*L
    return a

def mouth(a, amt):
    H, W = a.shape[:2]; a = a.copy()
    x, y = M; half = MW/2
    open_px = amt * MW * .24
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    across = np.clip(1 - ((xx-x)/(half*1.05))**2, 0, 1) ** .7           # strongest in the middle
    below = yy > y
    fall = np.clip(1 - (yy - y)/(MW*1.6), 0, 1)                           # chin moves less further down
    dy = np.where(below, open_px*across*fall**.5, 0)
    sy = np.clip(yy - dy, 0, H-1)
    # sample (simple vertical warp)
    a2 = a[sy.astype(int), xx.astype(int)]
    # mouth interior where pixels were pulled from above the lip line
    gap = below & (yy - y < open_px*across) & (across > 0)
    t = np.clip((yy - y)/np.maximum(open_px*across, 1), 0, 1)
    inner = np.stack([48-30*t, 18-10*t, 18-10*t], -1)
    if amt > .5:                                                          # upper teeth for a wider mouth
        tw = np.clip(1 - t/.2, 0, 1) * np.clip(1 - (np.abs(xx-x)/(half*.6))**2, 0, 1) * .55
        inner = inner*(1-tw[..., None]) + np.array([175, 165, 155], np.float32)*tw[..., None]
    g = gap.astype(np.float32)
    g = np.asarray(Image.fromarray((g*255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(max(1, MW*.02)))).astype(np.float32)[..., None]/255
    return a2*(1-g) + inner*g

frames = [A, blink(A), mouth(A, .35), mouth(A, .7), mouth(A, 1.0)]
for i, f in enumerate(frames):
    img = Image.fromarray(np.clip(f, 0, 255).astype(np.uint8)).resize((240, 240), Image.LANCZOS)
    img.save(out/f"{who}_{i}.jpg", quality=88, optimize=True, subsampling=2)
print("wrote", who)
