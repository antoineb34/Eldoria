# ElServer

ElServer is authoritative for online players. ServerWorld owns the player
registry and composes the shared World for decoded regions and collision.
The app preloads the demonstration area with RegionProvider before it opens
the loopback TCP listener.

A single Asio executor runs socket callbacks and the simulation timer.
ServerRunLoop owns sessions. A session records its handshake phase, player
ID and one pending walk. At each tick the loop removes closed sessions,
admits waiting joins, processes walks, advances every player, and publishes
a complete roster with recipient-specific movement progress. A transport
close marks the session immediately and the next tick removes the player.
SIGINT and SIGTERM close the listener and active connections.

The milestone starts with an eight-player admission limit and one walking
step per 600 ms tick. The current region and spawn selection define a small
test area. They can be replaced by a world admission and loading policy when
the playable area expands. The protocol limit comes from frame size.

See the [interactive demonstration](../../../docs/systems/multiplayer.md#interactive-desktop-demonstration)
for the two-client launcher and the opt-in movement correction fixture.
