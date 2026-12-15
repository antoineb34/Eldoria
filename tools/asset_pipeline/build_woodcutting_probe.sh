#!/usr/bin/env bash
set -euo pipefail
tool_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$tool_dir/../.." && pwd)
build=$(cd -- "${1:?Provide the baseline CMake build directory}" && pwd)
output=${2:?Provide the probe executable path}
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra \
  -I "$repo/src" -I "$repo/src/assets" -I "$repo/src/storage" -I "$repo/src/runtime" \
  -I "$repo/src/assets/content" -I "$repo/src/graphics" -I "$repo/src/runtime/render" -I "$repo/src/apps/elforge" "$tool_dir/woodcutting_probe.cpp" \
  "$repo/src/apps/elforge/views/item/ItemView.cpp" "$repo/src/apps/elforge/views/item/ItemAnimationPresets.cpp" \
  -L "$build/lib" -leldoria_graphics -leldoria_render -leldoria_assets -leldoria_storage -leldoria_binary -lz -lbz2 -o "$output"
