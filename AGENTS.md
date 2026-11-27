# AGENTS.md: sb-collide

UE4SS C++ mod (SBCollide) for Stellar Blade. Rules for every project: `D:\Projects\AGENTS.md` (observability is required: own log, identity line, no silent waits, README "If something goes wrong").

Read first: `README.md`, `docs/PLUGIN_PLAN.md` (status log, every version and dead end), `TEST_CASES.md`, `notes/BRIEF.md` (how the v0.47 round was organised), `notes/audit-observability.md`.

- Build: `build.ps1` (needs `config.json`, see README). Never install while the game runs. `.build.lock` (mkdir) serialises builds when several agents work.
- Solver code is shared with the offline tuner: change `solver.hpp`, then run `tune/harness.py --baseline ...`; it exits 3 on a regression.
- A new config key needs a `CFG_DEFAULTS` line (otherwise it is rejected as unknown) and an entry in `tune/replay_a2.cpp` `keys` if it is a solver parameter.
- Tested host is SB-UE4SS 1.3 only. Do not bump the claimed tested versions without an in-game run.
- Never commit generated or local state (logs, caches, `config.json`, release zips, built binaries); check history for local paths before changing visibility.
