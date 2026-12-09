"""Metrik tingkat tracklet dan tingkat orang dari hasil replay + label ground truth.

Masukan:
  data/analysis/ground_truth_tracklet.csv  (clip,tracklet,label[real|print|screen|unclear],identity,note)
  data/results/<clip>_..._hasil_*.csv      (hasil replay terbaru per klip)
  data/recordings/CATATAN_UJI_*.md         (daftar NRP yang hadir, diisi manual di PRESENT di bawah)
Keluaran: ringkasan di layar + data/analysis/metrics.json
"""
import glob
import json
from pathlib import Path

import pandas as pd

ROOT = Path("data")
PRESENT = {  # ground truth orang terdaftar yang benar-benar lewat (dari CATATAN_UJI_20261209.md)
    "liveness": ["3123600021", "3123600025", "3126640030"],
    "rombongan": ["3123600004", "3123600005", "3123600012", "3123600019", "3123600021", "3123600022", "3123600025"],
    "nyalip": ["3123600001", "3123600004", "3123600005", "3123600012", "3123600019", "3123600021", "3123600022", "3123600025"],
}

import sys

gt = pd.read_csv(ROOT / "analysis/ground_truth_tracklet.csv", dtype={"identity": str})
TAG = sys.argv[1] if len(sys.argv) > 1 else ""   # mis. "w60" untuk hasil sweep; kosong = hasil tanpa tag terbaru
rows, out = [], {}
for clip in PRESENT:
    pattern = f"results/{clip}_*_hasil_{TAG}_2*.csv" if TAG else f"results/{clip}_*_hasil_2*.csv"
    path = sorted(glob.glob(str(ROOT / pattern)))[-1]
    df = pd.read_csv(path, dtype={"nrp": str})
    df = df[df.tracklet_id >= 0]
    for tid, g in df.groupby("tracklet_id"):
        g = g.sort_values("frame")
        dec = g[g.status != "Pending"]
        w_dec = float((dec.x2 - dec.x1).iloc[0]) if len(dec) else None
        y1_dec = float(dec.y1.iloc[0]) if len(dec) else None
        rows.append(dict(clip=clip, tracklet=tid, final=g.status.iloc[-1],
                         nrp=g.nrp.dropna().iloc[-1] if g.nrp.notna().any() else "",
                         width_at_decision=w_dec, top_at_decision=y1_dec,
                         frames=len(g)))
r = pd.DataFrame(rows).merge(gt, on=["clip", "tracklet"], how="left")

real = r[r.label == "real"]
attack = r[r.label.isin(["print", "screen"])]
real_dec = real[real.final != "Pending"]
att_dec = attack[attack.final != "Pending"]
bpcer = (real_dec.final == "Spoof").mean()
apcer = att_dec.final.isin(["Live", "Identified"]).mean()

ident = r[r.final == "Identified"]
wrong_id = ident[(ident.identity.notna()) & (ident.identity != ident.nrp)]
persons = {}
for clip, nrps in PRESENT.items():
    got = set(ident[ident["clip"] == clip].nrp)
    persons[clip] = {"present": len(nrps), "identified": sorted(got & set(nrps)),
                     "false_identity": sorted(got - set(nrps))}
present = sum(v["present"] for v in persons.values())
found = sum(len(v["identified"]) for v in persons.values())

out = {
    "tag": TAG or "(tanpa tag)",
    "tracklets": len(r),
    "real_tracklets": len(real), "real_decided": len(real_dec),
    "BPCER_tracklet": round(float(bpcer), 3),
    "attack_tracklets": len(attack), "attack_decided": len(att_dec),
    "APCER_tracklet": round(float(apcer), 3),
    "attack_accepted": att_dec[att_dec.final.isin(["Live", "Identified"])][["clip", "tracklet", "label"]].values.tolist(),
    "persons": persons,
    "identification_rate": round(found / present, 3), "FNIR_person": round(1 - found / present, 3),
    "wrong_identity_tracklets": len(wrong_id),
    "duplicates": int((ident.groupby(["clip", "nrp"]).size() > 1).sum()),
}
by_w = real_dec.assign(spoof=real_dec.final == "Spoof").assign(
    bin=pd.cut(real_dec.width_at_decision, [0, 40, 80, 160, 2000], labels=["<40", "40-80", "80-160", ">=160"]))
out["real_spoof_rate_by_face_width"] = {
    str(k): {"n": int(len(v)), "spoof": int(v.spoof.sum())} for k, v in by_w.groupby("bin", observed=False)}
suffix = f"_{TAG}" if TAG else ""
(ROOT / f"analysis/metrics{suffix}.json").write_text(json.dumps(out, indent=2))
r.to_csv(ROOT / f"analysis/tracklets_labeled{suffix}.csv", index=False)
if "--quiet" not in sys.argv:
    print(json.dumps(out, indent=1))
    print(real_dec[["clip", "tracklet", "final", "nrp", "width_at_decision", "top_at_decision", "note"]].to_string(index=False))
