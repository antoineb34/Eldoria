# Eldoria Asset-to-Rendering Architecture

[Graphics model, appearance and region architecture](systems/graphics-architecture.md).

Assets opens the native cache and connects its Stores. A Store locates a
native asset, decodes it and can cache the decoded Data by source ID. World
Loaders consume Data to construct world objects. Graphics Builders convert
asset data and world geometry into generic models and textures. Render
consumes those objects through the scene.

## Images and textures

```text
Cache Storage
  ↕ TextureStore / SpriteStore (including indexed title sprites)
  ↕ IndexedImageDecoder / IndexedImageEncoder
  ↕ IndexedImage
  ↕ ImageBuilder / ImageCompiler
  ↕ RgbaImage
  ↕ Forge image session
```

Assets owns the indexed records and cache identity. Graphics owns the mutable
`RgbaImage`, file readers, conversion, and renderer texture creation.
`TitleStore` supplies the encoded JPEG background for the Graphics JPEG
reader. Forge can preview and export that raster or use it as the source
of a new indexed image. Bitmap fonts keep their own glyph data and codec.
[Native image authoring](systems/native-image-authoring.md)

`TextureLibrary::get(id)` uses synchronized weak references so concurrent
lookups share the same live texture. It rebuilds after the last owner releases
a texture and picks up changes through the Store. `TextureLibrary::create(image)`
publishes an independent texture from Graphics pixels.

A `render::Material` owns its texture through a shared pointer. A null pointer
selects untextured rendering. Materials set their own `Sampler` and
can share the same pixels with independent filtering and addressing.
Software rendering and picking sample the material's texture directly.
OpenGL tracks CPU ownership weakly, uploads once per live shared texture,
and releases the GPU allocation on the next render after the last owner
releases it.

## Models

```text
Cache Storage ↔ ModelStore ↔ ModelDecoder / ModelEncoder ↔ assets::model::Model
              ↔ ModelDocumentBuilder / ModelCompiler ↔ graphics::ModelDocument
              ↔ Forge model session
```

GLB and OBJ import produces a generic `ModelDocument` for authoring.
The compiler validates a document against native format limits before an
explicit publication. Runtime rendering starts from the native representation.

```text
assets::model::Model -> ModelLibrary / ModelBuilder
                    -> shared_ptr<const render::Model> -> render::Object
                    -> render::Scene -> Renderer
```

`ModelBuilder` uses `TextureLibrary` for native face textures.
`render::Model::create` validates mesh indices and material sections, calculates
local bounds, and publishes a shared immutable model. `ModelStore::read(id)`
resolves the native ID to a shared immutable `assets::model::Model`. A synchronized weak cache
lets concurrent lookups in one `ModelLibrary` share a live model. The library
rebuilds after source identity changes or the last owner releases a model, and publishes independent uncached models for
transient inputs. Each `render::Object` retains its model and owns its transform
and visibility.

`ModelEncoder` takes `Model` in native coordinates and produces an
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

[Model authoring](systems/native-model-authoring.md) uses the editable Graphics
document, the same native codec, and explicit isolated cache publication.

## Forge and publication

```text
src/apps/elforge and src/apps/editor/forge/cli -> src/apps/editor/forge/{command,session,image,model,definition,animation,world,publication,inspection,capture}
                               -> Assets / Graphics / World / Render
```

The shared Forge library owns typed commands, JSON replay, target validation,
selections, stable geometry IDs, and undo and redo. Sessions check the command
domain before changing the draft. Preview is read-only.
The headless entry point is `build/bin/forge CACHE ACTION RECIPE`, with
action-specific arguments in the authoring guides.
[Images](systems/forge-images.md) · [Models](systems/native-model-authoring.md#forge-model-sessions) ·
[Definitions](systems/native-definitions.md) · [Frames](systems/animation-loading.md) ·
[Regions](systems/native-region-authoring.md)

Indexed image publication conditionally replaces one archive after candidate
validation and verifies its readback. Cooperating live clients can request
reload and rebuild their render materials. Previously published objects
keep the immutable image or model they already own.

ModelStore manages native model version, CRC, trailer, and flags. Storage
privately prepares and verifies the marked cache directory, exchanges it,
and verifies the published copy. Native frame sets and region batches share
this staged publication operation. A failed readback triggers rollback.
This path requires an idle, isolated cache on a supported local Linux
filesystem. It offers no live multi-record or crash-durable transaction.
[Storage](../src/storage/README.md)

`forge catalogue` describes the versioned recipe operations and the public
CLI actions. Forge publication resolves named dependencies in one Storage
candidate. ElForge and the headless inspection tool evaluate self-contained
plan checkpoints against the independently verified candidate. A caller
can require the observed candidate fingerprint at publication. The working
cache, project manifests and workspace adoption have distinct ownership
and publication boundaries.
[Tool guide](../tools/AGENTS.md) · [Publication](systems/forge-publication.md) ·
[Observation](systems/ai-worldbuilding-tools.md)

## Regions

```text
RegionStore -> assets::region::Region -> RegionLoader -> world::Region -> RegionBuilder -> render objects
```

ElClient and ElForge load decoded regions through `world::RegionLoader`.
`graphics::RegionBuilder` builds terrain and locations from those world
regions and supplies `render::Object`s for the application's `render::Scene`.
Native placement ordinals and terrain source planes remain available for
picking. World Forge checks newly introduced floor and location references and
compares the exact Store-owned definition table bytes during staged preflight.
[World region ownership](../src/world/README.md)

## Definitions and animation

Native IDs belong to the twelve indexed definition Stores. Their immutable
shared snapshots survive edits and refreshes, and unchanged records retain
their identity. Widget uses its separate wire format and Store.
[Native definitions](systems/native-definitions.md)

```text
SequenceStore → SequenceDefinition ─┐
                                     ├→ AnimationBuilder / AnimationLibrary → Animation
FrameStore → FrameSet / Skeleton ────┘
```

Graphics resolves primary and secondary frame references and native timing.
Native fixed-point playback continues on the CPU. Generic document clips
use immutable render::Model geometry with an independent pose per render::Object.
The renderer, software fallback, and picking consume those poses.
Combined frame-and-sequence publication and broader native-to-GPU parity
remain follow-up work. [Animation ownership](systems/animation-loading.md)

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
