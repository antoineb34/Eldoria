#!/usr/bin/env bash
set -euo pipefail

if [[ $# == 0 || ${1:-} == --help ]]; then
    printf 'Usage: %s COMMAND [ARG ...]\n' "${0##*/}"
    printf 'Run COMMAND with private Xvfb and a loopback-only network namespace.\n'
    exit "$(( $# == 0 ? 2 : 0 ))"
fi

script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
exec unshare --user --map-root-user --net bash -c '
    set -e
    ip link set dev lo up
    exec python3 "$@"
' gameplay-review "$script_dir/private_display.py" "$@"
