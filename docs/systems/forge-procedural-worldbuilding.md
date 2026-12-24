# Procedural worldbuilding in Forge

The procedural operations use the same world recipes, draft, undo history,
native codecs and publication plan as hand-authored operations. Each
generation produces ordinary terrain corners, tile surfaces and native
location placements. A generated region can be reshaped, painted, exported
or edited one placement at a time.

## Existing workflow audit

The qualified Roadside Camp plan already resolves named assets and publishes
an original image, model, rig, definitions and region edit in one operation.
Its world commands selected and removed an individual tree, painted a small
rectangle, then placed one prop at a separately calculated anchor. Its
refinement and capture artifacts also recorded manual tile sampling,
an unsupported native model coordinate and a missing floor binding. The
Copper Roof Shelter example calculated model, definition, placement and
camera anchors outside the recipe. The older World 005 seam recipe already
demonstrates cross-region flattening and painting.

Keep using existing `flatten`, `smooth`, `erode`, `noise`, `paint_underlay`,
`paint_overlay`, selection, group, duplicate, import and export operations
for direct edits. The additions here cover terrain profiles, aligned
corridors, reference rasters, constrained scatter, and repeated assemblies.
They compose through the production command catalogue and typed execution
entry point.

## Terrain and layout

All areas use absolute east/north tile coordinates, a source plane, and
half-open extents. A world-elevation tick is **1/16 tile**. Procedural
regions must be declared in the recipe target. Use `create_region` when
the cache lacks the desired region. A generator can touch up to 65,536
samples per operation.

| Command | Use and behavior |
| --- | --- |
| `terrain_profile` | Combines an optional constant elevation, up to 64 signed elliptical features and seeded, smoothed lattice noise. A positive feature raises a hill and a negative feature cuts a valley. Radii are in tiles. Noise takes a seed, wavelength of 2–256 tiles, amplitude in ticks and 1–4 octaves. Each octave halves wavelength and amplitude. `blend_tiles` eases back to existing elevations at the authoring rectangle’s outer edges. |
| `grade_corridor` | Grades a path, slope, riverbed or pond. Control points are `[east,north,height_ticks]`; one point creates a circular grade, and multiple points define a polyline. Heights interpolate along the nearest segment. Half-width and shoulder are measured in tiles. Optional underlay, overlay, and solidity apply to the core by tile center. The shoulder changes elevations and preserves its existing material and collision. |
| `stamp_heightmap` | Adds each north-up hexadecimal byte to `zero_ticks`. Each `..` preserves the existing sample. Each pixel addresses one southwest corner. |
| `select_layout_mask` | Saves a named terrain selection from exact north-up bits. Use it for footprint pads, landscaping, elevations and surface edits. The same selected key addresses the tile for painting and its southwest corner for grading. |

The interpolated fields use absolute coordinates across cache seams. A
single operation can grade across multiple declared regions. If applying
separate profiles to adjacent areas, use the same noise seed, wavelength and
base, keep feature lists in world coordinates, and blend only at the true
outer boundary. The terrain exporter and Store enforce relative upper-plane
heights, occupied decks and native offset representability. Results are
rounded to a world-elevation tick; native aliases such as a ground height
of one tick still fail with a sample coordinate. Choose a valid base or
adjust the grade and retry.

A corridor can be used in successive passes to add a ford or trail crossing.
For a deliberate terrain-only crossing, clear solidity in the road core and
apply the final deck surface in a short overlapping pass. The author still
chooses how the crossing behaves. Grading does not simulate water or build a
structural bridge.

## Placement, fences and reusable construction

- Existing basic `scatter` recipes keep their original behavior. Adding a
  `constraints` object selects the footprint-aware path. Use top-level
  `count` or `constraints.density` per 100 tiles. `minimum` allows an
  explicit shortfall; omitted minimum requires the full target. Use
  `constraints.save_as` to expose the actual accepted placements to
  inspection, grouping, removal and replacement.
- The variant definition list, allowed quarter turns and seed determine
  repeatable choices. Repeated definition IDs serve as integer weights.
  Each rotated footprint is checked for occupied or blocked tiles,
  protected coordinates, declared regions, supporting source layers,
  slope, elevation and allowed floor IDs. Spacing uses Chebyshev distance
  between the candidate footprint and occupied tiles. Exclusion rectangles
  and a distance band from a polyline support clearings, roadside positions
  and riverbank vegetation. `cluster_tiles` favors nearby maxima of a
  smooth absolute-coordinate noise field.
