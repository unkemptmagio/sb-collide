# Separation solver auto-tune report

Scenes: 253 (first 300 frames each). Search sample: 24 scenes.

| | overlap (sum of mean per scene) | jerk (hands/feet/knees/head) | objective |
|---|---|---|---|
| animation only | 128441 | 53.877 | |
| default settings | 79566 | 73.059 | 0.8503 |
| tuned settings | 59440 | 64.414 | 0.6172 |

Scenes the tuned solver makes worse than the animation: 36 (by more than 100: 8).

Tuned settings: `{"sep_strength": 1.5, "sep_rate": 6, "max_spine_deg": 8, "max_head_deg": 10, "pin_dist": 5, "max_reach_cm": 8, "arm_swivel_deg": 80, "leg_swivel_deg": 15, "swivel_speed_deg": 45, "pad": 8}`

## Scenes with the most overlap left (tuned)

| scene | anim | tuned | caps hit | spine deg | swivel deg | reach cm |
|---|---|---|---|---|---|---|
| Leito_BJ3_361_300 | 3869 | 3897 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_FJFaceSit_459_300 | 5091 | 3167 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_KneelBJ2_440_300 | 2664 | 3027 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_Miss3Armgrab_422_300 | 3687 | 2898 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_HJ4Cow_464_300 | 2989 | 2167 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_WFace_580_300 | 2127 | 2143 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_RCG2_404_300 | 4054 | 1980 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_ChCow_553_300 | 3929 | 1897 | 0% | 0.0 | 0.0 | 0.0 |
| B_Billyy_LegUp_413_300 | 1535 | 1706 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_CGDogUp_403_300 | 4409 | 1679 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_CGFemDom2_409_300 | 3355 | 1621 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_CrabUnder_428_300 | 95 | 1296 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_Cowgirl1_397_300 | 2360 | 1208 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_DogBJ_446_300 | 1744 | 1189 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_Amazon_406_300 | 5030 | 1132 | 0% | 0.0 | 0.0 | 0.0 |
