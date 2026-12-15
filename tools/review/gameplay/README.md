# Live gameplay review toolkit

The toolkit runs two stock ElClient windows against a fresh ElServer. It
drives window-relative mouse and keyboard input on X11, captures full window
PNGs, and checks what the server confirmed to each player in the same tick.

## Run the Oakwatch replays

Use the CMake setup and private fixture package from the [consolidation
review](../consolidation/README.md). Enable `BUILD_TESTING` and build
`eldoria_review_ticks`. The review target links Eldoria's existing protocol
library. Set `ELDORIA_REVIEW_FIXTURES` to the shared private fixture directory.
Set `ELDORIA_REVIEW_BUILD` to your CMake build directory to review the local
executables. With that variable unset, the replays use the manifest-verified
stock executables. Both selections verify the cache fixtures.

The launcher uses Linux user and network namespaces, `unshare`, `ip`,
Xvfb, `xauth`, and Python 3.11 or later. The driver uses `xdotool`,
ImageMagick's `import`, `glxinfo`, and Mesa llvmpipe. From the repository root,
after setting `ELDORIA_REVIEW_FIXTURES`:

```bash
tools/dev-heavy.sh build build --target elclient elserver eldoria_review_ticks
export ELDORIA_REVIEW_BUILD=build
tools/review/gameplay/run.sh python3 tools/review/gameplay/oakwatch.py \
  woodcutting exports/gameplay-testing/woodcutting
tools/review/gameplay/run.sh python3 tools/review/gameplay/oakwatch.py \
  melee exports/gameplay-testing/melee
```

`run.sh COMMAND [ARG ...]` brings up loopback in a private network namespace
and starts an authenticated Xvfb with X11 TCP disabled. It passes through the
command's input, output, and exit status. It forwards interrupts to the
command, allows normal cleanup, and closes any remaining processes in the
command's process group before removing the display. The session stops each
client, closes and joins its relay, and gives the decoder EOF before stopping
the server. Startup errors keep their original cause and per-process logs.

Supply a new output directory for each run. A run writes PNGs, server and
client logs, a GLX renderer report, the original packet streams and decoded
per-client JSON Lines. Named JSON files select completed ticks that establish
the scenario's transitions. For example, compare the two snapshots in
`chop-completed.json` to the snapshots in `arrival.json`. The driver prints
the tick numbers and exits nonzero when a wait or assertion fails.

## Explore interactively from an agent session

Open a persistent terminal and start the standard Python asyncio console
through the same isolated launcher. The console keeps the game running while
you inspect screenshots or decide which action to send next.

```bash
PYTHONPATH="$PWD/tools/review/gameplay" \
  tools/review/gameplay/run.sh python3 -m asyncio
```

```pycon
>>> from contextlib import AsyncExitStack
>>> from pathlib import Path
>>> from session import Session
>>> output = Path("exports/gameplay-testing/exploration").resolve()
>>> output.mkdir(parents=True)
>>> resources = AsyncExitStack()
>>> session = Session(resources, output)
>>> await session.start("combined", Path("build/bin/eldoria_review_ticks").resolve())
>>> a, b = session.windows
>>> await a.focus()
>>> await a.capture("before")
>>> print(output / "before.png")
```

Open that PNG with your image viewer. Use the visible controls to choose
window-relative pixels. For example, right-click with
`await a.click((x, y), button=3)`, capture the open menu, and left-click the
desired row. `await a.key("Escape")` dismisses a menu and `await a.hover((x, y))`
positions the pointer without clicking. Use `await b.focus()` before driving
the other player. You can pick `default`, `melee`, `skilling`, or `combined`
when calling `Session.start` to explore the corresponding stock profile.

Capture before the action and record the most recent observed tick. Then
wait for confirmed state with a predicate suited to the action you chose.
This example checks that A moved to a different tile. Use it after picking
an open destination or when trying the stock movement keys.

```pycon
>>> owner_tile = lambda view: next(p["tile"] for p in view["players"] if p["id"] == view["owner"])
>>> before = await session.match("current players", after=session.observed_tick() - 1)
>>> await a.key("i")
>>> after = await session.match("A moved", after=before[0]["tick"], predicate=lambda pair: owner_tile(pair[0]) != owner_tile(before[0]))
>>> print(owner_tile(after[0]))
>>> session.checkpoint("movement-confirmed", after)
>>> await a.capture("after")
>>> await resources.aclose()
```

The pair contains A's view followed by B's view of the same tick. Inspect
fields such as `inventory`, `events`, `objects`, or `npcs` from either view.
Call `await resources.aclose()` if startup fails or when you finish. Use a
fresh `Session` and output directory for another run. For a scripted
exploration, scope the entire session with `async with AsyncExitStack() as resources`
so exceptions close it automatically.

Run the relay and subprocess cleanup checks inside the launcher:

```bash
tools/review/gameplay/run.sh python3 tools/review/gameplay/test_cleanup.py
```

## Ownership and data flow

- `session.py` starts and stops the stock launcher processes, matches client
  windows, sends X11 input, and keeps the run evidence. Scenario code calls
  `Session.match` to wait for state from both players at the same tick.
- [The loopback relay](../loopback_relay.py) forwards each stock frame with
  its original payload. It reports a copy to its observer. The existing
  [skilling replay](../skilling-preview/README.md) uses the same relay.
- `eldoria_review_ticks` reads the server stream, checks admission and
  recipient identity, and writes JSON only after the existing
  `GameplayTickDecoder` accepts a complete bundle. It projects roster,
  inventory, object, ground-item, action, and combat observations. It also
  works offline on a retained stream. Pass `--skilling` for Combined and
  Skilling Draft streams, which include the additional skilling frame.
  Session uses `--live` so an intentional disconnect can leave a partial
  final tick after valid ticks. Offline decoding checks for a complete tail.
- `oakwatch.py` supplies the fixture-specific coordinates, item IDs, request
  checks, and expected outcomes. The Woodcutting replay checks the exact
  picked tree revision, both clients' stump, and the owner's Log and XP.
  The melee replay checks Wield with both revisions, Attack against the exact
  Goblin life, damage, both clients' defeat event, owner XP and the Bones pile.

The Oakwatch coordinates target the fixture's Classic 765×503 arrival view.
Melee waits for the wandering Goblin to reach a sampled tile and checks the
menu before selecting the first row. The PNGs support visual inspection.
The toolkit's automated assertions use decoded protocol state and the stock
requests induced by the input. For another fixture or camera, provide
scenario-specific inputs and assertions. The JSON schema is a local review
format tied to the current protocol build.
