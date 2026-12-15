# Live gameplay toolkit review

The two Oakwatch replays ran on fresh stock Combined Review sessions from the
manifest-verified fixture at checkpoint `65d61e729e48ddd0bb5da6badb19097be56498d7`.
ElClient and ElServer built from the testing worktree matched the packaged
executables byte for byte. Each session admitted two players on an
[isolated loopback interface](toolkit-evidence/network.txt) and used the
765×503 Classic canvas on [Mesa llvmpipe](toolkit-evidence/renderer.txt). Both
scenarios passed a second time on fresh servers.

## Woodcutting

Player A chose **Chop down Tree** on the riverside oak. The stock request
named object 1 at revision 1. At tick 11 the action completed, both players
saw the stump at revision 2, and A's bag contained a third Log with 25
additional Woodcutting XP. B kept two Logs and its starting XP. The menu on
A's new slot named the item **Logs**. [Chop menu](toolkit-evidence/woodcutting/02-chop-menu.png) ·
[A's reward](toolkit-evidence/woodcutting/03-chop-reward.png) ·
[B's stump and bag](toolkit-evidence/woodcutting/04-chop-observer.png) ·
[Examine Logs](toolkit-evidence/woodcutting/05-examine-logs.png) ·
[Arrival tick](toolkit-evidence/woodcutting/arrival.json) ·
[Completion tick](toolkit-evidence/woodcutting/chop-completed.json)

## Melee

Player A chose **Wield Bronze sword** in Inventory, then **Attack Goblin**
in the world menu. Wield at tick 7 moved one sword to the Weapon slot and
advanced both container revisions. Attack at tick 13 named NPC 1,
generation 1. Both clients received the same hit and defeat events.
The sword dealt 5 total damage before the Goblin reached zero HP at tick 87.
A finished at 6/10 HP with 20 additional Attack XP and 6.5 additional
Hitpoints XP. B's health and combat XP stayed at their starting values.
One Bones pile appeared on the defeat tile at tick 89 and was initially
visible to A. [Attack menu](toolkit-evidence/melee/04-attack-menu.png) ·
[Hitsplat and chat](toolkit-evidence/melee/05-combat-hit.png) ·
[Defeat and Skills](toolkit-evidence/melee/06-combat-reward.png) ·
[Wield tick](toolkit-evidence/melee/sword-equipped.json) ·
[Attack tick](toolkit-evidence/melee/attack-accepted.json) ·
[Defeat tick](toolkit-evidence/melee/goblin-defeated.json) ·
[Bones tick](toolkit-evidence/melee/bones-spawned.json)

## Architecture and verification

The review path uses the existing stock launcher and a shared loopback relay.
A separate CMake tool links the existing Eldoria protocol decoder and emits
confirmed recipient snapshots. Oakwatch-specific clicks and assertions live
in the scenario driver. The join-and-tick observer runs outside both game
processes. The [toolkit guide](../../../tools/review/gameplay/README.md)
records reproduction steps, ownership, and the fixture-specific screen
positions.

The build produced ElClient, ElServer, the tick observer, and six relevant
test targets. All 101 selected CTest cases passed with the native cache
available, including the original relay's socket-free tests. The retained
server streams for both players in both scenarios decoded byte-for-byte to
the live JSON Lines. Removing the final byte of a retained stream caused the
observer to reject the incomplete tick. The live check covered the Classic
software-rendered fixture. The full stream captures and logs are local run
artifacts under `exports/gameplay-testing/`.
