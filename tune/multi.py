# multi.py: does letting the partner move too (actor-agnostic participants) beat Eve-only separation?
# Uses tune.py's scene cache; shapes come from the game's physics assets (tune/shapes/*.json, dumped by the plugin).
#   python plugin/SBCollide/tune/multi.py [--sample N]
#   modes: eve   = only Eve moves, partner collides as his/her physics-asset shapes
#          both  = Eve and the partner both move, the correction split evenly
import sys, os, json, struct, subprocess, argparse
import numpy as np
from multiprocessing import Pool
import tune

HERE = os.path.dirname(os.path.abspath(__file__))
REPLAY2 = os.path.join(HERE, "replay2.exe")
SHAPES = {"eve": "DT_NudeBody_Heels.json", "adam": "CH_NPC_Adam_01_Body.json", "tachy": "CH_NPC_TachyNPC_Body.json"}


def shapes(role):
    return json.load(open(os.path.join(HERE, "shapes", SHAPES[role])))


def write_bin(path, actors, F, dt):
    """actors: list of (movable, names, parents, shapes, R[F,n,3,3], P[F,n,3])"""
    with open(path, "wb") as fh:
        fh.write(struct.pack("<i", len(actors)))
        for mv, names, parents, shp, R, P in actors:
            fh.write(struct.pack("<ii", int(mv), len(names)))
            for n, p in zip(names, parents): b = n.encode(); fh.write(struct.pack("<ii", int(p), len(b)) + b)
            fh.write(struct.pack("<i", len(shp)))
            for s in shp:
                b = s["bone"].encode(); fh.write(struct.pack("<i", len(b)) + b + struct.pack("<i", s["type"]))
                fh.write(np.array(s["c"] + s["q"] + [s["r"], s["half"]] + s["ext"], np.float32).tobytes())
        fh.write(struct.pack("<if", F, dt))
        for f in range(F):
            for mv, names, parents, shp, R, P in actors:
                fh.write(np.array([list(tune.q_xyzw(R[f, i])) + list(P[f, i]) for i in range(len(names))], np.float32).tobytes())


def run(args):
    key, mode, params = args
    Z = np.load(os.path.join(tune.CACHE, key + ".npz")); en, pn = list(Z["enames"]), list(Z["pnames"]); partner = str(Z["partner"])
    ER, EP, PR, PP = Z["ER"], Z["EP"], Z["PR"], Z["PP"]; F = EP.shape[0]
    binp = os.path.join(tune.CACHE, "%s_%s.m.bin" % (key, mode)); outp = os.path.join(tune.CACHE, "%s_%s_%d.m.out" % (key, mode, os.getpid()))
    if not os.path.exists(binp):
        scene, slot, _ = key.rsplit("_", 2)
        pparents = json.load(open(os.path.join(tune.SCENES, scene, "%s_%s.json" % (slot, partner))))["parents"]
        write_bin(binp, [(True, en, [int(x) for x in Z["eparents"]], shapes("eve"), ER, EP),
                         (mode == "both", pn, pparents, shapes(partner), PR, PP)], F, 1 / 30)
    r = subprocess.run([REPLAY2, binp, outp] + ["%s=%g" % kv for kv in params.items()], capture_output=True, text=True)
    if r.returncode: raise RuntimeError(r.stderr or r.stdout)
    nA, F2, nC, nL = map(int, r.stdout.split())
    raw = np.fromfile(outp, np.float32); os.remove(outp)
    nE, nP = len(en), len(pn); stat = 2 + nC + nL * 4
    per = nE * 7 + stat + nP * 7 + stat
    raw = raw.reshape(F2, per)
    E = raw[:, :nE * 7].reshape(F2, nE, 7); Pp = raw[:, nE * 7 + stat:nE * 7 + stat + nP * 7].reshape(F2, nP, 7)
    q2m = lambda B: np.array([[tune.q2m_xyzw(B[f, i, :4]) for i in range(B.shape[1])] for f in range(F2)])
    ER2, EP2, PR2, PP2 = q2m(E), E[:, :, 4:7].astype(float), q2m(Pp), Pp[:, :, 4:7].astype(float)
    ov0 = np.load(os.path.join(tune.CACHE, key + ".ov0.npy")) if os.path.exists(os.path.join(tune.CACHE, key + ".ov0.npy")) else tune.metrics(ER, EP, PR, PP, en, pn, partner)
    ov1 = tune.metrics(ER2, EP2, PR2, PP2, en, pn, partner)
    ie = [en.index(n) for n in tune.KEY if n in en]; ip = [pn.index(n) for n in tune.KEY if n in pn]
    return dict(key=key, mode=mode, ov0=float(ov0.mean()), ov1=float(ov1.mean()), ov0s=ov0, ov1s=ov1, poses=(ER2, EP2, PR2, PP2),
                jerk0=tune.accel(EP, ie) + tune.accel(PP, ip), jerk1=tune.accel(EP2, ie) + tune.accel(PP2, ip))


if __name__ == "__main__":
    tune.low_priority()
    ap = argparse.ArgumentParser(); ap.add_argument("--sample", type=int, default=24); a = ap.parse_args()
    keys = sorted(f[:-4] for f in os.listdir(tune.CACHE) if f.endswith(".npz"))
    rng = np.random.default_rng(7); sample = sorted(rng.choice(keys, min(a.sample, len(keys)), replace=False).tolist())
    ap2 = [float(x) for x in os.environ.get("PADS", "0").split(",")]
    with Pool(8) as pool:
        rows = pool.map(run, [(k, m, dict(tune.DEFAULT, pad=pd)) for k in sample for m in ("eve", "both") for pd in ap2])
    for r, (k, m, pd) in zip(rows, [(k, m, pd) for k in sample for m in ("eve", "both") for pd in ap2]): r["mode"] = "%s pad %g" % (m, pd)
    for m in sorted(set(r["mode"] for r in rows)):
        rs = [r for r in rows if r["mode"] == m]
        o0, o1 = sum(r["ov0"] for r in rs), sum(r["ov1"] for r in rs); j0, j1 = sum(r["jerk0"] for r in rs), sum(r["jerk1"] for r in rs)
        jp = np.mean([max(0, r["jerk1"] / max(r["jerk0"], 1e-3) - 1) for r in rs])
        print("%-5s overlap %.0f -> %.0f (%.0f%% left)  jerk %.3f -> %.3f  per-scene jerk penalty %.3f  objective %.4f" % (m, o0, o1, 100 * o1 / o0, j0, j1, jp, o1 / o0 + 0.5 * jp))
