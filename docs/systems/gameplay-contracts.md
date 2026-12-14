# Gameplay contracts

These are the domain contracts for the Oakwatch gameplay milestone.
Networking owns wire layout and version negotiation. Interface owns menus,
inventory, and skills presentation. Graphics owns picking, scenery, and
animation. ElServer supplies the authenticated player and runs the simulation.

## Inputs

| Intent | Payload |
| --- | --- |
| Walk | Nonzero session sequence, authoritative source tile, adjacent route steps. Current protocol v2 walk acknowledgments continue to describe manual walks. |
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
| Ground item | ID, item ID, quantity, absolute tile. Publish only visible piles to each recipient. IDs are unique within one world run. A take request still requires current visibility, reach, and capacity. |
| Player private state | 28 indexed slots with optional item ID and exact quantity, inventory revision, Woodcutting level and XP in tenths, and current interaction phase and initiating sequence. An empty slot is represented explicitly. |
| Outcome | Actor, initiating or command sequence, and a typed code. A receipt reports acceptance or rejection. Later terminal outcomes also carry the initiating sequence. |

Outcome codes cover accepted, completed, duplicate, invalid or stale target,
wrong plane, no route, interrupted route, insufficient tree level, axe required,
insufficient axe level, inventory full, stale inventory, invalid quantity,
ground capacity, target unavailable, cancellation, and replacement. A repeated
valid Chop on the same active target retains its original action and deadline.

Publish consistent state after a whole server tick. Initial state includes
current objects, visible piles, actor poses, and private player state. Preserve
receipts and changed gameplay state when coalescing transport snapshots. The
actual packet schema and compatibility mechanism are integration decisions.

## Coordinates and presentation

Actor, object, and pile positions use absolute `TilePosition` and effective
movement planes. X increases east and Y increases north. Server approach
chooses a walkable cardinal neighbor of a rotated tree footprint with an open
shared edge. Pickup requires reaching the pile tile.

Graphics uses the authored placement key to omit a managed location from its
static batch and render the current stage. Picking returns the exact object
reference or pile ID. Graphics resolves the chop pose using the axe item ID and
presentation bindings. The simulation tick governs rewards and the client's
animation clock governs playback. Interface uses the private state and outcome
codes for inventory, skills, and feedback.

## Integration checkpoint

The first three increments provide these operations to headless callers.
ElServer's existing movement protocol remains the online entry point until
the combined integration review.
