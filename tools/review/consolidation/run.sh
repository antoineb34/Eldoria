#!/usr/bin/env bash
set -euo pipefail

script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
if [[ -f "$script_dir/alderfall-000011.sha256" ]]; then
    packet="$script_dir"
    output=${ELDORIA_REVIEW_OUTPUT:-"$packet"}
else
    repo=$(cd -- "$script_dir/../../.." && pwd -P)
    if [[ -n ${ELDORIA_REVIEW_FIXTURES:-} ]]; then
        packet=$(cd -- "$ELDORIA_REVIEW_FIXTURES/consolidation-milestone" && pwd -P)
    else
        packet="$repo/exports/consolidation-milestone"
    fi
    output=${ELDORIA_REVIEW_OUTPUT:-"$repo/exports/consolidation-sessions"}
fi
if [[ "$output" != /* ]]; then output="$PWD/$output"; fi
stock="$packet/stock"
if [[ -d "$packet/review-stock" ]]; then
    stock="$packet/review-stock"
fi
workspace="$packet/alderfall-000011"
workspace_manifest="$packet/alderfall-000011.sha256"
check_stock() { (cd "$stock" && sha256sum --check --strict --quiet stock.sha256); }
check_alderfall() { (cd "$workspace" && sha256sum --check --strict --quiet "$workspace_manifest"); }
check_multiplayer() {
    (cd "$packet/multiplayer" && sha256sum --check --strict --quiet "$packet/multiplayer-cache.sha256")
}
if [[ ${1:-} == --verify && $# == 1 ]]; then
    check_stock
    check_alderfall
    (cd "$packet/alderfall-editor-seed" && sha256sum --check --strict --quiet "$packet/alderfall-editor-seed.sha256")
    check_multiplayer
    printf 'Verified stock %s and all cache manifests.\n' "$(cat "$stock/checkpoint.txt")"
    exit 0
fi
renderer=${1:-}
mode=${2:-}
if [[ "$renderer" != software && "$renderer" != hardware ]] ||
    [[ ! "$mode" =~ ^(offline|edit|elforge|server|client|pair)$ ]]; then
    printf 'Usage: %s --verify\n       %s {software|hardware} {offline|edit|elforge|server|client|pair} [--dry-run] [default|melee|skilling|combined] [PORT] [TITLE]\n' "${0##*/}" "${0##*/}" >&2
    exit 2
fi
shift 2
dry=false
if [[ ${1:-} == --dry-run ]]; then dry=true; shift; fi
programs="$stock"
if [[ -n ${ELDORIA_REVIEW_BUILD:-} ]]; then
    build_dir=$(cd -- "$ELDORIA_REVIEW_BUILD" && pwd -P)
    programs="$build_dir/bin"
fi
if ! "$dry"; then
    if [[ "$programs" == "$stock" ]]; then check_stock; fi
    case "$mode" in
        server|client|pair) check_multiplayer ;;
        *) check_alderfall ;;
    esac
    case "$mode" in
        pair) required=(elserver elclient) ;;
        server) required=(elserver) ;;
        elforge) required=(elforge) ;;
        *) required=(elclient) ;;
    esac
    for binary in "${required[@]}"; do
        if [[ ! -x "$programs/$binary" ]]; then
            printf 'Missing review executable %s\n' "$programs/$binary" >&2
            exit 1
        fi
    done
    case "$mode" in
        pair|client)
            if [[ ! -r "$programs/animation_bindings.csv" ]]; then
                printf 'Missing animation bindings in %s\n' "$programs" >&2
                exit 1
            fi
            ;;
    esac
fi
environment=(env -u MESA_LOADER_DRIVER_OVERRIDE -u LIBGL_ALWAYS_INDIRECT)
if [[ "$renderer" == software ]]; then
    environment+=(SDL_VIDEODRIVER=x11 LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=2)
else
    environment+=(-u LIBGL_ALWAYS_SOFTWARE -u GALLIUM_DRIVER -u LP_NUM_THREADS)
fi

