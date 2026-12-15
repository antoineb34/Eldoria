# Eldoria protocol v4

TCP frames contain a big-endian u16 payload size, a u8 opcode, and up to
4,096 payload bytes. Client and server opcodes are separate enums. Packet
codecs write and read typed values with ByteWriter and ByteReader.

| Direction | Opcode | Payload fields in order |
| --- | --- | --- |
| Client | 0x01 | ClientHello (version u16) |
| Client | 0x02 | WalkRequest (sequence u32, source tile, count u16, signed byte dx/dy pairs) |
| Server | 0x01 | ServerHello (accepted u8, version u16) |
| Server | 0x03 | WorldJoined (self ID u32, tick duration in milliseconds u16) |
| Server | 0x04 | WorldSnapshot (tick u32, last walk sequence u32, outcome u8, steps taken u16, player count u16, player records) |

A tile is an absolute u16 x, u16 y, and u8 gameplay plane. Walk deltas must
be adjacent and nonzero, with one to 512 steps. Player records contain a
nonzero u32 ID, a tile, and a u8 facing from north through northwest in
clockwise order. Records are in strictly increasing ID order. Outcome values
are none (0), accepted (1), rejected (2), and interrupted (3). A sequence
of zero identifies the initial state before any walk has been processed.

The snapshot protocol describes runtime world state independently of map
and avatar data sources. The application owns admission, collision checks,
and phase validation.

## Woodcutting gameplay packet set

The gameplay protocol keeps the existing frame, walk command, and roster
layouts. A peer sends ClientHello with version 4 and then ContentHello.
The server accepts matching semantic gameplay content before assigning a
player ID. A version mismatch receives an unsuccessful ServerHello with
the supported version. A matching-version refusal receives JoinRefusal.
Current reason values are incompatible content (0) and unavailable world
(1). The content ID identifies an authored gameplay catalog and fixture.
Client cache revisions and visual bindings are independent.

The client waits for ServerHello, WorldJoined and its first complete tick
before it can submit a command. A reconnect starts a fresh connection,
player ID and command sequence and receives a fresh authoritative view.
The integrated Oakwatch catalog uses content ID `0x4f414b01`, including in
the movement demonstration.

| Direction | Opcode | Payload fields in order |
| --- | --- | --- |
| Client | 0x03 | ContentHello (Eldoria content compatibility ID u32) |
| Client | 0x04 | ChopRequest (sequence u32, object ID u32, object revision u64) |
| Client | 0x05 | TakeRequest (sequence u32, pile ID u32) |
| Client | 0x06 | DropRequest (sequence u32, slot u8, inventory revision u64, quantity u32) |
| Client | 0x07 | CancelActionRequest (sequence u32, initiating action sequence u32) |
| Server | 0x02 | JoinRefusal (reason u8) |
| Server | 0x05 | OwnerState (tick u32, recipient ID u32, inventory revision u64, 28 slots, Woodcutting XP in tenths u32, level u8, action kind u8, phase u8, initiating sequence u32) |
| Server | 0x06 | ActorPoses (tick u32, count u16, actor records) |
| Server | 0x07 | VisibleObjects (visibility page header, object records) |
| Server | 0x08 | VisibleGroundItems (visibility page header, pile records) |
| Server | 0x09 | CommandReceipt (tick u32, command sequence u32, outcome u8, related action sequence u32) |
| Server | 0x0a | ActionOutcome (tick u32, initiating action sequence u32, outcome u8) |
| Server | 0x0b | TickComplete (tick u32) |

Each inventory slot is an item ID and quantity, both u32. Two zeroes
represent an empty slot. Action kinds are none, Chop, and Take. Action
phases are idle, approaching and working. Idle has sequence zero. Each
actor record has its ID u32 and pose kind u8 (idle, walk, approach, chop).
Chop adds an initiating sequence, semantic axe item ID, and pose start
tick, each u32. An outcome code is a typed feedback key. Zero in the
related action sequence means the receipt has no action reference.

