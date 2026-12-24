# Native region authoring

The native data path is `cache::Store → RegionStore → RegionDecoder → assets::region::Region → RegionLoader → world::Region → RegionBuilder → render::Scene`. World owns loaded regions and the streaming policy. `WorldStreamer` gets immutable source snapshots and constructs or unloads World regions. Graphics builds terrain, scenery, and picking associations from those World regions.

Forge opens the same source snapshots. `WorldSession` retains the baseline and edits native tiles and ordered placements through `RegionDraft`. Preview passes a draft-aware source lookup to the ordinary `RegionLoader` and uses `RegionBuilder` for graphics. An explicit commit sends the validated batch to `RegionStore`, which encodes the streams and publishes through Storage. Runtime region loading has no Forge dependency. ElClient links Forge for its existing scenery editor and stdio adapters.

## Ownership

| Directory | Responsibility |
| --- | --- |
| [assets/metadata](../../src/assets/metadata/) | Seven-byte `RegionIndex` records and their decoder and encoder |
| [assets/region](../../src/assets/region/) | Native Region, combined region codecs, procedural height rule, immutable RegionStore, native metadata |
| [world/region](../../src/world/region/) | Constructed Region, terrain corners, tile surfaces and flags, source/effective plane projection |
| [world](../../src/world/) and [world/collision](../../src/world/collision/) | Streaming, placement clipping, movement and pathfinding |
| [graphics/region](../../src/graphics/region/) | Terrain, location and picking builders |
| [forge/world](../../src/apps/editor/forge/world) | World target, commands, session, terrain evaluation, workspace revisions |
| [src/apps/editor/forge/cli](../../src/apps/editor/forge/cli/) and [ElForge](../../src/apps/elforge/) | Versioned recipe and interactive frontends |

[Native region codecs](native-region-codecs.md) · [World coordinates](coordinate-system.md)

## Source samples and placement identities

A native region has 16,384 tiles in source-plane, X, Y order. The source tile at integer world coordinates owns its southwest corner. World constructs four 65 × 65 corner grids, borrowing north, east, and northeast source samples. When a neighbor is absent, runtime rendering clamps its edge. An edit reaching an absent source owner fails until the recipe explicitly creates that source region. Terrain brushes evaluate from one source snapshot per step and can cross region boundaries, including the corner shared by four constructed regions.

Forge uses rising world elevation in ticks of 1/16 tile. Native elevations decrease by eight per rising tick. Terrain authoring preserves the absolute height of occupied upper corners, including bridge decks. Empty upper layers can follow lower edits. Heights are rounded to the nearest tick during brush evaluation. Native encoding rejects an unrepresentable result, including the one-tick alias. Floor painting takes a definition ID. The native field stores that ID plus one. `clear_surface` removes references while it retains independent shape and rotation.

Locations retain native shape, rotation, source plane and ordering, including identical duplicates. Forge assigns each placement an identity independent of its ordinal, and uses the existing World footprint and collision logic for previews. Movement and rotation retain those identities. Duplication allocates new ones. Workspace saves retain placement identities, groups, fingerprints, registration bindings and revision heads in the existing sidecars. A direct native export stores placements only. Collision remains derived from source fields and definition footprints.

## Commands

Recipe format `eldoria.forge`, version `1`, with `target.type` set to `world`. Declare all region IDs a recipe can write in `target.regions`. Rectangles use absolute X/Y with an exclusive upper edge and a source plane. A sample at a shared corner resolves to its one canonical source owner.

