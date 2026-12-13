# Runtime Render

The complete rendering subsystem.

This includes render resources, asset-to-render resolution, model/animation/map
preparation, scene construction, camera/projection, pipelines, and concrete
rendering backends.

Source/cache decoding belongs in `src/assets`, not here.

## ElClient OpenGL rendering

ElClient owns the SDL window, its OpenGL context, the render scene, and the
model and texture managers. The managers own the CPU resources. A scene
references those resources by handle and supplies the frame camera.

`opengl::OpenGLRenderer::render` takes the scene and the polygon mode for
this frame. It resolves visible objects against the bound managers and
renders to the caller's bound framebuffer. ElClient draws the click cross
and presents the frame after the renderer returns.

The renderer borrows its managers for its lifetime and owns the OpenGL
program, meshes, and textures it creates. Use the same current context
for construction, rendering, and destruction. GPU copies are uploaded
on first use. They live until renderer destruction in this stage, even
when a CPU handle has been retired.

Frame statistics describe scene submission. The object count includes
visible objects with valid model handles. The triangle count records
submitted triangles before GPU clipping. Section counts include sections
that issued a draw. Meshes drawn without sections contribute to the draw
and triangle totals. Draw texture binds include binding texture zero and
count the binds in the draw path. Sampler configurations count textured
draws that set sampler parameters. Sprite overlays and presentation are
outside these totals.

## ElForge migration boundary

ElForge's `OpenGLRenderBackend` and `RenderPipeline` still serve its map
preview during the client migration. They preserve the editor's existing
material behavior and hidden-context readback. Replace the editor OpenGL
backend once the shared renderer can reproduce that preview. The software
renderer remains the independent rasterizer for model and interface
previews and still uses `RenderPipeline` for scene traversal.
