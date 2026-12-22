"""Exercise terrain contact and overlap diagnostics at a native region seam."""

import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile

from live_npc import make_cache
from live_world_tools import EAST, WEST, serve


def check(forge, root):
    cache = root / "cache"
    # Each shape references model zero and occupies a two-by-one footprint.
    # Location field 71 translates the same geometry vertically in native units.
    rows = [bytes([5, 1, 0, 0, 14, 2, 71]) + struct.pack(">h", offset) + bytes([0])
            for offset in (-64, 64, 0)]
    make_cache(cache, extra_definitions={
        "loc.dat": struct.pack(">H", len(rows)) + b"".join(rows),
        "loc.idx": struct.pack(">4H", len(rows), *map(len, rows)),
        "flo.dat": b"\0\1\1\x86\xa5\x71\0",
        "flo.idx": struct.pack(">2H", 1, 5),
    }, extra_metadata={"map_index": b"", "map_version": b"", "map_crc": b""})
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(*args):
        reply = subprocess.run([forge, "live", *map(str, args)], env=env, text=True,
                               capture_output=True, timeout=25)
        assert reply.returncode == 0, (args, reply)
        return json.loads(reply.stdout)

    def audit(*args):
        return live("inspect", "village", "audit", *args)["result"]

    with serve(forge, root, env):
        env["ELDORIA_FORGE_SESSION"] = live("join", "doc")["session"]
        live("asset", "new", "village", "family=region", "document=true", f"id={WEST}")
        live("asset", "copy", "village", "family=region", "document=true",
             f"source={WEST}", f"id={EAST}", "revision=1")
        area = 'area={"x":5170,"y":5120,"width":28,"height":40,"plane":0}'
        live("apply", "village", 2, "terrain_profile", area, "base_ticks=36")
        live("apply", "village", 3, "paint_underlay", area, "value=0")
        for index, (shape, turn) in enumerate(((10, 2), (11, 1), (10, 3))):
            live("apply", "village", 4 + index, "place", f"definition={index}",
                 f"anchor=[{5183 + index},5134,0]", f"shape={shape}", f"rotation={turn}")
        snapshot = audit()
        assert snapshot["counts"] == {"overlap": 1, "buried": 1, "floating": 1}, snapshot
        assert snapshot["occupied_cells"] == 5 and snapshot["regions"] == [WEST, EAST]
        overlap, = [row for row in snapshot["findings"] if row["kind"] == "overlap"]
        assert overlap["tile"] == [5184, 5134, 0]
        assert audit("offset=1", "limit=1")["next_offset"] == 2
        assert audit("contact=false")["counts"] == {"overlap": 1}
        assert audit("plane=1")["placements"] == 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    with tempfile.TemporaryDirectory(prefix="forge-audit-") as tmp:
        check(parser.parse_args().forge.resolve(), Path(tmp))
