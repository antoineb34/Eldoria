# Online rapid-click movement replay

Integration base is `01c760478a21ff0528640080df4b8c3db26226e4`. Apply this movement checkpoint separately from the Interface hitsplat work. Functional approval for the base retains a rapid-click correction requirement. This replay covers movement only.

## Reproduction

Both viewport and minimap Walk selections reach `Client::walkPlayerTo` and the shared online submission path. The deterministic replay supplies both selection sources after the picking boundary. It drives ingress in send order, runs the authoritative gateway, encodes and decodes each complete tick, and interpolates the local avatar with `PlayerController`. It uses world tiles in `(x,y,effective plane)`. The old dispatch condition is exercised explicitly in the same replay.

| Event | Predicted or rendered state | Server result |
| --- | --- | --- |
| Tick 1, then Walk sequence 1 toward `(10,8,0)` | Start at `(8,8,0)`; interpolate east toward `(9,8,0)`. Click again while the request is in flight. | Tick 1 confirms `(8,8,0)`. |
| Tick 2, replace with a click at `(9,9,0)` | Avatar is still interpolating toward `(9,8,0)` after 0.2 s. | Accepted sequence 1, one step, at `(9,8,0)`. |
| Tick 3 with old dispatch | Sequence 2 was sent from `(9,8,0)` while the avatar still headed east. The complete tick disagrees with the current animation target and enters the existing correction branch. | Accepted sequence 2, one step, at `(9,9,0)`. |
| Tick 3 with settled dispatch | The last click waits until the avatar finishes east. It replaces the interim click. Sequence 2 now starts at the center of `(9,8,0)` and interpolates north. | Accepted sequence 2, one step, at `(9,9,0)`. The animation target agrees with the snapshot. |
| Tick 3 with local collision at `(9,9,0)` | Pathfinding cannot reach the replacement destination. The queue emits no sequence 2. | Sequence 1 continues to `(10,8,0)`. |
| Tick 3 with server-only collision at `(9,9,0)` | Sequence 2 predicts north. The client corrects to the authoritative tile and clears the rejected route. | Rejected sequence 2, zero steps, `InvalidWalk`, at `(9,8,0)`. |

The authoritative gateway advances requests before movement and publishes the resulting position, last walk sequence, step count, and outcome. An acknowledgement can therefore reach the client while the previous local interpolation is still moving. The client now keeps the latest queued intent until its interpolation ends and its local tile matches the confirmed tile. It checks the queue after complete-tick reconciliation and before continuing a route at a finished step. Sequence allocation, local pathfinding, and authoritative rejection still use the existing paths. [Client movement](../../src/apps/elclient/ClientMultiplayer.cpp) · [Gateway](../../src/apps/elserver/app/GameplayGateway.cpp) · [Replay](../../tests/runtime/OnlineMovementTests.cpp)

## Private stock follow-up

Use the combined candidate with the separate Interface checkpoint after Engineering integration. Join the private melee server and repeat a two-tile walk followed by a quick perpendicular replacement from the viewport, then from the minimap. Keep the local avatar and walk flag visible and capture the old and new targets. Also click an impassable tile. The client should finish the current step before changing direction, keep the legitimate server correction behavior, and send no route to an unreachable locally blocked target. The automated replay does not open a socket, launch SDL, or exercise clicking rendered pixels. Private stock observation and the separate stale-menu checks remain pending.
