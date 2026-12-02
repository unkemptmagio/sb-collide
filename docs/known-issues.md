# Known issues

## KI-1: excessive breast shaking in scenes (user report, seen on 0.46 and 0.47) - FIXED in 0.49 (confirmed in game 2026-11-27)

**Fixed in 0.49:** Eve's breasts are dented in the final pose (`press_pose = 1`, default) instead of overwriting the game's SpringBone state every frame, so the two no longer fight. Trace of the fixed build: all frames in POSE mode, dent smooth (largest step 0.05 cm/frame), no faults. Details of the investigation follow.
Reported by a user on 0.46; reproduced on 0.47 (screen recording 2026-11-27 16:03 + `SBCollide.log`), so it is NOT caused by the v0.47
spring press (press_spring) alone.

Evidence (0.47 log, Tachy scene, `participants 1` the whole time, so not the ghost-partner pile-up fixed in 0.36):
- `Ab-L-Breast` press 3.4-3.9 cm and `Ab-R-Breast` 2.6-3.5 cm against `max_breast = 4.0` for the whole scene (every 1 s sample, over a minute):
  the press is saturated continuously. `closest gap` is -12 cm: the animation itself overlaps the bodies by 12 cm, so the press target is always above the cap.
- Video (4.8 s): the breast contour changes shape between consecutive 30 fps frames; the crude brightness-centroid measure is 90 % thrust (0.64 Hz),
  so a 4.8 s clip cannot separate a ring from the thrust. A per-frame trace is needed.

Mechanism candidates (pressStep, dllmain.cpp):
1. While an area is pressed the mod sets the engine's SpringBone to `STIFF_PRESS = 20` (stock 400) and `MaxDisplacement = max(orig, dent + 0.5)` (stock 1.0 cm),
   writes `BoneLocation` and zeroes `BoneVelocity` every frame. With the press saturated for the whole scene the breast runs 20x softer and may move 4.5 cm
   under the thrust acceleration: a floppy spring, not a dent. Present since v0.2 (stiffness 20 was chosen because 400 pulled the bone back between our writes).
2. Target flicker at the cap: contacts come and go every thrust while the target is far above the cap.
3. Another mod rewriting the same SpringBone nodes (the CPS `jiggle_control` plugin does, see PLUGIN_PLAN) fighting our writes.
4. (0.47 only, adds to the above) breast spring 5 Hz / zeta 0.45 rings ~0.8 cm after each release.

Experiment (no rebuild; Ctrl+Shift+F9 reloads `config.txt`), same scene, 30 s each:
- A: Ctrl+Shift+F7 (collisions off). Shaking gone -> SBCollide is the cause (go to B). Still there -> game/other mod (check jiggle mods), not us.
- B: collisions on, `max_breast = 0` (press off, separation stays). Gone -> the press; still there -> separation / pose edit.
- C: `press_spring = 0` (v0.46 filter). Gone -> candidate 4; still there -> candidate 1-3.
Attach `SBCollide.log` for each run (rows `pressing:`; with `log = 1`).

Next step if A/B point at the press: add a config key for `STIFF_PRESS` (and a lower `MaxDisplacement` margin), plus a per-frame press/dt trace in the log, then tune. Not done.

### v0.48 knobs for the same experiment (defaults = old behaviour)
- D: `press_stiff = 400` (stock stiffness, press no longer softens the spring) and/or `press_travel_cm = 0` (no extra travel past the dent). Shaking gone -> candidate 1 confirmed.
- E: `trace = 1`, Ctrl+Shift+F9, play 30 s, attach `SBCollide.log`: the `TR f <frame> dt <ms> | Ab-L-Breast want .. dent .. v .. stiff .. max ..` lines show whether
  `want` flickers around the cap (candidate 2), `dt` jumps (frame-time modulation), or `dent` rings with no input change (candidate 4 / 1).

### Findings 2026-11-27 (evening) and the 0.49 change
- F7 (all off) and `max_breast = 0` end the shaking; F11 (body bending off) does not. Eve's breast press is the trigger.
- Trace (stiffness 400, travel 0.5 and 0): the dent we write is smooth, no flicker at the cap, no ringing, identical in both runs. `press_stiff` made no
  visible difference. `press_travel_cm = 0` made the shaking intermittent instead of constant: the game's spring limit decides how much it moves around our
  held position. Conclusion: writing the spring state every frame fights the game's spring.
- 0.49 `press_pose = 1`: Eve's breasts dent in the final pose (poseEdit), spring untouched. Needs in-game confirmation: shaking gone? dent still looks right? partner contact?
  Set `press_pose = 0` to compare with the old behaviour.

## KI-2: "Failed to load dll ... SBCollide ... error code: 0x7f" (user report 2026-12-02; not a bug, wrong UE4SS build)
0x7f = ERROR_PROC_NOT_FOUND: main.dll imports 69 functions from UE4SS.dll and the user's build lacks at least one, so Windows refuses to load it;
the mod never starts and cannot log anything (UE4SS.log has only that one line). Same 69 imports in 0.46 and 0.49, so it is not a regression.
Checked against real builds on the dev machine (symbols missing / 69): SB-UE4SS 1.3 (tested) 0, public 4.0.0 0, Subverse 0, Palworld 0,
ChrisR0 Stellar Blade 2025-06 build 16, public 3.0.1 19 (and DragonSword's 3.0.1 19). Missing ones include Hook::RegisterAActorTick{Pre,Post}Callback,
Hook::UnregisterCallback, UStruct::ForEachPropertyInChain, FUObjectArray::IndexToObject, CppUserModBase::on_cpp_mods_loaded / on_lua_*.
Reply to the reporter: install SB-UE4SS 1.3 by RevOGUwU (UE4SS.dll 16,173,568 bytes, UE4SS.log "Git SHA #08a0733"). Supporting older builds would mean resolving
those functions at run time (GetProcAddress) and dropping the actor-tick hooks: not planned. Docs (README, Nexus page) now name this symptom.
The earlier page claim "UE4SS 4.0.0 compatible" was only a symbol check from v0.40 (65 imports); re-run now for 69: all present, still untested in game, wording softened.

