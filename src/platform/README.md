# Platform

`Video` keeps SDL video initialized. `Window` owns a native SDL window, its
events and drawable size. The caller supplies SDL window flags. `Input` tracks
keyboard and pointer activity.

`Eldoria::PlatformUI` provides Dear ImGui, SDL event support, the shared theme
and widgets. Rendering and presentation belong to the selected render backend.
