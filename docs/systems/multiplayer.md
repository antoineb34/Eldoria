# Multiplayer foundation

ElServer owns online players, including identity, current tile, facing,
and route progress. The run loop holds sessions, and each admitted session
holds a player ID. The run loop publishes a complete player roster after
processing joins, leaves, and movement. The recipient's snapshot fields
acknowledge the last route it sent. Server and client use the same spatial
collision implementation on their independently loaded runtime regions.

ElClient applies incoming typed messages on the SDL thread. It spawns
from the first authoritative snapshot. Clicks and I/J/K/L use the same
online movement requests. The local avatar predicts at most one tile ahead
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
