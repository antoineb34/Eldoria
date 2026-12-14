#!/usr/bin/env bash
set -euo pipefail

usage() {
    printf 'Usage: %s {build|test} [build-directory] [CMake or CTest arguments]\n' "${0##*/}"
}

case "${1:-}" in
    build|test) action=$1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
esac

build_dir=${1:-build}
if (($#)); then
    shift
fi

worktree=$(git rev-parse --show-toplevel)
worktree_key=$(printf '%s' "$worktree" | sha256sum)
lock_dir="${XDG_RUNTIME_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}}/eldoria-development"
mkdir -m 700 -p -- "$lock_dir"

# Serialize expensive commands within one checkout before claiming a project slot.
exec 8>"$lock_dir/worktree-${worktree_key%% *}.lock"
if ! flock -n 8; then
    printf 'Waiting for the current build or test in %s\n' "$worktree" >&2
    flock 8
fi

# Two project slots let two worktrees run at two jobs each.
exec 9>"$lock_dir/heavy-1.lock"
exec 10>"$lock_dir/heavy-2.lock"
if ! flock -n 9 && ! flock -n 10; then
    printf 'Waiting for an Eldoria build or test slot\n' >&2
    until flock -n 9 || flock -n 10; do
        sleep 1
    done
fi

cd -- "$worktree"
if [[ $action == build ]]; then
    exec cmake --build "$build_dir" --parallel 2 "$@"
fi
exec ctest --test-dir "$build_dir" --parallel 2 --output-on-failure "$@"
