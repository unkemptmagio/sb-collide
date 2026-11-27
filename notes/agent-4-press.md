# Agent 4: soft press / jiggle + participant shape quality (2026-11-27)

Files: `press_math.hpp` (pure math + data tables, mine), `test_press.cpp` (mine), dllmain.cpp regions: Cfg (3 new keys), Soft, Collider,
config parser, readShapes (+shapePA, meshOf), fitShapes (new), setupPart (shape / profile block), restore, gatherColliders, pressStep,
on_unreal_init loops (hz/zeta/ignore/grp).

## Spike (read code + dumped shapes, no in-game)

(a) v0.46 `pressStep`: want = clamp_len(combine(push_out per collider) * strength, max_*); smooth = first-order follow (rate_in 30 /
rate_out 10 per s); writes sloc = pp + smooth, svel = 0, node MaxDisplacement = max(orig, m + 0.5), stiffness ramps to 20 over the first cm.
- depth -> displacement: 1:1 (the full penetration depth), flat at the cap: slope 1 -> 0 kink at the cap. MaxDisplacement is raised by
  0.5 cm above the dent, never the limiter; the limiter is cfg.max_*.
- Stable: no overshoot, no ringing (first-order filter, svel forced 0), no pop at contact start (push_out is continuous in depth, the
  filter continuous in time). Weak point: it is NOT a jiggle. Release is an exponential decay (rate_out 10: 95 % in 0.3 s); the
  engine spring takes over at |dent| < 0.5 mm with zero velocity, so there is no rebound. The rate switch (rate_in when growing,
  rate_out when shrinking) also biases the dent upward at thrust frequency (fast pulses never fully release).
