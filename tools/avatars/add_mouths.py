#!/usr/bin/env python3
"""
Mouth shapes for real lip sync (closed / E / A / O per character).

Give it the downloaded mouth-shape images in any order and size (the generator
may reframe them): each is matched to the character's portrait, aligned, and only
the mouth area is blended onto the portrait, so nothing but the lips moves.

    python3 add_mouths.py <folder with the downloads> [--media ../../services/vision-service/stage/media]

Writes <who>_m0.jpg (closed) .. <who>_m3.jpg (wide open) next to the portraits, plus a
contact sheet mouths_sheet.jpg to check. Which shape and which character each
download is gets worked out automatically (portrait match + mouth openness).
"""
import argparse, glob, os, sys
import cv2
import numpy as np

WHO = ["altheon", "buddy", "bob", "faye", "maya", "cassie"]


def align(img, ref):
    """Warp img onto ref (similarity transform from ORB matches). Returns (warped, inlier score)."""
    orb = cv2.ORB_create(4000)
    g1, g2 = cv2.cvtColor(img, cv2.COLOR_BGR2GRAY), cv2.cvtColor(ref, cv2.COLOR_BGR2GRAY)
    k1, d1 = orb.detectAndCompute(g1, None)
    k2, d2 = orb.detectAndCompute(g2, None)
    if d1 is None or d2 is None:
        return None, 0
    m = cv2.BFMatcher(cv2.NORM_HAMMING, crossCheck=True).match(d1, d2)
    m = sorted(m, key=lambda x: x.distance)[:600]
    if len(m) < 12:
        return None, 0
    a = np.float32([k1[x.queryIdx].pt for x in m]); b = np.float32([k2[x.trainIdx].pt for x in m])
    M, inl = cv2.estimateAffinePartial2D(a, b, method=cv2.RANSAC, ransacReprojThreshold=4)
    if M is None:
        return None, 0
    return cv2.warpAffine(img, M, (ref.shape[1], ref.shape[0]), flags=cv2.INTER_AREA, borderMode=cv2.BORDER_REPLICATE), int(inl.sum())


def mouth_box(ref, shapes):
    """Where the lips are: the area that changes most between the aligned shapes (lower-middle of the face)."""
    H, W = ref.shape[:2]
    g = [cv2.cvtColor(s, cv2.COLOR_BGR2GRAY).astype(np.float32) for s in shapes]
    diff = np.zeros((H, W), np.float32)
    for i in range(len(g)):
        for j in range(i + 1, len(g)):
            diff += np.abs(g[i] - g[j])
    diff = cv2.GaussianBlur(diff, (25, 25), 0)
    mask = np.zeros_like(diff); mask[int(H * .45):int(H * .85), int(W * .33):int(W * .67)] = 1   # lips: lower middle of a centred portrait
    diff *= mask
    cy, cx = np.unravel_index(diff.argmax(), diff.shape)
    return int(cx), int(cy), int(W * .14), int(H * .10)


def blend(ref, shape, box):
    cx, cy, rx, ry = box
    m = np.zeros(ref.shape[:2], np.float32)
    cv2.ellipse(m, (cx, cy), (rx, ry), 0, 0, 360, 1, -1)
    m = cv2.GaussianBlur(m, (0, 0), sigmaX=rx * .25)[..., None]
    # match the shape's colours to the portrait around the mouth, so the seam disappears
    ring = (m[..., 0] > .02) & (m[..., 0] < .4)
    out = shape.astype(np.float32)
    if ring.any():
        out += ref[ring].mean(0) - shape[ring].mean(0)
    return np.clip(ref * (1 - m) + out * m, 0, 255).astype(np.uint8)


def openness(img, box):
    cx, cy, rx, ry = box
    roi = cv2.cvtColor(img[cy - ry // 2:cy + ry // 2, cx - rx // 2:cx + rx // 2], cv2.COLOR_BGR2GRAY)
    return float((roi < 60).mean()), float(roi.shape[1] and (roi < 60).any(0).mean())   # dark area, dark width


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("downloads")
    ap.add_argument("--media", default=os.path.join(os.path.dirname(__file__), "../../services/vision-service/stage/media"))
    a = ap.parse_args()
    refs = {w: cv2.imread(os.path.join(a.media, w + ".jpg")) for w in WHO}
    files = [f for f in glob.glob(os.path.join(a.downloads, "*")) if f.lower().endswith((".jpg", ".jpeg", ".png", ".webp")) and "mouths_sheet" not in f]
    per = {w: [] for w in WHO}
    for f in files:
        img = cv2.imread(f)
        if img is None:
            continue
        best = max(((w,) + align(img, r) for w, r in refs.items()), key=lambda t: t[2])
        if best[1] is None or best[2] < 25:
            print("?? can't match", os.path.basename(f)); continue
        per[best[0]].append((f, best[1]))
        print(f"{os.path.basename(f)} -> {best[0]} ({best[2]} matches)")
    tiles = []
    for w, items in per.items():
        if len(items) < 2:
            if items: print(f"{w}: only {len(items)} shape(s), skipped")
            continue
        box = mouth_box(refs[w], [im for _, im in items])
        # from closed to wide open: m0 (closed) .. m3 (wide "ah"); the page picks one by how loud the voice is
        scored = sorted(((openness(im, box)[0], f, im) for f, im in items), key=lambda s: s[0])
        row = []
        for n, (op, f, im) in enumerate(scored[:4]):
            out = blend(refs[w], im, box)
            cv2.imwrite(os.path.join(a.media, f"{w}_m{n}.jpg"), out, [cv2.IMWRITE_JPEG_QUALITY, 88])
            t = cv2.resize(out, (200, 200)); cv2.putText(t, f"{w} m{n}", (6, 20), 0, .55, (0, 255, 255), 1); row.append(t)
            print(f"  {w}_m{n}.jpg  <- {os.path.basename(f)}")
        while len(row) < 4: row.append(np.zeros((200, 200, 3), np.uint8))
        tiles.append(np.hstack(row))
    if tiles:
        cv2.imwrite(os.path.join(a.downloads, "mouths_sheet.jpg"), np.vstack(tiles))
        print("check:", os.path.join(a.downloads, "mouths_sheet.jpg"))


if __name__ == "__main__":
    main()
