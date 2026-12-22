# Find a Forge tool

Inside the installed Studio use `python3 studio.py find river bank`,
`python3 studio.py show world.set_shape`, `python3 studio.py status` and
`python3 studio.py status village`. Use `python3 studio.py live` for live actions.
The following examples also show the underlying Forge CLI.

Start offline. The installed executable supplies the same command descriptors for a single result and the full `forge catalogue`. No cache, session or source checkout is needed for these lookups.

```sh
forge catalogue find river bank
forge catalogue show world.set_shape
forge catalogue find taper silhouette
forge catalogue show model.deform
forge catalogue show live.asset.new
forge catalogue show fields.location
forge catalogue show capability.region
```

`find` ranks words by command name, related tasks, parameters and descriptions. It returns up to 16 matches with `key` and `summary`. If `next_offset` is non-null, repeat the search with `--offset N` using that number. Search omits disabled direct cache writes. `show` requires an exact key. Examples use sample names, IDs and revisions. A recipe descriptor contains an example envelope. A live batch takes only its `commands` array. Resolve required meshes, selections and references in your draft first.

| Goal | Try `forge catalogue find` with | Inspect a descriptor with `forge catalogue show` |
| --- | --- | --- |
| Fit a winding shoreline before applying it | `winding contour` | `live.inspect.contour`, `world.grade_corridor` |
| Author a tapered trunk, crown or stone | `organic` | `model.organic`, `model.project_uv` |
| Link a new mesh, location and map | `preview dependencies` | `live.preview_set`, `live.project.preview`, `live.preview_clear` |
| Find overlapping, floating or buried props | `contact audit` | `live.inspect.audit`, `live.inspect.placements` |
| Match player framing in a later capture | `camera` | `live.playtest.camera`, `live.capture` |
| Shape a hillside around a stream | `river slope` | `world.terrain_profile`, `world.grade_corridor` |
| Break up a straight shoreline | `diagonal shore` | `world.paint_overlay`, `world.set_shape`, `world.rotate_surface` |
| Build a grove with varied spacing | `forest spacing` | `world.scatter`, `live.project.list` |
| Soften the outline of a roof or trunk | `boxy silhouette` | `model.bevel_faces`, `model.bridge_loops`, `model.deform` |
| Diagnose a missing surface | `invisible winding` | `model.flip_normals`, `model.project_uv` |
| Check a route across two regions | `seam collision` | `live.inspect.tile`, `live.inspect.path`, `live.capture` |

## Check the running editor

With `ELDORIA_FORGE_SOCKET` set to the intended host, run `forge live status --compact`. Verify `project`, `profile` and `source_snapshot` before joining. Check `drafts` for region claims, `active_documents` against `max_active_documents` and `publication.bytes` against `publication.max_bytes`. Full `forge live status` also includes retained events, operations and commits.

For a new map, use a unique draft name and `document=true` for **each** region creation, copy or import. For existing regions see `forge catalogue show live.open`. Use `forge live status --compact draft=village` to check the owner, region IDs, revision and generation of a specific document. To extend an independent map across a boundary, supply the same map name and current revision in the next request.

```sh
python3 studio.py live --id ridge-west asset new ridge family=region id=20560 document=true
python3 studio.py status ridge
# Replace REV with the revision observed above. Check that the next region is unused.
python3 studio.py live --id ridge-east asset new ridge family=region id=20816 document=true revision=REV
```

These are synthetic fixture coordinates. Pick unused region IDs, new request IDs and a unique document name for your own work.

## Recover from a failed edit

- **Claim conflict.** Check the owner and the target regions. Choose free regions for unrelated work. For a shared edit, see `forge catalogue show live.request_handoff`. Wait for approval, then reread the revision and generation.
- **Stale revision.** Inspect the current draft and selection before rebuilding the command. Use the returned revision and pass `--generation N` before the live action on a guarded write.
- **Terrain or collision mismatch.** Inspect both sides of the seam, including the corner heights, flags, placement footprints and effective movement planes. Capture the result from above and at ground level. Verify the route again after correcting the surface.
- **Native model rejection.** See `forge catalogue show live.inspect.model_native`. Compare strict conversion with one explicit option at a time. Check the measured changes and rendered result before reusing options in a project commit.
- **Document capacity.** Save a checkpoint for work in progress. Saving keeps its slot. Commit only completed, validated work you own. Abandon only deliberately disposable drafts because abandonment also removes their saved checkpoints.
