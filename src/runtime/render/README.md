# Runtime rendering

A scene describes what to draw. A renderer turns it into pixels. The application
chooses where those pixels go.

```text
cache -> assets (decoded data) -> graphics (render resources)
                                       |
                                       v
                             ModelManager / TextureManager
                                       | borrow by handle
app camera + objects -> RenderScene -> OpenGLRenderer  -> bound GL framebuffer
                                    -> SoftwareRenderer -> returned CPU framebuffer
                                                               |
                                                ElForge uploads and composites
```

Source readers and decoders live in `src/assets`. The graphics builders and
systems translate source IDs and decoded data into models and textures. The
renderers consume runtime resources and do not read the cache. The software
rasterizer uses runtime geometry, material and camera types and has no SDL or
OpenGL calls.

## Ownership and lifetime

- A `RenderScene` owns its camera and object list. Each object contains its
  transform, visibility and a model handle.
- `ModelManager` and `TextureManager` own CPU resources. A handle addresses a
  slot and generation in its issuing manager. Reuse changes the generation.
  An exhausted slot is retired permanently. The managers validate resource
  shapes before publishing handles. Strict lookups identify invalid handles
  by slot and generation.
- `OwnedModels` retires derived models with their region, animation set or
  editor preview. Builders retire intermediate variants after copying their
  geometry into batches. Graphics systems keep shared cache-ID resources for
  the session. A material borrows a texture handle.
- Both renderers skip objects whose model handle has expired. A section whose
  texture handle has expired uses its untextured material. OpenGL frame
  statistics report stale references encountered during submission.

## OpenGL scenes

`opengl::OpenGLRenderer::render` borrows the scene and uses the model and
texture managers supplied at construction. Frame options supply the clear
color and polygon mode. The renderer draws into the current GL framebuffer
and owns the shader program, uploaded buffers and textures for its original
context. Each call releases GPU copies of retired handles, even if the
viewport is empty.

ElClient owns its window, context, HUD and buffer swap. It selects the lit
world style. ElForge's `MapViewSurface` owns the hidden context, dirty redraw,
readback, row flipping and SDL upload. It selects the unlit preview style
with the editor's camera, material sidedness, section depth bias and
less-or-equal depth test. The styles share scene submission and GPU uploads.
Leaving the map preview releases the renderer and its hidden context. Picking,
SDL composition and all editor overlays stay in the application.

The caller keeps the original context current for rendering and teardown.
If teardown cannot make it current, destroying the context releases its
remaining GL objects. Frame statistics count submitted geometry before GPU
clipping and report the payload bytes of resident uploads. Draw-path texture
binds include texture zero. Upload bytes exclude driver overhead and CPU heap.

The lit-world colour pass tests each published model's local bounds in
the scene camera. A region batch uses the same bounds as any other model.
Only bounds wholly outside a camera plane are skipped before upload and
submission. The shadow pass selects casters using its own light volume,
so a model outside the camera can still cast a shadow into the view.
Preview keeps its separate projection and section depth bias.

## ElClient world presets

Classic is the startup preset. F6 switches to the experimental Enhanced
Classic preset in the current scene. F7 changes between original filtering
and pixel mipmaps in Enhanced Classic. F8 toggles its directional shadows.
ElClient supplies the selection and a repeating phase for water each frame.
ElForge selects its existing preview style when it constructs its renderer.

Enhanced Classic uses warm directional sunlight and cool ambient fill on model
normals. It lightly tints baked terrain and blends distant fragments toward a
muted horizon color. Decoded floor textures for water, gungywater and fountains
tag the existing terrain materials. The water shader adds small world-space
ripples and a view-angle tint to the original texture sample.

The shadow pass uses the same mesh buffers as the main pass. A 1024-square
depth map covers a bounded area around the camera and fades at the edge.
Casters use their bounds in the orthographic light volume. Models wholly
outside the light volume are skipped before upload, and bounds for
individual meshes refine multi-mesh models. The camera frustum does not
limit the set of casters.
Opaque and alpha-masked props and characters cast shadows. Native cache
walls can be single-sided, so the depth pass accepts both windings. Masked
casters use the world color pass's alpha cutoff and material sampler.
This lets solid brick panels cover their full projected area while preserving
holes in cutout textures. Terrain receives shadows and keeps its baked relief.
Blended geometry stays in the color pass.
Wireframe suspends the shadow pass. Separate counters describe its draw calls,
triangle submissions and nominal 24-bit depth payload. The depth map is
allocated on first use and retained until renderer teardown.

