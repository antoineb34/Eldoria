# Eldoria coordinate system

These conventions apply to Eldoria spatial code. The world and compass
axes follow the native cache. Convert at each subsystem boundary and keep
legacy data layouts explicit while their callers migrate.

## What sent the player in the wrong direction

ElClient's click handler asked the legacy terrain picker for an absolute tile.
The picker projected terrain through the software camera's positive-depth
projection, while ElClient drew the world with an OpenGL camera facing
negative Z. The legacy picker also admitted triangles crossing or lying inside
the near plane and ranked them using the absolute value of the mean depth.
That let an invalid, nearly zero-depth triangle win over the visible terrain.
[Legacy picker](../../src/apps/elclient/Client.cpp) ·
[Software projection](../../src/runtime/render/camera/Projection.cpp) ·
[OpenGL camera](../../src/runtime/render/camera/LitWorldCamera.h)

In the reproduced Oakwatch session, both the north and east clicks selected
`(3260,3217,0)`. The winning triangle's signed camera depths were approximately
`-0.095, +0.297, -0.163`, all closer than the near plane of 1.0. From
`(3232,3232,0)`, the pathfinder was consequently asked to find a route toward
a distant southeast tile. At the same pixels, the existing OpenGL-aligned
`TerrainPicker` selected `(3232,3233,0)` and `(3233,3232,0)`.
The destination was already wrong before route search or packet encoding.
[Ray picker](../../src/graphics/map/TerrainPicker.cpp) ·
[Pathfinder](../../src/runtime/world/Pathfinder.cpp)

Both online and offline clicks now use the OpenGL ray picker. The
client converts logical to drawable pixels once. The picker uses the
renderer’s LitWorld camera basis and intersects the terrain meshes held by
`WorldScene`. ElForge’s preview has its own viewport and projection.
[Click boundary](../../src/apps/elclient/Client.cpp) ·
[Scene ownership](../../src/apps/elclient/WorldScene.cpp)

## World and compass

```text
                         north (+y)
                             ↑
                 NW          N          NE
                  ↖          ↑          ↗
west (-x)   ←       ←   (x,y,plane)   →       →   east (+x)
                  ↙          ↓          ↘
                 SW          S          SE
                             ↓
                         south (-y)

                 +z is up, above this tile map
```

| Space | Axes and units |
| --- | --- |
| Absolute tile | Integer `x` increases east, `y` increases north. West and south decrease them. `plane` is the effective movement layer. |
| Region local | Same axes, with both indices from 0 through 63. `(0,0)` is the southwest tile of the region. The source plane is the original cache layer. |
| Continuous world | `(x,y,z) = (east,north,height)` in world units. `+z` is up and `-z` is down. This basis is right-handed, with east × north = up. One horizontal unit is one tile. |
| Render scene | Relative to an explicit tile origin. `+X` is east, `+Y` is up, and `+Z` is south. North is `-Z`. This basis is right-handed, with east × up = south. |
| Screen | The drawable origin is upper left. Positive pixel X is right and positive pixel Y is down. Screen angles and compass headings describe separate spaces. |

An absolute tile `(x,y)` covers `[x,x+1) × [y,y+1)`. Its center is
`(x+0.5,y+0.5)`. Tile-local offsets grow east and north. Use floor to recover
the containing tile from a continuous position. A local offset of 1 names the
shared boundary and is valid for sampling a tile edge. Store movement
positions in the adjacent half-open tile after crossing that boundary.

Height is continuous. A bridge surface can be physically above the ground
while sharing its effective movement plane. Retain the source layer when
sampling terrain geometry and use the effective plane for occupancy, route
queries and packets. `RegionBuilder` maps elevated source layers down one
effective plane at bridge-flagged cells. [Position types](../../src/runtime/world/Position.h) ·
[Terrain sampling](../../src/runtime/world/Terrain.cpp) ·
[Bridge projection](../../src/runtime/map/RegionBuilder.cpp)

The current `Location.position` uses `WorldPosition` fields in the legacy
order `(east,height,north)`. Keep that layout explicit at its boundary.
Adopting `(east,north,height)` for that type requires migrating its
producers and render consumers together. [Location](../../src/runtime/world/Location.h) ·
[Placement producer](../../src/runtime/map/RegionBuilder.cpp) ·
[Placement consumer](../../src/graphics/map/LocationBuilder.cpp)

