# SBCollide v0.27: in-game test cases

Installed at `ue4ss\Mods\SBCollide`. Settings: `ue4ss\Mods\SBCollide\config.txt` (Ctrl+Shift+F9 reloads it without a
restart). Diagnostics: `ue4ss\UE4SS.log`, lines starting with `[SBCollide]`. After a session, tell me which cases passed
or failed and what you saw; I read the log.

| Key | What it does |
|---|---|
| Ctrl+Shift+F7 | soft press (collisions) on/off. Default ON |
| Ctrl+Shift+F8 | test press: left breast held 4 cm in |
| Ctrl+Shift+F9 | reload config.txt |
| Ctrl+Shift+F10 | spine bend test: Eve's upper body bent a constant 15 degrees forward or back |
| Ctrl+Shift+F11 | hard separation on/off. Default OFF |

## A. Soft press (phase 1; it already worked in v0.6, so this checks nothing broke)

**A1. Loads cleanly.** Start the game and load a save.
- Pass: no crash. The log shows `v0.7 loaded` and then a `phase 2: N bones, ... ready true` line. Send me that line
  even if it says `ready false`.

**A2. Test press in a scene.** Start any duo scene, then press Ctrl+Shift+F8. Press it again to release.
- Pass: the left breast is visibly pushed in and still jiggles, and it springs back when you release.

**A3. Partner contact.** Play doggy, then cowgirl, then a scene where his hands are on her breasts. Toggle Ctrl+Shift+F7
off and on while watching the contact area.
- Pass: with F7 ON, butt or breasts give way where his body or hands touch, and there's no pulsing or in-out loop.
  With F7 OFF, they pass through as before.
- Tune: `max_hip`, `max_breast`, `strength`, `hand_radius` in config.txt (then press F9).

**A4. No partner.** Walk around normally with no scene running.
- Pass: no change to normal jiggle, and no hitching.

## B. Phase 2 gate: the pose hook (G5)

**B1. Spine bend test, outside a scene.** Stand still and press Ctrl+Shift+F10, then press it again to undo.
- Pass: her upper body (chest, arms, head) visibly bends about 15 degrees and comes back. Hair, clothes and
  breasts follow the body, with no flicker, stretching or crash.
- Log: `spine bend test ON (pose hook ready true)` followed by `spine bend applied in the pose hook (animated N edited N restored N)`, all three about equal.
- If nothing moves, send me the log. If `applied` is missing, the hook never fired. If it is there and nothing
  moved, the edit is being overwritten.
- Note: the bend direction (forward, backward or sideways) is arbitrary for this test. Any visible bend passes.

**B2. Spine bend test, in a scene.** Repeat B1 during a duo scene.
- Pass: same as B1, during the scene.

## C. Phase 2: hard separation (G6)

Turn it on with Ctrl+Shift+F11. To keep it on, set `separation = 1` in config.txt.

**C1. Missionary or any face-to-face scene.** Watch where his chest or arms go through her chest, arms or legs, and
toggle F11 to compare.
- Pass: with F11 ON, her spine bends back a bit and her arms or legs move out of his body instead of through
  it. Genital contact still lines up (pelvises are never moved). No jitter.
- Log: once a second, `sep: partner colliders 12 head pinned ... | Bip001-Spine1 6.0deg/4.1cm ...`.

**C2. Oral scene.** Play a scene where her head is at his pelvis.
- Pass: her head stays where the animation puts it (`head pinned true` in the log). Her arms or shoulders may
  still move out of his thighs.

**C3. Cowgirl.** Watch her thighs against his hips and thighs.
- Pass: her thighs and knees go around his legs instead of through them, and the hips stay aligned.

**C4. Doggy.** Watch her thighs and calves against his.
- Pass: no leg-through-leg. Her back may bend a little where his torso is close.

**C5. Combined.** Turn on F11 and F7 together in a scene where his hands are on her breasts.
- Pass: the breast press still works with separation on, with no flicker or loop. In the log, `fit_ok=true` stays
  true while `sep:` lines show bends.

