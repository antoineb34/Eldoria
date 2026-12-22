"""Stage a linked texture, model, location and map, then verify live refresh and delivery."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

from live_npc import make_cache
from live_shared_documents import serve


def check(forge, root):
    cache = root / "cache"
    make_cache(cache, extra_definitions={
        "loc.dat": b"\0\1\0", "loc.idx": b"\0\1\0\1",
        "flo.dat": b"\0\1\1\x86\xa5\x71\0", "flo.idx": b"\0\1\0\5",
    }, extra_metadata={"map_index": b"", "map_version": b"", "map_crc": b""},
        extra_configs={6: {"index.dat": b""}})
    source = {p.name: p.read_bytes() for p in cache.iterdir()}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)
    members = root / "scene.json"

    def live(*args, error=None, session=None):
        client = {**env, "ELDORIA_FORGE_SESSION": session} if session else env
        proc = subprocess.run([forge, "live", *map(str, args)], env=client, text=True,
                              capture_output=True, timeout=30, check=False)
        assert proc.stdout, (args, proc.stderr)
        reply = json.loads(proc.stdout)
        assert proc.returncode == int(error is not None) and reply["ok"] == (error is None), (args, reply)
        if error:
            assert reply["category"] == error, (args, reply)
        return reply

    def placements(*args):
        return live("inspect", "garden", "placements", "x=3237", "y=3232", "plane=0",
                    "width=1", "height=1", *args)["result"]["placements"]

    def capture(*args):
        dest = root / "paving.png"
        live("capture", "garden", dest, "style=software_preview", "view=top", "width=128", "height=128",
             "distance=4", 'focus_tile={"x":3237,"y":3232,"source_plane":0}', "region=12850", "plane=0", *args)
        data = dest.read_bytes()
        dest.unlink()
        assert data.startswith(b"\x89PNG\r\n\x1a\n")
        return data

    def asset(family, native_id, *args):
        return live("project", "asset", f"family={family}", f"id={native_id}", *args)["result"]

    def save(revisions):
        # Send consumers first. Resolution should depend on the symbolic graph, never array order.
        steps = [
            {"draft": "garden", "commands": [
                {"type": "place", "definition": {"kind": "location", "ref": "paving"},
                 "anchor": [3237, 3232, 0], "shape": 10}]},
            {"draft": "paving", "commands": [
                {"type": "definition.set", "fields": {"name": "Paving",
                 "models": [{"id": {"kind": "model", "ref": "slab"}, "type": None}],
                 "width": 1, "length": 1, "solid": False, "impenetrable": False}}]},
            {"draft": "slab", "commands": [
                {"type": "select_geometry", "mesh": mesh, "element": "face", "save_as": "surface",
                 "query": {"type": "all"}},
                {"type": "retexture", "selection": "surface", "texture": {"kind": "texture", "ref": "tile"},
                 "prepare_native": True, "fit_missing_uvs": True}]},
            {"draft": "tile"},
        ]
        for step in steps:
            doc = revisions[step["draft"]]
            step.update(revision=doc["revision"], generation=doc["generation"])
        members.write_text(json.dumps(steps), encoding="utf-8")

    with serve(forge, root, env):
        peer = live("join", "reviewer")["session"]
        env["ELDORIA_FORGE_SESSION"] = live("join", "owner")["session"]
        # Seed a previous project commit to exercise incremental staging and --compact.
        previous = live("asset", "copy", "previous", "family=model", "id=0")
        live("deliver", "previous", previous["revision"])
        live("asset", "new", "tile", "family=texture", "width=64", "height=64", "fill=[54,80,110,255]")
        # A single-sided upward plane must remain visible after the location's reflected Z
        # transform. An inside-out solid would also show its bottom from above.
        live("asset", "new", "slab", "family=model", "primitive=plane", "name=Slab", "size=[112,1,112]")
        mesh = live("inspect", "slab", "geometry")["result"]["mesh"]
        live("open", "paving", "new_definition", "family=location")
        live("asset", "new", "garden", "family=region", "id=12850", "document=true")
        before = live("status")
        save(before["drafts"])

        # Creating, inspecting and clearing a preview must not write to the project journal.
        journal = root / "state" / "journal.jsonl"
        original = journal.read_bytes()
        transient = live("preview_set", 1, members)["preview_id"]
        live("preview_clear", transient, session=peer, error="conflict")
        assert live("preview_clear", transient)["cleared"] == transient
        live("project", "preview", f"preview_id={transient}", error="conflict")
        preview = live("preview_set", 1, members)
        assert preview["committed"] is False and preview["maps"] == ["garden"]
        assert preview["commit_revision"] == 1 and preview["owner"] == "owner"
        assert [a["name"] for a in preview["assets"]] == ["tile", "slab", "paving", "garden@2"]
        assert preview["base_snapshot"] == before["committed_snapshot"]
        dependencies = {m["draft"]: m["references"] for m in preview["members"]}
        assert dependencies == {"garden":["paving"], "paving":["slab"], "slab":["tile"], "tile":[]}
        key = f'preview_id={preview["preview_id"]}'
        live("project", "preview", key, session=peer, error="conflict")
        live("project", "asset", "family=model", "id=2", key, "view=committed", error="recipe")

        # All four native layers must resolve before any of the member commands are delivered.
        assert asset("texture", 0, key)["indexed"]["palette_rgb24"] == [0, 0x36506E]
        slab = asset("model", 2, key)["model"]
        assert slab["references"] == [{"family": "texture", "id": 0, "present": True}]
        assert slab["texture_bases"] == 1
        paving = asset("location", 1, key)["fields"]
        assert paving["name"] == "Paving" and paving["models"] == [{"id": 2, "type": None}]
        batch = live("project", "assets", "family=model", "ids=[2,0]", 'fields=["model"]', key)
        assert batch["view"] == "preview"
        rows = batch["result"]["items"]
        assert rows[0] == {"id": 2, "asset": {"model": slab}}
        assert rows[1]["id"] == 0 and rows[1]["asset"]["model"]["faces"] == 1
        live("project", "assets", "family=model", "ids=[]", key, error="recipe")
        placed, = placements(key)
        assert placed["definition"] == 1 and placed["definition_resolved"]
        assert placed["shape"] == 10 and placed["anchor"] == [3237, 3232]
        audit = live("inspect", "garden", "audit", key)["result"]
        assert audit["placements"] == audit["sampled_objects"] == 1 and not audit["outside_vertices"], audit
        assert live("inspect", "garden", "validate", key)["result"]["valid"]
        blue = capture(key)
        assert not placements()
        assert live("status")["drafts"] == before["drafts"]
        assert journal.read_bytes() == original

        # Change only the texture. The original handle should refresh both its decoded assets
        # and the rendered scene, without blessing the stale commit request.
        live("apply", "tile", before["drafts"]["tile"]["revision"], "fill", "colour=[160,51,31,255]")
        refreshed = live("project", "preview", key)
        assert refreshed["preview_id"] == preview["preview_id"]
        assert refreshed["candidate_snapshot"] != preview["candidate_snapshot"]
        assert refreshed["members"][-1]["revision"] == preview["members"][-1]["revision"] + 1
        assert asset("texture", 0, key)["indexed"]["palette_rgb24"] == [0, 0xA0331F]
        red = capture(key)
        assert red != blue, "Texture edit was not visible in the linked map"
        assert placements(key) == [placed]
        live("commit_set", 1, members, error="conflict")
        pending = live("status")
        assert pending["commit_revision"] == 1
        assert pending["committed_snapshot"] == before["committed_snapshot"]
        assert not placements()
        assert not live("project", "list", "family=location", "view=committed", "name=Paving")["result"]["assets"]

        save(pending["drafts"])
        commit = live("--id", "commit-scene", "commit_set", 1, members, "--compact")
        assert commit["candidate_snapshot"] == refreshed["candidate_snapshot"]
        assert commit["commit_revision"] == 2 and commit["total_assets"] == 5
        assert commit["staged_steps"] == 4 and commit["assets"] == refreshed["assets"]
        live("project", "preview", key, error="conflict")
        assert asset("location", 1, "view=committed")["fields"] == paving
        assert placements() == [placed] and capture() == red

    # A restart keeps committed data and receipts only. The preview is ephemeral.
    with serve(forge, root, env):
        assert live("status")["committed_snapshot"] == commit["candidate_snapshot"]
        assert placements() == [placed] and capture() == red
        live("project", "preview", key, error="conflict")
        full = live("--id", "commit-scene", "commit_set", 1, members)
        assert full["assets"][0]["name"] == "previous" and full["assets"][1:] == commit["assets"]

    assert source == {p.name: p.read_bytes() for p in cache.iterdir()}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    with tempfile.TemporaryDirectory(prefix="forge-scenes-") as tmp:
        check(parser.parse_args().forge.resolve(), Path(tmp))
