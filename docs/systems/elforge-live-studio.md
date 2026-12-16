# ElForge Live Studio

Live Studio observes unpublished work while the Cache Explorer remains
available on F8. Each view owns its navigation state. Following a source
can change the displayed draft, but navigation, preview and capture never
edit or publish that draft.

## Launch

Use the Forge client built from the live service topic, and the socket
chosen by the service operator.

```sh
elforge --cache /path/to/cache --live-socket /path/to/forge.sock \
  --live-forge /path/to/socket-enabled/forge --output /path/to/captures
```

The socket client must support the `status`, `capture` and `pick` commands
under `forge live --socket PATH`. Studio calls these existing
commands with explicit arguments and removes the authoring session token
from the child environment. It neither joins an authoring session nor
needs a token. The service owns all session and operation state.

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

Forge status supplies agent identity, connection state, draft and preview
revisions, target details and working areas. Studio displays execution
only for operations the service reports as running. Recent activity shows
observed draft changes and supplied errors. File activity records receipt and
local preparation time. Service timestamps and durations are displayed only
when supplied, and opened Studio captures are local output.

In socket mode the service sends rendered captures. The current contract
supports world and model cameras, editable or compiled model captures and
draft image pixels. The richer local-recipe inspection modes use source
data that is unavailable in a color capture. For socket definition and
frame-set drafts, Studio shows the target summary. Remote animation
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

## Topic integration

The live service topic and the Studio topic are independently buildable.
Keep the service and command contract from `feature/forge-live-socket`
and the ElForge entry point, CLI options, and workspace from
`feature/elforge-live-studio` when reconciling their application files.
The service topic has its own early single-world observation panel. The
Studio workspace covers that entry point while retaining checkpoint use.
A combined build may switch the Studio adapter to the service-owned
`LiveConnection` client without changing pane behavior or authoring ownership.
