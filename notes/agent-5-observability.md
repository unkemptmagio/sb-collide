# Agent 5: observability + robustness + test/doc audit (2026-11-27)

Deliverables: `obs.hpp` (new, no UE4SS dependency), `test_obs.cpp` (new), dllmain.cpp (own regions: includes, logging shim, identity, config parser,
hook boundaries, heartbeat, CFG_DEFAULTS keys), `TEST_CASES.md` (round 2026-11-27 + "what to send us"), `notes/audit-observability.md` (the audit table,
robustness review, **proposed README / nexus text**). Not touched: release/, nexus/, PLUGIN_PLAN.md, ModVersion, any existing CFG_DEFAULTS value.
Nothing was run in game. Offline: `test_obs.exe` all checks pass; a `/Zs` semantic compile of dllmain.cpp with the project's flags is clean (see Build).

## 1. Spike (read the code, no game)
Gaps found: no own log file; no host / game identity; config parse swallowed `1e40` (stof throws), `2x`, a Notepad BOM (first key lost), unknown keys; no try/catch at any hook
(and `inHook = true` would stay on after one exception, silently ending all pose edits); no hook-registration check; `partners=0` visible only at log = 1;
nothing says "waiting for Eve"; no periodic health line at log = 0; no cap on the log-once set.

