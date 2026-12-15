"""Drive stock X11 clients and observe their confirmed loopback state."""

import asyncio
from contextlib import AsyncExitStack, suppress
import json
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from loopback_relay import open_relay

LAUNCHER = Path(__file__).resolve().parents[1] / "consolidation/run.sh"


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


async def wait_for(label, probe, timeout):
    deadline = asyncio.get_running_loop().time() + timeout
    while asyncio.get_running_loop().time() < deadline:
        result = probe()
        if result is not None:
            return result
        await asyncio.sleep(0.05)
    raise RuntimeError(f"Timed out waiting for {label}")


async def command(*args, allow_missing=False):
    process = await asyncio.create_subprocess_exec(
        *map(str, args), stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE,
    )
    communication = asyncio.create_task(process.communicate())
    try:
        output, error = await asyncio.wait_for(asyncio.shield(communication), 8)
    except TimeoutError:
        raise RuntimeError(f"Timed out running {args[0]}") from None
    finally:
        await stop(process)
        await communication
    if allow_missing and process.returncode == 1:
        return ""
    require(process.returncode == 0, f"{args[0]} failed: {error.decode().strip()}")
    return output.decode().strip()


class Window:
    def __init__(self, window_id, output):
        self.id = window_id
        self.output = output

    @classmethod
    async def find(cls, title, output, position):
        async with asyncio.timeout(20):
            while True:
                ids = await command("xdotool", "search", "--onlyvisible", "--name",
                                    f"^{title}", allow_missing=True)
                if ids:
                    break
                await asyncio.sleep(0.1)
        require(len(ids.splitlines()) == 1, f"More than one window matched {title}")
        geometry = await command("xdotool", "getwindowgeometry", "--shell", ids)
        require("WIDTH=765" in geometry.splitlines() and "HEIGHT=503" in geometry.splitlines(),
                f"{title} needs the default 765×503 view")
        await command("xdotool", "windowmove", ids, *position)
        return cls(ids, output)

    async def focus(self):
        await command("xdotool", "windowfocus", "--sync", self.id)

    async def click(self, point, button=1):
        await command("xdotool", "mousemove", "--window", self.id, *point,
                      "sleep", "0.16", "mousedown", button, "sleep", "0.22", "mouseup", button)

    async def key(self, key):
        await command("xdotool", "keydown", key, "sleep", "0.22", "keyup", key)

    async def hover(self, point):
        await command("xdotool", "mousemove", "--window", self.id, *point)

    async def capture(self, name):
        await command("import", "-window", self.id, self.output / f"{name}.png")

    async def wait_for_frame(self):
        # The Classic viewport is a flat clear color before the scene is drawn.
        async with asyncio.timeout(20):
            while True:
                colors = await command("import", "-window", self.id, "-crop", "128x96+128+100",
                                       "-format", "%k", "info:")
                if int(colors) > 1:
                    return
                await asyncio.sleep(0.15)

    async def menu(self, point, entry, name):
        await self.click(point, 3)
        await asyncio.sleep(0.45)
        await self.capture(name)
        await self.click(entry)


class Trace:
    def __init__(self, resources, decoder, output, label):
        self.connected = False
        self.error = None
        self.requests = []
        self.ticks = {}
        self.decoder = decoder
        self.server_stream = resources.enter_context((output / f"{label}-server.stream").open("wb"))
        self.client_stream = resources.enter_context((output / f"{label}-client.stream").open("wb"))
        self.tick_output = resources.enter_context((output / f"{label}-ticks.jsonl").open("rb"))
        self.offset = 0

    def frame(self, server, opcode, payload):
        data = struct.pack(">HB", len(payload), opcode) + payload
        if server:
            self.server_stream.write(data)
            self.decoder.stdin.write(data)
        else:
            self.client_stream.write(data)
            self.requests.append((opcode, payload))

    def read_ticks(self):
        require(self.error is None, self.error)
        require(self.decoder.returncode is None, "Tick observer exited. Check its log.")
        self.tick_output.seek(self.offset)
        for line in self.tick_output:
            if not line.endswith(b"\n"):
                break
            tick = json.loads(line)
            self.ticks[tick["tick"]] = tick
            self.offset += len(line)


