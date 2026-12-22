# Eldoria Worldbuilding Studio

A dedicated Linux content workspace for the existing Forge and ElForge installation. Python 3.10+ and the Forge runtime libraries are required. The artist works entirely in the external directory. The editor keeps its current project, builder name and private journal.

## Install or refresh from the engine checkout

Build both programs from the same revision. Back up the private host state with the editor stopped before upgrading it. From the checkout root run

    python3 tools/worldbuilding/install.py

This stages a private copy of build/qualification/bin/forge and the artist tools in ~/Eldoria-Worldbuilding, bound to the checkout's content project and ~/eldoria-studio-test/forge.sock. Use --forge, --directory, --project or --socket for other paths. No host is needed during installation. A new directory is created with mode 0700. Use a fresh --directory if the default already contains an older, unmanaged setup. Rerun the same command after rebuilding. Installation checks for edited tools before refreshing and leaves sessions, user recipes, projects, references and captures in place. Keep local changes out of managed tool files. The installer refuses to repoint an existing workspace to another project.

## Verify the installation on a disposable project

From the engine checkout, use the following command with a newly built CLI. The test starts a temporary service, creates an independent two-region map, validates a route, renders two original assets, commits only the map, reinstalls and verifies recovery. It uses a synthetic 317 cache and a temporary socket. No connection to your regular host is required.

    python3 -B tests/forge/live_worldbuilding.py build/qualification/bin/forge

## Create with the existing host

With ElForge already hosting, run

    cd ~/Eldoria-Worldbuilding
    python3 studio.py check
    python3 studio.py start

The start command connects and launches an installed Codex CLI with this directory as its working folder. Alternatively open this directory in your preferred agent editor. A new agent should read AGENTS.md and use `python3 studio.py connect`. Run `python3 studio.py --help` for a quick index. An initial prompt to try is “Read AGENTS.md and art/BRIEF.md. Run the visual study in an independent draft and leave it for my review.”

The wrapper delegates discovery and commands to the bundled Forge client. For instance

    python3 studio.py find river
    python3 studio.py show world.set_shape
    python3 studio.py status
    python3 studio.py live project list family=location name=tree first=0 last=1023 limit=8
    python3 art/board.py build

The first three commands are read-only. Catalogue lookups also work without a running host. Live calls automatically join or resume the agent. Use `python3 studio.py --agent props connect` and the same --agent option on every subsequent command for a second artist. ELDORIA_STUDIO_AGENT supplies the default slot. The slot defaults to main. Reuse a slot across sessions to retain document ownership and avoid exhausting the host's reserved agent names. Never assign the same slot to concurrent artists. For agents that filter environment variables, pass the slot explicitly.

## Controls and limits

- The CLI sends a stored token only to the configured private socket. A session is bound to the project path, source fingerprint and native profile. A changed journal can require recovery. Preserve the original session and use another folder for a different project lineage.
- New maps require document=true. The wrapper allows explicit project commits. Hosting, session creation by hand, coordinator export and release preparation are excluded. Use a fresh file inside the workspace for capture and export. Automatic retries of mutations are disabled. Inspect before retrying with the original request ID.
- This is workflow separation. It is not a security sandbox. The host still has access to its journal and project. For enforced isolation, restrict the agent's write access to this directory and allow access to the operator's Unix socket. Keep the publisher and release credentials separate. Do not share the .studio/ directory or upload a used installation.
- The authoring target is still the active native profile. This installer does not convert caches or grant support for other revisions.
## Batch 90 environment workflow

Use **References** in ElForge for local review. Use **Tools → Camera bookmarks** on a model or map to save the framing. Each bookmark is a Forge request in `work/cameras/NAME.json`. The board and camera files stay in the artist workspace. Existing images, reviews and agent sessions survive a tools refresh.

