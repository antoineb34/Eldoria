# game

Eldoria::Game owns the authoritative simulation and reusable gameplay rules.
GameWorld owns ticks, players, NPCs, interactive resources, fires and
ground piles. It uses the shared World for spatial data. The caller supplies
an ordered PlayerCommand batch to advanceTick. Each tick restores resources,
expires piles and fires, advances actor lifecycle, applies commands and
moves actors. Combat resolves before gathering, ignition or pickup. The
caller receives typed receipts and terminal outcomes from that tick.

A player owns its inventory, skill book, and foreground interaction. An
approach uses the existing Pathfinder and targets a cardinal edge of the
rotated footprint. An active chop stores its axe, pose start tick, and next
attempt. The tree ID persists through stage changes while its revision
invalidates clicks from an earlier stage. A successful attempt commits the
product, XP, and depletion together. Contenders resolve by server intake
order. A losing interaction on the same tree ends that tick.

Dropping checks the source inventory revision and stages the inventory edit.
The world allocates the pile before committing the removal. Taking checks
visibility, tile and inventory capacity before transferring the full amount
and removing the pile. Recipient views expose public and owner-visible piles
on the recipient's effective plane. Player IDs set ownership for the life of
the pile, so reconnecting respects its original public and expiry ticks.

GameplayContent supplies item stack limits, axe tiers and requirements,
tree products, XP, timing, and success rates, plus resolved tree placements
and a starting inventory. It also supplies approach limits, pile capacity,
and private and total pile lifetimes. The constructor checks bindings against world
collision. Ready and depleted variants share the same static clipping for
this milestone. Tests inject rolls and drive ticks directly.

ElServer supplies the cadence, maps sessions to players, and serializes the
read-only state. The [gameplay contracts](../../../docs/systems/gameplay-contracts.md)
describe the integration planned for the woodcutting milestone.
The v2 ElServer entry point loads the movement world and supplies walk
commands. Headless callers currently supply the authored gameplay settings.

Game does not own static data loading, spatial world representation, packet language, rendering, app UI, persistence, or server sessions.

The module depends on Eldoria::World for spatial queries.

The [melee contracts](../../../docs/systems/melee-contracts.md) describe the
first combat profile. Equipment has a separate revision from inventory.
Weapon transfers check both revisions, stage any exchange in the bag, and
publish the bag and equipment together. A completed transfer ends the
foreground interaction. The accepted woodcutting configuration still uses
carried axes for chopping.

An authored NPC spawn defines a home tile and a definition ID. GameWorld
assigns the live ID, uses the existing world clipping for one-tile movement,
and bounds idle wandering around home. The NPC keeps its ID across
respawns and increments its life generation before becoming available.

Melee uses an NPC life reference and the same foreground interaction as
woodcutting. The attack's next eligible tick belongs to the actor.
NPC pursuit and return requests bound the shared pathfinder to the leash.
Melee resolves after movement and before gathering or pickup. Damage
consumes at most the target's remaining HP. Per point of applied damage
the accurate stab awards 40 Attack XP tenths. Hitpoints XP uses
`floor(damage * 133 / 10)` tenths per hit. A successful zero and a miss
are separate outcomes and both award zero XP.

At zero health the actor enters Dying and its interactions expire. An
NPC becomes hidden after the death pose and returns at its home after
the respawn delay. A player returns to a walkable tile outside all NPC
leashes with full HP, equipped items, inventory, and skills intact.
Respawn advances the life generation and publishes a life change so
client movement and poses can reset. Positive incoming damage interrupts
pending pickup, gathering or ignition before work resolves for that tick.

NPC contribution is ordered by each player's first damaging hit. Lethal
damage freezes the highest contributor as owner of the authored award.
Disappearance commits the pile through the existing ground store. A full
store postpones publication and respawn while preserving the saved loot.

[Mining and Firemaking](../../../docs/systems/mining-firemaking.md) describe
the opt-in skill profiles and the native Mining success curve. Mining shares
Woodcutting's resource registry and cardinal approach. Firemaking stages
the log consumption and creates a temporary nonblocking fire on ignition.
Burnout uses the ground store for public Ashes.

Authority rule: ElServer executes gameplay authoritatively online. ElClient may only use limited game logic for prediction or UI presentation when explicitly planned.
