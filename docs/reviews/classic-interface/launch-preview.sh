#!/usr/bin/env bash
set -euo pipefail

packet=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$packet/../../.." && pwd)
cd "$root"
build_dir=$(realpath -m -- "${1:-"$root/build/interface-review"}")

dependency_args=()
for dependency in asio glad midifile; do
    source_dir="$root/build/_deps/$dependency-src"
    if [[ -d "$source_dir" ]]; then
        dependency_args+=("-DFETCHCONTENT_SOURCE_DIR_${dependency^^}=$source_dir")
    fi
done

cmake -S "$packet/preview" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=OFF "${dependency_args[@]}"
cmake --build "$build_dir" --target eldoria_interface_review --parallel "${ELDORIA_PREVIEW_JOBS:-4}"
exec "$build_dir/bin/eldoria_interface_review"
