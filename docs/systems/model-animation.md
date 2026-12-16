# Model animation

## Runtime

```text
SequenceStore -> sequence definition
FrameStore -> native FrameSet / owned frame references
sequence definition + frames -> AnimationBuilder -> shared immutable Animation
Animation -> AnimationPlayer -> sampled frame -> ModelAnimator
deformed asset model -> ModelBuilder -> immutable runtime model -> RenderObject
```

Graphics resolves the ordered primary and secondary frame references and
constructs a cumulative timeline. Native frame duration uses an explicit
sequence duration first, then the frame delay, then one client cycle.
One client cycle is 20 milliseconds. Native frame-step looping returns to
the start of the last configured span, or to frame zero when the span is
absent or invalid.

AnimationLibrary caches resolved animations weakly. A FrameStore revision
change invalidates the cache for subsequent lookups. Replacing the
sequence definitions requires explicit `AnimationLibrary::invalidate()`.
Existing players can continue using their immutable animation. Each player
has one elapsed-time cursor, speed and playback controls. Use explicit-time
sampling when gameplay supplies its own timing. World owns no playback
cursor. The sequence ID stays with the lookup, error, or preview context.
Animation retains the resolved frames and loop setting.

The CPU reference path evaluates from the base model. ModelSkinGroups
derives vertex and face membership from the native skin assignments.
Skeleton slots address those groups, which can overlap. In particular,
they have different semantics from hierarchical joint indices.

- Type 0 sets the pivot. A non-pivot explicit transform can first apply the
  nearest omitted pivot slot since the preceding explicit transform.
- Type 1 translates. Type 2 rotates in Z, X, Y order using the native
  fixed-point tables and rounding. Type 3 scales from a 128 baseline.
- Type 4 remains uninterpreted. Type 5 adds the X component times eight to
  each affected face alpha and clamps each face independently.

## Native editing and preview

The Forge operations in `src/forge/animation` edit a mutable `FrameSet`
draft. Create and duplicate commands take explicit global frame IDs. Slot
insertion and removal update frame transforms in order. A recipe executes
as one undoable `FrameSession` edit through the shared Forge command API.
Commands that affect native representability validate the candidate before
the session accepts it.

Build an Animation from a draft to preview frames without a cache write.
In ElForge, open Animation Forge, open a frame set or apply a recipe,
select a native model in the explorer, then choose **Preview draft on
selected model**. The builder snapshots the draft and uses the ordinary
player, animator and ModelBuilder for preview. Press Preview again after
editing to play the updated draft.
The headless `forge CACHE ACTION RECIPE` accepts `inspect`, `validate`,
`canonicalize OUTPUT`, and `commit` actions for native frame set recipes.
A recipe targets `{"type":"frame_set"}` to create a set, or
`{"type":"frame_set","id":N}` to edit a cache file. Command IDs refer to
global frames. Recipes use the existing `eldoria.forge` version 1 format.
For example, this creates an explicit translation instruction for frame 17.

```json
{
  "format": "eldoria.forge",
  "version": 1,
  "target": {"type": "frame_set"},
  "commands": [
    {"type": "insert_slot", "slot": 0, "transform_type": 1, "groups": [0]},
    {"type": "create_frame", "id": 17, "delay": 2},
    {"type": "set_transform", "id": 17, "slot": 0, "components": [4, 0, 0]}
  ]
}
```

Commit uses Storage's staged edit on a marked, isolated cache. The session
checks its original snapshot before updating a file. FrameStore verifies
the native payload and archive metadata in the candidate. Forge cold-reads
the frame set before and after the directory exchange. A frame commit
covers the frame set and animation metadata. Sequence definition publication
belongs to the definition pipeline. [Native publication details](animation-loading.md)
