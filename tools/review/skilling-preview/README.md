# Paired stock-client skilling preview

## Source pin and retained evidence

This private draft uses accepted base `d2bb9f1360030b55c62433cc8b681685f5c3799e`. Its source composition comes from the retained Networking 01–07, stock Interface, preview Copper-pit ground, world hover, and native work/fire presentation. The original flattened patch is preserved in the Networking export for AD-20261214-182727-172498-03, SHA-256 `e092fb3995c6680f63a70bb6bcd7a381bd8935dbf432a5a0fa033623b4027727`. The preview-only starter grant is two Logs. Canonical Copper, ignition XP, and legacy admission retain their source rules.

## Local verification

From the registered Networking worktree use the approved shared workflow:

```sh
dev=/home/clizard34/.local/share/eldoria-architect/telegram/development.py
python3 -B "$dev" networking configure
python3 -B "$dev" networking build --target elclient elserver eldoria_gameplay_network_tests eldoria_interface_tests
python3 -B "$dev" networking test --no-tests=error -R 'Skilling paired (complete ticks|relay socket-free checks)|Skilling draft snapshot is mandatory|Classic Mine|Stock skilling|Legacy complete ticks|Drop intent|Confirmed skilling rejection'
```

The paired C++ test advances the authoritative world and exchanges encoded complete ticks in memory. When Python 3 is available, CTest also registers the relay check. It feeds complete v4 frames to both relay traces and verifies that the recipient views stay private. Neither check opens sockets. When private loopback execution is authorized, run the full gameplay-network CTest suite and execute the stock replay below.

For the mismatch control use the default online client against the draft server, separately from the replay ports, and require incompatible-content refusal before world admission. The reverse mismatch is covered by the exact-ID admission CTest. The paired run assumes a fresh server and two fresh draft sessions.

## Paired replay

Set `source` and `build` to the checkout and build directory for the same checkpoint. Use the authorized private display and run the binaries from the native asset working directory `/home/clizard34/worktrees/Eldoria/editor-integration`. Use separate terminals so the relay shows the prompts and the stock client/server logs can be kept separately. The server binds ephemeral loopback:

```sh
cd /home/clizard34/worktrees/Eldoria/editor-integration
"$build/bin/elserver" --skilling-draft --port 0
```

Pass the printed server port to the observer. The initial JSON line contains two ephemeral loopback ports ordered by client number.

```sh
set -o pipefail
python3 -B "$source/tools/review/skilling-preview/paired_replay.py" --server-port "$server_port" | tee "$replay_log"
```

Launch one client per printed port. Use the same renderer mode for the matched visual evidence, then repeat with the alternate mode if needed.

```sh
env -u MESA_LOADER_DRIVER_OVERRIDE -u LIBGL_ALWAYS_INDIRECT \
  LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=2 \
  "$build/bin/elclient" --skilling-draft --port "$client_port" --title "$client_title"
```

1. Both clients wait for the starter snapshot. The observer verifies each private bag contains Bronze pickaxe, Tinderbox and two Logs, with zero Mining and Firemaking XP.
2. A clicks Mine Copper once. Leave B idle and watch the same rock. After the relay reports depletion and revival, B mines the revived rock once with A idle. The relay checks both wire refs, one ore and +175 XP tenths only for each actor, requester-only completion, and one shared public rock revision per stage. Allow sufficient time for possible mining misses.
3. A walks onto clear ground near the pit. After arrival A uses Tinderbox on Logs. Only A loses one Log and gains 400 XP tenths. The relay reports the ignition acceptance, pose, and fire start after four ticks, then independently checks both streams for the same fire lifetime ID, absolute tile, plane, and expiry through all 100 active ticks.
4. Capture both clients immediately after ignition. The fire occupies the original tile. When the west edge and destination are open, A stands one tile west and faces west. When blocked, A stays on the fire tile. Have both peers stand on the original fire tile before expiry and aim both cameras at it. At expiry the relay requires removal and one public Ashes pile on that tile. Both operators Take the visible pile together. The relay checks the same authoritative pile ID on both outgoing requests, one award and one denial in the same complete tick, only the winner's inventory revision changing, and no skill XP change. An attempt whose second click arrived in a later tick fails this contention check and needs a fresh replay.
5. Keep both clients connected through the PASS line. The relay never injects moves, actions, responses or stock-client state. All evidence it reports comes from the traffic through its two private listeners. Operator UI interactions and image captures remain manual.

## Graphics evidence and status

Preserve the JSON lines `ignition-accepted`, `ignition`, and `expiry-with-public-ashes`. Capture A and B from matched camera orientation, zoom and renderer mode with the fire tile in both views. Record the recipient ID and capture time alongside the shared fire ID, tile, plane, start and expiry ticks. Get two active-fire frames separated in time, plus a frame after expiry showing the same tile and Ashes. Include both client logs, particularly any `Native fire animation unavailable` line. A correct relay result with missing flame on B gives Graphics a bounded trace from `Client::presentGameplayScene` through `WorldScene::presentFires` and `Client::updateFireAnimation` to `WorldScene::setFireFrame`. The native content binding is location 2732, sequence 475.

Stock replay and socket tests require the authorized private run. This is a private draft composition. Founder acceptance governs combined staging and publication.

## Gameplay west-step integration

The Gameplay successor starts at `4b2d42db5e933d6c075b9d1f2241b724717bcb6a`, whose tree is identical to `b8d2b7aabfed1922293804fdc4d3b8adfc9553ac`. Integrate the successor on that preview tree. The ignition complete tick already includes the authoritative player position and facing together with the fire at its captured origin. Networking needs the existing complete-tick projection. Interface should follow the confirmed actor pose and position and retain the original fire location. The optional step emits no separate walk request or receipt.

Exercise a known open west tile and a clipped west exit on separate fresh draft runs. Confirm the same 40 XP and one Log spent in both runs. A rejected ignition never moves the actor. Match the original tile, actor tile and facing, fire ID and ignition/expiry ticks in both views. After any west step, walk A back to the fire before the Ashes contention checkpoint. Stock owner isolation, exact expiry and contested Take still need the authorized two-client run.
