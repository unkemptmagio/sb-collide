# sb-collide (SBCollide)

Live body collision for Stellar Blade scenes: while an ATOOL / PEFA scene plays, Eve's soft areas (chest, hips, thighs) give way
when a hand or body presses on them, and both characters lean, bend or move a limb just enough to stop sinking into each other.
UE4SS C++ mod. Companion of [skyrim-to-stellar-blade](https://github.com/unkemptmagio/skyrim-to-stellar-blade), works on any scene from any pack.

> ## Tested version - read this first
> **Built for and tested with exactly one UE4SS build: RevOG SB-UE4SS 1.3** (`UE4SS.dll` SHA-256 `E0CC51CE5B47D5BE82194510B0B4B4054DD15CE0322A983655A022F92D27DABE`,
> `UE4SS.log` shows `Git SHA #08a0733`). Other builds are unsupported; the mod logs a warning when the hash differs.
> **v0.49 tested in game 2026-11-27** with Eve + Tachy (soft press, F7 / F11 toggles, breast shaking fixed, no faults). Adam shape fitting and the creature profile (new in 0.47) are not tested in game yet.

## Build
Copy `config.example.json` to `config.json` (set `sb_game`), then `powershell -File build.ps1` (`-NoInstall` to only build).
The build route (headers from RE-UE4SS @ 0196ef294 + an import library made from the installed `UE4SS.dll`) is explained in `docs/PLUGIN_PLAN.md`.

## Tests (offline, no game)
`test_fit.cpp`, `test_press.cpp`, `test_obs.cpp` (`cl /EHsc /std:c++20 <file>`), and the 253-scene regression harness in `tune/`
(`python tune/harness.py --baseline tune/out/baseline_agent2.json`; needs the scene data built by the port pipeline, see `notes/agent-2-tuner.md`).
In-game cases: `TEST_CASES.md`.

## Layout
`dllmain.cpp` plugin, `solver.hpp` separation solver (shared with the offline tuner), `fit.hpp`, `press_math.hpp`, `obs.hpp` (log/config helpers),
`tune/` offline replay + tuner, `notes/` design notes per area, `docs/PLUGIN_PLAN.md` full design history v0.1-v0.47, `nexus/` page text.

## If something goes wrong
```
  The mod keeps its own log: SB/Binaries/Win64/ue4ss/Mods/SBCollide/SBCollide.log (older lines are in SBCollide.log.1). The same
  lines, starting with [SBCollide], are also in SB/Binaries/Win64/ue4ss/UE4SS.log.
  When it works you will see, a few seconds after the game starts:
    "host UE4SS: ... the tested build"           (anything else: you run an untested UE4SS, see Requirements)
    "config ...: N settings read, 0 rejected"    (a mistake in config.txt is named here, with the line)
    "v0.xx loaded"
  and during play every 30 seconds a line "health: eve ok | springs mapped | ... participants 1 ...".
  In a scene "participants 1" means the partner was found; "participants 0" with a scene running means he was not.
  Lines to look for: "waiting for ..." (something has not appeared yet), "WARN ...", "EXCEPTION in ..." (an error was caught and
  counted), "DISABLED: ..." (the mod switched itself off after repeated errors; Ctrl+Shift+F7 turns it on again).
  If UE4SS.log says "Failed to load dll ... SBCollide ... error code: 0x7f": your UE4SS is not the tested build. 0x7f means a function
  SBCollide needs is missing from your UE4SS.dll (it needs 69; older Stellar Blade builds such as ChrisR0's 2025 one lack 16, the
  public 3.0.1 lacks 19). SBCollide cannot write a log line in that case because it never starts. Install SB-UE4SS 1.3 by RevOGUwU
  (UE4SS.dll is 16,173,568 bytes and UE4SS.log shows "Git SHA #08a0733"), or remove SBCollide. Public UE4SS 4.0.0 has all 69 functions
  but was not tested in game.
  To report a problem: set log = 1 in config.txt, press Ctrl+Shift+F9, play the scene for about 30 seconds, then attach
  SBCollide.log, tell us the pack and slot number and what looks wrong.
  Privacy: the log contains the folder paths of your game (they can include your Windows user name), mod file names and your
  Windows version. It contains no passwords or account data. Replace the user name with USER before posting if you like.
  Switch the mod off without uninstalling: Ctrl+Shift+F7, or enabled = 0 in config.txt.
```
