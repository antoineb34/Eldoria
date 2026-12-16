# ElClient world authoring

[Shared Forge world sessions and staged region publication](native-region-authoring.md).

ElClient opens the editor only in an explicit offline workspace. F9
switches between Edit and Play in the current follow camera. The published
revision is a 317 cache that the ordinary loaders can open.

## Run the review worlds

Build the `elclient` target. The authoring module uses OpenSSL Crypto for
cache fingerprints. Native revision durability uses Linux/POSIX file and
directory sync, directory rename, and advisory locks.

Run these commands from the editor worktree.

```sh
./tools/run-scenery-editor-demo.sh oakwatch
./tools/run-scenery-editor-demo.sh alderfall
./tools/run-scenery-editor-demo.sh alderfall --revision base
```

The launch script uses Assets' Oakwatch stage and World's published Alderfall
village. Override the client, source cache, or workspace with
`ELDORIA_EDITOR_CLIENT`, `ELDORIA_EDITOR_CACHE`, or
`ELDORIA_EDITOR_WORKSPACE`. Each workspace owns its own revisions. A launch
with no explicit revision opens `LATEST` when available. To recover an older
revision, launch with `--revision revision-NNNNNN`.

| Control | Action |
| --- | --- |
| F9 | Switch between Edit and Play |
| Left-click a model | Select the placement or its saved group |
| Shift-click | Add or remove a placement or group from the current selection |
| Alt-click | Select an individual group member |
| Ctrl+G / Ctrl+Shift+G | Group the selected placements or ungroup the current group |
| P | Pick a new tile-center pivot for the saved group |
| Drag the selected model, or G then click terrain | Move on the tile grid |
| Middle mouse, wheel | Orbit, zoom |
| [ and ] | Rotate one native quarter turn |
| Ctrl+D, Delete | Preview a duplicate, remove a placement |
| Search or select an asset | Preview and place an existing definition and shape |
| Esc | Dismiss the active move or placement preview |
| Ctrl+Z, Ctrl+Shift+Z | Undo, redo |
| Ctrl+S | Publish a verified cache revision |

For a saved group, use the group list to select all members, including ones
hidden behind a roof. Move, turn, duplicate, and delete act on the whole
active selection. Ungroup leaves its placements in the scene. An individual
member can be edited without moving the group pivot. Deleting members
removes their memberships and dissolves groups with fewer than two members.
Undo and redo restore both placements and group metadata in one history entry.

Group pivots use the center of an absolute terrain tile on a source layer.
Turns rotate each rectangular footprint's midpoint around the pivot in
native clockwise quarter turns, then recover the southwest anchor. Keep
each member's layer offset from the pivot when moving between source
layers. Loose multi-selections use the first selected tile as a temporary
pivot. A single object's rotation keeps its original native anchor.

The view-plane selector controls the effective plane drawn in the editor. The
source-layer selector is optional. Auto uses the exact source layer picked
from visible terrain. The colored footprint shows the native tile anchor and
coverage. Red tiles and edges are walking collision from the location.
Ground decoration and wall ornament shapes follow the runtime collision rules.
The original scene continues to draw while a translucent ghost previews a
candidate. Menus and text input have priority over world input.

## Terrain controls

The Terrain option appears in the same editor panel. Choose a brush and drag
on the world view. Release to apply the preview or press Esc to discard it.
The editor locks the source layer for
the stroke. View plane continues to show the effective movement plane. F9,
camera controls, Save, Undo and Redo work across both authoring tools.

| Brush | Effect |
| --- | --- |
| Raise / Lower | Change elevation using radius, strength and falloff |
| Flatten | Ease towards the southwest corner elevation captured when the stroke starts |
| Smooth | Blend towards the surrounding corner heights |
| Paint | Choose which native underlay, overlay, shape and turn fields to change |
| Collision | Set or clear the native solid flag |

The terrain preview marks changed corners in green or blue, shows changed
surface cells with material swatches, and draws steep tiles in amber.
Red marks blocked movement and rejected changes. The panel reports the
quantized elevation and validation message. The committed meshes remain
visible during the stroke. Material swatches preview colors. The native
shape, texture and lighting appear after commit.

## Ownership and data flow

- Graphics checkpoint `03cba74` supplies the shared scene ray, model-triangle
  picking, and batch triangle ranges. Terrain meshes keep source-plane
  metadata for the same terrain ray query. The Interface compositor from
  `ad4f226` maps SDL logical pixels into the exact drawable viewport used by
  the camera. ElClient routes authoring events and adapts results to overlays
  and its ImGui scenery panel. The picker and compositor dependencies can be
  reviewed without the gameplay or Woodcutting presentation integration.
