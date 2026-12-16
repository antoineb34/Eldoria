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
| GLB 2.0 | Active scene, node transforms and instances, dense triangle attributes, base color and supported embedded PNG or JPEG textures, skeleton and weights | — |
| OBJ | One mesh and object name, polygon faces, indexed positions, optional UVs and normals, and one smoothing group | The same geometry subset |

GLB uses vendored MIT-licensed
[cgltf v1.15](https://github.com/jkuhlmann/cgltf/tree/360db1a95480fe102ae9c69b27c5d101167ff5ba)
and
[yyjson 0.12.0](https://github.com/ibireme/yyjson/tree/8b4a38dc994a110abaec8a400615567bd996105f).
Parser-owned structures remain in Graphics' import implementation. External
URIs, sparse or compressed geometry, multiple UV sets, morph targets,
nontriangle primitives, and unsupported GLB material maps and extensions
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
