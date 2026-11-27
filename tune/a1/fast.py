# a1/fast.py: seconds-scale capsule metric over all cached scenes (replay_a1 stderr). The skin-model eval.py is the metric of record.
#   python fast.py [exe] ['{"k":v}' ...]
import sys, os, json, subprocess
from multiprocessing.pool import ThreadPool
H = os.path.dirname(os.path.abspath(__file__)); C = os.path.join(H, os.environ.get("CDIR", os.path.join("..", "cache"))); O = os.path.join(H, "..", "out")
ROLES = json.load(open(os.path.join(H, "roles.json")))
def run(a):
    exe, key, p = a
    r = subprocess.run([exe, os.path.join(C, key + "_both.m.bin"), os.path.join(os.environ.get("TEMP", "."), "a1_%s_%d.out" % (key, os.getpid()))] + ["%s=%g" % kv for kv in p.items()] + ["skin0=" + os.path.join(H, "skin_eve.bin"), "skin1=" + os.path.join(H, "skin_%s.bin" % ROLES[key])], capture_output=True, text=True)
    try: os.remove(os.path.join(os.environ.get("TEMP", "."), "a1_%s_%d.out" % (key, os.getpid())))
    except OSError: pass
    if len(r.stderr.split()) < 6: print(key, r.returncode, r.stderr[:200], file=sys.stderr)
    v = [float(x) for x in r.stderr.split()[:6]] if len(r.stderr.split()) >= 6 else [0, 0, 1, 1, 0, 0]; return key, v
def main(exe, cands, show=0):
    best = json.load(open(os.path.join(O, "best.json")))
    keys = sorted(f[:-11] for f in os.listdir(C) if f.endswith("_300_both.m.bin"))
    out = []
    for c in cands or ["{}"]:
        p = dict(best, **json.loads(c))
        with ThreadPool(12) as t: rows = t.map(run, [(exe, k, p) for k in keys])
        a = sum(v[4] for _, v in rows); s = sum(v[5] for _, v in rows)
        w = sorted(((v[5] - v[4], k, v[4], v[5]) for k, v in rows if v[5] > v[4] + 1), reverse=True)
        jr = sum(max(0, v[3] / max(v[2], 1e-3) - 1) for _, v in rows) / len(rows)
        added = sum(x[0] for x in w); print("added %.0f " % added, end=""); print("%-30s skin ov anim %.0f solved %.0f (%.0f%%) worse %d (>100: %d, max %.0f) jerkpen %.3f" % (c, a, s, 100 * s / a, len(w), sum(x[0] > 100 for x in w), w[0][0] if w else 0, jr), flush=True)
        for x in w[:show]: print("   %-34s %.1f -> %.1f" % (x[1], x[2], x[3]))
        out.append(rows)
    return out
if __name__ == "__main__":
    exe = os.path.join(H, sys.argv[1]); main(exe, sys.argv[2:], int(os.environ.get("SHOW", 0)))