## 2. Design (precedent: AToolSlotLimit's note() / sha256 / waiter, extended)
- **One shim, zero call-site edits**: a nested `struct Output` in SBCollide hides `RC::Output`, so all ~40 existing `Output::send<...>` calls (and agents 3 / 4's new ones)
  also write SBCollide.log. A bad format string becomes a log line, not a thrown exception.
- `obs::FileLog` (cap 1 MB, one `.1`), `obs::parseConfig` (+ report), `obs::Waiter`, `obs::Site` (rate-limited fault counter + breaker), `obs::sehRun`, `obs::Sha256`.
- `heartbeat()` runs from EngineTick post (independent of Eve ticking): waiters, `state:` on change, `health:` every 30 s with participants / rejected / scan / cost / faults / log writable.
- `guard(site, lambda)` on tick-pre (after agent 3's early return, so non-Eve actors pay nothing), engine-tick-post (restore and heartbeat), the late edit (`HookFlag` RAII for `inHook`), hotkeys.
- Config: `known` keys = keys of CFG_DEFAULTS; per-key limits table `LIM`. Rule for everyone: **a new key needs a line in CFG_DEFAULTS first** (test_obs checks both directions).
- SEH is caught only for 0xC... faults, never C++ exceptions, debugger traps or stack overflow; 3 SEH or 10 C++ faults in a row trip a breaker (collisions off, loud line, F7 / F9 re-arm).
Borrowed from SMP/CBPC: nothing physical here; the closest idea is their per-frame budget (agent 3's), which this round only makes visible (cost in the health line).

## 3. Checks
`cl /EHsc /std:c++20 test_obs.cpp && test_obs.exe` (run in the plugin folder: one test reads dllmain.cpp). Covers: log header / timestamp / rotation at the cap / oversize file at open /
unwritable folder (no throw, drops counted) / UTF-8 path; config: CRLF, case, comments, duplicates, nan, inf, 1e40, 2x, `1,5`, empty, negative, huge, per-key limit, BOM, missing / applied lists, file read;
Waiter schedule (start, 5 / 15 / 30 / 60 / 120 s, ready, grace, gap); Site (burst 3, rate limit with skipped count, breaker at 10 / 3 SEH, ok() resets); SEH (AV and divide-by-zero caught with code and
module+offset, C++ exception passes through, normal return); SHA-256 vectors (abc, empty, 56-byte, 1 M 'a') + file; static CFG_DEFAULTS <-> setter consistency in dllmain.cpp.
NOT testable offline: the shim and `heartbeat` themselves (need UE4SS); verified only by compile.

## 4. Build
`build.ps1` was blocked all session by another agent's `.build.lock` (about 10 minutes old at last look), so no full build / link. Instead a semantic compile (`cl /Zs`, same defines and includes as the
generated vcxproj, /std:c++latest /EHsc) of a snapshot of dllmain.cpp: no errors. One transient error belonged to agent 3 (a string literal broken across two lines in the attach-trigger log call): fixed in my snapshot only.
Compile catches found: `near` is a windows.h macro (renamed `ScanStat::within`).

## 5. Review loop (manual: the code-review skill has no git diff to work on here)
- Round 1 (my diff, checklist: correctness, lifetime, off-by-one, nan/inf, threads, observability): 6 findings, all fixed: `near` macro; test key-extraction off by one (the check was vacuous!);
  SEH filter too wide (stack overflow, debugger / thread-name raises) -> only 0xC faults; heartbeat built a 13-argument string every frame -> every 0.5 s; agent 4's new keys would have been rejected
  as unknown -> added to CFG_DEFAULTS; unused member.
- Round 2 (obs.hpp line by line): 2 findings, fixed: `%s` with wchar_t in swprintf (use `%ls`; module name in the SEH line is now asserted); the log line / docs said the previous run is in `.1` (it is "older lines").
- Round 3 (re-read all my dllmain regions after the other agents' edits landed): 0 findings.
Accepted nits: `scanStat` is empty until agent 3 fills it (health line then says "no scan result yet"); the `state:` line can be emitted at most once a second, a flapping partner set gives up to 1 line / s (capped by rotation).

## Requests (other regions)
- **Agent 3**: at the end of a completed scan (where `cnt.near_ += comps.size()` is) fill `scanStat = {actors, skel, within, rejected.size(), ms, obs::nowS()}`; the health line prints it. Also consider making the
  "scan: N actors ... K within X cm, R rejected" line unconditional on change (now only with `log = 1`): it is the line that would have shown the v0.42-v0.45 problem at log = 0
  (the health line covers it every 30 s once scanStat is filled). `pickEve`'s `FindAllOf` runs every 2 s while Eve does not exist (main menu): suggest 10 s when `!eve.ok()`.
- **Agent 4**: your three keys are in CFG_DEFAULTS and in the `config` startup line (it lists every key automatically). Any new key: add to CFG_DEFAULTS first, then one `else if` in loadCfg.
- **Orchestrator (integration)**: (1) bump ModVersion + the two banner strings; (2) paste the README text from `notes/audit-observability.md` into release/README.txt and the nexus page, update
  RELEASE_CHECK "Observability" (everything listed missing is now done except two log levels); (3) update the status row in D:\Projects\AGENTS.md (text below); (4) build with `build.ps1 -NoInstall`,
  then `test_obs.exe`, `test_fit.exe`, `test_press.exe`; (5) in the first in-game run check TEST_CASES E1-E4 before anything else; (6) keep `obs.hpp` + `test_obs.cpp` in the repo/zip sources (the zip itself ships only main.dll).
  The AGENTS.md row: `SBCollide | done in 0.47 (unverified in game): own SBCollide.log (1 MB, .1), identity (version, config, UE4SS.dll sha256 vs SB-UE4SS 1.3, game exe), health line every 30 s, waiters, guarded hooks (C++ + SEH, breaker), test_obs | in-game check of E1-E9 pending`.

## Residual risks
- The `Output` shim assumes `RC_STD_MAKE_FORMAT_ARGS` / `fmt::detail::to_string_view` as in this UE4SS tree (it compiled here against RE-UE4SS 0196ef294; the installed DLL only matters at link time, and the shim calls the same `RC::Output::send` as before).
- Catching SEH in game code can hide a real corruption for up to 3 frames before the breaker trips; the alternative was a crash with no log.
- The SHA-256 of UE4SS.dll costs a one-time read of the DLL at startup (tens of ms; logged as "hashed in N ms"). If that is ever a problem, drop it to the size only.
- `have`-less first run: the defaults text is written and parsed back (so file == what runs); if CFG_DEFAULTS and the `Cfg{}` initialisers ever differ, the file wins from now on (before: Cfg{}).
