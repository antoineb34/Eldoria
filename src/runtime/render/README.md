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
