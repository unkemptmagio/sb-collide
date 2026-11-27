# diag4.py: which body parts carry the overlap the solver adds? per-part skin depth at a frame, anim vs solved.
#   python diag4.py KEY FRAME [k=v ...]   (params on top of tune/out/best.json)
import sys, json, os
import numpy as np
import tune, multi
from body import _skin_n, TOL

key, fr = sys.argv[1], int(sys.argv[2])
P = json.load(open(os.path.join(tune.OUT, "best.json")))
for kv in sys.argv[3:]: k, v = kv.split("="); P[k] = float(v)
r = multi.run((key, "both", P))
Z = np.load(os.path.join(tune.CACHE, key + ".npz")); en, pn = list(Z["enames"]), list(Z["pnames"]); partner = str(Z["partner"])
ep, pp = tune.parts_of("eve", en), tune.parts_of(partner, pn); eb, pb = tune.body_of("eve", en), tune.body_of(partner, pn)
def per_part(ER, EP, PR, PP, f):
    out = {}
    for who, (Ra, Pa, parts, names), (Rb, Pb, body) in (("eve", (ER, EP, ep, en), (PR, PP, pb)), (partner, (PR, PP, pp, pn), (ER, EP, eb))):
        for i, loc in parts:
            d = _skin_n(Rb[f], Pb[f], Pa[f][i] + loc @ Ra[f][i].T, body)[0]
            s = float(np.clip(-d - TOL, 0, None).sum())
            if s > 1: out["%s %s" % (who, names[i])] = s
    return out
a = per_part(Z["ER"], Z["EP"], Z["PR"], Z["PP"], fr); b = per_part(*r["poses"], fr)
print("part (skin inside the other body)          anim   solved")
for k in sorted(set(a) | set(b), key=lambda k: -(b.get(k, 0) - a.get(k, 0))): print("%-40s %7.0f %8.0f" % (k, a.get(k, 0), b.get(k, 0)))
ER2, EP2, PR2, PP2 = r["poses"]; ih = en.index("Bip001-Head"); ipel = pn.index("Bip001-Pelvis")
print("head moved %.1f cm, partner pelvis moved %.1f cm, head-to-his-pelvis %.1f -> %.1f cm" % (np.linalg.norm(EP2[fr, ih] - Z["EP"][fr, ih]), np.linalg.norm(PP2[fr, ipel] - Z["PP"][fr, ipel]),
      np.linalg.norm(Z["EP"][fr, ih] - Z["PP"][fr, ipel]), np.linalg.norm(EP2[fr, ih] - PP2[fr, ipel])))