### Region and cache conversions

- The native region ID is `(regionX << 8) | regionY`. Both region indices
  are unsigned bytes. Region origin is `(64 * regionX, 64 * regionY)`.
  Absolute tile equals region origin plus local tile. The inverse is floor
  division by 64 followed by subtraction of the origin. Negative indices
  can be calculated but have no native region ID. [Region helpers](../../src/runtime/world/World.cpp)
- Region 12850 is `(50,50)` with origin `(3200,3200)`. Oakwatch's arrival
  tile `(3232,3232)` is local `(32,32)`. Moving east from local X 63 advances
  to local X 0 in region `(51,50)`. North does the same along region Y.
- Terrain stream iteration is plane, X, Y. Location records pack
  `(plane << 12) | (localX << 6) | localY`. The attribute byte stores the
  shape above the low two rotation bits. Neither decoder exchanges X and Y.
  [Terrain decoder](../../src/assets/map/TerrainDecoder.cpp) ·
  [Location decoder](../../src/assets/map/LocationSpawnDecoder.cpp)
- Native terrain height is down-positive. `RegionBuilder` converts the
  decoded signed height to world height with `h = -rawHeight / 128`.
  Runtime corner samples are southwest, southeast, northeast, northwest.
  The shared east and north corner samples come from adjacent regions when
  available. [Height conversion](../../src/runtime/map/RegionBuilder.cpp) ·
  [Corner order](../../src/runtime/world/Terrain.cpp)

## Destination to rendered player

```mermaid
flowchart LR
    A["SDL window click"] --> B["Drawable pixel"]
    B --> C["Camera ray matching renderer"]
    C --> D["Absolute tile and effective plane"]
    D --> E["Pathfinder with world collision"]
    E --> F["Absolute source plus signed adjacent steps"]
    F --> G["Server validates and advances absolute tile"]
    G --> H["Client interpolates tile centers and samples height"]
    H --> I["Render-relative position and facing"]
```

1. SDL reports window-relative logical pixels. Scale once by drawable size
   divided by logical window size. For a sub-viewport, subtract its origin
   in logical pixels, then scale by the viewport's drawable-to-logical size
   ratio. The viewport center maps to normalized device coordinates `(0,0)`.
   For a drawable pixel `(u,v)` and viewport size `(w,h)`, normalized X is
   `2u/w - 1` and normalized Y is `1 - 2v/h`.
   Cast a ray using the camera, aspect ratio and projection for that viewport.
   Select the nearest terrain intersection within the rendered clip range.
   OpenGL view space looks down `-Z`. The software projection uses positive
   view depth. Keep that difference at the renderer boundary.
   [Client click boundary](../../src/apps/elclient/Client.cpp) ·
   [OpenGL ray](../../src/graphics/map/TerrainPicker.cpp) ·
   [Software clip checks](../../src/runtime/render/backend/software/SoftwareMeshProjector.cpp)
2. A ground click passes the absolute tile to `walkPlayerTo`. Clicks on
   interactable locations use the location selection path. Pathfinding and
   collision use absolute `TilePosition` values. Neighbor
   deltas in the deterministic search order are N `(0,+1)`, NE `(+1,+1)`,
   E `(+1,0)`, SE `(+1,-1)`, S `(0,-1)`, SW `(-1,-1)`, W `(-1,0)`,
   NW `(-1,+1)`. A successful route is ordered from the first adjacent
   tile through the destination. It excludes its source. Edge flags apply
   on both sides of a crossing, including at region seams. Diagonal moves
   also need the two cardinal approaches clear. [Route and order](../../src/runtime/world/Pathfinder.cpp) ·
   [Edge flags](../../src/runtime/world/CollisionMap.h) ·
   [Seam checks](../../src/runtime/world/World.cpp)
3. In protocol v3, a Walk request carries absolute unsigned X and Y, the
   effective plane, and signed `(dx,dy)` for each adjacent step. The server
   adds each delta on the same axes and validates collision. Its complete
   tick view returns absolute tile positions and explicit facing. Chop and
   Take send the rendered target's identity. The server computes the
   approach route in absolute tiles using the same collision queries.
   [Wire format](../../src/runtime/protocol/README.md) ·
   [Gameplay contracts](gameplay-contracts.md)
