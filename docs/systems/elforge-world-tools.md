# Region editing in ElForge and Forge

Use the [hosted editor](elforge-live-studio.md) with a native 317 cache. An independent map document owns one or more regions with a shared edit history. Other map documents keep their own history and commits. The legacy world draft remains available for older projects. A region tab determines the camera, active map and region used for layer copies. See [Forge command discovery](forge-discovery.md) for tool lookup, claims and recovery.

## Edit a region

Use the asset menu to create a region at an unused ID, copy the four layers of a region, or import a terrain and location pair. A failed import leaves the earlier draft intact. Export writes the native pair for inspection. Adding an existing region to the draft is a separate action under **Shared regions**. The owner can expand the target without creating a copy.

Opening the world editor attaches to or opens its draft. Hover a tile or placement to see what the tool will affect. **Follow** uses the same viewport. A handoff changes the controller and generation. Check the current revision before submitting a write.

| Control | Behavior | Forge route |
| --- | --- | --- |
| Area & layers | Follow the picked tile or enter an absolute southwest corner, width, height and source plane. The region ID is `((x / 64) << 8) + y / 64` using integer division. Positive X is east and positive Y is north. | `live inspect regions`, `live expand_world` |
| Tile & collision | Inspect the first tile of the area. The solid checkbox changes only its native solid bit. Scenery may still block movement. Test a route on its effective plane. | `tile`, `path`, `set_flags` |
| Paint and sculpt | A stroke is a single undo. Escape cancels a drag. Radius 1 paints a single tile. Wider footprints can reach a neighboring region. Add all target regions before painting a seam. | `terrain_stroke`, surface commands in `live batch` |
| Surfaces & flags | Floor IDs are zero-based. The native codec stores ID plus one. Clear removes layers explicitly. Flags replace the entire field in the area. | `paint_underlay`, `paint_overlay`, `clear_surface`, `set_shape`, `rotate_surface`, `set_flags` |
| Copy terrain layer | Confirm replacement of all 64 × 64 terrain samples in the active region. Locations stay on their original source layers. A change to a layer 1 bridge can change movement in adjoining regions. | `copy_plane` |
| Placements & groups | Select a picked object, area anchors, a group or a saved selection. Area edits pivot around the southwest tile. A group has its own pivot. Removal requires confirmation. | `select_locations`, `move`, `rotate`, `duplicate`, `group`, `ungroup`, `replace_locations`, `remove` |
| Procedural tools | Build seeded profiles and scatters, grade corridors, assemble parts, or stamp a north-up PNG matching the area. A mask selection and its paint share one undo. | `terrain_profile`, `grade_corridor`, `scatter`, `place_assembly`, `stamp_heightmap`, `select_layout_mask` |
| Shared regions | The owner can add a region, enforce reservations, assign a participant, release a reservation or set history permissions. | `expand_world`, `reservations`, `reserve_region`, `history_policy` |

### Seams and placement identity

The viewport centers on one region at a time. Beyond its edge, brush feedback uses the nearest visible edge height. Forge applies the actual neighboring samples. Use **Tile & collision** or a world capture for the neighboring surface.

Tile edits, assembly offsets and location queries use source planes. Bridge decks on layer 1 can appear on movement plane 0. Read `effective_plane` before requesting a route. Use the corner order southwest, southeast, northeast, northwest. The east edge of one tile should equal the west edge of the next.

Location selections test the anchor. The `placements` query returns any footprint intersecting the rectangle, including a wall or large object anchored across the boundary. Footprint maxima are exclusive. Filter by `placement=ID` or `group=ID` and follow `next_offset` until null. Both filters accept unsigned integers and exact decimal strings. Keep the string form when transporting large IDs through JavaScript. The `regions` query accepts a group label substring. Group metadata and session IDs belong to authoring history and are absent from native location bytes.

To reuse several objects, choose **Area anchors** or **Group**, then **Procedural tools → Place assembly → Capture selection**. Capture up to 64 parts relative to the first placement. Move the area origin to position the next instance. For a path, use offsets from the area origin. The editor sends `rotate_footprints=true` to rotate occupied rectangles around the pivot. An omitted flag preserves the old anchor-only recipe behavior.

## Reproduce a seam edit from the CLI

Join the intended test host as a named agent. These commands create an independent map. They assume the draft name is available, two unused and unclaimed region IDs 20560 and 20816, existing floor 0 and a usable location definition 0. The IDs are adjacent east to west. On a populated cache use a free pair and adjust the coordinates and definitions. Stop if any step fails. Use the returned revisions in a live session.

```bash
forge live asset new village family=region document=true id=20560
forge live asset copy village family=region document=true source=20560 id=20816 revision=1
forge live apply village 2 terrain_profile 'area={"x":5170,"y":5120,"width":28,"height":40,"plane":0}' base_ticks=36 'noise={"seed":71,"wavelength":12,"amplitude_ticks":2,"octaves":2}'
forge live apply village 3 paint_underlay 'area={"x":5170,"y":5120,"width":28,"height":40,"plane":0}' value=0
forge live apply village 4 place_assembly 'parts=[{"definition":0,"offset":[0,0,0]},{"definition":0,"offset":[2,0,0]}]' 'anchors=[{"position":[5183,5134,0],"turns":0}]' rotate_footprints=true name=Gate save_as=gate
```

Inspect the seam at revision 5. The gate straddles the boundary. The software preview uses a fresh output path and camera coordinates relative to the center of the western region.