async def stop(process):
    if process.returncode is None:
        with suppress(ProcessLookupError):
            process.terminate()
        try:
            await asyncio.wait_for(process.wait(), 3)
        except TimeoutError:
            with suppress(ProcessLookupError):
                process.kill()
            await process.wait()


async def finish_decoder(process, log, exc_type):
    process.stdin.close()
    try:
        status = await asyncio.wait_for(process.wait(), 5)
    except TimeoutError:
        await stop(process)
        if exc_type is None:
            raise RuntimeError(f"Tick observer did not exit after EOF. See {log}.") from None
    else:
        if status and exc_type is None:
            raise RuntimeError(f"Tick observer exited with status {status}. See {log}.")


class Session:
    def __init__(self, resources, output):
        self.resources = resources
        self.output = output
        self.traces = []
        self.windows = []

    async def start_process(self, args, name, *, decode=False):
        log_file = self.output / f"{name}.log"
        with log_file.open("wb") as log:
            if decode:
                with (self.output / f"{name}.jsonl").open("wb") as ticks:
                    process = await asyncio.create_subprocess_exec(
                        *args, stdin=asyncio.subprocess.PIPE, stdout=ticks, stderr=log,
                    )
            else:
                process = await asyncio.create_subprocess_exec(*args, stdout=log, stderr=log)
        if decode:
            async def close_decoder(exc_type, _exc, _traceback):
                await finish_decoder(process, log_file, exc_type)

            self.resources.push_async_exit(close_decoder)
        else:
            self.resources.push_async_callback(stop, process)
        return process

    async def start(self, profile, decoder):
        self.server = await self.start_process((LAUNCHER, "software", "server", profile, "0"), "server")

        def server_port():
            require(self.server.returncode is None, "ElServer exited. Check server.log.")
            log = (self.output / "server.log").read_text()
            match = re.search(r"^network \| listening on 127\.0\.0\.1:(\d+)$", log, re.MULTILINE)
            return int(match[1]) if match else None

        port = await wait_for("ElServer loopback listener", server_port, 20)
        arguments = ["--live"]
        if profile in ("combined", "skilling"):
            arguments.append("--skilling")
        for label, position in (("A", (20, 40)), ("B", (805, 40))):
            title = f"Eldoria Gameplay Review {label}"
            probe = await self.start_process((decoder, *arguments), f"{label}-ticks", decode=True)
            trace = Trace(self.resources, probe, self.output, label)
            relay_port = await self.resources.enter_async_context(open_relay(trace, port))
            client = await self.start_process(
                (LAUNCHER, "software", "client", profile, str(relay_port), title), f"client-{label}",
            )

            def joined():
                require(client.returncode is None, f"ElClient {label} exited. Check its log.")
                trace.read_ticks()
                return True if trace.ticks else None

            await wait_for(f"client {label} to receive state", joined, 20)
            self.traces.append(trace)
            self.windows.append(await Window.find(title, self.output, position))
        for window in self.windows:
            await window.wait_for_frame()

    def observed_tick(self):
        self.traces[0].read_ticks()
        return max(self.traces[0].ticks)

    async def match(self, label, after=0, predicate=lambda pair: True, *, timeout=20):
        cursor = after
        first, second = self.traces

        def probe():
            nonlocal cursor
            first.read_ticks()
            second.read_ticks()
            for number in sorted(first.ticks.keys() & second.ticks.keys()):
                if number > cursor:
                    cursor = number
                    pair = (first.ticks[number], second.ticks[number])
                    if predicate(pair):
                        return pair
            return None

        return await wait_for(label, probe, timeout)

    def checkpoint(self, name, pair):
        (self.output / f"{name}.json").write_text(json.dumps(pair, indent=2) + "\n")
        print(f"{name} at tick {pair[0]['tick']}", flush=True)
