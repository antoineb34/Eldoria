# Desktop host

Each desktop executable creates one `eld::Host`. Its window owns SDL video.
The renderer creates the graphics context for that window. The editor owns
its UI and the client owns its runtime. Destroy both before their host.

After setup, call `show()`. On the main thread call `processEvents()` once
per frame. It resets transient input, drains SDL's application-wide queue,
updates input for the host window and forwards events to the optional
handler. The handler is never stored. Stop when the function returns false.
The application controls update timing and calls `present()` after drawing.

The host depends on Platform and Renderer. It has no ImGui, gameplay or
network dependency. Do not poll independently from individual editor tabs.
