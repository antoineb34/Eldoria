# ElForge Live Studio

Use ElForge as the host when you want to watch Codex, inspect a document
and take over an edit in the same viewport. Use a remote connection to
monitor a [Forge service](forge-live.md) that already owns the workspace.
You can also preview local checkpoints and recipes offline.

Open **Cache profile** to [inspect another folder or verify the source](cache-profiles.md)
without switching projects.

See [specialist tools](elforge-specialists.md) for native fields, raw
files, widgets, fonts, MIDI, aliases and playtest limitations.
See [region editing](elforge-world-tools.md) for seam brushes, footprints,
placement groups and reservations. See [native animation tools](elforge-animation-tools.md) for frame sets,
sequence references and time-specific model captures.

## Host an editable workspace

Build Forge and ElForge from the same checkout. Choose a private state
directory outside the source cache. For a new workspace with Codex as the
world builder, run the following command.

```sh
elforge --cache /path/to/cache --project /path/to/project \
  --host-authoring /path/to/private-live-state --world-builder codex
```

In the agent terminal, point Forge at the host's socket. Join once and
retain the session token for reconnects. This example opens an unpublished
model draft and adds a cube.

```sh
export ELDORIA_FORGE_SOCKET=/path/to/private-live-state/forge.sock
export ELDORIA_FORGE_SESSION="$(forge live join codex --token-only)"
forge live open cabin new_model
forge live apply cabin 0 primitive kind=cube name=Cabin 'size=[96,64,80]'
```

The embedded editor has its own participant identity. Give each agent a
distinct name and token. `--world-builder` names the external agent allowed
to start a world. It defaults to `editor` for compatibility. When reopening a
journal, use its original source snapshot, project and world builder.
The default host socket is `STATE/forge.sock`. Pass `--live-socket PATH`
to override it and point the agent at that path.

### Follow, detach and take over

- Explorer follows the **Most recent agent** with an active draft by
  default. Pick a name in the selector to stay with that agent. Hover a
  name for activity and reported errors. With no active author, Explorer
  keeps a manual document or the browser available.
- Choose **Detach** to keep inspecting the document. Navigating elsewhere
  also detaches. Agent updates cannot switch you out of the document you
  chose. **Follow** or **F8** asks for a fresh snapshot before moving the
  viewport. For a world draft, the working tile selects the relevant
  region and plane when available.
- **Take over** transfers the displayed draft. **Take over region** applies
  to the selected active reservation. The host checks the displayed
  revision and authority generation before transferring control. If the
  draft changed, inspect the updated view and try again. A first manual
  edit that requires a transfer performs the handoff and edit together.
- To return control, choose **Hand off…** on a draft or region you
  control and select the recipient. The list includes known offline
  participants. Your document stays pinned and detached until you resume
  Follow. The recipient must check the current revision and generation
  before writing.
- A handoff advances the generation, preserves history and tells the
  previous controller to stop. Other drafts and unrelated reservations
  can continue. Shared documents still support collaboration. Following,
  detaching and taking over do not publish a cache.

See [Explorer documents](elforge-documents.md) for manual tools and
[Live Forge](forge-live.md) for agent commands and handoff semantics.

## Monitor an existing service

Start the external service first. Connect ElForge to the same cache,
project and socket.

```sh
elforge --cache /path/to/cache --project /path/to/project \
  --live-socket /path/to/forge.sock --output /path/to/captures
```

Use `--live` for the CLI default endpoint or `ELDORIA_FORGE_SOCKET`.
This connection issues read-only requests without an authoring token.
To edit and take over, use the hosted workflow above. Only one service
can own the same state directory at a time.

The monitor opens on the first active author unless you start browsing
in Explorer. Select an agent on the left to keep that source selected.
Use **Editor**, **F1** or **F8** to return to Explorer. **Watch** or **F8**
opens the monitor again. **Pause preview** holds the preview while
activity continues. Resuming requests a fresh snapshot.

## Preview local files

Local observation remains available without the service. Each file source
has a display name. Repeat either option for up to eight sources.

```sh
elforge --cache /path/to/cache --project content \
  --watch-checkpoint "World Builder" /path/to/world.checkpoint.json \
  --watch-recipe "Architecture Builder" /path/to/house.recipe.json \
  --watch-recipe "Nature Builder" /path/to/foliage.recipe.json
```

