# ElForge Live Studio

Live Studio observes unpublished work while the Cache Explorer remains
available on F8. Each view owns its navigation state. Following a source
can change the displayed draft, but navigation, preview and capture never
edit or publish that draft.

## Launch

Build Forge and ElForge from the same checkout. Start the [Forge service](forge-live.md)
and pass its socket to Studio.

```sh
elforge --cache /path/to/cache --project content \
  --live-socket /path/to/forge.sock --output /path/to/captures
```

Use `--live` to select the same default or `ELDORIA_FORGE_SOCKET` endpoint
as the CLI. Studio uses Forge's socket client directly and decodes preview
attachments in memory. Its read-only requests carry no authoring token.
The service owns session and operation state.

Local observation remains available without the service. Each file source
has a display name. Repeat either option for up to eight sources.

```sh
elforge --cache /path/to/cache --project content \
  --watch-checkpoint "World Builder" /path/to/world.checkpoint.json \
  --watch-recipe "Architecture Builder" /path/to/house.recipe.json \
  --watch-recipe "Nature Builder" /path/to/foliage.recipe.json
```

`--observe FILE` and the existing environment variables still select the
legacy checkpoint source. A checkpoint must match the selected cache,
workspace and, for a plan checkpoint, project. Recipe sources use regular
Forge recipe files, including explicitly named imports. Choose trusted,
local recipes and replace their files atomically after each valid command
or batch. The recipe adapter replays a complete recipe using existing
Forge sessions without committing it.

## Controls

- Select an agent or file source on the left. **Follow source** changes the
  main pane to the selected source. Turn it off and use **Inspect selected
  source** to change the pane explicitly.
- Choose **Single**, **Side by side**, **World + assets** or **Grid**. The
  world layout gives the world pane most of the space. Secondary panes can
  be pinned to a chosen source. At most four panes
  render. Closing Studio or changing the layout drops queued preview work
  for hidden panes.
- Drag to orbit, middle-drag to pan and use the wheel to zoom. Hover a
  view and use WASD plus Q/E for free navigation. The camera menu contains
  the movement speed, directional views, focus, reset and up to eight
  bookmarks per pane for the current Studio session. Double-click a
  model or world preview to focus the hit geometry.
- The region overview shows the loaded region grid, camera and working
  area when available. Follow camera uses the working area or checkpoint
  preset. Moving manually turns it off for that pane.
- Local model views support editable and compiled previews, triangle
  wireframe, vertices, normals and mesh statistics. Wireframe and normals
  show a bounded overlay of the render geometry. Animated model recipes
  play the first authored clip with the shared Graphics playback pipeline.
  The timeline supports play/pause, looping, speed and frame scrubbing.
  Frame-set recipes expose native slots and per-frame transforms.
- Local image views support original, draft, side by side, difference,
  palette, tiling, sprite sheets and individual sprite frames. Double-click
  to reset zoom and pan. The alpha checkerboard is visible behind transparent
  pixels. **Surface** displays the draft on a textured plane.
- **References** opens trusted PNG and JPEG files from the project or
  documentation. Reference zoom and pan are independent of the scene.
  **Save preview** writes the visible preview as a PNG. Scene captures also
  include a metadata sidecar for Forge `compare-images aligned`. Bookmarks let
  you return to the same camera for a second capture. The comparison command
  verifies settings and image fingerprints before computing differences.
  Use the qualitative view for arbitrary reference images.

## Observation contract and limits

Forge status supplies agent identity, connection state, active draft, draft
and preview revisions, target details and working areas. Studio displays execution
only for operations the service reports as running. Recent activity shows
observed draft changes and supplied errors. File activity records receipt and
local preparation time. Service timestamps and durations are displayed only
when supplied, and opened Studio captures are local output.

In socket mode the service sends rendered captures. The current contract
supports world and model cameras, editable or compiled model captures and
draft image pixels. The richer local-recipe inspection modes use source
data that is unavailable in a color capture. For socket definition and
frame-set drafts, Studio shows definition fields and native frame IDs. Remote animation
timelines, sprite frame selection, palette and original/difference image
modes require additional read-only service data. Studio owns the
UI so those capabilities can share the existing controls when the data
is available.

Studio retains the last good result across source outages, invalid drafts
and failed captures. Each pane can have one preview running and one
replaceable pending request. Inactive panes do not request captures. CPU
preparation, software captures, service commands and reference decoding run
off the UI thread. SDL textures are uploaded on the UI thread. Camera
previews use a bounded resolution and service requests are rate limited.
No cache publication or ownership transfer is available in Studio.

### Explorer NPC appearance gizmo

The Scale tool (R) in an editable Explorer NPC viewport uses the shared
model transform gesture for handle projection, picking, drag factors and
release/cancel behaviour. Its target is a revisioned definition draft, not
editable mesh geometry. Horizontal handles both control native opcode 97
(X/Z); the vertical handle controls opcode 98 (Y). The appearance builder
generates a transient model during a drag, and the inspector displays the
same provisional values. Release submits one shared definition transaction;
Escape, an invalidated selection, or a changed revision discards the
gesture. No native cache file or shared model geometry is written by this
operation.

Modeling retains its existing mesh/element move, rotate and scale tools.
World placement retains tile movement and quarter-turn rotation; native
placement records do not have an arbitrary per-instance scaling field.

For editable NPC inspector rows, clicking the label locates the original
opcode and opens Binary, while activating a value locates the opcode
without switching away from Inspector. A missing original opcode is an
explicit no-source-bytes state, not a selection of the previous field.

### Model viewport toolbar

Explorer, Modeling and animation previews share a single compact toolbar
above the render canvas. Transform controls are contextual: the NPC Scale
tool edits the definition draft, while model Move/Rotate/Scale use the
existing geometry gesture. Display and camera controls occur only once.
The width-limited row keeps excess actions (and Modeling's view presets,
background and preview-rotation speed) in an overflow menu. The toolbar
occupies layout space rather than overlaying the pickable render surface.
Animation playback/timeline controls and world placement tools remain in
their own workspaces. This is UI presentation only and changes no Forge
commands or revision semantics.
