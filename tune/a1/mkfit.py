# a1/mkfit.py: capsules fitted to the offline skin model (per role) replace the physics-asset hard shapes -> a1/cache_fit/<key>_both.m.bin
# python a1/mkfit.py [pct]   (rpct = radius percentile of the point-to-axis distance, default 60)
import sys, os, json, struct
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import numpy as np, tune, multi
from multiprocessing import Pool
H = os.path.dirname(os.path.abspath(__file__)); OUT = os.path.join(H, os.environ.get("FITDIR", "cache_fit")); RP = float(sys.argv[1]) if len(sys.argv) > 1 else 60

def load_skin(role):
    out = {}; fh = open(os.path.join(H, "skin_%s.bin" % role), "rb"); n = struct.unpack("<i", fh.read(4))[0]
    for _ in range(n):
        l = struct.unpack("<i", fh.read(4))[0]; name = fh.read(l).decode(); c = np.array(struct.unpack("<3f", fh.read(12))); m = struct.unpack("<i", fh.read(4))[0]
        U = np.frombuffer(fh.read(12 * m), np.float32).reshape(m, 3).astype(float); r = np.frombuffer(fh.read(4 * m), np.float32).astype(float)
        out[name] = c + U * r[:, None]
    return out

def qz_to(a):
    z = np.array([0, 0, 1.0]); a = a / np.linalg.norm(a); d = float(z @ a)
    if d < -0.9999: return [1.0, 0, 0, 0]
    ax = np.cross(z, a); q = np.array([*ax, 1 + d]); q /= np.linalg.norm(q); return [float(x) for x in q]   # xyzw

def fit_role(role, old):
    skin = load_skin(role); out = []; seen = set()
    for s in old:
        b = s["bone"]
        if b in skin and b.startswith("Bip001-") and not any(k in b for k in ("Pelvis", "Hand", "Finger", "Toe")) and len(skin[b]) >= 8:
            X = skin[b]; m = X.mean(0); w, V = np.linalg.eigh(np.cov((X - m).T)); a = V[:, 2]
            t = (X - m) @ a; rho = np.linalg.norm((X - m) - t[:, None] * a, axis=1)
            r = float(np.percentile(rho, RP)); lo, hi = np.percentile(t, [3, 97]); h = max(0.0, (hi - lo) / 2 - r); mid = m + a * (lo + hi) / 2
            if b in seen: continue
            seen.add(b); out.append(dict(bone=b, type=0, c=[float(x) for x in mid], q=qz_to(a), r=r, half=float(h), ext=[0, 0, 0]))
        else: out.append(s)
    return out

def job(key):
    os.makedirs(OUT, exist_ok=True); path = os.path.join(OUT, key + "_both.m.bin")
    if os.path.exists(path): return key
    Z = np.load(os.path.join(tune.CACHE, key + ".npz")); en, pn = list(Z["enames"]), list(Z["pnames"]); partner = str(Z["partner"]); F = Z["EP"].shape[0]
    scene, slot, _ = key.rsplit("_", 2); pparents = json.load(open(os.path.join(tune.SCENES, scene, "%s_%s.json" % (slot, partner))))["parents"]
    multi.write_bin(path, [(True, en, [int(x) for x in Z["eparents"]], fit_role("eve", multi.shapes("eve")), Z["ER"], Z["EP"]),
                           (True, pn, pparents, fit_role(partner, multi.shapes(partner)), Z["PR"], Z["PP"])], F, 1 / 30)
    return key
if __name__ == "__main__":
    keys = sorted(f[:-4] for f in os.listdir(tune.CACHE) if f.endswith("_300.npz"))
    with Pool(6) as p: p.map(job, keys)
    print(len(keys), "written to", OUT)
