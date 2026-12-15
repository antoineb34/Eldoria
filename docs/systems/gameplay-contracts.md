# Gameplay contracts

These are the domain contracts for the Oakwatch gameplay milestone.
Networking owns wire layout and version negotiation. Interface owns menus,
inventory, and skills presentation. Graphics owns picking, scenery, and
animation. ElServer supplies the authenticated player and runs the simulation.

## Inputs

| Intent | Payload |
| --- | --- |
| Walk | Nonzero session sequence, authoritative source tile, adjacent route steps. Protocol v3 walk acknowledgments describe manual walks. |
| Chop | Nonzero session sequence and `ObjectRef { id, revision }`. |
| Take | Nonzero session sequence and `GroundItemId`. Takes the full pile. |
| Drop | Nonzero session sequence, zero-based inventory slot, expected inventory revision, and positive quantity. |
| Cancel | Nonzero session sequence and the initiating sequence of the interaction to cancel. |

The application binds the player ID from the session. The integrated gateway
delivers commands in server receive order with bounded ingress and a monotonic
sequence per player. It delivers each command at most once. Interaction routes
originate on the server. Ordinary predicted walking yields to an authoritative
approach route, and walk progress remains independent of interaction receipts.

## State and outcomes

| View | Fields and lifetime |
| --- | --- |
| Actor | Player ID, absolute tile, compass facing. When chopping, the pose carries the initiating sequence, axe item ID, and pose start tick. A changed pose start tick permits an axe change during a single interaction. |
| World object | Stable object ID, state revision, authored placement key, absolute anchor, rotated footprint, ready or depleted stage. The ID survives tree-to-stump-to-tree transitions. Use the current ID and revision for a Chop request. |
| Ground item | ID, item ID, quantity, absolute tile. Publish only piles visible to the recipient on their effective plane. IDs are unique within one world run. A take request still requires current visibility, reach, and capacity. |
| Player private state | 28 indexed slots with optional item ID and exact quantity, inventory revision, Woodcutting level and XP in tenths, and current interaction phase and initiating sequence. An empty slot is represented explicitly. |
| Outcome | Actor, initiating or command sequence, and a typed code. A receipt reports acceptance or rejection. Later terminal outcomes also carry the initiating sequence. |

Use `OutcomePhase::Receipt` for individual commands and `Terminal` for the end
of an approach or woodcutting action. A successful drop is a `Completed`
receipt. `AlreadyActive` acknowledges a repeated valid Chop or Take. Its receipt carries the original action sequence, captured when the command runs.
The repeated command leaves the original deadline intact.
Hidden, expired, and consumed piles share `TargetUnavailable`. Drop requests
can return `StaleInventory`, `InvalidSlot`, `InvalidQuantity`, or `GroundCapacity`.

Publish consistent state after a whole server tick. Initial state includes
current objects, visible piles, actor poses, and private player state. Preserve
receipts and changed gameplay state when coalescing transport snapshots. See the [multiplayer protocol](multiplayer.md#gameplay-protocol) for admission
and the ordered tick view.

## Coordinates and presentation

Actor, object, and pile positions use absolute `TilePosition` and effective
movement planes. X increases east and Y increases north. Server approach
chooses a walkable cardinal neighbor of a rotated tree footprint with an open
shared edge. Pickup requires reaching the pile tile.

Graphics uses the authored placement key to omit a managed location from its
static batch and render the current stage. Picking returns the exact object
reference or pile ID. ElClient selects work poses per actor from a complete
server tick. The skilling view carries Mining and Firemaking poses on the
recipient's plane, and `ActorPoses` carries Chop even when that view is present.
Local and remote players use the same selection and sample the bound tool
animation using the confirmed start tick and facing. The simulation tick
governs rewards. Interface uses the private state and outcome codes for
inventory, skills, and feedback.

## Application wiring

Headless callers use `eld::game::GameWorld::advanceTick` with an ordered
batch of `PlayerCommand` values from [Command.h](../../src/runtime/game/Command.h).
Each outcome carries the player, sequence, phase, and code. Read the current
logical tick with `tick()`, public object state with `objects()`, and a single
recipient's piles with `visibleGroundItems(player)`. Select the public pose
and the recipient's private player state from `players()`. Resolve item and
placement keys through agreed content bindings.

ElServer binds the Oakwatch oak at absolute tile `(3235, 3230, 0)` to
native tree 1278 and stump 1342. Each player starts with a Bronze axe. A
successful chop awards one log and 25 XP. The stump lasts eight server ticks
(4.8 seconds), and a dropped pile stays private to its owner for six ticks
(3.6 seconds). The shared [Oakwatch bindings](../../src/apps/OakwatchWoodcutting.h)
keep protocol content ID `0x4f414b01` and semantic item IDs separate from cache
item, scenery and animation IDs. Client and server validate the authored tree
placement before using it.
