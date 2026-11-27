# Changelog

## 0.48 (2026-11-27, built, not installed, not tested in game)
- KI-1 diagnostics for the breast shaking (docs/known-issues.md): config keys `press_stiff` (20 = unchanged), `press_travel_cm` (0.5 = unchanged),
  `trace` (0 = off; 1 writes ~30 s of per-frame breast press values to SBCollide.log, `TR f ... want / dent / v / stiff / max`). Behaviour is unchanged at the defaults.

## 0.47 (2026-11-27, built, not yet tested in game)
- Solver: fingers join the hand push; straight-limb two-bone fix. Offline overlap 59418 -> 57790 on 253 scenes (worst scene +1201 -> +1316, still inside the gate).
- Press: damped-spring soft press, per-participant shape fit, creature profile (keys press_spring, shape_fit, creature_profile; 0 = old behaviour).
- Performance: time-sliced partner scan, tick-hook early-out, budget guard, `cost detail` line at log = 1.
- Observability: own SBCollide.log, identity line with UE4SS.dll hash, 30 s health line, hook guards and breaker.
- Tuner: C++ replay harness (253 scenes in ~9 s), held-out split, regression gate.

## 0.46 (2026-11-26)
Partner discovery through Eve's attachment tree (PEFA). Last version verified in game. Earlier history: `docs/PLUGIN_PLAN.md`.
