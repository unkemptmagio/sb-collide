# a1/search.py: coordinate descent with the C++ skin metric (fast.py). objective = (solved + added) / anim + 0.5 * jerk penalty
import sys, os, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fast
H = fast.H
GRID = dict(finger_w=[0.5, 0.75, 1, 1.5, 2], finger_r=[1, 1.6, 2.5, 3.5], max_reach_cm=[6, 8, 10, 12, 16], sep_strength=[1, 1.25, 1.5, 2], pad=[6, 8, 10, 12],
            pin_dist=[3, 5, 8], sep_rate=[4, 6, 10, 20], max_spine_deg=[6, 8, 12], arm_swivel_deg=[60, 80, 100])
def obj(rows):
    a = sum(v[4] for _, v in rows); s = sum(v[5] for _, v in rows); add = sum(max(0, v[5] - v[4]) for _, v in rows)
    jr = sum(max(0, v[3] / max(v[2], 1e-3) - 1) for _, v in rows) / len(rows)
    return (s + add) / a + 0.5 * jr, s, add, jr
def ev(p):
    import io, contextlib
    best = json.load(open(os.path.join(fast.O, "best.json")))
    keys = sorted(f[:-11] for f in os.listdir(fast.C) if f.endswith("_300_both.m.bin"))
    from multiprocessing.pool import ThreadPool
    with ThreadPool(12) as t: rows = t.map(fast.run, [(os.path.join(H, "replay_f.exe"), k, dict(best, **p)) for k in keys])
    return obj(rows)
if __name__ == "__main__":
    cur = json.loads(sys.argv[1]) if len(sys.argv) > 1 else {}
    c0 = ev(cur); print("start", cur, "obj %.4f solved %.0f added %.0f jerk %.3f" % c0, flush=True)
    best_o = c0[0]
    for rnd in range(int(os.environ.get("ROUNDS", 1))):
        for k, vals in GRID.items():
            for v in vals:
                if cur.get(k) == v: continue
                t = dict(cur, **{k: v}); o = ev(t)
                print("  %s=%g obj %.4f solved %.0f added %.0f jerk %.3f%s" % (k, v, *o, "  *" if o[0] < best_o - 1e-4 else ""), flush=True)
                if o[0] < best_o - 1e-4: best_o, cur = o[0], t
        print("round", rnd, "best", cur, "%.4f" % best_o, flush=True)
    json.dump(cur, open(os.path.join(H, "search_best.json"), "w"))
