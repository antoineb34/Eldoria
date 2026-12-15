#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd -P)
cd "$repo"
mode=${1:-}
[[ $# -le 2 && ( "$mode" == offline || "$mode" == host ) ]] || {
    printf 'Usage: ELDORIA_REVIEW_FIXTURES=PATH %s {offline|host} [build-directory]\n' "${0##*/}" >&2
    exit 2
}
build_dir=$(cd -- "${2:-build}" && pwd -P)
fixtures=$(cd -- "${ELDORIA_REVIEW_FIXTURES:?Set ELDORIA_REVIEW_FIXTURES to the private fixture directory}" && pwd -P)
packet="$fixtures/consolidation-milestone"
evidence="$fixtures/baselines"
world_fixture="$fixtures/world005"
umask 077
mkdir -p "$repo/exports"
run=$(mktemp -d "$repo/exports/regressions.$mode.XXXXXX")
printf 'Evidence directory %s\n' "$run"
git rev-parse HEAD > "$run/checkpoint.txt"

cache="$packet/multiplayer/cache"
export ELDORIA_ARCHIVE_TEST_CACHE="$cache" ELDORIA_ASSET_TEST_CACHE="$cache"
export ELDORIA_NPC_TEST_CACHE="$cache" ELDORIA_MINIMAP_TEST_CACHE="$cache" ELDORIA_GPU_TEST_CACHE="$cache"
export SDL_VIDEODRIVER=offscreen EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1
export GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=2 XDG_CACHE_HOME="$run/mesa"
unset MESA_LOADER_DRIVER_OVERRIDE LIBGL_ALWAYS_INDIRECT
mkdir "$XDG_CACHE_HOME"
export ELDORIA_SCENERY_BASE="$world_fixture/base-cache"
export ELDORIA_SCENERY_FIXTURE="$world_fixture/registered-rock/source"
export ELDORIA_SCENERY_EDITOR="$build_dir/bin/elclient"
export ELDORIA_SCENERY_BRIDGE="$build_dir/bin/eldoria_review_cache_bridge"
for required in "$ELDORIA_SCENERY_EDITOR" "$ELDORIA_SCENERY_BRIDGE"; do
    [[ -x "$required" ]] || { printf 'Missing review executable %s\n' "$required" >&2; exit 1; }
done
world_session=$(python3 -B "$world_fixture/joined-readback.py" prepare --output-dir "$run")
export ELDORIA_WORLD005_JOINED_WORKSPACE
ELDORIA_WORLD005_JOINED_WORKSPACE="$world_session/workspace"
args=()
if [[ "$mode" == offline ]]; then
    socket_tests=$(python3 -B - <<'PY'
import re
from pathlib import Path

suites = ("tests/gameplay-network/GameplaySessionTests.cpp", "tests/runtime/TcpSessionTests.cpp",
          "tests/runtime/MultiplayerServerTests.cpp", "tests/runtime/ClientSessionTests.cpp")
names = [name for suite in suites for name in re.findall(r'^TEST_CASE\("([^"]+)"', Path(suite).read_text(), re.M)
         if name != "Server world validates routes atomically using cross-region collision"]
print("^(" + "|".join(re.sub(r"([.\\^$*+?()\[\]{}|])", r"\\\1", name) for name in names) + ")$")
PY
)
    args=(-E "$socket_tests")
fi
printf '%s\n' "${args[@]}" > "$run/selection.txt"
"$repo/tools/dev-heavy.sh" test "$build_dir" -N 2>&1 | tee "$run/discovered.log"
python3 -B - "$run/discovered.log" "$evidence" <<'PYTHON' | tee "$run/109-name-discovery.log"
from pathlib import Path
import re
import runpy
import sys

discovered_log, evidence = map(Path, sys.argv[1:])
checker = runpy.run_path("tools/check_combined_ctest.py")
read_passes = checker["read_passes"]
authoring = read_passes(evidence / "58560a3-consolidated-ctest.log")
melee = read_passes(evidence / "d2bb9f1-live-ctest.log")
required = authoring | melee
assert (len(authoring), len(melee), len(authoring & melee), len(required)) == (79, 104, 74, 109)
discovered = set(re.findall(r"^\s*Test\s+#\d+:\s+(.+)$", discovered_log.read_text(), re.M))
missing = sorted(checker["missing_cases"](required, discovered))
if missing:
    raise SystemExit("Missing required CTest cases: " + ", ".join(missing))
print(f"Discovered all {len(required)} required CTest names among {len(discovered)} cases.")
PYTHON
"$repo/tools/dev-heavy.sh" test "$build_dir" --no-tests=error "${args[@]}" 2>&1 | tee "$run/ctest.log"
python3 -B "$world_fixture/joined-readback.py" verify "$world_session" \
    --bridge "$ELDORIA_SCENERY_BRIDGE" | tee "$run/world005-readback.log"
if [[ "$mode" == host ]]; then
    python3 -B "$repo/tools/check_combined_ctest.py" "$evidence/58560a3-consolidated-ctest.log" \
        "$evidence/d2bb9f1-live-ctest.log" "$run/ctest.log" | tee "$run/109-name-gate.log"
fi
