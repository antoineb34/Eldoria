#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
build_dir=${ELDORIA_DEMO_BUILD_DIR:-"$repo_dir/build"}
usage() {
    cat <<EOF
Usage: ${0##*/} [--woodcutting | --melee] [GL mode] [directory containing cache/]

  --hardware-gl          Use the system's native OpenGL selection.
  --software-gl          Use Mesa llvmpipe for both clients and reconnect.
  --hardware-diagnostics Collect system and driver evidence without opening a window.
  --diagnostic-display :N
                         With --hardware-diagnostics, run a bounded test on a dedicated X11 display.

Choose --hardware-gl or --software-gl for --melee.
Choose a GL mode for --woodcutting while hardware compatibility is under review.
Without options, start the original movement demonstration.
EOF
}

mode=movement
graphics=
diagnostic_display=
server_options=(--demo)
client_options=()
while (( $# )); do
    case $1 in
        --woodcutting)
            mode=woodcutting
            server_options=()
            client_options=()
            ;;
        --melee)
            mode=melee
            server_options=(--melee)
            client_options=(--melee)
            ;;
        --hardware-gl|--software-gl|--hardware-diagnostics)
            if [[ -n $graphics ]]; then
                printf 'Choose one GL mode.\n' >&2
                exit 2
            fi
            graphics=$1
            ;;
        --diagnostic-display)
            if (( $# < 2 )) || [[ $2 == -* || -z $2 ]]; then
                printf 'Supply a dedicated local X11 display after --diagnostic-display.\n' >&2
                exit 2
            fi
            diagnostic_display=$2
            shift
            ;;
        --help|-h) usage; exit 0 ;;
        --) shift; break ;;
        -*) usage >&2; exit 2 ;;
        *) break ;;
    esac
    shift
