"""One stock connection per port, with a passive callback for each frame."""

import asyncio
from contextlib import asynccontextmanager
import struct


@asynccontextmanager
async def open_relay(trace, upstream_port):
    connections = {}
    closing = False

    async def forward(reader, writer):
        if trace.connected:
            trace.error = "A relay port received a second connection"
            writer.transport.abort()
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
        except Exception as error:
            trace.error = f"{type(error).__name__}: {error}"
        finally:
            for task in tasks:
                task.cancel()
            writers = [writer]
            if upstream_writer:
                writers.append(upstream_writer)
            for stream in writers:
                stream.transport.abort()
            await asyncio.gather(*tasks, *(stream.wait_closed() for stream in writers), return_exceptions=True)

    def accept(reader, writer):
        if closing:
            writer.transport.abort()
            return
        task = asyncio.create_task(forward(reader, writer))
        connections[task] = writer
        task.add_done_callback(connections.pop)

    listener = await asyncio.start_server(accept, "127.0.0.1", 0, start_serving=False)
    try:
        await listener.start_serving()
        yield listener.sockets[0].getsockname()[1]
    finally:
        closing = True
        listener.close()
        active = tuple(connections.items())
        for task, writer in active:
            writer.transport.abort()
            task.cancel()
        await asyncio.gather(*(task for task, _ in active), return_exceptions=True)
        await listener.wait_closed()
