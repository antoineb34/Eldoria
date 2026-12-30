# Application content

ElClient, ElServer, and ElForge take an explicit cache and project directory.
The cache supplies native formats. The project supplies world selection,
authoritative gameplay rules, and the bindings that connect gameplay IDs to
the selected cache. Only ElServer constructs `game::GameplayContent`.

```text
content/
  worlds/eldoria.json
  gameplay/{oakwatch,melee,skilling-draft,combined-review,orchard}.json
  presentation/{oakwatch,melee,skilling-draft,combined-review,orchard}.json
  animation_bindings.csv
  animation_binding_provenance.csv

src/rules/
  ItemRules.h
  NpcRules.h
src/manifest/
  ContentJson.h
  NpcAppearance.h
  NpcContent.h
src/apps/
  content/
    ProjectContent.h/.cpp
    animation/
  elclient/
    app/ClientOptions.h/.cpp
    interface/
    network/
    ClientMultiplayer.cpp
    PlayerActionPresentation.cpp
  elserver/
    app/ElServerApp.h/.cpp
    app/GameplayContentLoader.h/.cpp
  elforge/
    app/ElForgeApp.h/.cpp
    explorer/
    inspection/
    export/
    views/
    viewport/
```

## Shared NPC and item definitions

The header-only `rules` layer holds the gameplay value types, NPC defaults,
validation and inventory limits shared by Forge and the game. Its C++ types
remain in `eld::game`. Actors, mutable inventory slots and simulation state
stay in `src/game`.

The `manifest` headers read project JSON into these values. Forge uses those
readers directly to validate drafts. The project loader reads appearance
bindings, and the server loads authoritative rules and scales gameplay ticks.
Forge never needs to construct a live inventory, NPC or application project.

## Select a project

`--project` selects the directory containing `worlds`. `--world` selects a
manifest by name and `--profile` selects one of its entries. The default
project is the built checkout's `content` directory. The defaults remain
`eldoria`, `oakwatch`, and the working directory's `cache`. Deploy a
separate project tree with `--project` when moving binaries away from the
checkout.

```sh
bin=/path/to/build/qualification/bin
cache=/path/to/native/cache
project=/path/to/Eldoria/content

"$bin/elserver" --cache "$cache" --project "$project" --world eldoria --profile orchard --port 43594
"$bin/elclient" --cache "$cache" --project "$project" --world eldoria --profile orchard --port 43594
"$bin/elforge" --cache "$cache" --project "$project" --world eldoria --profile orchard --output /tmp/orchard-exports
```

ElServer continues to listen on loopback. ElClient retains the offline
workspace, revision, spawn and authoring-stdio options. ElForge accepts
`--workspace DIR [--revision NAME]` to open the cache of an existing saved
workspace revision. ElForge also accepts `--observe FILE`, `--title` and `--font FILE`.
`ELDORIA_UI_FONT` provides the default optional font path. ImGui's packaged
default font is used when no readable font is selected. Server and client
accept `--quiet-regions` to suppress optional region load diagnostics.

The checked-in Orchard witness uses the existing private-display harness.
Build `eldoria_review_ticks` and run the witness with the Oakwatch native
qualification cache to retain the confirmed arrival, Chop request, reward,
and ElForge inspection evidence.

```sh
tools/dev-heavy.sh build --preset qualification --target eldoria_review_ticks
tools/review/gameplay/run.sh tools/review/gameplay/project_content.py \
    --cache "$cache" --output exports/orchard-witness
```

## Manifest schema version 1

Each world file has a version, paths to the animation bindings and
provenance, and named profiles. All file paths are relative to the project
directory. A tile is a three-integer array `[x, y, effectivePlane]`.

| Profile field | Meaning |
| --- | --- |
| `compatibility_id` | Unique nonzero unsigned 32-bit content ID for the existing handshake |
| `start` | Initial tile |
| `regions` | Required native region IDs |
| `optional_region_windows` | Centers of surrounding native cache windows used by the legacy profiles |
| `spawns` | Ordered player spawn candidates |
| `spawn_radius` | Alternative to a spawn list, with the start tile first |
| `filter_blocked_spawns` | Legacy profiles may filter blocked candidates inside a loaded region |
| `player_limit` | Local session capacity from one through eight |
| `gameplay`, `appearance` | Versioned rule and native-binding files |