- `place_assembly` repeats one reusable parts list at explicit anchors or
  along a polyline. Parts reference native `definition`, optional
  `shape` and `rotation`, and an `offset` in east/north/source-plane
  units. Explicit anchors can be quarter-turned. Along a path, spacing is
  measured by arc length and each emitted anchor is the containing tile.
  `follow_path` turns the assembly’s +east orientation toward the
  nearest cardinal tangent. A named instance of two or more parts is
  recorded as an ordinary editable group. Repetition uses one placement
  transaction with native clipping.
- `replace_locations` changes the selected definition while keeping
  native anchors, rotations, identities and group membership. It requires
  equal rotated footprints and clipping behavior. For a genuine footprint
  change, make the removal and new placing explicit.
- World placements have native quarter turns. Select different definitions
  for scaled appearance variants. Prefer a shared model plus an ordinary
  definition with the desired scale and footprint. Use existing model
  Forge commands for roofs, bridge models and structural parts. Use a
  plan’s typed references to keep architectural palettes reproducible.
  There is no new prefab file or world representation.

The rules deliberately refuse footprint overlap. Use existing hand placement
for special cases such as native wall decorations sharing their anchor.
Group metadata remains a draft or workspace concern. The native location
stream stores the member locations of an assembly.

## Reference images and machine-facing commands

The authoritative list of commands, parameters and examples is
`forge catalogue`. Read-only inspection, query and capture commands are
described in [tools/AGENTS.md](../../tools/AGENTS.md).

```bash
forge="$PWD/build/qualification/bin/forge"
cache=/absolute/path/to/disposable/cache
"$forge" "$cache" reference-map 1024 1024 11520 11520 128 128 511 511
"$forge" "$cache" raster-recipe elevation.png height 11520 11520 0 32 | jq .recipe > elevation.json
"$forge" "$cache" raster-recipe footprint.png mask 11520 11520 0 128 courtyard | jq .recipe > footprint.json
"$forge" "$cache" heightmap world.json 11520 11520 128 128 0 0 elevations.png
```

`reference-map` maps a reference pixel center proportionally to continuous
world coordinates and provides the containing tile and region. Raster
recipes instead place one pixel per tile. Row zero is north. A supplied
heightmap must be grayscale where opaque; fully transparent pixels leave
terrain alone. A layout mask selects pixels at or above its alpha
threshold. Use `luma-mask` with opaque grayscale artwork to select by intensity.
Export stores one tick per shade and requires every sample to
fit the requested 256-tick range. PNG conversion runs before replay and
embeds the values in the ordinary recipe. Observation and replay need
only the recipe and its declared source, with no dependency on a mutable
reference image. Use existing imported image inspection to sample palettes
and existing capture comparisons for aligned reference layouts.

A failed procedural command rolls back its enclosing recipe execution.
The CLI emits the normal categorized Forge error. Inspect the saved
selection counts to check a deliberately best-effort scatter result.
Production publication is an explicit separate operation.

The [live socket service](forge-live.md) accepts the same typed commands
through `forge live apply` and `forge live batch`. Use delivered symbolic
floor and location references in procedural commands. Commit the world
with `forge live deliver NAME REVISION` before `forge live export-plan`.

## Four-region example

[Procedural valley plan](../../src/apps/editor/forge/cli/examples/procedural-valley.plan.json)
and its [capture request](../../src/apps/editor/forge/cli/examples/procedural-valley.capture.json)
build a ford, village, forests and outcrops on a **marked, isolated copy** of
the World 005 fixture. The recipe creates native region IDs 46260, 46261,
46516 and 46517. It uses native trees, rocks and fences plus an original
copper lookout compiled with the standard model pipeline.

```bash
plan=src/apps/editor/forge/cli/examples/procedural-valley.plan.json
request=src/apps/editor/forge/cli/examples/procedural-valley.capture.json
project="$PWD/content"
"$forge" "$cache" inspect-plan "$plan" > plan.json
"$forge" "$cache" checkpoint-plan "$plan" current.json "$project" "$cache" 1 46260 0 "Built the valley and settlement" iso
"$forge" "$cache" capture-checkpoint current.json "$request" valley
```

Use ElForge's existing observation workflow for the resulting checkpoint.
Release requests follow the [committed project workflow](forge-project-releases.md).
For cold capture, load the same four regions with an empty world recipe.
Keep camera, dimensions, origin, renderer, requested time and loaded region
coverage the same when comparing a draft to its published result.
