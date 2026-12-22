# Developer worktrees

Reuse your assigned worktree and create a fresh topic branch for each feature
from the approved base specified in the task. Implementation agents push only
their topic branches. Only the assigned Integration Agent may merge into and
push the shared integration branch.

Keep a separate build directory in each checkout. For branch commands and
review steps, see the [Git workflow](git-workflow.md).

```bash
git submodule update --init -- libs/imgui
```

Install the compiler, CMake, Ninja, SDL3, OpenGL, compression libraries,
libwebp, OpenSSL, and Python dependencies listed in the
[build requirements](../README.md#build).
The ImGui commit comes from the checkout's submodule pin. The ordinary
configure downloads pinned C++ dependencies. The commands below build and
run the cache-independent tests. The renderer qualification uses Mesa's
llvmpipe driver in an offscreen context.

```bash
tools/dev-heavy.sh configure --preset development
tools/dev-heavy.sh build --preset development
tools/dev-heavy.sh test --preset fast
```

Graphics uses libwebp for still images. Install `libwebp-devel` on Fedora
or `libwebp-dev` on Debian or Ubuntu before configuring.

Forge requires the nlohmann JSON headers and CMake package, version 3.11 or newer.
Install `json-devel` on Fedora or `nlohmann-json3-dev` on Debian or Ubuntu.

## Shared private fixtures

On the Eldoria host, the shared package is
`/home/clizard34/projects/Eldoria/exports/development-reset/fixtures`.
On another authorized host, set `ELDORIA_REVIEW_FIXTURES` to the location of
the same package. The package contains the Oakwatch and Copper multiplayer
cache, Alderfall Play revision `000011`, the Edit seed `000018`, a World 005
editor readback fixture, pinned dependency sources, and regression records.
The renderer qualification tests build from the sources in
`tests/render/`. The review launcher verifies manifests and creates a
disposable Edit workspace. Keep authoring changes in the disposable workspace
and keep personal logs under each checkout's `exports/` directory.

For an offline Git setup, point the ImGui submodule at an existing local
checkout containing the pinned commit. Use the normal submodule command above
when GitHub is available.

```bash
git -c protocol.file.allow=always \
  -c submodule.imgui.url="$ELDORIA_IMGUI_SOURCE" \
  submodule update --init --no-fetch -- libs/imgui
```

`ELDORIA_IMGUI_SOURCE` is an absolute path to the local ImGui checkout. The
following configure uses only the shared local dependency sources. Use it for
the full private qualification. The configured Python must have Pillow for
the scenery registration suite.

```bash
export ELDORIA_REVIEW_FIXTURES=/home/clizard34/projects/Eldoria/exports/development-reset/fixtures
deps="$ELDORIA_REVIEW_FIXTURES/dependencies"
tools/dev-heavy.sh configure --preset qualification -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
  -DPython3_EXECUTABLE=/usr/bin/python3 \
  -DFETCHCONTENT_SOURCE_DIR_ASIO="$deps/asio-src" \
  -DFETCHCONTENT_SOURCE_DIR_GLAD="$deps/glad-src" \
  -DFETCHCONTENT_SOURCE_DIR_MIDIFILE="$deps/midifile-src" \
  -DFETCHCONTENT_SOURCE_DIR_CATCH2="$deps/catch2-src"
tools/review/consolidation/regressions.sh host build/qualification
tools/review/consolidation/run.sh --verify
```

Use `regressions.sh offline build/qualification` for the socket-free part of qualification.
The `host` run needs loopback and software OpenGL. It checks the complete
CTest suite, the historical regression gates, and an independent readback
of the new revision from the disposable editor fixture. See the [test guide](../tests/README.md)
for the inventories, preset filters and qualification evidence.

## Launch the build you just made

From a desktop terminal in the candidate checkout, with the fixture path set,
launch two named ElClients and a fresh loopback ElServer.

```bash
ELDORIA_REVIEW_BUILD=build/qualification tools/review/consolidation/run.sh software pair combined
```

For Alderfall, use `software offline` for ordinary Play, `software edit` for
a disposable editor copy, or `software elforge` for the native asset browser.
Use **F6** to compare Classic and Enhanced Classic. Use **F9** in ElClient's
disposable editor copy to switch between Edit and Play.
The [acceptance walkthrough](../tools/review/consolidation/README.md#host-walkthrough)
lists the human checks. The [gameplay toolkit](../tools/review/gameplay/README.md)
runs the Oakwatch scenarios on a private X11 display and preserves the
screenshots, complete ticks, and command observations.

For programmatic offline editing through the live F9 backend, see the
[ElClient authoring protocol and World 005 replay](systems/authoring-stdio.md).
