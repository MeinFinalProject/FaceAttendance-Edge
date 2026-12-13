"""Ringkasan per tracklet dari CSV hasil replay/live (data/results/*.csv).

Untuk setiap tracklet: kapan muncul dan hilang, status akhir, kapan keputusan liveness
(Live/Spoof) dan identitas (Identified) diambil, NRP, kemiripan, dan waktu proses frame.
Pemakaian: python3 tools/eval/clip_report.py <hasil.csv> [fps=30]
"""
import sys

import pandas as pd

path = sys.argv[1]
fps = float(sys.argv[2]) if len(sys.argv) > 2 else 30.0
df = pd.read_csv(path, dtype={"nrp": str})

frames = df.groupby("frame")["process_ms"].first()
print(f"{path}\n  frame: {len(frames)}  process_ms mean {frames.mean():.1f}  p50 {frames.median():.1f}  "
      f"p95 {frames.quantile(.95):.1f}  max {frames.max():.1f}")

t = df[df.tracklet_id >= 0]
rows = []
for tid, g in t.groupby("tracklet_id"):
    g = g.sort_values("frame")
    first, last = int(g.frame.min()), int(g.frame.max())
    def first_frame(status):
        s = g[g.status == status]
        return int(s.frame.min()) if len(s) else None
    live, spoof, ident = first_frame("Live"), first_frame("Spoof"), first_frame("Identified")
    w = (g.x2 - g.x1)
    rows.append(dict(
        tracklet=tid, first=first, last=last, n_rows=len(g),
        final=g.status.iloc[-1],
        nrp=(g.nrp.dropna().iloc[-1] if g.nrp.notna().any() else ""),
        live_at=live, spoof_at=spoof, ident_at=ident,
        t_decide_s=(round((min(x for x in (live, ident, spoof) if x is not None) - first) / fps, 2)
                    if any(x is not None for x in (live, ident, spoof)) else None),
        t_ident_s=(round((ident - first) / fps, 2) if ident is not None else None),
        best_sim=round(g.similarity.max(), 3), final_live=round(g.live_score.iloc[-1], 2),
        face_w_med=round(w.median(), 0),
    ))
r = pd.DataFrame(rows)
pd.set_option("display.width", 220)
pd.set_option("display.max_columns", 30)
print(r.to_string(index=False))
ident = r[r.final == "Identified"]
dup = ident.groupby("nrp").size()
print("  Identified per NRP:", dict(dup))
print("  Duplikat (NRP tercatat >1 tracklet):", {k: v for k, v in dup.items() if v > 1})
