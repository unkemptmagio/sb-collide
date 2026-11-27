# harness.py (agent 2): fast regression harness for the SBCollide solver. One command replays every cached scene against the
# CURRENT ../solver.hpp with the config defaults of ../dllmain.cpp (CFG_DEFAULTS), in parallel at below-normal priority, and
# prints a compact report. It is the acceptance test for solver changes.
#   python harness.py                          # run, print report, write out/last_run_a2.json
#   python harness.py --baseline out/baseline_agent2.json     # also diff; exit 3 if a metric regresses beyond THRESH
#   python harness.py --save-baseline out/baseline_agent2.json
#   python harness.py --set sep_strength=1.2 --set pad=10     # override settings (plugin names or tuner names)
#   python harness.py --limit 40 | --scenes ACG,CrabUnder     # subset, --no-cache, --workers N, --priority idle|below|normal
# Why it is fast: the whole metric (skin overlap, jerk, snap, ms/frame) runs inside replay_a2.exe (C++, exact distance cull),
# the old Python skin model took ~1 s per frame and was 99% of a tuner trial. Results are cached per (exe, settings, scene
# input), so an unchanged solver + settings costs nothing. The exe is rebuilt only when solver.hpp / fit.hpp / replay_a2.cpp change
# (named replay_a2_<hash>.exe, so concurrent runs never overwrite each other).
# Held-out split: a scene is HELDOUT when sha1(scene key) % 5 == 4 (about 20%, stable when scenes are added or removed); never used for
# tuning (tune.py), reported apart. The skin model cache/<key>.body is NOT revalidated: delete cache/*.body after changing tune.NPTS / SKIP / hands.sb_body, and cache/*_both.m.bin after changing shapes/*.json.
import sys, os, re, json, struct, subprocess, hashlib, time, argparse, glob, shutil, tempfile
import numpy as np
from multiprocessing import Pool

HERE = os.path.dirname(os.path.abspath(__file__))
PLUG = os.path.dirname(HERE)
OUT = os.path.join(HERE, "out"); CACHE = os.path.join(HERE, "cache"); RCACHE = os.path.join(OUT, "cache_a2")
HELD_EVERY = 5
LOG = {"slow_warn_s": 600}      # a replay normally takes 0.3 s: anything this slow is a hang

# regression gates for --baseline (relative unless noted); a metric worse than baseline by more than this fails the run
THRESH = {
    "total_ov1": ("rel", 0.01), "heldout_ov1": ("rel", 0.015), "worse_count": ("abs", 2), "worse_added": ("rel", 0.05),
    "worst_added": ("rel", 0.10), "jerk_pen": ("abs", 0.02), "max_step_cm": ("rel", 0.25), "max_step_deg": ("rel", 0.25),
    "snap_bone_frames": ("rel", 0.15), "max_corr_mean": ("rel", 0.25), "ms_mean_med": ("rel", 1.0),
}


# ---------------------------------------------------------------- settings
def cfg_defaults():
    """the plugin's shipped defaults, read from CFG_DEFAULTS in dllmain.cpp (key = value lines)"""
    txt = open(os.path.join(PLUG, "dllmain.cpp"), encoding="utf-8", errors="replace").read()
    i = txt.index("CFG_DEFAULTS"); j = txt.index(";\n", i)
    d = {}
    for k, v in re.findall(r'(?:\\n|")(\w+) = (-?\d+(?:\.\d+)?(?:[eE][-+]?\d+)?)', txt[i:j]): d[k] = float(v)
    return d


# ---------------------------------------------------------------- exe
def src_hash():
    h = hashlib.sha1()
    for f in ("solver.hpp", "fit.hpp"): h.update(open(os.path.join(PLUG, f), "rb").read())
    h.update(open(os.path.join(HERE, "replay_a2.cpp"), "rb").read())
    return h.hexdigest()[:10]


