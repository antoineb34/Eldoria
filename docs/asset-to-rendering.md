# Eldoria Asset-to-Rendering Architecture

This document defines the intended path from source/cache assets to generic
runtime rendering resources.

The texture pipeline is the first complete implementation of this pattern.
Models and other shared rendering resources should generally follow the same
design when their ownership requirements justify it.

---

## 1. Layers

```text
assets/
    source-specific data
        |
        v
graphics/
    source -> generic rendering translation
        |
        v
render/
    generic runtime rendering
```

Dependency direction:

```text
assets ------\
              > graphics
render ------/
```

`graphics` is the bridge.

`render` must not know about RuneScape cache formats or source IDs.

---

## 2. Asset Pipeline

The normal asset pipeline is:

```text
Cache -> Store -> Decoder -> Data
```

Example:

```text
Cache -> TextureStore -> ImageDecoder -> ImageData
```

### Data

`Data` is the decoded, source-specific representation.

Examples:

```text
ImageData
ModelData
FloorData
RegionData
```

### Store

A Store looks up native assets, calls their Decoder, and provides decoded
Data. Stores can cache Data by source ID. World Loaders consume Data to
construct world objects.

---

## 3. Graphics Layer

`src/graphics/` is the translation boundary.

It is intentionally allowed to know both:

```text
assets
render
```

Example:

```text
ImageData
   |
   v
TextureBuilder
   |
   v
TextureResource
```

If replacing RuneScape with a completely different source format would require
changing something, that thing generally belongs in `assets` or `graphics`,
not `render`.

---

## 4. Builders

A Builder converts representations.

Example:

```text
TextureBuilder

ImageData
    |
    v
TextureBuilder::build()
    |
    v
TextureResource
```

Builders:

- know the source representation
- know the destination representation
- perform conversion
- do not own runtime resource lifetime
- do not normally return handles

A Builder answers:

> "How do I turn this source data into generic render data?"

---

## 5. Runtime Resources

Generic rendering resources live in:

```text
src/render/
```

Examples:

```text
TextureResource
TextureHandle
TextureManager
TextureSampler

Model
RenderMesh
RenderMaterial
RenderObject
```

These types should make sense even if Eldoria stopped using RuneScape assets.

---

## 6. Resource Ownership

Runtime Managers own runtime Resources.

Example:

```text
TextureManager
    owns
TextureResource
```

Other systems should not store raw pointers into asset Store caches.

Instead they use Handles.

---

## 7. Handles

A Handle is a lightweight identity for a Manager-owned Resource.

Example:

```cpp
struct TextureHandle
{
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    bool operator==(const TextureHandle&) const = default;
};
```

A Handle:

- owns nothing
- does not keep the Resource alive
- does not contain pixel/model data
- identifies a Resource owned by a Manager

Conceptually:

```text
TextureHandle
     |
     v
TextureManager
     |
     v
TextureResource
```

The generation protects against stale handles after a slot is destroyed and
reused.

```text
slot 3, generation 1
        |
        v
Handle {3,1}

destroy resource

slot 3, generation 2
        |
        v

Handle {3,1} is now invalid
```

