# Live Oakwatch equipment and melee

This review branch brings the approved classic minimap at `36f7852` and the
native Equipment and Skills interface from `cd79d67` together with Networking
`6641aa0` and Gameplay `8f8fb87`. The review uses the actual ElServer, ElClient,
and Oakwatch cache.

## Play the demonstration

Run from the review checkout with its supplied cache and built binaries.

```sh
./tools/run-multiplayer-demo.sh --melee --software-gl
```

The launcher opens two clients against a disposable server on loopback. You
can pass the directory containing `cache/` as the last argument and use
`ELDORIA_DEMO_BUILD_DIR` to select a separate build. The script also accepts
`--hardware-gl` to use the system OpenGL driver.

1. In Player A, right-click the Bronze sword in Inventory and choose **Wield**.
   The Equipment tab next to Inventory shows the confirmed weapon.
2. Find the Goblin along the path west and slightly north of spawn. Right-click
   it and choose **Attack**. The server controls the approach and each swing.
   Player B can watch the same fight.
3. Open Skills and hover Attack or Hitpoints. Check the text area for results,
   damage and XP. Use the right-click **Cancel** entry to end an active action.
4. After defeating the Goblin, take the Bones from the path. Switch to Equipment
   and choose **Remove** on the Bronze sword. Inventory shows the returned sword
   after ElServer confirms the exchange.

F6 switches between Classic and Enhanced Classic. The 765×503 canvas keeps its
integer scaling when resized.

## Integration contracts

- **Gameplay** owns both containers, NPC lives, combat rolls, damage, XP and
  loot. Interface submits Wield/Remove with both 64-bit container revisions and
  Attack with the exact visible NPC ID and generation. An open menu can become
  stale before selection. ElClient consumes these clicks and rechecks the
  applicable revision or life before sending. The server also validates every
  request. Cancel carries the current confirmed initiating sequence.
- **Networking** delivers complete protocol v4 ticks. The session validates
  the requested catalog during its hello exchange. The adapter enables the
  melee interface for the Oakwatch melee catalog and projects the owner's
  inventory, equipment, health and skills together. Combat messages come
  from ordered events or changes between confirmed owner snapshots. A
  correlated death rejection and a local life transition clear old movement
  prediction through the existing route state.
- **Graphics** renders native NPC meshes using the same scene picker and
  occlusion rules as scenery and ground piles. Rendering keys NPC
  interpolation, swing playback, and pickability by the confirmed generation.
  The equipped player uses the existing worn-model preparation and animator
  with native Bronze sword and stab assets. NPC attack and death sequences
  are bound for the authored Goblin.
- **Engineering** can review this branch independently using the pinned
  server and gameplay commits above. The approved minimap projection,
  clipping, destination marker and canvas geometry are shared with the
  existing client.

[Approved minimap review](../classic-minimap/README.md) ·
[Gameplay melee contracts](../../systems/melee-contracts.md)

## Live visual review

| Check | Capture |
| --- | --- |
| Native Inventory menu | [Wield Bronze sword](screenshots/wield-menu.png) |
| Confirmed weapon | [Equipment tab](screenshots/equipment.png) |
| Exact world target | [Attack Goblin](screenshots/goblin-attack-menu.png) |
| Confirmed health, XP and defeat | [Skills and gameplay feedback](screenshots/skills-and-feedback.png) |
| Same spawn and camera | [Classic](screenshots/classic.png) · [Enhanced Classic](screenshots/enhanced-classic.png) |
| 2× integer canvas at 1560×1030 | [Remove Bronze sword](screenshots/scaled-remove-menu.png) |

Two native-cache clients joined the local v4 server. UI input sent Wield and
Attack with the expected revisions and NPC generation. ElServer moved Player A
into reach, resolved damage and defeat, and published one Bones pile. After
the fight, Player A had 8/10 health, 20 Attack XP and 6.5 additional Hitpoints
XP. Take and Remove returned the Bones and Bronze sword to confirmed
Inventory. The matched preset captures had identical minimap pixels.
The 2× check selected Remove from its menu and walked north using the minimap.

All 104 CTest cases passed with the supplied cache and the Mesa llvmpipe
OpenGL fixtures. The playable capture passed on private X11 with llvmpipe.
