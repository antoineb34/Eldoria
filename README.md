# Eldoria

Eldoria is a C++20 RuneScape-317 game ecosystem built around three
applications sharing one set of reusable modules:

- **ElForge** — asset inspection/content tooling
- **ElClient** — player-facing game client
- **ElServer** — authoritative gameplay server

## Architecture

```text
data        static source content + decoding
    |
    +------> graphics -----> render
    |
    +------> audio
    |
    +------> world --------> game
               |
               +-----------> network

platform     machine/library integration

apps/
    elforge
    elclient
    elserver
```

### Module ownership

The audio, game, map, math, network, protocol, render, and world modules live
directly under `src/`.

| Module | Owns |
|---|---|
| `storage` | Native cache and archive read and publication APIs |
| `assets` | Native asset Stores, codecs, and decoded data |
| `graphics` | Builders and shared model and texture libraries |
| `render` | Generic models, textures, scenes, cameras, and rendering backends |
| `audio` | Playback and runtime audio processing |
| `world` | Loaded regions, terrain, locations, and spatial rules |
| `map` | Map authoring and revision publication |
| `game` | Reusable gameplay rules |
| `network` | Client/server transport |
| `protocol` | Wire formats and packet codecs |
| `math` | Shared mathematical primitives |
| `platform` | SDL/OS/library integration |
| `apps` | Application orchestration and presentation |

Runtime applications may compose shared modules, but shared modules must not
depend back on runnable apps.

## Data status

The production data layer handles the main 317 cache structures used by the
game: cache storage, archives, definitions, models, animations, maps,
interfaces, sprites/images/textures/fonts, and MIDI. Native floor authoring
publishes through `FloorStore` and `ArchiveWriter`.
[Asset-to-rendering architecture](docs/asset-to-rendering.md)

Remaining legacy source-format work:

- chat-filter (`wordenc`) data
- classic sound effects
- version/checksum manifest metadata

Old reverse-engineering/reference implementations are deliberately not kept
inside production `src/`; the production decoders are now the source of truth.

## Build

For a fresh worktree, shared private assets, and acceptance launches, follow
the [developer setup](docs/development-setup.md).

Install Git, CMake 3.20 or newer, a C and C++20 toolchain, and a build tool
such as Make or Ninja. Install the development packages for SDL3, OpenGL, zlib,
bzip2, and OpenSSL, plus Python 3 with Jinja2 for GLAD code generation. For MIDI
playback, install FluidSynth development files and pkg-config. At runtime,
install a system `.sf2` SoundFont or set `ELDORIA_SOUNDFONT` to its path.

The first configure needs GitHub access for the pinned Asio, GLAD, and
midifile revisions, plus Catch2 when tests are enabled. Git supplies the
pinned ImGui revision through the submodule.

From the root of a clean checkout, initialize the submodule, build, and run
the cache-free tests. The presets require CMake 3.21 or newer.

```bash
git submodule update --init --recursive
./tools/dev-heavy.sh configure --preset development
./tools/dev-heavy.sh build --preset development
./tools/dev-heavy.sh test --preset fast
```

Tests are opt-in. See the [test guide](tests/README.md) for single-purpose
builds, additional test presets, and full qualification with native fixtures.
The [development build guide](docs/development-builds.md) covers job limits
and coordination across worktrees.

## Launch

See [application content](docs/systems/application-content.md) for explicit
cache, world, profile, and workspace selection.

Place your cache's `main_file_cache.dat` and `main_file_cache.idx0` through
`main_file_cache.idx4` under `cache/`. Run the commands from the checkout
root so the applications can find it. The GUI applications need a display,
and ElClient uses OpenGL 3.3. For ElForge Debug builds, install JetBrains Mono
at `/usr/share/fonts/jetbrains-mono-fonts/JetBrainsMono-Regular.otf`.

| Application | Command |
| --- | --- |
| ElServer | `./build/development/bin/elserver` |
| ElClient online | `./build/development/bin/elclient --port 43594` |
| ElClient offline | `./build/development/bin/elclient --offline` |
| ElForge | `./build/development/bin/elforge` |
| Dataset builder | `./build/development/bin/eldoria_dataset_builder` |

Start ElServer in a separate terminal before launching the online client.
ElServer listens on loopback by default. ElClient starts in Classic. Press
**F6** to switch to Enhanced Classic. To start a local server and two clients
using the same cache, run `./tools/run-multiplayer-demo.sh`.
[Multiplayer walkthrough](docs/systems/multiplayer.md) ·
[Scenery editor](docs/systems/scenery-editor.md) ·
[Coordinate system](docs/systems/coordinate-system.md)

Individual targets:

```bash
cmake --build build --target elforge
cmake --build build --target elclient
cmake --build build --target elserver
cmake --build build --target eldoria_dataset_builder
```

## Development direction

The foundation is being frozen before substantial ElClient work begins.
Architecture changes after that point should be driven by concrete
client/server requirements rather than speculative reorganization.
