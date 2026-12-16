# Model authoring

Assets owns the indexed cache and `assets::model::Model`, including the
native coordinate, face, priority, group and texture projection records.
Graphics owns the editable `ModelDocument`, model conversions and preview.
Render consumes finished shared geometry. Forge operates on the document
and exposes explicit compilation and commit through its editing session.

```text
Cache → ModelStore → ModelDecoder → assets::model::Model
                                         ↓
                                    ModelBuilder → render::Model

assets::model::Model → ModelDocumentBuilder → ModelDocument
GLB or OBJ             → ModelReader          → ModelDocument
ModelDocument          → ModelWriter          → OBJ
ModelDocument          → ModelBuilder         → editable preview
ModelDocument          → ModelCompiler        → assets::model::Model
assets::model::Model   → ModelStore            → ModelEncoder → Cache
```

## Editable coordinates and topology

Documents use right-handed, Y-up mesh-local coordinates and counterclockwise
face loops. One document unit is one native coordinate unit. Document UVs
use a top-left origin with V increasing downward. OBJ import and export
reflect V at the boundary. Local affine transforms compose with their
parent transforms. A transform with a negative determinant reverses the
emitted triangle winding. Multiple nodes can share one mesh.

Every ID is local to its document, monotonically allocated, and retained
while its element survives. Faces own loops of corners, and each corner
references its vertex and the edge to the next corner. Corner UVs, normals
and colors can differ across the same vertex. Edges are shared by unordered
vertex pairs. Triangulation uses ear clipping for simple planar faces with
3 to 4096 corners. It rejects self-intersections and collapsed geometry.
An imported, collapsed native triangle can retain its ordered native record
and is omitted from editable previews.

## Format coverage

| Format | Read | Write |
| --- | --- | --- |
| Native classic 18-byte footer | Via ModelStore and ModelDecoder | Via ModelStore and ModelEncoder |
| GLB 2.0 | Active scene, node transforms and instances, dense triangle attributes, base color and supported embedded PNG or JPEG textures, skeleton, weights, linear and step TRS tracks | — |
| OBJ | One mesh and object name, polygon faces, indexed positions, optional UVs and normals, and one smoothing group, and a sibling MTL with base color, opacity and PNG/JPEG base textures | The same geometry subset with MTL and PNG image output |

