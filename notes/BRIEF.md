# SBCollide: shared brief for the 5 parallel agents (2026-11-27)

Goal of this round: raise **accuracy** (fewer body-in-body overlaps, no scene made worse than the source animation),
**quality** (smooth, no snapping/jitter, robust, observable) and **performance** (per-frame ms) of SBCollide, a live
collision plugin for Stellar Blade (UE4SS C++ mod) that keeps Eve and her scene partners from clipping during
ATOOL/PEFA sex scenes ported from Skyrim.

## Inspiration (Skyrim SMP)
Keep the design of Skyrim's **HDT-SMP / CBPC** as the model for "things that work": per-bone sphere/capsule colliders with
a collision margin, collision groups / filters (what may collide with what; pairs that must NOT collide, e.g. genitals,
hands where touch is intended), a cheap broadphase before any narrowphase, spring/soft-body bones driven by the collision
(jiggle that dents and rebounds, not a fixed offset), per-bone tunables (stiffness, damping, max displacement, margin),
distance-limited / early-out work, and fixed cost independent of scene count. When you pick between two designs, prefer the
one SMP/CBPC would use unless the game or our data says otherwise. Say in your notes where you borrowed an idea.

## Where things are
Repo root: `D:\Projects\sb-skyrim-anims` (git repo; `plugin/` is NOT tracked: the root `.gitignore` is a whitelist, so
there is NO worktree isolation and NO git history for the plugin). Plugin: `plugin/SBCollide/`.
- `dllmain.cpp` (~1150 lines, one big file: config, scan/find partners, Press (spring soft press), pose edit, tick hooks, cost timing, logging)
- `solver.hpp` (separation solver shared by the plugin AND the offline tuner), `fit.hpp` (spring-frame fit), `test_fit.cpp` (unit checks)
- `tune/` offline replay + auto-tuner (`replay*.cpp/.exe`, `tune.py`, `compare.py`, `diag*.py`, `out/{best.json,report.md,scenes.csv}`), 253 backed-up scenes
- `TEST_CASES.md`, `build.ps1`, `release/`, `nexus/` (page text, RELEASE_CHECK.md)
- Design history, every version v0.1-v0.46 with the reasons and dead ends: `../../PLUGIN_PLAN.md` (read the whole "Status" log
  from 2026-11-24 on), `../../ALIGNMENT_PLAN.md`, `../../AGENTS.md`, and `D:\Projects\AGENTS.md` (observability rules).
- Memory notes (read what is relevant): the local Claude memory folder (sb-live-crash-lessons.md for safe probing rules).
- Current: v0.46 built (`release/SBCollide_0.46.zip`), in game: partner found, soft press works, cost avg 0.25 ms/frame, 2 s scan frame ~4-5 ms.
- Host: private UE4SS "SB-UE4SS 1.3" (v3.0.1 Beta, SHA 08a0733). Build: `plugin/SBCollide/build.ps1` (see PLUGIN_PLAN "Build route").

## Known open problems (start here)
1. 37 of 253 scenes end WORSE than the raw animation (8 by >100): CrabUnder 95->1296, CMiss 163->721, RCGSquatUp, TBJ_573.
2. Tuner takes 8.4 h per run; objective/score is a single scalar, fixed 253-scene set, no held-out split.
3. 2 s partner scan frame costs ~4-5 ms (walks every actor's attachment tree; 13k actors / 150 skeletal meshes in the level);
   no broadphase; per-frame cost has no budget/guard.
4. Adam uses Eve's physics asset (Eve-sized shapes); Tachy/Adam soft press partly untested (TEST_CASES D4/D5); creature partners (Naytiba) have no profile.
5. Observability audit against `D:\Projects\AGENTS.md` never done for SBCollide (log file, identity line, "waiting" counters, README "If something goes wrong").

## HARD RULES (all agents)
- **File ownership** (agents edit the same directory at once; the plugin has no git): edit ONLY your own files. `dllmain.cpp`
  is shared by agents 3, 4 and 5: use small exact-string `Edit` calls inside your own region only (never rewrite/reformat the
  file, never move code, never rename shared symbols); re-read the area right before each edit. If you need a change in
  someone else's area, write it in your notes file under "Requests" instead.
- **Never bump `ModVersion`, never touch `release/`, `nexus/`, `PLUGIN_PLAN.md`, `CFG_DEFAULTS` values** (the orchestrator does that at
  integration). Never install to the game folder; the game may be running. Build only with `build.ps1 -NoInstall`, and take the
  lock first: create `plugin/SBCollide/.build.lock` (atomic: `mkdir`), build, remove it; if it exists wait 20 s and retry.
  If a build output path would be shared, build to your own scratch copy instead. The test exe / replay exe likewise: use your own output names.
- No in-game testing is possible. Evidence = unit checks (`test_fit.cpp`), offline replay on the 253 scenes, microbenchmarks. State
  clearly what is verified offline and what is NOT verified in game. Never claim in-game results.
- **Observability is required** (D:\Projects\AGENTS.md): every new behaviour logs a line with the numbers (`[SBCollide]` tag),
  no silent failure, exceptions caught at every hook/callback boundary, errors carry context. Tests for key log lines where feasible.
- Safe probing (sb-live-crash-lessons.md): no new reflection sweeps over arbitrary components; never touch non-scene components.
- Do not commit anything, do not publish, do not push. Never copy secrets or the user's e-mail into any file.
- Keep it lazy (ponytail): shortest change that achieves the measured gain; no speculative config keys, no abstractions for one use.
  Every non-trivial logic change leaves a runnable check behind (test_fit case or replay metric).
- Windows 11; shell is Git Bash/PowerShell; Python 3.10; tgrep is installed for big-tree search.

## Method for every agent: spike -> design -> implement -> review loop
1. **Spike**: measure first (baseline numbers from replay/microbench/log reading). Write what you found to your notes file.
2. **Design**: 1 short section in your notes: the change, why (SMP/CBPC precedent), the metric that must move, the risk.
3. **Implement** in your own files, with the check.
4. **Review loop (infinite until clean)**: invoke the `code-review` skill (Skill tool, level `high`) on your own diff / files, fix every
   real finding, run the checks again, and re-run the review. Repeat until a full round returns zero findings (or only
   nits you explicitly accept and list). If the Skill tool is unavailable to you, review by hand with a written checklist
   (correctness, lifetime/copy safety, off-by-one, NaN/inf, threading: hooks run on the game thread, observability) and loop the same way.
   Record each round (findings count, what changed) in your notes. A round that you "feel is fine" without re-reading the diff does not count.
5. **Report** (final message, <= 250 words): metrics before/after (numbers), files changed, what is verified offline vs not
   verified in game, requests for other areas, residual risks. Notes file: `plugin/SBCollide/notes/agent-<N>-<slug>.md`.
