# Separation solver auto-tune report

Scenes: 253 (first 300 frames each). Search sample: 24 scenes.

| | overlap (sum of mean per scene) | jerk (hands/feet/knees/head) | objective |
|---|---|---|---|
| animation only | 128441 | 53.877 | |
| default settings | 80609 | 67.748 | 0.7698 |
| tuned settings | 79994 | 65.878 | 0.7474 |

Tuned settings: `{"sep_strength": 1.5, "sep_rate": 6, "max_spine_deg": 8, "max_head_deg": 30, "pin_dist": 3, "max_reach_cm": 4, "arm_swivel_deg": 80, "leg_swivel_deg": 30, "swivel_speed_deg": 45, "pad": 13}`

## Scenes with the most overlap left (tuned)

| scene | anim | tuned | caps hit | spine deg | swivel deg | reach cm |
|---|---|---|---|---|---|---|
| B_B_TBJ_573_300 | 97 | 9926 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_FJFaceSit_459_300 | 5091 | 3788 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_RCGSquatUp_405_300 | 1763 | 3375 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_WFace_580_300 | 2127 | 2643 | 0% | 0.0 | 0.0 | 0.0 |
| Leito_BJ3_361_300 | 3869 | 2618 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_CGDogUp_403_300 | 4409 | 2517 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_KneelBJ2_440_300 | 2664 | 2386 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_FHJStand_471_300 | 5097 | 2331 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_RCG2_404_300 | 4054 | 2220 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_HJ4Cow_464_300 | 2989 | 2121 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_Cowgirl1_397_300 | 2360 | 2120 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_LayTitF_475_300 | 2697 | 1984 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_Miss3Armgrab_422_300 | 3687 | 1959 | 0% | 0.0 | 0.0 | 0.0 |
| B_B_ChCow_553_300 | 3929 | 1791 | 0% | 0.0 | 0.0 | 0.0 |
| B_Billyy_LegUp_413_300 | 1535 | 1732 | 0% | 0.0 | 0.0 | 0.0 |
