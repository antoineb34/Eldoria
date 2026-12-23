# Native terrain authoring backend

[Shared Forge world sessions and staged region publication](native-region-authoring.md).

Terrain authoring reuses the offline scenery workspace. World evaluates
terrain brushes, validates native coordinates and heights, rebuilds
affected regions, and produces native terrain payloads. Editor supplies
the selected source layer and spatial dabs, controls generation and
history, prepares render resources, and publishes the mixed cache
revision. Brush evaluation uses no application or graphics API.

[Shared types and factory](../../src/apps/editor/forge/world/terrain/TerrainEditing.h)
· [Scenery workspace](scenery-editor.md)
· [Coordinate conventions](coordinate-system.md)

## Brush behavior

A height brush evaluates distance from each dab to the integer world
corner. Material and solid brushes address cell centers inside a
discrete radius. Raise and lower accumulate world elevation per dab.
Flatten blends toward the fixed stroke target. Smooth samples the
committed 3×3 corner neighborhood with symmetric weights and blends
toward that value. All reads for a stroke use the same snapshot.
Each resulting corner is rounded once to 1/16 world tile. A height
brush can preserve or shift dependent upper samples without changing
their role in the native layer stack. The brush preserves the absolute
heights of occupied upper corners, including the shared corners of
bridge decks. Empty relative layers follow the edited layer below.
A smoothing stroke requires indexed neighbors for its kernel.

The terrain preview reports changed absolute source corners and cells,
affected regions, placement support changes, blocked tiles and wall
edges on the effective movement plane. An unblocked cell that newly
exceeds half a tile of cardinal rise gets a grade warning.
SetSolid is the explicit terrain collision operation. Painting and
sculpting retain native clipping. Stroke validation rejects stale
before-values, duplicate edits, protected footing lost to collision
or coverage, and values that violate the native encoding.

## Seam, commit and persistence

The integer cell on a shared boundary owns its southwest corner.
Other regions that use that sample rebuild from the same committed
TerrainSource, including regions loaded later by WorldStreamer.
A commit updates affected terrain, clipping and attached scenery.
Neighboring region meshes are invalidated for lighting and underlay
changes. Runtime material sampling continues to use the existing
renderer policy.

The editor compares the captured generation before calling apply.
World validates the explicit before-values, reconstructs the candidate
regions and encodes their terrain, then invokes the publication callback.
The terrain state swaps only after that callback succeeds. Reverse a
command by swapping its before and after values and use the same path.
The editor owns the order of terrain and scenery commands.

The native encoder preserves unrelated tags, including implicit height
terminators, the explicit zero-height alias, and redundant fields.
Returning a region to the opened baseline removes it from the dirty
payload set. TerrainEditing hands Editor uncompressed 317 bytes by
region ID. The scene revision publisher owns native file IDs, gzip,
version-list metadata, cold reopen, and atomic publication.

[Runtime backend](../../src/apps/editor/forge/world/terrain/TerrainEditing.cpp)
· [Region loading](../../src/world/region/RegionLoader.cpp)
· [Native region codecs](native-region-codecs.md#terrain)

## Verification

Synthetic 317 cache fixtures exercise four-way corner ownership,
later streaming, cold decode, location support, protected bridges,
cardinal clipping, native wall edges, publication failure, stale
changes, undo and redo, and material clearing. Separate codec tests
check exact untouched bytes and absolute versus relative upper heights.
The fixtures are created in temporary paths and require no game cache.

[Authoring tests](../../tests/spatial/TerrainAuthoringTests.cpp)
· [Codec tests](../../tests/spatial/TerrainCodecTests.cpp)
