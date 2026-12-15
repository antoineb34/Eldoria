# Eldoria Asset-to-Rendering Architecture

Assets opens the native cache and connects its Stores. A Store locates a
native asset, decodes it and can cache the decoded Data by source ID. World
Loaders consume Data to construct world objects. Graphics Builders convert
asset data and world geometry into generic models and textures. Render
consumes those objects through the scene.

## Textures

```text
TextureStore -> ImageData -> TextureBuilder -> TextureLibrary
                                                   |
                                                   v
                               shared_ptr<const render::Texture>
                                                   |
                                                   v
                                         RenderMaterial -> Renderer
```

`TextureStore` decodes native images. `TextureBuilder` packs their pixels as
RGBA8 and calls `render::Texture::create`. Publication checks the dimensions
and pixel count and returns an immutable texture containing width, height
and pixel bytes. TextureStore owns native lookup and TextureLibrary associates
native IDs with published textures. The OpenGL backend owns its GPU uploads.

`TextureLibrary::get(id)` shares one live texture per native ID in a library.
Concurrent lookups share the same object. The library's cache holds weak
references and rebuilds the texture when no owners remain.
`TextureLibrary::create(data)` builds a separate texture for transient image
data.

A `RenderMaterial` owns its texture through a shared pointer. A null pointer
selects untextured rendering. Each material sets its own `TextureSampler`
value, so materials can share pixels and use independent filtering and
addressing. Software rendering and picking sample the material's texture
directly. OpenGL uploads it by shared ownership identity and removes the GPU
object on the next render after the final CPU owner releases it.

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
