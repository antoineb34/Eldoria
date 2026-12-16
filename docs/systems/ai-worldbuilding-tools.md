# AI worldbuilding inspection and visual evidence

Forge reads the same native Stores and builds the same World and Graphics
resources as the authoring tools. The headless executable presents the
queries as JSON. ElForge reads complete checkpoint notifications and
prepares draft geometry through Forge on a worker. The observation panel
owns SDL textures on the application thread. Default Forge previews and
normal ElClient rendering continue through their existing paths.

For incremental multi-agent authoring and an updating ElForge preview,
use the [live Forge workflow](forge-live.md).

## Modules and contracts

- `src/forge/inspection/AssetInspection.*` provides asset enumeration,
  bounded detail and reverse usage. It reuses the typed definition traversal
  and the definition validator's reference extraction. The selected
  definition fields keep their native meaning. Sprite addresses consist of
  archive category, member ordinal and frame index.
- `src/forge/inspection/WorldInspection.*` replays an ordinary world
  `CommandSequence` through `WorldSession`. It exposes absolute and
  region-local tile data, source and effective planes, collision queries
  and Pathfinder routes. Footprint bounds are half-open world tile bounds.
  Placement and group IDs use decimal strings to preserve 64-bit identities
  in JSON readers using IEEE-754 numbers. Placement queries intersect the
  full footprint and use stable region and native placement order.
- `src/forge/capture/SceneCapture.*` accepts a `CaptureScene` and a
  `CaptureRequest`. `CaptureResult` owns its image and depth data and
  includes the resolved camera, driver and optional identification ranges.
  The world scene uses RegionBuilder batching. The model scene accepts
  the existing editable, compiled or posed previews.
- `WorldDiagnostics.*` samples constructed terrain and authoritative
  collision. `ImageComparison.*` generates side-by-side and verified
  aligned comparison images. `CaptureRevision.cpp` digests the six
  physical cache files and recipe inputs. The fingerprint guards revision
  attribution on a stable cache copy. It provides no live storage lock.
- `DraftCheckpoint.*` encodes, validates, prepares and atomically replaces
  a versioned local checkpoint. It uses the existing recipe schema.
  `src/apps/elforge/observation` owns the worker and the preview panel.
- `tools/forge/{InspectionCommands,CaptureCommands}.*` adapt command-line
  arguments and JSON requests. No cache writer or mutation registry is
  introduced by these commands.

See the [tool commands and examples](../../tools/AGENTS.md).

## Capture requests and artifacts

The request file is a JSON object. The default style is `lit_world`.
`gl_preview` uses the legacy OpenGL unlit preview projection.
`software_preview` uses the ordinary CPU preview. Lit world uses the same
OpenGL renderer and camera basis as ElClient. Region capture submits static
world geometry. Dynamic actors, app-specific scene effects and interface
compositing are outside the submitted scene.

The examples specify `style`, `view`, `width`, `height`, `near`, `far`,
optional `vertical_fov_radians`, optional `background_rgba`, and
`outputs`. Camera presets include `front`, `back`, `left`, `right`,
`top`, `three-quarter`, `iso`, `ground`, `orbit` and `seam`. Use
`explicit` with scene-space `position` and `rotation_radians`
(pitch, yaw, roll). LitWorld accepts zero roll. Model presets fit model
bounds by default. World presets use a region-centered origin and configurable
distance. `iso` and `top` use perspective projection. Seam view
centers the east boundary in the chosen region. Set `focus_tile` with
`x`, `y` and `source_plane` or use a decimal `focus_placement` or
`focus_group` from world queries. A group focus uses its authored pivot.
`orbit_yaw` and `orbit_pitch` are radians.

Model front is scene +Z, seen from the positive Z side. World X is east,
Y is up and Z is south relative to the returned tile origin. Where
`capture-project` takes a world coordinate it accepts east, north,
elevation. Model projection takes scene XYZ. Screen pixels start at the
top left. Ray queries use the existing LitWorld ScenePicker and TerrainPicker.
Scene picking is geometric. Identification pixels additionally apply actual
rasterizer occlusion and material alpha tests.

