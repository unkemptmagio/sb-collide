# NOTE 2026-11-27: main() at the bottom is the new fast tuner (harness.py); legacy_main() is the old 8.4 h one. The helpers
# in between (prep, scenes, body_of, parts_of, metrics, accel ...) are still used by harness.py / multi.py / diag*.py.
# tune.py: automatic tuning of the in-game separation solver (../solver.hpp) over every built scene, offline.
# Each scene's animation (Eve + partner, the same clips the game plays) is fed frame by frame through replay.exe, which runs
# the exact solver the plugin runs. The result is scored with the offline full-body skin model (tools/hands.sb_body):
#   overlap   skin depth past the model's tolerance, both directions, before vs after (lower = bodies apart)
#   jerk      extra frame-to-frame acceleration of hands / feet / knees / head the solver adds (pops, jitter)
#   slip      how far pinned feet / hands drift from the animation
#   caps      share of frames where a limit (reach / swivel) was hit
# A coordinate-descent search over the solver settings minimizes overlap + jerk + slip penalties over a scene sample, then
# the winner is scored on every scene. Outputs in tune/out: best.json (settings), report.md (per scene), scenes.csv.
#   python plugin/SBCollide/tune/tune.py [--sample N] [--frames N] [--full-only]
import sys, os, json, struct, subprocess, argparse, time, csv
import numpy as np
from multiprocessing import Pool

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.environ.get("SB_PORT_ROOT") or os.path.abspath(os.path.join(HERE, "..", "..", "sb-skyrim-anims"))   # the port repo (tools/, work/backup_pre_solver/scenes)
sys.path.insert(0, os.path.join(ROOT, "tools"))
import retarget as rt, hands as hd                                   # read-only use of the offline body model
from body import _skin_n, TOL

SCENES = os.path.join(ROOT, "work", "backup_pre_solver", "scenes")
CACHE, OUT = os.path.join(HERE, "cache"), os.path.join(HERE, "out")
REPLAY = os.path.join(HERE, "replay.exe")
NPTS = 40                       # skin points per body part
STEPM = 10                      # score every 10th frame (the solver itself runs on every frame)
SKIP = {"Bip001-Pelvis"}         # pelvis skin is the genital contact zone: the live solver never moves it, so it is not scored
KEY = ["Bip001-L-Hand", "Bip001-R-Hand", "Bip001-L-Foot", "Bip001-R-Foot", "Bip001-L-Calf", "Bip001-R-Calf",
       "Bip001-L-Forearm", "Bip001-R-Forearm", "Bip001-Head", "Bip001-Spine2"]
FEET = ["Bip001-L-Foot", "Bip001-R-Foot"]
DEFAULT = dict(sep_strength=1.0, sep_rate=12, max_spine_deg=12, max_head_deg=20, pin_dist=3, max_reach_cm=8,
               arm_swivel_deg=40, leg_swivel_deg=30, swivel_speed_deg=120, pad=6)
GRID = dict(sep_strength=[0.6, 0.8, 1.0, 1.25, 1.5], sep_rate=[6, 12, 20, 30], max_spine_deg=[8, 12, 18, 25],
            max_head_deg=[10, 20, 30], arm_swivel_deg=[25, 40, 60, 80], leg_swivel_deg=[15, 30, 45, 60],
            max_reach_cm=[4, 8, 12, 16], pin_dist=[2, 3, 5], swivel_speed_deg=[45, 90, 180, 360], pad=[3, 6, 8, 10, 13])
N_LIMB_STATS = 4


def scenes():
    out = []
    for d in sorted(os.listdir(SCENES)):
        D = os.path.join(SCENES, d)
        for f in sorted(os.listdir(D)) if os.path.isdir(D) else []:
            if not f.endswith("_eve.json"): continue
            slot = f[:-9]
            for p in ("adam", "tachy"):
                if os.path.exists(os.path.join(D, "%s_%s.json" % (slot, p))): out.append((d, slot, p)); break
    return out


def q_xyzw(R):
    w, x, y, z = rt.m2q(R); return (x, y, z, w)


def body_of(role, names):
    return [b for b in hd.sb_body(role, names, full=True)["body"] if names[b[0]] not in SKIP]


