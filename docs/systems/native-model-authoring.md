# Native model authoring

Assets owns native `eld::assets::model::Model`, its binary encoder and
decoder, and `ModelStore`. A model ID is an IDX addressing detail. The
decoded model retains coordinate and triangle order, face colours, priorities,
alpha, render type, vertex and face groups, texture IDs, and texture projection
vertices. The encoder validates the native layouts and emits deterministic
uncompressed model bytes.

`ModelStore::read` and `find` share immutable decoded models. Callers make an
owned copy for animated or composed models. A successful update installs a new
decoded identity while existing owners keep their original value. Refresh a
model when a revision changes outside its Store. `ModelLibrary` detects the
new source identity and builds a new immutable Render model. Existing render
objects keep the model they own.

## Publication

Model edits require a marked, exclusively owned cache working copy created by
the asset pipeline. ModelStore validates the encoded model and patches version,
CRC, and flag tables in config archive 5 through ArchiveWriter. It preserves
the outer archive wrapper, unchanged members, model IDs, flags and unrelated
cache data. New IDs append at the end of the model index. The stored Gzip
body carries a two-byte version trailer, and the CRC covers the compressed
body before that trailer. Expected models and the Store's cached model are
compared before updates so a stale draft can be rejected.

Storage copies the isolated working directory and applies writes to the
candidate through its normal Stores. It independently reads back both the
model and its metadata before exchanging the directories, then verifies the
published result. An ordinary validation failure leaves the working copy
intact. If verification after the exchange fails, Storage restores the old
directory. If the filesystem also rejects that exchange, Storage retains the
old directory and includes its path in the error.

This workflow requires a local Linux filesystem supporting atomic directory
exchange. Authors must leave the marked working copy idle apart from staged
edits. The parent directory lock serializes staged edits. Storage grants write
access to candidate data files and restores their original modes before
publication. Deploying a staged
revision to a live cache and fsync-level crash durability are outside this
workflow.

## Editable documents and native compilation

Graphics owns `ModelDocument`. Stable IDs identify nodes, meshes, vertices,
edges, faces and corners independently of vector order. Each ordered corner
links to the next corner's edge and owns any UV, normal or colour override.
Coincident vertices stay distinct. A mesh can be instanced by multiple nodes.
Transforms compose through the hierarchy. Polygon triangulation is derived
from the loop, and cyclic hierarchies and invalid edge references are rejected.

`ModelDocumentBuilder` expands a native model into editable geometry. Explicit
planar projection records retain native texture basis vertices and order,
including unused projections. Packed colour, face priority, opacity, shading
and native vertex and face groups survive a no-op round trip. The compiler
uses packed colour only while it still matches the editable colour. It checks
layout and native binary limits, reconstructs integral texture bases for new
UVs and reuses equivalent projections when possible.

New RGB, opacity and coordinate quantization require compile options.
Coordinate quantization rounds transformed positions to the nearest native
integer. Dropping attributes without a native encoding such as explicit
normals also requires permission. Texture bindings
refer to existing native assets supplied by the caller. Compilation never
creates textures or writes cache files. Modern skins compile only when each
vertex resolves to one full-weight native group and the bind pose matches.

## External formats and previews

| Format | Read | Write |
| --- | --- | --- |
| GLB 2.0 | The active scene, dense triangle geometry, hierarchy, mesh instancing, supported materials and embedded PNG/JPEG or explicit native texture references. Skins and translation, rotation and scale tracks are owned by the document. | |
| Wavefront OBJ | Positions, polygon loops, positive and relative indices, per-corner UVs and normals, named objects and one smoothing group. | Geometry, UVs and normals for flat, untransformed mesh nodes. Dropping materials or other unrepresentable attributes requires explicit permission. |

The GLB parser and its backing buffers stay inside `GlbReader`. Unsupported
GLB features include sparse editable accessors, external resources, morphs,
compressed geometry and unsupported materials or samplers. A native texture
identifier in material extras links to an existing texture. Compilation
requires a supplied cache binding for a newly imported texture and does not
publish it automatically.

`ModelBuilder::build(ModelDocument)` builds an editable preview directly,
including positions that cannot be quantized in the native format. The
preview uses the current renderer's base colour, texture, alpha and lighting
features. It shows the bind pose and has no PBR or animation preview. The
native ModelBuilder path continues to supply normal gameplay rendering.