Gameplay files provide items, starting stacks, equipment, tree and axe
rules, NPC rules and spawns, and optional mining and firemaking. NPC spawn
records use an effective-plane home tile and optional facing (0–7 clockwise
from north, default 4/south). NPC
`loot` is the existing single-stack reward. Durations are expressed in
classic 600 ms ticks and converted to the same 300 ms server running tick
used before the migration. Experience retains the native game's existing
tenths convention. The Game validation remains authoritative and the
loader checks numeric range, references, placement and spawn compatibility
before accepting the configuration.

Each melee equipment rule points to a gameplay item. The primary weapon
keeps its original presentation fields `melee.weapon` and `melee.attack`.
Additional weapons carry an `attack` sequence on their presentation item row.
The loader verifies equipment and animation bindings in both directions.
Stab attack affects accuracy and melee strength affects maximum damage,
even when the native model depicts a hammer. Player death uses the profile's `melee.death`.
The server sends the equipped gameplay ID and identifies the weapon on
each swing. The client resolves the sequence and native model per weapon,
including remote players. It retains poses for weapons in active use.
The current player uses male worn models. Native inventory and worn parts
remain separate, with the ground pile using the inventory model when
`ground_model` is enabled. See [item authoring](forge-live.md#items-weapons-and-loot).

Appearance files map project item and NPC IDs to native IDs. Resource
placements bind a project key and definition to a precise native anchor,
ready/depleted location IDs, supported shapes, and optional turn and
solidity. The loader checks that each placement resolves to one ordered
native object. A placement's ready and depleted visuals never supply
authoritative rewards or timers. NPC and melee presentation sequences and
skilling tools are explicit bindings. The existing CSV supplies authored
animation relationships and its companion CSV retains provenance.

| Profile | Compatibility ID | Behavior |
| --- | --- | --- |
| `oakwatch` | `0x4f414b01` | Oakwatch woodcutting and its original items |
| `melee` | `0x4f414b02` | Oakwatch plus the original sword, Goblin, and Bones |
| `skilling-draft` | `0x534b4c01` | Southeast Varrock Copper, Firemaking, and the original spawn list |
| `combined-review` | `0x52455601` | Both areas, skilling, and melee with the original shared Log binding |
| `orchard` | `0x4f524301` | Original resource key, project item IDs, NPC ID, start tile, and XP reward using existing native art |

The existing `--melee`, `--skilling-draft`, and `--combined-review`
switches select their named profiles. The existing skilling wire extension
is tied to its two negotiated compatibility IDs. Original profiles can
use the woodcutting and melee wire features with their own compatibility
IDs. Skilling wire negotiation and server streaming are separate work.

## Asset and revision ownership

One `Assets` instance owns the Stores for the cache selected by each
application. Runtime rendering libraries remain in Graphics. The explorer tree uses the same Stores as the selected view. The title
archive separates its four known font members, its JPEG, and its indexed
sprites. Media sprites use their own archive. Font and MIDI reads return
shared immutable owners, and title JPEG bytes retain an archive owner.
Archive member IDs and MIDI file IDs remain selection context.

Definition refresh distributes one archive read to the twelve Stores.
The operation is sequential and intends to run with application readers
quiescent. A changed cache entry is retried. Independent readers can still
observe each Store before or after its refresh, so this is not an atomic
multi-Store transaction. Existing immutable owners remain usable.

ElForge resynchronizes its selection after successful publication and
refresh. Ctrl+F5 refreshes its native views in the current cache at the SDL
frame boundary, then rebuilds the selection and invalidates prepared
animation and model-material caches. The image reload action preserves
live texture reload and refreshes title JPEG bytes explicitly. Forge
sessions keep their draft bases and publication checks. To inspect a
different saved revision, open the corresponding workspace/revision.
ElForge `--observe FILE` opens Live Studio on the selected cache, workspace
and project. Studio prepares verified generations on workers and retains
the last valid preview across invalid checkpoints. See the [checkpoint
contract](ai-worldbuilding-tools.md#checkpoints-and-integration) and
[Live Studio controls](elforge-live-studio.md).