def ensure_exe():
    """compile replay_a2.cpp against the current solver.hpp when needed; returns (path, hash). Never touches other agents' exes."""
    hs = src_hash(); exe = os.path.join(HERE, "replay_a2_%s.exe" % hs)
    if os.path.exists(exe): return exe, hs
    vcv = sorted(glob.glob(r"C:\Program Files*\Microsoft Visual Studio\2022\*\VC\Auxiliary\Build\vcvars64.bat"))
    if not vcv: raise SystemExit("harness: vcvars64.bat not found (Visual Studio 2022 needed to build replay_a2.exe)")
    tmp = tempfile.mkdtemp(prefix="a2build_")
    bat = os.path.join(tmp, "b.bat")
    open(bat, "w").write('@echo off\r\ncall "%s" >nul 2>nul\r\ncd /d "%s"\r\ncl /nologo /O2 /EHsc /std:c++17 /Fe:"%s" /Fo:"%s\\a.obj" replay_a2.cpp\r\n' % (vcv[0], HERE, exe + ".%d.tmp" % os.getpid(), tmp))
    r = subprocess.run(["cmd", "/c", bat], capture_output=True, text=True)
    if r.returncode or not os.path.exists(exe + ".%d.tmp" % os.getpid()):
        shutil.rmtree(tmp, ignore_errors=True)
        raise SystemExit("harness: replay_a2.cpp failed to compile against the current solver.hpp (API change?):\n" + (r.stdout + r.stderr)[-3000:])
    try: os.replace(exe + ".%d.tmp" % os.getpid(), exe)
    except OSError:
        if not os.path.exists(exe): raise      # another process finished the same build first (and may be running it): use theirs
    try: os.remove(exe + ".%d.tmp" % os.getpid())
    except OSError: pass
    shutil.rmtree(tmp, ignore_errors=True)
    olds = sorted(glob.glob(os.path.join(HERE, "replay_a2_*.exe")), key=os.path.getmtime)[:-8]
    for o in olds:
        try: os.remove(o)
        except OSError: pass
    return exe, hs


def sim_params(exe, params):
    """split params into (those replay_a2 simulates, with solver.hpp defaults for keys CFG_DEFAULTS lacks; plugin-only ones; accepted keys). Only the first go to the exe and into the cache key, so
    editing a plugin-only default (soft press, creature_profile ...) never invalidates cached results."""
    p = subprocess.run([exe, "--keys"], capture_output=True, text=True)
    dflt = {}
    for tok in p.stdout.split():
        if "=" in tok: dflt[tok.split("=")[0]] = float(tok.split("=")[1])
    if p.returncode or not dflt: raise SystemExit("harness: %s --keys failed: %s" % (exe, (p.stderr or p.stdout)[-300:]))
    sim = dict(dflt); sim.update({k: float(v) for k, v in params.items() if k in dflt})     # solver.hpp SepParams defaults, then the plugin's CFG_DEFAULTS on top
    return sim, sorted(k for k in params if k not in dflt), set(dflt)


# ---------------------------------------------------------------- scene inputs (built once, cached on disk)
def scene_keys():
    """all cached scene keys (300-frame replays), sorted; the held-out split is by position in this list"""
    return sorted(os.path.basename(f)[:-4] for f in glob.glob(os.path.join(CACHE, "*_300.npz")))


def split_of(keys):
    return {k: ("heldout" if int(hashlib.sha1(k.encode()).hexdigest()[:8], 16) % HELD_EVERY == HELD_EVERY - 1 else "train") for k in keys}


def write_body(path, roles_names):
    import tune
    tmp = "%s.%d.tmp" % (path, os.getpid())
    with open(tmp, "wb") as fh:
        for role, names in roles_names:
            body = tune.body_of(role, names); parts = tune.parts_of(role, names)
            fh.write(struct.pack("<i", len(body)))
            for (i, c, U, r), (i2, loc) in zip(body, parts):
                assert i == i2
                fh.write(struct.pack("<ii", int(i), len(r)) + np.asarray(c, np.float32).tobytes() + np.asarray(U, np.float32).tobytes()
                         + np.asarray(r, np.float32).tobytes() + struct.pack("<i", len(loc)) + np.asarray(loc, np.float32).tobytes())
    os.replace(tmp, path)


