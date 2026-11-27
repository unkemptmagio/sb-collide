# diag3.py: why does the solver make a scene worse? per-frame overlap and a one-parameter ablation from tuned back to default.
#   python diag3.py KEY [KEY...]
import sys, json, os
import numpy as np
from multiprocessing import Pool
import tune, multi

if __name__ == "__main__":
    tune.low_priority()
    best = json.load(open(os.path.join(tune.OUT, "best.json")))
    jobs = []
    for key in sys.argv[1:]:
        jobs += [(key, "default", dict(tune.DEFAULT)), (key, "tuned", dict(best))]
        for k in best:
            if best[k] != tune.DEFAULT.get(k): t = dict(best); t[k] = tune.DEFAULT[k]; jobs.append((key, "tuned but %s=%g" % (k, t[k]), t))
        jobs.append((key, "eve only, tuned", None))
    def go(j): pass
    with Pool(8) as pool:
        rows = pool.map(multi.run, [(k, "eve" if lab.startswith("eve only") else "both", p if p else dict(best)) for k, lab, p in jobs])
    for (key, lab, _), r in zip(jobs, rows):
        o0, o1 = r["ov0s"], r["ov1s"]; worse = o1 > o0 + 1
        print("%-28s %-28s mean %7.0f -> %7.0f  frames worse %3d/%d  peak %7.0f at f%d" % (key[:28], lab, o0.mean(), o1.mean(), worse.sum(), len(o1), o1.max(), o1.argmax() * tune.STEPM))
