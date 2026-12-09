"""Bandingkan wajah tracklet yang Identified dengan foto daftar (crop_frontal) NRP yang dipilih sistem.
Pemakaian: python3 tools/eval/identity_sheet.py <tag> <keluaran.png>
"""
import glob
import sys
import numpy as np
import pandas as pd
from PIL import Image, ImageDraw

tag, out = sys.argv[1], sys.argv[2]
rec = {"liveness": "liveness_20261209-151529", "rombongan": "rombongan_20261209-162825", "nyalip": "nyalip_20261209-164351"}

def frame_rgb(video, i):
    raw = np.memmap(video, dtype=np.uint8, mode="r")
    w, h = (int(x) for x in np.frombuffer(raw[8:16].tobytes(), dtype=np.uint32))
    fb = w * h * 3 // 2
    off = 16 + i * fb
    y = raw[off:off + w * h].reshape(h, w).astype(np.float32)
    uv = raw[off + w * h:off + fb].reshape(h // 2, w // 2, 2).astype(np.float32)
    u = uv[:, :, 0].repeat(2, 0).repeat(2, 1) - 128.0
    v = uv[:, :, 1].repeat(2, 0).repeat(2, 1) - 128.0
    yy = (y - 16.0) * 1.164
    rgb = np.stack([yy + 1.793 * v, yy - 0.213 * u - 0.533 * v, yy + 2.112 * u], -1)
    return Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8)), w, h

tiles = []
for clip, stem in rec.items():
    p = sorted(glob.glob(f"data/results/{clip}_*_hasil_{tag}_2*.csv"))[-1]
    d = pd.read_csv(p, dtype={"nrp": str})
    for tid, g in d[d.status == "Identified"].groupby("tracklet_id"):
        row = g.iloc[0]  # frame saat identitas terkunci
        img, w, h = frame_rgb(f"data/recordings/{stem}.nv12", int(row.frame))
        cx, cy = (row.x1 + row.x2) / 2, (row.y1 + row.y2) / 2
        s = max(row.x2 - row.x1, row.y2 - row.y1) * 0.9 + 8
        crop = img.crop((int(max(0, cx - s)), int(max(0, cy - s)), int(min(w, cx + s)), int(min(h, cy + s)))).resize((160, 160))
        ref = Image.open(f"data/enroll/{row.nrp}/crop_frontal.png").resize((160, 160))
        tile = Image.new("RGB", (320, 190), (30, 30, 30))
        tile.paste(crop, (0, 30)); tile.paste(ref, (160, 30))
        dr = ImageDraw.Draw(tile)
        dr.text((4, 2), f"{clip} t{tid} f{int(row.frame)} sim {row.similarity:.3f}", fill=(255, 255, 0))
        dr.text((4, 16), f"video                 daftar {row.nrp}", fill=(255, 255, 255))
        tiles.append(tile)
cols = 3
sheet = Image.new("RGB", (cols * 320, ((len(tiles) + cols - 1) // cols) * 190), (0, 0, 0))
for i, t in enumerate(tiles):
    sheet.paste(t, ((i % cols) * 320, (i // cols) * 190))
sheet.save(out)
print(len(tiles))
