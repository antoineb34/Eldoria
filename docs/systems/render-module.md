# Rendering a frame

The runtime prepares a `render::Scene` with a camera, a list of objects and an
optional environment. A model owns immutable meshes and materials. Each object
can carry an independent pose. The runtime retains the mapping between object
indices and game entities for that submission.

`Renderer::draw(scene)` uses the active destination. `Renderer::present()` swaps
the window once after all views and UI have drawn. The renderer owns the
context and the backend. The software renderer can draw to a CPU framebuffer
without a window.

## Desktop lifetime

The client and editor create their own window before constructing the renderer.

```cpp
eld::platform::Window window(title, width, height);
eld::render::Renderer renderer(window);
window.show();
```

The application passes both references to its event loop. The runtime receives
the renderer, input and viewport dimensions. Editor tabs use separate offscreen
targets on the same renderer. Targets and UI are destroyed before the renderer.
The backend releases GPU resources while its context is current. The context
is destroyed before the application releases its window and SDL video.

The OpenGL backend requests a 4.5 core context and retries 3.3 on the same
window. The application decides when to show the window.

## Offscreen views

Construct `render::RenderTarget target(renderer)` while its renderer is current.
Call `target.resize(width, height)` with positive framebuffer dimensions. Destroy
the target before the renderer. The desktop implementation uses OpenGL.

* `renderer.draw(scene, target)` uses the target dimensions for the draw and
  leaves the input camera unchanged.
* `target.render(callback)` scopes several draws to the same image. The editor
  uses this form for each playtest and passes its exact dimensions to the runtime.
* `render::UI::display(target)` shows the image in the last reserved ImGui item.
  Keep the target alive until the UI submits that frame.

## Scene queries

`render::raycast(scene, x, y)` and `renderer.raycast(scene, x, y)` use viewport-local
framebuffer pixels with the origin at the top left. Pass the same camera, viewport
size, pose and projection that produced the image. If an offscreen draw used
different dimensions, use those dimensions for the query too. A hit includes scene
object and mesh indices, the first triangle index offset, a scene-space position,
camera depth and distance. A miss returns an empty optional. The caller decides
how to interpret a hit. Tile and plane mapping stay in graphics.

## Drawing order

The world queue keeps opaque and masked sections in submission order, then draws
blended sections from far to near by object bounds center and overlays last.
Mixed models participate in both passes. Sorting is per object, so intersecting
transparent surfaces inside a model can still require more precise sorting.
Preview views retain their existing projection and depth conventions. Camera and
light culling math is shared. Shader programs and GPU allocations stay in OpenGL.