done
if (( $# > 1 )); then
    usage >&2
    exit 2
fi
if [[ $mode == melee && ( -z $graphics || $graphics == --hardware-diagnostics ) ]]; then
    printf 'Choose --hardware-gl or --software-gl for melee.\n' >&2
    exit 2
fi
if [[ $graphics == --hardware-diagnostics ]]; then
    diagnostic_args=()
    if [[ $mode == woodcutting ]]; then
        diagnostic_args+=(--woodcutting)
    fi
    if (( $# )); then
        diagnostic_args+=(-- "$1")
    fi
    exec bash "$repo_dir/tools/run-multiplayer-gl-diagnostics.sh" "$diagnostic_display" "${diagnostic_args[@]}"
fi
if [[ -n $diagnostic_display ]]; then
    printf '%s\n' '--diagnostic-display requires --hardware-diagnostics.' >&2
    exit 2
fi
if [[ $mode == woodcutting && -z $graphics ]]; then
    printf 'Choose --hardware-gl, --software-gl or --hardware-diagnostics for woodcutting.\n' >&2
    exit 2
fi

client_environment=()
case $graphics in
    --hardware-gl)
        client_environment=(-u LIBGL_ALWAYS_SOFTWARE -u GALLIUM_DRIVER -u MESA_LOADER_DRIVER_OVERRIDE -u LIBGL_ALWAYS_INDIRECT)
        ;;
    --software-gl)
        client_environment=(-u MESA_LOADER_DRIVER_OVERRIDE -u LIBGL_ALWAYS_INDIRECT
            LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe "LP_NUM_THREADS=${LP_NUM_THREADS:-2}")
        ;;
esac
data_dir=$(cd -- "${1:-$repo_dir}" && pwd)
build_dir=$(cd -- "$build_dir" && pwd)

for binary in elserver elclient; do
    if [[ ! -x "$build_dir/bin/$binary" ]]; then
        printf 'Build elserver and elclient first (cmake --build "%s" --target elserver elclient).
' "$build_dir" >&2
        exit 1
    fi
done
for suffix in dat idx0 idx1 idx2 idx3 idx4; do
    if [[ ! -r "$data_dir/cache/main_file_cache.$suffix" ]]; then
        printf 'Missing %s/cache/main_file_cache.%s
' "$data_dir" "$suffix" >&2
        exit 1
    fi
done

log_dir=${ELDORIA_DEMO_LOG_DIR:-}
if [[ -z "$log_dir" ]]; then
    log_dir=$(mktemp -d "${TMPDIR:-/tmp}/eldoria-multiplayer.XXXXXX")
else
    mkdir -p -- "$log_dir"
    log_dir=$(cd -- "$log_dir" && pwd)
fi
cleanup() {
    local pid
    while IFS= read -r pid; do
        if [[ -n "$pid" ]]; then
            kill "$pid" 2>/dev/null || true
        fi
    done <<< "$(jobs -pr)"
    wait 2>/dev/null || true
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

wait_for_log() {
    local log=$1 pattern=$2 pid=$3
    local attempts
    for (( attempts=0; attempts<600; ++attempts )); do
        if grep -Eq -- "$pattern" "$log"; then
            return 0
        fi
        if ! kill -0 "$pid" 2>/dev/null; then
            break
        fi
        sleep 0.1
    done
    printf 'Demo process did not become ready. Last lines from %s
' "$log" >&2
    tail -n 20 "$log" >&2
    return 1
}

for log in server player-a player-b; do
    : > "$log_dir/$log.log"
done
cd -- "$data_dir"
"$build_dir/bin/elserver" "${server_options[@]}" --port 0 >"$log_dir/server.log" 2>&1 &
server_pid=$!
wait_for_log "$log_dir/server.log" '^network \| listening on 127\.0\.0\.1:[0-9]+$' "$server_pid"
port=$(sed -nE 's/^network \| listening on 127\.0\.0\.1:([0-9]+)$/\1/p' "$log_dir/server.log")

env "${client_environment[@]}" "$build_dir/bin/elclient" "${client_options[@]}" --port "$port" --title "Eldoria - Player A" >"$log_dir/player-a.log" 2>&1 &
first_pid=$!
wait_for_log "$log_dir/player-a.log" '^online \| joined as player 1$' "$first_pid"

env "${client_environment[@]}" "$build_dir/bin/elclient" "${client_options[@]}" --port "$port" --title "Eldoria - Player B" >"$log_dir/player-b.log" 2>&1 &
second_pid=$!
wait_for_log "$log_dir/player-b.log" '^online \| joined as player 2$' "$second_pid"

printf 'Both clients joined on port %s. Logs: %s
' "$port" "$log_dir"
case $graphics in
    --hardware-gl) printf 'OpenGL selection uses the system driver.\n' ;;
    --software-gl) printf 'Both clients use Mesa llvmpipe.\n' ;;
esac
if [[ $mode == woodcutting ]]; then
    printf 'Click the oak east of spawn to chop. Right-click logs to drop, and click the pile to take.\n'
    printf 'Use the Skills tab to see Woodcutting XP. Press F6 to switch the rendering preset.\n'
elif [[ $mode == melee ]]; then
    printf 'Wield the Bronze sword from Inventory, then right-click the Goblin west of spawn and select Attack.\n'
    printf 'Check Equipment for Remove, Skills for Hitpoints and XP, and take the Bones after the fight. F6 switches the render preset.\n'
else
    printf 'In Player A, press L from spawn to see correction. I/J/K/L or left-click to walk.\n'
fi
if [[ ${ELDORIA_BOUNDED_GL_RUN:-} == 1 ]]; then
    printf 'Closing either client ends the bounded diagnostic run.\n'
    wait -n "$first_pid" "$second_pid" "$server_pid"
    exit
fi
printf 'Close Player B to see it disappear from Player A. Ctrl+C stops the demonstration.\n'
printf 'Reconnect while Player A is open\n'
printf '  (cd %q && env' "$data_dir"
if (( ${#client_environment[@]} > 0 )); then
    printf ' %q' "${client_environment[@]}"
fi
printf ' %q' "$build_dir/bin/elclient"
if (( ${#client_options[@]} > 0 )); then
    printf ' %q' "${client_options[@]}"
fi
printf ' --port %s --title %q)\n' "$port" "Eldoria - Rejoined"

wait "$first_pid"
wait "$second_pid"
