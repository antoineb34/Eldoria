"""Own the X server and command inside the gameplay review namespace."""

from contextlib import suppress
import os
from pathlib import Path
import secrets
import select
import signal
import subprocess
import sys
import tempfile


def stop_display(display):
    with suppress(ProcessLookupError):
        display.terminate()
    try:
        display.wait(timeout=3)
    except subprocess.TimeoutExpired:
        display.kill()
        display.wait()


def stop_command(process):
    # A command can exit without closing every client, for example on REPL EOF.
    with suppress(ProcessLookupError):
        os.killpg(process.pid, signal.SIGTERM)
    with suppress(subprocess.TimeoutExpired):
        process.wait(timeout=3)
    with suppress(ProcessLookupError):
        os.killpg(process.pid, signal.SIGKILL)
    process.wait()


def launch(args):
    interrupted = None

    def interrupt(signum, _frame):
        nonlocal interrupted
        if interrupted is None:
            interrupted = signum

    for signum in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(signum, interrupt)

    with tempfile.TemporaryDirectory(prefix="eldoria-review-") as temp:
        authority = Path(temp) / "Xauthority"
        authority.touch(mode=0o600)
        cookie = secrets.token_hex(16)

        def authorize(display):
            subprocess.run(("xauth", "-f", authority, "source", "-"),
                           input=f"add {display} . {cookie}\n", text=True, check=True, timeout=5)

        # Xvfb reads the cookie before choosing its display number.
        authorize(":0")
        xvfb = None
        read_fd, write_fd = os.pipe()
        try:
            with os.fdopen(read_fd, "rb") as ready, os.fdopen(write_fd, "wb") as display_fd:
                xvfb = subprocess.Popen(
                    ("Xvfb", "-displayfd", str(display_fd.fileno()), "-screen", "0", "1600x900x24",
                     "-nolisten", "tcp", "-noreset", "-auth", authority),
                    pass_fds=(display_fd.fileno(),), start_new_session=True,
                )
                display_fd.close()
                if not select.select((ready,), (), (), 5)[0]:
                    raise RuntimeError("Xvfb did not announce a display")
                number = ready.readline().strip()
                if not number.isdigit():
                    raise RuntimeError("Xvfb exited before announcing a display")
            if interrupted:
                return 128 + interrupted

            display = f":{number.decode()}"
            authorize(display)
            environment = dict(os.environ, DISPLAY=display, XAUTHORITY=str(authority),
                               SDL_VIDEODRIVER="x11", SDL_AUDIODRIVER="dummy",
                               LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe", LP_NUM_THREADS="2")
            environment.pop("LIBGL_ALWAYS_INDIRECT", None)
            environment.pop("MESA_LOADER_DRIVER_OVERRIDE", None)
            environment.setdefault("XDG_CACHE_HOME", str(Path(temp) / "cache"))
            if interrupted:
                return 128 + interrupted

            command = subprocess.Popen(args, env=environment, start_new_session=True)
            try:
                while interrupted is None:
                    try:
                        status = command.wait(timeout=0.2)
                        return 128 - status if status < 0 else status
                    except subprocess.TimeoutExpired:
                        pass
                with suppress(ProcessLookupError):
                    command.send_signal(signal.SIGINT if interrupted == signal.SIGINT else signal.SIGTERM)
                with suppress(subprocess.TimeoutExpired):
                    command.wait(timeout=12)
                return 128 + interrupted
            finally:
                stop_command(command)
        finally:
            if xvfb is not None:
                stop_display(xvfb)


if __name__ == "__main__":
    try:
        sys.exit(launch(sys.argv[1:]))
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(f"Gameplay review launcher: {error}")
