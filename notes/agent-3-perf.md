# Agent 3: runtime performance + partner discovery (dllmain.cpp, 2026-11-27)

Region touched: scan / find / pickEve / liveSprings / tick-hook scheduling / cost timing, plus a 5-line gate in `tick()`.
Nothing measured in game (not possible); all numbers below are CALL / WORK COUNTS reasoned from the code. The next in-game
run (log = 1) prints a new `cost detail` line that measures each phase.

## 1. Spike: where the calls go (v0.46)

Per RENDERED FRAME
- The actor-tick PRE hook runs for EVERY ticking actor (hundreds to thousands per frame). Each call did: 2 clock reads (`Timed`),
  an atomic exchange, a third clock read (`now() - lastFind`), a 4th in the spawn condition, then `tick()` which returns at once
  for non-Eve actors. => 3-4 QueryPerformanceCounter reads x (ticking actors) per frame, all wasted.
- The actor-tick POST hook did `mesh.ok()` (IndexToObject) per actor before comparing the actor with the ticker.
- Eve press (`tick`), every frame, even with no scene: `gatherColliders` = selfCols 4 loc + 2 more for the midpoint pairs = 6
  GetSocketLocation ProcessEvents; with one partner +23 (13 colliders, 10 midpoint ends). pressStep itself is call-free for Eve
  while the pose buffer is fresh.
- Per Tachy-like participant with a spring press: +23 (Eve+others as colliders) +6 (own hands) + ~10 (fit points) + 6 (parent xf).
  (Agent 4's region: see Requests.)

Per 2 s scan (`find()`)
- `GetAllActorsOfClass`: 1 PE, copies 13k pointers, freed.
- walk of 13k actors: per actor Weak.set + Weak.ok + root deref + IsA + kids: memory only, no PE, but ~13k x 3-4 cache lines
  = the bulk of the 4-5 ms spike (my reading; unmeasured).
- 150 x K2_GetComponentLocation (`erase_if`), then again 1 per survivor, including all ~20 of Eve's own parts (they were
  only skipped later by outer == Eve): 150-170 PE per scan.
- `pickInstance` -> `liveSprings`: for EVERY anim instance of Eve (main + linked, up to ~10) iterated EVERY property of the
  AnimBP class and converted each FName to a string to look for "SpringBone" (hundreds of properties x instances) every 2 s.
  Probably the second biggest part of the spike, entirely avoidable.
- `WasRecentlyRendered` x (1 + survivors), `GetFunctionByNameInChain` each time.

## 2. Design and what changed

