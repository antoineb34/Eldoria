# Eldoria

Eldoria is a C++20 RuneScape-317 game ecosystem built around three
applications sharing one set of reusable modules:

- **ElForge** — asset inspection/content tooling
- **ElClient** — player-facing game client
- **ElServer** — authoritative gameplay server

## Architecture

```text
Applications and supported tools
    ├── Forge → Graphics, World, Assets and Render
    ├── Game → World and Assets
    └── Network → Protocol
Graphics → World, Assets and Render
World → Assets → Storage → Binary
Render → Math and Host
```

| Module | Owns |
|---|---|
| `binary` | Primitive byte operations and compression |
| `storage` | Physical cache and archive access, staged writes and rollback |
| `assets` | Native asset representations, codecs, metadata and typed Stores |
| `graphics` | Editable model documents, appearance assembly and render resources |
| `render` | Generic models, textures, scenes, poses, cameras, picking and backends |
| `world` | Constructed regions, terrain, placements, collision and streaming |
| `forge` | Editing operations, sessions, recipes and coordinated publication |
| `game` | Authoritative gameplay simulation |
| `audio` | Playback and runtime audio processing |
| `protocol` and `network` | Packet codecs and communication |
| `math` and `host` | Mathematical primitives and platform integration |
| `apps` | Application composition, configuration, interaction and presentation |

The [asset and rendering architecture](docs/asset-to-rendering.md) traces
native assets into runtime and editable representations. The
[authoring guide](tools/AGENTS.md) starts with command discovery and leads
through working copies, drafts, captures and publication. The
[application content guide](docs/systems/application-content.md) describes
project manifests and launch options.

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
bzip2, libwebp, and OpenSSL, plus Python 3 with Jinja2 for GLAD code generation.
For MIDI playback, install FluidSynth development files and pkg-config. At runtime,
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

## Worldbuilding Studio

[Install the standalone authoring workspace](tools/worldbuilding/README.md)
to connect a fresh artist session to an existing ElForge project. Start with
the [Birch Bend terrain study](tools/worldbuilding/art/BRIEF.md) and review
matched captures in the [local reference board](tools/worldbuilding/art/README.md).
See [project history and capacity](docs/systems/forge-project-releases.md)
for native commit and recovery behavior.

## Development direction

The foundation is being frozen before substantial ElClient work begins.
Architecture changes after that point should be driven by concrete
client/server requirements rather than speculative reorganization.