A visibility page header contains tick u32, zero-based page index u16,
page count u16, and entry count u16. Object records contain ID u32,
revision u64, semantic tree ID u32, anchor tile, rotated width u8 and
length u8, stage u8 (ready or depleted), key length u8, and 1 to 128
verbatim placement-key bytes. Pile records contain ID u32, semantic item
ID u32, quantity u32, and a tile. Each list is ordered by increasing ID.
An empty list uses one empty page. Tiles use absolute east x, north y,
and the effective gameplay plane described by the coordinate-system guide.

A complete tick contains WorldSnapshot, OwnerState for the joined
recipient, ActorPoses, all object pages, all pile pages, and the combat owner frame. An enabled
combat view then carries the player and NPC pages. Ordered owner events
follow the views. An enabled combat view closes its ordered combat event
pages before TickComplete. Senders assemble the entire
bundle before queuing it. Receivers apply it upon TickComplete. A bundle
may contain at most 32 frames, eight pages per visibility list, and
12 KiB including frame headers. Only adjacent complete ticks with equal
observable state and empty event lists can be coalesced. A late join uses
the same complete view, populated from the current authoritative state.

The gameplay ingress queue preserves network callback order across players.
All gameplay requests share one contiguous sequence starting at one. A
repeated sequence produces a duplicate receipt without executing gameplay
rules. A gap or exhausted queue capacity closes the offending connection.
The temporary bounds are eight requests per player and 128 total between
drains. A disconnect discards pending requests for that player.

## Melee gameplay

The equipment, AttackNpc and combat view fields are added in v4. Woodcutting
commands, inventory and piles keep their existing meanings. The default
Oakwatch catalog uses the existing content ID. Starts with `--melee` use
the separately authored melee catalog and require the same option on
both peers. The server reads combat state and events from the same
GameWorld that owns woodcutting and ground items.

| Direction | Opcode | Payload |
| --- | --- | --- |
| Client | 0x08 | Equip (sequence u32, inventory slot u8, inventory revision u64, equipment revision u64) |
| Client | 0x09 | Unequip (sequence u32, equipment slot u8, inventory revision u64, equipment revision u64) |
| Client | 0x0a | AttackNpc (sequence u32, NPC ID u32, life generation u32) |
| Server | 0x0c | CombatOwnerState (tick u32, present u8, optional owner state) |
| Server | 0x0d | VisibleCombatPlayers (visibility page header, records) |
| Server | 0x0e | VisibleNpcs (visibility page header, records) |
| Server | 0x0f | CombatEvents (visibility page header, ordered event records) |

The owner record contains the player ID u32, equipment revision u64, the
eleven equipment slots, current and maximum HP as u16, and four skill
records in Attack, Strength, Defence and Hitpoints order. Equipment slots
use the same item and quantity pairs as inventory. Skills contain XP in
tenths u32 and level u8. Slot order is Head, Cape, Neck, Weapon, Torso,
Shield, Legs, Hands, Feet, Ring and Ammunition. Attack uses the existing
owner action status and command correlation.

Public player records contain player ID, generation, equipped weapon
item ID, health and life phase. A weapon ID of zero denotes an empty
slot. NPC records contain ID and life generation, semantic definition ID,
tile, facing, square footprint size, health and life phase. The IDs,
generations and definitions are u32, size, facing and life phase are u8,
and health uses the same u16 pair as the owner record. Life phases are
alive, dying and waiting for respawn. The same NPC ID can have a new
generation when it respawns. Only a living, matching generation is a
valid target in the simulation.

Each event begins with a u8 tag. A resolved swing (0) contains a world
swing serial u64, attacker and target life references, weapon item ID
u32, accuracy u8, applied damage u16, and target HP afterward u16.
A life change (1) contains an actor life reference, life phase u8, and
tile. An actor reference contains kind u8 (player or NPC), ID u32, and
generation u32. The page supplies the event tick. Ordered swing and life
events survive coalescing along with the separate ordered stream of
receipts and terminal outcomes. A missed attack and an accurate zero
remain distinct. A join uses a fresh view with current generations,
and receives no event history from ticks before admission.
