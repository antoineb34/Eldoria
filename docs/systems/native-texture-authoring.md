# Native texture authoring

```text
PNG -> PngReader -> RgbaImage -> ImageCompiler -> NativeImage
    -> TextureStore.create/update -> ImageEncoder -> Cache

Cache -> TextureStore -> ImageDecoder -> NativeImage -> TextureBuilder
      -> shared_ptr<const render::Texture> -> TextureLibrary -> RenderMaterial -> Renderer
```

## PNG and compilation

`PngReader` accepts a path or a byte span. Pinned libspng normalizes grayscale,
grayscale with alpha, RGB, RGBA and indexed PNG into RGBA8, including PNG
transparency. Alpha samples are preserved at output precision. A 16-bit
source is reduced to RGBA8. The reader checks the header, chunk CRCs, pixel
stream and end chunk. Decoded output is limited to 256 MiB and input to
257 MiB.

`ImageCompiler` supports the default `PalettePolicy::Exact`. It accepts
matching, nonzero dimensions up to 65535 on each axis and checks that the
pixel count fits a native archive member with its two-byte pointer.
It uses a full-canvas, zero-offset, row-major frame and assigns opaque
palette entries in order of first appearance. Native index zero is
transparent and has no stored RGB. A fully transparent source pixel
therefore decodes as transparent black. Index zero is separate from
opaque black.

The native palette includes the transparent entry and can hold 254 opaque
RGB colors. Exact compilation rejects partial alpha and palette overflow.
Quantization and resizing are unavailable. The model authoring tools
retain their 64×64 or 128×128 texture constraint and can explicitly apply
a manifest-approved alpha cutout before invoking the same PNG pipeline.

## Native archive records

Config archive 6 stores a shared `index.dat` and one decimal-ID `.dat` member
per texture. Each data member starts with an unsigned 16-bit offset into
`index.dat` followed by palette indices. The metadata record contains
unsigned 16-bit canvas dimensions, an unsigned 8-bit palette count and
unsigned 24-bit RGB entries for indexes 1 onward. Each frame has unsigned
8-bit X/Y offsets, unsigned 16-bit width and height, and an order byte
of 0 for rows or 1 for columns. Frame count is implicit in the consumed
pixel stream. Frame bounds are relative to the canvas. Fixture textures
use one frame. The codec also preserves multiple native frames, as used
by indexed sprites.

`NativeImage` holds the canvas size, palette and ordered frames. Each frame
keeps its offsets, dimensions, packing order and index bytes.
`ImageEncoder::encode` produces the image data and its local index record.
Its standalone data member points to byte zero, allowing direct
`ImageDecoder` readback. TextureStore sets the pointer when composing the
shared index. Round trips across the 33 fixture caches preserve all 2,161
pixel streams and metadata records byte for byte after accounting for the
relocated pointer.

## Publication

```sh
tools/asset_pipeline/build_bridge.sh build /tmp/eldoria-cache-bridge
/tmp/eldoria-cache-bridge texture-create CACHE_COPY image.png
/tmp/eldoria-cache-bridge texture-update CACHE_COPY TEXTURE_ID replacement.png
```

The bridge requires a disposable copy marked by `.asset-pipeline-copy`.
Use the ID printed by `texture-create` for a texture reference. Native
texture lookup uses unsigned 16-bit IDs. A floor definition has an
unsigned 8-bit texture reference, so authoring a floor requires a texture
ID at most 255. Model mappings impose their own format limits.

`TextureStore::create` appends after the greatest existing native ID.
`update` keeps the ID and replaces the affected data member. Metadata is
appended to the shared index when it changes, or reused on a pixel-only
update. Each metadata start must fit the unsigned 16-bit offset. Archive
member limits and addressable metadata capacity can be reached before
the texture ID space is exhausted.

The Store parses its candidate archive and decodes the authored image
before publishing. It publishes through Cache and cold-reads the saved
archive and authored image before refreshing its in-memory view. Unchanged
members retain their IDs, order, hashes and stored bytes. Replacement
compression follows the original member and new textures follow the last
native texture's member compression. The archive and cache wrappers keep
their original compression modes.

Storage uses append-before-publish replacement of one logical cache file.
Callers serialize writes across Stores and processes. Texture, floor and
terrain publication are separate operations. Stage related edits together
on a disposable cache or in a higher-level workspace. Storage provides
neither cross-file rollback nor crash durability at the fsync level.

## Runtime ownership

TextureBuilder expands the first native frame for a texture and can
expand an explicit frame for sprite callers. It preserves palette RGB,
canvas dimensions, frame offsets and index-zero transparency. RGBA pixels
are immutable once published. TextureLibrary shares one live runtime
object for a source image and drops its weak entry on rebuild. Existing
materials retain their current immutable texture when a Store publishes
a replacement. Newly built materials can resolve the replacement through
the same library. The renderer uses material-owned textures and weak
GPU-upload tracking. Cleanup runs after final CPU ownership ends.

The World 005 publication witness is reproducible with
[the qualification script](../../tools/review/consolidation/native_texture_render.py).
It takes a pre-change client, a topic client, a cache bridge, the World
005 cache and a fresh output directory. It checks readback, rejected-input
preservation, cold terrain rendering and the updated texture at the same
camera angles.
