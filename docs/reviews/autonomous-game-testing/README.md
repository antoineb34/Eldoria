# Autonomous game testing pilot

[Live toolkit with Woodcutting and melee results](toolkit.md)

## Live result

On 2026-12-14, the Oakwatch Woodcutting build served two ElClient windows on
private Xvfb display `:160`. ElServer bound `127.0.0.1:32965` and admitted
players 1 and 2. The existing launcher used the normal Woodcutting mode.
GLX identified Mesa llvmpipe and reported `Accelerated: no`. Both clients used
their default Classic preset at 765×503 window pixels.

Player A started with one Bronze axe and an empty second inventory slot.
The first right-click, on a large tree beside the cottage, offered only
“Walk here” and “Cancel.” Escape closed the menu. The oak by the river to
the right of the cottage offered “Chop down Tree.” Choosing it with the mouse
made the avatar walk into range. The next frames showed a stump, a log in the
second slot, “Action completed.” and “You gain 25 Woodcutting XP.” Opening
the new item's menu showed “Examine Logs.” Choosing it displayed “A number
of wooden logs.” Player B saw the stump and Player A's movement while its
own inventory still contained only the Bronze axe.

| Frame | Observation |
| --- | --- |
| [Spawn](screenshots/01-before.png) | Player A has only the Bronze axe |
| [Chop menu](screenshots/03-chop-menu.png) | The visible riverside oak offers “Chop down Tree” |
| [Approach](screenshots/04-approach.png) | The avatar reaches the oak while it is still standing |
| [Reward](screenshots/05-inventory.png) | Stump, log icon and 25 XP in Player A |
| [Observer](screenshots/06-observer.png) | The same stump in Player B and an axe-only inventory |
| [Inventory menu](screenshots/07-log-menu.png) | The new item is identified as Logs |
| [Examine result](screenshots/08-examine-logs.png) | In-game item description alongside the reward |

All live actions went through SDL mouse and keyboard handling via X11 XTEST.
ElServer resolved the chop and published the owner inventory through the
ordinary protocol v3 tick. The client mapped that inventory to the rendered
slots. [Gameplay contracts](../../systems/gameplay-contracts.md) ·
[Confirmation adapter](../../../src/apps/elclient/GameplayInterfaceAdapter.cpp)

The replay steps below reproduced the Chop menu, the new Logs slot and the
25 XP message with a fresh server and two fresh clients.

## Existing capabilities

| Area | Available in Eldoria and on this host |
| --- | --- |
| Launch | ElServer runs without a display and accepts `--port 0` for a free loopback port. ElClient accepts `--offline`, `--port PORT` to require a connection, and `--title`. The two-client launcher accepts build, data and log paths and waits for joins. [Launcher](../../../tools/run-multiplayer-demo.sh) |
| Render and capture | SDL's X11 OpenGL path works with Xvfb and Mesa llvmpipe. ImageMagick `import -window ID` captures individual client frames, and an image viewer can inspect the full PNG. `glxinfo -B` confirms the driver. Two clients here rendered at roughly 2–3 FPS, so an input can take several hundred milliseconds to reach a rendered frame. |
| Player inputs | `xdotool` can focus a chosen window and issue window-relative mouse actions and real X11 key events. Escape and both mouse buttons were exercised. I/J/K/L movement, camera controls and F6 graphics switching are also available. [SDL event handling](../../../src/apps/elclient/Client.cpp) |
| Game state | The client already receives complete typed ticks with action outcomes, public actors and object stages, and a recipient-specific inventory and XP. `GameWorld::advanceTick` provides a separate headless simulation entry point for tests. Process logs report joins, disconnects, movement corrections and rendering counters. The live pilot used the HUD for gameplay assertions. [Multiplayer protocol](../../systems/multiplayer.md) · [Gameplay contracts](../../systems/gameplay-contracts.md) |
| Multiplayer | The same server and private X session supported two ordinary clients. Their window titles showed distinct player IDs and one remote player per client. The pilot verified public scenery replication and owner-specific reward presentation. The launcher also documents reconnect. [Multiplayer guide](../../systems/multiplayer.md) |
| World authoring | Local `integration/authoring-minimap` at `58560a3` has an offline scenery workspace and a native C++ API. `PlacementEditor` applies reversible edits to placements and groups. `PlacementRevisions` publishes a verified cache revision and reopens it with stable placement identities. Existing spatial tests exercised a building move and undo, group rotation across a seam, and save/reopen. Local World and Editor branches also have a terrain backend. |

The base for this worktree and the primary binary source checkout were both
`d27cb5e`. The existing build and its matching Oakwatch cache were copied into
a scratch runtime directory. The checkout's generic cache is a different asset
set. [Runtime checksums](evidence/runtime-sha256.txt) ·
[Renderer](evidence/glxinfo.txt) · [Window identities](evidence/windows.txt) ·
[Server lifecycle](evidence/server.log)