Pixel mipmaps retain nearest magnification and blend between nearest mip
samples in the distance on opaque nearest-filtered materials. Alpha edges
and materials with an authored filter keep their existing sampling. The
renderer generates and owns the extra levels and includes their bytes in
texture residency. Preset changes reuse the scene, CPU handles and GL uploads.

The preset is an opt-in experiment for visual and performance review.
It adds a second geometry pass with shadows enabled. It uses a single local
shadow map and opaque water with no reflections or refraction. Keep Classic
as the compatibility path during the experiment. The renderer implements
the effects locally. The references informed the visual direction and the
choice to keep effects configurable.
[117 HD settings](https://github.com/117HD/RLHD/blob/master/src/main/java/rs117/hd/HdPluginConfig.java)
[HDOS comparisons](https://hdos.dev/)

## World interaction presentation

```text
decoded placements -> WorldScene-owned static batches + placement ranges
complete client view -> WorldScene-owned tree stages and visible ground piles
confirmed actor pose -> WoodcuttingPresentation-owned animated model frames
                                  |
                                  v
                     RenderScene objects and LitWorld camera
                          |                       |
                      scene picker         shared OpenGL renderer
                          |
            placement, object ID and revision, or pile ID
```

`WorldScene` maps native region placement ordinals to batch triangles and
keeps direct render slots for managed trees and piles. An authored tree
binding also records the expected anchor and native ready and stump
definitions. A confirmed stage change replaces one model in its existing
scene slot. Terrain, other placements and Gameplay-owned collision keep
their own lifetimes. Piles share a prepared model by native inventory variant
and borrow separate scene slots. A complete recipient view determines which
piles exist in the scene. Same-tile piles use distinct locations within the
tile and the visible surface on its effective plane. Region unload retires
the region's slots and models. Reapply the most recent complete view after
streaming so reloaded regions recover their current state.

Terrain and static scenery builders compact bit-identical vertices before
publishing their meshes. Position, normal, colour and UV all participate
in the comparison. Index entries keep the same triangle order, section
boundaries and placement offsets, so picking uses the original triangles.

`ScenePicker` queries the submitted LitWorld scene in viewport-local drawable
pixels. It checks transformed triangles, clipping, depth and material alpha.
Terrain and other non-target geometry can occlude targets. ElClient uses
`pickTerrainTile` separately for Walk, so scenery does not block the terrain
query. The CPU scene picker uses model bounds before triangle traversal and
targets solid geometry in debug wireframe. It uses geometric intersection
at shared edges, where coverage can differ from rasterized pixels.

Interface owns the canvas and converts window coordinates to the drawable
world rectangle for framebuffer size, camera size and scene picks. Networking
provides a complete client view at a tick boundary. The application resolves
authored asset bindings and passes object, pile and actor presentation data
to Graphics. Gameplay owns IDs, revisions, visibility, facing, collision
and action state.

`WoodcuttingPresentation` prepares native worn meshes and semantic clip
frames for a base player appearance. The local and remote player presenter
samples the same cache by actor axe, pose start tick and confirmed facing.
When an actor's chop pose clears, the caller returns to its movement or idle
presentation. The cache owns derived frames until the appearance changes.
Its clock selects a frame and has no effect on action duration or rewards.

## Software scenes

`SoftwareRenderer::render` borrows the scene and managers for the call. It
returns a `Framebuffer` by value which owns its RGBA8 color and depth
buffers. The scene camera supplies the dimensions and the caller supplies
the clear color. Projection, texture sampling, and triangle rasterization
are CPU operations.

ElForge uses this path for both model and interface previews. The viewport
uploads the returned color pixels to an SDL texture and controls the
destination, clipping, and overlays. The model preview clears to the
viewport background. The interface preview clears to transparent so its
model can be composited with the other widgets. The caller keeps both
preview cameras and dimensions.