`--observe FILE` and `ELDORIA_FORGE_OBSERVE_CHECKPOINT` select the
legacy checkpoint source. A checkpoint must match the selected cache,
workspace and, for a plan checkpoint, project. Recipe sources use regular
Forge recipe files, including explicitly named imports. Choose trusted,
local recipes and replace their files atomically after each valid command
or batch. The recipe adapter replays a complete recipe using existing
Forge sessions without committing it.

Select a named file on the left to switch the single preview. **Editor**,
**F1** and **F8** return to Explorer. **Watch** or **F8** reopens the files.
If the same launch includes `--host-authoring`, use **Watch files** to
return to files from Explorer. **F8** in hosted Explorer resumes live
follow.

## Preview controls

- Drag to orbit, middle-drag to pan and use the wheel to zoom. Hover a
  view and use WASD plus Q/E for free navigation. The camera menu contains
  the movement speed, directional views, focus, reset and up to eight
  bookmarks for the current Studio session. Double-click a
  model or world preview to focus the hit geometry.
- The region overview shows the loaded region grid, camera and working
  area when available. Follow camera uses the working area or checkpoint
  preset. Moving manually turns it off.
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
  documentation. A reference replaces the preview until you close the
  reference view. Its zoom and pan are independent of the scene.
  **Save preview** writes the visible preview as a PNG. Scene captures also
  include a metadata sidecar for Forge `compare-images aligned`. Bookmarks let
  you return to the same camera for a second capture. The comparison command
  verifies settings and image fingerprints before computing differences.
  Use the qualitative view for arbitrary reference images.

## Observation contract and limits

The observer requests a workspace snapshot, then reads bounded event
ranges. A gap, reset event counter or lost connection triggers a fresh
snapshot. A reconnect respects a manual detach. A stale preview cannot
select a new document or grant authority.

Status supplies agent identity, connection state, active draft, owner,
generation, sharing and delivery state, draft and preview revisions,
target details and working area. The monitor shows running operations
and recent activity reported by the service. File activity records
receipt and local preparation time.

The remote monitor supports world and model cameras, editable or
compiled model captures, image pixels and appearance previews for NPCs,
locations and items. Definitions without a renderable appearance show
fields. Frame sets show native frame IDs. The local recipe tools also
have access to source data for animation timelines, sprite frames,
palette and original/difference image modes.

The preview worker can run one capture and keep one replaceable pending
request. It loads and decodes data off the UI thread. SDL textures upload
on the UI thread. A local file error or failed capture can leave the
previous successful preview visible with its revision. Changing source,
leaving the preview or losing the service connection clears the remote
preview. Saving a preview writes local files only.

### Explorer NPC appearance gizmo

The Scale tool (R) in an editable Explorer NPC viewport uses the shared
model transform gesture for handle projection, picking, drag factors and
release/cancel behaviour. It edits a revisioned definition draft. Both
horizontal handles control native opcode 97 (X/Z). The vertical handle
controls opcode 98 (Y). The appearance builder
generates a transient model during a drag, and the inspector displays the
same provisional values. Release submits one shared definition transaction.
Escape, an invalidated selection, or a changed revision discards the
gesture. No native cache file or shared model geometry is written by this
operation.

Modeling retains its existing mesh/element move, rotate and scale tools.
World placement retains tile movement and quarter-turn rotation. Native
placement records do not have an arbitrary per-instance scaling field.

For editable NPC inspector rows, clicking the label locates the original
opcode and opens Binary, while activating a value locates the opcode
without switching away from Inspector. A missing original opcode is an
explicit no-source-bytes state.

### Model viewport toolbar

Explorer, Modeling and animation previews share a single compact toolbar
above the render canvas. The NPC Scale tool edits the definition
draft, while model Move/Rotate/Scale use the
existing geometry gesture. Display and camera controls occur only once.
The width-limited row keeps excess actions (and Modeling's view presets,
background and preview-rotation speed) in an overflow menu. The toolbar
has its own space above the pickable render surface.
Animation playback/timeline controls and world placement tools remain in
their own workspaces. This is UI presentation only and changes no Forge
commands or revision semantics.