## Reproduce the live run

Use a working ElClient/ElServer build and the matching Oakwatch cache. Set
`BUILD` to the absolute directory containing `bin/elclient` and
`bin/elserver`, and `DATA` to a dedicated runtime directory containing
`cache/`. Run from the research checkout. The host must allow local
X11 and loopback sockets.

In the launch terminal:

```bash
export ELDORIA_DEMO_BUILD_DIR="$BUILD"
export ELDORIA_DEMO_LOG_DIR="$(mktemp -d)"
export SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy
export LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=2
export XDG_CACHE_HOME="$DATA/xdg-cache"
printf 'Run directory %s\n' "$ELDORIA_DEMO_LOG_DIR"

timeout --kill-after=5s 15m xvfb-run -a -n 160 \
  -e "$ELDORIA_DEMO_LOG_DIR/xvfb.log" \
  -s '-screen 0 1600x900x24 -nolisten tcp' bash -c '
    set -euo pipefail
    printf "%s\n" "$DISPLAY" >"$ELDORIA_DEMO_LOG_DIR/display"
    printf "%s\n" "$XAUTHORITY" >"$ELDORIA_DEMO_LOG_DIR/xauthority-path"
    glxinfo -B >"$ELDORIA_DEMO_LOG_DIR/glxinfo.txt"
    exec bash "$1" --woodcutting --software-gl "$2"
  ' bash "$PWD/tools/run-multiplayer-demo.sh" "$DATA"
```

After the launcher reports both joins, set `PROOF` in a second terminal to
the printed run directory. Resolve window IDs and inspect the captured frames
before proceeding:

```bash
export DISPLAY="$(cat "$PROOF/display")"
export XAUTHORITY="$(cat "$PROOF/xauthority-path")"
a=$(xdotool search --onlyvisible --name '^Eldoria - Player A' | head -n 1)
b=$(xdotool search --onlyvisible --name '^Eldoria - Player B' | head -n 1)
xdotool windowmove "$a" 20 40 windowmove "$b" 805 40 windowfocus --sync "$a"
xdotool getwindowname "$a" getwindowgeometry "$a"
xdotool getwindowname "$b" getwindowgeometry "$b"
import -window "$a" "$PROOF/01-before.png"

xdotool mousemove --window "$a" 349 182 click 3
sleep 1
import -window "$a" "$PROOF/03-chop-menu.png"
```

The coordinates are observations from the 765×503 default arrival view. If
the camera, cache, viewport or menu position differs, inspect the new capture
and choose the coordinates from that frame. At these coordinates, the next
left-click selects “Chop down Tree”:

```bash
xdotool mousemove --window "$a" 344 208 click 1
sleep 1.8
import -window "$a" "$PROOF/04-approach.png"
sleep 4
import -window "$a" "$PROOF/05-inventory.png"
import -window "$b" "$PROOF/06-observer.png"
```

Check the inventory and chat. If the action is still underway, capture a
fresh frame. The tree can respawn after 4.8 seconds, so take the observer
frame around the time of the award. Once the log is visible, open its menu
and inspect the result before clicking the Examine row:

```bash
xdotool mousemove --window "$a" 629 228 click 3
sleep 1
import -window "$a" "$PROOF/07-log-menu.png"
xdotool mousemove --window "$a" 631 269 click 1
sleep 1
import -window "$a" "$PROOF/08-examine-logs.png"
```

Ctrl+C in the launch terminal stops both clients, ElServer and the private
Xvfb instance. Run the commands in a separate terminal session from any
desktop automation.

## Verification and next step

The copied test executables passed 16 gameplay cases, 12 gameplay-network
cases, 4 interface cases, 1 ground-pile rendering case and 21 spatial and
authoring cases. The ground-pile case exceeded an initial 30-second limit
while both live clients were rendering. It passed on an idle private display.
No CMake targets changed. The live experiment reused the existing binaries.
The terrain backend, interactive authoring, client reconnect and hardware
rendering were outside this run. [Test results](evidence/test-summary.txt)

The run exposed two gaps for unattended regression testing. A visible tree
can be decorative, so input coordinates alone cannot establish a valid
interaction. The HUD verifies the user-facing result, while the current
process logs lack the complete tick, typed outcome and inventory delta
needed for a machine assertion.

Once the common baseline is ready, wrap the existing launcher in a bounded
Oakwatch smoke test. Keep mouse and keyboard input on Xvfb and save frames
at readiness, action selection and completion. Add an opt-in, read-only
diagnostic at the client's completed gameplay tick if the baseline still
lacks one. The smoke test can then wait for the Chop completion and assert
an exact log and XP delta on the same confirmed view while retaining the
screenshots to check the UI.