**C6. Turn off.** Press F11 while a bend is showing.
- Pass: the pose snaps back to the plain animation at once.

**C7. Limb IK, feet pinned (v0.22).** Cowgirl or any kneeling scene, F11 on.
- Pass: where her legs overlap his, the knees swing out around his legs while the feet stay planted where the
  animation puts them. No foot sliding, no knee popping.
- Log: `Bip001-L-Thigh(pinned) reach 0.0cm swivel 12.3deg` (swivel = how far the knee swung).

**C8. Hands on him stay on him.** A scene where her hands rest on his chest or thighs, F11 on.
- Pass: the hands stay on his body while the elbows move out of his torso. `Bip001-L-UpperArm(pinned)` in the log.

**C9. Free hands and hands sinking in.** A scene where her arm passes through his body, or a hand sinks into him.
- Pass: a free arm moves out of his body (`reach` > 0, not pinned); a sinking hand sits on his surface instead.

Tune these in config.txt, then press F9:
- `sep_strength`: how much of each overlap gets resolved.
- `sep_rate`: how fast it follows.
- `max_spine_deg`, `max_head_deg`: the most the spine and neck may bend.
- `arm_swivel_deg`, `leg_swivel_deg`: the most an elbow or knee swings out (defaults 40 and 30).
- `pin_feet` (1 = feet stay planted), `pin_dist` (cm: a hand this close to him counts as touching, so it stays),
  `max_reach_cm` (most a hand or foot is moved).
- `head_pin_cm`: the head-to-pelvis distance that counts as oral.

## D. Participants: any actor (v0.26)

Every actor near Eve with a body physics asset takes part: it collides as the engine's own collision shapes (padded by
`shape_pad_cm`), and bipeds (Adam, Tachy, other humanoids) also move out of her way, sharing the correction with her.

**D1. Adam scene.** Log: `participant: CH_NPC_Adam_01_Body (... body shapes, collides and moves)`, and the `sep:` lines
show `participants 1 (moving 1)` with an `| CH_NPC_Adam_01_Body: ...` part listing his bends.
- Pass: both bodies give way a little where they overlap (his limbs too), no snapping, contact still lines up.

**D2. Tachy scene.** Same as D1 with `CH_NPC_TachyNPC_Body`. Her hair should follow her own bends.

**D4. Partner soft press (v0.27).** A Tachy scene where Eve's hands or body touch Tachy's breasts or butt.
- Pass: Tachy's breasts / butt give way where Eve touches them. Log: `CH_NPC_TachyNPC_Body: ... Ab-L-Breast soft 1.2cm`.
- Also check the log line `participant ... anim graphs: ...` (it tells whether her anim graph has spring nodes, for a
  future jiggle-aware version). Turn it off with `soft_press_partners = 0`.

**D3. Eve only moves.** Set `partner_moves = 0` in config.txt, press F9: only Eve bends again (like v0.25).

## Known limits (expected, not bugs)
- Adam uses Eve's physics asset (the scene mod spawns him as her clone), so his collision shapes are Eve-sized; the
  padding covers most of the difference.
- Actors without a physics asset (the drones) are not participants.
- Overlaps caused by where the pelvises are placed can't be fully fixed by bending (Laying Back Anal is the
  known worst case). The offline hip slide is for those.
- His hands and pelvis are not hard colliders, on purpose: hands are meant to touch (the soft press handles them) and
  the genital contact must hold.

## D5. Participant spring press (v0.29)
Tachy scene, ~10 s. Log: `participant CH_NPC_TachyNPC_Body soft press: springs`, and the `on=... pressing:` line ends with
`| CH_NPC_TachyNPC_Body (fit true): Ab-L-Breast X cm ...`. In game her breasts / butt dent where Eve touches and jiggle back
(not the fixed 4 cm push of v0.27). Adam logs `soft press: pose edit` (no springs). `fit false` / "fit fail" for her = the
spring frame fit is off; send the log.

