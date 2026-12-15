# Model Animation

## Runtime boundary

```text
Assets    FrameStore + SequenceStore → shared const AnimationData and frames
World     AnimationState → selected definition and actor-local playback time
Graphics  AnimationPlayer → ModelAnimator + ModelSkinGroups → ModelLibrary::create
Render    RenderObject → shared const Model, transform and render properties
```

The application resolves native IDs when preparing an appearance or opening an
ElForge preview. Actors can share a definition and prepared model frames while
advancing their own clocks. Graphics selects frames from the resolved definition
and deforms a copy of the base model. Published animation models belong to the
presentation that uses them. The native-ID model cache stays reserved for native
models.

ElClient uses confirmed movement, attack, death and skilling events to select
poses. Server gameplay timing and network messages stay independent of client
model deformation.

## Applied transform semantics

- `0`: pivot/origin.
- `1`: translation.
- `2`: classic fixed-point rotation around the active pivot, in `Z -> X -> Y` order. Components use `(value & 0xff) * 8` in the 2048-entry trig domain.
- `3`: scale around the active pivot with a `128` baseline.
- `4`: unknown and intentionally ignored.
- `5`: face alpha. The X component changes each selected face alpha by `x * 8`, clamped to `0..255`.

The application step also reconstructs the classic implicit-pivot rule: before a non-pivot explicit transform, the nearest skipped type-0 slot since the previous explicit transform is executed with `(0,0,0)`.

## Skin groups

`ModelSkinGroups` derives vertex and face groups from `Vertex::skin` and `Face::skin`. Skeleton group ids address those skin groups; they are not raw vertex/face indices.

## Playback

An explicit sequence frame duration takes precedence over the native frame
delay. When both are zero, the frame lasts one client cycle of 20 milliseconds.
A frame becomes active at its start time and stays active until its exclusive
end time.

Native looping uses `frameStep` when valid. Existing NPC and melee locomotion
wrap to the first frame. One-shot playback reports completion and holds the
last frame so callers can retain a death pose or return to locomotion.
ElForge uses the same timing for playback, frame inspection and seeking.
The decoded maximum-loop and precedence fields remain available for inspection.
