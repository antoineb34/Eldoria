# Machine-readable Eldoria tools

For live content work, use the [standalone Worldbuilding Studio](worldbuilding/README.md).
From an installed workspace, run `python3 studio.py check` and read its AGENTS.md.
The commands below also cover offline engine and fixture testing.

Use the headless `forge` executable for native discovery, inspection, recipe
execution and visual evidence. Build from the repository root with
`tools/dev-heavy.sh configure --preset qualification` and
`tools/dev-heavy.sh build --preset qualification`. The examples below use the
native World 005 fixture and a writable artifact directory outside the cache.

```bash
forge="$PWD/build/qualification/bin/forge"
cache=/absolute/path/to/cache
out=/absolute/path/to/artifacts
mkdir -p "$out"
base=src/apps/editor/forge/cli/examples/world-observe-base.json
request=src/apps/editor/forge/cli/examples/world-capture.json

"$forge" "$cache" families
"$forge" "$cache" list-assets location 0 100 12 tree
"$forge" "$cache" asset item 0
"$forge" "$cache" asset model 0
"$forge" "$cache" uses floor 5 region 12845 12855 20
"$forge" "$cache" world-query "$base" tile 3232 3232 0
"$forge" "$cache" world-query "$base" placements 3200 3200 64 64 0 10 0
"$forge" "$cache" world-query "$base" path 3232 3232 0 3233 3232 0
"$forge" "$cache" capture "$base" "$request" "$out/before"
"$forge" "$cache" capture-pick "$base" "$request" 384 256
"$forge" "$cache" capture-project "$base" "$request" 3237.5 3232.5 2
```

Use family names returned by `families`. List ID ranges are inclusive.
Continue a page at `next_first` when present. Add a name substring for indexed
definitions. Sprite IDs are member ordinals scoped to the media or title
archive. Sprite metadata includes the member hash and ordered frame list.
List frame sets to discover global frame IDs, then inspect one with `asset frame ID`.
A numeric model identity and a mesh identity in an editable document have
different scopes. An unnamed asset has a null name. Native null names or
archive hashes do not establish what an asset depicts. Names in authored
placement groups are explicitly identified as authored.

`uses TARGET_FAMILY TARGET_ID SOURCE_FAMILY FIRST LAST LIMIT` searches an
explicit source range of at most 1,024 IDs. Use definition families for native
definition relationships, `model` for textures used by model faces, and
`region` for floor and location usages. Query each relevant source family
for a broader reverse lookup. A paginated field or missing reference carries
information only about the inspected source and range.

Run `forge catalogue` for the versioned machine-readable catalogue. It
describes CLI actions, recipe operations, target families, definition fields,
parameters, outputs and limits. ElForge and the CLI execute the same typed
recipes and sessions. Keep recipes and capture requests as explicit artifacts.

For [NPC components](../docs/systems/elforge-npc-components.md), inspect
`forge live project npc` and use the returned slot, model and revision with
`forge live npc_model`. Default to private edits. Check the partial usage
list before an intentional shared edit. Preserve pose and capture arguments
for a pixel pick. Reinspect on conflict.

Use [asset actions](../docs/systems/elforge-asset-actions.md) for New, Copy,
Import and Export. Join the host, then use `forge live asset` with the family
and draft name. Keep the returned name, revision and generation. Pass local
paths to the CLI, which stages inputs before sending the request. Choose new
export paths outside the cache. Validate before committing to the project.
Leave cache publication to the operator.

Use [model and pixel tools](../docs/systems/elforge-model-and-pixel-tools.md)
to inspect stable IDs and UVs with `geometry`, pixels and masks with `pixels`,
and conversion loss with `palette` or `model_native`. Use the observed
revision. Send a complete stroke in one command. Preview and review any
lossy settings before including them in project delivery.

## Working with a hosted editor

When ElForge hosts the project, use its socket and your own session. Keep
the same token after reconnecting. Read the draft's owner, revision,
generation and reservations together from `forge live status`. Supply
`--generation N` before a single-draft write after a handoff. Include
`generation` in the affected members of a `commit_set` request.

