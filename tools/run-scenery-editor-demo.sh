#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
worktrees=$(dirname "$repo")
fixture="${1:-oakwatch}"
if (($#)); then shift; fi
forge="${ELDORIA_EDITOR_FORGE:-$repo/build/bin/elforge}"
workspace="${ELDORIA_EDITOR_WORKSPACE:-$repo/exports/editor-acceptance/workspaces/$fixture}"
case "$fixture" in
    oakwatch)
        cache="$worktrees/assets/dataset/experiments/experiment-003-roadside-outpost/staged-cache"
        ;;
    alderfall)
        cache="$worktrees/world/exports/alderfall-village/cache"
        ;;
    *)
        printf 'Usage: %s [oakwatch|alderfall] [--revision base|revision-NNNNNN]\n' "$0" >&2
        exit 2
        ;;
esac
cache="${ELDORIA_EDITOR_CACHE:-$cache}"
if [[ ! -x "$forge" ]]; then
    printf 'Build elforge or set ELDORIA_EDITOR_FORGE to its executable.\n' >&2
    exit 1
fi

cd "$repo"

exec "$forge" \
    --title "Eldoria · $fixture authoring" \
    --cache "$cache" \
    --workspace "$workspace" "$@"
