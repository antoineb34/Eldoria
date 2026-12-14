# Classic minimap architecture proposal

[Personal acceptance results](README.md)

The minimap is a read-only view of the currently loaded world. It draws terrain
and scenery around the visible local player, follows the active camera heading,
and turns a primary click on visible terrain into the same walk request as a
viewport click. The approved 765×503 Eldoria frame supplies the map opening at
`(550,4)` and the existing integer-scaled canvas.

## Reference and repository findings

- The 317 client baked a north-up map image at four pixels per tile. Its terrain
  pass used solid floor colours and rotated overlay masks. A scenery pass used
  wall and corner marks and native scene sprites. The frame then sampled that
  image around the local player, rotated it and the compass by camera heading,
  and drew the player dot over the result.
  [317 minimap source](https://github.com/Jameskmonger/317refactor/blob/master/src/com/jagex/runescape/screen/game/Minimap.java#L257-L389) ·
  [317 shaped tiles](https://github.com/Jameskmonger/317refactor/blob/master/src/com/jagex/runescape/scene/WorldController.java#L486-L543)
- The 317 click handler inverted the map rotation, offset from the player's fine
  position, and called its existing route finder. That handler used a
  rectangular click test. Eldoria should accept clicks through the same
  aperture it draws, so clicking stone or the compass cannot start movement.
  [317 click handler](https://github.com/Jameskmonger/317refactor/blob/master/src/com/jagex/runescape/Client.java#L7839-L7859)
- A read-only `SpriteLoader` probe of Eldoria's supplied media archive found
  `mapback.dat` at 172×156, `compass.dat` at 51×51, 56 `mapscene` frames, and
  63 `mapfunction` frames. Alpha-zero pixels form two disjoint connected
  components. From panel-local seeds `(98,79)` and `(16,16)` the probe found
  15,893 map pixels and 837 compass pixels. The same opening mask can drive
  both raster clipping and hit testing. The current compositor already uses
  the native ring and compass.
  [Classic frame](../../../src/apps/elclient/interface/ClassicInterface.cpp) ·
  [Cache sprite loader](../../../src/assets/sprite/SpriteLoader.h)
- `WorldStreamer` loads live `World::Region` data. Its existing 3×3 window
  covers the roughly 20-tile minimap radius even at a loaded region seam.
  `TileSurface` carries floor IDs, shape and turn. `Tile::scenePlane` carries
  the effective movement layer after bridge projection. `Region::locations`
  carries absolute placement tiles, shape, turn and rotated footprint. The
  location definitions already decode `mapSceneId` and `mapFunctionId`.
  [World streaming](../../../src/runtime/map/WorldStreamer.h) ·
  [Terrain tile](../../../src/runtime/world/Tile.h) ·
  [Location metadata](../../../src/assets/location/LocationData.h)
- The integrated client at `f59f04f` includes the approved frame and uses
  `Client::dispatch` and `walkPlayerTo` for viewport movement. Offline, this
  calls `PlayerController`. Online, it enters the existing sequenced walk path.
  `WorldScene` already applies confirmed managed scenery replacements against
  authored placement keys. The implementation should use an Interface branch
  from Engineering's integrated checkpoint so the first online test exercises
  the current movement and scenery presentation paths.
  [Coordinate conventions](../../systems/coordinate-system.md) ·
  [Integration handoff](../classic-interface/integration-handoff.md)

## Ownership and data flow

| Owner | Proposed responsibility |
| --- | --- |
| Graphics | Build a north-up colour image from the existing loaded regions and cache definitions. Use the flat floor palette and shaped-overlay conventions, draw walls using native quarter turns, and stamp available `mapscene` art at existing placement footprints. Place native `mapfunction` symbols from their definitions where useful. |
| ElClient | Supply the local player's displayed tile and continuous tile-local offset, the active camera's horizontal basis, and the current world lifecycle. Source managed scenery from the existing Graphics placement binding when a confirmed stage changes its map appearance. Forward a minimap walk to the same movement dispatch as a viewport walk. |
| Classic Interface | Own the panel and its two cache masks, a read-only projection of the last presented frame, a reusable native-size contour-clipped image, and the primary-click hit test. Keep Classic layout and its native assets at the presentation boundary. |
| Gameplay and Networking | Continue to own routing, collision decisions, validation, sequencing and reconciliation through the existing movement path. The minimap requests a tile with its effective plane. |

### Terrain and scenery

Bake a bounded, north-up image from the loaded region window at four pixels per
tile. Iterate existing terrain and placements in deterministic order. Write
terrain before scenery, including where a sprite footprint crosses a loaded
seam. Select surfaces on the player's effective plane using the same eligibility
and shape rules as the 3D terrain. On a bridge, composite its visible deck
over the lower surface while keeping the effective plane for movement. Use
existing floor and texture loaders for a flat map palette. A missing decorative
sprite can fall back to a native wall mark for a supported wall shape.

Refresh the image on world reset, region load or unload, active-plane change,
or a change in a managed placement's map appearance. Source a confirmed
standing/stump change from the existing `WorldScene` binding. Key invalidation to the map appearance so the raster stays reusable across equivalent confirmed updates. Until the live binding is available, the
offline preview can exercise authored scenery through the same world and cache
loaders. Any cached pixels and optional immutable icon anchors are disposable
render data.

### Projection and click routing

Use the ground-plane right and forward axes of the actual LitWorld camera.
Convert scene axes to east and north as described in the coordinate guide.
At zero yaw, east is right and north is up. With the camera facing west,
west is up and the compass north mark points right. Camera pitch, distance,
and free-camera translation leave the minimap centered on the displayed player
at the same scale.

For a selected logical pixel, measure `dx,dy` from the map center in
right/down pixels. Sample east/north at
`player + (dx * right - dy * forward) / 4`. Use this same inverse for
the rendered pixels and the click. Convert the sample to an absolute tile
with floor on each axis, carrying the player's effective plane. The centered
player mark is screen-aligned. The compass rotates in its separate aperture.

Use the last presented projection for input so camera and player updates
between SDL polling and dispatch cannot shift the target under the pointer.
Convert window pixels to drawable once, then find the native panel pixel
inside the existing rounded drawable rectangle. This keeps a fractional
fallback and integer nearest-neighbor scaling aligned at the panel edge.
Invalidate the presented view on resize, world reset, and disconnect.
Recheck active plane and region availability before forwarding a request.

An open context menu consumes the click first, including dismissal over the
minimap. With the menu closed, a primary click through the map mask over
sampled terrain produces a `WalkSelection`. The compass, stone, secondary
clicks and missing terrain are inert. Reuse `Client::walkPlayerTo`, with
the world click cross reserved for viewport actions. The map remains inactive
until ElClient has a usable player view and loaded terrain. Use the same
bitmap in Classic and Enhanced Classic, so world preset selection does not
affect the map's pixels.

## Implementation and verification after review

1. Add the CPU rasterizer and pure projection to an Interface branch based on the integrated checkpoint.
   Use small existing World/Region fixtures with asymmetric terrain, a rotated
   wall and scene sprite, two adjacent regions, and a bridge. Test wall turns,
   shaped overlays, artwork at a seam, missing regions, cache invalidation, and
   effective-plane selection. Confirm cardinal and diagonal projection round
   trips at zero and quarter-turn yaw with fractional player offsets.
2. Draw into the native opening with one reusable 172×156 texture. Use the
   cache-backed offline preview for terrain, scenery, player tracking,
   compass rotation, and actual local walking. Verify click consumption, stale
   frame handling, 1×, simulated high DPI, 2× letterboxing, and fractional
   fallback. Compare pixels outside the minimap with the approved frame using
   a fixed camera and fixture. Verify texture allocations remain bounded.
3. On the approved combined checkout, compare equivalent viewport and minimap
   destinations through the existing walk path. Exercise a blocked target,
   a seam move, a bridge, and server rejection or correction. Verify a managed
   scenery change through its existing placement binding and recheck both
   rendering presets.

The first milestone covers the local player, terrain, scenery and walking.
Remote entity dots, hints, zoom and compass-click reset
belong to later interface work. The source audit and cache probe are complete.
Runtime and visual results, including the destination flag follow-up, are in the
[acceptance packet](README.md).