4. Interpolate between tile centers in horizontal world units and recover
   the horizontal tile with floor. The movement controller preserves the
   effective plane of the validated step throughout interpolation. Scene
   placement samples the player footprint separately. Each probe uses its
   loaded owning region and the highest terrain surface projected onto the
   player's effective plane. A native layer without floor material can
   still provide height when it matches that plane. World north adds to
   tile Y and reduces scene Z.
   Camera orbit changes the screen point for that move. The compass,
   collision flags and packet deltas retain their world meanings.
   [Movement interpolation](../../src/apps/elclient/PlayerController.cpp) ·
   [Scene placement](../../src/apps/elclient/Client.cpp)

Online, ground clicks and I/J/K/L use the same authoritative Walk flow.
The terrain ray picker uses only submitted terrain meshes. Its unnormalized ray
parameter measures forward view depth, so the near and far clip bounds also
apply away from the viewport center. The closest terrain hit uses the mesh's
effective plane. At an exact shared edge, the mesh must contain the
half-open tile owning the hit. Scenery and actors are outside this terrain
query.

ElClient currently submits effective plane zero. This includes raised bridge
decks and other source layers that the terrain builder maps to plane zero.
The picker handles meshes labeled with other effective planes when submitted.
The game still needs a separate scene policy to display or navigate upper
effective planes. [Terrain builder](../../src/graphics/map/TerrainBuilder.cpp)

## Minimap projection

The map image has four pixels per tile, with its world origin at the
southwest and the first image row at the north. The minimap takes the
horizontal right axis from the LitWorld camera and converts scene `+Z`
to world south. At zero yaw, tile east maps to screen right and tile
north maps up. The player anchor uses the displayed tile and its
continuous tile-local offset.

The click path selects a texel in the last displayed native-size panel
from the existing rounded drawable rectangle. It applies the same
inverse rotation used to draw that texel, floors world east and north,
and carries the player's effective plane into the shared walk request.
The decoded terrain source layer is only used for the map surface.
[Minimap projection](../../src/apps/elclient/interface/ClassicMinimap.cpp)

## Transform boundary rules

| Boundary | Conversion and orientation |
| --- | --- |
| Absolute world to ElClient scene | `(sx,sy,sz) = (x-originX, z, -(y-originY))`. Inverse `(x,y,z) = (sx+originX, originY-sz, sy)`. Keep the same origin when projecting and picking. The basis conversion is a rotation with determinant +1. |
| Compass heading to facing | Heading is clockwise from north. For a direction vector, heading in radians is `atan2(dx,dy)` modulo a turn. Facing order is N, NE, E, SE, S, SW, W, NW. For ElClient's south-facing zero-yaw player mesh, scene yaw is `π - heading`, modulo a turn. Scene yaw rotates around `+Y` and maps `+Z` toward `+X` at `+π/2`. |
| Native placement turns | The two-bit placement value counts classic quarter turns. A straight wall's turns 0, 1, 2, 3 block W, N, E, S. A diagonal wall blocks NW, NE, SE, SW. Turns 1 and 3 swap object footprint width and length. Resolve mesh-specific mirroring and shape offsets while constructing the variant. [Collision builder](../../src/runtime/world/CollisionBuilder.h) · [Variant rotation](../../src/graphics/map/LocationModelBuilder.cpp) |
| Native mesh to scene mesh | Source vertices are model-local cache units. The world-location path flips native Y in `ModelBuilder` and flips local Z with its instance scale, giving `(nativeX,-nativeY,-nativeZ)/128` before placement yaw and translation. A native quarter turn on the horizontal vertex pair is `(x,z) → (z,-x)`. Preserve winding through a reflection and transform or recompute normals at that boundary. [Mesh conversion](../../src/graphics/model/ModelBuilder.cpp) · [Location instance](../../src/graphics/map/LocationBuilder.cpp) |
| ElForge map and model view | The classic map preview's region-local mesh uses `(128*localX,-nativeHeight,128*localY)` before its centering and scaling transform. Its tile and location overlays use that preview basis and the active viewport and plane. The model gizmo separately projects model-scene axes. An editor writing placements must convert selected region-local coordinates back to cache X/Y/source-plane explicitly. [Map mesh](../../src/runtime/render/map/SceneTerrainBuilder.cpp) · [Map overlay](../../src/apps/elforge/views/map/MapViewSurface.cpp) · [Model gizmo](../../src/apps/elforge/viewport/ViewportPanel.cpp) |
| Blender and OBJ | Use a declared asset basis, origin, unit scale and front axis. For a world-aligned Blender scene authored X east, Y north, Z up, a Y-up, negative-Z-forward OBJ uses `(x,z,-y)`. Experiment 002 exports that OBJ basis in `build_assets.py`. The debug OBJ reader feeds `(objX,-objY,objZ)` to source `ModelData`, while the Oakwatch `tools/stage_outpost.py` cache packer also negates OBJ Z because the location draw later negates native Z. These are separate import paths. Validate each with an asymmetric forward marker and winding checks. [OBJ reader](../../src/apps/elclient/DebugObjModelLoader.h) · [Asset pipeline](../procedural-weapon-pipeline.md) |

