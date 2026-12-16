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

## Generic playback and deformation

`AnimationBuilder` resolves a clip by ID from an immutable `ModelDocument`.
`AnimationPlayer` samples its timeline in milliseconds. The document stores
key times and optional clip duration in seconds. Step, vector linear and
cubic Hermite interpolation follow the imported track semantics. Linear
rotation uses shortest-path quaternion interpolation, and cubic rotation
normalizes its Hermite result. Affine-only transforms can appear in the
hierarchy, but an animation track cannot replace their TRS components.

`ModelAnimator` binds one immutable document to one `RenderModel` built by
`ModelBuilder`. The builder emits up to four joint influences per vertex in
an optional mesh buffer. A vertex with zero influence follows its mesh's
rigid transform. In model-local coordinates, the palette maps each baked
vertex through the inverse mesh bind, the joint's inverse bind and its
evaluated hierarchical transform. The RenderObject transform applies after
deformation. Each object holds its own immutable `Pose`, and null selects
the static path. A pose belongs to the model it was evaluated for.

The OpenGL 3.3 main, preview and shadow vertex shaders share the same skin
evaluation. The renderer uploads static skin attributes once per model.
Only the evaluated matrices change between frames. Palettes use a uniform
block capped at 256 joints and limited by the context's reported capacity.
The renderer streams a palette once per pose and uses it in both passes.
Automatic mode chooses CPU deformation on known software OpenGL drivers.
Renderer callers can select either path explicitly for qualification.
Larger palettes use CPU deformation for the whole object before both render
passes. Software rendering and picking evaluate the same matrices. Posed
bounds conservatively enclose weighted geometry, and both camera and shadow
culling use them. Normals use the inverse transpose of the blended linear
transform, with the original normal as a fallback for a singular transform.
Generic poses keep each vertex's material, texture coordinates and opacity.
All native group instructions continue through the fixed-point CPU animator,
including ordered pivots, scale and per-face alpha.

## Compiling a generic clip for native frames

`AnimationCompiler` accepts a clip, its model document and the exact native
model compiled from the bind geometry. The current subset uses one skinned
mesh, at most 255 joint slots, one full weight per vertex and stepped
translation tracks on its joints. It supports inherited translations from
parent joints. A face and its texture basis must move together so the native
path preserves its geometry, normals and texture mapping. Compilation
rejects rotations, scaling, blended weights, fractional translations,
incompatible geometry and values outside signed-smart range. Translation
reverses render Y to match native coordinates. Timing uses full 20 ms client
cycles and at most 255 sequence frames. Set the duration at least one cycle
after the last changed key so the last frame has a representable hold. The numerical tolerances are
`1e-5` native coordinate units and `1e-5` client cycles.

Compilation returns a frame set with provisional frame IDs and ordered
sequence durations. No cache writes occur during compilation. In Storage
staging, `FrameStore::createAllocatingIds` returns the actual global frame
IDs in order. On the combined definition base, Forge can pass those IDs
and the durations to `SequenceStore` on the same staging cache, then
verify the frame and sequence records before the directory exchange.
Sequence identity stays in the Store. Runtime can compare the identity of
`SequenceStore::read(id)` snapshots after refresh and rebuild for subsequent
players while existing players retain their resolved frames.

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

Generic authoring extends normal Forge model recipes. The `animation_*`
commands edit the draft's skeletons, joints, bind transforms, bindings,
influences, clips, tracks and keys. Use IDs or unique names for joints,
nodes and clips, and vertex IDs or a saved selection to assign weights.
A track is identified by its clip, node and property. A key in that track
is identified by its time. Recipe execution is one undoable model edit.

ElForge's Model Forge plays and scrubs an authored clip through the shared
OpenGL viewport surface, with software preview available if the context or
readback fails. The headless
`forge CACHE preview-animation RECIPE CLIP MILLISECONDS PNG` samples the
same model and pose through the software renderer. `forge CACHE
compile-animation RECIPE CLIP NATIVE_MODEL_ID FRAME_PAYLOAD` writes
provisional native bytes and reports the ordered sequence durations.
For both commands, use a clip name or `#ID`.