1. Use `python3 studio.py show world.grade_corridor` to plan paths and rivers. For an existing draft, inspect a contour command before applying it. The `command` field takes the whole operation object. The editor equivalent is **Procedural tools → River / path → Preview contour**. Preserve existing overlays unless the brief calls for replacing them. Inspect both banks, bridge flags and paths across region seams.
2. Use **+ Organic mesh** on a model or `python3 studio.py show model.organic`. Save seeds and dimensions alongside the art brief. `art/examples/grove.batch.json` contains three different trees, a rock cluster, a crown and a sweep. Use the array on a fresh model with `live batch`. For a single prop, copy one command to your own file and center its base. Native geometry is in units of 1/128 tile. Inspect `model_native` with the options you intend to use. Check U clamping, maximum colour changes, position rounding and UV error before accepting the conversion.
3. Stage new assets together using the procedure below. Keep member file revisions current. Verify the actual lighting, camera distance, supports and collision in the target scene.
4. Commit only the reviewed member file at the reviewed revision. Verify the committed fingerprint against the preview. Publication remains an operator action.

### Link scenery before committing

In ElForge, open **Project changes…**. Choose a texture, model, location definition and map you control, or a consecutive subset. Enable **Link selected scenery** and check the target mesh, absolute tile, source plane and quarter turns. The convenience controls texture every face of the named mesh, replace the location model list with one model and place shape 10. Edit definition size and solidity on its own tab. **Preview selected** and **Commit selected** build the same commands from the current selection. Closing the popup does not add the commands to the individual drafts. Recheck selection and links before committing.

A linked preview appears in **Project changes…**. **View** renders a snapshot around the selected tile, or an overview when the tile is outside the map. Use **Audit** for the first findings. **Gameplay → Linked preview** selects the native scene for the next playtest. Pick a walkable spawn and use **Play Here**. The tab takes its own snapshot. Start a new tab to test later changes. **Close preview** releases the temporary candidate and keeps the drafts.

For Codex, `live preview_set REV FILE` takes the exact member array accepted by `live commit_set REV FILE`. REV is the current native commit revision. Use an existing map with pending changes or include a placement in its member. The following example assumes active drafts named garden, paving, slab and tile, a mesh named Slab and a tile inside garden. Supply actual revisions, generations and native conversion options.

```json
[
  {"draft":"garden","revision":1,"generation":0,"commands":[
    {"type":"place","definition":{"ref":"paving","kind":"location"},"anchor":[3237,3232,0],"shape":10}]},
  {"draft":"paving","revision":0,"generation":0,"commands":[
    {"type":"definition.set","fields":{"name":"Paving","models":[{"id":{"ref":"slab","kind":"model"},"type":null}],"solid":false,"impenetrable":false}}]},
  {"draft":"slab","revision":0,"generation":0,"commands":[
    {"type":"select_geometry","mesh":"Slab","element":"face","query":{"type":"all"},"save_as":"surface"},
    {"type":"retexture","selection":"surface","texture":{"ref":"tile","kind":"texture"},"prepare_native":true,"fit_missing_uvs":true}]},
  {"draft":"tile","revision":0,"generation":0}
]
```

Save the reviewed array as `recipes/garden.json`. In the following example set `rev` from status and `id` from the preview receipt. Replace the example tile, region and profile with verified values.

```sh
python3 studio.py status
python3 studio.py live preview_set "$rev" recipes/garden.json
python3 studio.py live project preview "preview_id=$id"
python3 studio.py live inspect garden audit "preview_id=$id"
python3 studio.py live inspect garden validate "preview_id=$id"
python3 studio.py live capture garden captures/garden-01.png region=12850 plane=0 view=orbit distance=9 'focus_tile={"x":3237,"y":3232,"source_plane":0}' "preview_id=$id"
python3 studio.py live playtest start working=true "preview_id=$id" x=3236 y=3232 plane=0
```

