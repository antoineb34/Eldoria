# Live Forge

Live Forge keeps the typed authoring sessions open in a local service. The
CLI submits individual commands or batches using the same targets, fields
and validation as file-based recipes. [ElForge Live Studio](elforge-live-studio.md)
follows agents and displays updated world and asset drafts. Each pane owns
its camera and retains its last successful preview after a failed edit or
capture.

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
forge live export-plan camp.plan.json
forge /path/to/marked-disposable-cache inspect-plan camp.plan.json
forge /path/to/marked-disposable-cache publish-plan camp.plan.json SOURCE_SHA256 CANDIDATE_SHA256
```

Use the two fingerprints returned by `inspect-plan` in the final command.
Delivery validates and freezes an asset draft in a disposable local
preview cache. Only the last, explicit publication command exchanges a
destination native cache. Project configuration and workspace sidecars
retain their existing publication procedures.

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
forge live inspect definition-npc-9 definition_original
forge live inspect definition-npc-9 definition_native
forge live apply definition-npc-9 3 definition.set 'fields={"scaleX":160,"scaleY":160}'
```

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
F8 switches between Live Studio and the Cache Explorer.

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
recipes. Standalone commands remain available for file imports,
diagnostic image bundles, checkpoint export and final publication.

## Diagnostics

Use `forge diagnostics summary` or press **F9** in ElForge live mode to
inspect the diagnostic stream. The [Forge diagnostics guide](forge-diagnostics.md)
covers the event schema, filtering, agent annotations, retention and
portable exports.


## Explicit asset document checkpoints

Model and definition clients can opt into editor-style working copies:
```sh
forge live open working-model new_model shared=true document=true
forge live save_document working-model REVISION
forge live discard_document working-model REVISION
```

Apply commands normally between Save operations. The recovery journal
records all accepted operations, but managed definitions are exported
only from their saved checkpoint. Discard removes an unsaved new document
or restores its checkpoint; a removed draft name cannot be reused.
Save and discard are owner-only and revision checked. Discard rejects
collaborator edits since the checkpoint instead of silently erasing them.
Existing live drafts keep their semantics until their owner explicitly
saves a document checkpoint. Deliver remains an independent explicit
asset publication operation.
