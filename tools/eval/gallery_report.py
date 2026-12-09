"""Analisis galeri pendaftaran: seberapa jauh orang yang sama vs orang berbeda.

Membaca data/enroll/<nrp>/embeddings.txt (5 pose per orang, sudah L2-normalized),
lalu menghitung:
  - genuine  : kemiripan antar pose milik orang yang SAMA
  - impostor : kemiripan antar pose milik orang BERBEDA
Hasilnya menunjukkan apakah similarity threshold tau = 0.40 aman untuk galeri ini.
"""
import itertools
import json
import sys
from pathlib import Path

import numpy as np

root = Path(sys.argv[1] if len(sys.argv) > 1 else "data")
tau = 0.40

people = {}
for d in sorted((root / "enroll").iterdir()):
    rows = [l.split() for l in (d / "embeddings.txt").read_text().splitlines() if l.strip()]
    people[d.name] = {r[0]: np.array(r[1:], dtype=np.float32) for r in rows}

genuine, impostor = [], []
per_person = {}
for nrp, poses in people.items():
    keys = list(poses)
    sims = {f"{a}-{b}": float(poses[a] @ poses[b]) for a, b in itertools.combinations(keys, 2)}
    genuine += list(sims.values())
    vs_frontal = {k: round(float(poses[k] @ poses["frontal"]), 3) for k in keys if k != "frontal"}
    per_person[nrp] = {"vs_frontal": vs_frontal, "min_pair": round(min(sims.values()), 3)}

closest = {}
for (n1, p1), (n2, p2) in itertools.combinations(people.items(), 2):
    best = max(float(a @ b) for a in p1.values() for b in p2.values())
    impostor += [float(a @ b) for a in p1.values() for b in p2.values()]
    for x, y in ((n1, n2), (n2, n1)):
        if best > closest.get(x, ("", -1.0))[1]:
            closest[x] = (y, round(best, 3))

g, i = np.array(genuine), np.array(impostor)
report = {
    "people": len(people),
    "genuine_pairs": len(g), "impostor_pairs": len(i),
    "genuine": {"min": round(g.min(), 3), "p5": round(np.percentile(g, 5), 3), "median": round(np.median(g), 3)},
    "impostor": {"max": round(i.max(), 3), "p99": round(np.percentile(i, 99), 3), "median": round(np.median(i), 3)},
    "genuine_below_tau": int((g < tau).sum()),
    "impostor_at_or_above_tau": int((i >= tau).sum()),
    "per_person": per_person,
    "closest_other_person": closest,
}
out = root / "analysis" / "gallery_report.json"
out.write_text(json.dumps(report, indent=2))
print(json.dumps({k: v for k, v in report.items() if k not in ("per_person",)}, indent=1))
for nrp, v in per_person.items():
    print(nrp, v["vs_frontal"], "closest:", closest[nrp])
