"""Exercise the shared model and pixel tools through a real Forge client and host."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

from live_assets import make_asset_cache
from live_shared_documents import serve


def check(forge, root):
    cache = root / "cache"
    make_asset_cache(cache)
    before = {p.name: p.read_bytes() for p in cache.iterdir()}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(*args, error=None):
        run = subprocess.run([forge, "live", *map(str, args)], env=env, text=True,
                             capture_output=True, timeout=25, check=False)
        assert run.returncode == int(error is not None) and run.stdout, (args, run.stdout, run.stderr)
        reply = json.loads(run.stdout)
        if error:
            assert not reply["ok"] and reply["category"] == error, (args, reply)
        else:
            assert reply["ok"], (args, reply)
        return reply

    def inspect(name, query, revision, *options):
        reply = live("inspect", name, query, f"revision={revision}", *options)
        assert reply["revision"] == revision, reply
        return reply["result"]

    def pixels(name, revision, width, height):
        return inspect(name, "pixels", revision, f"width={width}", f"height={height}")

    def export(name, family, filename, *options):
        path = root / filename
        live("asset", "export", name, f"family={family}", f"output={path}", *options)
        return path.read_bytes()

    with serve(forge, root, env):
        env["ELDORIA_FORGE_SESSION"] = live("join", "owner")["session"]
        live("asset", "new", "panel", "family=model", "primitive=plane", "name=Panel", "size=[8,1,8]", "face_up=false")
        plane = inspect("panel", "geometry", 1)
        assert len(plane["vertices"]) == 4 and len(plane["faces"]) == 1, plane
        mesh = plane["mesh"]
        face = plane["faces"][0]["id"]
        camera = ["style=software_preview", "view=orbit", "orbit_pitch=-1.57", "width=64", "height=64"]
        picked = live("pick", "panel", 32, 32, *camera)["result"]
        assert picked["revision"] == "1" and picked["geometry"]["face"] == face, picked
        assert picked["geometry"]["mesh"] == mesh and picked["geometry"]["edge"] is None
        assert live("pick", "panel", 0, 0, *camera)["result"]["geometry"] is None
        operations = [
            {"type": "select_geometry", "mesh": mesh, "element": "face", "save_as": "surface",
             "query": {"type": "ids", "ids": [face]}},
            {"type": "translate", "selection": "surface", "offset": [0, 3, 0]},
            {"type": "project_uv", "selection": "surface", "axis": 1, "units_per_tile": 8},
            {"type": "transform_uv", "selection": "surface", "offset": [0.5, 0.5], "scale": [1, 1], "degrees": 0},
            {"type": "create_material", "name": "Stone", "color": [1, 0.25, 0]},
            {"type": "assign_material", "selection": "surface", "material": "Stone"},
            {"type": "triangulate", "selection": "surface"},
        ]
        batch = root / "panel.json"
        batch.write_text(json.dumps(operations), encoding="utf-8")
        live("batch", "panel", 1, batch)
        live("inspect", "panel", "geometry", "revision=1", error="conflict")
        live("batch", "panel", 1, batch, error="conflict")
        model = inspect("panel", "geometry", 2, f"mesh={mesh}")
        positions = {v["id"]: v["position"] for v in model["vertices"]}
        assert sorted(positions.values()) == [[-4, 3, -4], [-4, 3, 4], [4, 3, -4], [4, 3, 4]]
        material = next(m["id"] for m in model["materials"] if m["name"] == "Stone")
        assert len(model["faces"]) == 2 and len(model["edges"]) == 5, model
        page = inspect("panel", "geometry", 2, f"mesh={mesh}", "offset=1", "limit=1")
        assert page["faces"] == model["faces"][1:] and page["next_offset"] == 2
        live("inspect", "panel", "geometry", "limit=257", error="recipe")
        for triangle in model["faces"]:
            assert triangle["material"] == material and len(triangle["vertices"]) == 3
            # Y projection maps Z to U and X to V. Splitting the quad must
            # preserve the UV at each corner, including the shared diagonal.
            expected = [[positions[i][2] / 8 + 0.5, positions[i][0] / 8 + 0.5] for i in triangle["vertices"]]
            assert triangle["uv"] == expected, triangle
        assert not live("inspect", "panel", "validate")["result"]["valid"]
        preview = live("inspect", "panel", "model_native", "drop_non_native_attributes=true",
                       "quantize_colour=true")["result"]
        assert preview["conversion"]["texture_mappings"] == 0
        live("asset", "export", "panel", "family=model", f"output={root / 'lossy.obj'}", error="operation")
        assert not (root / "lossy.obj").exists()
        obj = export("panel", "model", "panel.obj", "geometry_only=true")
        assert obj.count(b"\nvt ") == 6 and obj.count(b"\nf ") == 2
        live("undo", "panel", 2)
        assert inspect("panel", "geometry", 3)["faces"] == plane["faces"]
        live("redo", "panel", 3)
        assert inspect("panel", "geometry", 4)["faces"] == model["faces"]

        clear, red, green = [0, 0, 0, 0], [255, 0, 0, 255], [0, 255, 0, 255]
        live("asset", "new", "tile", "family=texture", "width=5", "height=3")
        live("apply", "tile", 0, "select_mask", "save_as=sides", "width=5", "height=3", 'bits="110111101111011"')
        live("apply", "tile", 1, "connected_fill", "selection=sides", "seed=[0,1]", "colour=[0,255,0,255]")
        side = [green, green, clear, clear, clear]
        mask = inspect("tile", "pixels", 2, "x=1", "y=1", "width=3", "selection=sides")
        assert mask["bits"] == "101" and mask["pixels"] == [green, clear, clear]
        live("inspect", "tile", "pixels", "x=3", "width=3", error="recipe")
        filled = pixels("tile", 2, 5, 3)
        assert filled["selections"]["sides"]["count"] == 12 and filled["pixels"] == side * 3, filled
        # A drag over the gap paints the whole line except the masked
        # column. A failed request cannot break the single undo step.
        stroke = ["pencil", "selection=sides", "points=[[0,1],[4,1]]", "colour=[255,0,0,255]"]
        live("apply", "tile", 2, *stroke)
        live("apply", "tile", 2, *stroke, error="conflict")
        live("apply", "tile", 3, "erase", "points=[[0,0],[5,2]]", error="operation")
        live("inspect", "tile", "pixels", "revision=2", error="conflict")
        line = side + [red, red, clear, red, red] + side
        assert pixels("tile", 3, 5, 3)["pixels"] == line
        live("undo", "tile", 3)
        assert pixels("tile", 4, 5, 3)["pixels"] == side * 3
        live("redo", "tile", 4)
        assert pixels("tile", 5, 5, 3)["pixels"] == line
        live("apply", "tile", 5, "erase", "points=[[1,1]]")
        live("apply", "tile", 6, "rotate", "quarter_turns=1")
        rotated = [green, red, green, green, clear, green] + [clear] * 3 + [clear, red, clear] * 2
        raster = pixels("tile", 7, 3, 5)
        assert raster["pixels"] == rotated and "sides" not in raster["selections"], raster
        png = export("tile", "texture", "tile.png")
        live("asset", "import", "copy", "family=texture", f"file={root / 'tile.png'}")
        assert pixels("copy", 0, 3, 5)["pixels"] == rotated
        (root / "tile.png").unlink()

    with serve(forge, root, env):
        assert inspect("panel", "geometry", 4)["faces"] == model["faces"]
        assert export("panel", "model", "restart.obj", "geometry_only=true") == obj
        assert export("tile", "texture", "restart.png") == png
        assert pixels("copy", 0, 3, 5)["pixels"] == rotated

        # A project texture can now be assigned without losing the UVs.
        # Opt in to replacing the tint, then inspect the native mapping.
        live("deliver", "tile", 7)
        live("apply", "panel", 4, "select_geometry", f"mesh={mesh}", "save_as=triangles", "element=face",
             'query={"type":"all"}')
        live("apply", "panel", 5, "retexture", "selection=triangles", "texture=0", "prepare_native=true")
        textured = inspect("panel", "geometry", 6, "selection=triangles")
        assert sorted(textured["selected_ids"]) == sorted(f["id"] for f in model["faces"])
        assert textured["textures"][0]["native_id"] == 0
        assert [f["uv"] for f in textured["faces"]] == [f["uv"] for f in model["faces"]]
        mapped = live("inspect", "panel", "model_native")["result"]
        assert mapped["conversion"]["texture_mappings"] == 1 and mapped["conversion"]["max_uv_error"] == 0
        assert bytes(mapped["bytes"]) == export("panel", "model", "panel.bin", "format=native")

        # Default new planes face upward. The texture operation can keep
        # the editable quad and fit a continuous native UV basis in one edit.
        live("asset", "new", "floor", "family=model", "primitive=plane", "name=Floor", "size=[16,16,16]")
        floor = inspect("floor", "geometry", 1)
        assert len(floor["faces"]) == 1
        top = ["style=software_preview", "view=top", "width=64", "height=64"]
        assert live("pick", "floor", 32, 32, *top)["result"]["geometry"] is not None
        assert live("pick", "floor", 32, 32, *camera)["result"]["geometry"] is None
        batch.write_text(json.dumps([
            {"type":"select_geometry", "mesh":floor["mesh"], "element":"face",
             "save_as":"surface", "query":{"type":"all"}},
            {"type":"retexture","selection":"surface","texture":0,"prepare_native":True,"fit_missing_uvs":True}
        ]))
        live("capture", "floor", root / "floor-before.png", *top)
        live("batch", "floor", 1, batch)
        fitted = inspect("floor", "geometry", 2)
        assert len(fitted["faces"]) == 1 and len(fitted["faces"][0]["uv"]) == 4
        assert {tuple(uv) for uv in fitted["faces"][0]["uv"]} == {(0,0),(0,1),(1,0),(1,1)}
        floor_native = live("inspect", "floor", "model_native")["result"]
        assert floor_native["conversion"]["faces"] == 2
        assert floor_native["conversion"]["texture_mappings"] == 1
        assert floor_native["conversion"]["max_uv_error"] == 0
        live("capture", "floor", root / "floor-after.png", *top)
        assert (root/"floor-before.png").read_bytes() != (root/"floor-after.png").read_bytes()
        live("undo", "floor", 2)
        assert inspect("floor","geometry",3)["faces"] == floor["faces"]
        live("redo","floor",3)
        assert live("inspect","floor","model_native")["result"]["bytes"] == floor_native["bytes"]

        # The same fit works on a plane already triangulated by the editor.
        # Both faces must share UV values at their common vertices.
        live("asset", "new", "split-floor", "family=model", "primitive=plane", "name=Floor", "size=[16,16,16]")
        split = inspect("split-floor", "geometry", 1)
        select = {"type":"select_geometry", "mesh":split["mesh"], "element":"face",
                  "save_as":"surface","query":{"type":"all"}}
        batch.write_text(json.dumps([select,{"type":"triangulate","selection":"surface"}]))
        live("batch", "split-floor", 1, batch)
        batch.write_text(json.dumps([select,{"type":"retexture","selection":"surface","texture":0,
                                            "prepare_native":True,"fit_missing_uvs":True}]))
        live("batch", "split-floor", 2, batch)
        split = inspect("split-floor","geometry",3)
        assert len(split["faces"]) == 2
        seen = {}
        for face in split["faces"]:
            for vertex,uv in zip(face["vertices"],face["uv"]):
                assert seen.setdefault(vertex,uv) == uv
        assert len(seen) == 4
        split_native = live("inspect","split-floor","model_native")["result"]["conversion"]
        assert split_native["texture_mappings"] == 1 and split_native["max_uv_error"] == 0

        live("asset", "new", "icon", "family=sprite", "archive=media", "name=badge.dat",
             "width=2", "height=1", "fill=[255,0,0,255]")
        live("apply", "icon", 0, "duplicate_frame")
        live("apply", "icon", 1, "fill", "colour=[0,255,0,255]")
        live("apply", "icon", 2, "reorder_frames", "order=[1,0]")
        first = pixels("icon", 3, 2, 1)
        assert first["frame_count"] == 2 and first["active_frame"] == 0 and first["pixels"] == [red, red]
        sibling = inspect("icon", "pixels", 3, "frame=1", "width=2")
        assert sibling["active_frame"] == 0 and sibling["pixels"] == [green, green]
        live("apply", "icon", 3, "select_frame", "frame=1", "frame_count=3", error="conflict")
        live("apply", "icon", 3, "select_frame", "frame=1", f"frame_count={sibling['frame_count']}")
        live("apply", "icon", 4, "erase", "points=[[1,0]]")
        second = pixels("icon", 5, 2, 1)
        assert second["active_frame"] == 1 and second["pixels"] == [green, clear], second
        native = live("inspect", "icon", "image_native")["result"]
        assert native["data"] == [0, 0, 1, 1, 2, 0] and native["index"][5:11] == [255, 0, 0, 0, 255, 0], native

        # The preview may quantize 256 opaque colours for the 317 palette
        # only by request. Previewing it leaves the editable pixels intact.
        ramp = [[r, 1, 0, 255] for r in range(256)]
        live("asset", "new", "ramp", "family=texture", "width=16", "height=16")
        live("apply", "ramp", 0, "replace_image", "width=16", "height=16", "pixels=" + json.dumps(ramp))
        assert not live("inspect", "ramp", "validate")["result"]["valid"]
        live("inspect", "ramp", "palette", "revision=0", "quantize=true", error="conflict")
        palette = inspect("ramp", "palette", 1, "quantize=true")
        assert palette["quantized"] and palette["original_colours"] == 256 and palette["resulting_colours"] == 254
        assert palette["warnings"] and palette["max_colour_error"] > 0
        assert pixels("ramp", 1, 16, 16)["pixels"] == ramp

        # Binary inspection after commit uses the approved conversion, while
        # editable pixel inspection continues to report the original RGBA values.
        reduced = live("inspect", "ramp", "image_native", "quantize=true")["result"]
        live("deliver", "ramp", 1, "quantize=true")
        assert live("inspect", "ramp", "image_native")["result"]["data"] == reduced["data"]
        assert live("inspect", "ramp", "palette")["result"] == palette
        live("asset", "new", "rounded", "family=model", "primitive=cube", "size=[5,5,5]", "name=Block")
        conversion = ["quantize_positions=true", "quantize_colour=true"]
        rounded = live("inspect", "rounded", "model_native", *conversion)["result"]
        assert rounded["conversion"]["max_position_error"] > 0
        live("deliver", "rounded", 1, *conversion)
        assert live("inspect", "rounded", "model_native")["result"]["bytes"] == rounded["bytes"]

        # First edit is a single journal transaction, even from the native browser.
        project = live("status")["project_revision"]
        opening = ["open", "first", "texture", "id=0", "document=true", "shared=true"]
        stroke = 'commands=[{"type":"pencil","points":[[0,0],[1,0]],"colour":[2,4,8,255]}]'
        live(*opening, f"project_revision={project+1}", stroke, error="conflict")
        live(*opening, f"project_revision={project}", 'commands=[{"type":"erase","points":[[99,99]]}]', error="operation")
        assert "first" not in live("status")["drafts"]
        first = live(*opening, f"project_revision={project}", stroke)
        assert first["revision"] == 1 and first["history_cursor"] == 1
        assert pixels("first", 1, 2, 1)["pixels"] == [[2, 4, 8, 255]] * 2
        live(*opening, f"project_revision={project+1}", stroke, error="conflict")

    with serve(forge, root, env):
        assert pixels("first", 1, 2, 1)["pixels"] == [[2, 4, 8, 255]] * 2
        live("undo", "first", 1)
        assert pixels("first", 2, 3, 5)["pixels"] == rotated
        assert live("inspect", "panel", "model_native")["result"]["bytes"] == mapped["bytes"]
        assert live("inspect", "floor", "model_native")["result"]["bytes"] == floor_native["bytes"]
        replay = live("inspect", "icon", "image_native")["result"]
        # A native texture stroke invalidates dependent previews, including
        # this sprite. Its own revision and native output have not changed.
        assert replay["preview_revision"] > native["preview_revision"]
        assert all(replay[k] == native[k] for k in ("revision", "index", "data", "relocatable"))
        assert pixels("icon", 5, 2, 1)["pixels"] == [green, clear]
        live("undo", "icon", 5)
        live("undo", "icon", 6)
        assert pixels("icon", 7, 2, 1)["pixels"] == [red, red]
        assert pixels("ramp", 2, 16, 16)["pixels"] == ramp
        assert live("inspect", "ramp", "image_native")["result"]["index"] == reduced["index"]
        assert export("rounded", "model", "rounded.bin", "format=native") == bytes(rounded["bytes"])

        # Seeded authoring is available through the same live service as
        # manual mesh creation. An operation and its replay must encode equally.
        live("asset", "new", "alder", "family=model")
        live("apply", "alder", 0, "organic", "kind=tree", "name=Alder", "seed=89", "count=5",
             "sides=7", "variation=0.68", "sink=5", "size=[126,198,113]",
             "color=[0.69,0.60,0.46]", "leaves=[0.34,0.51,0.21]")
        tree = inspect("alder", "model_native", 1, "quantize_colour=true")
        conversion = tree["conversion"]
        assert conversion["max_colour_error_rgb8"] > 0 and conversion["worst_colour_face"]
        assert conversion["u_clamped_triangles"] == 0 and conversion["first_u_clamped_face"] is None
        assert conversion["max_position_error"] == conversion["max_uv_error_texels_64"] == 0
        live("undo", "alder", 1)
        live("redo", "alder", 2)
        assert inspect("alder", "model_native", 3, "quantize_colour=true")["bytes"] == tree["bytes"]

    assert {p.name: p.read_bytes() for p in cache.iterdir()} == before


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-tools-") as directory:
        check(args.forge.resolve(), Path(directory))
