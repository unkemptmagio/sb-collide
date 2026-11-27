import tune, numpy as np, os
from multiprocessing import Pool
if __name__ == '__main__':
    keys = sorted(f[:-4] for f in os.listdir(tune.CACHE) if f.endswith('.npz'))
    rng = np.random.default_rng(7); sample = sorted(rng.choice(keys, 24, replace=False).tolist())
    with Pool(15) as p: rows = p.map(tune.evaluate, [(k, tune.DEFAULT) for k in sample])
    for r in rows: print('%-34s ov %6.1f -> %6.1f  jerk %.3f -> %.3f  spine %.1f swivel %.1f reach %.1f caps %.2f' % (r['key'][:34], r['ov0'], r['ov1'], r['jerk0'], r['jerk1'], r['spine'], r['swivel'], r['reach'], r['caps']))
    print('sum ov', sum(r['ov0'] for r in rows), sum(r['ov1'] for r in rows), 'jerk', sum(r['jerk0'] for r in rows), sum(r['jerk1'] for r in rows))
