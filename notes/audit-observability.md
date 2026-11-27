# SBCollide: observability audit against D:\Projects\AGENTS.md (2026-11-27, agent 5)

Question the rules ask: **can a user report a problem with only what we ship?** Before this round: partly (UE4SS.log lines, but no own log,
no host identity, config mistakes silent, partners=0 invisible for hours in the v0.42-v0.45 test, no try/catch anywhere, `inHook` could stick on).
Status after this round: see the table. Everything is **unverified in game** (no in-game run possible); offline checks are in `test_obs.cpp`.

| Rule | v0.46 | Now | Where / check |
|---|---|---|---|
| 1 persistent own log, rotated, unwritable never crashes | none (UE4SS.log only) | `ue4ss\Mods\SBCollide\SBCollide.log` (+ `.1`), header line, timestamps, 1 MB cap, same text as UE4SS.log via the `Output` shim; unwritable folder -> one WARN, mod keeps running, drops counted | `obs::FileLog`; test_obs: header, rotation, oversize at open, unwritable, UTF-8 |
| 2 say what is running: version, config, host, game | version banner + config path only | header (version, Windows build, pid, game exe), `game:` line (exe size + date), `host UE4SS:` (path, size, SHA-256, tested / NOT tested warning), one `config` line with EVERY value, count of rejected / unknown / clamped keys, keys missing from the file | `logIdentity()`, `loadCfg()`; SHA-256 vectors in test_obs. Tested hash = E0CC51CE... (same SB-UE4SS 1.3 file AToolSlotLimit checks) |
| 3 never fail silently | `partners=0` silent; config typos silent; no try/catch; hooks failing to register silent | Waiters for Eve / SpringBone map / pose buffers / late ticker (start line, 5-15-30-60 s, then per minute, `ready after N s`); `health:` every 30 s and `state:` on change (participants, rejected, scan numbers, cost, faults, log writable) at log = 0; `tick callback is running`; hook-registration count / ERROR; `guard()` on all 3 hooks + hotkeys (C++ exceptions AND SEH faults): first 3 logged, then one per 10 s with the skipped count, never silent after N (AToolSlotLimit's gap); 10 in a row (3 SEH) -> loud `DISABLED` line, collisions off, F7 / F9 re-arm; `inHook` is RAII (could stick on forever before) | `obs::Waiter`, `obs::Site`, `SBCollide::guard / fault / heartbeat`; test_obs: waiter schedule, rate limit + counts, breaker, SEH catch / C++ passes through |
| 4 a way to read it | path in the banner only | path printed in the startup lines, in every EXCEPTION / DISABLED / cannot-write line, in README (proposal below) | |
| 5 README "If something goes wrong" + privacy | missing ("Bug reports" 2 lines) | proposed text below (release/ and nexus/ are the orchestrator's) | |
| 6 tests | none for logging | `test_obs.cpp` (~70 checks) incl. a static check that every CFG_DEFAULTS key has a setter branch in loadCfg and vice versa | `cl /EHsc /std:c++20 test_obs.cpp && test_obs.exe` in the plugin folder |
| 7 interrupted work visible | n/a (no journals; pose / spring edits are restored every frame) | n/a. The only persisted state is config.txt (written once when missing) | |

## Robustness review (what was checked, what changed, what remains)

- **Config parse**: was `stof` per line: `1e40` threw (skipped silently), `2x` read as 2, `nan` / `inf` / negative handled but silent, a UTF-8 BOM (Notepad)
  made the FIRST key (`enabled`) unknown, `# comment` after a value fine, an indented `#` line became a bogus key. Now one parser (`obs::parseConfig`):
  one finite number per value, case-insensitive keys, BOM stripped, trailing comments, negative -> 0, per-key sanity limit (strength 10, sep_rate 100,
  max_spine_deg 45, participant_cm 2000 ... ; table `LIM` in loadCfg, all far above tuned values) else 10000, every problem a `WARN config:` line. Unknown keys
  are keys not in CFG_DEFAULTS. **Coupling to remember: a new key needs its line in CFG_DEFAULTS first, else it is rejected as unknown** (the static test catches a
  mismatch). I added agent 4's three keys (`press_spring`, `shape_fit`, `creature_profile`, all = 1 = their Cfg defaults) to CFG_DEFAULTS as they asked; no existing value touched.
- **Hot reload (F9)**: `loadCfg` resets `Cfg{}` then re-reads, so `enabled` / `separation` return to the file values (an F7 / F11 toggle is overwritten): now logged
  (`config reloaded: collisions ... separation ...`). The fault breaker is re-armed by F9 and F7.
- **Master switch**: `enabled` off already stops the press, separation and partner pose edit (v0.41). Verified by reading: `poseEdit` gate, `tick` `active`.
- **Level change / Eve missing**: `Weak` guards every stored pointer; `tick` returns while Eve is missing; waiter `wEve` now says so. Open item for agent 3: `pickEve` runs
  `UObjectGlobals::FindAllOf` every 2 s while Eve does not exist (main menu, loading): a 50-70 ms spike every 2 s there (v0.41 numbers); agent 3's early-return keeps one actor
  per frame searching, but the 2 s `lastFind` throttle is what limits it. Suggest 10 s while `!eve.ok()`.
- **100-scene soak**: `parts` rebuilt per scan, `rejected` pruned of dead entries, `shapeCache` bounded by distinct mesh names, `Weak` re-validated by GUObject index.
  Unbounded: the `logged` once-only set (keys include pointers, only with log = 1): capped now (`> 4096` -> cleared, one line). SBCollide.log capped at 1 MB x 2 files.
  UE4SS.log itself is not capped by us: at `log = 1` about 3 lines per second (a few MB per hour), at `log = 0` about 2 lines per minute.
- **Pointer lifetime in the new code**: heartbeat reads only members and `Weak::ok()`; `Output::file` points at the mod object and is cleared in `~SBCollide`; main.dll is pinned so
  late std::function destructors stay valid.
- **Exceptions / SEH**: before: none caught at any hook; one exception in `poseEdit` also left `inHook = true` for the rest of the session (all later edits silently skipped).
  SEH catches only real faults (0xC...): not C++ (0xE06D7363), not debugger / thread-name raises, not stack overflow. A caught fault is logged with module+offset and counted; state may
  be partly edited, which `restorePose` repairs on the next EngineTick post.
- **Not covered**: crashes outside our callbacks (UE4SS writes its own minidump, see PLUGIN_PLAN triage); a hang; `on_unreal_init` only guards the identity part (an exception in the hook
  registration would reach UE4SS, which logs the mod as failed to start); memory faults in code we call through `ProcessEvent` are caught but may leave engine state odd (hence the 3-strike breaker).

## Proposed README text (for release/README.txt; replace the "Bug reports" paragraph)

```
If something goes wrong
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
  To report a problem: set log = 1 in config.txt, press Ctrl+Shift+F9, play the scene for about 30 seconds, then attach
  SBCollide.log, tell us the pack and slot number and what looks wrong.
  Privacy: the log contains the folder paths of your game (they can include your Windows user name), mod file names and your
  Windows version. It contains no passwords or account data. Replace the user name with USER before posting if you like.
  Switch the mod off without uninstalling: Ctrl+Shift+F7, or enabled = 0 in config.txt.
```

Nexus page: same text under a "Troubleshooting" spoiler; mention the SHA-256 check (a line saying NOT the tested build is the first thing to look at).
`nexus/RELEASE_CHECK.md` "Observability: what exists, what is missing" can drop: the version in config (the `config` line lists keys missing from the file), warnings not marked
(WARN prefix on the new warnings; fit failures keep their WARN), log volume (SBCollide.log is capped; `log = 0` is quiet; `health` every 30 s is the only periodic line).
Still missing: two log levels (0 / 1 only), a `log` command (no console in this mod: the path is the interface).
