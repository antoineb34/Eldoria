# Southeast Varrock Copper coverage

Standalone successor to exact skilling presentation checkpoint `4b2d42db5e933d6c075b9d1f2241b724717bcb6a`. The accepted starter key `varrock-southeast-copper` stays first in the manifest at `(3286,3361,0)`. The existing shortcut and reference replay continue to use that key.

## Native evidence

The pinned skilling cache’s native region 13108 has source origin `(3264,3328)`. The table uses zero-based instance indices in the decoded native spawn stream and absolute world tiles. Ready definitions 2090 and 2091 have identical Mine/Prospect metadata and the same recolor pair `0x0018 → 0x1225`. Their differing model IDs are 1374 and 1375. The corresponding depleted definitions 450 and 451 use those same models without that recolor.

| Native instance | Tile | Ready → depleted | Shape |
| ---: | --- | --- | ---: |
| 1746 | (3286,3361,0) | 2090 → 450 | 10 |
| 1744 | (3282,3367,0) | 2090 → 450 | 10 |
| 1745 | (3282,3368,0) | 2090 → 450 | 10 |
| 1747 | (3286,3364,0) | 2090 → 450 | 10 |
| 1748 | (3287,3365,0) | 2090 → 450 | 10 |
| 1749 | (3288,3361,0) | 2090 → 450 | 10 |
| 1750 | (3289,3361,0) | 2090 → 450 | 10 |
| 1751 | (3289,3363,0) | 2090 → 450 | 10 |
| 1752 | (3290,3362,0) | 2091 → 451 | 11 |

The decorative Boulder is location 445, instance 121 at `(3277,3366,0)`. Instances 1753–1762 use definitions 2092–2095 with different recolors. They remain outside the Copper manifest. The [full placement evidence](/home/clizard34/worktrees/Eldoria/engineering/exports/skilling-copper-coverage/native-placements.csv) gives their exact tiles, shape and rotation. It was generated from the retained native cache bridge for region 13108 against the pinned skilling cache.

Each added placement has a distinct server key and independent revision. The client resolves that key to its exact native placement and validates the confirmed anchor and footprint before offering Mine. Depleted instances use the matching native appearance and reject stale or depleted selections. All nine nodes share the existing Bronze pickaxe requirement, Copper reward, XP and respawn definition.

## Verification and integration

This is the Copper-only checkpoint. Validate it on the accepted skilling presentation base before composing Gameplay’s Firemaking movement change. Keep both exact checkpoints and rerun the Copper and Firemaking controls at any later composition. Stock two-client qualification still needs matched Copper targeting, private rewards, shared fire expiry and contested Ashes. Founder acceptance and publication remain separate.
