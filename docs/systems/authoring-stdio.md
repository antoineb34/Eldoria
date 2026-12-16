# Offline ElClient authoring over stdio

`--authoring-stdio CAPTURE_DIR` drives the live F9 editor in an explicitly
offline ElClient. It uses the same world, clipping, scene publication, edit
history and native revision writer. Asset definitions still come from the
opened native cache. Use the existing [asset pipeline](../../tools/asset_pipeline/README.md)
to register approved assets before starting an authoring session. To add or
replace floor definitions in a staged cache, use the
[native floor authoring commands](floor-authoring.md).

## Launch on the World 005 fixture

Build ElClient and `eldoria_review_cache_bridge` using the
[development setup](../development-setup.md). In the checkout, set
`ELDORIA_REVIEW_FIXTURES` to the private fixture root and stage a fresh copy.

```bash
mkdir -p exports
run=$(python3 -B "$ELDORIA_REVIEW_FIXTURES/world005/joined-readback.py" prepare --output-dir "$PWD/exports")
mkdir "$run/captures"
SDL_VIDEODRIVER=offscreen EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 \
  build/bin/elclient --offline --editor-workspace "$run/workspace" \
  --revision revision-000001 --authoring-stdio "$run/captures"
```

Supply a drawable GL surface. The software offscreen launch above is suitable
for a subprocess, and the same command without the environment options opens
a normal window on a desktop. Keep the workspace and captures in the disposable
run directory. Initialize a fresh copy when replaying a fixture from its
registered parent.

## Command contract

Send a positive decimal request ID followed by a command and a newline. Wait
for its `<id> ok` or `<id> error` reply before sending the next request.
stdout carries replies, and stderr carries diagnostics. Reply fields are
space-separated `key=value` tokens. Double-quoted values can contain spaces.
A backslash in a quoted value escapes the next character. Fields such as
`tile`, `placement` and `region` can repeat in a reply. Placement and group
IDs are decimal text. Keep placement IDs as text in clients that cannot
represent unsigned 64-bit integers exactly. Replies report the current edit
`generation`, which advances on successful edits and history steps.

| Command | Arguments and result |
| --- | --- |
| `status` | Mode, saved revision, actual player tile, movement state, view plane, available history and loaded region IDs. |
| `mode` | `edit\|play`. Uses the F9 transition. Edits and Save require Edit. Walk requires Play. |
| `reload-sprites` | Refresh the media archive, interface sprite uploads, and minimap. |
| `reload-texture` | `TEXTURE_ID`. Refresh the live cache texture and rebuild loaded-region materials. |
| `view` | `EFFECTIVE_PLANE` in Edit, as in the editor plane control. |
| `inspect tiles` | `X Y WIDTH HEIGHT SOURCE_PLANE` with width and height from 1 to 16. A tile record is `x,y,source,effective,underlay,overlay,shape,turn,settings,blocked,sw,se,ne,nw,moveN,moveE,moveS,moveW`. Corners are world elevations. Cardinal movement flags use effective collision. Unavailable source tiles are returned as `unloaded=x,y,source`. Placement records list anchors in the rectangle as `id,definition,shape,turn,x,y,source,group` with 0 for no group. |
| `inspect catalog` | `scenery\|floor "QUERY" [OFFSET]`. Case-insensitive search with up to 64 hits per page and a total count. Floor IDs are raw cache IDs. |
| `inspect group` | `GROUP_ID`. Returns name, source-layer pivot and member IDs. |
| `preview brush`, `apply brush` | `raise\|lower\|flatten\|smooth\|paint\|solid SOURCE_PLANE RADIUS X,Y [X,Y ...] [OPTIONS ...]`. Brush options include `strength=0..1`, `falloff=constant\|linear\|smooth`, `height_ticks=N` for flatten, `solid=0\|1`, and `underlay=ID overlay=ID shape=0..11 turn=0..3` for paint. Supply 1–128 world-space dabs over loaded terrain and radius 0.5–12. Zero clears a floor field. Preview reports affected regions, sample coordinates, findings and counts. Preview can report blocking findings without mutating. Apply rejects those findings. |
| `apply place` | `DEFINITION SHAPE TURN X Y SOURCE_PLANE`. Uses the F9 catalog and placement validation. |
| `apply transform` | `placement\|group ID X Y SOURCE_PLANE TURNS`. Moves the anchor or pivot and applies relative quarter turns from −3 through 3. |
| `apply group` | `X Y SOURCE_PLANE "NAME" PLACEMENT_ID PLACEMENT_ID [ ... ]`. The position sets the pivot. |
| `apply ungroup` | `GROUP_ID`. Keeps the placements. |
| `apply remove` | `placement\|group ID`. Removing a group also removes its placements. |
| `undo`, `redo` | Take one step through the shared terrain and scenery history. |
| `save` | Publish through the native revision writer and return the child revision name and cache path. The live session keeps its original cache and current in-memory edits. Restart with the returned `--revision` to read the saved result through the ordinary loader. |
| `camera pose` | `X Y Z HEADING PITCH` in absolute world tiles and degrees. Heading turns clockwise from north, and pitch is positive up. `camera follow` restores player tracking. The player still drives region streaming. |
| `capture` | `NAME` using letters, digits, underscores or hyphens. Writes a new `NAME.ppm` from the completed world framebuffer before HUD composition and omits editor overlays for that frame. Returns the path, dimensions, camera pose, view plane, preset and edit generation. Use the same drawable size and preset for visual comparisons. |
| `walk` | `X Y EFFECTIVE_PLANE`. Returns the ordinary offline path status and step count. Poll `status` to confirm actual arrival with `moving=0`. |
| `quit` | Exit the client. Closing stdin also exits after queued lines are processed. |

Append `if_generation=N` to an edit, undo, redo or save to reject stale
plans. In particular, carry the generation from a preview into its apply.
A line longer than 8192 bytes or an incomplete line at EOF terminates the
protocol.

Captures use a fixed Enhanced Classic water phase. Moving or animated actors
can still change between frames. The fixed camera does not move the player or
stream terrain around the camera.

## World 005 witness

The registered parent starts at `(5214,5174,0)`. These commands inspect the
source material, reject a solid brush on protected footing, paint one cell,
place the registered rock, group it with the existing tree and save one
child. The protected brush attempt returns an error and leaves generation 0.

```text
1 mode edit
2 inspect tiles 5184 5168 1 1 0
3 apply brush solid 0 0.5 5214.5,5174.5 solid=1 if_generation=0
4 preview brush paint 0 0.5 5184.5,5168.5 underlay=49
5 apply brush paint 0 0.5 5184.5,5168.5 underlay=49 if_generation=0
6 apply place 7253 10 0 5215 5177 0 if_generation=1
7 apply group 5215 5177 0 "Alderfall rock witness" 89404039233537 9223372036854775808
8 camera pose 5214.5 5164.5 11 0 -30
9 capture joined-edit
10 save
11 quit
```

The tree ID is specific to the prepared fixture. Inspect `5210 5163 1 1 0`
to discover it for a different parent. Verify the prepared World 005 child
with the fixture's independent readback, then cold-open it in ordinary
ElClient with `--offline --editor-workspace "$run/workspace" --revision
revision-000002`. The existing switchback runs from `(5214,5174,0)` to
`(5215,5180,0)`.

```bash
python3 -B "$ELDORIA_REVIEW_FIXTURES/world005/joined-readback.py" verify "$run" \
  --bridge "$PWD/build/bin/eldoria_review_cache_bridge"
```
