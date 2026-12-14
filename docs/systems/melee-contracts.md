# Oakwatch melee contracts

The melee slice extends the accepted `d27cb5e` gameplay foundation.
The simulated content is a Bronze sword, an unarmed Goblin, and Bones.
Players and NPCs use absolute tiles and effective movement planes.

## Commands

| Gameplay command | Fields after the authenticated player |
| --- | --- |
| `EquipCommand` | `sequence`, zero-based `slot` in inventory, `inventoryRevision`, `equipmentRevision` |
| `UnequipCommand` | `sequence`, `EquipmentSlot slot`, `inventoryRevision`, `equipmentRevision` |
| `AttackNpcCommand` | `sequence`, `NpcRef target` with nonzero `id` and `generation` |

Equipment slots in order are Head, Cape, Neck, Weapon, Torso, Shield, Legs,
Hands, Feet, Ring, and Ammunition. Only Weapon accepts an item in this
profile. Equip and unequip return a `Completed` receipt upon transfer.
Keep receipt and terminal outcomes in the existing ordered tick bundle.
An `AlreadyActive` receipt identifies the original attack sequence. Its
route refreshes according to simulation rules and its cooldown continues.
Cancel takes that original sequence. Take and Drop continue to refer to
ground piles and inventory slots exactly as in woodcutting.

Equipment failures use `StaleInventory`, `StaleEquipment`, `InvalidSlot`,
`NotEquippable`, `EquipmentLevelRequired`, or `InventoryFull`. Attacks can
also report `WeaponRequired` and the existing stale-target, unavailable,
plane, and route codes. `ActorDead` rejects gameplay commands during player
death. Positive incoming damage ends Chop and a pending Take with
`InterruptedByCombat`.

## Tick state

- Owner state adds equipment slots and revision, Attack, Strength, Defence,
  and Hitpoints levels and XP in tenths, current and maximum HP, and attack
  phase with its initiating sequence. As with equipment, confirm from the
  owner view before updating interface values.
- Public player state adds equipped appearance, HP, and life state with a
  generation. Public NPC state includes `NpcRef`, gameplay definition ID,
  tile, facing, HP, and phase `Alive`, `Dying`, or `WaitingRespawn`.
  Waiting NPCs can be omitted from the visible view. A returned NPC keeps
  its spawn ID and has a new generation.
- `GameWorld::combatEvents()` supplies ordered `MeleeSwing` and `LifeChanged`
  values for the most recent tick, separately from command outcomes.
  A swing includes tick, world-unique serial, attacker and target life
  references, weapon item (zero for NPC), accuracy success, applied damage,
  and target HP afterward. A life change includes tick, actor life
  reference, phase, and tile. Use life changes and generations to reset
  interpolation. Preserve swing and life events through bundling and
  coalescing.
- The client displays a successful zero distinctly from an accuracy miss
  where its hit feedback supports it. Play an attack once per swing serial.
  NPC picks carry the exact life reference and only living NPCs offer
  Attack. Content binds the Bronze sword to cache item 1277, the Goblin
  to NPC 100, and Bones to item 526. Gameplay item IDs 5 and 6 are
  Bronze sword and Bones. Goblin definition ID is 1.

Networking owns the wire representation, version negotiation, and tick
budget. The accepted v3 woodcutting gateway remains the existing entry
point until the new contract is wired. Interface owns Wield, Remove,
Attack, equipment and skill views, and command feedback. Graphics owns
equipment attachment, NPC presentation and picking, and semantic swing,
damage, and death playback.

## Simulation order

Resolve due lifecycle changes, process the ordered commands, move actors,
resolve melee, then resolve harvesting and pickups. Player swings resolve
in attack intake order, then NPC swings in NPC ID order. Recheck lives
before every swing. An actor's cooldown records the next attack tick
independently of its interaction, target, or weapon.

Classic accuracy requires attack roll strictly above defence roll. Damage
on success is uniform from zero through maximum hit. Actual applied damage
caps at remaining HP and awards four Attack XP per point. Hitpoints XP is
credited per hit as `floor(actualDamage * 133 / 10)` tenths. The fractional
part below a tenth is discarded on that hit. Safe respawn keeps inventory,
equipment, and skills and restores HP.

Loot is generated once per defeated NPC life. The player with the highest
applied damage receives owner priority, with first damaging contribution
breaking ties. Use the existing visible-pile and Take workflow. The
Bronze sword and Bones are the only new items in the playable profile.
Loot is staged on defeat and published at disappearance through the same
ground store as manual drops. If that store is full, the NPC waits for
the saved pile to be published before respawning. The pending award retries
before new commands and keeps its original owner. Visibility timers begin
when the pile is placed. Returning home after disengagement resets health
and the damage ledger for the next fight.

The shared [native bindings](../../src/apps/OakwatchMelee.h) and authored
[melee profile](../../src/apps/elserver/app/OakwatchMeleeContent.h) are
ready for the combined adapter. The Goblin uses home `(3228,3234,0)` with
a three-tile leash. The safe respawn is `(3232,3232,0)`, outside that
leash. Activate the profile with the negotiated melee content revision
`0x4f414b02`. The v3 woodcutting entry point still supplies its accepted
catalog and behavior.