| Commands | Parameters and behavior |
| --- | --- |
| `select_tiles`, `select_corners`, `select_locations`, `select_area`, `select_region` | `save_as` defines a selection. Supply an `area` or, for a region selection, `region` and `plane`. Location queries can filter by `definition` or select explicit stable placement `ids`. |
| `raise`, `lower`, `flatten`, `smooth`, `set_height` | `area`, named `selection`, or a `center` with `plane`, `radius` and `falloff`. `strength` is world units for raising/lowering and a 0–1 blend for smoothing/flattening. Absolute targets use `height_ticks` or world-unit `height`. |
| `noise` | Same sampling. A deterministic integer hash of absolute X, Y, source plane and `seed` assigns signed variation scaled by `strength` in world units. Region boundaries do not reset the seed. |
| `erode` | Same sampling. Each iteration lowers a sample toward its lowest cardinal neighbor when the difference exceeds `talus_ticks`, by a 0–1 `strength` fraction. Passes read a snapshot and accept 1–16 `iterations`. |
| `paint_underlay`, `paint_overlay`, `clear_surface`, `set_shape`, `rotate_surface`, `set_flags` | Rectangle or named terrain selection. `value` is a floor definition ID, clear layer (0 both, 1 underlay, 2 overlay), shape (0–11), clockwise turns (0–3), or native flag byte (0–32). |
| `place`, `scatter` | Place one `definition` at an `anchor` of [X, Y, source plane], with `shape` and `rotation`. Scatter shuffles eligible positions using a seeded integer generator, picks from `definitions`, and requires the requested `count` and Chebyshev `spacing`. |
| `remove`, `move`, `rotate`, `duplicate`, `group`, `ungroup` | Use a named location `selection`. Spatial transforms take `origin`, optional `destination`, and clockwise `turns`. Grouping takes a pivot and a `group` name. |
| `copy_plane` | Copy terrain samples and fields from `source` plane to `destination` plane in one `region`. Preserves absolute source elevations and rejects unrepresentable target heights. |
| `create_region`, `copy_region`, `import_region` | Create at an explicit unused `id`, with native procedural defaults, exact absolute source elevations from `source`, or a validated native `terrain` and `locations` pair. Use the CLI `export` action for the inverse payload pair. |

```json
{
  "format": "eldoria.forge",
  "version": 1,
  "target": { "type": "world", "regions": [12850] },
  "commands": [
    {
      "type": "flatten",
      "area": { "x": 3204, "y": 3204, "width": 4, "height": 4, "plane": 0 },
      "height": 4
    }
  ]
}
```

[World 005 seam settlement recipe](examples/world005-seam.json)

Run `forge CACHE list|inspect|execute|validate RECIPE`. Use a [live world commit](forge-project-releases.md) for a project snapshot. Use `sample RECIPE X Y PLANE` for source fields, constructed corners and collision. Use `preview RECIPE REGION PLANE PNG` or `export RECIPE REGION TERRAIN LOCATIONS` for independent visual/native inspection. `canonicalize RECIPE OUTPUT` writes stable JSON. `--append OTHER_RECIPE` combines recipes with the same target. Execution, validation, preview and export leave the cache untouched.

In ElForge, browse a region, open **World Forge**, then open the selected region or replay a recipe. Use a picked tile to position the area controls. Drafts can be previewed, validated, undone, redone, or discarded. The existing scenery editor and authoring stdio submit placement and terrain edit differences to `WorldSession` and keep their workspace save workflow.

## Publication and recovery

A logical region commit stages all changed files and metadata in one `Cache::editStaged` operation. The destination must be a marked, isolated cache copy owned exclusively by the authoring operation. The marker records the operator's isolation contract. Cooperative Storage staging locks the parent directory, uses Linux atomic directory exchange, and verifies the destination again. A failed published verification triggers Storage's directory rollback. If restoration fails, Storage reports the retained recovery path. This is an isolated publication workflow with explicit refresh and rebuild. Live multi-record updates and crash-durable transactions are outside its contract.

The Store verifies expected source content, including sampled neighbors and meaningful absence, from the current staged cache before applying the edits. ElForge and the headless frontend also verify the floor and location definition tables captured at open. It keeps existing file IDs and preserves unchanged native streams, index records, and unrelated archive members. New regions reserve two append slots. Changed streams carry a two-byte version trailer after Gzip. The CRC covers the compressed bytes before that trailer. The Store independently decodes staged and published terrain and locations and verifies the associations, CRC and version. Consumers may keep earlier immutable snapshots and refresh explicitly at a controlled boundary.
