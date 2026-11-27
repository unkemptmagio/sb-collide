# Agent 2: offline evaluation + tuner (2026-11-27)

## How to run (acceptance test for solver changes)
```
cd plugin/SBCollide/tune
python harness.py                                   # all 253 scenes, current solver.hpp + dllmain.cpp CFG_DEFAULTS, ~75 s cold, ~3 s cached
python harness.py --save-baseline out/baseline_x.json
python harness.py --baseline out/baseline_agent2.json   # diff table, exit code 3 + "RESULT: FAIL (...)" on a regression
python harness.py --set sep_strength=1.2 --set pad=10   # override settings; --limit 40 / --scenes ACG,CrabUnder for a subset
python harness.py --priority normal --workers 8     # default is BELOW-normal at (cpu-2) workers; use normal if other jobs hog the CPU
python compare.py '{"max_reach_cm":4}' [--best]     # candidate settings, one line each for all / train / heldout
python tune.py [--write-best]                       # coarse-to-fine tune on TRAIN scenes -> out/best_a2.json, out/tune_report_a2.md
```
Report: overlap (animation vs solver), scenes worse than animation (count, >100, added, top 10), worst case, jerk growth, snap
(max correction step cm/frame and deg/frame, bone-frames above 3 cm or 10 deg), solver ms/frame, tuner objective; each for all /
train / heldout. Held-out = sha1(scene key) % 5 == 4 (47 of 253, stable when scenes are added); tune.py never sees them.
Needs: Visual Studio 2022 (the exe `tune/replay_a2_<hash>.exe` is rebuilt automatically when solver.hpp / fit.hpp / replay_a2.cpp change; other
agents' exes are never touched). A new setting added to SepParams / CFG_DEFAULTS must also be registered in `replay_a2.cpp` (the `keys` map),
otherwise the report ends with "plugin settings NOT simulated: ..." and the setting is not applied offline. If solver.hpp's API changes so
replay_a2.cpp no longer compiles, harness prints the compiler output and stops (fix the 3 solver calls in replay_a2.cpp).
Cached per (exe hash, simulated settings, scene input) in `out/cache_a2/`; delete the folder to force a recompute.

## Spike: why a tuner run took 8.4 h
Profile of one scene (CrabUnder, 300 frames, 2 actors), cProfile: replay.exe 0.045 s; npz load 0.03 s; Python metric 100 s (!):
`body._skin_n` (numpy) is called 4x per scored frame x 30 frames, each call = every skin point (about 2700) against every part direction
table (50 parts x 150-750 directions) with a dense matmul + where/max, about 0.8 s per call. So 99.9% of a trial was the Python skin metric,
not the solver. On top of that: every trial re-evaluated 24 scenes x 2 rounds x ~40 values, with no cache for the "before" side except
`.ov0.npy`; one trial per setting value (no early stop, no coarse stage); the 506 full-set evaluations at the end (default + tuned) cost as
much as the whole search; workers were `cpu-1` processes at idle priority while the machine was busy.
What the objective rewards: `(sum ov1 + sum over worsened scenes of (ov1-ov0)) / sum ov0 + 0.5 * mean per-scene jerk growth + 0.05 * slip`.
Total overlap is dominated by a few huge scenes (the top 10 scenes carry 34% of the animation overlap, the top 25 carry 62%), so the first term rewards fixing those;
worsened scenes count twice (their added overlap is in both numerator terms). The jerk term is a per-scene RATIO (jerk1/jerk0 - 1, floored at 0),
so a quiet scene with tiny animation jerk counts as much as a busy one. Slip was always 0 in MULTI mode (pins are not measured), so the
new objective drops it. Nothing in it rewards "no snapping" directly (only mean accel growth of 10 bones); the harness adds
max / mean correction step and snap counts as separate metrics (not in the scalar).

## Design (what changed, why)
- Metric moved into C++ (`replay_a2.cpp`): exact port of `_skin_n` (same 0.97 direction cone, TOL 2.5, pelvis excluded) with an exact
  cull (a part whose bounding radius cannot beat the best distance so far is skipped). Python only writes the skin model once per scene
  (`cache/<key>.body`) and the harness fans the exe out. Borrowed from SMP/CBPC: broadphase-before-narrowphase.
- Parity (253 scenes, old settings from the 8.4 h run vs harness with the same settings): animation overlap 128441 vs 128438, solver 59440 vs 59419,
  scenes worse 36 vs 36 (8 vs 8 above 100). Float32 skin tables vs float64 explain the 0.03%.
- Snap metric = frame-to-frame change of the solver's own correction (edited minus animated pose, per bone: position cm and rotation deg),
  so animation motion itself never counts.
- Held-out split + coarse-to-fine search in tune.py (see its header).

## Numbers


| | before | after |
|---|---|---|
| one scene metric (animation + solver) | ~100 s CPU (Python `_skin_n`) | 0.3 s (C++, exact cull of parts that cannot be deeper than TOL) |
| all 253 scenes, one settings point | ~7 h CPU (about 30 min on 15 cores) | 9 s wall on 8 workers (cold), 1-3 s cached |
| full tune (default + search + 2 x 253 final scenes) | 8.4 h (30180 s, measured 2026-11-25) | 825 s (13.8 min) incl. 186 trials, measured with the v0.46 solver (exe 98f562fc3c) |

Parity with the old Python metric: animation overlap per scene identical to 0.1% (ACG 9.30 / 9.30, CrabUnder 94.80 / 94.77); all-scene totals with the
v0.46 defaults: 128438 anim, 59419 solver, 36 scenes worse (8 above 100): the 8.4 h run reported 128441 / 59440 / 36 / 8.

## Baseline (v0.46 solver.hpp + CFG_DEFAULTS, exe 98f562fc3c) -> tune/out/baseline_agent2.json
overlap 128438 -> 59419 (46.3% left; heldout 58.3% left), 36 scenes worse (8 above 100, +3937 added, worst CrabUnder +1201, CMiss +559),
jerk growth 0.2475, max correction step 23.7 cm/frame and 86 deg/frame (YStand_524), 3964 snap bone-frames, solver 0.05-0.07 ms/frame (median scene), objective 0.617.
Gate thresholds (harness.py THRESH): total overlap +1%, heldout +1.5%, scenes worse +2, overlap added +5%, worst case +10%, jerk +0.02,
max step +25%, snap bone-frames +15%, ms/frame +100% (+0.1 ms, noisy). `--baseline` re-summarizes the baseline over the scenes of the run, so a subset run compares like with like.
NOTE: solver.hpp was edited by agent 1 while I worked (15:24), so a later run is compared against the v0.46 baseline on purpose.

## Tuner finding (to hand to the orchestrator, NOT applied)
Unbounded coarse-to-fine run on v0.46 (train 206 scenes, heldout 47): objective 0.617 -> 0.308 (train 0.581 -> 0.274, heldout 0.724 -> 0.414: the gain
carries over, no overfit), overlap 59419 -> 21457, scenes worse 36 -> 30. But the settings walked far off the shipped grid:
sep_strength 2.19, sep_rate 2.54, max_spine 16.9, max_head 5.6, arm_swivel 10.5, leg_swivel 8.4, max_reach 16, pin_dist 10, swivel_speed 19,
shape_pad_cm 25.4 (kept in out/best_a2_unbounded.json / tune_report_a2_unbounded.md). A 25 cm shape pad is "push the partner far away", which the objective
rewards (no displacement or look cost) and which has not been seen in game: do not ship it. tune.py now clamps refinement to
[0.75 x grid min, 1.25 x grid max]; that bounded run was started but killed because solver.hpp changed under it, so no bounded result exists yet.
Suggested next step for the orchestrator: after agent 1's solver lands, `python tune.py` (about 15 min), look at jerk / step / worse in `compare.py --best`, then judge in game.

## Known gaps
- Objective has no displacement-size / pin-slip term (the old slip term was always 0 in MULTI mode); `max_corr_cm` is recorded per scene in the run json for adding one.
- Skin model `cache/<key>.body` is not revalidated: delete `cache/*.body` after changing `tune.NPTS`, `SKIP` or `tools/hands.sb_body`.
- ms/frame is wall time per frame of the whole solver block (shape capsules + steps), noisy under parallel load; the gate allows +100% and +0.1 ms.
- Not verified in game: nothing here touches the plugin; all numbers are offline replays of the 253 backed-up scenes (300 frames each).

## Review loop
Round 1 (code-review high on harness.py, replay_a2.cpp, tune.py main, compare.py, test_harness.py): 10 findings (5 important, 5 nit). Fixed: atomic replay input
write, NaN / bad-output guard + tuner checkpoint after every accepted move and failed trial counted as worst, hash-based stable held-out split (+ test), skin-model
file in the cache key, `best.json` also writes legacy `pad`, compare.py validates keys, baseline compared on common scenes and never saved when the gate fails,
unique exe tmp name per process, stale tune.py comment, missing-key guards. Accepted and listed under Known gaps: objective without slip/displacement term, result-cache not pruned.
Rounds 2-5 (code-review high, orchestrator request): findings fixed each round (atomic pid tmp files, empty-gate and subset-baseline guards, tuner_objective correction term, exe input validation, per-scene error context, partial-checkpoint then promote, start_log per AGENTS.md, solver defaults read from the exe, finger_* + pin_reach_cm keys, legacy best.json keys). Round 5 left only nits, accepted: no slip metric (corr term instead), result cache not pruned, start_log tee not restored, exe accepts nA!=2 (overlap scores actors 0 and 1 only), stale-input hash for shapes json (pre-existing), no start_log unit test. test_harness ALL OK.
