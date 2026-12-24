# Runtime rendering

A scene describes what to draw. A renderer turns it into pixels. The application
chooses where those pixels go.

```text
shared render::Model + Transform + optional shared Pose -> render::Object
Camera + render objects + optional Environment -> render::Scene
render::Scene -> OpenGLRenderer   -> bound GL framebuffer
            -> SoftwareRenderer -> returned CPU framebuffer
            -> raycast      -> submitted geometry identity
```

Render consumes generic geometry, textures and evaluated poses. Its project
dependency is Math. The OpenGL backend also links SDL, OpenGL and the GL
function loader.

## Ownership and lifetime

- A `render::Scene` owns its camera, objects and optional environment. Each
  `render::Object` shares an immutable `render::Model` and holds its own transform,
  visibility, overlay status and optional immutable `Pose`. An object retains
  its model independently of the code that published the model.
- `render::Model::create` validates meshes, material sections and skin influences
  and computes local bounds before publishing a shared model. A `render::Mesh`
  stores up to four influences per vertex. Rigid meshes omit those arrays.
- `Pose::create` binds model-local deformation to the exact published model.
  Each mesh pose supplies a rigid transform and any joint matrices. Both the
  color and shadow passes use the evaluated pose. Culling and picking use its
  deformed bounds and picking intersects deformed triangles. Software projects
  CPU-deformed vertices. OpenGL also falls back to CPU deformation for palettes
  beyond the supported uniform block size, or in automatic mode on software GL.
- Materials own shared immutable `Texture`s with validated dimensions and
  RGBA8 pixels. Each material supplies its own sampler. A null texture
  selects untextured rendering.

## OpenGL scenes

`opengl::OpenGLRenderer::render` borrows the scene and uses the textures
retained by its materials. Frame options supply the clear color, polygon mode
and skinning diagnostics. The renderer draws into the current GL framebuffer
and owns the shader programs, uploaded buffers and textures for its original
context. Frame orchestration, resource uploads, shader setup, draw operations,
pose uploads and shadows each have a separate OpenGL implementation file.
It keys uploads by weak shared ownership and releases GPU copies of expired
models and textures, even with an empty viewport.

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
`buildCameraView` supplies the basis and scales for the negative-Z lit-world
projection and viewport picking. Unlit preview and software use the separate
positive-depth projection in `Projection.h`. Preview keeps its section depth bias.

## Scene environment

The optional `Environment` supplies ambient light, directional sunlight, fog
color, shadow and compatible mipmap toggles, and elapsed water effect time
to the lit-world backend. The visible light and shadow pass share the same
scene-space light direction. Fog blends between the existing distances of
21 and 105 scene units with a maximum weight of 0.66. Water materials use
world-space ripples and a view-angle tint.

ElClient chooses the presentation preset. Classic starts with an absent
environment. F6 switches to Enhanced Classic, which supplies an environment.
F7 changes its mipmap setting and F8 toggles its shadows. ElClient supplies the
repeating water phase and sets it to zero for fixed captures. ElForge map
preview uses its existing unlit projection and shading.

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
texture residency. Preset changes reuse the scene, CPU models and GL uploads.

## World interaction presentation

```text
world Region -> graphics RegionBuilder -> ElClient or ElForge render::Scene
complete client view -> WorldScene-owned tree stages and visible ground piles
confirmed actor pose -> PlayerActionPresentation-owned animated model frames
                                  |
                                  v
                     render::Scene objects and LitWorld camera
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

RegionBuilder supplies terrain source planes, the direct or batched placement
ranges used by picking, and the alternate objects and anchors used for wall
decorations in the map preview. Both applications select which objects to
show in their own render::Scene. Terrain and static scenery builders compact
bit-identical vertices before publishing their meshes. Position, normal,
colour and UV all participate in the comparison. Index entries keep the
same triangle order, section boundaries and placement offsets, so picking
uses the original triangles.

`eld::render::raycast` queries the submitted lit-world scene in viewport-local
drawable pixels. It reports the object index, mesh index, first triangle index
and view depth. It checks transformed triangles, clipping, depth and material alpha.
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

`PlayerActionPresentation` prepares native worn meshes and semantic clip
frames for a base player appearance. The local and remote player presenter
samples the same cache by action binding, pose start tick and confirmed facing.
When an actor's chop pose clears, the caller returns to its movement or idle
presentation. The cache owns derived frames until the appearance changes.
Its clock selects a frame and has no effect on action duration or rewards.

## Software scenes

`SoftwareRenderer::render` borrows the scene for the call and samples
textures from its materials. It returns a `Framebuffer` by value with its
RGBA8 color and depth buffers. The scene camera supplies the dimensions and
the caller supplies the clear color. Projection, texture sampling, and
triangle rasterization are CPU operations. Software keeps its existing preview
material interpretation. It samples one texture level and does not execute
the lit-world fog, water or shadow effects.

ElForge uses this path for both model and interface previews. The viewport
uploads the returned color pixels to an SDL texture and controls the
destination, clipping, and overlays. The model preview clears to the
viewport background. The interface preview clears to transparent so its
model can be composited with the other widgets. The caller keeps both
preview cameras and dimensions.
