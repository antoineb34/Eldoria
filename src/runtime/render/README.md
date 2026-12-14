# Runtime Render

The complete rendering subsystem.

This includes render resources, asset-to-render resolution, model/animation/map
preparation, scene construction, camera/projection, pipelines, and concrete
rendering backends.

Source/cache decoding belongs in `src/assets`, not here.

## OpenGL scene rendering

ElClient owns the SDL window, its OpenGL context, the render scene, and the
model and texture managers. The managers own the CPU resources. A scene
references those resources by handle and supplies the frame camera.

`opengl::OpenGLRenderer::render` takes the scene, clear color, and polygon
mode for this frame. It resolves visible objects against the bound managers and
renders to the caller's bound framebuffer. ElClient draws the click cross
and presents the frame after the renderer returns.

## Resource ownership and retirement

The CPU managers own model and texture data. Handles borrow one slot and
generation from their issuing manager. Reusing a slot changes its generation.
An exhausted generation retires the slot permanently. Creation validates
mesh indices, section ranges and materials, and texture dimensions and byte
counts before publishing a handle. Strict lookups report the invalid handle
and generation.

`OwnedModels` groups derived model handles by the application lifetime that
created them. ElClient owns a group for each rendered region and for player
animation models. ElForge owns a group for each map and each model preview.
Intermediate map variants are retired after their geometry is copied into
batches. ElClient transfers the variants drawn directly to the region's
owner. The graphics systems keep shared cache-ID resources,
including textures, available for the session. Materials borrow texture
handles. Retiring a model does not retire a texture shared by other models.

The renderer borrows its managers and owns the GL program, buffers, and
textures in its original context. At the start of every render call it
releases GPU copies whose CPU handles are no longer live, including calls
with an empty viewport. A visible stale model is skipped. A section with
a stale texture uses its untextured material and increments the frame's
stale-texture count. The caller must keep the original context current
when rendering. The context itself reclaims its remaining objects if it
cannot be made current for renderer destruction.

Frame statistics describe scene submission and resource residency.
Triangle counts are before GPU clipping. Draw texture binds count the
draw path's binds, including texture zero. GPU payload bytes count the
uploaded vertices, indices, and RGBA pixels. Driver overhead and CPU heap
are outside that measurement.

## ElForge map preview

ElForge's `MapViewSurface` owns the hidden OpenGL context and its renderer.
It updates the camera and scene for the selected plane, renders when the
map image is dirty, and reads the pixels before restoring the SDL context.
Row flipping, texture upload, composition, picking, and selection overlays
belong to ElForge. Switching between map previews reuses the hidden
context. Leaving the map view releases the renderer and hidden context,
and returning creates a new one.

Each OpenGL renderer selects a style at construction. The lit world and
unlit preview share scene submission and GPU resources. The preview keeps
its positive-depth camera projection, base color, material sidedness,
section depth bias, and less-or-equal depth testing. These style differences
preserve both views while camera and material conventions are reviewed.

The separate software renderer still serves model and interface previews
through `RenderPipeline`.
