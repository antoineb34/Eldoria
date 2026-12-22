"""Exercise native world editing through the Forge CLI using a synthetic 317 cache."""

import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile

from live_npc import make_cache
from live_shared_documents import serve


WEST, EAST, NORTH = 0x5050, 0x5150, 0x5051


def make_world_cache(cache):
    # Two solid objects use the fixture's triangle, with 1x1 and 2x1 footprints.
    small = bytes([5, 1, 0, 0, 0])
    wide = bytes([5, 1, 0, 0, 14, 2, 0])
    grass = bytes([1, 0x86, 0xa5, 0x71, 0])
    stone = bytes([1, 0xa2, 0x82, 0x6a, 0])
    make_cache(cache, extra_definitions={
        "loc.dat": b"\0\2" + small + wide,
        "loc.idx": struct.pack(">3H", 2, len(small), len(wide)),
        "flo.dat": b"\0\2" + grass + stone,
        "flo.idx": struct.pack(">3H", 2, len(grass), len(stone)),
    }, extra_metadata={"map_index": b"", "map_version": b"", "map_crc": b""})


def check(forge, root):
    cache = root / "cache"
    make_world_cache(cache)
    before = {p.name: p.read_bytes() for p in cache.iterdir()}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(*args, session=None, error=None):
        client = dict(env)
        if session:
            client["ELDORIA_FORGE_SESSION"] = session
        run = subprocess.run([forge, "live", *map(str, args)], env=client, text=True,
                             capture_output=True, timeout=25, check=False)
        assert run.returncode == int(error is not None) and run.stdout, (args, run)
        reply = json.loads(run.stdout)
        assert reply["ok"] == (error is None), (args, reply)
        if error:
            assert reply["category"] == error, (args, reply)
        return reply

    def inspect(query, *args):
        return live("inspect", "village", query, *args, session=owner)["result"]

    def tile(x, y):
        return inspect("tile", f"x={x}", f"y={y}", "plane=0")

    def path():
        return inspect("path", 'from={"x":5182,"y":5130,"plane":0}',
                       'to={"x":5185,"y":5130,"plane":0}')

    def placements(*args, error=None):
        reply = live("inspect", "village", "placements", "x=5170", "y=5120", "width=28",
                     "height=40", "plane=0", *args, session=owner, error=error)
        return reply.get("result")

    def batch(revision, commands, error=None):
        file = root / "commands.json"
        file.write_text(json.dumps(commands), encoding="utf-8")
        return live("batch", "village", revision, file, session=owner, error=error)

    def capture():
        png = root / "view.png"
        live("capture", "village", png, "style=software_preview", "view=top", "distance=25",
             "focus=[32,0,20]", "width=192", "height=144", f"region={WEST}", "plane=0", session=owner)
        image = png.read_bytes()
        png.unlink()
        assert image.startswith(b"\x89PNG\r\n\x1a\n")
        return image

    def native(revision):
        pairs = {}
        terrain, locations = root / "export.dat", root / "export.loc"
        for region in (WEST, EAST, NORTH):
            live("asset", "export", "village", "family=region", f"id={region}",
                 f"output={terrain}", f"locations_output={locations}", f"revision={revision}", session=owner)
            pairs[region] = terrain.read_bytes(), locations.read_bytes()
            terrain.unlink()
            locations.unlink()
        return pairs

    def decoded():
        # Session IDs and authoring groups aren't part of a native location record.
        rows = placements()["placements"]
        objects = [{k: v for k, v in row.items() if k not in ("id", "group")} for row in rows]
        tiles = [tile(x, y) for x, y in [(5183, 5130), (5184, 5130), (5184, 5134),
                                         (5186, 5132), (5121, 5185)]]
        return tiles, sorted(objects, key=lambda obj: obj["anchor"]), path()

    with serve(forge, root, env):
        owner = live("join", "owner")["session"]
        agent = live("join", "agent")["session"]
        created = live("asset", "new", "village", "family=region", f"id={WEST}", session=owner)
        copied = live("asset", "copy", "village", "family=region", f"source={WEST}", f"id={EAST}",
                      "revision=1", session=owner)
        assert tile(5120, 5130)["native_height"] == tile(5184, 5130)["native_height"]

        # The second payload is malformed. Neither the target nor its history may grow.
        terrain, locations = root / "terrain.bin", root / "locations.bin"
        terrain.write_bytes(b"\x01\x20" * 4096 + b"\x01\x00" * (3 * 4096))
        locations.write_bytes(b"\xff")
        request = ("asset", "import", "village", "family=region", f"id={NORTH}",
                   f"terrain={terrain}", f"locations={locations}", "revision=2")
        live(*request, session=owner, error="operation")
        assert inspect("regions")["target"] == [WEST, EAST]
        # Definition 0 at local (1,1) on plane 0, shape 10, rotation 1.
        imported_locations = b"\x01\x42\x29\x00\x00"
        locations.write_bytes(imported_locations)
        imported = live(*request, session=owner)
        terrain.unlink()
        locations.unlink()
        for revision, (receipt, region) in enumerate(zip((created, copied, imported), (WEST, EAST, NORTH)), 1):
            assert receipt["document_id"] == created["document_id"] and receipt["shared"], receipt
            assert receipt["revision"] == receipt["history_cursor"] == revision, receipt
            assert receipt["transaction_authors"] == ["owner"] * revision, receipt
            assert receipt["changed_regions"] == [region], receipt
        regions = inspect("regions")
        assert regions["dirty"] == regions["loaded"] == sorted([WEST, EAST, NORTH]), regions
        imported_tile = tile(5121, 5185)
        assert imported_tile["native_height"] == -256 and imported_tile["blocked"], imported_tile
        assert path()["tiles"] == [[5183, 5130, 0], [5184, 5130, 0], [5185, 5130, 0]]
        initial = capture()

        field = {"x": 5170, "y": 5120, "width": 28, "height": 40}
        seam = {"x": 5183, "y": 5130, "width": 2, "height": 1}
        painted = batch(3, [
            {"type": "terrain_profile", "area": field, "base_ticks": 36,
             "noise": {"seed": 71, "wavelength": 12, "amplitude_ticks": 2, "octaves": 2}},
            {"type": "set_height", "area": {**seam, "width": 3, "height": 2}, "height_ticks": 40},
            {"type": "paint_underlay", "area": field, "value": 0},
            {"type": "paint_overlay", "area": seam, "value": 1},
            {"type": "set_shape", "area": seam, "value": 3},
            {"type": "rotate_surface", "area": seam, "value": 1},
            {"type": "set_flags", "area": seam, "value": 1},
        ])
        assert painted["changed_regions"] == [WEST, EAST], painted
        for x, region in ((5183, WEST), (5184, EAST)):
            surface = tile(x, 5130)
            assert surface["playtest_spawn"] == {"x": x, "y": 5130, "plane": 0}, surface
            assert surface["region"] == region and surface["corner_elevations"] == [2.5] * 4, surface
            assert surface["native_height"] == -320 and surface["native_flags"] == 1, surface
            assert (surface["underlay"], surface["overlay"], surface["shape"], surface["rotation"]) == (0, 1, 3, 1)
            assert surface["blocked"], surface
        detour = path()
        assert detour["status"] == "success" and detour["steps"] > 3, detour
        assert all([x, 5130, 0] not in detour["tiles"] for x in (5183, 5184)), detour
        assert capture() != initial, "Painted terrain is invisible from above"

        # The footprint preview must be read-only and preserve an existing
        # rotated, blocked overlay on both sides of the region boundary.
        trail = {"type": "grade_corridor", "area": {"x": 5178, "y": 5126, "width": 14, "height": 8},
                 "line": [[5179, 5128, 40], [5183.5, 5130.5, 40], [5189, 5132, 40]], "overlay": 1,
                 "contour": {"kind": "path", "widths": [1, 2, 1], "grade": False, "smooth": False}}
        preview_args = ("command=" + json.dumps(trail), "revision=4")
        fit = inspect("contour", *preview_args, "limit=250")
        assert fit["partial"] and fit["preserved"] == 2 and fit["overwritten"] == 0, fit
        assert fit["heights"] == fit["set_solid"] == fit["clear_solid"] == 0
        assert inspect("contour", *preview_args, "limit=2")["next_offset"] == 2
        assert inspect("contour", *preview_args, "offset=2")["tiles"] == fit["tiles"][2:]
        edge = next(t for t in fit["tiles"] if not t["skipped"] and t["shape"] and t["rotation"])
        unpainted = tile(edge["x"], edge["y"])
        assert unpainted["overlay"] is None, unpainted
        batch(4, [{**trail, "solid": False}], error="recipe")

        built = batch(4, [
            trail,
            {"type": "place", "anchor": [5183, 5134, 0], "definition": 1},
            # Turning around the eastern tile must shift the wide post's anchor one tile west.
            {"type": "place_assembly", "parts": [{"definition": 1, "offset": [0, 0, 0]},
                                                 {"definition": 0, "offset": [-1, 0, 0]}],
             "anchors": [{"position": [5184, 5136, 0], "turns": 2}], "rotate_footprints": True,
             "name": "Gate", "save_as": "gate"},
            {"type": "move", "selection": "gate", "origin": [5183, 5136, 0], "destination": [5183, 5137, 0]},
            {"type": "scatter", "area": {"x": 5172, "y": 5140, "width": 24, "height": 12},
             "definitions": [0], "count": 5, "seed": 23, "spacing": 2,
             "constraints": {"save_as": "trees", "rotations": [0, 2]}},
            {"type": "group", "selection": "trees", "origin": [5172, 5140, 0], "group": "Grove"},
        ])
        assert built["changed_regions"] == [WEST, EAST], built
        painted_edge = tile(edge["x"], edge["y"])
        assert painted_edge["overlay"] == 1 and painted_edge["shape"] == edge["shape"]
        assert painted_edge["rotation"] == edge["rotation"] and painted_edge["native_height"] == unpainted["native_height"]
        for x in (5183, 5184):
            crossing = tile(x, 5130)
            assert crossing["blocked"] and crossing["shape"] == 3 and crossing["rotation"] == 1
        objects = placements()
        assert objects["total"] == 8, objects
        groups = inspect("regions")["groups"]
        assert {g["label"]: g["members"] for g in groups} == {"Gate": 2, "Grove": 5}, groups
        gate = inspect("regions", "group=Gate")["groups"][0]
        members = placements(f'group={gate["id"]}')["placements"]
        assert sorted(p["anchor"] for p in members) == [[5183, 5137], [5185, 5137]], members
        assert all(p["rotation"] == 2 for p in members), members
        # The anchor is in the west, but its footprint blocks one eastern tile.
        overlapping = inspect("placements", "x=5184", "y=5134", "width=1", "height=1", "plane=0")
        wide, = overlapping["placements"]
        assert wide["anchor"] == [5183, 5134] and wide["footprint"] == [5183, 5134, 5185, 5135], wide
        assert placements(f'placement="{wide["id"]}"')["placements"] == [wide]
        placements('placement="18446744073709551616"', error="recipe")
        placements("group=999", error="target")
        assert tile(5183, 5134)["anchored_placements"] == [wide["id"]]
        assert tile(5184, 5134)["blocked"]

        live("undo", "village", 5, session=owner)
        assert tile(edge["x"], edge["y"]) == unpainted
        assert not placements()["total"] and not tile(5184, 5134)["blocked"]
        batch(6, [{"type": "set_flags", "area": seam, "value": 4},
                  {"type": "place", "anchor": [6500, 6500, 0], "definition": 1}], error="target")
        assert tile(5183, 5130)["native_flags"] == 1
        live("redo", "village", 6, session=owner)
        assert tile(edge["x"], edge["y"]) == painted_edge
        assert placements() == objects and inspect("regions")["groups"] == groups

        live("reservations", "village", 7, "enabled=true", session=owner)
        live("reserve_region", "village", 8, f"region={EAST}", "assignee=agent", session=owner)
        batch(9, [{"type": "set_flags", "area": seam, "value": 4}], error="conflict")
        batch(9, [{"type": "ungroup", "selection": "gate"}], error="conflict")
        assert inspect("regions")["groups"] == groups
        assert all(tile(x, 5130)["native_flags"] == 1 for x in (5183, 5184))
        east_area = 'area={"x":5186,"y":5132,"width":1,"height":1}'
        edited = live("apply", "village", 9, "set_flags", east_area, "value=4", session=agent)
        assert edited["changed_regions"] == [EAST] and edited["transaction_authors"][-1] == "agent", edited
        handed = live("take_over", "village", 10, 0, f"region={EAST}", "assignee=owner", session=agent)
        assert handed["generation"] == 1 and handed["reservations"][str(EAST)] == "owner", handed
        live("--generation", 0, "apply", "village", 11, "set_flags", east_area, "value=1",
             session=agent, error="conflict")
        assert tile(5186, 5132)["native_flags"] == 4
        assert inspect("validate")["valid"]
        expected, pairs, preview = decoded(), native(11), capture()
        assert pairs[NORTH][1] == imported_locations

    # Replay before delivery with the original staged files gone.
    with serve(forge, root, env):
        assert placements() == objects and inspect("regions")["groups"] == groups
        assert decoded() == expected and native(11) == pairs
        assert capture() == preview and inspect("validate")["valid"]
        commit = live("--generation", 1, "deliver", "village", 11, session=owner)
        assert commit["commit_revision"] == 1 and commit["revision"] == 12, commit

    # Cold read from the committed project, with no pending world commands.
    with serve(forge, root, env):
        assert not inspect("regions")["dirty"]
        assert decoded() == expected and native(12) == pairs
        assert capture() == preview and inspect("validate")["valid"]
    assert before == {p.name: p.read_bytes() for p in cache.iterdir()}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("forge", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-world-") as tmp:
        check(args.forge, Path(tmp))
