# Platform

Each application owns its `Window`. The window keeps SDL video initialized
through its `Video` member and destroys the native handle before releasing video.
The desktop default requests a resizable high-DPI OpenGL surface. Offscreen
windows stay hidden at the requested size. Callers may pass other SDL flags.
SDL selects the window pixel format before creation. The render module creates
the context and presents frames. `Input` tracks keyboard and pointer activity.

`Eldoria::PlatformUI` provides Dear ImGui, SDL event support, the shared theme
and widgets. Rendering and presentation belong to the selected render backend.
