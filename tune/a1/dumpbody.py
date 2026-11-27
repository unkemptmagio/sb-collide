# a1/dumpbody.py: dump the offline skin model (tools/hands.sb_body, what tune.py scores with) per role + the partner role of every scene,
# so the C++ replay (replay_a1) can compute the SAME overlap metric in seconds.
import sys, os, json, struct
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import numpy as np, tune
H = os.path.dirname(os.path.abspath(__file__))
if __name__ == "__main__":
    for role in ("eve", "adam", "tachy"):
        names = list(json.load(open(os.path.join(tune.SCENES, "B_B_ACG_494", "300_eve.json")))["names"]) if False else None
        whole = tune.hd.sb_body(role, full=True); nm = whole["names"]
        parts = [(nm[i], c, U, r) for i, c, U, r in whole["body"] if nm[i] not in tune.SKIP]
        with open(os.path.join(H, "skin_%s.bin" % role), "wb") as fh:
            fh.write(struct.pack("<i", len(parts)))
            for n, c, U, r in parts:
                k = max(1, len(r) // tune.NPTS); U2, r2 = np.asarray(U)[::k], np.asarray(r)[::k]   # == parts_of's subsample; the body test uses ALL dirs, so write both
                b = n.encode(); fh.write(struct.pack("<i", len(b)) + b + np.asarray(c, np.float32).tobytes() + struct.pack("<i", len(r)) + np.asarray(U, np.float32).tobytes() + np.asarray(r, np.float32).tobytes())
        print(role, len(parts), flush=True)
    roles = {}
    for f in sorted(os.listdir(tune.CACHE)):
        if f.endswith("_300.npz"): roles[f[:-4]] = str(np.load(os.path.join(tune.CACHE, f))["partner"])
    json.dump(roles, open(os.path.join(H, "roles.json"), "w"))
    print(len(roles), "scenes")
