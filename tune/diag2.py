import tune, numpy as np, os, subprocess
k = [f[:-4] for f in os.listdir(tune.CACHE) if f.startswith('B_B_YMiss_526') and f.endswith('.npz')][0]
Z = np.load(os.path.join(tune.CACHE, k + '.npz')); en = list(Z['enames']); EP = Z['EP']; nB = EP.shape[1]
r = subprocess.run([tune.REPLAY, os.path.join(tune.CACHE, k + '.bin'), 'o.out'], capture_output=True, text=True)
nB2, F, nC, nL = map(int, r.stdout.split()); raw = np.fromfile('o.out', np.float32).reshape(F, -1); os.remove('o.out')
EP2 = raw[:, :nB * 7].reshape(F, nB, 7)[:, :, 4:7]; st = raw[:, nB * 7:]; L = st[:, 2 + nC:].reshape(F, nL, 4)
for n in tune.KEY + ['Bip001-L-Thigh']:
    i = en.index(n); a0 = np.linalg.norm(EP[2:, i] - 2 * EP[1:-1, i] + EP[:-2, i], axis=1).mean(); a1 = np.linalg.norm(EP2[2:, i] - 2 * EP2[1:-1, i] + EP2[:-2, i], axis=1).mean()
    print('%-18s jerk %.3f -> %.3f   mean move %.2f cm' % (n, a0, a1, np.linalg.norm(EP2[:, i] - EP[:, i], axis=1).mean()))
np.set_printoptions(precision=1, suppress=True, linewidth=220)
print('limb pinned/reach/swivel/cap every 5 frames, limbs LArm RArm LLeg RLeg'); print(L[100:160:3].reshape(-1, 16))
