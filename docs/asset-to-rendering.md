# Eldoria Asset-to-Rendering Architecture

Assets opens the native cache and connects its Stores. A Store locates a
native asset, decodes it and can cache the decoded Data by source ID. World
Loaders consume Data to construct world objects. Graphics Builders convert
asset data and world geometry into generic models and textures. Render
consumes those objects through the scene.

## Images and textures

```text
PNG or JPEG -> Graphics reader -> RgbaImage -> ImageCompiler -> IndexedImage
            -> IndexedImageEncoder / TextureStore or SpriteStore -> Cache

Cache -> TextureStore or SpriteStore -> IndexedImage or SpriteGroup
      -> ImageBuilder / SpriteBuilder -> RgbaImage
      -> TextureBuilder -> shared_ptr<const render::Texture> -> TextureLibrary
      -> RenderMaterial -> Renderer
```

Assets owns the indexed records and cache identity. Graphics owns the mutable
`RgbaImage`, file readers, conversion, and texture publication. The title
background stays an encoded JPEG until the Graphics reader opens it. Sprites
share the indexed codec, while bitmap fonts keep their glyph data and codec.
[Native image authoring](systems/native-image-authoring.md)

`TextureLibrary::get(id)` uses synchronized weak references so concurrent
lookups share the same live texture. It rebuilds after the last owner releases
a texture and picks up changes through the Store. `TextureLibrary::create(image)`
publishes an independent texture from Graphics pixels.

A `RenderMaterial` owns its texture through a shared pointer. A null pointer
selects untextured rendering. Materials set their own `Sampler` and
can share the same pixels with independent filtering and addressing.
Software rendering and picking sample the material's texture directly.
OpenGL tracks CPU ownership weakly, uploads once per live shared texture,
and releases the GPU allocation on the next render after the last owner
releases it.

## Models

```text
GLB → GltfReader → GltfDocument → ModelCompiler → NativeModel
                                                     ↕
                                            ModelStore ↔ Cache
                                                     ↓
                        ModelBuilder → shared const Model → RenderObject
```

`ModelStore::get(id)` decodes native model contents by `ModelId`. The store
encodes and validates models before staged creation or replacement.
`NativeModel` carries structured geometry and native attributes.

`ModelBuilder::build` resolves materials through `TextureLibrary` and
publishes validated immutable render geometry with bounds. A synchronized
weak cache lets concurrent lookups in one `ModelLibrary` share a live model.
The library rebuilds an expired model and builds independent transient models
for animation and composition. Each `RenderObject` retains its model and owns
its transform and visibility. [Native model authoring](systems/native-model-authoring.md)

## Regions

```text
RegionStore -> RegionData -> RegionLoader -> world::Region -> RegionBuilder -> RenderObjects
```

ElClient and ElForge load decoded regions through `world::RegionLoader`.
`graphics::RegionBuilder` builds terrain and locations from those world
regions and supplies `RenderObject`s for the application's `RenderScene`.
Native placement ordinals and terrain source planes remain available for
picking. [World region ownership](../src/world/README.md)

## Floor definitions

```text
FloorStore <-> FloorEncoder/FloorDecoder <-> native definition archive
```

Definition table positions supply floor IDs. `FloorStore` uses
`DefinitionIndex` for reads, appends new IDs, and retains IDs on update.
`ArchiveWriter` preserves untouched records and members. The Store decodes
the candidate before publication and cold-reads the published definition.
The authoring bridge checks texture references against `TextureStore`.
[Floor authoring](systems/floor-authoring.md)

## Application wiring

```cpp
eld::asset::Assets assets(cachePath);
eld::graphics::TextureLibrary textures(assets.textures);
eld::graphics::ModelLibrary models(assets.models, textures);
eld::graphics::RegionBuilder regions(assets.floors, assets.models, textures, models);
```

Both renderers read models from scene objects and textures from materials.
The application owns its scene and selects the renderer, camera, and output
surface. [Runtime rendering](../src/render/README.md)
