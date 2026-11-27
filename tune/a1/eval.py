# a1/eval.py: agent-1 evaluation driver (does not modify tune/*.py). Runs tune/a1/replay_a1.exe on every cached scene.
#   python tune/a1/eval.py ['{"param":val}' ...] [--csv out.csv] [--scenes substr]
import sys, os, json, argparse
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import numpy as np
from multiprocessing import Pool
import tune, multi
multi.REPLAY2 = os.path.join(os.path.dirname(os.path.abspath(__file__)), "replay_a1.exe")

def ev(args):
    key, params = args
    r = multi.run((key, "both", params))
    return dict(key=key, ov0=r["ov0"], ov1=r["ov1"], jerk0=r["jerk0"], jerk1=r["jerk1"])

if __name__ == "__main__":
    tune.low_priority()
    ap = argparse.ArgumentParser(); ap.add_argument("cands", nargs="*"); ap.add_argument("--csv"); ap.add_argument("--scenes", default="")
    a = ap.parse_args()
    best = json.load(open(os.path.join(tune.OUT, "best.json")))
    keys = sorted(f[:-4] for f in os.listdir(tune.CACHE) if f.endswith("_300.npz") and a.scenes in f)
    with Pool(max(1, os.cpu_count() - 2)) as pool:
        for c in (a.cands or ["{}"]):
            rows = pool.map(ev, [(k, dict(best, **json.loads(c))) for k in keys])
            w = [r["ov1"] - r["ov0"] for r in rows if r["ov1"] > r["ov0"] + 1]
            print("%-40s obj %.4f overlap %.0f (anim %.0f) worse %d (>100: %d, max %.0f) jerkpen %.3f" % (c, tune.objective([dict(r, slip=0) for r in rows]),
                  sum(r["ov1"] for r in rows), sum(r["ov0"] for r in rows), len(w), sum(x > 100 for x in w), max(w, default=0),
                  np.mean([max(0, r["jerk1"] / max(r["jerk0"], 1e-3) - 1) for r in rows])), flush=True)
            if a.csv:
                import csv
                with open(a.csv, "w", newline="") as fh:
                    wr = csv.writer(fh); wr.writerow(["scene", "anim", "solved", "jerk0", "jerk1"])
                    for r in rows: wr.writerow([r["key"], "%.1f" % r["ov0"], "%.1f" % r["ov1"], "%.4f" % r["jerk0"], "%.4f" % r["jerk1"]])