---

# Round 2026-11-27 (v0.47 candidate): five agents, one build

Everything below is NOT verified in game yet. All lines are in `ue4ss\UE4SS.log` and, since this round, ALSO in
`ue4ss\Mods\SBCollide\SBCollide.log` (same text, timestamped, sessions appended; older lines are in `SBCollide.log.1`). For every case: set
`log = 1` in config.txt first (Ctrl+Shift+F9 reloads), play the scene for ~30 s, then send the log.

## What to send us when it does not work (checklist)
1. `ue4ss\Mods\SBCollide\SBCollide.log` (and `SBCollide.log.1` if the problem was in the previous session).
2. `ue4ss\UE4SS.log` if the game crashed or SBCollide.log is missing (lines starting `[SBCollide]` are enough).
3. `ue4ss\Mods\SBCollide\config.txt` if you changed it.
4. Which pack and slot number, what looks wrong, and whether Ctrl+Shift+F7 (off / on) changes it.
5. Privacy: the logs contain the folder paths of your game (these can include your Windows user name), mod file names and
   your Windows version. They contain no passwords or account data. Replace the user name with `USER` if you prefer.
Look at these lines first (they are always written, also with `log = 0`):
- `host UE4SS: ... the tested build` (or `WARN ... NOT the tested build`) and `config ...: N settings read, R rejected, U unknown`.
- `health: eve ok | springs mapped | pose hook ready ... | participants 1 ...` every 30 s, and `state: ...` whenever one of them changes.
- `waiting for ...` / `still waiting for ...` / `... ready after N s`, `EXCEPTION in ...`, `DISABLED: ...`, `WARN ...`.

## E. Observability (agent 5)
**E1. Startup.** Start the game, load a save. Pass: SBCollide.log exists next to config.txt; first line `=== SBCollide 0.4x start | Windows ... | game exe ...`;
then `own log file`, `game: ... bytes, modified ...`, `host UE4SS: ... sha256 E0CC51CE... - the tested build`, `config ... settings read, 0 rejected, 0 unknown, 0 clamped`,
`3 hooks registered`, `v0.4x loaded`. A `config` line lists every value and `not in the file (defaults used): none` for a fresh config.
**E2. Eve not found / found.** At the main menu (before loading a save) the first `health`/`state` line says `eve MISSING` and
`waiting for Eve (player-controlled ...)`; after loading: `Eve ...: ready after N s`. Pass: both lines present, no silence.
**E3. Health line.** Play 2 minutes inside a scene, then outside. Pass: a `health:` line every 30 s with `participants`, `rejected`,
`scan: ... actors, ... skeletal meshes, ... within 200 cm`, `cost avg ... max ... ms`, `faults none`. In a scene `participants 1` (or more) and `springs mapped`.
A scene where the partner is NOT found must show `participants 0 ... rejected N` and the scan numbers (this is the v0.46 blind spot).
**E4. Config mistakes.** Edit config.txt: `strength = nan`, `max_hip = -3`, `sep_rate = 99999`, `bogus = 1`, a line `foo`, then Ctrl+Shift+F9.
Pass: one `WARN config:` line per mistake (not usable number / negative, using 0 / above its limit / unknown setting / no '='), the rest still applies,
`config reloaded: collisions on/OFF separation ...`. Save the file with Notepad as UTF-8 with BOM: the first key (`enabled`) must still be read.
**E5. Read-only config folder.** Make the SBCollide folder read-only (or delete SBCollide.log and make it read-only). Pass: no crash, a `WARN cannot write ...` line
in UE4SS.log, the mod still works. Restore afterwards.
**E6. Log growth.** `log = 1`, play 10+ minutes. Pass: SBCollide.log stays under about 1 MB (it rotates to SBCollide.log.1), no hitch at the rotation.
**E7. Level change / quit to menu and back.** Pass: `eve MISSING` + `waiting for Eve`, then `ready after`; scenes work again; no `EXCEPTION`.
**E8. Master switch.** Ctrl+Shift+F7 off: `collisions OFF`, pose back to the plain animation within a frame, health line says `collisions OFF`. On again: back.
**E9. Fault breaker (cannot be forced in game).** If any `EXCEPTION in <site>` line appears, send it. 10 in a row (3 for a memory fault) end in
`DISABLED: <site> failed N times in a row, collisions are OFF now` and the game keeps running; Ctrl+Shift+F7 turns it on again.
Offline: `cl /EHsc /std:c++20 test_obs.cpp && test_obs.exe` (log file / rotation / unwritable, config parser, waiter, fault gate, SEH, SHA-256).