workdir="$packet"
revision=revision-000011
case "$mode" in
    offline)
        [[ $# == 0 ]] || exit 2
        read -r spawn_x spawn_y spawn_plane < "$workspace/$revision/spawn.txt"
        [[ "$spawn_plane" == 0 ]] || exit 2
        args=("$programs/elclient" --offline --cache "$workspace/$revision/cache" --spawn "$spawn_x" "$spawn_y")
        ;;
    edit|elforge)
        [[ $# == 0 ]] || exit 2
        if [[ "$mode" == edit ]]; then
            workspace="$packet/alderfall-editor-seed"
            workspace_manifest="$packet/alderfall-editor-seed.sha256"
            revision=revision-000018
        fi
        if "$dry"; then
            workspace="$packet/disposable-preview/workspace"
        else
            check_alderfall
            umask 077
            mkdir -p -- "$output"
            session=$(mktemp -d "$output/disposable.XXXXXX")
            cp -a -- "$workspace" "$session/workspace"
            workspace="$session/workspace"
            check_alderfall
            printf 'Disposable workspace %s\n' "$workspace"
        fi
        if [[ "$mode" == edit ]]; then
            args=("$programs/elclient" --offline --cache "$workspace/$revision/cache" --editor-workspace "$workspace" --revision "$revision")
        else
            workdir="$workspace/$revision"
            args=("$programs/elforge")
        fi
        ;;
    server|client|pair)
        [[ $# -le 3 && ( "$mode" == client || $# -le 2 ) ]] || exit 2
        if [[ "$mode" == pair ]]; then
            [[ $# -le 1 ]] || exit 2
            profile=${1:-combined}
        else
            profile=${1:-default}
        fi
        port=${2:-43594}
        [[ "$port" =~ ^[0-9]{1,5}$ ]] && ((10#$port <= 65535)) || exit 2
        [[ "$mode" == server ]] || ((10#$port > 0)) || exit 2
        opt=()
        case "$profile" in
            default) ;;
            melee) opt=(--melee) ;;
            skilling) opt=(--skilling-draft) ;;
            combined) opt=(--combined-review) ;;
            *) exit 2 ;;
        esac
        workdir="$packet/multiplayer"
        if [[ "$mode" == pair ]]; then
            args=("$programs/elserver" "${opt[@]}" --port 0)
        elif [[ "$mode" == server ]]; then
            args=("$programs/elserver" "${opt[@]}" --port "$port")
        else
            args=("$programs/elclient" "${opt[@]}" --port "$port" --title "${3:-Eldoria Private Review}" --cache "$packet/multiplayer/cache")
        fi
        ;;
esac
if "$dry"; then
    printf 'Working directory %s\n' "$workdir"
    printf '%q ' "${environment[@]}" "${args[@]}"
    printf '\n'
    if [[ "$mode" == pair ]]; then
        for label in A B; do
            printf '%q ' "${environment[@]}" "$programs/elclient" "${opt[@]}" --port SERVER_PORT \
                --cache "$packet/multiplayer/cache" --title "Eldoria Review $label"
            printf '\n'
        done
    fi
    exit 0
fi
cd -- "$workdir"
if [[ "$mode" != pair ]]; then
    exec "${environment[@]}" "${args[@]}"
fi

umask 077
mkdir -p -- "$output"
session=$(mktemp -d "$output/session.XXXXXX")
if [[ "$programs" == "$stock" ]]; then
    cp -- "$stock/checkpoint.txt" "$session/"
else
    sha256sum -- "$programs/elserver" "$programs/elclient" "$programs/animation_bindings.csv" > "$session/build.sha256"
fi
printf '%s\n' "$profile" > "$session/profile.txt"
printf 'Private session logs %s\n' "$session"

children=()
running() { jobs -pr | grep -Fxq -- "$1"; }
cleanup() {
    local pid
    for pid in "${children[@]}"; do
        if running "$pid"; then kill -TERM "$pid" 2>/dev/null || true; fi
    done
    sleep 1
    for pid in "${children[@]}"; do
        if running "$pid"; then kill -KILL "$pid" 2>/dev/null || true; fi
        wait "$pid" 2>/dev/null || true
    done
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM HUP

"${environment[@]}" "${args[@]}" > "$session/server.log" 2>&1 &
server=$!
children+=("$server")
deadline=$((SECONDS + 20))
port=
while (( SECONDS < deadline )) && running "$server"; do
    port=$(sed -nE 's/^network \| listening on 127\.0\.0\.1:([0-9]+)$/\1/p' "$session/server.log")
    [[ "$port" ]] && break
    sleep 0.1
done
if [[ ! "$port" =~ ^[0-9]{1,5}$ ]] || (( port < 1 || port > 65535 )); then
    printf 'Loopback server did not become ready. See %s/server.log\n' "$session" >&2
    exit 1
fi

for label in A B; do
    "${environment[@]}" "$programs/elclient" "${opt[@]}" --port "$port" \
        --cache "$packet/multiplayer/cache" --title "Eldoria Review $label" \
        > "$session/client-$label.log" 2>&1 &
    children+=("$!")
done
deadline=$((SECONDS + 20))
while (( SECONDS < deadline )); do
    if grep -Fq 'online | joined as player ' "$session/client-A.log" &&
        grep -Fq 'online | joined as player ' "$session/client-B.log"; then
        printf 'Both clients joined. Close either client to end the session.\n'
        deadline=$((SECONDS + 900))
        while (( SECONDS < deadline )) && running "$server" &&
            running "${children[1]}" && running "${children[2]}"; do
            sleep 1
        done
        if ! running "$server"; then
            printf 'Loopback server exited. See %s/server.log\n' "$session" >&2
            exit 1
        fi
        if (( SECONDS >= deadline )); then
            printf 'Session timed out.\n' >&2
            exit 1
        fi
        for pid in "${children[@]:1}"; do
            if ! running "$pid"; then
                wait "$pid"
            fi
        done
        exit 0
    fi
    running "$server" && running "${children[1]}" && running "${children[2]}" || break
    sleep 0.1
done
printf 'Two clients did not join. See %s/client-*.log\n' "$session" >&2
exit 1
