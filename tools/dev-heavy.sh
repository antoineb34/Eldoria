#!/usr/bin/env bash
set -euo pipefail

usage() {
    printf 'Usage: %s {configure|build|test|qualify} [build-directory | --preset NAME] [arguments]\n' "${0##*/}"
}

case "${1:-}" in
    configure|build|test|qualify) action=$1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
esac

worktree=$(git rev-parse --show-toplevel)
cd -- "$worktree"
preset=
if [[ ${1:-} = --preset ]]; then
    preset=${2:?A checked-in preset name is required}
    shift 2
    case "$action:$preset" in
        test:core|test:benchmarks) build_dir="build/$preset" ;;
        test:fast|test:unit|test:integration|test:corpus|test:visual) build_dir=build/development ;;
        configure:*|build:*)
            case "$preset" in
                development|core|client|server|editor|tools|qualification|benchmarks)
                    build_dir="build/$preset" ;;
                *) usage >&2; exit 2 ;;
            esac ;;
        *) usage >&2; exit 2 ;;
    esac
else
    build_dir=${1:-build}
    if (($#)); then
        shift
    fi
fi

for argument in "$@"; do
    case "$argument" in
        --|-j*|--parallel*|--preset*|--build*|--test-dir*|-B*|-S*|--fresh)
            printf 'dev-heavy controls the build location and job limit. Unsupported argument %s\n' "$argument" >&2
            exit 2 ;;
    esac
done

build_dir=$(realpath -m -- "$build_dir")
worktree_key=$(printf '%s' "$worktree" | sha256sum)
build_key=$(printf '%s' "$build_dir" | sha256sum)
lock_dir="${XDG_RUNTIME_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}}/eldoria-development"
mkdir -m 700 -p -- "$lock_dir"

# Retain both locks across exec. Other worktrees cannot write this build tree.
exec 8>"$lock_dir/worktree-${worktree_key%% *}.lock"
if ! flock -n 8; then
    printf 'Waiting for the current build or test in %s\n' "$worktree" >&2
    flock 8
fi
exec 7>"$lock_dir/build-${build_key%% *}.lock"
if ! flock -n 7; then
    printf 'Waiting for the current build or test in %s\n' "$build_dir" >&2
    flock 7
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

if [[ -f "$build_dir/CMakeCache.txt" ]] &&
   ! grep -Fxq "CMAKE_HOME_DIRECTORY:INTERNAL=$worktree" "$build_dir/CMakeCache.txt"; then
    printf 'Build directory %s belongs to a different source tree\n' "$build_dir" >&2
    exit 2
fi

export CMAKE_BUILD_PARALLEL_LEVEL=2 CTEST_PARALLEL_LEVEL=2
case "$action" in
    configure)
        if [[ -n $preset ]]; then
            exec cmake --preset "$preset" -B "$build_dir" "$@"
        fi
        exec cmake -S "$worktree" -B "$build_dir" "$@"
        ;;
    qualify) exec python3 -B "$worktree/tools/review/consolidation/qualify.py" "$@" "$build_dir" ;;
    build) exec cmake --build "$build_dir" --parallel 2 "$@" ;;
    test)
        if [[ -n $preset ]]; then
            exec ctest --preset "$preset" --test-dir "$build_dir" --parallel 2 --no-tests=error "$@"
        fi
        exec ctest --test-dir "$build_dir" --parallel 2 --output-on-failure --no-tests=error "$@"
        ;;
esac