def ensure_inputs(key):
    """<key>_both.m.bin (replay input, both actors move) and <key>.body (skin model); returns their paths"""
    import tune, multi
    binp = os.path.join(CACHE, "%s_both.m.bin" % key); bodyp = os.path.join(CACHE, "%s.body" % key)
    if os.path.exists(binp) and os.path.exists(bodyp): return binp, bodyp
    Z = np.load(os.path.join(CACHE, key + ".npz")); en, pn = list(Z["enames"]), list(Z["pnames"]); partner = str(Z["partner"])
    if not os.path.exists(binp):
        scene, slot, _ = key.rsplit("_", 2)
        pparents = json.load(open(os.path.join(tune.SCENES, scene, "%s_%s.json" % (slot, partner))))["parents"]
        multi.write_bin(binp + ".%d.tmp" % os.getpid(), [(True, en, [int(x) for x in Z["eparents"]], multi.shapes("eve"), Z["ER"], Z["EP"]),
                               (True, pn, pparents, multi.shapes(partner), Z["PR"], Z["PP"])], Z["EP"].shape[0], 1 / 30)
        os.replace(binp + ".%d.tmp" % os.getpid(), binp)
    if not os.path.exists(bodyp): write_body(bodyp, [("eve", en), (partner, pn)])
    return binp, bodyp


# ---------------------------------------------------------------- one scene
PRIO = {"idle": 0x40, "below": 0x4000, "normal": 0}


def pkey(params): return hashlib.sha1(json.dumps({k: float(v) for k, v in params.items()}, sort_keys=True).encode()).hexdigest()[:10]


def run_scene(args):
    try: return _run_scene(args)
    except Exception as e: return dict(key=args[0], error="%s: %s" % (type(e).__name__, e))


def _run_scene(args):
    key, exe, ehash, params, prio, use_cache = args
    binp, bodyp = ensure_inputs(key)
    stamp = "%d_%d_%d_%d" % (os.path.getsize(binp), int(os.path.getmtime(binp)), os.path.getsize(bodyp), int(os.path.getmtime(bodyp)))
    cp = os.path.join(RCACHE, "%s_%s_%s_%s.json" % (ehash, pkey(params), stamp, key))
    if use_cache and os.path.exists(cp):
        try:
            r = json.load(open(cp))
            if "ov1" in r and "max_corr_cm" in r: r["cached"] = True; return r
        except (ValueError, OSError): pass            # empty / truncated cache file: recompute
    t0 = time.time()
    try:
        p = subprocess.run([exe, binp, bodyp] + ["%s=%g" % kv for kv in params.items()], capture_output=True, text=True,
                           creationflags=PRIO[prio] if os.name == "nt" else 0, timeout=LOG["slow_warn_s"])
    except subprocess.TimeoutExpired:
        return dict(key=key, error="replay timed out after %d s with %s" % (LOG["slow_warn_s"], params))
    if p.returncode: return dict(key=key, error="exit code %d: %s" % (p.returncode, (p.stderr or p.stdout).strip()[-300:]))
    try: r = json.loads(p.stdout)
    except ValueError: return dict(key=key, error="unparsable replay output (NaN?): " + p.stdout.strip()[:200])
    if not all(np.isfinite(v) for v in r.values() if isinstance(v, float)): return dict(key=key, error="non-finite metric: " + p.stdout.strip()[:200])
    r["key"] = key; r["wall_s"] = time.time() - t0
    r["ignored"] = sorted(set(re.findall(r"ignored key (\w+)", p.stderr)))
    os.makedirs(RCACHE, exist_ok=True); tp = "%s.%d.tmp" % (cp, os.getpid()); json.dump(r, open(tp, "w")); os.replace(tp, cp)
    r["cached"] = False
    return r


def _init(prio):
    if os.name == "nt":
        import ctypes; ctypes.windll.kernel32.SetPriorityClass(ctypes.windll.kernel32.GetCurrentProcess(), PRIO[prio] or 0x20)
    else: os.nice(10 if prio != "normal" else 0)


def make_pool(workers=None, prio="below"):
    return Pool(workers or max(1, (os.cpu_count() or 4) - 2), initializer=_init, initargs=(prio,))


def evaluate(pool, keys, params, exe, ehash, prio="below", use_cache=True):
    rows = pool.map(run_scene, [(k, exe, ehash, params, prio, use_cache) for k in keys], chunksize=1)
    bad = [r for r in rows if "error" in r]
    if bad: raise RuntimeError("replay failed on %d scenes, first: %s: %s" % (len(bad), bad[0]["key"], bad[0]["error"]))
    return rows


# ---------------------------------------------------------------- metrics over rows
def objective(rows):
    """the tuner's scalar (same shape as tune.objective, slip term dropped: pins are not measured here):
    (overlap after + overlap ADDED in worsened scenes) / animation overlap + 0.5 * mean per-scene jerk growth"""
    o0 = sum(r["ov0"] for r in rows) or 1.0; o1 = sum(r["ov1"] for r in rows)
    jerk = np.mean([max(0.0, r["jerk1"] / max(r["jerk0"], 1e-3) - 1.0) for r in rows]) if rows else 0.0
    worse = sum(max(0.0, r["ov1"] - r["ov0"]) for r in rows)
    return (o1 + worse) / o0 + 0.5 * jerk


