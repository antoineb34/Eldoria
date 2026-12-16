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
edits. The parent directory lock serializes staged edits. Deploying a staged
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

New RGB and opacity quantization, and dropping attributes without a native
encoding such as explicit normals, require compile options. Texture bindings
refer to existing native assets supplied by the caller. Compilation never
creates textures or writes cache files. Modern skins compile only when each
vertex resolves to one full-weight native group and the bind pose matches.

## External formats and previews

| Format | Read | Write |
| --- | --- | --- |
| GLB 2.0 | The active scene, dense triangle geometry, hierarchy, mesh instancing, supported materials and embedded PNG/JPEG or explicit native texture references. Skins and translation, rotation and scale tracks are owned by the document. | |
| Wavefront OBJ | Positions, polygon loops, positive and relative indices, per-corner UVs and normals, named objects and one smoothing group. | Geometry, UVs and normals for flat, untransformed mesh nodes. Dropping materials or other unrepresentable attributes requires explicit permission. |

The GLB parser and its backing buffers stay inside `ModelReader`. Unsupported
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
