# SBCollide release check (2026-11-26, v0.40)

Verdict: **not ready to upload yet.** The code is in good shape (3 review rounds, last one OK; no known crash), but
the defaults a new user gets, the performance cost and a final in-game pass are still open.

## Blockers (fix before upload)

1. ~~A fresh install gets the wrong defaults.~~ **Fixed in v0.40**: the first start writes one complete config.txt
   (all 28 settings, tuned values, `separation = 1`, `log = 0`) and the built-in defaults are the same values. The
   archive ships no config.txt, so an update never overwrites a user's settings. Dead keys max_arm_deg / max_leg_deg removed.
2. ~~Performance~~: **done in v0.46**: 0.2-0.3 ms/frame in scenes, ~5 ms once every 2 s (partner scan; v0.41 had a 50-70 ms hitch). On the page.
3. **In-game pass:** v0.41 and v0.46 tested 2026-11-26 (Adam collides, F7 toggles, partner re-found on slot change).
   Still to see: a Tachy scene (her spring press) on v0.46. Exit dump: UE4SS's own (same address since before this mod).
4. **Grade by eye.** Results so far are offline numbers and logs. Grade 10-20 scenes (Leito + Billyy, Adam + Tachy)
   with Ctrl+Shift+F7 on/off, so the page's "most scenes look clearly better" is something you have seen.
5. **Packaging + repo.** Zip done 2026-11-26: `plugin/SBCollide/release/SBCollide_0.46.zip` (main.dll, enabled.txt, README.txt; no config.txt, no probe, no shapes). Own repo still open. Per AGENTS.md a companion mod gets its own repo (`sb-collide` or similar) with README,
   CHANGELOG, AGENTS.md, tests; plugin/ is git-ignored here and nothing is committed. Archive layout:
   `SB/Binaries/Win64/ue4ss/Mods/SBCollide/{dlls/main.dll, enabled.txt}` + README.txt (no config.txt, see 1).
   Do not ship `SBCollideProbe` (dev mod) or the `shapes/` dumps.

## Should fix (not blocking)

- The mod writes `shapes/<mesh>.json` dumps into its own folder for every actor it inspects (dev aid). Harmless, but
  users will see files appear; gate it behind `log = 1` or drop it in the release build.
- Known limits worth stating on the page (done in the draft): partner fully off screen > 0.5 s drops out; about 1 in 7
  scenes do not improve; hot-reloading UE4SS does not pick up a rebuilt DLL (restart the game).

## Done

- Stability: v0.31 crash, ghost partners, hotkey race, exit crash causes fixed; review loop ended OK (round 3).
- Requirement settled: built against **SB-UE4SS 1.3 by RevOGUwU** (the installed build). Public UE4SS 4.0.0 exports
  every function it imports; 3.0.1 does not (14 missing).
- Tuned defaults on 253 scenes: overlap 128,441 -> 59,440 (-54%).
- Page draft (`sbcollide_page.txt`) with a plain-language section first; three gallery images (`images/`).

## Observability: what exists, what is missing

Exists (all in `ue4ss/UE4SS.log`, prefixed `[SBCollide]`):
- startup: version banner with config path, reflected function / struct offsets, Eve's anim instance and spring map,
  hidden-partner filter state (logged on every change);
- per participant (once): mesh + owner actor, bone and shape count, moves or collides only, anim graphs and springs,
  spring press or pose-edit press;
- 1 Hz status (when `log = 1`): soft press per area in cm, fit quality, partner count; separation line with closest gap,
  frames edited, per-chain bend and per-limb reach / swivel for Eve and each partner;
- diagnostics: spring-frame fit failures with per-point error (every 3 s at most), hotkey toggles, config reloads;
- crashes: UE4SS writes minidumps; offline triage works (relink with /MAP + scratchpad `dmp.py`), see PLUGIN_PLAN.
- offline: tune/ replays 253 scenes and scores them (overlap, jerk), `compare.py` for candidate settings.

Missing:
- ~~cost per frame~~: added in v0.40 (status line, `log = 1`);
- **log volume control**: one switch; v0.40 defaults to `log = 0` and keeps the fit-failure diagnostics on at
  one per minute (marked WARN). Two levels (0 = setup + errors only, 1 = 1 Hz status) would suit users;
- **warnings are not marked**: failures (no springs mapped, fit failing, Eve not found, filter off) are plain verbose
  lines, easy to miss in a bug report; a `WARN` prefix or a one-line health summary every N seconds would help;
- **no version in config.txt**, so an old config from an earlier version can't be detected.