def tuner_objective(rows, w=0.01):
    """objective() + w * mean over scenes of the largest correction (cm) the solver applies to any bone: the skin model rewards ever
    bigger pads / reach (more clearance) at no cost, this keeps the tuner from sliding feet and bodies around for free"""
    return objective(rows) + w * float(np.mean([r["max_corr_cm"] for r in rows])) if rows else 0.0


def summarize(rows, split):
    def agg(rs):
        worse = [(r["ov1"] - r["ov0"], r) for r in rs if r["ov1"] > r["ov0"] + 1]
        worse.sort(key=lambda x: -x[0])
        ms = [r["ms_mean"] for r in rs]
        return dict(
            scenes=len(rs), total_ov0=sum(r["ov0"] for r in rs), total_ov1=sum(r["ov1"] for r in rs),
            worse_count=len(worse), worse_gt100=sum(w > 100 for w, _ in worse), worse_added=sum(w for w, _ in worse),
            worst_added=worse[0][0] if worse else 0.0, worst_scene=worse[0][1]["key"] if worse else "",
            jerk_pen=float(np.mean([max(0.0, r["jerk1"] / max(r["jerk0"], 1e-3) - 1.0) for r in rs])) if rs else 0.0,
            max_step_cm=max((r["max_step_cm"] for r in rs), default=0.0), max_step_cm_scene=max(rs, key=lambda r: r["max_step_cm"])["key"] if rs else "",
            max_step_deg=max((r["max_step_deg"] for r in rs), default=0.0), max_step_deg_scene=max(rs, key=lambda r: r["max_step_deg"])["key"] if rs else "",
            mean_frame_max_step_cm=float(np.mean([r["mean_frame_max_step_cm"] for r in rs])) if rs else 0.0,
            snap_bone_frames=sum(r["snap_bone_frames"] for r in rs),
            ms_mean_med=float(np.median(ms)) if ms else 0.0, ms_p95_max=max((r["ms_p95"] for r in rs), default=0.0), ms_max=max((r["ms_max"] for r in rs), default=0.0),
            max_corr_mean=float(np.mean([r["max_corr_cm"] for r in rs])) if rs else 0.0,
            objective=tuner_objective(rs))
    out = {"all": agg(rows), "train": agg([r for r in rows if split[r["key"]] == "train"]), "heldout": agg([r for r in rows if split[r["key"]] == "heldout"])}
    out["all"]["heldout_ov1"] = out["heldout"]["total_ov1"]
    out["top_worse"] = [dict(scene=r["key"], anim=round(r["ov0"], 1), solver=round(r["ov1"], 1), added=round(r["ov1"] - r["ov0"], 1))
                        for r in sorted(rows, key=lambda r: r["ov0"] - r["ov1"])[:10] if r["ov1"] > r["ov0"] + 1]
    return out


def report_text(S, meta):
    a, tr, he = S["all"], S["train"], S["heldout"]
    L = ["SBCollide harness  exe %s  scenes %d (train %d, heldout %d)  wall %.0f s  cached %d/%d" % (
        meta["exe"], a["scenes"], tr["scenes"], he["scenes"], meta["wall_s"], meta["cached"], a["scenes"]),
         "settings: " + json.dumps(meta["params"], sort_keys=True), ""]
    L.append("%-26s %12s %12s %12s" % ("", "all", "train", "heldout"))
    for lab, k, f in (("overlap, animation", "total_ov0", "%.0f"), ("overlap, solver", "total_ov1", "%.0f"), ("scenes worse than anim", "worse_count", "%d"),
                      ("  of them > 100", "worse_gt100", "%d"), ("overlap added in worse", "worse_added", "%.0f"), ("worst case added", "worst_added", "%.0f"),
                      ("jerk growth (mean/scene)", "jerk_pen", "%.4f"), ("max correction step cm/frame", "max_step_cm", "%.2f"), ("max correction step deg/frame", "max_step_deg", "%.2f"),
                      ("snap bone-frames (>3cm|>10deg)", "snap_bone_frames", "%d"), ("solver ms/frame (median)", "ms_mean_med", "%.3f"), ("solver ms/frame p95 (max)", "ms_p95_max", "%.3f"),
                      ("mean max correction cm", "max_corr_mean", "%.2f"), ("tuner objective (+0.01*corr)", "objective", "%.4f")):
        L.append("%-26s %12s %12s %12s" % (lab, f % a[k], f % tr[k], f % he[k]))
    L.append("remaining overlap: %.1f%% of animation overlap (all), %.1f%% (heldout)" % (100 * a["total_ov1"] / max(a["total_ov0"], 1), 100 * he["total_ov1"] / max(he["total_ov0"], 1)))
    L.append("worst case: %s (+%.0f)   largest step: %s (%.2f cm)  %s (%.1f deg)" % (a["worst_scene"], a["worst_added"], a["max_step_cm_scene"], a["max_step_cm"], a["max_step_deg_scene"], a["max_step_deg"]))
    L.append("top worse than animation:")
    for t in S["top_worse"]: L.append("  %-34s anim %8.1f  solver %8.1f  (+%.1f)" % (t["scene"], t["anim"], t["solver"], t["added"]))
    return "\n".join(L)