If a handoff event or `last_handoff` tells you to stop, drop pending writes
for that draft or region. Continue other jobs. Check current authority and
inspect the new contents before resuming work that has been handed back.
See [handoff commands](../docs/systems/forge-live.md#transfer-a-draft-or-region).

## Inspection, editing and publication

| Workflow | Cache effect |
| --- | --- |
| `families`, `list-assets`, `asset`, `uses`, `world-query` | Read only |
| `capture`, `capture-pick`, `capture-project`, `compare-images` | Cache read only. Writes requested artifacts. |
| `checkpoint` and ElForge observation | Replays a standalone world draft. |
| `checkpoint-plan`, `checkpoint-query`, `checkpoint-asset`, `capture-checkpoint`, `checkpoint-pick` | Inspects the verified private candidate of a coordinated plan. |
| `inspect-plan`, `validate-plan` | Resolves dependencies and cold-verifies a private candidate. |
| `live prepare_release REVISION` | Prepare the committed candidate for human review. |
| Existing `inspect`, `execute`, `validate`, `preview`, `export`, `canonicalize` | Replay a recipe. Drafts may be changed in memory and some actions write named outputs. |
| `live commit_set REVISION FILE` | Commit a JSON array of owned draft revisions together. |
| `live compensate REVISION` | Record the inverse of your last active project commit. |

Use `commit_revision` from `forge live status` for these three commands.
The author CLI disables direct standalone `commit`, image `duplicate` and
`publish-plan`. Keep publication with the human operator. See the
[project workflow](../docs/systems/forge-project-releases.md).

For authored models, run the existing model `validate` and `preview` or the
new capture command on the same recipe. Native quantization requires explicit
options. World recipes keep their existing validation and source-plane rules.
Use an independent, marked cache copy for multi-record publication, with the
fixture or production cache outside the destination. A local image or
checkpoint artifact is independent of native publication. See the [model
guide](../docs/systems/native-model-authoring.md) and the [region guide](../docs/systems/native-region-authoring.md).

Success exits with status 0 and writes JSON to stdout. An existing Forge
validation error normally exits with status 2 and returns a validation
object. A malformed request, invalid target, source conflict or I/O failure
exits with status 1 and writes a categorized JSON error to stderr. World path
queries return status 0 for a successfully evaluated search, with a separate
`status` such as `success`, `same_tile`, `not_found` or `region_missing`.
A successful query does not imply a walkable path.

## Compare drafts and observe ElForge

Use the same capture request, scene origin, backend, driver and explicit
camera to make quantitative comparisons. A preset that follows changing
terrain or fits changing bounds may resolve to a different camera. Copy the
resolved camera to an `explicit` request when necessary.

```bash
"$forge" "$cache" capture draft.json "$request" "$out/after"
"$forge" "$cache" compare-images aligned "$out/before.json" "$out/after.json" "$out/change"
"$forge" "$cache" compare-images qualitative reference.png "$out/after.color.png" "$out/reference"
"$forge" "$cache" checkpoint draft.json "$out/current.json" demo 1 12850 0 "Placed the shelter" iso
```

From the ElForge runtime directory, where the application can find its
normal cache and content, launch with the observer enabled.

```bash
ELDORIA_FORGE_OBSERVE_WORKSPACE=demo \
    build/qualification/bin/elforge --cache "$cache" --observe "$out/current.json"
```

To post a later revision, write a larger generation to the same path with
`checkpoint`. The observation panel shows the visible generation, completed
operation summary and last checkpoint error. Pause keeps the current
preview. Disable follow to orbit independently. Click the lit preview to
inspect submitted geometry or terrain. Close the panel to return to the
usual editor and press F8 to reopen it.

## Observe a coordinated asset collection

Use a disposable cache carrying `.asset-pipeline-copy`. Place the checkpoint
and captures next to the project, outside the cache directory. The sample plan
authors a native texture, floor, model, frame set, sequence, definitions and
world changes through the shared typed APIs.

```bash
project=/absolute/path/to/project
plan=src/apps/editor/forge/cli/examples/roadside-camp.plan.json
"$forge" "$cache" checkpoint-plan "$plan" "$out/current.json" "$project" "$cache" 1 12850 0 "Build the lumber camp" iso
build/qualification/bin/elforge --cache "$cache" --project "$project" --observe "$out/current.json"
"$forge" "$cache" checkpoint-query "$out/current.json" tile 3235 3230 0
"$forge" "$cache" capture-checkpoint "$out/current.json" "$request" "$out/draft"
"$forge" "$cache" checkpoint-pick "$out/current.json" "$request" 384 256

"$forge" "$cache" inspect-plan "$plan"
```

Use a higher generation for each refinement. Inspect the allocated IDs in
the output of `checkpoint-plan` before writing the project gameplay and
appearance manifests. See the [manifest and launch guide](../docs/systems/application-content.md).
World captures include static scenery. Test movement and authoritative
rewards in ElClient and ElServer with the same published cache and project.

## Offline playtest

Use the existing ElClient authoring interface against a disposable workspace.
For a loaded World 005 cache copy, launch with
`elclient --offline --cache CACHE --editor-workspace WORKSPACE --spawn 3232 3232 --authoring-stdio CAPTURES`.
Create the capture directory beforehand. Send one line at a time and wait
for the corresponding `ID ok` or `ID error` reply. A supported session can apply the same world
recipe from within its workspace, or open a disposable cache that was already
published explicitly.

```text
1 status
2 inspect tiles 3232 3232 1 1 0
3 camera pose 3232.5 3225.5 4 0 -12
4 capture approach
5 mode play
6 walk 3233 3232 0
7 status
8 quit
```

The existing terminal protocol returns route status and step count, uses
offline game movement rules and writes PPM captures. Use `world-query path`
for a JSON route and to inspect cross-region collision. A failed route is
reported as a path status. No action needs an online account.

Active interfaces are under `src/apps/editor/forge/cli`, `tools/asset_pipeline` and
`tools/dataset_builder`. `tools/review` contains independent qualification
and historical review scripts. Use them to verify engine changes. See the
[inspection and capture reference](../docs/systems/ai-worldbuilding-tools.md).

## Procedural worldbuilding

Use `forge catalogue` to discover `terrain_profile`, `grade_corridor`,
`stamp_heightmap`, `select_layout_mask`, footprint-aware `scatter`,
`place_assembly`, and `replace_locations`. They edit the same Forge world
drafts as existing terrain and placement commands. See the [procedural
worldbuilding guide](../docs/systems/forge-procedural-worldbuilding.md) for
native height units, raster placement, constraint behavior, repeated
assemblies, and a four-region publication and capture example.
