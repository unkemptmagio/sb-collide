# SBCollide tuner report (harness, exe 98f562fc3c)

Scenes 253: train 206 (tuned on), heldout 47 (never tuned on). Trials 186, 825 s.

| split | overlap anim | overlap start | overlap tuned | worse start -> tuned | objective start -> tuned |
|---|---|---|---|---|---|
| train | 96590 | 40864 | 13747 | 26 -> 21 | 0.5812 -> 0.2738 |
| heldout | 31848 | 18555 | 7709 | 10 -> 9 | 0.7243 -> 0.4140 |
| all | 128438 | 59419 | 21457 | 36 -> 30 | 0.6170 -> 0.3076 |

Changed settings: sep_strength 1.5 -> 2.19, sep_rate 6 -> 2.54, max_spine_deg 8 -> 16.88, max_head_deg 10 -> 5.62, arm_swivel_deg 80 -> 10.54, leg_swivel_deg 15 -> 8.44, max_reach_cm 8 -> 16, pin_dist 5 -> 10, swivel_speed_deg 45 -> 18.98, shape_pad_cm 8 -> 25.39

Train gain 0.3074, heldout gain 0.3103
