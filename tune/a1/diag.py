# a1/diag.py: per body part skin overlap, animated vs solved, for given scene keys:  python a1/diag.py KEY [KEY...] [--p '{json}']
import sys, os, json
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import numpy as np, tune, multi
from body import _skin_n, TOL
multi.REPLAY2 = os.path.join(os.path.dirname(os.path.abspath(__file__)), os.environ.get("EXE", "replay_f.exe"))
def parts_ov(ER, EP, PR, PP, en, pn, partner, frames):
    ep, pp = tune.parts_of("eve", en), tune.parts_of(partner, pn); eb, pb = tune.body_of("eve", en), tune.body_of(partner, pn)
    out = {}
    for f in frames:
        for who, (R, P, parts, names, oR, oP, ob) in {"E": (ER[f], EP[f], ep, en, PR[f], PP[f], pb), "P": (PR[f], PP[f], pp, pn, ER[f], EP[f], eb)}.items():
            d = _skin_n(oR, oP, tune.world_pts(R, P, parts), ob)[0]; o = np.clip(-d - TOL, 0, None); k = 0
            for i, loc in parts:
                n = len(loc); out[(who, names[i])] = out.get((who, names[i]), 0) + o[k:k + n].sum() / len(frames); k += n
    return out
if __name__ == "__main__":
    args = sys.argv[1:]; p = {}
    if "--p" in args: i = args.index("--p"); p = json.loads(args[i + 1]); args = args[:i] + args[i + 2:]
    best = dict(json.load(open(os.path.join(tune.OUT, "best.json"))), **p)
    for key in args:
        r = multi.run((key, "both", best)); Z = np.load(os.path.join(tune.CACHE, key + ".npz")); en, pn = list(Z["enames"]), list(Z["pnames"])
        fr = list(range(0, len(Z["EP"]), tune.STEPM))
        a = parts_ov(Z["ER"], Z["EP"], Z["PR"], Z["PP"], en, pn, str(Z["partner"]), fr); s = parts_ov(*r["poses"], en, pn, str(Z["partner"]), fr)
        print(key, "total anim %.0f solved %.0f" % (sum(a.values()), sum(s.values())))
        for k in sorted(set(a) | set(s), key=lambda k: -(s.get(k, 0) - a.get(k, 0))):
            if abs(s.get(k, 0) - a.get(k, 0)) > 3: print("   %s %-22s %7.1f -> %7.1f" % (k[0], k[1], a.get(k, 0), s.get(k, 0)))