def diff(S, base):
    """returns (text, failures) comparing S['all'] with a baseline summary"""
    L = ["", "vs baseline (%s, compared on %s scenes):" % (base.get("meta", {}).get("exe", "?"), S["all"]["scenes"])]; fails = []
    for k, (mode, th) in THRESH.items():
        n, o = S["all"].get(k), base["summary"]["all"].get(k)
        if n is None or o is None: continue
        d = n - o; bad = d > th if mode == "abs" else d > th * max(abs(o), 1e-9) + (1e-3 if k.startswith("ms") else 0)
        if k.startswith("ms"): bad = d > th * max(o, 1e-9) + 0.1   # wall time, noisy when other jobs run: gate only gross slowdowns
        L.append("  %-18s %12.4g -> %-12.4g (%+.4g)%s" % (k, o, n, d, "   REGRESSION (limit %s %s)" % (mode, th) if bad else ""))
        if bad: fails.append(k)
    return "\n".join(L), fails


def start_log(name):
    """tee stdout / stderr into %LOCALAPPDATA%\\SBCollideTune\\logs\\<name>.log (appended per run with a header line, 1 MB cap + one .1 copy,
    an unwritable location never stops the tool); returns the path (D:\\Projects\\AGENTS.md observability rule)"""
    import platform
    try:
        d = os.path.join(os.environ.get("LOCALAPPDATA", tempfile.gettempdir()), "SBCollideTune", "logs"); os.makedirs(d, exist_ok=True)
        p = os.path.join(d, name + ".log")
        if os.path.exists(p) and os.path.getsize(p) > 1 << 20:
            try: os.replace(p, p + ".1")
            except OSError: pass                      # another tool has it open: keep appending
        fh = open(p, "a", encoding="utf-8", errors="replace")
        fh.write("\n=== %s %s | %s | python %s | args %s | solver hash %s\n" % (name, time.strftime("%Y-%m-%d %H:%M:%S"), platform.platform(), platform.python_version(), sys.argv[1:], src_hash())); fh.flush()
    except OSError as e:
        print("logging disabled: %s" % e); return None
    class Tee:
        def __init__(s, o): s.o = o
        def write(s, x):
            s.o.write(x)
            try: fh.write(x); fh.flush()
            except (OSError, ValueError): pass
        def flush(s): s.o.flush()
    sys.stdout, sys.stderr = Tee(sys.stdout), Tee(sys.stderr)
    return p


