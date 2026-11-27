# diag5.py: which solver part makes a scene worse? tuned settings with one part switched off at a time.
#   python diag5.py KEY [KEY...]
import sys, json, os
from multiprocessing import Pool
import tune, multi

V = {"tuned": {}, "no spine/head": dict(max_spine_deg=0, max_head_deg=0), "no limbs": dict(max_reach_cm=0, arm_swivel_deg=0, leg_swivel_deg=0),
     "no arm swivel": dict(arm_swivel_deg=0), "no leg swivel": dict(leg_swivel_deg=0), "no reach": dict(max_reach_cm=0), "no hand guard": dict(guard=0)}

if __name__ == "__main__":
    tune.low_priority()
    best = json.load(open(os.path.join(tune.OUT, "best.json")))
    jobs = [(k, lab, dict(best, **v)) for k in sys.argv[1:] for lab, v in V.items()]
    with Pool(7) as pool: rows = pool.map(multi.run, [(k, "both", p) for k, _, p in jobs])
    for (k, lab, _), r in zip(jobs, rows): print("%-24s %-16s %6.0f -> %6.0f" % (k[:24], lab, r["ov0"], r["ov1"]))
