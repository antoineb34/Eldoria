# Platform

Each desktop host owns its `Window`. The window acquires
SDL video before window creation and releases it after the native handle
is destroyed. The pointer returned by `native()` is borrowed.

Choose a `GraphicsApi` and optionally a `Window::Mode`. Both modes start
hidden. Desktop windows support resizing and high pixel density. Offscreen
windows are hidden native windows for rendering without a visible desktop.
The platform requests the pixel format before creation. The renderer owns
the graphics context and presents frames.

On the main thread, call `platform::pollEvent` to drain SDL's shared queue.
Dispatch events to input and any UI, then use `platform::requestsClose`
with the window ID to distinguish process quit from a specific window close.

The editor uses `Eldoria::UI` in `src/ui` for ImGui, themes, widgets and UI backends.

## Desktop input

`Host::processEvents` starts a frame, filters by window ID in `Input` and also
forwards raw events to the optional UI handler. Query `host.input()` after
polling. Keyboard positions use `Key` (or SDL scancodes for unnamed keys).
For shortcuts use the modifier snapshot on the relevant ordered key event.
For typing use committed UTF-8, never a scancode. The IME preedit persists
until updated, committed or cancelled. Selection offsets count characters.

`events()` is a borrowed span valid until the next input mutation. Each entry
owns its text and drop payloads. Coordinates use SDL window units, so convert
to framebuffer pixels for high-DPI picking. Scroll and motion sum per frame.
Button drag delta only counts motion while held. Drag distance measures the
furthest excursion from the press, with a default four-unit drag threshold.
Focus loss cancels held buttons without synthesizing completed clicks.
Earlier events remain in order. When replaying events, handle FocusLost and
Minimized as cancellation boundaries.

`InputControls.h` exposes main-thread clipboard, cursor, relative mouse,
capture and native text/IME controls. Enable text entry only for the active
field. Leave ImGui-managed text fields and cursor updates to its SDL backend.
An application that explicitly captures the mouse should release capture
when a drag ends or is cancelled. Event delivery by itself does not determine
which editor panel should act. File drops provide paths and never open files.

Build and run `eldoria_input_tests` for synthetic event tests without a display.
