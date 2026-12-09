"""Lembar visual per klip: satu kotak per tracklet (crop wajah di frame tengahnya) + label hasil.
Dipakai untuk menetapkan ground truth tiap tracklet (asli/spoof, siapa) dengan mata.
Pemakaian: python3 tools/eval/tracklet_sheet.py <rekaman.nv12> <hasil.csv> <keluaran.png>
"""
import sys
import numpy as np
import pandas as pd
from PIL import Image, ImageDraw

video, csv, out = sys.argv[1:4]
raw = np.memmap(video, dtype=np.uint8, mode="r")
w, h = np.frombuffer(raw[8:16].tobytes(), dtype=np.uint32)
w, h = int(w), int(h)
fb = w * h * 3 // 2

def frame_rgb(i):
    off = 16 + i * fb
    y = raw[off:off + w * h].reshape(h, w).astype(np.float32)
    uv = raw[off + w * h:off + fb].reshape(h // 2, w // 2, 2).astype(np.float32)
    u = uv[:, :, 0].repeat(2, 0).repeat(2, 1) - 128.0
    v = uv[:, :, 1].repeat(2, 0).repeat(2, 1) - 128.0
    yy = (y - 16.0) * 1.164
    r = yy + 1.793 * v
    g = yy - 0.213 * u - 0.533 * v
    b = yy + 2.112 * u
    return np.clip(np.stack([r, g, b], -1), 0, 255).astype(np.uint8)

df = pd.read_csv(csv, dtype={"nrp": str})
df = df[df.tracklet_id >= 0]
tiles = []
for tid, g in df.groupby("tracklet_id"):
    g = g.sort_values("frame")
    final = g.status.iloc[-1]
    nrp = g.nrp.dropna().iloc[-1] if g.nrp.notna().any() else ""
    # frame dengan kotak terbesar = tampilan wajah paling jelas
    row = g.loc[(g.x2 - g.x1).idxmax()]
    img = frame_rgb(int(row.frame))
    cx, cy = (row.x1 + row.x2) / 2, (row.y1 + row.y2) / 2
    s = max(row.x2 - row.x1, row.y2 - row.y1) * 1.8 + 20
    box = [int(max(0, cx - s)), int(max(0, cy - s)), int(min(w, cx + s)), int(min(h, cy + s))]
    crop = Image.fromarray(img).crop(box).resize((200, 200))
    d = ImageDraw.Draw(crop)
    d.rectangle([0, 0, 199, 34], fill=(0, 0, 0))
    d.text((3, 2), f"t{tid} {final} f{int(g.frame.min())}-{int(g.frame.max())}", fill=(255, 255, 0))
    d.text((3, 18), f"{nrp} w{int(row.x2 - row.x1)} f{int(row.frame)}", fill=(255, 255, 255))
    tiles.append(crop)
cols = 6
rows = (len(tiles) + cols - 1) // cols
sheet = Image.new("RGB", (cols * 200, rows * 200), (40, 40, 40))
for i, t in enumerate(tiles):
    sheet.paste(t, ((i % cols) * 200, (i // cols) * 200))
sheet.save(out)

# Juga simpan 4 frame penuh (diperkecil) dengan semua kotak, untuk melihat konteks adegan.
frames = sorted(df.frame.unique())
picks = [frames[int(len(frames) * q)] for q in (0.15, 0.4, 0.6, 0.85)]
full = []
for f in picks:
    im = Image.fromarray(frame_rgb(int(f)))
    d = ImageDraw.Draw(im)
    for _, r in df[df.frame == f].iterrows():
        col = {"Identified": (0, 255, 0), "Spoof": (255, 0, 0), "Live": (0, 160, 255)}.get(r.status, (255, 255, 0))
        d.rectangle([r.x1, r.y1, r.x2, r.y2], outline=col, width=3)
        d.text((r.x1, max(0, r.y1 - 12)), f"t{int(r.tracklet_id)}", fill=col)
    d.text((10, 10), f"frame {f}", fill=(255, 255, 255))
    full.append(im.resize((640, 360)))
grid = Image.new("RGB", (1280, 720))
for i, im in enumerate(full):
    grid.paste(im, ((i % 2) * 640, (i // 2) * 360))
grid.save(out.replace(".png", "_adegan.png"))
print("ok", len(tiles), "tracklet")
