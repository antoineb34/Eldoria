#!/usr/bin/env bash
set -euo pipefail

# Called by run-multiplayer-demo.sh after parsing the diagnostic options.
repo_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
diagnostic_display=$1
shift

if [[ -n $diagnostic_display ]]; then
    if [[ ! $diagnostic_display =~ ^:[0-9]+(\.[0-9]+)?$ ]]; then
        printf 'Use an explicit local X11 display such as :8 for the dedicated test session.\n' >&2
        exit 2
    fi
    target_display=${diagnostic_display%%.*}
    current_display=${DISPLAY:-}
    if [[ $target_display == "${current_display%%.*}" ]]; then
        printf 'Choose a dedicated diagnostic display different from the current DISPLAY.\n' >&2
        exit 2
    fi
    for command in glxinfo journalctl systemd-run systemctl timeout; do
        if ! command -v "$command" >/dev/null; then
            printf 'The bounded diagnostic run requires %s.\n' "$command" >&2
            exit 1
        fi
    done
fi

umask 077
parent_dir=${ELDORIA_DEMO_LOG_DIR:-${TMPDIR:-/tmp}}
mkdir -p -- "$parent_dir"
log_dir=$(mktemp -d -- "$parent_dir/eldoria-gl-diagnostic.XXXXXX")
log_dir=$(cd -- "$log_dir" && pwd)
printf 'Graphics diagnostic evidence at %s\n' "$log_dir"

{
    date -Is
    uname -srmo
    cat /etc/os-release
    printf 'Eldoria commit %s\n' "$(git -C "$repo_dir" rev-parse HEAD)"
    printf 'Desktop session %s, diagnostic display %s\n' "${XDG_SESSION_TYPE:-unknown}" "${diagnostic_display:-none}"
    if command -v rpm >/dev/null; then
        rpm -q mesa-dri-drivers mesa-libGL mesa-libEGL mesa-vulkan-drivers libdrm \
            kernel-core linux-firmware intel-gpu-firmware || true
    fi
    if command -v lspci >/dev/null; then
        lspci -nnk -d ::0300 || true
    fi
    for card in /sys/class/drm/card[0-9]*; do
        [[ -f "$card/device/uevent" ]] || continue
        printf '%s\n' "$card"
        grep -E '^(DRIVER|PCI_ID|PCI_SUBSYS_ID|PCI_SLOT_NAME)=' "$card/device/uevent" || true
    done
} > "$log_dir/host.log" 2>&1

if command -v journalctl >/dev/null; then
    journalctl --kernel --boot --no-pager --output=short-iso 2>"$log_dir/journal-errors.log" |
        grep -Ei 'i915|\[drm\]|gpu hang|fence expiration|out of memory|oom-kill' > "$log_dir/kernel-history.log" || true
fi
capture_drm_errors() {
    local phase=$1
    local error card
    for error in /sys/class/drm/card[0-9]*/error; do
        [[ -e "$error" ]] || continue
        card=$(basename "$(dirname "$error")")
        if [[ -r "$error" ]] && timeout -k 1s 3s cat -- "$error" > "$log_dir/$card-error-$phase"; then
            continue
        fi
        printf 'Could not read %s with current permissions (%s).\n' "$error" "$phase" >> "$log_dir/host.log"
    done
}
capture_drm_errors initial

if [[ -z $diagnostic_display ]]; then
    printf 'Metadata capture complete. This mode opens no graphics context.\n'
    exit 0
fi

# Follow only new kernel events, beginning before the first GL context is opened.
cursor=$(journalctl --kernel --boot --no-pager --lines=1 --show-cursor |
    sed -n 's/^-- cursor: //p')
if [[ -z $cursor ]]; then
    printf 'A readable kernel journal is required for the watchdog.\n' >&2
    exit 1
fi
unit="eldoria-gl-diagnostic-$$.scope"
journal_pid=
runner_pid=
cleanup() {
    if [[ -n $runner_pid ]]; then
        timeout 5s systemctl --user stop "$unit" >/dev/null 2>&1 || true
    fi
    if [[ -n $journal_pid ]]; then
        kill "$journal_pid" 2>/dev/null || true
        wait "$journal_pid" 2>/dev/null || true
    fi
    capture_drm_errors final
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

journalctl --kernel --boot --follow --no-pager --lines=all --after-cursor="$cursor" \
    --output=short-iso > "$log_dir/kernel-live.log" 2>> "$log_dir/journal-errors.log" &
journal_pid=$!
if ! kill -0 "$journal_pid" 2>/dev/null; then
    printf 'Could not start the kernel watchdog.\n' >&2
    exit 1
fi

printf 'Bounded hardware run on %s for up to 45 seconds.\n' "$diagnostic_display"
systemd-run --user --scope --collect --quiet --unit="$unit" \
    --property=RuntimeMaxSec=45s --property=TimeoutStopSec=3s \
    --property=MemoryMax=3G --property=CPUQuota=300% --property=TasksMax=96 \
    env -u LIBGL_ALWAYS_SOFTWARE -u GALLIUM_DRIVER -u MESA_LOADER_DRIVER_OVERRIDE -u LIBGL_ALWAYS_INDIRECT \
        -u WAYLAND_DISPLAY "DISPLAY=$diagnostic_display" SDL_VIDEODRIVER=x11 \
        "ELDORIA_DEMO_LOG_DIR=$log_dir" ELDORIA_BOUNDED_GL_RUN=1 \
    bash -euc '
        LC_ALL=C timeout 8s glxinfo -B > "$ELDORIA_DEMO_LOG_DIR/renderer.log" 2>&1
        if ! grep -Eq "^[[:space:]]*Accelerated: yes[[:space:]]*$" "$ELDORIA_DEMO_LOG_DIR/renderer.log"; then
            printf "The diagnostic display did not report accelerated OpenGL.\n" >&2
            exit 1
        fi
        exec "$1" --hardware-gl "${@:2}"
    ' -- "$repo_dir/tools/run-multiplayer-demo.sh" "$@" > "$log_dir/launcher.log" 2>&1 &
runner_pid=$!

stall_pattern='GPU HANG|GPU reset|context reset|fence expiration|reset request timed out|stopped heartbeat|resetting (rcs|bcs|ccs|vcs|vecs)[0-9]'
while kill -0 "$runner_pid" 2>/dev/null; do
    if ! kill -0 "$journal_pid" 2>/dev/null; then
        printf 'The kernel watchdog stopped. Ending the diagnostic run.\n' >&2
        exit 1
    fi
    if grep -Eiq "$stall_pattern" "$log_dir/kernel-live.log"; then
        break
    fi
    sleep 0.25
done
if reason=$(grep -Eim1 "$stall_pattern" "$log_dir/kernel-live.log"); then
    printf '%s\n' "$reason" > "$log_dir/watchdog-stop.log"
    printf 'The kernel reported a GPU stall or reset. Ending the diagnostic run.\n' >&2
    exit 1
fi

if wait "$runner_pid"; then
    printf 'The diagnostic run exited. See %s\n' "$log_dir/launcher.log"
else
    status=$?
    printf 'The diagnostic run exited with status %s. See %s\n' "$status" "$log_dir/launcher.log" >&2
    exit "$status"
fi