- `world/WorldSession` owns durable IDs, changed native spawn records,
  and reversible commands. Base IDs include the source region and raw ordinal.
  The revision fingerprint binds these IDs to particular native data.
  New IDs use a separate numeric range, and a move carries its ID across a
  region seam. An app sees a picked region and ordinal, then asks the current
  authoring session for the placement ID. Runtime object identity and state
  continue to belong to Gameplay. The API has no UI or Graphics dependency.
- The approved coordinate guide applies throughout. X is east and Y is north
  on the half-open tile grid. The native source layer controls corner heights
  and the effective plane controls collision. LocationLoader resolves classic
  placement turns and model height. The viewport updates terrain picks at
  most once per frame during a drag and refreshes only its candidate models
  and marker meshes when the snapped placement changes.
- A command prepares affected regions from the former and proposed placement.
  Each target collision map includes native placements anchored in every
  region that can contribute to that map. Preview edges and tiles use
  `CollisionBuilder::visit`. Normal region loads use the same contribution
  rules as edit commits, so a seam footprint stays correct on cold reopen.
  The client prepares replacement scenery resources before publishing, keeps
  its existing terrain meshes, and refreshes batches only in anchor regions
  changed by the operation. Pathfinder queries current collision directly.
- `WorldRevisions` seals a workspace snapshot under an advisory writer
  lock. It stages independent cache copies, encodes edited location files,
  accepts dirty terrain payloads from World, and updates native version and
  CRC metadata. Reopening the stage compares edited placements and terrain
  bytes, untouched map payloads, and loaded collision maps.
  The published directory contains the playable cache, an identity sidecar,
  and the playtest spawn. Files are synced and `LATEST` changes atomically.
  Any older complete revision is still selectable after interruption.
  The sidecar is provisional. A stock loader uses the native cache without it.
- A single placement edit or a group plan uses the same authoring transaction.
  The plan holds all placement changes and group metadata changes. Validate
  memberships and the complete proposed collision maps before publication,
  including protected playtest spawns outside the loaded window. The preview
  draws the transformed members, footprints and pivot without publishing
  any of those region changes. Existing overlap is an advisory because
  native structures intentionally overlap. A footprint leaving the native
  map or blocking a protected tile rejects the whole operation.
- The optional `groups.txt` sidecar records named group identities, pivots,
  membership, and the next group ID. It is bound to the saved cache
  fingerprint and written within the same staged revision. The original
  placement sidecar and all native cache formats stay compatible with the
  accepted single-object build. Use the grouped editor to preserve group
  metadata when saving another revision. Reopening a revision that predates
  groups starts with an empty group list.
- `TerrainEditing` is the shared runtime-map contract. Graphics supplies the
  continuous world hit and native source layer from the existing terrain ray.
  The editor samples the pointer once per frame and interpolates dabs at fixed
  world distances. World owns brush evaluation, the native representation,
  quantization, seam and render dependencies, and support and collision
  validation. A preview contains the proposed absolute cell and corner changes
  and its starting edit generation.
- Scenery and terrain share one edit history and one generation. Each
  successful stroke becomes one undo entry. Undo and redo apply the same
  before/after values through World validation. For a commit the backend
  prepares the affected runtime regions. ElClient prepares all replacement
  terrain and scenery models and swaps them into their existing scene slots.
  The backend then records the committed native edits. An unavailable or stale
  candidate leaves the world and history untouched.
- The terrain suite uses the production backend to verify seams, protected
  bridge footing, material changes, clipping and mixed command history. In
  Alderfall, the World 004 millbank check applies a one-tick change and
  compares both sides of the seam after undo, redo and cold reopening.
  [World terrain architecture](terrain-authoring.md)

The minimap is hidden in Edit mode. Returning to Play rebuilds it from the
current committed scenery, including moves, undo, and redo.

## Limits for review

The browser lists native definitions with editor-supported model shapes.
Shape 8 remains outside the currently submitted ElClient location variants.
Exact coincident geometry resolves to the frontmost submitted placement.
Layer views inspect renderable source surfaces, and normal Play follows the
current runtime movement plane. Location footprint and collision come from
the native definition and flags. Large decorative models can extend beyond
those tiles, including the Alderfall trial's nonblocking building details.
Group moves carry authored member placements and embedded furnishings.
Terrain grading and native clipping are site data. Edit those with a
separate brush stroke.

Engineering has both accepted checkpoints. `editor-single-placement-accepted`
points to `5f8de5b` and `editor-grouped-placement-accepted` points to `f9e340d`.