Render objects share immutable models. See [Model pipeline](#15-model-pipeline).

---

## 8. Managers

A Manager owns generic runtime resources.

Example API:

```cpp
TextureHandle create(TextureResource resource);

const TextureResource& get(
    TextureHandle handle) const;

bool isValid(
    TextureHandle handle) const;

void destroy(
    TextureHandle handle);
```

Responsibilities:

```text
Resource creation
Resource ownership
Resource lookup
Handle validation
Resource destruction
Lifetime management
```

A generic Manager must not know source IDs.

Bad:

```cpp
textureManager.getRuneScapeTexture(17);
```

Good:

```cpp
textureSystem.get(17);
```

---

## 9. Graphics Systems

A graphics System coordinates a complete source-to-runtime workflow.

Current example:

```text
graphics::TextureSystem
```

It connects:

```text
TextureStore
TextureBuilder
TextureManager
```

and remembers:

```text
source texture ID -> TextureHandle
```

Workflow:

```text
TextureSystem::get(17)
        |
        +-- cached valid handle?
        |       |
        |       +-- yes -> return it
        |
        +-- no
             |
             v
       TextureStore.get(17)
             |
             v
          ImageData
             |
             v
       TextureBuilder.build()
             |
             v
       TextureResource
             |
             v
       TextureManager.create()
             |
             v
        TextureHandle
             |
             v
       cache 17 -> handle
             |
             v
           return
```

Ownership:

```text
TextureSystem
|-- references TextureStore
|-- references TextureManager
|-- owns TextureBuilder
`-- owns source-ID -> TextureHandle mapping
```

The System coordinates the workflow.

It does not need to own the lifetime of every dependency it uses.

---

## 10. Complete Texture Pipeline

```text
SOURCE
RuneScape texture ID
        |
        v
TextureStore
        |
        v
ImageData

GRAPHICS
        |
        v
TextureBuilder
        |
        v
TextureResource
        |
        v
TextureSystem coordinates creation

RUNTIME
        |
        v
TextureManager
        |
        v
TextureHandle
```

For terrain:

```text
FloorData.textureId
        |
        v
TerrainBuilder
        |
        v
TextureSystem.get(id)
        |
        v
TextureHandle
        |
        v
RenderMaterial.texture
```

For rendering:

```text
RenderMaterial
        |
        v
TextureHandle
        |
        v
OpenGLRenderer
        |
        v
TextureManager.get(handle)
        |
        v
TextureResource
        |
        v
OpenGL texture
```

The renderer never needs `ImageData`.

The material never points into `TextureStore` storage.

The terrain builder never owns texture pixels.

---

## 11. RenderMaterial

A RenderMaterial describes how geometry should be rendered.

Conceptually:

```cpp
struct RenderMaterial
{
    Vec4 baseColor;

    std::optional<TextureHandle> texture;

    TextureSampler sampler;

    AlphaMode alphaMode;
    bool doubleSided;
};
```

Separation:

```text
TextureHandle
    which texture

TextureSampler
    how the texture is sampled
```

The same texture Resource may therefore be used with different sampler state.

---

## 12. TextureResource

`TextureResource` contains generic runtime texture data.

Example:

```cpp
struct TextureResource
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    std::vector<std::uint8_t> rgba;
};
```

It should not contain:

```text
ImageData
RuneScape texture IDs
Cache references
TextureStore references
OpenGL GLuint objects
```

---

## 13. Model

A `render::Model` holds reusable meshes, material sections and local bounds.
`Model::create` checks the geometry and calculates bounds before publishing an
immutable shared model.

## 14. RenderObject

Each `RenderObject` holds a `std::shared_ptr<const render::Model>` and its own
transform and visibility. Two trees can share one model while keeping their
positions independent.

## 15. Model pipeline

```text
ModelStore -> ModelData -> ModelBuilder -> ModelLibrary
                                               |
                                               v
                              shared_ptr<const render::Model> -> RenderObject
```

The store owns native model IDs and decodes their payloads into `ModelData`.
The builder converts decoded geometry and materials into render data. The
library weakly caches published models by ID and builds independent models
for modified source data. OpenGL tracks uploads
with weak references and releases them after the last CPU owner goes away.
[Runtime rendering](../src/render/README.md)

`ModelEncoder` takes `ModelData` in native coordinates and produces an
uncompressed model payload for `ModelDecoder`. The cache index supplies the
model ID. Cache storage owns compression and publication. A publication path
that needs to preserve an untouched file byte for byte must keep its original
payload.

The codec supports delta-coded vertices and face indices, face colours and
render flags, texture mapping triangles, priorities, alpha, and both skin
tables. The encoder writes a deterministic layout, omitting sections for
default values and using a global priority when every face shares a value
below 255. The skin tables require a group for every vertex or face when
present. A textured face shares one native word between its colour and texture
ID and references a mapping through a six-bit index. Counts and delta stream
lengths must fit the footer, indices must refer to existing entries, and
coordinates must be expressible as a sequence of native integer deltas.

## 16. Client / Application Boundary

The client composes the application. It uses `Assets` to connect native
cache access, shared archives, and Stores, then connects those Stores to
world and graphics consumers.

The client should not manually execute every stage of a resource pipeline.

For example, the client may wire textures like this:

```cpp
eld::asset::Assets assets;