def run(a=None, argv=None):
    ap = argparse.ArgumentParser(description="SBCollide fast regression harness (see the header of harness.py)")
    ap.add_argument("--baseline"); ap.add_argument("--save-baseline"); ap.add_argument("--set", action="append", default=[])
    ap.add_argument("--limit", type=int); ap.add_argument("--scenes"); ap.add_argument("--no-cache", action="store_true")
    ap.add_argument("--workers", type=int); ap.add_argument("--priority", default="below", choices=list(PRIO)); ap.add_argument("--out", default=os.path.join(OUT, "last_run_a2.json"))
    a = ap.parse_args(argv)
    os.makedirs(OUT, exist_ok=True); t0 = time.time(); logp = start_log("harness")
    exe, ehash = ensure_exe(); full = cfg_defaults()
    for s in a.set:
        try: k, v = s.split("="); full[{"pad": "shape_pad_cm"}.get(k, k)] = float(v)
        except ValueError: raise SystemExit("harness: --set wants key=number, got %r" % s)
    params, other, _ = sim_params(exe, full)
    print("log: %s" % logp)
    for s in a.set:
        if {"pad": "shape_pad_cm"}.get(s.split("=")[0], s.split("=")[0]) not in params: raise SystemExit("harness: --set %s is not simulated by replay_a2 (see replay_a2.exe --keys)" % s)
    keys = scene_keys(); split = split_of(keys)           # split is a hash of the scene key, so --limit keeps it stable
    if not keys: raise SystemExit("harness: no cached scenes in %s (run tune.py once to build them)" % CACHE)
    if a.save_baseline and (a.limit or a.scenes): raise SystemExit("harness: --save-baseline needs the full scene set (no --limit / --scenes)")
    if a.scenes: keys = [k for k in keys if any(s in k for s in a.scenes.split(","))]
    if a.limit: keys = keys[::max(1, len(keys) // a.limit)][:a.limit]
    if not keys: raise SystemExit("harness: --scenes %s matches no scene" % a.scenes)
    with make_pool(a.workers, a.priority) as pool:
        rows = evaluate(pool, keys, params, exe, ehash, a.priority, not a.no_cache)
    S = summarize(rows, split)
    meta = dict(exe=ehash, params=params, wall_s=time.time() - t0, cached=sum(bool(r.get("cached")) for r in rows), date=time.strftime("%Y-%m-%d %H:%M"), scenes=len(rows))
    ign = sorted(set(sum((r.get("ignored", []) for r in rows), []))); txt = report_text(S, meta)
    if ign: txt += "\nnote: replay ignores plugin-only settings: " + ", ".join(ign)
    res = dict(meta=meta, summary=S, scenes={r["key"]: {k: v for k, v in r.items() if k not in ("key", "cached", "ignored", "wall_s")} for r in rows})
    fails = []
    if a.baseline:
        base = json.load(open(a.baseline)); common = [k for k in keys if k in base["scenes"]]
        need = {"ov0", "ov1", "jerk0", "jerk1", "max_step_cm", "max_step_deg", "mean_frame_max_step_cm", "snap_bone_frames", "max_corr_cm", "ms_mean", "ms_p95", "ms_max"}
        if any(need - set(v) for v in base["scenes"].values()): raise SystemExit("harness: baseline %s is from an older schema (missing %s); re-save it with --save-baseline" % (a.baseline, sorted(need - set(next(iter(base["scenes"].values()))))))
        if not common: raise SystemExit("harness: none of the %d scenes is in the baseline" % len(keys))
        if len(common) != len(keys): txt += "\nWARNING: %d of %d scenes are not in the baseline; comparing on the %d common scenes only" % (len(keys) - len(common), len(keys), len(common))
        # re-summarize the baseline over the scenes of THIS run, so a --limit / --scenes subset is compared like with like
        brows = [dict(key=k, **base["scenes"][k]) for k in common]; base = dict(base, summary=summarize(brows, split))
        S = summarize([r for r in rows if r["key"] in base["scenes"]], split)
        bp = base.get("meta", {}).get("params", {})
        if bp and any(abs(bp.get(k, v) - v) > 1e-9 for k, v in params.items()): txt += "\nWARNING: baseline was made with different settings: " + ", ".join("%s %g (baseline) vs %g" % (k, bp[k], v) for k, v in params.items() if k in bp and abs(bp[k] - v) > 1e-9)
        if base.get("meta", {}).get("exe") != ehash: txt += "\nnote: baseline exe %s, this run %s (solver changed)" % (base.get("meta", {}).get("exe"), ehash)
        t, fails = diff(S, base); txt += "\n" + t
        txt += "\nRESULT: " + ("FAIL (%s)" % ", ".join(fails) if fails else "PASS")
    json.dump(res, open(a.out, "w"), indent=1)
    if a.save_baseline and fails: txt += "\nbaseline NOT saved (the gate failed)"
    elif a.save_baseline: json.dump(res, open(a.save_baseline, "w"), indent=1); txt += "\nbaseline saved: " + a.save_baseline
    print(txt)
    return 3 if fails else 0


if __name__ == "__main__":
    sys.path.insert(0, HERE)
    sys.exit(run())
