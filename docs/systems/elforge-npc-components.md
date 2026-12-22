# Editing one NPC component

The native 317 editor and Forge clients use the same working project view.
A component is one position in an NPC's body or dialogue head list. Two
positions can point to the same model. Picking uses the visible triangle
in the current pose and preserves the source position through assembly,
animation and NPC recolors. The model tab edits the underlying model.
A definition recolor can still affect how the finished NPC looks.

## In ElForge

1. [Host an editable workspace](elforge-live-studio.md#host-an-editable-workspace).
   Open an existing NPC in solid view. Hover a face to see its model,
   position, alias when available, and matching inspector row. The color
   picker and scale tool have their own gestures. Exit either tool first.
2. Click the face to choose the component. The list also provides a way to
   reach an occluded part or a separate dialogue head. Displayed slot numbers
   start at one. Check the position if a model ID occurs more than once.
3. Leave **This NPC only** selected and press **Open model**. The NPC stays
   in its tab. A clicked face is selected in the linked tab when the same
   revision is still current. Change the finish in Materials. The color
   swatch shows the value the native 317 compiler can store.
4. Return to the NPC tab to check its camera, pose and appearance. Undo
   the first edit in the model tab to restore the original reference. Redo
   restores the copy if its source and slot are still current.

**Shared model** opens the original. Review the list before choosing **Edit
shared model**. Changes can affect users outside that list. The dialog
checks the selected NPC and IDs 0–1023 for NPCs, locations, items, identity
kits and spot animations, with up to 100 results. Private overrides are
excluded from the original model's active references.

**Replace reference** chooses another ID for the selected definition field.
Resolve a private edit before replacing its reference. A new NPC needs its
own committed ID before opening a private model. Its references can still
be edited before then.

## From an agent

Connect to the [same hosted workspace](forge-live.md). The following IDs
and pose come from the synthetic fixture in `tests/forge/live_npc.py`.
Use IDs and revisions returned by your own project. All CLI slots, frames
and native face indices start at zero.

```bash
capture='capture={"view":"front","width":128,"height":128}'
forge live project npc --png scout.png id=0 part=body slot=0 face=0 \
  "$capture" sequence=0 frame=1 uses=true native=true
forge live project npc id=0 part=head slot=0
```

The first result supplies the assembled preview, `components`, `pose_id`,
`selection`, partial `uses` and the encoded native model. The top-level
`project_revision` guards the working view. For an exact pixel, repeat that
capture with its pose token. A supplied slot or face must match the hit.
A changed camera, frame, surface or project can invalidate the token.

```bash
# Set pose and revision from the first reply. Use the model returned by the hit.
forge live project npc id=0 part=body "$capture" sequence=0 frame=1 \
  x=64 y=64 "pose_id=$pose" "project_revision=$revision"
forge live npc_model finish id=0 part=body slot=0 model=0 scope=private \
  "project_revision=$revision" "$capture" sequence=0 frame=1 \
  x=64 y=64 "pose_id=$pose"
```

For a known occurrence, supply `id`, `part`, `slot`, `model` and
`project_revision` directly. Add `face` to validate the native face.
Use the returned draft name, revision and generation. A reused draft may
have a different name and history. Read the current owner before editing.
Use `scope=shared` only for an intended shared edit. Inspect `uses=true`
first and read `errors`, `truncated` and `next_first`. Each page starts at
`first` and spans at most 1,024 IDs per family. The result limit is 1–250.

For a face edit use the numeric mesh and face IDs in `selection.editable`.
If creating a new private copy from a working shared draft, use
`selection.native_copy` when present. A compiled triangle can come from a
larger authored polygon. These IDs belong to a specific document revision.
Reinspect after changes. The following batch uses the two numeric IDs
from the hit and assumes a newly opened draft at revision zero.

```bash
cat > finish.json <<EOF
[
  {"type":"select_geometry","save_as":"surface","element":"face",
   "mesh":$mesh,"query":{"type":"ids","ids":[$face]}},
  {"type":"recolor","selection":"surface","color":[0,0,0]}
]
EOF
forge live batch finish 0 finish.json
forge live inspect finish model_native
forge live project npc id=0 slot=0 native=true
forge live undo finish 1
forge live redo finish 2
```

Opening a private document snapshots the model without allocating a native ID.
The first accepted edit activates the model and its link together. A stale
or invalid command leaves the previous state intact. After undo, a changed
source or a different active copy blocks a stale redo or checkpoint restore.
For atomic creation and editing, pass `commands` as an array to `npc_model`
when creating a fresh draft.

After reviewing the working preview and validation, `forge live deliver finish 3`
commits the example to the project. Forge assigns the new model ID and writes
the selected NPC slot together. Use `commit_set` to include pending changes to
the parent NPC or multiple private components. Reopen and compare
`view=committed` and `view=source`. Cache publication stays a separate human
decision.