eld::render::TextureManager textureManager;

eld::graphics::TextureSystem textureSystem(
    assets.textures,
    textureManager
);
```

But it should use higher-level graphics operations:

```cpp
const auto terrainModel =
    terrainBuilder.build(
        terrain,
        assets.floors,
        textureSystem
    );
```

The TerrainBuilder internally asks TextureSystem for textures.

The client should NOT manually do this for each texture:

```text
TextureStore
    |
    v
TextureBuilder
    |
    v
TextureManager
```

The rule is:

> The application wires the architecture together, but calls the highest
> useful graphics-level API.

The source-to-resource plumbing stays behind Systems and Builders.

Rendering then remains similarly simple:

```cpp
renderer.uploadModel(terrainModel);
```

The renderer resolves TextureHandles through TextureManager.

---

## 17. Ownership Summary

```text
Asset Store
    owns/caches source Data

Builder
    converts representations
    owns no runtime resource lifetime

Graphics System
    coordinates source -> runtime workflow
    may own source-ID -> Handle mappings

Runtime Manager
    owns Resources

Handle
    owns nothing
    identifies a Manager-owned Resource

RenderMaterial
    owns rendering settings and Handles
    does not own texture pixels

Model
    owns reusable generic mesh/material data

RenderObject
    represents an instance + Transform
```

---

## 18. Stable Dependency Rules

### Rule 1

Assets must not depend on rendering.

Bad:

```text
TextureStore -> TextureHandle
```

### Rule 2

Runtime rendering must not depend on source asset representations.

Bad:

```text
RenderMaterial -> ImageData*
```

Good:

```text
RenderMaterial -> TextureHandle
```

### Rule 3

Graphics may depend on both assets and render.

```text
ImageData
    |
    v
TextureBuilder
    |
    v
TextureResource
```

### Rule 4

Managers own Resources.

Builders do not manage runtime lifetime.

### Rule 5

Source IDs do not belong in generic Managers.

```text
TextureSystem knows RuneScape ID 17
TextureManager does not
```

### Rule 6

Handles contain generic runtime identity, not source IDs.

### Rule 7

The client wires dependencies but should call high-level APIs rather than
manually reproducing pipeline internals.

---

## 19. Naming

Use these meanings consistently:

```text
Data
    decoded/source-specific representation

Store
    looks up and caches decoded native Data

Loader
    constructs world objects from Data

Builder
    converts representations

Resource
    generic runtime-owned data

Manager
    owns Resources and controls lifetime

Handle
    identity for a Manager-owned Resource

System
    coordinates a larger workflow
```

Avoid introducing concepts such as:

```text
Resolver
Registry
Catalog
Provider
```

unless they have a genuinely distinct responsibility not already represented
by these concepts.

---

## 20. Core Pattern

The architecture can be summarized as:

```text
SOURCE DATA
     |
     v
  BUILDER
     |
     v
GENERIC RESOURCE
     |
     v
  MANAGER
     |
     v
   HANDLE
```

When source IDs need to be mapped into that pipeline:

```text
source ID
    |
    v
SYSTEM
 |-- Store
 |-- Builder
 `-- Manager
    |
    v
 Handle
```

And application code should generally see:

```text
Client
   |
   v
high-level graphics operation
   |
   v
shared_ptr<const Model>
   |
   v
Renderer
```

That is the pattern to preserve as Eldoria's rendering architecture grows.
