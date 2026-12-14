# Equipment and combat UI first increment

[Live Oakwatch equipment and melee demonstration](../live-melee/README.md)

The first Interface increment uses native Equipment and Skills widgets to
display a confirmed-view fixture. It starts from the minimap checkpoint
`36f7852` on the separate `interface/equipment-combat-ui` branch.

- Equipment uses the cache's eleven slot positions and silhouettes. The
  Bronze sword uses the same model-derived icon renderer as Inventory.
- Attack, Strength, Defence and Hitpoints fill existing Skills cells. Hovering
  those cells shows XP. The Hitpoints detail shows current and maximum health
  from the two confirmed health fields.
- The current v3 client only supplies the woodcutting view. The melee fixture
  supplies the additional view without contacting a server or simulating
  combat or equipment transfers.

## Gameplay agreement

Reviewed against Gameplay `8f8fb87` and the Networking v4 review
`6641aa0`. Equipment and inventory carry separate 64-bit revisions. The
owner projection supplies all equipment slots, health, and the four combat
levels and XP values from one complete tick. Equipped item identity is resolved
through the active content binding. Oakwatch melee maps gameplay item 5 to
cache item 1277, the Bronze sword.

Wield will send the zero-based inventory slot and both revisions. Remove will
send the named equipment slot and both revisions. Weapon is the actionable
slot in this profile. The next confirmed tick supplies both resulting
containers before ordered outcome feedback. The fixed profile uses accurate
stab. Attack will use the exact living NPC identity and generation, and Cancel
will use the current initiating sequence. The existing owner action record
supplies the attack phase and sequence. The later v4 adapter will connect
these requests and the confirmed view using the negotiated melee profile.

[Minimap checkpoint and playable review](../classic-minimap/README.md)

## Preview

From the Equipment and Combat worktree with the shared native cache and normal
build dependencies:

```sh
ELDORIA_INTERFACE_FIXTURE=melee ./docs/reviews/classic-interface/launch-preview.sh
```

Click the Equipment tab next to Inventory to inspect the worn Bronze sword.
Use Skills and hover the heart or another combat skill to inspect its
fixture XP. The sample health reads 7 of 10.

[Native Equipment](screenshots/equipment.png) ·
[Hitpoints and health](screenshots/combat-skills.png) ·
[Attack XP](screenshots/attack-experience.png)

The screenshots were taken at 765×503 in the actual ElClient fixture.
All 74 CTest cases passed with the native cache and OpenGL fixtures.

The local review worktree has a prebuilt fixture. Run it from that checkout:

```sh
ELDORIA_INTERFACE_FIXTURE=melee ./build/interface-review/bin/eldoria_interface_review
```