def parts_of(role, names):
    k = lambda r: max(1, len(r) // NPTS)
    return [(i, c + U[::k(r)] * r[::k(r), None]) for i, c, U, r in body_of(role, names)]


def world_pts(R, P, parts):
    return np.concatenate([P[i] + loc @ R[i].T for i, loc in parts])


def prep(job):
    """world poses of both actors + replay input + the 'before' metrics, cached per scene"""
    d, slot, partner, maxf = job
    key = "%s_%s_%d" % (d, slot, maxf); npz = os.path.join(CACHE, key + ".npz"); binp = os.path.join(CACHE, key + ".bin")
    if os.path.exists(npz) and os.path.exists(binp): return key
    D = os.path.join(SCENES, d)
    e = json.load(open(os.path.join(D, "%s_eve.json" % slot))); p = json.load(open(os.path.join(D, "%s_%s.json" % (slot, partner))))
    F = min(len(e["frames"]), len(p["frames"]), maxf)
    ER, EP, PR, PP = [], [], [], []
    for f in range(F):
        R, P = rt.world_mats(e["parents"], e["frames"][f]); ER.append(R); EP.append(P)
        R, P = rt.world_mats(p["parents"], p["frames"][f]); PR.append(R); PP.append(P)
    ER, EP, PR, PP = map(np.array, (ER, EP, PR, PP))
    with open(binp, "wb") as fh:
        fh.write(struct.pack("<i", len(e["names"])))
        for n, par in zip(e["names"], e["parents"]): b = n.encode(); fh.write(struct.pack("<ii", par, len(b)) + b)
        fh.write(struct.pack("<i", len(p["names"])))
        for n in p["names"]: b = n.encode(); fh.write(struct.pack("<i", len(b)) + b)
        fh.write(struct.pack("<if", F, 1.0 / e.get("fps", 30)))
        for f in range(F):
            fh.write(np.array([list(q_xyzw(ER[f, i])) + list(EP[f, i]) for i in range(len(e["names"]))], np.float32).tobytes())
            fh.write(PP[f].astype(np.float32).tobytes())
    np.savez_compressed(npz, ER=ER, EP=EP, PR=PR, PP=PP, enames=np.array(e["names"]), eparents=np.array(e["parents"]),
                        pnames=np.array(p["names"]), partner=partner)
    return key


def q2m_xyzw(q):
    x, y, z, w = q; return rt.q2m((w, x, y, z))


def metrics(ER, EP, PR, PP, en, pn, partner):
    ep, pp = parts_of("eve", en), parts_of(partner, pn)
    eb, pb = body_of("eve", en), body_of(partner, pn)
    ov = []
    for f in range(0, len(EP), STEPM):
        d1 = _skin_n(PR[f], PP[f], world_pts(ER[f], EP[f], ep), pb)[0]          # her skin inside him
        d2 = _skin_n(ER[f], EP[f], world_pts(PR[f], PP[f], pp), eb)[0]          # his skin inside her
        ov.append(np.clip(-d1 - TOL, 0, None).sum() + np.clip(-d2 - TOL, 0, None).sum())
    return np.array(ov)


def accel(EP, idx):
    a = EP[2:, idx] - 2 * EP[1:-1, idx] + EP[:-2, idx]
    return float(np.linalg.norm(a, axis=-1).mean()) if len(a) else 0.0


MULTI = True    # v0.26 setup: every actor collides as its physics-asset shapes (+pad) and Eve and the partner both move (multi.py)


def evaluate(args):
    key, params = args
    if MULTI:
        import multi
        r = multi.run((key, "both", params))
        for k in ("slip", "caps", "spine", "head", "swivel", "reach"): r.setdefault(k, 0.0)
        r.setdefault("deep0", r["ov0"]); r.setdefault("deep1", r["ov1"]); return r
    Z = np.load(os.path.join(CACHE, key + ".npz")); en, pn = list(Z["enames"]), list(Z["pnames"]); partner = str(Z["partner"])
    ER, EP, PR, PP = Z["ER"], Z["EP"], Z["PR"], Z["PP"]; F, nB = EP.shape[0], EP.shape[1]
    base = os.path.join(CACHE, key + ".ov0.npy")
    if os.path.exists(base): ov0 = np.load(base)
    else: ov0 = metrics(ER, EP, PR, PP, en, pn, partner); np.save(base, ov0)
    outp = os.path.join(CACHE, "%s_%d.out" % (key, os.getpid()))
    r = subprocess.run([REPLAY, os.path.join(CACHE, key + ".bin"), outp] + ["%s=%g" % kv for kv in params.items()], capture_output=True, text=True)
    if r.returncode: raise RuntimeError(r.stderr or r.stdout)
    nB2, F2, nC, nL = map(int, r.stdout.split())
    per = nB * 7 + 2 + nC + nL * N_LIMB_STATS
    raw = np.fromfile(outp, np.float32).reshape(F2, per); os.remove(outp)
    bones = raw[:, :nB * 7].reshape(F2, nB, 7); st = raw[:, nB * 7:]
    ER2 = np.array([[q2m_xyzw(bones[f, i, :4]) for i in range(nB)] for f in range(F2)]); EP2 = bones[:, :, 4:7].astype(float)
    ov1 = metrics(ER2, EP2, PR, PP, en, pn, partner)
    idx = [en.index(n) for n in KEY if n in en]; feet = [en.index(n) for n in FEET if n in en]
    a0, a1 = accel(EP, idx), accel(EP2, idx)
    limb = st[:, 2 + nC:].reshape(F2, nL, N_LIMB_STATS)
    slip = float(np.linalg.norm(EP2[:, feet] - EP[:, feet], axis=-1).mean()) if feet and params.get("pin_feet", 1) else 0.0
    return dict(key=key, ov0=float(ov0.mean()), ov1=float(ov1.mean()), deep0=float(np.percentile(ov0, 95)), deep1=float(np.percentile(ov1, 95)),
                jerk0=a0, jerk1=a1, slip=slip, caps=float((limb[:, :, 3] > 0).any(1).mean()),
                spine=float(st[:, 2].mean()), head=float(st[:, 3].mean()) if nC > 1 else 0.0,
                swivel=float(np.abs(limb[:, :, 2]).mean()), reach=float(limb[:, :, 1].mean()))


def objective(rows):
    o0 = sum(r["ov0"] for r in rows) or 1.0; o1 = sum(r["ov1"] for r in rows)
    jerk = np.mean([max(0.0, r["jerk1"] / max(r["jerk0"], 1e-3) - 1.0) for r in rows])   # per scene: one jittery scene counts
    slip = np.mean([r["slip"] for r in rows])
    worse = sum(max(0.0, r["ov1"] - r["ov0"]) for r in rows)   # overlap the solver ADDS in a scene counts twice (a sum hid it)
    return (o1 + worse) / o0 + 0.5 * jerk + 0.05 * slip


def run_all(pool, keys, params):
    return pool.map(evaluate, [(k, params) for k in keys])


def low_priority():
    """run at idle CPU priority (workers and replay.exe inherit it) so the game stays playable while tuning"""
    if os.name == "nt":
        import ctypes; ctypes.windll.kernel32.SetPriorityClass(ctypes.windll.kernel32.GetCurrentProcess(), 0x40)   # IDLE_PRIORITY_CLASS
    else:
        os.nice(19)


def legacy_main():
    """the pre-2026-11-27 tuner (Python skin model, 8.4 h). Kept only for provenance; use main() below (harness.py, minutes)."""
    low_priority()
    ap = argparse.ArgumentParser(); ap.add_argument("--sample", type=int, default=24); ap.add_argument("--frames", type=int, default=300)
    ap.add_argument("--full-only", action="store_true"); a = ap.parse_args()
    os.makedirs(CACHE, exist_ok=True); os.makedirs(OUT, exist_ok=True)
    allsc = scenes(); t0 = time.time()
    with Pool(max(1, os.cpu_count() - 1)) as pool:
        keys = pool.map(prep, [(d, s, p, a.frames) for d, s, p in allsc])
        print("%d scenes prepared (%.0f s)" % (len(keys), time.time() - t0), flush=True)
        rng = np.random.default_rng(7); sample = sorted(rng.choice(keys, min(a.sample, len(keys)), replace=False).tolist())
        best = dict(DEFAULT)
        if not a.full_only:
            cur = objective(run_all(pool, sample, best)); print("default objective %.4f" % cur, flush=True)
            for rnd in range(2):
                for k, vals in GRID.items():
                    for v in vals:
                        if v == best[k]: continue
                        trial = dict(best); trial[k] = v; j = objective(run_all(pool, sample, trial))
                        print("  round %d %s=%g -> %.4f%s" % (rnd, k, v, j, "  *" if j < cur - 1e-4 else ""), flush=True)
                        if j < cur - 1e-4: cur, best = j, trial
            json.dump(best, open(os.path.join(OUT, "best.json"), "w"), indent=1)
        else:
            p = os.path.join(OUT, "best.json"); best = json.load(open(p)) if os.path.exists(p) else best
        rows_d = run_all(pool, keys, DEFAULT); rows_b = run_all(pool, keys, best)
    # report
    with open(os.path.join(OUT, "scenes.csv"), "w", newline="") as fh:
        w = csv.writer(fh); w.writerow(["scene", "overlap_anim", "overlap_default", "overlap_tuned", "jerk_anim", "jerk_tuned", "caps_tuned", "slip_tuned"])
        for rd, rb in zip(rows_d, rows_b): w.writerow([rb["key"], "%.1f" % rd["ov0"], "%.1f" % rd["ov1"], "%.1f" % rb["ov1"], "%.3f" % rb["jerk0"], "%.3f" % rb["jerk1"], "%.2f" % rb["caps"], "%.2f" % rb["slip"]])
    tot = lambda rows, k: sum(r[k] for r in rows)
    worst = sorted(rows_b, key=lambda r: -r["ov1"])[:15]
    lines = ["# Separation solver auto-tune report", "", "Scenes: %d (first %d frames each). Search sample: %d scenes." % (len(keys), a.frames, len(sample)), "",
             "| | overlap (sum of mean per scene) | jerk (hands/feet/knees/head) | objective |", "|---|---|---|---|",
             "| animation only | %.0f | %.3f | |" % (tot(rows_d, "ov0"), tot(rows_d, "jerk0")),
             "| default settings | %.0f | %.3f | %.4f |" % (tot(rows_d, "ov1"), tot(rows_d, "jerk1"), objective(rows_d)),
             "| tuned settings | %.0f | %.3f | %.4f |" % (tot(rows_b, "ov1"), tot(rows_b, "jerk1"), objective(rows_b)), "",
             "Scenes the tuned solver makes worse than the animation: %d (by more than 100: %d)." % (sum(r["ov1"] > r["ov0"] + 1 for r in rows_b), sum(r["ov1"] > r["ov0"] + 100 for r in rows_b)), "",
             "Tuned settings: `%s`" % json.dumps(best), "", "## Scenes with the most overlap left (tuned)", "",
             "| scene | anim | tuned | caps hit | spine deg | swivel deg | reach cm |", "|---|---|---|---|---|---|---|"]
    for r in worst: lines.append("| %s | %.0f | %.0f | %.0f%% | %.1f | %.1f | %.1f |" % (r["key"], r["ov0"], r["ov1"], 100 * r["caps"], r["spine"], r["swivel"], r["reach"]))
    open(os.path.join(OUT, "report.md"), "w").write("\n".join(lines) + "\n")
    print("\n".join(lines[:12])); print("done in %.0f s" % (time.time() - t0))


# ---------------------------------------------------------------------------------------------------------------------------
# New tuner (agent 2, 2026-11-27): same objective, but every trial runs through harness.py (C++ metrics, cached, parallel).
#   python tune.py [--coarse-every 3] [--rounds 3] [--start best_a2.json] [--write-best]
# Search: coordinate descent over the TRAIN scenes only (HELDOUT = every 5th scene never touched), coarse-to-fine:
#   stage 1: one pass over GRID on every 3rd train scene (cheap);
#   stage 2: full train set, each setting tried at its grid neighbours and +-25% / +-12%, clamped to [0.75*min, 1.25*max] of its grid (at most --rounds rounds,
#            stops as soon as a round accepts nothing). Results are cached, so re-visited points cost nothing.
# The search scalar is H.tuner_objective = objective + 0.01 * mean max correction (cm), so bigger pads / reach are not free.
# Output: out/best_a2.json (settings), out/tune_report_a2.md (default vs tuned on train / heldout / all, overfit warning).
GRID2 = dict(sep_strength=[0.6, 0.8, 1.0, 1.25, 1.5, 2.0], sep_rate=[6, 12, 20, 30], max_spine_deg=[8, 12, 18, 25], max_head_deg=[10, 20, 30],
             arm_swivel_deg=[25, 40, 60, 80], leg_swivel_deg=[15, 30, 45, 60], max_reach_cm=[4, 8, 12, 16], pin_dist=[2, 3, 5, 8],
             swivel_speed_deg=[45, 90, 180, 360], shape_pad_cm=[3, 6, 8, 10, 13],
             finger_w=[0.5, 1.0, 1.5], finger_r=[1.0, 1.6, 2.5], finger_max=[0.15, 0.3, 0.6, 1.0], pin_reach_cm=[4, 8, 12])


LEGACY_KEYS = ["sep_strength", "sep_rate", "max_spine_deg", "max_head_deg", "pin_dist", "max_reach_cm", "arm_swivel_deg", "leg_swivel_deg", "swivel_speed_deg"]   # what replay2.exe (diag*.py) knows


def main():
    import harness as H
    ap = argparse.ArgumentParser(); ap.add_argument("--coarse-every", type=int, default=3); ap.add_argument("--rounds", type=int, default=3)
    ap.add_argument("--start"); ap.add_argument("--write-best", action="store_true"); ap.add_argument("--workers", type=int)
    ap.add_argument("--priority", default="below", choices=list(H.PRIO)); a = ap.parse_args()
    logp = H.start_log("tune"); print("log: %s" % logp); t0 = time.time(); exe, eh = H.ensure_exe(); keys = H.scene_keys(); split = H.split_of(keys)
    train = [k for k in keys if split[k] == "train"]; held = [k for k in keys if split[k] == "heldout"]; coarse = train[::max(1, a.coarse_every)]
    start, _, _ok = H.sim_params(exe, H.cfg_defaults())
    if a.start:
        for k, v in json.load(open(a.start)).items():
            k = {"pad": "shape_pad_cm"}.get(k, k)
            if k not in _ok: raise SystemExit("tune: --start key %s is not simulated by replay_a2 (see replay_a2.exe --keys)" % k)
            start[k] = float(v)
    os.makedirs(OUT, exist_ok=True)
    with H.make_pool(a.workers, a.priority) as pool:
        def obj(ks, p):
            try: return H.tuner_objective(H.evaluate(pool, ks, p, exe, eh, a.priority))
            except Exception as e: print("  trial failed (counted as worst): %s" % str(e)[:600], flush=True); return float("inf")
        def save(): json.dump({k: best[k] for k in GRID2 if k in best}, open(os.path.join(OUT, "best_a2.partial.json"), "w"), indent=1)   # checkpoint after every accepted move (promoted to best_a2.json at the end, so a Ctrl-C never replaces a finished result)
        best = dict(start); cur = obj(coarse, best); n = 1
        if cur == float("inf"): raise SystemExit("tune: the start settings fail on some scene (see the log above); fix that first")
        print("start objective %.4f on %d coarse scenes (%.0f s)" % (cur, len(coarse), time.time() - t0), flush=True)
        # stage 1: coarse pass over the grid
        gain0 = cur
        for k, vals in GRID2.items():
            if k not in best: continue
            cands = []
            for v in vals:
                if v == best.get(k): continue
                t = dict(best); t[k] = v; cands.append((obj(coarse, t), v)); n += 1
            if cands and min(cands)[0] < cur - 1e-3:
                cur, v = min(cands); best[k] = v; save(); print("  coarse %s=%g -> %.4f *" % (k, v, cur), flush=True)
        print("coarse done: %.4f -> %.4f (%d trials, %.0f s)" % (gain0, cur, n, time.time() - t0), flush=True)
        # stage 2: refine on the full train set
        cur = obj(train, best)
        if cur == float("inf"): raise SystemExit("tune: stage 2 start fails on a train scene (see the log %s); best so far: best_a2.partial.json" % logp)
        for rnd in range(a.rounds):
            moved = False
            for k, vals in GRID2.items():
                if k not in best: continue
                c = best[k]; cand = {c * 0.75, c * 0.875, c * 1.125, c * 1.25}
                srt = sorted(set(vals) | {c}); i = srt.index(c); cand |= set(srt[max(0, i - 1):i + 2])
                res = []
                for v in sorted(cand):
                    if abs(v - c) < 1e-9: continue
                    v = float(round(min(max(v, 0.75 * min(vals)), 1.25 * max(vals)), 2))   # stay near the grid: the objective happily walks off to absurd values
                    if abs(v - c) < 1e-9: continue
                    t = dict(best); t[k] = v; res.append((obj(train, t), v)); n += 1
                if res and min(res)[0] < cur - 1e-3:
                    cur, v = min(res); best[k] = v; moved = True; save(); print("  fine r%d %s=%g -> %.4f *" % (rnd, k, v, cur), flush=True)
            print("fine round %d: %.4f (%d trials, %.0f s)%s" % (rnd, cur, n, time.time() - t0, "" if moved else "  no move, stop"), flush=True)
            if not moved: break
        save(); os.replace(os.path.join(OUT, "best_a2.partial.json"), os.path.join(OUT, "best_a2.json"))
        rows_s = H.evaluate(pool, keys, start, exe, eh, a.priority); rows_b = H.evaluate(pool, keys, best, exe, eh, a.priority)   # a failure here still leaves best_a2.json
    tune_keys = [k for k in GRID2 if k in best and best[k] != start.get(k)]
    sel = lambda rows, which: [r for r in rows if split[r["key"]] == which] if which != "all" else rows
    L = ["# SBCollide tuner report (harness, exe %s)" % eh, "", "Scenes %d: train %d (tuned on), heldout %d (never tuned on). Trials %d, %.0f s." % (len(keys), len(train), len(held), n, time.time() - t0), "",
         "| split | overlap anim | overlap start | overlap tuned | worse start -> tuned | tuner objective start -> tuned |", "|---|---|---|---|---|---|"]
    g = {}
    for w in ("train", "heldout", "all"):
        s, b = sel(rows_s, w), sel(rows_b, w); g[w] = (H.tuner_objective(s), H.tuner_objective(b))
        L.append("| %s | %.0f | %.0f | %.0f | %d -> %d | %.4f -> %.4f |" % (w, sum(r["ov0"] for r in s), sum(r["ov1"] for r in s), sum(r["ov1"] for r in b),
                 sum(r["ov1"] > r["ov0"] + 1 for r in s), sum(r["ov1"] > r["ov0"] + 1 for r in b), g[w][0], g[w][1]))
    tg, hg = g["train"][0] - g["train"][1], g["heldout"][0] - g["heldout"][1]
    L += ["", "Changed settings: " + (", ".join("%s %g -> %g" % (k, start.get(k, float("nan")), best[k]) for k in tune_keys) or "none"), "",
          "Train gain %.4f, heldout gain %.4f%s" % (tg, hg, "  OVERFIT WARNING: heldout gained less than half of train" if tg > 0.005 and hg < 0.5 * tg else "")]
    save(); os.replace(os.path.join(OUT, "best_a2.partial.json"), os.path.join(OUT, "best_a2.json"))
    if a.write_best: json.dump(dict({k: best[k] for k in LEGACY_KEYS if k in best}, pad=best.get("shape_pad_cm", 8)), open(os.path.join(OUT, "best.json"), "w"), indent=1)   # legacy readers (diag*.py, a1/) want "pad"
    nocfg = [k for k in tune_keys if k not in H.cfg_defaults()]
    if nocfg: L += ["", "NOT settable in the plugin yet (no CFG_DEFAULTS key): " + ", ".join(nocfg) + ": applying them needs a solver.hpp default change or a config key"]
    open(os.path.join(OUT, "tune_report_a2.md"), "w").write("\n".join(L) + "\n"); print("\n".join(L)); print("done in %.0f s" % (time.time() - t0))


if __name__ == "__main__":
    sys.path.insert(0, HERE)
    main()