ElForge's reviewed map workflow inspects terrain tiles and locations. The
model gizmo edits the preview transform. Keep those coordinates distinct
from an eventual cache placement edit. [Map selection overlay](../../src/apps/elforge/views/map/MapViewSurface.cpp) ·
[Model gizmo](../../src/apps/elforge/viewport/ViewportPanel.cpp)

Use `TilePosition`, `TerrainLayerPosition`, `TerrainOrigin` and
`TileLocalPosition` at their existing boundaries. Prefer named conversions
for world-to-scene, cache-height and viewport pixels when migrations need
them. A literal axis swap or sign change at a caller needs a stated source
and destination convention. A camera orbit requires no world-axis change.

For an approved migration, keep the region packing in `World` and place
world-to-scene conversion at the graphics boundary. Convert logical mouse
pixels in the application viewport and use the renderer's own camera
mapping to pick. Keep authored asset basis changes at the importer and
resolve native turns before the model's scene transform.

## Review and verification

- Graphics confirmed negative view Z for ElClient's lit view and positive
  depth for ElForge's map preview. Enhanced Classic uses the existing
  render-space Y-up basis. Recheck its light and water fixtures if that
  basis changes.
- Coordinate the shared picker with Networking and Graphics. Networking
  reviews tile, packet and facing invariants. Assets reviews native placement
  rotations, OBJ assumptions and scale. Get owner review and architectural
  approval before changing a shared representation or conversion boundary.
- Run `cmake --build build --target eldoria_spatial_tests eldoria_cache_tests`
  and `ctest --test-dir build --output-on-failure --no-tests=error`.
  The spatial suite covers all terrain compass steps, wall orientation,
  diagonal and seam collision, region and wire round trips, native decode,
  model yaw, and mouse picking across camera rotations, clip bounds,
  bridge decks, upper meshes and rendered region seams.
- The in-game acceptance check uses the preserved Oakwatch cache. Start at
  `(3232,3232,0)`, click the eight adjacent targets and compare the picked
  tile with the authoritative server position. Orbit about a quarter turn
  and repeat the north move. Compare the viewport at the same scene,
  camera settings and resolution when verifying a rendering change.

## Combat feedback anchors

Use `Client::combatActorDrawableAnchor(CombatActorRef)` during Play canvas
composition, after the world draw and before menus. Keep the packet's actor
kind, ID and life generation for the whole feedback lifetime. Resolve that
reference every frame. Player and NPC slot indices may be reused. A visible
dying actor keeps its anchor until the old life leaves the scene. A new life
needs its own generation.

The anchor is the transformed center of the current posed model bounds. It
follows the same scene-relative transform and LitWorld camera as the mesh.
The returned point is in top-left drawable pixels and includes the Classic
world viewport's letterbox offset. Use it directly for a drawable-pixel UI
draw, or call `drawableToCanvas` once for logical-canvas drawing. The lookup
can return no point for an invalid viewport, a hidden or retired actor, a
generation mismatch, or a clipped anchor. Depth here is camera clip depth.
Scene geometry occlusion testing and feedback drawing and lifetime are
outside this projection contract.
