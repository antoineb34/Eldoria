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
