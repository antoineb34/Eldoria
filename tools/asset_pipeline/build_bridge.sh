#!/usr/bin/env bash
set -euo pipefail
tool_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$tool_dir/../.." && pwd)
build=$(cd -- "${1:?Provide the baseline CMake build directory}" && pwd)
output=${2:?Provide the bridge executable path}
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra \
  -I "$repo/src" -I "$repo/src/assets" -I "$repo/src/graphics" -I "$repo/src/render" -I "$repo/src/storage" -I "$repo/src/apps/editor/forge" \
  "$tool_dir/cache_bridge.cpp" -L "$build/lib" \
  -leldoria_forge -leldoria_graphics -leldoria_render -leldoria_world -leldoria_assets -leldoria_storage \
  -leldoria_binary -leldoria_spng -lcrypto -lz -lbz2 -o "$output"