- Thrust (1-2 Hz) vs the filter: tau_in 33 ms, tau_out 100 ms: dent follows, lags the contact by ~0.1 s on release.
(b) Adam: `tune/shapes/CH_NPC_Adam_01_Body.json` is byte-for-byte Eve's asset (60 shapes, identical radii/centres to `CH_P_EVE_08`). His skeleton
is not Eve's (measured with `tools/ue.py load_skeleton`, bone-to-child distance Adam / Eve): Spine->Spine1 1.31, Spine1->Spine2 1.80,
Neck->Head 1.98, Clavicle->UpperArm 1.66, UpperArm->Forearm 1.10, Forearm->Hand 1.09, Thigh->Calf 0.91, Calf->Foot 1.05, Pelvis->Thigh 0.77.
So his torso/shoulders are much longer than the shapes, legs a touch shorter. Tachy has her own asset (different Spine2/Pelvis/Head
shapes, Ab_Hair), so her shapes are not touched.
(c) Naytiba: `CH_M_NA_21_Body` is a plain mesh on a SkeletalMeshActor, no AnimBP, same `Bip001-*` names (CREATURE_SPIKE). With v0.46 it
would be a participant and, if its class matches Eve's mesh class, `movable` = biped pose edit (wrong: proportions 0.81 leg / 1.26 arm / 1.31
torso vs Eve) and rejected when it has < 5 body shapes (no asset).
(d) Collisions today: partnerCols (hands, fingers, forearms, head, chest, pelvis, thighs, calves) press every soft area; hard shapes
exclude Pelvis/Hand/Finger/Toe in `solver.hpp hardBone` (agent 1's, left alone). No data-driven pair exclusion existed.

## Design / what shipped (each behind a key; all keys default ON, parser accepts them, `0` = v0.46 behaviour)

1. `press_spring` (SMP/CBPC precedent: per-bone spring with frequency + damping, soft displacement limit): the dent is a damped spring
   (`pm::spring_step`, exact closed form, stable for any dt, dt clamped 0.1 s) toward `want`, per area tuning `pm::soft_tuning`
   (breast 5 Hz / zeta 0.45 = ~20 % rebound, hip 6 / 0.65, thigh 7 / 0.8 = none). Cap is `pm::soft_cap` (linear to 0.5 max, then tanh,
   C1, never above max). The bone is handed back to the engine only when settled (`spring_rest`: < 0.5 mm and < 2 cm/s), not at the
   first frame under 0.5 mm. Metric (test_press): 4 cm dent, release at 60 fps: breast undershoot 0.81 cm, settled in 17 frames; hip 0.26 cm / 10;
   thigh 0.06 cm / 8; contact start: max 1.18 cm per frame (v0.46: 1.57), peak 4.81 cm for a 4 cm step target (the rebound of the
   attack; real targets ramp, not step). Risk: outward overshoot of the breast beyond rest is ~0.8 cm for a 4 cm dent; if it reads wrong in
   game set breast zeta to 0.7 in `soft_tuning` or `press_spring = 0`.
2. `shape_fit`: participants whose physics asset is Eve's (Adam) get each body shape stretched along its bone by the live bone-length
   ratio (his pose / Eve's pose, component-space `xf`, clamp 0.75-1.3); radius untouched (the pad covers girth). Table `pm::seg_table`.
   Logged: `shape fit <mesh>: ... avg ratio ... | Spine 1.30 ...`. Skipped when fewer than 4 ratios measurable.
3. `creature_profile` (mesh name `CH_M_*`): `pm::profile_for` -> poseEdit false (collides + presses Eve only, never moved), softPress false (no
   anim-graph probing, no springs), and when it has no physics asset (or < 5 shapes) its shapes are Eve's `Bip001-*` shapes scaled
   isotropically by its bone ratios (`fitShapes(proxy=true)`). If the ratios cannot be measured or Eve's shapes are missing it ends in
   the old "fewer than 5 body shapes" rejection, which is the safe default (no PA, no proxy: nothing happens, logged with the reason).
4. Collision groups (`Collider.grp = pm::grp_of(bone)`) and `Soft.ignore = pm::ignore_mask(bone)` from the data table
   `pm::kPressIgnore`. Shipped table is EMPTY: no evidence yet for a pair that should stop pressing (hands must touch; the pelvis dents
   hips/thighs and the contact bones are never moved by the press, so genital contact holds at 0 cm by construction). One line in the
   table turns a pair off. Checked by test_press only (the mechanism), not in a scene.

## Checks (offline)
`cl /EHsc /std:c++20 test_press.cpp && test_press.exe`: soft_cap (linear, monotone, C1, <= cap, nan), spring (exact == 5 us Euler reference,
semigroup, settles per area, no nan for dt/hz/zeta extremes), groups + ignore mask, seg_ratio/stretch/scale_iso, profile. All pass.
NOT verified: anything in game; the xf-based ratio measurement and `fitShapes` on a live Adam; the proxy on a live Naytiba; spring feel.

## Requests
- Agent 5: add to CFG_DEFAULTS (section "partners") `press_spring = 1`, `shape_fit = 1`, `creature_profile = 1`; put the three in the
  startup config line; the `on=... pressing:` status line could append `press_spring`. New log lines (tag [SBCollide]): `shape fit ...`,
  `participant ... profile creature: no pose edit, no soft press`.
- Agent 1 (info): `hardBone` still excludes Pelvis/Hand/Finger/Toe; nothing needed. Shape stretch happens before `bindShapes`.
- Agent 3 (info): `idleClear` still works (Soft.saved stays true while the spring rings). Part setup now measures ~56 `xf` calls once per setup.

## Review rounds (code-review skill, level high, no git so files given by path)
- Round 1: 2 important + 6 nits + 1 pre-existing. Fixed: ratio clamp 0.75-1.3 -> 0.7-2.0 (Adam's measured 1.66/1.80/1.98 were being cut) + raw ratio and
  "(clamped)" in the log; proxy trigger now counts hardBone shapes like setup does; skip reason logged once per mesh; spring clamped to max_* (a limit);
  readShapes no longer caches "no asset"; NaN/inf guards + knee clamp in soft_cap; dead seg_child removed; tests: NDEBUG-proof, tighter bound, inf cases.
- Round 2: 2 important + 8 nits. Fixed: creature colliders for bones it lacks are skipped (colOk, else spheres at its origin); specific failWhy kept;
  measurable-only ratio counting; proxy ratio cap 4; outward velocity dropped at the limit; false group-mismatch warning only when cols non-empty.
- Round 3: 1 important + 6 nits. Fixed: Eve's shapes re-read when empty before a proxy; colOk only for partnerCols; proxy built in a local vector;
  measurable test matches seg_ratio (> 1 cm). Accepted nits: girth scales with length in the proxy (cap 4; log shows clamped); colOk / spring clamp logic
  is in dllmain not in a pure function (not unit-tested); colOk size mismatch fails open silently (list sizes are constants).
- Compile check: `MSBuild SBCollide.vcxproj /t:ClCompile` into a scratch IntDir (the shared .build.lock was held by another agent the whole time, no link, no
  main.dll produced by me): dllmain.cpp compiles, 0 errors. test_press.exe passes. A whole-file python rewrite of dllmain.cpp at one point
  (read+write, ~1 s) may have raced another agent's edit: I re-verified all of my edits are present, but others should re-check theirs.
- Requests added: Agent 3: a rejected Part is retried only when its mesh changes; a part rejected for "no physics asset" or "creature proxy needs ..." should
  be retried after a few seconds (asset / Eve's shapes may arrive a frame later). Agent 5: version strings still 0.46; config keys (see above).