The optional LitWorld `environment` accepts `ambient`, `sun_colour`,
`sun_direction`, `fog`, `shadows`, `pixel_mipmaps` and a fixed
`water_time_seconds`. Preset `enhanced_classic` supplies the classic
enhanced light and fog values. Input vectors override that preset. Fog
sets the clear RGB in the lit renderer when an environment is supplied.
A model target may select `model_preview` of `editable` or `compiled`.
`model_compile` takes explicit booleans `quantize_color`,
`quantize_alpha`, `quantize_positions`, and `drop_non_native_attributes`.
Editable model captures can specify `animation_clip` by name and a fixed
`animation_time_ms`. The capture carries the pose for drawing and
diagnostics.

The PNG files always use top-left orientation. Output metadata lives in
`PREFIX.json` with resolved settings, source and recipe fingerprint,
driver strings, bounds, file paths, and the RGBA color fingerprint.
Additional passes are opt-in.

| Output | Encoding |
| --- | --- |
| Color | RGBA from the selected backend. |
| Depth PNG and PFM | Positive linear forward view depth. White means near. The float PFM stores infinity for uncovered pixels and follows PFM bottom-up row order. OpenGL depth reverses the corresponding perspective projection. Software depth can include the existing section bias. |
| Wireframe | OpenGL polygon lines through the regular geometry/material path. |
| Normals | Posed, transformed scene-space XYZ mapped from -1…1 to RGB. |
| Identification | Triangle ID in little-endian RGB, with 0 for background. For a returned range, the index of the triangle is `first_index + 3 * (pixel_id - first_id)`. The object and mesh are submitted indices. Match the first index against the object's placement ranges on a batched mesh. Material is the model-local material index. |
| Elevation and surfaces | North-up, four pixels per tile for the requested region. Grayscale elevation range is in metadata. RGB surface channels store raw underlay, raw overlay and effective plane. |
| Collision and footprints | North-up. Red tiles are blocked, amber edges restrict cardinal movement, and green tiles are open. The footprint image marks constructed placement coverage. The collision view uses the World movement predicate, including seam and diagonal rules as applicable to queries. |

The OpenGL identification and normal passes use the existing texture alpha
and depth rules. Masked opacity below 0.5 is skipped. Zero-opacity blended
fragments are skipped. A surviving blended fragment contributes its own
identifier with ordinary depth testing and no identifier-color blending.
The same pass handles posed models. Normal renderer draw options keep
their default behavior.

Aligned comparisons require matching projection, resolution, camera,
origin, backend, driver, clear color, environment, plane and effect time.
Color PNGs must match the fingerprints reported by their metadata. A PNG
mask uses nonzero alpha to include a pixel. Changed bounds are half-open.
Mean error is mean absolute error per RGBA channel. Compare unrelated
reference imagery in qualitative mode to get a side-by-side image.
It supplies no registration or numerical similarity estimate.

## Checkpoints and integration

Both versions of `eldoria.draft_checkpoint` carry the workspace, source
cache SHA-256, a positive generation, focus region, plane, summary and an
optional camera preset. Version 1 embeds a canonical world recipe and its
SHA-256. Version 2 embeds a canonical publication plan and its SHA-256,
the resolved candidate SHA-256, and the canonical cache and project
directories. Version 2 supports self-contained image, model, definition,
frame and world steps. Use explicit plan tooling for imports with external
files. Checkpoints are regular files bounded to 1 MiB.

`checkpoint-plan` uses Storage's validation mode to stage the complete
plan, resolve named dependencies and cold-verify its candidate. It checks
that the focus region can be built before atomically writing the notification.
The ElForge worker verifies the selected project, workspace and cache, then
recreates the candidate and checks its fingerprint before building the scene.
Inspection and capture can select the focus region and the regions edited
by the plan within the existing world inspection limits. The worker keeps
the last valid preview if a checkpoint fails and discards results overtaken
by a newer file. Generations increase on one local channel with one producer.

ElForge uses the same cache selection for its explorer and observer.
Open the channel with `--observe FILE`. With `--workspace`, the workspace
directory identifies the channel and the selected revision identifies the
cache. For a direct cache selection, use that cache directory as the
workspace in `checkpoint-plan`. After publication, use F5 to refresh the
cache views. A checkpoint based on the new fingerprint can continue the
same channel with a higher generation.

`checkpoint-query`, `checkpoint-asset`, `capture-checkpoint` and `checkpoint-pick` share the
existing inspections and rendering path. Publication can then require both
the source and candidate fingerprints recorded by the checkpoint. The cache
paths identify the selected project context and the file remains a local
single-producer channel. File fingerprints protect integrity, while
application selection determines the cache to open. Consult
[Forge publication](forge-publication.md) for exchange and rollback guarantees.
