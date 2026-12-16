"""Exercise the Orchard manifest through the stock applications on a private display."""

import argparse
import asyncio
from contextlib import AsyncExitStack
import json
from pathlib import Path
import re

from oakwatch import CHOP, request
from session import Session, Trace, Window, command, open_relay, require, wait_for


async def run(build, project, cache, output):
    output.mkdir(parents=True)
    tools = build / "bin"
    config = ["--cache", cache, "--project", project, "--world", "eldoria", "--profile", "orchard"]
    async with AsyncExitStack() as resources:
        session = Session(resources, output)
        server = await session.start_process([tools / "elserver", *config, "--port", "0"], "server")

        def listener():
            require(server.returncode is None, "Orchard ElServer exited. See server.log.")
            log = (output / "server.log").read_text()
            match = re.search(r"^network \| listening on 127\.0\.0\.1:(\d+)$", log, re.M)
            return int(match[1]) if match else None

        port = await wait_for("Orchard server listener", listener, 20)
        observer = await session.start_process([tools / "eldoria_review_ticks", "--live"], "A-ticks", decode=True)
        trace = Trace(resources, observer, output, "A")
        relay = await resources.enter_async_context(open_relay(trace, port))
        client = await session.start_process(
            [tools / "elclient", *config, "--port", str(relay), "--title", "Orchard Client"], "client")

        def observed(predicate):
            require(client.returncode is None, "Orchard ElClient exited. See client.log.")
            trace.read_ticks()
            return next((tick for tick in trace.ticks.values() if predicate(tick)), None)

        before = await wait_for("Orchard state", lambda: observed(lambda tick: tick["players"] and tick["objects"]), 25)
        tree = before["objects"][0]
        require(before["players"][0]["tile"] == [3234, 3232, 0], "Incorrect authored spawn")
        require(tree["definition"] == 51 and tree["tile"] == [3235, 3230, 0], "Incorrect Orchard resource")
        require(before["npcs"][0]["definition"] == 47 and [41, 1] in before["inventory"],
                "Incorrect authored NPC or starting item")
        window = await Window.find("Orchard Client", output, (25, 40))
        await window.wait_for_frame()
        await window.focus()
        (output / "arrival.json").write_text(json.dumps(before, indent=2) + "\n")
        await window.capture("orchard-arrival")

        offset = len(trace.requests)
        await window.menu((301, 181), (296, 207), "orchard-menu")
        _, target, revision = await request(trace, offset, CHOP, ">IIQ")
        require((target, revision) == (tree["id"], tree["revision"]), "Chop targeted a different resource")
        after = await wait_for("Orchard harvest", lambda: observed(
            lambda tick: tick["woodcutting_xp"] == 280 and [44, 1] in tick["inventory"]), 45)
        require(after["objects"][0]["stage"] == 1, "The Orchard resource remained ready after harvest")
        (output / "harvest.json").write_text(json.dumps(after, indent=2) + "\n")
        await window.capture("orchard-harvest")

        editor = await session.start_process(
            [tools / "elforge", *config, "--title", "Orchard Cache", "--output", output / "editor-exports"], "elforge")
        async with asyncio.timeout(25):
            while True:
                require(editor.returncode is None, "Orchard ElForge exited. See elforge.log.")
                ids = await command("xdotool", "search", "--onlyvisible", "--name", "^Orchard Cache$", allow_missing=True)
                if ids:
                    break
                await asyncio.sleep(0.1)
        await command("xdotool", "windowraise", ids)
        explorer = Window(ids, output)
        await explorer.focus()
        await asyncio.sleep(1)
        await explorer.click((1022, 102))
        await explorer.click((1064, 128))
        await explorer.key("F5")
        await asyncio.sleep(1)
        require(editor.returncode is None, "Orchard ElForge failed to inspect the selected cache")
        await explorer.capture("orchard-elforge")
    print("PASS: Orchard spawn, NPC, UI harvest, authored reward, and ElForge cache inspection", flush=True)


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[3]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=root / "build/qualification")
    parser.add_argument("--project", type=Path, default=root / "content")
    parser.add_argument("--cache", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    options = parser.parse_args()
    asyncio.run(run(options.build.resolve(), options.project.resolve(),
                    options.cache.resolve(), options.output.resolve()))
