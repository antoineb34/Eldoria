# Forge coordinated publication

Forge publishes several native cache assets through one Storage candidate.
Existing `eldoria.forge` version 1 single-target recipes remain valid. A
publication plan orders those recipes and binds named results to later steps.
The ordinary typed sessions still own drafting, validation and undo.

## Commit groups and releases

Use [project commits and human releases](forge-project-releases.md) for
the supported ElForge and live Forge workflow. A version 2 publication plan
uses the same ordered steps, each with a positive `commit` number. Groups
start at 1 and advance by one. Later commits can update the same native
identity. Within one group, each identity may be written once. Distinct
frames in a sprite group share the final palette and native verification.

## Internal candidate operations

The library operates on isolated writable copies for verification.
The publisher controls the final installation directory.

```cpp
auto plan = eld::forge::PublicationPlan::load("scenery.json");
const auto candidate = plan.inspect(cache, {});
const auto result = plan.publish(cache, candidate.sourceSnapshot, candidate.publishedSnapshot);
```

`PublicationPlan::read(json)` parses in-memory JSON. `load(path)` also resolves
relative import paths from the plan directory. `validate(cache)` stages, verifies
and discards the candidate, returning the source cache fingerprint.
`publish(cache, expectedSource)` stages again and checks the expected
fingerprint against the actual candidate before assigning any IDs. For an
immediate publication, omitting the fingerprint snapshots the source at
the start of the call. `inspect(cache, callback)` exposes the verified
candidate to a read-only callback for the duration of the call and returns
its allocated IDs and fingerprint. Passing the candidate fingerprint to
`publish` rejects a changed result before exchange. The fingerprint covers
all six cache files. A change
to any file invalidates a previously validated snapshot. Keep external
import inputs stable between validation and publication.

```sh
forge catalogue
forge CACHE validate-plan scenery.json
forge CACHE inspect-plan scenery.json
```

Inspection reports `source_snapshot`, `candidate_snapshot` and the ordered
named identities. After a successful exchange and cold readback, publication
reports `published_snapshot` instead of `candidate_snapshot`. Frame set results include the allocated global frame IDs in draft
order. Definition results include the family. Sprite results include the
archive, member and selected frame. Region results list the changed regions.

## Version 1 plan

An ordered `steps` array contains distinct `name` values. Each step contains
one `recipe`, or a `native_model` import of a verified native model payload.
Use `expect_id` when a caller requires a particular allocation. IDs are
assigned by the typed Stores inside the candidate. A plan can write each
native asset identity once. Use a later plan for a same-ID update.

A reference object supplies `ref` and `kind` at a native identity field. The
name must identify an earlier result of that kind. A `frame` reference also
supplies the zero-based `ordinal` into the earlier frame set's result.
Numeric IDs still address existing native objects. For example:

```json
{
  "format": "eldoria.forge.publication",
  "version": 1,
  "steps": [
    {
      "name": "motion",
      "recipe": {
        "format": "eldoria.forge",
        "version": 1,
        "target": {"type": "frame_set"},
        "commands": [
          {"type": "insert_slot", "slot": 0, "transform_type": 1, "groups": [0]},
          {"type": "create_frame", "id": 10, "delay": 2},
          {"type": "set_transform", "id": 10, "slot": 0, "components": [0, 0, 0]},
          {"type": "duplicate_frame", "source": 10, "id": 11},
          {"type": "set_transform", "id": 11, "slot": 0, "components": [8, 0, 0]}
        ]
      }
    },
    {
      "name": "cycle",
      "recipe": {
        "format": "eldoria.forge",
        "version": 1,
        "target": {"type": "new_definition", "family": "sequence"},
        "commands": [
          {"type": "definition.set", "fields": {
            "frames": [
              {"primaryFrameId": {"ref": "motion", "kind": "frame", "ordinal": 0}, "secondaryFrameId": null, "duration": 4},
              {"primaryFrameId": {"ref": "motion", "kind": "frame", "ordinal": 1}, "secondaryFrameId": null, "duration": 0}
            ],
            "frameStep": 2
          }}
        ]
      }
    }
  ]
}
```

Frame IDs written in commands create draft identities. New frame sets
allocate global IDs in draft order by default. Use
`"options":{"allocate_frame_ids":false}` to request explicit IDs. Updates
retain published IDs and reject removal, collisions and exhausted IDs.
Sequence frame references resolve after the frame step writes into the
candidate. Supported secondary frames use the same reference syntax.
The native definition codec checks limits and the cold verifier resolves
new sequences through AnimationLibrary. Unchanged legacy unresolved
references retain the existing definition compatibility rules.

A scenery plan can create a texture through an image recipe and use
`{"ref":"paint","kind":"texture"}` in a later model `retexture` command. A
native model import can map a placeholder in its face data with
`"native_model":{"file":"marker.bin","textures":[{"source":0,"texture":{"ref":"paint","kind":"texture"}}]}`.
A location's `models[].id` can use a `model` reference and `animationId`
can use a `sequence` reference. A world `place` command can use the new
`location` reference in `definition`, together with an absolute
`[x,y,source_plane]` anchor. A `floor` reference in `paint_underlay` or
`paint_overlay` resolves to the zero-based definition ID expected by the world command.
Forge's terrain editor converts that ID to the one-based native tile value. Sprite
groups use the existing image recipes.

## Ownership and guarantees

`Cache::editStaged(edit, verify, mode)` creates an isolated sibling
candidate under a cooperative parent-directory lock. The destination
must carry the existing regular-file `.asset-pipeline-copy` marker and
have regular DAT and index files. Only Storage attaches the staged-write
capability to candidate Cache objects. Cache and Store copies share that capability, which expires before either
verification call and is usable only by the active editing thread.
The independently reopened verification views reject writes.
Reopening the candidate path through the public constructor produces an
ordinary cache. Frame publication checks the capability. Model and region
multi-record publication reuse the candidate when they participate in a plan.

Storage first verifies from a read-only Cache reopened on the complete
candidate. It then exchanges the directories on Linux and cold-verifies
the published copy. A failed verification triggers directory exchange back.
If the filesystem also rejects rollback, Storage preserves the recovery
directory and reports its location. Validation mode stops after candidate
verification. Forge only returns published identities after the exchange
and readback succeed. Draft sessions used by the plan keep their original
identity and history during staging.

The marker and the lock encode a cooperative, exclusively owned copy
workflow. Other processes must agree to that ownership. This workflow
provides no crash-durability guarantee or transactional live multi-record
editing. Single-record texture publication retains its existing live reload
path. Workspace revisions, adoption receipts, gameplay sidecars and
publication pointers remain outside the native cache exchange. Static
registration hands its verified cache and sealed bindings to the existing
workspace adoption command as a separate operation.

Forge history retains the most recent 64 complete draft snapshots.
A successful recipe remains one undo step. Undo and redo exchange
whole drafts and a new edit discards the redo branch.

## Command discovery

`forge catalogue` emits `eldoria.forge.catalogue` version 1 JSON. It
describes target types, definition fields, named commands, parameters,
required status, representative values, constraints, examples and actions
with their effect. Command property lists are the lists used by the
production JSON reader. The typed reader and draft operations validate
value ranges, combinations and target state.

Native generic-clip compilation retains its explicitly supported
translation and skin-group cases. Rotation and scale compilation from
generic tracks remain unsupported. Existing native rotation, scale,
ordered transforms and alpha instructions remain available through native
frame authoring and CPU playback.
