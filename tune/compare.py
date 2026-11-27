# compare.py: score candidate settings on every scene with the fast harness. One line per candidate (all / train / heldout).
#   python compare.py '{"max_reach_cm": 4}' '{"max_reach_cm": 4, "shape_pad_cm": 13}'    (each is applied on top of the plugin defaults;
#   add --best to apply it on top of out/best_a2.json instead)
import sys, os, json
import harness as H

if __name__ == "__main__":
    H.start_log("compare")
    args = [x for x in sys.argv[1:] if x != "--best"]
    if any(x.startswith("--") for x in args): raise SystemExit("usage: compare.py [--best] json ...")
    exe, eh = H.ensure_exe(); base, _, okkeys = H.sim_params(exe, H.cfg_defaults())
    if "--best" in sys.argv:
        bj = json.load(open(os.path.join(H.OUT, "best_a2.json")))
        if set(bj) - okkeys: raise SystemExit("compare: best_a2.json has keys the replay does not simulate: %s" % sorted(set(bj) - okkeys))
        base.update(bj)
    keys = H.scene_keys(); split = H.split_of(keys)
    with H.make_pool() as pool:
        for c in args or ["{}"]:
            ov = {{"pad": "shape_pad_cm"}.get(k, k): v for k, v in json.loads(c).items()}
            bad = [k for k in ov if k not in okkeys]
            if bad: raise SystemExit("compare: not simulated offline (see replay_a2.exe --keys): %s" % ", ".join(bad))
            p = dict(base, **ov)
            rows = H.evaluate(pool, keys, p, exe, eh); S = H.summarize(rows, split)
            for w in ("all", "train", "heldout"):
                s = S[w]; print("%-34s %-7s obj %.4f  overlap %.0f  worse %d (>100: %d, max +%.0f)  jerk %.4f  step %.2fcm %.1fdeg" % (
                    c, w, s["objective"], s["total_ov1"], s["worse_count"], s["worse_gt100"], s["worst_added"], s["jerk_pen"], s["max_step_cm"], s["max_step_deg"]), flush=True)
