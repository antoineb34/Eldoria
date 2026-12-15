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
ModelStore -> NativeModel -> ModelBuilder -> ModelLibrary
                                               |
                                               v
                              shared_ptr<const render::Model> -> RenderObject
```

`ModelBuilder` uses `TextureLibrary` for native face textures.
`Model::create` validates mesh indices and material sections, calculates
local bounds, and publishes a shared immutable model. `ModelStore::data(id)`
resolves the native ID to identity-free `NativeModel`. A synchronized weak cache
lets concurrent lookups in one `ModelLibrary` share a live model. The library
rebuilds an expired model and publishes independent uncached models for
transient inputs. Each `RenderObject` retains its model and owns its transform
and visibility.

`ModelEncoder` takes `NativeModel` in native coordinates and produces an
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
