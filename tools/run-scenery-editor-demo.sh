#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
worktrees=$(dirname "$repo")
fixture="${1:-oakwatch}"
if (($#)); then shift; fi
client="${ELDORIA_EDITOR_CLIENT:-$repo/build/bin/elclient}"
if [[ -z "${ELDORIA_EDITOR_CLIENT:-}" && -x "$repo/exports/editor-acceptance/bin/elclient" ]]; then
    client="$repo/exports/editor-acceptance/bin/elclient"
fi
workspace="${ELDORIA_EDITOR_WORKSPACE:-$repo/exports/editor-acceptance/workspaces/$fixture}"
case "$fixture" in
    oakwatch)
        cache="$worktrees/assets/dataset/experiments/experiment-003-roadside-outpost/staged-cache"
        spawn=(3232 3232)
        ;;
    alderfall)
        cache="$worktrees/world/exports/alderfall-village/cache"
        spawn=(5171 5182)
        ;;
    *)
        printf 'Usage: %s [oakwatch|alderfall] [--revision base|revision-NNNNNN]\n' "$0" >&2
        exit 2
        ;;
esac
cache="${ELDORIA_EDITOR_CACHE:-$cache}"
if [[ ! -x "$client" ]]; then
    printf 'Build elclient or set ELDORIA_EDITOR_CLIENT to the review executable.\n' >&2
    exit 1
fi
cd "$repo"
if [[ ! -s "$workspace/LATEST" || " ${*} " == *' --revision base '* ]]; then
    exec "$client" --offline --title "Eldoria · $fixture editor" --cache "$cache" \
        --editor-workspace "$workspace" --spawn "${spawn[@]}" "$@"
fi
exec "$client" --offline --title "Eldoria · $fixture editor" --cache "$cache" \
    --editor-workspace "$workspace" "$@"
