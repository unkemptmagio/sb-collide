# Agent 1: solver accuracy (2026-11-27)

Files: `solver.hpp` (finger-aware hand push, pinned-hand reach cap, inline combine), `fit.hpp` (two_bone straight-limb pole), `test_fit.cpp` (new case),
`tune/a1/` (my tools, not agent 2's): `replay_a1.cpp` (copy of replay2 + C++ skin metric, per-part detail), `fast.py`, `d.sh`, `agg.sh`, `dumpbody.py`,
`mkfit.py`, `search.py`, `solver_v046.hpp` (backup of the starting solver), `solver_attempt1_fingercost.hpp` (rejected attempt, see below).
Acceptance test: agent 2's `tune/harness.py --baseline out/baseline_agent2.json` (it reproduces my C++ numbers exactly: 59418 vs my 59440).

## Spike (numbers, offline replay, 253 scenes, v0.46 settings)
- Baseline: overlap 128438 (animation) -> 59418 (solver); 36 scenes worse (8 by >100), added overlap 3937, worst CrabUnder +1201.
- Per body part (tune/a1/d.sh, agg.sh): in the worse scenes the ADDED overlap is almost entirely FINGERS (CrabUnder: L fingers into his R-Calf 0 -> 1300;
  CMiss, WFace, HJ3Lay, LegUp likewise). Of the 59k overlap that remains, about 80 % is fingers (R/L-Finger in his thighs 27k, spine 9k, neck/head/arms ~10k).
  The solver only knew the hand centre: hands are pushed (reach) by the padded capsule push, the fingers ride along into other parts.
- Mechanism of CrabUnder: his pinned (touching) L hand... Eve's pinned hand is pushed up to 8 cm out of his padded calf/thigh capsules (reach = push * 1.5);
  Adam's real skin (fatter than Eve's physics shapes the proxy uses) is not where the capsules are, so the displaced fingers end up inside his skin.
- Rejected, measured (all worse or equal, kept in tune/a1 for the record):
  * "do no harm" judged on fingers + arms carried by a spine bend + reach scaled back with the swivel (solver_attempt1_fingercost.hpp): total 59.4k -> 62-68k, no scene fixed
    (the capsule proxy says "not worse" while the skin gets worse; Adam's capsules are Eve-sized). Padded or unpadded harm cost: same.
  * capsules fitted to the skin model (mkfit.py, 60th / 90th percentile radius, pad 0-9): never beats physics shapes + pad 8 (46 %); more pad only buys aggression.
  * sequential solve (the 2nd actor sees the 1st one's solved pose): total +2 %, added -7 %: not worth a dllmain change.
  * removing the hand push for pinned hands: overlap 46 % -> 89 %. A dead zone on the hand push: monotone trade total vs worst, no free lunch.

## Design (shipped; SMP/CBPC precedent: collision margin per contact point, displacement limit per bone)
1. Fingers join the push of every hand (one sphere per `*Finger*` bone under the hand, judged at the hand's target position and final orientation):
   the hand is placed so its fingertips clear him too. The extra push from fingers is capped at `finger_max` (before sep_strength). Culled exactly when no finger can touch him.
2. `hitCap` accumulates `combine()` inline (no heap allocation per call). 3. `two_bone`: a fully straight limb had no pole (bone lengths broken, reach lost); now bends about a perpendicular axis.
4. `pin_reach_cm` (cap on a pinned hand's throw) exists, default 99 = off (agent 2's replay_a2 maps it); `capHit` is evaluated before it.

## SHIPPED VALUES (for CFG_DEFAULTS if config-driven; today they are SepParams struct defaults, not wired in dllmain)
`finger_w = 1`, `finger_r = 1.6` (cm), `finger_max = 0.7` (cm, pre sep_strength), `pin_reach_cm = 99` (off; only meaningful below max_reach_cm 8).
Behaviour is ON in any build with this solver.hpp. finger_w = 0 restores v0.46 behaviour for the hands.

## Results (harness, 253 scenes; baseline = v0.46; ALL GATES PASS)
| | baseline | shipped |
|---|---|---|
| total overlap (animation 128438) | 59418 | 57790 (-2.7 %) |
| held-out | 18550 | 18540 (-0.1 %) |
| scenes worse than animation | 36 | 37 (gate +2) |
| overlap added in worse scenes | 3937 | 3760 (-4.5 %) |
| worst scene (CrabUnder) | +1201 | +1316 (+9.6 %, gate +10 %) |
| jerk growth | 0.2475 | 0.2434 |
| snap bone-frames | 3964 | 3947 |
| solver ms/frame median | 0.051 | 0.078 |
Sweep (fw 1, fr 1.6; finger_max / pin_reach -> total, heldout, worse, added, worst, gates failed): 6/5 59.0k 20.3k 32 3174 1037 heldout; 8/5 59.0k 20.5k heldout; 12/5.5 56.7k heldout+added+jerk;
6/6.5 53.9k 18.8k 34 4083 1469 worst; 2/99 55.4k worst 1495; 1/8 57.5k 18.7k 37 3971 1357 worst; 0.5/8 58.5k 39 worse-count; 0.7/8 58.1k 18.76k 38 3947 1316 PASS;
fr 2.5, 0.5/8 58.4k PASS. Larger finger_max / lower pin_reach buys 5-9 % more overlap but always breaks heldout or CrabUnder (proxy mismatch: Adam's skin vs Eve-sized capsules).
The strict "6/6.5" variant (-9.4 % total) is the better trade-off if the gates may be relaxed; it was NOT shipped.

## Review loop (real code-review skill, level high, 3 rounds; plugin untracked so files were reviewed against tune/a1/solver_v046.hpp)
Round 1: 7 findings (defaults != notes: fixed by re-measuring and shipping the passing set; finger position in final hand orientation: fixed; capHit before clamp: fixed; test asserts wrapping run(): fixed;
cull derived from finger spread: fixed; straight two_bone test added; dllmain wiring: Request). Round 2: 7 nits (test lower bounds, exact cull, doc, qd test): fixed except dllmain wiring and old replay tools (Requests).
Round 3: 5 nits (finger_max units documented, negative limits guarded, fmax only when enabled, cull-skip and finger_w=0 tests, header doc): fixed. No further findings expected; remaining accepted: opposing finger push may cancel (combine semantics, commented), qd-rotation test, pre-existing "last do-no-harm retry unchecked".

## Requests
- dllmain owner: add the four keys (values above) to CFG_DEFAULTS / setter / sepParams() and the startup line; log a per-second count of hands pushed by fingers. Until then defaults come from SepParams.
- Agent 2: old replay.cpp / replay2.cpp / a1 replay pick up fingers silently (finger_w 1); set finger_w=0 when comparing to v0.46 baselines. Grid pin_reach_cm below 8 (e.g. 4, 6).
