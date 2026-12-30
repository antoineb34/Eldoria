# Editor workspaces

The editor starts in `main.cpp`. Option parsing and `--help` run before any
desktop resources are created. One `Application` owns the window, renderer,
assets, UI and all open workspaces. The application shows the window when
initialization is complete, polls events and presents once per visible frame.

## Opening and drawing a workspace

A workspace is one independent session. The application owns it through
`std::unique_ptr<Workspace>` and presents it as a tab. Two sessions can have
identical titles. ImGui identifies each by its stable object address.

`PlaytestLauncher` owns the spawn fields. On a valid request it constructs a
`PlaytestWorkspace` using the application's assets and renderer. Each playtest
owns its offline session, runtime, viewport and input. Its runtime owns its
world scene and camera. The viewport owns the offscreen render target.

The selected workspace draws and advances. Hidden sessions keep their state.
On a switch or minimize, the old workspace releases held input. The editor
defers destruction of closed workspaces until the frame has been presented,
so queued UI images keep their textures. On exit, workspaces and UI are
destroyed before the renderer, and the window is destroyed last.

## Adding another type

Implement `Workspace::draw` and `releaseInput`. Keep the document, tools,
camera and any views with that workspace. A 2D canvas can skip the 3D
viewport entirely. Pass required shared resources into the constructor.
Open the workspace from the application's controls before iterating tabs.

## Smoke check

1. Launch `eldoria-editor --cache DIR`. Submit empty coordinates and verify
   the editor reports the issue without opening a tab.
2. Open the same valid tile twice. Orbit and zoom the first tab. Switching
   between tabs should restore each camera independently.
3. Resize and minimize the window. After restoring it, close one tab and
   confirm the other still responds. Close the last tab and open another.
