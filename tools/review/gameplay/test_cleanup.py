"""Lifecycle regressions for the review session and its shared loopback relay."""

import asyncio
from contextlib import AsyncExitStack, suppress
import os
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest

from session import Session, command, open_relay, wait_for


async def wait_closed(writer):
    with suppress(ConnectionResetError):
        await writer.wait_closed()


class CleanupTests(unittest.IsolatedAsyncioTestCase):
    async def test_relay_exit_closes_active_streams(self):
        accepted = asyncio.get_running_loop().create_future()
        server = await asyncio.start_server(lambda reader, writer: accepted.set_result((reader, writer)),
                                            "127.0.0.1", 0)
        async with AsyncExitStack() as resources:
            await resources.enter_async_context(server)
            trace = SimpleNamespace(connected=False, error=None)
            port = server.sockets[0].getsockname()[1]
            async with open_relay(trace, port) as relay_port:
                downstream, client = await asyncio.open_connection("127.0.0.1", relay_port)
                resources.push_async_callback(wait_closed, client)
                resources.callback(client.close)
                upstream, peer = await asyncio.wait_for(accepted, 2)
                resources.push_async_callback(wait_closed, peer)
                resources.callback(peer.close)
                client.write(b"\x00")  # Leave the relay blocked on a partial header.
                await client.drain()

            for reader in (downstream, upstream):
                with suppress(ConnectionResetError):
                    self.assertEqual(await asyncio.wait_for(reader.read(), 2), b"")
            self.assertIsNone(trace.error)
            with self.assertRaises(ConnectionRefusedError):
                await asyncio.open_connection("127.0.0.1", relay_port)

    async def test_failed_startup_keeps_primary_error_and_reaps_decoder(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaisesRegex(RuntimeError, "startup failed"):
                async with AsyncExitStack() as resources:
                    session = Session(resources, Path(directory))
                    probe = await session.start_process(
                        (sys.executable, "-c", "import sys; sys.stdin.buffer.read(); sys.exit(1)"),
                        "failed-startup", decode=True,
                    )
                    raise RuntimeError("startup failed")
            self.assertEqual(probe.returncode, 1)

    async def test_cancelled_command_is_reaped(self):
        with tempfile.TemporaryDirectory() as directory:
            pid_file = Path(directory) / "pid"
            script = ("import os, pathlib, sys, time; "
                      "pathlib.Path(sys.argv[1]).write_text(str(os.getpid())); time.sleep(60)")
            running = asyncio.create_task(command(sys.executable, "-c", script, pid_file))

            def child_pid():
                if pid_file.exists():
                    return pid_file.read_text() or None
                return None

            try:
                pid = int(await wait_for("child PID", child_pid, 2))
            finally:
                running.cancel()
                with self.assertRaises(asyncio.CancelledError):
                    await running
            with self.assertRaises(ProcessLookupError):
                os.kill(pid, 0)


if __name__ == "__main__":
    unittest.main()
