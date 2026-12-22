# ElForge native animation tools

[Host an editable workspace](elforge-live-studio.md#host-an-editable-workspace)
for the native 317 profile. Open a frame set in Explorer, or use **New** to
create a frame set or sequence. To watch a collaborator, open their working
document in the editor. Remote monitor mode has a reduced set of controls.

## Edit and preview a frame set

Choose **Preview model**. Hovering an entry reports how its skin groups
match the active skeleton. A mesh can have different vertex and face groups
with the same ID. Alpha transforms use face groups. Other active transforms
use vertex groups. A partial match animates only the matched groups. No
matches, unsupported poses or missing dependencies clear the preview and
show the reason. Rest frames and the timing controls work without a model.

1. Pause or scrub to a frame. The frame ID, delay and channel values follow
   selection. Speed, looping, time and the model picker are local to a tab.
2. In **Skeleton**, choose a slot and enter space-separated group IDs.
   Inserting or deleting a slot updates every affected transform index.
   Removing a slot also removes its transforms. Review the confirmation first.
3. In **Channels**, enter the signed X, Y and Z values and set the transform.
   Native values range from −16,384 to 16,383. Scale defaults to 128 per axis.
   Type 4 is preserved and skipped by the player. Alpha uses X in steps of 8.
4. In **Frames**, set the delay or create, duplicate or copy transforms.
   A native delay is 0–255 cycles. One cycle lasts 20 ms. The first accepted
   edit opens a draft. A rejected first edit leaves the native asset alone.

Forge preserves published frame IDs so dependent sequences keep resolving.
A new set uses provisional frame IDs. Commit it to the project and check the
assigned global frame IDs before using them in a separately committed sequence.
The global frame ID and the file ID of its containing set are distinct.

## Build a sequence

The timeline lists rows in playback order. Select a row to seek to it.
A repeated primary ID can have a different duration and secondary reference
at every occurrence. Use the frame set picker or type a global ID. Choose
**Update row** to replace, **Insert after** to add, or **Earlier** and
**Later** to move a row. A sequence can have up to 255 rows. Removing a
row also shortens an oversized loop in the same undo step.

A secondary ID of −1 in the editor means absent. Native bytes encode that
as 65535 and Forge uses JSON null. Secondary references are resolved and
preserved. Eldoria's current player applies the primary transforms only.
A duration of zero inherits the primary frame delay, with a minimum of one
cycle. Loop length specifies how many rows to repeat at the end. Zero
clears the override. The playback **Loop** checkbox controls the preview.

**Project frames** reads the working project, including valid edits to
existing native assets. Select an open frame draft to override matching
IDs for preview. Other IDs still resolve in the project. This choice does
not establish a commit dependency. Switch back to Project frames and
check the assigned IDs before committing the sequence.

## Drive the same data from Forge

After joining a fresh host, use unused draft names. These commands make two
frames with group 0 moving four native units and play them through a sequence.
They leave both drafts open. In a current project, read revisions from
responses and include the current generation after a handoff.

```bash
forge live asset new motion family=frame_set
forge live apply motion 0 insert_slot slot=0 transform_type=1 'groups=[0]'
forge live apply motion 1 create_frame id=17 delay=2
forge live apply motion 2 duplicate_frame source=17 id=18
forge live apply motion 3 set_transform id=18 slot=0 'components=[4,0,0]'
forge live asset new walk family=sequence
forge live apply walk 0 definition.set 'fields={"frames":[{"primaryFrameId":17,"secondaryFrameId":null,"duration":0},{"primaryFrameId":18,"secondaryFrameId":null,"duration":3}],"frameStep":2}'
forge live inspect walk animation revision=1 frame_draft=motion frame_revision=4 time_ms=40
forge live inspect motion frame_native revision=4
forge live inspect walk definition_native revision=1
```

At 39 ms the sequence uses frame 17. At 40 ms it uses frame 18, with a
total duration of 100 ms. With looping enabled it returns to frame 17 at
100 ms. Sampling does not move the editor cursor or add history.

With a compatible native model, request posed vertices and face alpha or
render a PNG. Replace model 0 with a model that has vertices in group 0.
Use a fresh output path. The preset camera fits the bind mesh so a
translation stays visible across separate captures.

```bash
forge live inspect motion animation revision=4 model=0 time_ms=40 limit=64
forge live capture walk pose.png style=software_preview 'native_animation={"model":0,"time_ms":40,"frame_draft":"motion","frame_revision":4,"revision":1}'
```

Follow `next_offset` for additional rows, vertices and face alpha values.
The page size defaults to 128 and accepts 1–256. Pass `project_revision`
to guard against changed dependencies. A stale revision requires another
inspection. To edit an existing file on the first command, pass the
current `project_revision` and a nonempty `commands` array to
`forge live open NAME frame_set id=FILE_ID`.

For one atomic project commit, use **commit_set** and a final
`definition.set` command in the sequence member. Replace provisional
references with objects such as `{"ref":"motion","kind":"frame","ordinal":0}`.
The ordinal is the zero-based position in the new frame set. Forge orders
the dependencies, assigns native IDs and resolves the references. The
[CLI test](../../tests/forge/live_animation.py) includes a complete
example and verifies recovery after compensation. Sealed inspection and
native exports retain the assigned IDs. Publishing a cache is separate.

## Check a model clip

General skeletal clips stay in the model document. Use **Preview clip**
or `animation_clip` and `animation_time_ms` on a live model capture.
For **Native frame compatibility**, enter the binding model ID and run
the explicit check. The live equivalent is
`forge live inspect rig clip_native clip=Walk binding=0`. Successful
checks return provisional frame bytes and cycle durations. They allocate
no IDs. The native compiler requires matching bind geometry, a single
skinned mesh, supported joint groups and stepped translations at whole
20 ms cycles. Keep smooth, rotation and scale tracks on the model, or
author those channels in native frame sets. See the
[model animation guide](model-animation.md) for the compiler limits.

## Ownership and verification

FrameSession owns edits and history. DefinitionSession owns the sequence
record. The timeline passes typed changes through the existing definition
transaction. AnimationBuilder snapshots native frames, AnimationPlayer
selects the sample, and ModelAnimator applies the pose. ElForge and live
inspection share the compatibility check and these runtime classes.
Sampling a sealed sequence uses the dependency snapshot from its own
commit. The native encoder retains sparse channels, including explicit
default values. Implicit pivots are computed only while posing.

Run the CTest label `animation-tools` after building the Forge CLI, Forge
tests and frame editor tests. The integration fixture creates a synthetic
cache and checks raw bytes, playback boundaries, identical PNGs across
replay, allocation, compensation and the unchanged source cache.
