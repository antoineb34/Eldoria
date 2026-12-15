# Multiplayer foundation

ElServer owns online players, including identity, current tile, facing,
and route progress. The run loop holds sessions, and each admitted session
holds a player ID. The run loop publishes a complete player roster after
processing joins, leaves, and movement. The recipient's snapshot fields
acknowledge the last route it sent. Server and client use the same spatial
collision implementation on their independently loaded runtime regions.

ElClient applies incoming typed messages on the SDL thread. It spawns
from the first authoritative snapshot. While the SDL thread is busy, the
receive queue can collapse consecutive snapshots with identical state. Roster
and movement changes keep their order. Online and offline clicks pick from
the terrain drawn by ElClient. Clicks and I/J/K/L use the same online movement
requests. The local avatar predicts at most one tile ahead from the latest
authoritative tile. A sequence and route index identify which tile the
server accepted, including routes that revisit a tile. A confirmation of an
in-flight prediction lets that step finish. Further confirmed adjacent
steps wait in playback order for the local avatar and for each observer.
Rejection or interruption ends the affected route. A conflicting
prediction or a discontinuous position applies an authoritative correction.
Remote players share the local avatar's read-only animation models and use
the existing scene and renderer.

Players always run in live and offline play, with unlimited energy. ElServer
publishes one validated adjacent step per 300 ms tick. Each complete tick
preserves that step for the mover and observers, including through turns.
Live combat, resource and item durations retain their authored real-time
lengths, and NPC movement keeps its 600 ms cadence.

Run ElClient with `--offline` for the single-client mode and its local
appearance controls.
Without flags, ElClient tries the default loopback server and falls back to
offline mode if it cannot connect. Pass `--port PORT` to require an online
connection. Both executables use port 43594 by default.

The eight-player admission limit, fixed avatar, and preloaded map are
milestone settings. The wire format and
connection state machine have no dependency on those settings or on
asset cache revisions. Two-step movement will need enough path detail
for remote animation through turns. Different avatars will need a
presentation identifier independent of asset source. The current full
roster sidesteps per-client interest and delta state while the playable
world is small.

## Gameplay protocol

Protocol v3 checks the Eldoria gameplay content ID before the server
admits a player. The server reports an explicit reason when it refuses an incompatible
protocol or gameplay content ID. Oakwatch and the original movement demo
share the authored content ID. Visual cache variants can connect when they
supply the required authored placement. Each connection uses one sequence
for Walk, Chop, Take, Drop and Cancel. The server executor runs socket intake and the
simulation timer. The timer drains the bounded ingress queue in the
order receive callbacks delivered commands. The session supplies the
actor's ID. Disconnect discards that session's pending commands and the
next tick removes its player. A reconnect receives a fresh identity
and current world view.

The server sends public actor poses and visible objects and piles paired
with one recipient's private inventory, Woodcutting state and outcomes.
The client socket thread stages the complete view through TickComplete,
then the SDL thread applies it. Consecutive identical views can collapse
when neither carries events. Changes in observable state and command
receipts keep their order. An interaction takes its movement and facing
from the server. A manual walk predicts against the sequence returned by
the same session allocator. Both paths use absolute east x, north y and
the effective movement plane.

Online playback advances on elapsed frame time and carries unused time into
the next available step. ElClient advances already available movement before
applying newly received ticks, so a batch received after a stall starts from
the current pose. A queued destination normally waits for the current step to
settle. When confirmed steps are buffered, a replacement can use the latest
authoritative tile immediately while the older confirmed steps keep playing.

The Interface and Graphics adapters receive those complete ticks from
ElClient's SDL thread. The session resets local inventory and menus on
disconnect. See the [wire format](../../src/runtime/protocol/README.md),
[gameplay contracts](gameplay-contracts.md), and
[coordinate system](coordinate-system.md).

## Two-client Oakwatch woodcutting demonstration

With ElClient and ElServer built and the Oakwatch cache in the checkout,
run the launcher from a terminal in your Fedora desktop session.

```bash
./tools/run-multiplayer-demo.sh --woodcutting --software-gl
```

The launcher starts a private loopback server and two named client windows.
Choose `--software-gl` for the Mesa llvmpipe diagnostic fallback or
`--hardware-gl` for system OpenGL. The affected Intel setup has a dedicated
diagnostic run and an incident record. [Intel graphics compatibility](intel-graphics-compatibility.md)

Each player starts with a Bronze axe. Click the oak east of spawn to walk
into range and chop. The Inventory and Skills tabs show the awarded log and
Woodcutting XP. Right-click the log to Drop it, then click the rendered pile
to Take it. The other player can take an unclaimed pile after its private
interval. Choose Cancel from a world context menu or walk away to interrupt
chopping. Press F6 for Enhanced Classic and again for Classic. The launcher
prints the port and logs for reconnect and troubleshooting.

To run the native ground-pile resource regression on an isolated X11
display, build the test targets and supply the same local cache.

```bash
SDL_VIDEODRIVER=x11 LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe \
  ELDORIA_GPU_TEST_CACHE="$PWD/cache" xvfb-run -a \
  ctest --test-dir build -R 'Ground pile resources stay bounded' --output-on-failure
```

## Movement demonstration

From the repository checkout, build both apps and run the launcher in a
terminal in your Fedora desktop session. By default it uses `build/bin`
and the checkout's `cache/`. Pass the directory that contains your
existing cache when it lives in another checkout.

```bash
cmake --build build --target elserver elclient --parallel
./tools/run-multiplayer-demo.sh
```

The launcher starts ElServer on a free loopback port and opens two SDL
windows named **Eldoria - Player A** and **Eldoria - Player B**. If GNOME
stacks the windows, focus each and use **Super+Left** and **Super+Right**
to put them side by side.

1. Confirm that each title shows a different player ID and **1 remote**.
2. Before moving A, focus its window and press **L**. The client predicts
   an eastward step. The server rejects it and A returns to the spawn tile.
   The title shows **Walk rejected - position corrected**. The server log
   records the rejected sequence.
3. Move A north with **I** or walk by clicking open ground. Switch to B and
   move it independently with **I/J/K/L** or a click. Watch its avatar
   animate in A. Camera controls remain local to each window.
4. Close B. A shows **0 remote** and B's avatar disappears. To reconnect
   while A is still open, use the printed port and, from the data directory,
   run `/path/to/multiplayer/build/bin/elclient --port PORT --title "Eldoria - Rejoined"`.
   The new connection gets a new ID. Close both windows or press Ctrl+C
   in the launcher terminal to shut down the demo.

The demonstration flag adds one temporary server-side collision edge from
A's spawn to the east. Normal launches use the map's existing collision.
The fixture is isolated in ElServer's demo setup and needs no changes to game
data. Remove it when the demonstration can use a regular game action that
reliably produces a client correction.
