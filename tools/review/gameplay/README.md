# Live gameplay review toolkit

The toolkit runs two stock ElClient windows against a fresh ElServer. It
drives window-relative mouse and keyboard input on X11, captures full window
PNGs, and checks what the server confirmed to each player in the same tick.

## Run the Oakwatch replays

Use the CMake setup and private fixture package from the [consolidation
review](../consolidation/README.md). Enable `BUILD_TESTING` and build
`eldoria_review_ticks`. The review target links Eldoria's existing protocol
library. The launcher still runs the packaged client and server. Stage a
disposable copy of the fixture package and set `ELDORIA_REVIEW_FIXTURES` to its
parent directory. The launcher checks the executable and cache manifests.

The driver needs Python 3.11 or later, Xvfb, xdotool, ImageMagick's `import`,
and `glxinfo`. Use a private X display with Mesa llvmpipe and isolated local
TCP. From the repository root:

```bash
cmake --build build --target eldoria_review_ticks
export SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy
export LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=2
export XDG_CACHE_HOME="$PWD/exports/gameplay-testing/xdg-cache"
mkdir -p "$XDG_CACHE_HOME"
unshare --user --map-root-user --net bash -c '
    set -e
    ip link set dev lo up
    exec xvfb-run -a -s "-screen 0 1600x900x24 -nolisten tcp" bash -c '\''
        set -e
        python3 tools/review/gameplay/oakwatch.py woodcutting exports/gameplay-testing/woodcutting
        python3 tools/review/gameplay/oakwatch.py melee exports/gameplay-testing/melee
    '\''
'
```

Supply a new output directory for each run. A run writes PNGs, server and
client logs, a GLX renderer report, the original packet streams and decoded
per-client JSON Lines. Named JSON files select completed ticks that establish
the scenario's transitions. For example, compare the two snapshots in
`chop-completed.json` to the snapshots in `arrival.json`. The driver prints
the tick numbers and exits nonzero when a wait or assertion fails.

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
