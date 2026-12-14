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
and movement changes keep their order. Online clicks use the shared world
terrain ray picker. Clicks and I/J/K/L send the same movement requests. The local avatar predicts at most one tile ahead
from the latest authoritative tile. A sequence and route index identify
which tile the server accepted, including routes that revisit a tile.
Rejection or interruption clears speculative movement and applies the
authoritative tile. Remote actors interpolate received positions and own
their playback clocks and scene slots. They share the online avatar's
read-only animation models and use the existing scene and renderer.

Run ElClient with `--offline` for the single-client mode. Movement,
running, and the local appearance controls remain available in that mode.
Without flags, ElClient tries the default loopback server and falls back to
offline mode if it cannot connect. Pass `--port PORT` to require an online
connection. Both executables use port 43594 by default.

The eight-player admission limit, fixed avatar, preloaded map, and
walking-only movement are milestone settings. The wire format and
connection state machine have no dependency on those settings or on
asset cache revisions. Two-step movement will need enough path detail
for remote animation through turns. Different avatars will need a
presentation identifier independent of asset source. The current full
roster sidesteps per-client interest and delta state while the playable
world is small.

See [protocol v2](../../src/runtime/protocol/README.md) for the wire
format and [ElServer](../../src/apps/elserver/README.md) for tick ordering.

## Interactive desktop demonstration

From the multiplayer checkout, build both apps and run the launcher in a
terminal in your Fedora desktop session. By default it uses `build/bin`
and the checkout's `cache/`. Pass the directory that contains your
existing cache when it lives in another checkout.

```bash
cmake --build build --target elserver elclient --parallel
./tools/run-multiplayer-demo.sh /home/clizard34/projects/Eldoria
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