## F. Performance round (agent 3: scan / hooks)
Needs `log = 1`. Lines: `cost X ms/frame`, `cost detail: scan ... press ... pose ... restore ... | ProcessEvents/frame ...`, `WARN frame budget ... scan slices skipped`.
**F1. No scene.** Walk around 30 s. Pass: `cost` well under the v0.46 0.25 ms (the number to write down), `idle press skips` close to the tick count.
**F2. Scene start.** Start a scene. Pass: the partner becomes a participant within a few frames of the attach (`attach tree of Eve changed ... partner scan now`, then `participant: ...`), max frame ms in the `cost` line stays small (v0.46: 4-5 ms).
**F3. Partner off camera.** Look away for 1 s: the partner stays a participant (hysteresis, up to 2 s); hidden old partners from earlier scenes never join (`participants` stays 1 across 5 slot changes).
**F4. Budget guard.** If `WARN frame budget` appears, send the line with the cost detail: it says scan slices were skipped on heavy frames.

## G. Press round (agent 4: soft press, shapes, creatures)
**G1. Spring press.** A scene with contact on her breasts (any hands-on scene). Pass: the dent follows, overshoots slightly and settles (breast about 20 % rebound), hips / thighs settle without rebound; no pulsing at thrust rate. `press_spring = 0` gives the old exponential follow: compare.
**G2. Adam shapes fitted.** Adam scene. Log: `shape fit CH_NPC_Adam_01_Body: ... avg ratio ... | Spine 1.30 ...`. Pass: fewer overlaps at his chest / shoulders than before; `shape_fit = 0` turns it off.
**G3. Creature partner (Naytiba).** A creature scene. Log: `participant ... profile creature: no pose edit, no soft press`. Pass: Eve's soft areas give way to the creature, the creature is never moved or bent, no crash. If it ends in `fewer than 5 body shapes`, send the log (the safe default).
**G4. Contact holds.** In every scene the genital contact must still line up (pelvis never moved).

## H. Solver round (agent 1) and tuner / data (agent 2)
Agent 2 changes nothing in the DLL (offline harness `tune/harness.py`, held-out split, C++ metric); its acceptance test for a solver change is
`python harness.py --baseline out/baseline_agent2.json` (RESULT: PASS / FAIL). Agent 1's notes (`notes/agent-1-*.md`) had not appeared when this
was written: whatever it changes in solver.hpp is checked in game with C1-C9 above plus this list.
**H1. Worst offline scenes.** Play the four scenes that ended WORSE than the animation in the offline replay (CrabUnder, CMiss, RCGSquatUp, TBJ_573),
each ~20 s with Ctrl+Shift+F7 off, then on. Pass: with F7 ON the bodies overlap no more than with F7 OFF, no snapping or jitter when F7 is switched, the
`sep:` line shows bends in degrees and cm that match what you see. Fail: worse with F7 ON (send the pack, slot and the `sep:` lines).
**H2. No snap.** Any scene with fast thrusts, F7 on, 30 s. Pass: no visible pop of an arm / leg / spine; the `cost` line max stays small.
**H3. Tuned defaults.** After the orchestrator pastes new CFG_DEFAULTS values: delete config.txt, start the game, and check the `config` line lists them;
`not in the file (defaults used): none`.
