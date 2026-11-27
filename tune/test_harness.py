# test_harness.py: checks for the harness (run: python test_harness.py). About 1-4 minutes: the old Python metric needs ~100 s per scene.
#  1. C++ skin metric == the old Python metric (tune.metrics) on the animation (solver-output parity was checked once on all 253 scenes, see notes)
#  2. regression gate: identical run passes, a clearly worse run fails
#  3. config defaults parse, split is stable (every 5th held out)
import os, sys, json, subprocess
import numpy as np
import harness as H, tune

def main():
    exe, eh = H.ensure_exe(); keys = H.scene_keys(); fail = 0
    full = H.cfg_defaults(); assert full["sep_strength"] > 0 and "shape_pad_cm" in full, full
    params, _, okkeys = H.sim_params(exe, full)
    assert {"sep_strength", "shape_pad_cm", "pin_feet", "guard"} <= okkeys, okkeys
    assert H.pkey({"a": 1}) == H.pkey({"a": 1.0}), "cache key must not depend on int / float"
    sp = H.split_of(keys); assert abs(sum(v == "heldout" for v in sp.values()) - len(keys) / 5) < 0.06 * len(keys), "split size"
    assert H.split_of(keys[:100] + ["NEW_SCENE_x_1_300"] + keys[100:])[keys[150]] == sp[keys[150]], "split must not move when a scene is added"
    for key in [k for k in ("B_B_ACG_494_300", "B_B_CrabUnder_428_300") if k in keys] or keys[:2]:   # the Python metric takes about 100 s per scene
        binp, bodyp = H.ensure_inputs(key)
        pr = subprocess.run([exe, binp, bodyp] + ["%s=%g" % kv for kv in params.items()], capture_output=True, text=True); assert pr.returncode == 0, pr.stderr
        r = json.loads(pr.stdout)
        Z = np.load(os.path.join(H.CACHE, key + ".npz")); en, pn = list(Z["enames"]), list(Z["pnames"]); partner = str(Z["partner"])
        py0 = tune.metrics(Z["ER"], Z["EP"], Z["PR"], Z["PP"], en, pn, partner).mean()
        ok = abs(py0 - r["ov0"]) <= 0.01 * max(py0, 1) + 0.05
        print("%-26s anim overlap  python %.2f  c++ %.2f  %s" % (key, py0, r["ov0"], "ok" if ok else "MISMATCH")); fail += not ok
    # solver-side metrics: with the solver off (sep_strength=0, nothing can move) the output must equal the animation
    key = keys[0]; binp, bodyp = H.ensure_inputs(key)
    z = dict(params, sep_strength=0)
    pr = subprocess.run([exe, binp, bodyp] + ["%s=%g" % kv for kv in z.items()], capture_output=True, text=True); assert pr.returncode == 0, pr.stderr
    r = json.loads(pr.stdout)
    assert abs(r["ov1"] - r["ov0"]) < 1e-3 * max(r["ov0"], 1) and r["snap_bone_frames"] == 0 and r["max_corr_cm"] < 0.05 and abs(r["jerk1"] - r["jerk0"]) < 1e-4, ("zero-strength run changed the pose", r)
    print("zero-strength run leaves the pose alone: ok")
    # tuner objective charges for correction size; corrupt inputs make the exe fail loudly; empty gate cannot pass
    a = dict(ov0=10, ov1=5, jerk0=1, jerk1=1, max_corr_cm=2.0); b = dict(a, max_corr_cm=20.0)
    assert H.tuner_objective([b]) > H.tuner_objective([a]) + 0.1 and H.objective([a]) == H.objective([b]), "tuner_objective correction term"
    import tempfile
    bad = os.path.join(tempfile.gettempdir(), "sbc_trunc.body"); open(bad, "wb").write(open(bodyp, "rb").read()[:3000])
    pr = subprocess.run([exe, binp, bad], capture_output=True, text=True)
    try: assert pr.returncode == 1 and ("bad" in pr.stderr or "truncated" in pr.stderr), (pr.returncode, pr.stderr)
    finally: os.remove(bad)
    pr = subprocess.run([exe, binp, bodyp, "sep_strength=abc"], capture_output=True, text=True); assert pr.returncode == 2, "non-numeric value must be rejected"
    assert {"finger_w", "finger_r", "finger_max", "pin_reach_cm"} <= okkeys, "solver keys"
    print("tuner objective + corrupt input + bad value: ok")
    # gate
    rows = H.evaluate(_Serial(), keys[:6], params, exe, eh)
    S = H.summarize(rows, sp); base = {"meta": {"exe": eh}, "summary": S}
    _, f = H.diff(S, base); assert not f, f
    S2 = json.loads(json.dumps(S)); S2["all"]["total_ov1"] *= 1.05; _, f = H.diff(S2, base); assert "total_ov1" in f, f
    S3 = json.loads(json.dumps(S)); S3["all"]["worse_count"] += 3; _, f = H.diff(S3, base); assert "worse_count" in f, f
    print("gate: ok"); print("FAIL" if fail else "ALL OK"); return 1 if fail else 0

class _Serial:   # stands in for a Pool: same map() signature
    def map(self, f, it, chunksize=1): return [f(x) for x in it]

if __name__ == "__main__":
    sys.exit(main())
