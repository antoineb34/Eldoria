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
cursor.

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

The C++ Forge operations in `src/forge/animation` edit a mutable FrameSet
draft. Callers supply explicit global frame IDs and receive the new ID.
Slot insertion and removal update frame transforms in order. Edits that
can affect representability validate a candidate with the native encoder
before replacing the draft. `FrameSession` uses the shared Forge
`History` implementation for undo and redo and checks its original
snapshot against the staging destination before updating a file.

Build an Animation from a draft to preview frames without a cache write.
The builder snapshots the draft and resolves a sequence entirely within
that set. Use the ordinary player, animator and ModelBuilder for preview.
Use FrameStore explicitly to publish validated edits in an isolated cache.
[Native publication details](animation-loading.md)

The integrated base still uses the CPU deformation path and the existing
runtime model type. Generic clip editing, GPU skinning, JSON command replay
and publication with a sequence definition require the shared model,
definition and Forge command contracts.
