"""Exercise shared asset actions and replay after local input files disappear."""

import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile

from live_npc import make_cache
from live_shared_documents import serve


def make_asset_cache(cache):
    triangle = bytes(make_cache(cache, extra_definitions={
        "obj.dat": b"\0\1\0", "obj.idx": struct.pack(">HH", 1, 1)}))
    # The NPC fixture reserves one empty raw texture archive in config slot 6.
    # The texture writer needs its shared index.dat member even for the first ID.
    index = cache / "main_file_cache.idx0"
    entry = 6 * 6
    records = bytearray(index.read_bytes())
    sector = int.from_bytes(records[entry + 3:entry + 6], "big")
    name = 0
    for ch in "INDEX.DAT":
        name = (name * 61 + ord(ch) - 32) & 0xffffffff
    body = struct.pack(">HI6x", 1, name)
    archive = len(body).to_bytes(3, "big") * 2 + body
    records[entry:entry + 3] = len(archive).to_bytes(3, "big")
    index.write_bytes(records)
    with (cache / "main_file_cache.dat").open("r+b") as data:
        data.seek(520 * sector + 8)
        data.write(archive)
    return triangle


def check(forge, root):
    cache = root / "cache"
    triangle = make_asset_cache(cache)
    before = {p.name: p.read_bytes() for p in cache.iterdir()}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(*args, error=False):
        run = subprocess.run([forge, "live", *map(str, args)], env=env, text=True,
                             capture_output=True, timeout=25, check=False)
        assert run.returncode == int(error), (args, run.stdout, run.stderr)
        # Local I/O failures go to stderr, host errors return as a reply.
        reply = json.loads(run.stdout or run.stderr)
        if error:
            assert not reply.get("ok") and reply["category"], (args, reply)
        else:
            assert reply["ok"], (args, reply)
        return reply

    def export(draft, family, name, *options):
        path = root / name
        reply = live("asset", "export", draft, f"family={family}", f"output={path}", *options)
        assert "output" not in reply and "locations_output" not in reply, reply
        return path.read_bytes()

    def recipe(draft, family, suffix):
        return json.loads(export(draft, family, f"{draft}-{suffix}.json", "format=recipe"))

    def verify_input(document, data, kind):
        target = document["target"]
        assert "file" not in target, target
        staged = target["input"]
        assert staged["format"] == kind and staged["decoder_version"] == 1 and staged["options"] == {}
        assert staged["content_id"] == "sha256:" + hashlib.sha256(data).hexdigest()
        assert base64.b64decode(staged["data"], validate=True) == data

    source_mesh = root / "original triangle.OBJ"
    mesh = b"o Marker\nv 0 0 0\nv 8 0 0\nv 0 8 0\nf 1 2 3\n"
    source_mesh.write_bytes(mesh)
    source_image = root / "source.png"
    # Synthetic one-pixel white VP8 still. This also exercises sprite routing.
    source_sprite = root / "source.webp"
    webp = bytes.fromhex("52494646240000005745425056503820180000003001009d012a010001000200"
                         "3425a400037000fefb940000")
    source_sprite.write_bytes(webp)
    with serve(forge, root, env):
        env["ELDORIA_FORGE_SESSION"] = live("join", "owner")["session"]
        live("asset", "new", "blank", "family=texture", "width=2", "height=2", "fill=[0,255,0,255]")
        pixels = export("blank", "texture", source_image.name)
        assert pixels.startswith(b"\x89PNG\r\n\x1a\n") and struct.unpack(">II", pixels[16:24]) == (2, 2)
        live("asset", "new", "cube", "family=model", "primitive=cube", "name=Box", "size=[8,8,8]")
        assert b"v " in export("cube", "model", "cube.obj", "geometry_only=true")

        untouched = live("status")["drafts"]
        broken = root / "broken.obj"
        broken.write_text("f 8 10 12\n", encoding="ascii")
        live("asset", "import", "invalid", "family=model", f"file={broken}", error=True)
        oversized = root / "oversized.png"
        with oversized.open("wb") as handle:
            handle.truncate(6 * 1024 * 1024 + 1)
        live("asset", "import", "too-large", "family=texture", f"file={oversized}", error=True)
        broken.write_bytes(mesh)
        live("open", "path-only", "import_model", f"file={broken}", error=True)
        for options in (["model=1"], ["model=0", "male_model=0"], ["model=0", "zoom=0"],
                        ["model=0", "weapon=true", "male_offset=128"],
                        ["model=0", "weapon=true", "female_model=1"]):
            live("asset", "new", "invalid-item", "family=item", *options, error=True)
        assert live("status")["drafts"] == untouched

        # Native ID zero is a real model. Check the automatic inventory pose
        # as well as an explicit pose and signed wearable offsets.
        live("asset", "new", "stone", "family=item", "model=0")
        stone = recipe("stone", "item", "auto")["commands"][0]["fields"]
        assert (stone["zoom"], stone["offsetX"], stone["offsetY"]) == (297, 0, -4), stone
        live("asset", "new", "hammer", "family=item", "model=0", "name=Test hammer", "weapon=true",
             "male_offset=-7", "female_offset=8", "zoom=1200", "rotation_x=215", "rotation_y=390",
             "rotation_z=33", "offset_x=2", "offset_y=-15")
        hammer = export("hammer", "item", "hammer.bin", "format=native")

        request = ["--id", "import-once", "asset", "import", "marker", "family=model", f"file={source_mesh}"]
        opened = live(*request)
        assert opened["draft"] == "marker" and live(*request)["revision"] == opened["revision"]
        live("asset", "import", "tile", "family=texture", f"file={source_image}")
        live("asset", "import", "icon", "family=sprite", "archive=media", "name=icon", f"file={source_sprite}")
        verify_input(recipe("icon", "sprite", "initial"), webp, "webp")
        icon = export("icon", "sprite", "icon.png")
        assert struct.unpack(">II", icon[16:24]) == (1, 1)
        marker = recipe("marker", "model", "initial")
        tile = recipe("tile", "texture", "initial")
        verify_input(marker, mesh, "obj")
        live("asset", "copy", "detached", "family=model", "source_draft=marker", "revision=0")
        assert recipe("detached", "model", "clone") == marker
        live("asset", "copy", "bad-guard", "family=model", "id=0", "revision=0", error=True)
        verify_input(tile, pixels, "png")
        geometry = export("marker", "model", "initial.obj")
        assert b"v 8 0 0" in geometry and b"f 1 2 3" in geometry
        native_image = live("inspect", "tile", "image_native")["result"]
        assert native_image["data"] == [0, 0, 1, 1, 1, 1]
        assert native_image["index"] == [0, 2, 0, 2, 2, 0, 255, 0, 0, 0, 0, 2, 0, 2, 0]

        live("asset", "copy", "spare", "family=texture", "source_draft=tile", "revision=0")
        live("apply", "tile", 0, "fill", "selection=all", "colour=[255,0,0,255]")
        live("asset", "copy", "stale", "family=texture", "source_draft=tile", "revision=0", error=True)
        assert export("spare", "texture", "spare.png") == pixels
        edited = export("tile", "texture", "edited.png")
        assert edited != pixels
        live("asset", "copy", "model-copy", "family=model", "id=0")
        assert export("-", "model", "original.bin", "id=0", "format=native") == triangle
        assert export("model-copy", "model", "copy.bin", "format=native") == triangle
        live("asset", "copy", "frames", "family=frame_set", "id=0")
        frames = export("-", "frame_set", "frames-original.bin", "id=0")
        assert export("frames", "frame_set", "frames-copy.bin") == frames
        # Copy an NPC and verify its repeated body slot and head still point at model 0.
        live("asset", "copy", "actor", "family=npc", "id=0")
        definition = export("-", "npc", "npc-original.bin", "id=0", "format=native")
        assert definition == export("actor", "npc", "npc-copy.bin", "format=native")
        status = live("status")
        assert "stale" not in status["drafts"]
        for document in (marker, tile):
            assert document["target"]["input"]["data"] not in json.dumps(status)

    source_mesh.write_text("changed after import", encoding="ascii")
    source_image.unlink()
    source_sprite.unlink()
    journal = (root / "state" / "journal.jsonl").read_text(encoding="utf-8")
    assert str(source_mesh) not in journal and str(source_image) not in journal
    with serve(forge, root, env):
        assert recipe("marker", "model", "reopened") == marker
        assert export("icon", "sprite", "icon-restored.png") == icon
        assert export("marker", "model", "restored.obj") == geometry
        assert export("detached", "model", "detached.obj") == geometry
        assert export("spare", "texture", "spare-restored.png") == pixels
        assert export("tile", "texture", "edited-restored.png") == edited
        live("undo", "tile", 1)
        assert export("tile", "texture", "restored.png") == pixels
        assert export("model-copy", "model", "reopened.bin", "format=native") == triangle
        assert export("actor", "npc", "reopened-npc.bin", "format=native") == definition
        assert export("frames", "frame_set", "reopened-frames.bin") == frames
        # The client must refuse to overwrite an existing file, including an input.
        live("asset", "export", "marker", "family=model", f"output={source_mesh}", error=True)
        assert source_mesh.read_text(encoding="ascii") == "changed after import"

        source_mesh.unlink()
        native_marker = bytes(live("inspect", "marker", "model_native")["result"]["bytes"])
        revisions = live("status")["drafts"]
        members = root / "members.json"
        members.write_text(json.dumps([
            {"draft": "actor", "revision": revisions["actor"]["revision"], "commands": [
                {"type": "definition.set", "fields": {"modelIds": [{"ref": "marker", "kind": "model"}, 0]}}
            ]},
            {"draft": "marker", "revision": revisions["marker"]["revision"]},
            {"draft": "tile", "revision": revisions["tile"]["revision"]},
            {"draft": "hammer", "revision": revisions["hammer"]["revision"]},
        ]), encoding="utf-8")
        commit = ["--id", "link-imports", "commit_set", 0, members]
        receipt = live(*commit)
        assert receipt["commit_revision"] == 1
        assert {a["name"]: a["ids"] for a in receipt["assets"]} == {
            "marker": [1], "actor": [2], "tile": [0], "hammer": [1]
        }

    # Reload the committed native output and retry the same delivery without
    # allocating another copy of the model, definition or texture.
    with serve(forge, root, env):
        assert live(*commit)["candidate_snapshot"] == receipt["candidate_snapshot"]
        assert live("status")["commit_revision"] == 1
        actor = live("project", "asset", "family=npc", "id=2", "view=committed")["result"]["fields"]
        assert actor["modelIds"] == [1, 0] and actor["headModelIds"] == [0]
        linked = live("project", "npc", "id=2", "slot=0", "native=true", "view=committed")["result"]
        assert bytes(linked["native"]["bytes"]) == native_marker
        assert export("-", "model", "committed.bin", "id=1", "format=native") == native_marker
        assert export("-", "npc", "unchanged.bin", "id=0", "format=native") == definition
        assert export("-", "texture", "committed.png", "id=0") == pixels
        assert export("-", "item", "committed-item.bin", "id=1", "format=native") == hammer
        item = live("project", "asset", "family=item", "id=1", "view=committed")["result"]["fields"]
        assert item["name"] == "Test hammer" and item["inventoryModelId"] == 0
        assert item["maleModelIds"] == item["femaleModelIds"] == [0, None, None]
        assert item["maleModelOffset"] == -7 and item["femaleModelOffset"] == 8
        assert item["wearPosition"] == 3 and item["groundActions"][2] == "Take"
        assert item["inventoryActions"] == ["", "Wield", "", "", "Drop"]
        assert [item[k] for k in ("zoom","rotationX","rotationY","rotationZ","offsetX","offsetY")] == [
            1200, 215, 390, 33, 2, -15]
        live("asset", "new", "held", "family=model", "held_from=0", "reference_item=1", "gender=male")
        held = bytes(live("inspect", "held", "model_native")["result"]["bytes"])
        assert held and held != triangle
        live("asset", "new", "held-bad", "family=model", "held_from=0", "reference_item=0", error=True)

    assert {p.name: p.read_bytes() for p in cache.iterdir()} == before


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-assets-") as directory:
        check(args.forge.resolve(), Path(directory))
