# Native image authoring

```text
PNG, JPEG or WebP -> Graphics reader -> RgbaImage -> optional Forge commands
            -> ImageCompiler -> IndexedImage
            -> IndexedImageEncoder / TextureStore or SpriteStore -> Cache

Cache -> TextureStore or SpriteStore -> IndexedImage or SpriteGroup
      -> ImageBuilder / SpriteBuilder -> RgbaImage
      -> TextureBuilder -> shared render::Texture -> TextureLibrary
```

Assets owns the indexed records, format codecs, and cache identity. Graphics
owns mutable RGBA8 pixels and the conversions. Render receives immutable
textures. [Image Forge](forge-images.md) provides draft editing and PNG export.
The client and inspector can also use Graphics pixels directly for
sprite compositing and UI previews.

## External images

`PngReader`, `JpegReader` and `WebpReader` accept a path or byte span and return
`eld::graphics::RgbaImage`. Pinned libspng normalizes grayscale, grayscale
with alpha, RGB, RGBA, and indexed PNG to RGBA8, including PNG transparency,
and validates chunk CRCs and the pixel stream. A 16-bit source is reduced
to RGBA8. The project's JPEG decoder reads the classic title raster and
ordinary JPEG sources into opaque RGBA8. `WebpReader` checks the RIFF
container and decodes lossy or lossless still images with libwebp. It preserves
straight alpha and rejects animated files. Each reader returns categorized
errors and limits decoded output to 256 MiB. `PngWriter` encodes deterministic
RGBA8 PNGs for interchange and previews.

Exact compilation assigns new opaque colors in order of first appearance.
New images default to one full-canvas, zero-offset, row-major frame. For edits
the compiler preserves the original canvas, offsets, order, and palette
where possible. When the palette is full, it can reuse an unneeded slot while
protecting the palette entries used by untouched frames. The palette carries
up to 254 opaque RGB colors. Index zero is transparent and has no stored
RGB. Opaque black is a separate palette entry. Exact compilation rejects
partial alpha, palette overflow, invalid dimensions, and nonzero hidden RGB
in a fully transparent pixel. An author can select
`TransparentRgbPolicy::Discard` to clear hidden RGB explicitly. Explicit
quantization ranks colours by frequency with first appearance as a tie break.
Excess colours map to the nearest palette entry by Euclidean RGB distance,
with lower indices winning ties. Compilation reports colour and transparency
changes. Model tooling retains its 64×64 or 128×128
texture constraint and reports its normalization of hidden RGB and any
manifest-approved alpha cutout before compilation.

## Cache records and categories

Config archive 6 contains textures. Config archives 1 and 4 contain title
and media sprite groups. Each indexed data member starts with a 16-bit
offset into `index.dat`. The shared metadata record begins with 16-bit
canvas dimensions, an 8-bit palette count, and 24-bit RGB entries for indices
1 onward. Each frame has unsigned 8-bit offsets, unsigned 16-bit dimensions,
and a byte for row order (0) or column order (1). The decoder computes frame
count from exact indexed-pixel consumption. Canvas and palette are shared
across the group. Frame IDs are positions in the ordered record.

`IndexedImage` stores the canvas, palette, transparent index, and native
frames with their dimensions, offsets, packing order, and index stream.
`IndexedImageEncoder` writes a standalone data and metadata pair with an
index pointer of zero. Its shared-index overload accepts the original
index bytes and optional previous image bytes, and returns the final image
payload and complete index. The encoder validates the previous record and
reuses its offset when the metadata matches exactly. The decoder and encoder
work on bytes and leave archive member resolution to the Stores.
`SpriteGroup` preserves the shared indexed record. Group names are hashed
in the archive and the Store resolves the member ordinal. Texture IDs
resolve decimal-named members in archive 6.

In the native title archive, `title.dat` is a JPEG background. `TitleStore`
exposes its encoded bytes to `JpegReader`. The logo, title box, title button,
and runes are indexed sprite groups handled by `SpriteStore`. The four
bitmap fonts use their own 256-glyph masks and metrics through
`BitmapFont`, `FontDecoder`, and `FontStore`.

## Publication

```sh
tools/asset_pipeline/build_bridge.sh build /tmp/eldoria-cache-bridge
/tmp/eldoria-cache-bridge texture-create CACHE_COPY image.png
/tmp/eldoria-cache-bridge texture-update CACHE_COPY TEXTURE_ID replacement.jpg
/tmp/eldoria-cache-bridge sprite-create CACHE_COPY media design.dat image.png
/tmp/eldoria-cache-bridge sprite-update CACHE_COPY title MEMBER_ID replacement.png
```

The bridge delegates image writes to Forge. It creates from one source image
or replaces the first frame of an existing indexed asset. Forge can also
publish a multi-frame `SpriteGroup`. The bridge returns the texture ID or
sprite archive member ID. Floor definitions have an 8-bit texture reference
and model mappings impose their own limits.

Texture creation allocates the next ID above the current maximum. Sprite
creation appends a new hashed archive member and rejects collisions. Update
retains the member identity. Changed metadata appends to `index.dat`, while
a pixel-only replacement can reuse the existing record. Native archive
sizes and the 16-bit metadata offset can exhaust available capacity before
the ID space.

Each Store resolves the native identity and calls the indexed codecs directly.
It asks `ArchiveWriter` to change the image member and replaces `index.dat`
only when the encoder returns different index bytes. The Store reads and
decodes the candidate before publishing through `Store::replace`. It validates
the owned readback file before refreshing its in-memory view. Existing members
retain their IDs, hashes, order, and stored bytes. Replacements and additions
preserve the existing compression policy. `ArchiveReader::wrapperCompression`
reports the enclosing cache wrapper independently of native Bzip2 inside the
archive.

Storage holds a shared OS advisory lock on the DAT file while copying a
reader's payload. Writers acquire the exclusive DAT lock across DAT and IDX
publication. Image writers check the original archive entry before replacing it
and reject stale drafts that would overwrite a newer image. Decoding happens
after the payload is owned. This coordinates cooperating tools and
applications on a local Linux filesystem. Image writes can target the cache
in use. Staging remains available for related edits. Cross-file transactions,
crash recovery, and non-cooperating external writers remain outside Storage.

## Runtime ownership

`ImageBuilder` expands an indexed frame into a Graphics image with explicit
frame or full-canvas bounds. `SpriteBuilder` selects a group frame through the same builder.
`TextureBuilder` validates the RGBA byte count by publishing an immutable
`render::Texture`. TextureLibrary synchronizes weak runtime references and
rebuilds after expiration. Existing materials retain their texture after a
Store publishes a replacement. New materials resolve the updated texture
through the same library. The renderer reads material-owned textures,
tracks GPU uploads weakly, and releases the allocation on cleanup after the
final CPU owner expires.

The [World 005 qualification script](../../tools/review/consolidation/native_texture_render.py)
compares cache readback, rejected writes, fixed-camera frames, and cold
rendering of the authored and updated texture.