The original asset-pipeline OBJ/MTL and verified texture workflows remain
available. The legacy mesh tool now hands structured native geometry to the
C++ encoder instead of writing a second native serialization. The bridge
provides `model-create CACHE FILE` and `model-update CACHE ID FILE` for marked
staging copies. Those import commands explicitly allow supported colour and
alpha quantization and dropping attributes without a native representation.

## Forge model sessions

Forge uses the shared version-1 `eldoria.forge` command reader, writer,
executor and history. Targets are `model` with a native ID, `new_model`, or
`import_model` with an OBJ or GLB path and an optional replacement ID.
Geometry IDs are scoped to the draft. Mesh and material names may be used
when unique. Named selections use explicit IDs, connectivity, material, or
inclusive local-space bounds. A bounded face or edge is selected when all its
vertices lie inside the bounds.

A sequence is applied to one draft and can be undone as a unit. A failed
sequence leaves the draft and history intact. Preview, validation, and OBJ
export do not publish. A [live project commit](forge-project-releases.md) validates
through the compiler and writes the project copy through ModelStore. A second session can retrieve the compiled result into
a new document and update the same ID. Both ElForge's Model Forge panel and
the headless tool execute the same commands and use the same session.

The checked-in [Watchpost recipe](../../src/apps/editor/forge/cli/examples/watchpost-model.json)
creates a cube, selects the cap by bounds, extrudes it, shifts it and assigns
a copper colour. Run the following against an isolated cache copy.

```sh
recipe=src/apps/editor/forge/cli/examples/watchpost-model.json
forge CACHE inspect "$recipe"
forge CACHE preview "$recipe" editable editable.png
forge CACHE preview "$recipe" compiled compiled.png --quantize
forge CACHE validate "$recipe" --quantize
forge CACHE export "$recipe" watchpost.obj --geometry-only
```

The editing toolbox includes six primitives, component and node transforms,
face extrude, inset, bevel, fan subdivision and triangulation, edge split,
dissolve and collapse, vertex weld, loop fill and bridge, face deletion,
independent mesh copies, material editing, planar UV projection and
transforms, normal operations, and bend, twist, taper, inflate and smooth.
Edge splits interpolate per-corner attributes and retain seam flags. Dissolve
rejects incompatible materials, winding or corner attributes. Bevels operate
on disjoint planar convex faces. Topology edits that add or change weighted
vertices require separate rig-authoring support.

### Topology and material limits

Loop cut follows opposing edges of an ordered quad strip and splits at the
midpoint. Mesh merge preserves geometry IDs and keeps coincident vertices
distinct. Merge requires siblings with equal transforms. Separation gives
the moved faces their own mesh and preserves their face and corner IDs.
Vertex and edge IDs are copied for the separated geometry.

Boolean union, difference and intersection accept independent, closed convex
solids with planar faces. They preserve solid face materials, join split
edges and validate the resulting edge manifold. Textured, rigged,
self-intersecting and nonconvex operands are outside this scope. An operation
that produces a nonconvex solid can be previewed and compiled when its
geometry fits the native limits.

UV unwrap creates separate planar face islands in a deterministic padded grid.
It uses the same per-corner UVs as projection and UV transforms. Decimation
uses deterministic shortest-edge collapse on closed triangulated meshes and
rejects collapsed or inverted surviving faces, material boundaries, and
marked seams. If no further eligible collapse exists, the draft is retained.
These tools edit the generic document. Any geometry or UV changes that
exceed native limits remain editable and previewable.

[Graphics ownership and migration reference](graphics-architecture.md)

## Source layout

```text
Assets  model/
        Model, ModelDecoder, ModelEncoder, ModelStore
Graphics model/
        document/ModelDocument, ModelDocumentBuilder
        format/GlbReader, format/ObjReader, format/ObjWriter
        ModelCompiler, ModelBuilder, ModelLibrary
        mesh/, node/, material/, skeleton/, animation/
Render  model/
        Model.h and Model.cpp retain the finished model, mesh and material types
Forge   command/, session/, model/
        model/Primitive.cpp, Transform.cpp, Topology.cpp, Boolean.cpp, Deform.cpp
        model/Mesh.cpp, Material.cpp, Uv.cpp, Selection.cpp
```

Assets depends on Storage and Binary. Graphics reads Assets and builds Render
resources. Forge depends on Assets, Graphics and Render. The ElForge and
headless Forge frontends use Forge. ElClient and ElServer use the runtime
modules directly.