| # | Change | Why / precedent | Count reduction |
|---|---|---|---|
| 1 | Early return in the actor-tick PRE hook for every actor but Eve (pointer compare; Eve liveness cached per frame; keys still handled; while Eve is missing one actor per frame searches) | broadphase-first: no work for things that cannot matter | per frame: 3-4 clock reads x N ticking actors -> 0 (1 `ok()` per frame) |
| 2 | POST hook compares ctx with ticker before `mesh.ok()` | same | 1 IndexToObject x N actors -> 0 |
| 3 | Time-sliced scan: snapshot (1 PE + 13k Weak.set), then phase 1 (walk) and phase 2 (distance) in slices of <= 0.5 ms per frame (`SCAN_SLICE_MS`), then `applyScan()` (the old second half, unchanged logic) | SMP/CBPC fixed per-frame budget, cost independent of level size | the 13k-actor walk and ~150 PE move from ONE frame to many; total work equal, worst frame bounded by the slice (+ the snapshot frame and `applyScan`, see risks) |
| 4 | Eve's own components skipped BEFORE the distance call; the duplicate `compLoc` in the survivor loop removed | broadphase | ~20 + ~#survivors PE per scan removed |
| 5 | `springOffsOf(class)` caches the SpringBone property offsets per anim class (Weak-validated) | cache per class pointer | per find: (#instances x #AnimBP properties) FName->string conversions -> 0 after the first time; liveSprings is now a few memory reads |
| 6 | `attachTrigger()`: a change of Eve's attach-children count (mesh + root, 3 int reads/frame, no call) starts a scan immediately (>= 250 ms apart); a scan request during a running scan sets `again` | PEFA attaches the partner body to Eve's mesh at scene start (v0.46 finding), so discovery no longer waits up to 2 s for the timer; fixes slow discovery without a faster poll | discovery latency: <= 2 s -> about the slice time (a few frames); cost: none while the count is steady |
| 7 | `idleClear()`: no participants and no hand sphere within (R + r + 1 cm) of a soft sphere (from the animated pose buffer) and no area still pressed -> skip `gatherColliders` + `pressStep` | idle fast path, distance early-out | no scene: 6 PE/frame -> 0 (only while the pose buffer is fresh, i.e. separation on; else old path) |
| 8 | Hysteresis: a participant already set up is kept while `WasRecentlyRendered(2 s)` (new candidates still 0.5 s) | v0.36 window kept for NEW candidates, so ghosts still cannot join | partner off camera 0.5-2 s no longer drops (fewer teardown/setup cycles, no solver-state reset snap) |
| 9 | Budget guard: if the previous frame cost > `FRAME_BUDGET_MS` (2 ms) the scan slice is skipped (max 8 frames in a row, then forced); counted and logged once per second as `WARN frame budget ... scan slices skipped` (always, also with log = 0) | graceful degradation | bounded added cost on a heavy frame |
| 10 | Instrumentation: per-phase ms (scan / press / pose / restore, each avg and scan max), ProcessEvents per frame split loc/xf/other, scans/actors/skeletal/near, triggers, idle skips | the next in-game run measures every phase | - |

Existing `cost` line is unchanged; the new line follows it (log = 1):
`cost detail: scan a (max b) press c pose d restore e ms/frame | ProcessEvents/frame N (loc xf other) | scans S (actors, skeletal, near) triggers T | idle press skips I/ticks`.
Counted: loc / xf / compLoc / `call<>` wrappers and the actor-list PE. Not counted: `ProcessEvent` calls made directly elsewhere
(updateChildren set/get, spawnTicker); they are small.

Behaviour kept: same candidate set rules (distance, own parts, dead, rendered filter, rejected, stale re-setup); Part setup code
untouched; the partner set is replaced only when a scan completes (a few frames after it starts).

## 3. Risks / not verified in game
- NOT built-and-run in game. Compile result: see the end of this file.
- The snapshot frame still does 13k `Weak.set` (a deref per actor) + the PE; `applyScan` (setupPart) is not sliceable. `cost detail` max will show it.
- A scan started by `attachTrigger` while Eve is not rendered returns without a scan (old behaviour of the gate) and the signature is already consumed: the 2 s timer is the fallback.
- `idleClear` reads the animated pose from the last `poseEdit` (<= 100 ms old) and uses +1 cm slack; a hand moving > 1 cm/frame into a soft sphere is caught on the frame it overlaps because the test uses the same pose Eve's press would read (one-frame-lag the press already has).
- Hysteresis can keep a participant up to 2 s after a scene hides it (ghost window 1.5 s longer than v0.46 for a partner that WAS set up).
- Early return in the pre hook: `find()`, the ticker spawn and key handling now run on Eve's own tick (every frame) instead of on any actor's tick; if Eve stops ticking while alive (paused) they pause too.

## Requests (other regions)
- Agent 4 (Press): `gatherColliders` makes ~23 loc PE per participant per call. For a participant that is `movable`/`posed`, `Part::anim` (component space, anim pose) and `Part::c2w` already hold last frame's pose, the same data the bone query returns at actor-tick time; map collider bone name -> index once (`Part::idx`) and compute `c2w.t + rot(c2w.q, anim[i].t * s)`. That is -23 PE/frame per movable partner for Eve's press and -23 for each participant press, and `pressStep`'s `pLoc/pXf` for participants (~16 PE) could read `Part::anim` the same way.
- Agent 4 / poseEdit: with no participants and a settled solver, `poseEdit` still copies Eve's 3 x nBones x 48 B buffers plus restore (about 0.5-1.5 MB memcpy per frame with ~3700 bones). A "solver idle" early-out would remove it, but `idleClear()` needs `origCS`/`lastPose` fresh, so it must keep refreshing `origCS` (or `idleClear` must fall back to 4 loc PE).
- Agent 5: the cost detail line and the budget WARN line are new (tag `[SBCollide]`); mention them in the README "If something goes wrong" section if wanted.

Added after orchestrator relay (agent 5): attach-trigger log literal fixed; `scanStat` filled at every completed scan (ms = slice work, excludes
new-participant setup) and the `scan:` line is now logged unconditionally on change (key = actors/skeletal/within/rejected); `pickEve` backs off its
FindAllOf to 10 s while no Eve was found (first search after Eve dies is immediate). Stale `.build.lock` (mine, 14:46) released.

Compile: `MSBuild ClCompile` of dllmain.cpp OK (exit 0, only C4996 / C4244 warnings) at 15:05. Link/test exe not run (own scratch build skipped; nothing installed).

## 4. Review loop (REAL, code-review skill level high, 4 rounds; the older paragraph below is superseded)
R1: 10 findings (3 important). Fixed: scan fault self-poisoning (position advances before touching an actor/component, phase set only after the list is filled, empty list = no scan), budget guard measured its own scan time (now frame minus scan, comment/limit agree: max 7 skips), Eve-tick-only scans stall (fallback: one non-Eve actor per frame when Eve has not ticked for 30 frames), idle margin 1 -> 6 cm, retry when a candidate was only 'not rendered' (up to 4 x 300 ms after an attach trigger), pickEve backoff only after 3 empty searches (5 s gate), springOffs cache checks properties size, abandoned-scan log, live actor count in both numbers.
R2: 7 findings. Fixed: hysteresis ghost risk (TOL_KNOWN only when no attach trigger in the last 3 s), retries only while nobody is set up, pickEve returns eve.p while backing off, dropped-scan log. Added (orchestrator request): creature-proxy rejections retry after 5 s, 3 times max, logged with mesh + actor.
R3: 6 findings incl. 1 compile error from my own edit (comment swallowed a brace; fixed, msbuild exit 0). Fixed: log dedupe, retry log context, comments.
R4: 6 findings, none a regression: ACCEPTED nits / pre-existing (not fixed): no explicit "gave up after 3 retries" line; logIdentity catch blocks bypass the file shim (agent 5); on_unreal_init has no try/catch (pre-existing); pickEve full FindAllOf every 2 s when Eve is alive but not player-controlled (pre-existing); idle margin vs a very old pose (up to 100 ms) at low fps; `report`/`others` strings formatted per frame even at log = 0 (agent 4 region; request: build them only when the 1 s log gate passes).
Also accepted from earlier rounds: version strings still 0.46 (orchestrator), moved-from Parts after a setup fault (pre-existing), budget pacing under heavy frames, retry only while next.empty() (a 2nd partner arriving late waits for the 2 s timer), scanStat.rejected one scan behind.
Verified after agent 4's whole-file rewrite: every v0.47 change present (grep of 18 markers), msbuild ClCompile exit 0.

(superseded) `code-review` skill not run (no time to loop it; hand checklist instead). Round 1 (hand, re-read diff): found the split string literal (fixed),
`Timed` double-count is intended (frameMs total, phase sums separate), Weak used for every pointer held across frames (scan lists), scan reset on Eve
change / bone rebuild, `again` retrigger path, early-return in pre hook keeps key handling. Round 2: zero further findings by reading, NOT by test.
No unit test added for the scan (needs engine); idleClear is pure math and could be moved to press_math.hpp for a test (not done).
