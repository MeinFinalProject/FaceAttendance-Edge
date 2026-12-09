"""Tabel perbandingan hasil sweep parameter (jalankan setelah sweep.bat)."""
import json
import subprocess
import sys

tags = sys.argv[1:] or ["w0", "w40", "w60", "w80", "w100", "w60_t35", "w80_t35"]
print(f"{'tag':10} {'ident':>7} {'salahID':>7} {'dup':>4} {'APCER':>7} {'BPCER':>7} {'real_dec':>8} {'att_dec':>7}")
for tag in tags:
    subprocess.run([sys.executable, "tools/eval/metrics.py", tag, "--quiet"], check=True)
    m = json.load(open(f"data/analysis/metrics_{tag}.json"))
    found = sum(len(v["identified"]) for v in m["persons"].values())
    present = sum(v["present"] for v in m["persons"].values())
    wrong = m["wrong_identity_tracklets"] + sum(len(v["false_identity"]) for v in m["persons"].values())
    print(f"{tag:10} {found:>3}/{present:<3} {wrong:>7} {m['duplicates']:>4} {m['APCER_tracklet']:>7.3f} "
          f"{m['BPCER_tracklet']:>7.3f} {m['real_decided']:>8} {m['attack_decided']:>7}")
