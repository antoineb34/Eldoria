# Eldoria tests

The [inherited inventory](inherited-tests.json) records the 357 approved host
cases, original targets and tags, source locations, purpose labels, and
fixture prerequisites. CTest labels use the exact case name, so a file or
target move preserves classification. Assign one purpose to each new case.
Catch2 tags can carry those labels for new cases. See the
[test migration manifest](migration-manifest.md) for the later relocation.

| Purpose | Scope |
| --- | --- |
| `unit` | A codec, algorithm, representation, or other isolated behavior |
| `integration` | Stores, composition, gameplay, or a subsystem spanning components |
| `corpus` | Parity and round trips against available native records |
| `visual` | Pixel, geometry projection, or GPU renderer comparisons |
| `e2e` | External application and staged cache workflows |
| `architecture` | Module boundaries and qualification infrastructure |
| `benchmark` | Explicit opt-in measurements |

The prerequisite labels `native-cache`, `private-fixtures`, `opengl`,
`sockets`, and `external-app` can overlap. The inventory separately records
disposable synthetic caches and native copies. The official overlay
fixtures are `qualification_overlay_visual` and
`qualification_overlay_raycast`. The hidden pose measurement is registered
only when `ELDORIA_BUILD_BENCHMARKS=ON`.

## Build and test commands

Use CMake 3.21 or newer for presets and qualification evidence. Run the
wrapper from your assigned worktree. It holds a worktree lock, a canonical
build-directory lock, and one of two shared project slots throughout each
command. It runs two jobs per slot. Keep the normal runtime/cache directory
for the project locks across your Eldoria worktrees.

```sh
tools/dev-heavy.sh configure --preset development
tools/dev-heavy.sh build --preset development
tools/dev-heavy.sh test --preset fast
tools/dev-heavy.sh test --preset unit
tools/dev-heavy.sh test --preset integration
tools/dev-heavy.sh test --preset visual
```

These local presets run without private assets. The `visual` preset uses
the offscreen software OpenGL driver for applicable cases. The `corpus`
preset additionally requires `ELDORIA_REVIEW_FIXTURES`.

```sh
ELDORIA_REVIEW_FIXTURES=/path/to/fixtures tools/dev-heavy.sh test --preset corpus
tools/dev-heavy.sh configure --preset core
tools/dev-heavy.sh build --preset core
tools/dev-heavy.sh test --preset core
```

`core` builds Binary and Storage with their tests and the architecture
checks. Other configure/build profiles are `client`, `server`, `editor`,
`tools`, `qualification`, and `benchmarks`. The server and core builds omit
SDL, OpenGL, GLAD, ImGui, and graphical modules. The tools build includes
Forge and the dataset builder and retains the existing OpenGL dependency.

```sh
tools/dev-heavy.sh configure --preset benchmarks
tools/dev-heavy.sh build --preset benchmarks --target eldoria_pose_tests
tools/dev-heavy.sh test --preset benchmarks
```

## Full native qualification

```sh
export ELDORIA_REVIEW_FIXTURES=/path/to/fixtures
tools/dev-heavy.sh configure --preset qualification
tools/review/consolidation/regressions.sh host build/qualification
```

For disconnected builds, pass the pinned source overrides from the
[developer setup](../docs/development-setup.md). The host runner builds
under the project locks, records the actual offscreen GL driver, runs
every required CTest case and the [109 historical gate names](historical-gates.json),
and executes independent World 005 prepare and readback. It verifies the
same completion set in the CTest console and JUnit XML. The socket-free
`offline` mode runs against the same native fixtures and still performs
independent World 005 readback. Only the host mode qualifies the full suite.

Each run writes a new ignored `exports/regressions.*` directory. Use the
process exit status and `qualification.json` together. The JSON records the
revision, tracked file state, build options, fixture paths, selected and
completed tests, and subprocess statuses. Discovery JSON, JUnit results,
and separate stage logs preserve the original evidence. Use a configured Python interpreter with Pillow for the native scenery checks.
The runner returns 143 for SIGTERM and 130 for SIGINT and records an interrupted run when it
can handle the signal. An uncatchable termination leaves incomplete
evidence. A previous wrapper produced a complete CTest log before reporting
143. The retained output identifies the termination status and contains
no sender or supervisor wait record. The regression demonstration sends
SIGTERM after a child logs a success marker and verifies the interrupted
status independently of that output.

## Dependency checks

The architecture gate follows configured CMake target links and transitive
paths between engine modules. It resolves actual C++ includes using the
build's compile commands. The direct rules live in
[`check_dependencies.py`](architecture/check_dependencies.py) and follow
the approved module layering. Diagnostics name the target path or source
line. The existing Assets-specific regression is also registered.

## Fixture ownership

`support/TemporaryDirectory.h` provides unique, scoped directories.
`support/CacheFixture.h` creates empty cache files or copies the five
indexes and DAT into a new directory before exposing writable Storage.
`support/NativeFixtures.h` resolves explicitly supplied fixture paths.
`support/RenderFixture.h` initializes offscreen SDL and OpenGL in tests.
`support/ImageComparison.h` reports the first byte mismatch in deterministic
pixel comparisons. Gameplay, combat, and independent region fixture
sources remain at their existing paths until the coordinated move.

Treat source caches as read-only. Supply a disposable copy to any writer.
Keep native byte and field verification independent of production codecs.
