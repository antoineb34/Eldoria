"""One stock connection per port, with a passive callback for each frame."""

import asyncio
import struct


async def open_relay(trace, upstream_port):
    async def accept(reader, writer):
        if trace.connected:
            trace.error = "A relay port received a second connection"
            writer.close()
            await writer.wait_closed()
            return

        trace.connected = True
        upstream_writer = None
        tasks = []

        async def copy(source, target, server):
            while True:
                header = await source.readexactly(3)
                length, opcode = struct.unpack(">HB", header)
                if length > 4096:
                    raise RuntimeError("Oversized frame")
                payload = await source.readexactly(length)
                trace.frame(server, opcode, payload)
                target.write(header + payload)
                await target.drain()

        try:
            upstream, upstream_writer = await asyncio.open_connection("127.0.0.1", upstream_port)
            tasks = [asyncio.create_task(copy(reader, upstream_writer, False)),
                     asyncio.create_task(copy(upstream, writer, True))]
            done, _ = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
            for task in done:
                task.result()
        except (RuntimeError, OSError, EOFError, struct.error) as error:
            trace.error = f"{type(error).__name__}: {error}"
        finally:
            for task in tasks:
                task.cancel()
            await asyncio.gather(*tasks, return_exceptions=True)
            writer.close()
            if upstream_writer:
                upstream_writer.close()

    return await asyncio.start_server(accept, "127.0.0.1", 0)
