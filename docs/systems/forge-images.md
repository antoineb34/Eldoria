# Image Forge

ElForge and the headless `forge` tool both use `eld::forge::ImageSession`.
The library owns typed commands, selection masks, draft pixels, history,
previews, validation, and commit orchestration. The classic format remains in
Assets, conversion and raster I/O remain in Graphics, and Render receives
only completed immutable textures. ElClient and ElServer use the ordinary
cache and graphics libraries.

See [Model and pixel tools](elforge-model-and-pixel-tools.md) for direct
painting, sampling, frame selection and live conversion previews.

## Command recipes

Version 1 uses `format: "eldoria.forge"`, `version: 1`, one typed target,
and an ordered `commands` array. For example, save this as `wood.json`.

```json
{
  "commands": [
    {"save_as": "wood", "seed": [14, 9], "tolerance": 12, "type": "select_connected"},
    {"degrees": 18, "selection": "wood", "type": "hue_shift"},
    {"amount": -0.08, "selection": "wood", "type": "brightness"}
  ],
  "format": "eldoria.forge",
  "target": {"id": 42, "type": "texture"},
  "version": 1
}
```

Target objects have these forms.

| Type | Fields |
|---|---|
| `texture` | Native `id` |
| `sprite` | `archive` (`media` or `title`), archive `member`, `frame` (defaults to 0) |
| `title` | The fixed JPEG background member `title.dat` |
| `new` | `width`, `height`, optional RGBA `fill`, optional `destination` |
| `import` | PNG, JPEG or still WebP via `file` or staged `input`, optional `destination` |

Destinations are `{"type":"texture"}` or
`{"type":"sprite","archive":"media","name":"example.dat"}`. A relative import
file is resolved from the recipe's directory. Live imports use the staged
`input` form. The client reads up to 6 MiB and stores the image bytes with
a content ID, format, decoder version and options. Replay uses those bytes
even after the original file moves. A target must supply exactly one of
`file` and `input`. Command JSON accepts only known fields and values.
Recipes have no include or execution directive.
Use `CommandSequence::append` or the explicit `--append` CLI flag to combine
recipes for the same target. A combined recipe applies atomically to one draft
and writes only after a separate commit action. Canonical output sorts object
keys and preserves array order.

### Coordinates and selections

`[0,0]` is the upper-left pixel of the stored frame. X increases right and Y
increases down. A rectangle uses `[x,y,width,height]` with exclusive far edges.
Ellipse and polygon tests sample pixel centers. Polygon vertices use grid
coordinates and may lie on the far edges. Masks have row-major bits, with
`1` selected. Colour tolerance is the largest absolute difference among the
four RGBA channels. Connected selection uses four-way adjacency and compares
each candidate against the seed colour.

| Command | Fields |
|---|---|
| `select_all` | `save_as` |
| `select_rectangle`, `select_ellipse` | `save_as`, `bounds` |
| `select_polygon` | `save_as`, `points` |
| `select_colour` | `save_as`, `colour` |
| `select_range` | `save_as`, `colour`, `tolerance` |
| `select_connected` | `save_as`, `seed`, `tolerance` |
| `select_mask` | `save_as`, `width`, `height`, `bits` string |

Named selections persist through colour edits. Geometry changes clear them.
`all` is the built-in selection for the entire draft. Inspection reports
frame and canvas metadata, original palette indices, RGBA histogram,
transparency, named selection counts and bounds, and direct floor references
when that archive is available. Pixel sampling and connected selections
use the same draft data. Model and widget reference indexing remains future work.

### Operations

| Command | Fields |
|---|---|
| `fill` | `selection`, `colour` |
| `pencil` | `points`, `colour`, optional `radius` and `selection` |
| `erase` | `points`, optional `radius` and `selection` |
| `connected_fill` | `seed`, `colour`, optional `tolerance` and `selection` |
| `replace_colour` | `selection`, `from`, `to`, optional `tolerance` |
| `hue_shift` | `selection`, `degrees` |
| `saturation`, `brightness`, `contrast` | `selection`, `amount` in [-1, 1] |
| `crop` | `bounds` |
| `resize` | `width`, `height`, optional `filter` (`nearest` by default, or `bilinear`) |
| `rotate` | Signed clockwise `quarter_turns` |
| `flip_horizontal`, `flip_vertical` | None |
| `blit` | `origin`, `width`, `height`, row-major `pixels` array of RGBA tuples |
| `replace_image` | `width`, `height`, row-major `pixels` |
| `apply_mask` | `selection` |
| `duplicate_frame` | None. Appends the draft frame to the sprite group |
| `select_frame` | `frame`, zero-based. Supply `frame_count` for an appended frame of an existing native group |
| `reorder_frames` | `order`, a full permutation that preserves all published slots |

Colour arrays are four integers `[r,g,b,a]` in [0, 255]. Fill and colour
adjustments default to `all`. Blit applies source-over alpha compositing.
Bilinear resize interpolates premultiplied channels and can produce partial
alpha. The compiler requires an explicit alpha policy to publish those pixels.
Existing sprite frame addresses remain stable. Reordering is available while
a group is unpublished, when it cannot have cache references.

## Run and preview

```sh
build/bin/forge cache inspect wood.json
build/bin/forge cache sample wood.json 14 9
build/bin/forge cache preview wood.json tiled tiled.png
build/bin/forge cache preview wood.json enlarged enlarged.png --scale 8 --grid
build/bin/forge cache validate wood.json
build/bin/forge cache execute wood.json draft.png
build/bin/forge cache export wood.json canvas.png --canvas
build/bin/forge cache canonicalize wood.json canonical.json
```

Preview also accepts `original`, `modified`, `side-by-side`, `difference`,
`palette`, and `sheet`. It writes a deterministic PNG and emits JSON metadata.
Export uses stored frame bounds by default. `--canvas` includes native offsets.
Execute writes the draft PNG and leaves the source untouched. For a native
edit, use a live image draft and [commit it to the project](forge-project-releases.md).

Exact compilation is the default. `--quantize` enables deterministic palette
reduction, `--alpha-threshold N` selects binary alpha, and
`--discard-transparent-rgb` authorizes clearing hidden RGB. The CLI also
supports explicit `--resize-canvas`, `--row-major`, and `--column-major`.
Validation reports colour counts, maximum and mean RGB distance, transparency
changes, and layout changes. It compiles without writing.

ElForge's **Image Forge** panel opens selected assets or applies recipes, maps
human controls to typed commands, and provides undo, redo, rollback, preview,
PNG export, validation, and commit. A successful commit returns the changed
native identity and reload requirements. **Reload selected image** also works
after an external commit. An offline ElClient with authoring stdio can use
`reload-texture ID` to refresh the Store and rebuild loaded-region materials
without restarting. Use `reload-sprites` for the media archive and interface.
Previously retained models and textures remain valid.

A title JPEG can be inspected, previewed, exported to PNG, or used as the source
of a new indexed asset. Updating the encoded JPEG remains outside this version,
which has a JPEG reader and a PNG writer. Indexed title sprites can be edited
through the title sprite Store. Bitmap font editing is separate follow-up work.
