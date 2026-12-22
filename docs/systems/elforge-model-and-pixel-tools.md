# Model and pixel tools

[Host the project](elforge-live-studio.md#host-an-editable-workspace) once.
Use Explorer for direct editing or join the same host with Forge.
[New, Copy and Import](elforge-asset-actions.md) open working documents.
Changes go through the model or image session and into the live journal.
Use **Follow** to view another participant's changes in the same viewport.
Check authority and revision before taking over a draft.

## From the viewport to a face

In Geometry, choose mesh, face, edge or vertex selection. Hover highlights
the candidate. A click selects it. Shift and Ctrl modify the selection.
The picker projects the actual polygon, so an internal diagonal produced
by triangulation is excluded from edge selection. Connected, material and
bounds queries use the same geometry selection code as Forge.

Select a mesh to duplicate, merge, reduce its face count or run a Boolean.
Use the transform controls for move, rotation, scale, pivot, mirror and
alignment. Topology operations depend on the element mode. For example,
extrude faces, split edges, or choose vertices in loop order to fill a hole.
A duplicate keeps its node transform and requires an unambiguous source node.

The **Texture** section in Geometry and Materials is always visible for
the selected mesh. Choose a texture to see its thumbnail and the number of
faces already using it. Apply to the selected faces or to the whole mesh.
By default Forge clears RGB tint and fits completely unmapped faces to a
shared dominant-axis UV projection from mesh bounds. Adjacent coplanar
faces share UVs across diagonal edges. Existing UVs and native projections
are preserved. Quads need no manual triangulation: the compiler triangulates
them. Texture options allow keeping the original tint and UVs. A partially
mapped face may still require projection. Native conversion reports
nonrepresentable coordinates or projections; inspect before committing.
The UV panel retains project, unwrap, offset, rotate and scale tools.
Removing a texture also removes its dependent projection and UVs.

New planes created through New or Add primitive face up. Older recipes
retain their winding; use Flip normals on an existing downward-facing
plane. For raw primitive commands, set `face_up=true`. To match the default
editor texture workflow, use `retexture` with `prepare_native=true` and
`fit_missing_uvs=true` in a face selection transaction.

For **+ Organic mesh**, seeded trees, rock clusters, canopies, swept sections
and native U-clamp diagnostics see [Organic scenery](model-organic.md).

### Inspect and change a model from Forge

Run this example in a fresh project after joining. Each command uses the
revision returned by the preceding edit. In an existing project use actual
response values and the current generation after a handoff.

```bash
forge live asset new panel family=model primitive=plane name=Panel 'size=[8,1,8]'
forge live inspect panel geometry revision=1
forge live pick panel 32 32 width=64 height=64 style=software_preview view=orbit orbit_pitch=-1.57
forge live apply panel 1 select_geometry mesh=Panel element=face save_as=surface 'query={"type":"all"}'
forge live apply panel 2 project_uv selection=surface axis=1 units_per_tile=8
forge live inspect panel geometry revision=3 selection=surface
```

For an individual face, use the returned `geometry.mesh` and
`geometry.face` in an IDs query. Nearby boundary edge and vertex IDs are
available within 12 pixels of a hit. A miss returns null. Match the capture
style, viewport size, camera and pose. Pass the picked revision to the edit.
A stale revision requires fresh inspection. Use `live batch` to group a
selection and one or more operations into one undo step.

The geometry query pages the meshes, nodes, vertices, edges, faces, materials,
textures and projection bases. Choose a numeric `mesh` ID, or inspect the first
mesh by default. Follow `next_offset` with the same revision. The default page
is 128 entries per collection and the maximum is 256. Reduce the page size
if it contains more than 16,384 face corners. Each face provides ordered
vertex, edge and corner IDs and its UV array. A null UV means unmapped.
Use `selection=NAME` to include the corresponding page of `selected_ids`.

## Paint a texture or sprite

Open a texture or sprite. A native source remains unchanged until a command
is accepted. Paint in **Modified** mode. A left drag previews the gesture.
Release submits one operation. Escape cancels the preview. Right-click
samples a pixel. The wheel zooms around the cursor and middle drag pans.

| Control | Forge equivalent |
| --- | --- |
| Pencil or Eraser | `pencil` or `erase` with an ordered point list and integer radius |
| Bucket | `connected_fill` with a seed, RGBA value, tolerance and optional selection |
| Pick | `inspect DRAFT pixels x=X y=Y` |
| Box mask, Wand or ellipse | `select_rectangle`, `select_connected` or `select_ellipse` with `save_as` |
| Clear outside mask | `apply_mask` |
| Duplicate and edit | One batch with `duplicate_frame` followed by `select_frame` |
| Move here | `reorder_frames` with a complete permutation, then `select_frame` |
| Native conversion | `inspect DRAFT palette`, `validate` or `image_native` with the same options |
| Export current editable pixels | `live asset export DRAFT family=texture output=NEW_PATH` or `family=sprite` |

A mask limits both drawing and flood traversal. The bucket follows four
neighbors and compares each channel with the original seed. Use up to
4,096 in-frame samples and a radius from 0 to 31. Long segments are filled
between samples. The work limit is 16,777,216 candidate pixels per stroke.
The eraser writes transparent black.

```bash
forge live asset new tile family=texture width=64 height=64
forge live apply tile 0 select_rectangle save_as=border 'bounds=[4,4,56,56]'
forge live apply tile 1 pencil selection=border 'points=[[4,4],[59,4],[59,59]]' 'colour=[42,125,83,255]'
forge live inspect tile pixels revision=2 x=3 y=4 width=4 height=1 selection=border
forge live undo tile 2
forge live redo tile 3
forge live inspect tile palette revision=4
```

The pixel query returns up to 4,096 RGBA tuples in row-major order. Pass
`frame=N` to read another frame without changing the active frame. To
start editing a native image in one operation, use `live open` with the
native target, `project_revision` from status, and a nonempty `commands`
array. Existing drafts conflict on this route. Apply to their current revision
instead. Rejected first edits leave no new draft.

Sprite frame numbers in the UI start at one. Forge indices start at zero.
Select an appended native frame with its observed `frame_count`. This guards
against a sibling appending a frame before replay. Published frame slots
retain their IDs. Edit those siblings in their own tabs. New groups can
reorder all frames. A frame switch or reorder clears the active mask.

## Review native conversion

Inspect the exact result first. Native 317 indexed images have one transparent
entry and up to 254 opaque colours. If needed, preview `quantize=true`,
`alpha_threshold`, `discard_transparent_rgb=true`, `resize_canvas=true`
or `preserve_palette=false`. Compare **Native result** with **Modified**.
PNG export of the editable draft keeps its full RGBA data.

For models, `model_native` reports the actual mapping count, maximum UV and
position errors and any sampler changes. Native 317 faces can address 64
texture mappings. Check the diagnostics before allowing rounding, dropping
unsupported attributes or approximating a planar basis. The default UV
tolerance is 0.00001 and its upper bound is 1. A missing texture or an
incomplete UV assignment must be fixed before committing.

Preview operations leave authoring data intact. Pass the reviewed choices
to `deliver` or the member's `options` in `commit_set`. The Binary view and
native inspection of a sealed draft use its recorded conversion settings.
Project commits keep the source cache intact. Publication requires a
[separate review](forge-project-releases.md).