GLB uses vendored MIT-licensed
[cgltf v1.15](https://github.com/jkuhlmann/cgltf/tree/360db1a95480fe102ae9c69b27c5d101167ff5ba)
and
[yyjson 0.12.0](https://github.com/ibireme/yyjson/tree/8b4a38dc994a110abaec8a400615567bd996105f).
Parser-owned structures remain in Graphics' import implementation. External
URIs, sparse or compressed geometry, multiple UV sets, morph targets,
nontriangle primitives, cubic and morph animation, and unsupported GLB material maps and extensions
are rejected. Imported images use the existing Graphics image readers.
OBJ rejects MTL, multiple objects and groups, and export of transforms,
explicit edge flags, materials, colors, rigging or texture projections.

## Native compilation

- The compiler flattens document nodes in stable order and converts positions
  with `(x, -y, z)`. Coordinates must be within `0.0001` of an exactly
  stored integer. The native encoder checks section sizes, integer widths,
  signed-smart deltas, and count and reference limits.
- Base RGB multiplied by corner color must be constant across a triangle.
  Compilation rounds RGB-derived HSL to 64 cyclic hue levels, 8 saturation
  levels and 128 lightness levels. Authored HSL from a cached model
  preserves the original packed color. Face alpha is
  `round((1 - opacity) * 255)`, where zero is opaque.
- Textured models use resolved native IDs. GLB accepts the
  `materials[i].extras.eldoriaTextureId` integer. An imported image is
  explicitly compiled and published through the image pipeline before the
  document's texture reference is resolved to a native ID.
- Existing geometric UV projections preserve ordered native bases, including
  equivalent and unused entries. New projections solve for the positions at
  UV `(0,0)`, `(1,0)`, and `(0,1)` and must reproduce authored UVs within
  `0.00001`. Exact integer vertices and equivalent mappings are reused.
  Faces can reference the first 64 bases.
- Native vertex and face groups are discrete byte values. Skeletal weights
  convert only with a single full-weight joint per vertex and a matching
  bind pose. Native payloads have no animation clips or explicit corner
  normals. The compiler rejects incompatible properties.

Editable previews handle fractional coordinates, polygon meshes, explicit
normals, and base-color textures through TextureLibrary. Full PBR shading
and live skeletal deformation are outside the preview path.

## Cache publication

ModelStore retains immutable decoded snapshots. Call `refresh()` after a
separate writer changes the copy, or use `ModelLibrary::reload(id)` to also
rebuild the selected runtime model. An existing RenderObject, or an editor
holding a prior snapshot, keeps its original resource.

ModelStore independently checks encode/decode parity and prepares the
version, CRC and flag changes. IDs are appended, and updates retain their
IDs. The gzip payload carries a two-byte version trailer. Its CRC covers
the gzip bytes before that trailer. Versions wrap from 65535 to 1. Existing
flags, archive compression and unrelated archive members are retained.

Storage accepts multi-record edits only inside a marked, isolated copy
(`.asset-pipeline-copy`). The caller keeps ordinary readers and writers out
of the copy during installation. Storage verifies a private candidate,
checks for source file changes, installs the affected files, and verifies
the installed copy by cold read. A failed installation or verification
restores the original files when the filesystem permits rollback. Process
termination during file replacement requires recovery from the copy's
`.cache-publication` directory. This operation provides staged publication
under exclusive access. A higher-level workspace publisher owns revision
pointers and crash recovery.

```sh
eldoria_review_cache_bridge model-create staged-cache model.glb
eldoria_review_cache_bridge model-update staged-cache 7548 edited-model.glb
```

## Forge sessions and recipes

`ModelSession` opens a new document, an existing Store model, or an
imported external file. Execute typed `ModelCommand` values from C++, or
load an `eldoria.forge` version 1 JSON recipe through CommandReader and
CommandExecutor. ElForge's **Model Forge** panel and the `forge` CLI use
this same API. Commands and previews edit only the draft. Commit compiles
and publishes explicitly. A failed command leaves the prior valid draft
available, and sequence execution stops at the first failure. Recent
commands support undo and redo. IDs retired by undo remain reserved.

```json
{
  "format": "eldoria.forge",
  "version": 1,
  "target": {"type": "model.new"},
  "commands": [
    {"type": "model.primitive.cube", "size": [8, 4, 8], "save_as": "base"},
    {"type": "model.select.bounds", "mesh": "base", "element": "face",
     "minimum": [-4, 2, -4], "maximum": [4, 2, 4], "save_as": "top"},
    {"type": "model.topology.extrude", "selection": "top",
     "displacement": [0, 4, 0], "save_as": "roof"},
    {"type": "model.transform.scale", "target": "roof", "factors": [0.5, 1, 0.5]}
  ]
}
```

```sh
forge staged-cache inspect roof.json
forge staged-cache preview roof.json roof-editable.png
forge staged-cache preview roof.json --compiled roof-native.png
forge staged-cache validate roof.json
forge staged-cache commit roof.json
```

Use `{"type":"model.cache","id":123}` to edit a stored model, or
`{"type":"model.import","file":"model.glb"}` to start from a file. For
imported and cached documents, `inspect` lists document IDs and initial
result names `mesh.<id>`, `node.<id>`, and `material.<id>`.
Bounds selections are inclusive and mesh-local. An edge or face is
included when all of its vertices are inside. A transform on a named node
acts in its parent space, and a geometry transform acts in mesh space.
A selection targets each affected shared vertex once.

| Commands | Parameters and supported conditions |
| --- | --- |
| `model.primitive.cube`, `plane`, `sphere`, `cylinder`, `cone`, `torus` | `size`, `position`, `segments` (3–128), `rings` (3–64), `tube_radius` (0–0.5 exclusive). Curved shapes can preview even when their positions do not encode as native integers. |
| `model.select.elements`, `bounds`, `material`, `connected` | Mesh and explicit vertex, edge, or face IDs, inclusive bounds, a named material, or a seed selection for connected components. |
| `model.transform.translate`, `rotate`, `scale`, `mirror`, `align` | Named node or selection. Displacement, axis and radians, nonzero scale factors, mirror plane, or axis and target minimum. Rotation and scale accept a pivot. Geometry reflection requires the whole mesh. |
| `model.topology.extrude` | Face selection and displacement. Builds walls on connected region boundaries. Currently restricted to untextured faces without authored normals or corner colors. |
| `model.topology.bevel` | Vertex selection and width. One-segment cut at disjoint convex three-edge corners with matching material and no authored corner attributes. |
| `model.topology.inset`, `subdivide` | Inset takes a positive width and disjoint strictly convex faces. Subdivide splits edges at the midpoint and updates every incident face, independently interpolating attributes across seams. |
| `model.topology.fill`, `triangulate`, `delete_faces` | One planar boundary loop, or a face selection. Delete preserves loose vertices and removes edges that are no longer used. |
| `model.mesh.duplicate`, `merge`, `separate` | Duplicate creates an independent mesh. Merge bakes selected instances into document space and detaches their original mesh references. Separate moves disconnected components to new meshes while keeping their geometry IDs. |
| `model.mesh.recalculate_normals`, `flip_normals` | Selected faces. Recalculate removes authored normals and selects smooth or flat shading. Flip reverses the ordered loop and any authored normals. |
| `model.material.create`, `assign`, `recolour`, `retexture` | RGB and opacity, a named material, RGB for a face selection, or a resolved texture ID for a face selection. Recolour and Retexture copy shared materials before reassignment. |
| `model.uv.project`, `unwrap`, `translate`, `rotate`, `scale` | Face selection. Planar projection accepts a dropped axis and units per tile. Unwrap accepts one coplanar connected patch and preserves aspect ratio. Transforms use corner space, with a pivot for rotation and scale. |
| `model.topology.bridge`, `loop_cut` | Bridge requires congruent, translated boundary loops with equal counts and an optional correspondence offset. Loop Cut starts at one boundary edge and follows opposite edges through a manifold quad strip. |
| `model.topology.split`, `dissolve`, `collapse`, `weld` | Split detaches selected faces by copying boundary vertices. Dissolve removes shared interior edges between matching coplanar surfaces. Collapse moves disjoint edges to their midpoints. Weld matches selected vertices to stable representatives within a distance. |
| `model.boolean.union`, `difference`, `intersection` | Two named nodes whose meshes are outward-wound, axis-aligned closed boxes. Intersections are evaluated exactly on the grid of their extent planes. Retained faces inherit source materials. Subtraction cuts use the cutter's material when the surface belongs to the cutter. |
| `model.deform.bend`, `twist`, `taper`, `inflate`, `smooth`, `decimate` | Deformations target selected geometry in mesh space. Bend, Twist, and Taper accept a pivot, axis, and rate. Inflate moves vertices along their area-weighted normals. Smooth pins boundary, seam and sharp vertices. Decimate reduces selected coplanar interior triangle fans to boundary polygons. |

Weighted mesh edits that require transferring bindings are rejected.
Edge bevel and general polyhedron Booleans are outside the supported
operating conditions. Loop Cut requires a boundary seed. Nonlinear edits
must leave affected polygons planar or start from triangulated faces.
Rig editing, cubic and morph animation, and GLB export remain unsupported.

## Public C++ API

```cpp
eld::forge::ModelSession draft;
auto base = draft.execute({
    eld::forge::CreatePrimitive{.shape = eld::forge::PrimitiveShape::Cube},
    "base"
});
auto model = draft.compile();
auto nativeBytes = eld::assets::model::ModelEncoder{}.encode(model);
```

Bind the session to a ModelStore and TextureStore when editing cached models,
resolving cache textures, or committing. Use `preview(builder, false)`
for the editable document and `preview(builder, true)` for the compiled
native result. `commit()` returns the assigned or updated ModelId.
At the native boundary, ModelStore offers `read`, `find`, `listIds`,
`contains`, `count`, `create`, `update`, and `refresh`.
ModelLibrary offers shared `get`, transient `create`, explicit `invalidate`,
and `reload`. The ModelDecoder and ModelEncoder can also operate directly
on bytes and Assets models.

## Module dependencies and files

Assets depends on Storage and Binary. Graphics consumes Assets, Math and
Render. Render uses only generic mesh, material and scene types. Forge
depends on the layers below it. ElForge and the CLI link Forge. The game
runtime remains independent of both Forge and ModelDocument.

```text
src/assets/model/
    Model.h  ModelDecoder.*  ModelEncoder.*  ModelStore.*
src/graphics/model/
    ModelDocument.*  ModelDocumentBuilder.*  ModelDocumentPreview.cpp
    ModelReader.*  ModelWriter.h  ObjModel.cpp  ModelCompiler.*
    ModelCompileError.*  ModelBuilder.*  ModelLibrary.*
    ModelColor.h  ModelCoordinates.h  ModelTransforms.h  TriangulateFace.*
    InventoryModel.*  NpcModel.*  WoodcuttingPresentation.*
src/graphics/gltf/
    GlbInput.*  GltfReadError.*
src/render/model/
    Model.*
src/forge/model/
    ModelCommand.h  ModelSession.*  ModelEditing.*
    ModelPrimitives.*  ModelTopology.*  ModelMeshEditing.*
    ModelDeformation.*  ModelBoolean.*  ModelUv.*
src/forge/command/
    Command.h  CommandSequence.h  CommandReader.*  CommandWriter.*
    CommandExecutor.*
```
