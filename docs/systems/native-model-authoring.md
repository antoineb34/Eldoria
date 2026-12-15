# Native model authoring

```text
GLB → GltfReader → GltfDocument → ModelCompiler → NativeModel
       Graphics                       Graphics       Assets

NativeModel → ModelStore.create/update → ModelEncoder → native cache
native cache → ModelStore.get → ModelDecoder → NativeModel
NativeModel → ModelBuilder → shared_ptr<const render::Model>
```

`ModelStore` owns cache identity. `NativeModel` holds vertices, ordered
faces, texture mapping triangles, and native face and skin attributes.
`ModelLibrary` associates native IDs with weak references to finished
models. Scene objects retain shared ownership. Releasing the last owner
lets the model expire and its GPU upload be reclaimed on a subsequent
render. An edited or animated model uses `ModelLibrary::create` for an
independent transient model.

## GLB input

`GltfReader` validates the GLB 2.0 header and chunk boundaries, checks JSON,
and loads the typed glTF graph with an owned embedded buffer. External
buffers and image URIs are rejected. Embedded image bytes are retained as
glTF data. The compiler uses existing native texture pixels.

The reader builds offline with vendored MIT-licensed
[cgltf v1.15](https://github.com/jkuhlmann/cgltf/tree/360db1a95480fe102ae9c69b27c5d101167ff5ba)
and [yyjson 0.12.0](https://github.com/ibireme/yyjson/tree/8b4a38dc994a110abaec8a400615567bd996105f).
cgltf supplies the glTF structure and accessor reader. yyjson supplies
strict JSON validation and typed extras. These libraries are confined to
Graphics.

## Compilation

- **Geometry** The active scene has one root containing mesh geometry. Child
  and primitive order determine native face order. Primitives use TRIANGLES
  with dense FLOAT VEC3 POSITION and optional unsigned integer scalar
  indices. Faces must remain nondegenerate. Primitives may share the same
  vertex accessor. Imported normals are generated from native geometry.
- **Positions** Apply the node hierarchy's matrix or TRS transform first.
  ModelBuilder's native-to-render map is `(x, -y, z)`. Its inverse is the
  same reflection. One GLB unit equals one native coordinate unit. Positions
  must be within `0.0001` of an integer stored exactly by the model and fit
  native signed-smart deltas. The compiler reverses face winding for a
  negative node determinant.
- **Colour and alpha** Multiply linear base-colour factors by COLOR_0.
  All corners of a face must agree. Convert RGB to HSL and round to the
  nearest of 64 cyclic hue levels, 8 saturation levels, and 128 lightness
  levels. Native alpha is `round((1 - opacity) * 255)`, with zero opaque.
  OPAQUE uses unit opacity. BLEND supports constant face opacity. MASK
  requires a native texture at the standard 0.5 cutoff and unit opacity.
  Priority and render type default to zero.
- **Materials** Base colour is supported with neutral metallic-roughness
  settings. Use roughness 1 with metallic 0 or 1, or Blender's default
  roughness 0.5 with metallic 0. Extended PBR effects, normal, occlusion,
  and emissive maps, authored RGB texture tint, and double-sided materials
  cannot be represented by this compiler.
- **Textures** Set the Blender material custom property
  `eldoriaTextureId` as an integer and export custom properties. The
  corresponding glTF field is `materials[i].extras.eldoriaTextureId`.
  It identifies an existing native texture. Supply TEXCOORD_0 and reference
  a base-colour texture. The native sampler uses nearest filtering with
  clamp in U and repeat in V. A supplied sampler must match those settings.
  Solve the affine face at UV `(0,0)`, `(1,0)`, and `(0,1)` to get the
  native basis vertices, then verify the same projection ModelBuilder
  uses within `0.00001` UV units. The compiler reuses matching vertices and
  mappings in encounter order. Static meshes may add exact integer basis
  vertices. The six-bit face field can address 64 mappings.
- **Skinning** JOINTS_0 and WEIGHTS_0 must select one effective full-weight joint per
  vertex. The joint ordinal is the native skin group, from 0 through 255.
  Meshes sharing a model use one skin, and its rest pose must match the mesh
  node transform. Skinned texture bases must reuse existing geometry so
  they add no vertices to a native transform group.

Multiple UV sets, compressed or sparse geometry accessors, ambiguous model
roots, nontriangle primitives, morph targets, blended skin weights, and
animation clips are outside this format. Reader and compiler errors identify
the category and the failing structure. Native section widths, counts,
references and delta streams are validated before cache publication.

## Cache publication

Create encodes and independently decodes the model, preflights the next
append ID, and stages the cache operation on the source filesystem. Update
retains the ID and increments its version with wrap from 65535 to 1. The
model payload is gzip data followed by the two-byte version. The archive
contains the model flags, version, and CRC of the gzip bytes. Existing model
flags and unrelated archive members are preserved.

The candidate must pass a cold Storage read and independent model decode
before publication. Publish replaces the DAT and the two affected IDX files
with their validated copies. Failed validation leaves the original cache
files and editor revision pointers intact. Storage owns short-tail validation
and append allocation. Use an exclusive writer and a disposable revision.
Publication uses per-file atomic renames with rollback on a rename failure.
A higher-level workspace publisher owns revision pointers and crash recovery.

The authoring bridge supports these commands on marked staging copies.

```sh
eldoria_review_cache_bridge model-create staged-cache model.glb
eldoria_review_cache_bridge model-update staged-cache 7548 edited-model.glb
```

The existing scenery package tools pass structured native geometry to the
bridge and use the same C++ model encoder and ModelStore publication.