Each preview uses the committed cache plus only the chosen native members. The working gameplay profile is chosen separately at launch. Inspect temporary IDs through `live project asset` or `assets` with the same `preview_id`. Map queries accept `preview_id` for tile, regions, placements, contour, path, audit and validate. The snapshot contains native placements. Draft-only groups and editor annotations remain on the original document.

- The receipt reports the base and candidate fingerprints, dependency names, explicit extra command counts, member revisions and temporary identities. Keep those identities inside the preview. Preserve symbolic references for commit.
- Changing a member marks the scene dirty. The next inspection, capture or new playtest rebuilds it. A failed rebuild is an error. Review again after editing, including any changed member commands or options. Refresh the file and stage again before committing. A stale commit fails.
- Each owner can stage one scene at a time with 1–32 members. The host permits four simultaneous scenes. Each uses a private copy of the native cache. The owner and local editor can inspect or close it. A successful replacement, a member handoff or abandonment, any native project commit, and a host restart invalidate the old handle. `live preview_clear ID` drops it explicitly.
- The audit checks loaded regions on one plane using runtime collision footprints. For shape 10/11 it compares transformed render vertices with interpolated terrain. A default tolerance of two height ticks allows a small ground overlap. A buried or floating warning is an estimate. Interlocking foundations, deliberate overhangs and details can produce warnings. Inspect the picture and walk the route. Check `missing_models`, `outside_vertices` and `incomplete` before trusting a clean result. Use `contact=false` for footprints only. Follow `next_offset` until null.
- When approved, use `live --id UNIQUE commit_set REV FILE --compact` to return just the added assets on incremental commits. This does not shorten the durable receipt. Verify the returned fingerprint and committed asset readback. An authenticated replay with the same ID, revision and file without the display flag returns the full receipt.

### Capture and inspect efficiently

For multiple synchronous calls from the installed workspace, use the Python client. It checks the pinned host identity, starts one local Forge process, and reuses the same session and connection for sequential calls. The CLI accepts one live argument array per line via `forge live stream`. Studio reserves the raw stream for its client to keep the normal output and session checks. After a lost reply check status before retrying a write with its original ID.

```python
from studio import Studio

with Studio() as forge:
    print(forge.name)
    status = forge.live("status", "--compact")
    print(status["commit_revision"])
    # Use actual asset IDs, map name and previously saved camera names.
    print(forge.assets("location", [1, 2], ["fields"], view="committed"))
    print(forge.inspect("garden", "audit", plane=0, limit=10))
```

`assets` accepts 1–64 IDs in one family and up to 32 top-level field names. `live` replies include client time in microseconds. Synchronous project and inspection calls also report workspace wait, read and status time. Capture replies report scene, render and PNG time. Waiting for a playtest tick uses a separate bounded polling connection.

```sh
python3 studio.py views garden captures/pass-01 approach bank "preview_id=$id"
python3 studio.py live playtest camera "tab=$tab" orbit_yaw=0.65 orbit_pitch=0.55 distance=12
python3 studio.py live playtest inspect "tab=$tab" radius=2
python3 studio.py route "$tab" captures/walk-01 recipes/route.json
```

`views` accepts 1–32 distinct bookmarks and a fresh folder. It stores the inputs and metadata beside each PNG, then writes index.json after all revisions match. To reproduce a player view, save the `capture_camera` object returned by playtest inspection as a bookmark. The static capture omits actors and UI. Use playtest capture to record those.

A route is a JSON array of 1–64 named stops, for example
`[{"name":"landing","tile":[3236,3232,0]},{"name":"water","tile":[3236,3231,0],"blocked":true}]`.
Choose coordinates from the actual scene. Use a focused, agent-controlled play tab. The runner checks arrival on a new confirmed walk sequence, waits only from observed ticks, and records frame ticks and screenshots. A blocked step checks the loaded collision flag within 12 tiles without issuing a walk. A client refusal, timeout or unloaded tile never qualifies as a successful blocker check. Inspect route.json on failure. The runner leaves control with the same agent.
