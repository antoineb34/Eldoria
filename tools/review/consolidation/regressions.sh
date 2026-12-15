#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd -P)
cd "$repo"
packet="$repo/exports/consolidation-milestone"
dev=/home/clizard34/.local/share/eldoria-architect/telegram/development.py
evidence=/home/clizard34/.local/share/eldoria-architect/state/logs/evidence
mode=${1:-}
[[ $# == 1 && ( "$mode" == offline || "$mode" == host ) ]] || {
    printf 'Usage: %s {offline|host}\n' "${0##*/}" >&2
    exit 2
}
umask 077
run=$(mktemp -d "$packet/regressions.$mode.XXXXXX")
printf 'Evidence directory %s\n' "$run"
git rev-parse HEAD > "$run/checkpoint.txt"

cache="$packet/multiplayer/cache"
export ELDORIA_NPC_TEST_CACHE="$cache" ELDORIA_MINIMAP_TEST_CACHE="$cache" ELDORIA_GPU_TEST_CACHE="$cache"
export SDL_VIDEODRIVER=offscreen EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1
export GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=2 XDG_CACHE_HOME="$run/mesa"
unset MESA_LOADER_DRIVER_OVERRIDE LIBGL_ALWAYS_INDIRECT
mkdir "$XDG_CACHE_HOME"
export ELDORIA_SCENERY_BASE="$repo/../world/exports/alderfall-cliff-study/2x/cache"
export ELDORIA_SCENERY_FIXTURE="$repo/../assets-production/exports/static-scenery-production-acceptance/source"
export ELDORIA_SCENERY_EDITOR="$repo/cmake-build-architect/bin/elclient"
export ELDORIA_SCENERY_BRIDGE="$repo/cmake-build-architect/bin/eldoria_review_cache_bridge"
export ELDORIA_WORLD005_JOINED_WORKSPACE
ELDORIA_WORLD005_JOINED_WORKSPACE=$(python3 -B - "$run" <<'PY'
from pathlib import Path
import runpy
import sys

review = Path("../editor/exports/telegram-work/AD-20261214-172925-478781-editor-alderfall-joined-authoring/check.py")
stage = runpy.run_path(str(review.resolve()))["stage"]
stage.__globals__["EXPORT"] = Path(sys.argv[1])
stage()
PY
)/workspace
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
python3 -B "$dev" engineering test -N 2>&1 | tee "$run/discovered.log"
python3 -B - "$run/discovered.log" "$evidence" <<'PYTHON' | tee "$run/109-name-discovery.log"
from pathlib import Path
import re
import runpy
import sys

discovered_log, evidence = map(Path, sys.argv[1:])
read_passes = runpy.run_path("tools/check_combined_ctest.py")["read_passes"]
authoring = read_passes(evidence / "58560a3-consolidated-ctest.log")
melee = read_passes(evidence / "d2bb9f1-live-ctest.log")
required = authoring | melee
assert (len(authoring), len(melee), len(authoring & melee), len(required)) == (79, 104, 74, 109)
discovered = set(re.findall(r"^\s*Test\s+#\d+:\s+(.+)$", discovered_log.read_text(), re.M))
missing = sorted(required - discovered)
if missing:
    raise SystemExit("Missing required CTest cases: " + ", ".join(missing))
print(f"Discovered all {len(required)} required CTest names among {len(discovered)} cases.")
PYTHON
python3 -B "$dev" engineering test --no-tests=error --output-on-failure "${args[@]}" 2>&1 | tee "$run/ctest.log"
if [[ "$mode" == host ]]; then
    python3 -B "$repo/tools/check_combined_ctest.py" "$evidence/58560a3-consolidated-ctest.log" \
        "$evidence/d2bb9f1-live-ctest.log" "$run/ctest.log" | tee "$run/109-name-gate.log"
fi
