# Live Forge

Live Forge keeps the typed authoring sessions open in a local service. The
CLI submits individual commands or batches using the same targets, fields
and validation as file-based recipes. [ElForge Live Studio](elforge-live-studio.md)
follows agents and displays updated world and asset drafts in one viewport.
For editing and handoff, [launch the hosted workspace](elforge-live-studio.md#host-an-editable-workspace).
The external service example below provides a read-only monitor.

For an unfamiliar cache, use the [standalone profile check](cache-profiles.md)
before starting a host. The storage verifier never edits a project.

For posed NPC picking, per-occurrence model edits and native inspection,
see [Editing one NPC component](elforge-npc-components.md).

Inspect [model geometry, pixel masks and conversion previews](elforge-model-and-pixel-tools.md)
at the displayed revision. Use the same camera settings for captures and picks.

## Start a shared workspace

Build `eldoria_forge_cli` and `elforge`. Use the same native cache and
project directory in the service and ElForge. Keep the journal outside
the native cache.

```sh
export PATH="$PWD/build/development/bin:$PATH"
forge live serve /path/to/cache /path/to/private-live-state world-builder /path/to/project
# In a second terminal
elforge --cache /path/to/cache --project /path/to/project --live
```

The default endpoint is `$XDG_RUNTIME_DIR/eldoria-forge/live.sock`. Without
an XDG runtime directory, Forge uses `/tmp/eldoria-forge-<uid>/live.sock`.
For a named workspace, set `ELDORIA_FORGE_SOCKET` in every client and in
the service. Its parent directory must be owned by the current user and
private (mode 0700). The socket itself uses mode 0600 and accepts the
service user's local connections. The service has no TCP listener.

A connection accepts multiple sequential requests. Each frame starts with
two 32-bit big-endian lengths for its UTF-8 JSON document and optional
binary attachment. Requests have an empty attachment. After a disconnect
or an idle timeout, reconnect with the same session token. Retry an
interrupted mutation with its original request ID and arguments.

In the first Zed agent terminal, join as the world builder. Repeat the
join in the other terminals with distinct names. Store each token in
that agent's environment and reuse it after a disconnect. The CLI
recognizes the service endpoint and token from the environment.

```sh
export ELDORIA_FORGE_SESSION="$(forge live join world-builder --token-only)"
forge live open camp world 'regions=[12850,12851,13106,13107]'
forge live --id hill-1 apply camp 0 raise 'area={"x":3237,"y":3232,"width":1,"height":1,"plane":0}' strength=0.0625
forge live inspect camp tile x=3237 y=3232 plane=0
forge live capture camp camp.png region=12850 plane=0 view=orbit
```

The last positional number before the command is the expected draft
revision. Successful operations return the new revision. A conflict
returns the actual revision so the caller can inspect and decide how
to proceed. Use `--id` when an operation may need to be retried after
a lost response. Retry that ID with identical arguments to recover an
accepted result. New commands need new IDs. `forge live leave` marks the
agent away and retains its token. `forge live status` includes draft
owners, revisions, agent activity and operation states.

An architecture builder can author and share a model without owning the
world draft.

```sh
export ELDORIA_FORGE_SESSION="$(forge live join architecture-builder --token-only)"
forge live open cabin new_model
forge live apply cabin 0 primitive kind=cube name=Cabin 'size=[96,64,80]'
forge live deliver cabin 1 quantize_colour=true
```

A materials builder can author a texture and deliver it for later floor
or model steps. The same session can author separate vegetation models,
location definitions, frame sets and sequences.

```sh
export ELDORIA_FORGE_SESSION="$(forge live join nature-builder --token-only)"
forge live open leaves new width=64 height=64 'fill=[38,92,48,255]' 'destination={"type":"texture"}'
forge live apply leaves 0 select_rectangle save_as=vein 'bounds=[0,4,64,3]'
forge live apply leaves 1 fill selection=vein 'colour=[84,128,62,255]'
forge live deliver leaves 2
forge live open leaf_floor new_definition family=floor
forge live apply leaf_floor 0 definition.set 'fields={"name":"Leaf litter","textureId":{"ref":"leaves","kind":"texture"},"overlay":true,"occlude":false}'
forge live deliver leaf_floor 1
forge live open planting new_definition family=location
forge live apply planting 0 definition.set 'fields={"name":"Camp shelter","models":[{"id":{"ref":"cabin","kind":"model"},"type":null}],"width":1,"length":1,"solid":false,"impenetrable":false}'
forge live deliver planting 1
```

After delivery, the world builder can use the location's symbolic name.
The publication resolver substitutes the actual native ID. The exported
plan preserves the reference and resolves it again against the candidate.

```sh
forge live apply camp 1 place 'definition={"ref":"planting","kind":"location"}' 'anchor=[3237,3232,0]' shape=10
forge live apply camp 2 paint_overlay 'area={"x":3237,"y":3232,"width":2,"height":2,"plane":0}' 'value={"ref":"leaf_floor","kind":"floor"}'
forge live export camp camp.recipe.json
forge live export camp camp.symbolic.json --symbolic
forge live deliver camp 3
forge live export-plan camp.plan.json
forge /path/to/marked-disposable-cache inspect-plan camp.plan.json
forge live status
```

The world builder commits the third world revision above. The next edit
starts on revision 4 with the committed terrain as its baseline. Use the
returned project `commit_revision` with `forge live prepare_release REVISION`
to request review. See [project commits and releases](forge-project-releases.md)
for linked `commit_set` requests, `compensate`, recovery and the separate
human publishing process.

## Transfer a draft or region

Start [ElForge as the host](elforge-live-studio.md#host-an-editable-workspace)
for manual editing alongside agent work. Use the socket from that host for
all CLI clients. Each agent joins under its own name. The editor keeps its
own identity in the journal, including when resuming an older project where
the builder was called `editor`. Keep the original world builder name when
reopening the journal. Back up the private state before upgrading all clients.

Read `forge live status` before changing ownership. Each draft reports its
`owner`, `revision`, `generation`, `shared` flag and region reservations. The
owner can pass control to another participant who has joined. The local
operator can take control from the displayed revision. The designated
builder can claim a whole agent draft if it has not been displaced from it.
A reserved region can be transferred by the current controller or the local
operator. An agent cannot claim the operator's draft.

For example, suppose Codex owns a draft named `guard` at revision 1 and
generation 0. The artist has already joined.

```sh
# Codex delegates its draft.
forge live --id pass-guard take_over guard 1 0 assignee=artist
# In the artist's terminal, check the new values before writing.
forge live status
forge live --generation 1 apply guard 2 definition.set 'fields={"name":"Lookout"}'
```

A successful transfer increments both counters and preserves the document
and transaction history. When the first manual edit transfers control, the
edit and transfer share one revision and journal entry. A failed edit leaves
ownership unchanged. Reading or selecting a draft never takes control.

Use `--generation N` before the verb for single-draft writes after a handoff.
For `commit_set`, include `"generation": N` in each affected member. Clients
that omit the field work on generation zero. Forge validates the revision
and authority at execution, including queued delivery and project commits.
A retry with the original request ID and identical arguments returns the
original receipt if the operation already succeeded.

Watch `forge live events CURSOR` for `type=handoff` and check the participant's
`last_handoff` in status after reconnecting. On `action=stop`, stop submitting
changes to the named draft or region and drop pending edits for that scope.
Leave unrelated jobs running. A displaced owner loses shared write access
to that draft until control returns. Other participants retain access to a
shared draft. After any conflict, read the latest state and inspect the
changed content before deciding on a new edit.

For a reserved region, append `region=13107` to the transfer command.
A regional handoff leaves the world owner and other reservations intact.
The world has one revision and generation, so clients working elsewhere in
it must also refresh those counters. Forge checks the native regions changed
by an entire transaction, including undo, redo and cross-border edits.
Return active reservations to the world owner before committing the whole
world. Project commits and publishing remain separate operations.


## Live feedback and recipes

`forge catalogue` describes the available typed commands. Live values
accept JSON as well as bare strings for names and options. Fields can
also come from a single `@fields.json` object. Use
`forge live batch DRAFT REV commands.json` to execute a JSON array of
typed commands as one atomic revision. An invalid command rolls back
the whole batch. `forge live inspect DRAFT validate` runs the draft
validator. World queries include `regions`, `tile`, `placements` and
`path`. `forge live pick DRAFT X Y` uses the shared capture picking
path. `--async` returns an operation ID for captures, picking,
validation and delivery. Retrieve its result with
`forge live wait OPERATION [PNG]`.

### Shared definition authoring (Explorer and agents)

Use `forge live status` to discover a shared definition draft by its target.
Do not create a second independent draft for the same native asset. Use the
current revision from `forge live inspect DRAFT summary` when submitting a
field edit. For example, if the current revision is 3:

```sh
forge live inspect definition-npc-9 definition_original basis=draft
forge live inspect definition-npc-9 definition_native
forge live apply definition-npc-9 3 definition.set 'fields={"scaleX":160,"scaleY":160}'
```

See [specialist tools](elforge-specialists.md) for `live reset_definition`,
its draft and source baselines, binary queries, widgets, fonts, MIDI and aliases.

The native query returns round-trip-verified encoded bytes and the revision
that produced them. It is a draft encoding, not an address in the source
cache. The original cache remains immutable. The graphical inspector calls
the same revision-checked Forge apply and history operations; its local
snapshot and drag previews are temporary presentation data. NPC scale
uses 128 as its baseline, with the X/Z axes sharing one native field;
uniform scale changes both fields in a single transaction. Mesh move,
rotate and scale use native geometry coordinates. Camera orbit, viewport
layout and selection are presentation preferences, not authoring changes.

If a revision is rejected, inspect the new revision and make a deliberate
new edit; do not automatically rebase a replacement or a gesture. A busy
host queues one unchanged editor transaction, which is submitted only
against its original expected revision. Accepted transactions are
journaled and recoverable under the same live state directory. Undo and
redo respect the draft's history policy (personal by default). Delivery
seals the draft; explicit publication still follows the existing project
workflow.

In Live Studio, use the wheel to zoom, drag to orbit and middle-drag
to pan. Hover a pane and use WASD and Q/E to move its free camera.
**Follow camera** uses the most recent terrain or placement anchor.
F8 resumes Follow in a hosted editor and toggles the external monitor.

The live service accepts the [procedural recipe commands](forge-procedural-worldbuilding.md)
through the same `apply` and `batch` operations as other world edits.
For example, generate a small area in an open world draft from revision 0.

```sh
forge live apply camp 0 terrain_profile \
  'area={"x":3236,"y":3231,"width":8,"height":6,"plane":0}' base_ticks=32 \
  'noise={"seed":26,"wavelength":4,"amplitude_ticks":2}'
```

The private `journal.jsonl` records accepted requests, their IDs, owner,
parameters, result, duration and revision. It also records rejected
mutations. Restart the service with the same cache snapshot, state
directory, project and world builder to recover. ElForge retries its
connection and retains its last successful frame. The service accepts
persistent work from multiple owners, with revision checks at commit.
One workspace serializes draft commits, while preview rendering uses
an immutable scene snapshot on its owning thread.

Ordinary edits reuse draft selections, model data, Stores and world
regions. World preview invalidation follows changes reported by the
authoring session, including seam neighbors. It reuses unaffected
region geometry and caches model uploads in the capture renderer.
Explicit delivery runs the normal publication plan in a private cache
copy and rebuilds dependent sessions there. This is the point where
dependency changes can require replay. Live mode accepts self-contained
recipes. [Asset actions](elforge-asset-actions.md) stage local imports in the
journal and write exports on the client. Standalone commands remain available
for path-based imports, diagnostic image bundles, validation and checkpoint export.

## Diagnostics

Use `forge diagnostics summary` or press **F9** in ElForge live mode to
inspect the diagnostic stream. The [Forge diagnostics guide](forge-diagnostics.md)
covers the event schema, filtering, agent annotations, retention and
portable exports.


## Project reads and document identity

After joining a live workspace, inspect existing native IDs without opening
drafts. Substitute IDs and ranges from the current cache.

```sh
forge live project list family=npc first=0 last=199 limit=50
forge live project asset family=npc id=0
forge live project asset family=npc id=0 view=committed
forge live project asset family=npc id=0 view=source
forge live project uses family=model id=0 search_family=npc first=0 last=199 limit=50
```

The default `view=working` layers encodable edits over delivered assets
and the immutable source. `committed` omits working records and `source`
reads the original cache. Check `diagnostics` for records that could not
be encoded. Compare `profile`, `source_snapshot` and `project_revision`
when combining read results. Use the draft's own `revision` for writes.
A `uses` search covers one family and at most 1,024 candidate IDs.
Its response reports partial coverage and the requested scope. Page
through relevant ranges before deciding whether to change a dependency.

An existing native document is keyed by profile, source snapshot, family
and native address, including a sprite's archive, member and frame.
Read `draft`, `revision`, `document_id` and `reused` from every successful
`open`. Address the returned draft name in subsequent commands. A second
name is only a proposal and does not create an alias or transfer ownership.
Private drafts reject competing opens. New assets and explicit copies
have independent temporary identities. Inspect these by draft name until
delivery. A world has one document across regions. Its designated builder
uses `expand_world` with the observed revision to add regions.

`forge live status` reports `active_documents`. Reopening a native document
works at the 32-document limit. Sealed drafts retain their history and
release their slot. Closing an asset tab can keep its draft or explicitly abandon it.

## Explicit asset document checkpoints

Model, definition, indexed image and native frame-set clients can opt into editor-style working copies:
```sh
forge live open working-model new_model shared=true document=true
forge live save_document working-model REVISION
forge live discard_document working-model REVISION
forge live abandon_document working-model REVISION
```

Apply commands normally between Save operations. The recovery journal
records accepted operations. Only committed records appear in release plans. Discard removes an unsaved new document
or restores its checkpoint; a removed draft name cannot be reused.
Save, discard and abandon are owner-only and revision checked. Abandon
permanently removes the entire uncommitted asset (including checkpoints and
collaborator changes); it does not undo committed content or remove world
drafts. It releases the active draft slot and invalidates the working cache. Discard rejects
collaborator edits since the checkpoint instead of silently erasing them.
Existing live drafts keep their semantics until their owner explicitly
saves a document checkpoint. Deliver commits to the project independently.

Images and frame sets now participate in shared apply, revision checks,
history policies, undo/redo and document checkpoints. For example:
```sh
forge live open texture-work texture id=0 shared=true document=true
forge live inspect texture-work image_native
forge live open motion frame_set shared=true document=true
forge live inspect motion summary
forge live inspect motion frame_native
```
`image_native` returns standalone native data and index streams (the index
pointer is relocated when committed), with optional `quantize=true`.
`frame_native` returns the encoded frame file. Frame summary includes
skeleton groups, frame delays and transforms. Save alone does not export
models, images or frame sets; deliver them explicitly before project publication.

## Discovery and permission checks

Read `forge catalogue` before starting a draft. In version 1,
`live_draft_capabilities` uses the same family names as `targets`.
The `shared` and `document` flags say which options a family accepts.
Both options default to false on open. Live recipes must be self-contained.
A target that reads an external file still requires a standalone workflow.
A map is an ordinary, independently owned document when opened with
`document=true`. A document claims one to sixteen native regions and no two
active documents may claim the same region. The older unscoped `world` draft
is retained for journal compatibility; it remains restricted to the designated
builder or editor. Do not extend the legacy draft when creating a new area.
After all existing edits are committed and there is no redo history, the
owner can choose **Drafts → Maps → world → Release clean legacy world**
(or `forge live abandon_document world REVISION`). This releases only
the old document's claims; its committed regions remain in the project.
Open those regions as separate map documents afterward. A pending legacy
draft cannot be released this way.

### Independent map workflow

```sh
forge live asset new blackthorn family=region id=4132 document=true
forge live open village world 'regions=[9267]' document=true
# To add an unused region to the same map, use its name and current revision:
forge live asset new blackthorn family=region id=4388 document=true revision=1
# Or include existing native regions in an open map:
forge live expand_world blackthorn 2 'regions=[4389]'
# Read current revision after applying terrain/placement transactions:
forge live inspect blackthorn validate
forge live deliver blackthorn 3
```

Use `document=true` for native region import and copy as well. A copy
captures the source's native pair into the new document; it does not acquire
the source region. The document's name, owner, revision, generation and
`target.regions` are in `live status`. Read `max_active_documents` and
`active_documents` before planning a large build (128 active documents).
A project commit can still contain up to 32 named drafts per transaction.
For a multi-region project, group neighboring regions before cross-border
terrain or collision edits. Independent documents don't merge overlapping
seam dependencies; working-snapshot diagnostics must be resolved before
playtesting a partial view.

ElForge opens an existing map document by region, or starts a separate map
when editing an unclaimed region. **Drafts → Maps** lists both old and new
documents and each region; **Include selected region** extends an owned map.
Map saves checkpoint the draft; project delivery commits only that named
map (all its included regions), without publishing the cache. The map remains
open on its clean committed baseline. Abandon releases its claims without
removing committed content. Use explicit handoff where control is needed.

A participant can request ownership via
`forge live request_handoff blackthorn REVISION GENERATION`. The request
appears in **Drafts → Handoff requests** for the owner to review and approve.
It never transfers control automatically. Requests are temporary and expire
on draft revision/generation changes or host restart; refresh and request again
if necessary. The previous manual handoff commands remain supported.

All six operations below take the draft name and its current revision.
The examples assume generation zero.
Use the returned revision for the next edit. After a conflict inspect the
current state before deciding whether to retry.

| Example | Access and effect |
|---|---|
| `forge live undo sword 3` | Moves back one transaction subject to the history policy. |
| `forge live redo sword 4` | Reapplies the next transaction subject to the same policy. |
| `forge live history_policy sword 5 policy=owner_only` | Owner only. The default `personal` allows the transaction author. `collaborative` allows any editor on a shared draft. |
| `forge live expand_world town 2 'regions=[13107]'` | World owner only. Supply at least one region ID in 0–65535. Up to 16 distinct regions can be open. |
| `forge live reservations town 3 enabled=true` | World owner only. Toggles enforcement and retains assignments. |
| `forge live reserve_region town 4 region=13107 assignee=builder` | World owner only. Assign an included region to a known participant. Use `assignee=null` to release it. |

Reservations protect their affected regions. The world owner can keep
editing elsewhere. See [transfers](#transfer-a-draft-or-region) for handoff
and generation checks. Saving, discarding and delivering remain owner operations.
A saved draft still needs its own project workflow before publication.

### Reviewing parity

Run the following checks from the source root after a qualification build.
The socket tests use temporary files and require a local Unix listener.

```sh
forge="$PWD/build/qualification/bin/forge"
out=$(mktemp -d)
python3 tests/forge/catalogue_coverage.py "$forge" --report "$out/forge.json"
python3 tests/elforge/ui_action_inventory.py --forge "$forge" --report "$out/ui.md"
python3 tests/forge/live_shared_documents.py "$forge" image
python3 tests/forge/live_shared_documents.py "$forge" frame
python3 tests/forge/live_project.py "$forge"
python3 tests/forge/live_specialists.py "$forge"
python3 tests/forge/live_commit.py "$forge"
python3 tests/forge/live_handoff.py "$forge"
python3 tests/forge/live_map_documents.py "$forge"
```

The catalogue test compares the running CLI with the reviewed Batch 66
recipe, target, action and definition field inventory. Review any change
to the expected set. The UI test compares literal input sites with stable
operation IDs in `tests/elforge/ui_action_inventory.txt`. It detects
unregistered controls, stale markers and missing catalogue entries.
Handler changes, dynamic controls and new widget helpers need a separate
review. A matching name leaves actual behavior to the workflow tests.

The CLI and live protocol have a few intentional differences.

- `live batch` sends a single `apply` request. `live serve` starts the host.
- The service answers an internal `diagnostics-location` lookup used by the diagnostics CLI.
- Standalone `adopt-registration` advances the world workspace head from a validated staging area. It remains separate from live editing.
- The author CLI disables `commit`, image `duplicate` and `publish-plan`. Final installation requires a separate account and an interactive permission check.

## Gameplay profile authoring

Native definitions and game rules are separate. The live host exposes a
profile-scoped gameplay document through the same authenticated Workspace
API used by the desktop and CLI. First open pins the selected world profile's
original gameplay and appearance JSON together in the Forge recovery journal.
No source manifest is overwritten. Gameplay revisions are independent of the
native cache transaction revision; committed native IDs are references.

Example:

```sh
forge live gameplay open world=eldoria profile=melee
forge live gameplay inspect world=eldoria profile=melee
forge live gameplay apply world=eldoria profile=melee revision=0 \
  'commands=[{"type":"npc.upsert","rule":{"id":700,"health":35,"max_hit":3},"appearance":{"id":700,"native":2266,"attack":2197,"block":2198,"death":2199}}]'
forge live gameplay undo world=eldoria profile=melee revision=1
forge live gameplay redo world=eldoria profile=melee revision=2
forge live gameplay commit world=eldoria profile=melee revision=3
```

Use the observed revision and native IDs, not the illustrative values. Inspect
returns the working and committed manifest pair; status lists open profiles
under `gameplay_documents`. Embedded presenters can send `op=gameplay` via
`Workspace::run` with their local editor session. The creator owns the profile;
owner or local editor may transfer authority via `take_over` with the observed
revision and optional joined `assignee`. Reads are authenticated.

`apply` accepts 1–128 typed commands per transaction:

| Command | Fields besides type | Meaning |
| --- | --- | --- |
| item.upsert | rule, appearance, optional equipment | Replace an item, its native binding and its weapon stats together. |
| item.remove | id | Remove a gameplay item and its stats. Clear all starter, loot and skill references first or in the same transaction. |
| starter.set | item, quantity | Set the total starter quantity by gameplay item ID. Zero removes an existing starter. |
| npc.loot | npc, loot | Change only the drop. Use an object with item and quantity or null to clear. |
| npc.upsert | rule, appearance | Insert or replace entire paired NPC rule and appearance (same gameplay ID). Omitted optional fields use existing defaults. |
| npc.remove | id | Remove rule and binding; remove its spawns in the same transaction or beforehand. |
| spawn.add | npc, tile, optional facing | Add gameplay NPC ID at absolute effective-plane tile [x,y,plane]. |
| spawn.remove | npc, tile | Remove that exact occurrence. |
| spawn.move | npc, tile, destination | Move the exact spawn to a new effective-plane tile; retain facing. |
| spawn.duplicate | npc, tile, destination | Copy the spawn to a different tile; retain facing. |
| spawn.face | npc, tile, facing | Set the initial direction, 0–7 clockwise from north (default 4, south). |

A spawn's authoring identity is gameplay NPC ID plus its absolute home tile.
Only one spawn may occupy a tile per effective plane. Moves and duplicates
are atomic and undoable; no native scenery placement is created. For example,
substitute a current profile revision and valid home coordinates:

```bash
forge live gameplay apply world=eldoria profile=melee revision=11 \
  'commands=[{"type":"spawn.add","npc":2,"tile":[3201,3201,0],"facing":2}]'
forge live gameplay apply world=eldoria profile=melee revision=12 \
  'commands=[{"type":"spawn.duplicate","npc":2,"tile":[3201,3201,0],"destination":[3203,3201,0]}]'
```


Rules use the existing server fields: health, defence_level, stab_defence,
attack_roll, max_hit, attack_ticks, retaliation_ticks, leash, wander_radius,
wander_ticks, death_ticks, respawn_ticks and optional loot (item, quantity).
Appearance uses existing native, attack, block and death bindings. Gameplay IDs
need not equal native IDs. Authoring validates the paired NPC documents before
acceptance; undo/redo operate on whole command groups. Commit checkpoints the
pair inside the workspace, resets pending history and increments the gameplay
commit revision. Revert restores that committed pair. A profile permits 63
pending transactions; the host permits 16 profile documents.

**Runtime integration.** A gameplay commit saves the profile inside the
workspace. ElForge can now start a [private playtest](elforge-documents.md#playtest-tabs)
from that pair and the committed native cache. Its working mode uses accepted
edits from both documents. A shared host lock pins both inputs before copying.
A tab retains those inputs when later edits or commits arrive. Startup validates
the runtime content, then the embedded client joins its own loopback server and
checks the first authoritative tile. Source files and releases are unchanged.

The live gameplay API still reports `runtime_validation_required` on authoring
operations. Only the selected tab's snapshot undergoes runtime checks.
The block sequence binding alone does not add a hit-reaction rendering hook.

### Items, weapons and loot

A native model, a native item and a gameplay item each have their own ID.
Use the same operations as the [item Inspector](elforge-documents.md#items-and-weapons).
Inspect the committed model and a candidate reference weapon before starting.
In the following examples replace capitalized IDs and revisions with observed values.

```sh
forge live project asset family=item id=1277 view=committed
forge live asset new hammer-grip family=model held_from=MODEL_ID reference_item=1277 gender=male scale_percent=100
```

The second command makes an editable copy for the player's hand. It accepts a
single-part reference weapon with one native vertex skin group. It retains the
donor's proportions and orientation, fits the longest dimension, centres the
copy on the worn part, bakes the reference offset into the new vertices and
assigns the hand group. The optional scale is 1–1000 percent. The operation
rejects collapsed triangles. Increase the scale or simplify the original's
smallest details on a separate copy if needed. Pick another reference if the
weapon has several parts or skin groups. Check the pose visually and adjust the
copy's orientation and grip with the model tools. A hand group controls motion
but cannot identify the handle on an arbitrary model.

Commit the approved copy with `commit_set`. Get its native model ID from
the matching draft name in `assets`. Repeat with `gender=female` for a
separate female appearance. Then use the original model for the icon and pile.

```sh
forge live asset new hammer-item family=item model=MODEL_ID 'name=Thornwatch Hammer' weapon=true male_model=HELD_ID female_model=FEMALE_HELD_ID
```

Without `weapon=true` this creates a normal item with Take and Drop actions.
Weapon mode adds Wield and right-hand wear position. Each omitted held model
defaults to the inventory model. Set `male_offset` and `female_offset` for signed
vertical corrections (−128 to 127). Start at zero for fitted copies. The native
icon starts with framing calculated from the unrotated model. Use `zoom`,
`rotation_x`, `rotation_y`, `rotation_z`, `offset_x` and `offset_y` to override
it. The draft supports normal `definition.set` edits. Commit the native item
before referencing it from gameplay.

Inspect the selected profile. Use a free gameplay item ID and the actual
committed native item ID. The following illustrative edit assumes gameplay
ID 7, native item 8600, player attack sequence 401 and gameplay NPC 2.
Verify that the native sequence is compatible with the player rig. Reuse
`appearance.melee.attack` if testing with the existing swing.

```sh
forge live gameplay inspect world=eldoria profile=melee
forge live gameplay apply world=eldoria profile=melee revision=REVISION \
  'commands=[{"type":"item.upsert","rule":{"id":7,"stack_limit":1},"appearance":{"id":7,"native":8600,"ground_model":true},"equipment":{"required_attack":1,"stab_attack":20,"melee_strength":128,"crush_defence":2,"attack_ticks":5,"attack":401}},{"type":"npc.loot","npc":2,"loot":{"item":7,"quantity":1}}]'
```

This deliberately high strength bonus makes a damage difference easy to
test. Set `required_attack` to 1–99 and `attack_ticks` to 1–32767 classic
ticks. Bonuses are signed 16-bit integers. A weapon requires stack limit 1,
a non-stackable native item, inventory and male worn models and a committed
attack sequence. A profile needs a primary melee weapon before additional
weapons can be added. Keep equipment on the primary weapon. For another
weapon, omitting `equipment` replaces it with an ordinary item. Keep an
existing `woodcutting_tool` binding unchanged.

To start with an item, apply `{"type":"starter.set","item":7,"quantity":1}`
in the same command array. Use quantity 0 to remove an existing starter.
To test a drop, leave the new weapon out of the initial inventory. The
server checks the Attack requirement when the item is equipped.

### Check a weapon in play

1. Leave a reachable Guardian spawn in the selected profile. Start a fresh
   tab with `forge live playtest start profile=melee near_npc=2 working=true`.
   Use the returned tab ID. Verify `player.weapon`, the inventory and the
   NPC's instance ID and generation with `inspect`.
2. Equip the original sword, defeat the Guardian and inspect the new pile.
   Confirm its gameplay item, native ID, inventory model and quantity.
3. Loot by pile ID, locate the new inventory slot, then equip it using fresh
   revision guards. Confirm `player.weapon`, `equipment`, `worn_models` and
   `attack_sequence`. Check that the sword returned to inventory.
4. Capture the game during idle and attack. Target the new generation after
   respawn. Check `swing.weapon` and `damage` in server events. Individual hits
   vary. A missed swing alone cannot establish a weapon's maximum damage.
   The workflow test compares both weapons at controlled maximum rolls.
5. Release the tab. A temporary profile edit can be undone at its observed
   revision while the open tab keeps the test data. Check the profile owner
   and changes before undoing anything. Native project commits are independent.

## Agent playtests

Start ElForge with `--host-authoring`. Use the joined agent's normal
`ELDORIA_FORGE_SOCKET` and `ELDORIA_FORGE_SESSION` in the shell running Forge.
The standalone live service has no client or playtest tabs. The agent and
operator share [one visible game tab](elforge-documents.md#agent-control)
for each run. Keep that tab selected and the window restored while playing.

### Try the Guardian

From the checkout, with the [Guardian spawn](elforge-documents.md#guardian-smoke-test)
in the melee profile, run

```sh
python3 src/apps/editor/forge/cli/examples/guardian_playtest.py --forge build/qualification/bin/forge --pace 5
```

The script opens a tab, checks for gameplay NPC 2 bound to native 2266,
equips the starter weapon, verifies a player swing and records the fight.
It prints the location of the PNGs and `report.json`, then tries to return
control without closing the tab. Defeat is a valid outcome. The default
combat observation limit is 25 seconds. Pass `--seconds 60` to watch longer.
Pass `--working` to test an accepted, uncommitted placement. A missing spawn
or blocked approach stops the test before play. No step publishes content.

### Control a tab from Forge

Use `forge live playtest start profile=melee near_npc=2`. The server chooses
a reachable cardinal neighbor of a matching spawn using collision and
occupancy. Supply `x=X y=Y plane=P` instead to request an exact tile, or omit
both choices for the profile start. An omitted profile uses the current
selection. Runs default to committed data. With `working=true`, any required
omission blocks agent startup so the operator can resolve it in the editor.

Use the numeric `tab` in the reply, independent of the short **Play** label.
Only the controlling agent can access a run. `forge live playtest list`
reports its tabs, including their snapshot revisions, pause state and errors.
Append `tab=N` to each of the following `forge live playtest` actions.

| Action and further arguments | Effect |
| --- | --- |
| `focus` | Select and resume this tab. Switching away pauses it and blocks input. |
| `inspect [radius=R]` | Read player, inventory, equipment, NPCs, ground items, objects, scenery, terrain, collision and exits. Radius is 0–12. |
| `capture --png FILE` | Save the last rendered game frame on the caller's machine. Check `frame_tick` for freshness. |
| `events since=T` | Fetch retained events strictly after tick T. |
| `wait after=T [timeout_ms=5000]` | Poll until the tick advances. The CLI stops on pause or timeout. |
| `walk x=X y=Y [plane=P]` | Request a route. Read the resulting player tile and walk outcome. |
| `equip slot=S`, `unequip slot=S` | Equip from an inventory slot or return an equipment slot to inventory. |
| `drop slot=S quantity=Q`, `loot pile=I` | Drop an item or pick up a visible pile. |
| `attack npc=I generation=G` | Target the live NPC instance and generation from `inspect`. |
| `chop object=I revision=R`, `mine object=I revision=R` | Interact with an observed resource. |
| `light tinderbox_slot=S log_slot=L` | Use inventory items to light a fire. |
| `cancel sequence=S` | Ask the server to cancel the specified action. |
| `release`, `close` | Return the live tab to manual control or end this run. |

Slots are zero-based. Send the observed `inventory_revision` with equip,
unequip, drop and light to reject stale selections. Equip and unequip also
accept `equipment_revision`. Use the NPC's `npc` instance ID for attack.
The `definition` and `native` fields identify the assets behind that instance.

Treat `submitted` as a request in flight. Match the returned sequence with
server receipts and outcomes, verify swings and life changes, then inspect
the current state. Start the event cursor at the action's tick and advance
it to each reply's `tick`. The client retains 128 events. If `truncated` is
true, inspect again and report any missing evidence. For a lost reply,
repeat the same mutation with the same `forge live --id KEY playtest ...`
in the same running host. The host retains a bounded set of recent requests.

For a correction, keep the evidence from the failed run, edit through the
usual Forge tools and start a fresh tab with the same profile and spawn.
Check the revisions before comparing results. Each tab keeps its launch
snapshot. Player actions have no effect on the authoring journal.