```bash
forge live inspect village regions revision=5
forge live inspect village tile x=5183 y=5130 plane=0 revision=5
forge live inspect village tile x=5184 y=5130 plane=0 revision=5
forge live inspect village placements x=5182 y=5133 plane=0 width=6 height=4 revision=5
forge live inspect village path 'from={"x":5182,"y":5130,"plane":0}' 'to={"x":5185,"y":5130,"plane":0}' revision=5
forge live inspect village validate revision=5
forge live capture village seam.png style=software_preview view=top distance=25 'focus=[32,0,20]' width=640 height=480 region=20560 plane=0
```

For an existing region pair, use the region family of `live asset import` with `document=true`, `id`, `terrain` and `locations`. When extending a map, use its name and current `revision`. The host journals both staged inputs together. A restart can recover them after the input files have been removed.

## Hand off and commit

A reservation covers changes to the native region, placement identities and all members of changed groups. A cross-region edit that conflicts with another controller fails as a unit. The same checks apply to undo and redo. Scoped receipts report `affected_regions` for authority and `changed_regions` for preview refresh. Older journal receipts replay under their recorded rules.

Read `forge live status --compact draft=village` for the controller, generation and revision. Use `take_over` with the expected revision and generation to hand a reserved region back to its owner. A displaced agent should stop immediately, read the new status and wait for control to return. A stale action must be recreated against the current selection.

The trial stops at validation. A project commit uses **Commit world snapshot** or `forge live deliver village 5` if the example is still at revision 5 and has no handoff. A project commit and publication are separate actions. The test in `tests/forge/live_world_tools.py` covers handoff, rollback, replay, project commit and a cold read using a generated 317 fixture.

## Fit a river or path to native terrain

Choose **Area & layers** first. Include the entire bank and a margin for grading. Open **Procedural tools → Operation → River / path**. Pick the feature and a valid overlay floor from the active cache. The river preset enables grading and blocks tiles whose centers fall in the channel. The path preset keeps the existing heights and collision. Neither chooses an overlay ID for you. Set a base floor if bare tiles have no underlay.

Use **Insert bend** between points and drag the points in the north-up canvas. The offsets run east and north from the southwest corner. Edit a half width at each point to widen the channel or narrow the path. With grading enabled, set each point's absolute height in ticks (16 per tile) and a shoulder width for blending into the hillside. Use the same height along a stretch of still water. **Depth in ticks** lowers a graded river's entire target surface, including its water overlay. One point produces a pond.

Select **Preview contour**. Gray marks protected overlays and orange marks replacements. Check the number of painted tiles, partial tiles, graded corners and collision edits. The canvas draws fitted native triangles up to 4,096 affected tiles. For larger edits inspect the paged plan with Forge or narrow the area. Move points and preview again as needed. **Apply contour** sends a single undoable command. Use **Tile & collision** or a playtest to check a crossing.

### Preview and apply the same recipe with Forge

This example starts after the seam trial at village revision 5 and assumes valid overlay floor 1. Substitute an appropriate water floor from your cache. Save the following single object as `river.json` in the authoring workspace.

```json
{
  "type": "grade_corridor",
  "area": {"x":5170,"y":5120,"width":28,"height":16,"plane":0},
  "line": [[5171,5125,35],[5179,5131,35],[5187,5126,35],[5196,5129,35]],
  "overlay": 1,
  "shoulder": 2,
  "contour": {
    "kind": "river",
    "widths": [1.25,2,1.5,1.25],
    "smooth": true,
    "grade": true,
    "depth_ticks": 1,
    "preserve_overlay": true,
    "collision": "center"
  }
}
```

```bash
forge live inspect village contour "command=$(cat river.json)" revision=5 limit=100
```

The plan reports totals for the whole edit and a page of fitted shapes, absolute quarter turns and proposed solid-bit changes. A null `set_solid` leaves collision unchanged. Follow `next_offset` with `offset=N` until null. Preview is read-only. Review before submitting the same command at the same revision. The transaction checks ownership, reservations, native height limits and edit protections at apply time.

```bash
printf '[%s]\n' "$(cat river.json)" > river-batch.json
forge live batch village 5 river-batch.json
forge live inspect village validate revision=6
```

- The recipe uses absolute east/north coordinates for 1–64 controls. Each half width is 0.5–32 tiles. Omit `widths` for a constant `half_width`. Set `smooth=false` for straight segments between points. With smoothing on, bends round inside the control polygon.
- The native tile holds a single overlay. The fitter chooses among its 12 shapes and legal rotations, so bank edges approximate the curve. The same renderer tables drive the preview and the edit. Collision stays tile-based. `keep` preserves solid flags, `center` sets them only inside the intended channel, `all` sets all painted tiles, and `clear` removes the solid bit on painted tiles. No policy removes blocking scenery.
- `preserve_overlay` defaults to true and protects occupied overlay tiles, their flags and their shared corners inside the edit area. It does not protect bare underlays. Preview before replacing. To revise the same bend, undo the prior command, change the recipe and replay. Painting over it will leave old banks outside the new footprint. The native export stores the resulting tiles. Keep the JSON for later edits.
- For surface-only work set `grade=false` and omit `depth_ticks`. The Forge recipe defaults to grading for both kinds. The editor sends its explicit choice. Grade the larger hills with `terrain_profile` first. To populate the banks, use `scatter` with `spacing`, a seeded `constraints.cluster_tiles`, `max_slope_ticks` and a distance band from a 2D `line`. Scatter measures distance to the supplied straight segments, so add points at curved bends and exclude crossings.
- Omit the entire `contour` object to keep the older full-tile corridor behavior. Fitted corridors require an overlay and use `contour.collision` in place of the older `solid` field.
