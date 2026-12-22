"""Exercise document reuse and layered reads using independent Forge CLI processes."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

from live_shared_documents import serve


def make_cache(root):
    # A single raw config sector. The NPC at slot 0 references model 0.
    def u24(n):
        return n.to_bytes(3, "big")

    def header(name, data):
        key = 0
        for letter in name.upper():
            key = (key * 61 + ord(letter) - 32) & 0xffffffff
        return key.to_bytes(4, "big") + u24(len(data)) * 2

    data = bytes([0, 1, 1, 1, 0, 0, 0])
    index = bytes([0, 1, 0, 5])
    body = b"\0\2" + header("npc.dat", data) + header("npc.idx", index) + data + index
    archive = u24(len(body)) * 2 + body
    sector = bytes([0, 2, 0, 0, 0, 0, 0, 1]) + archive
    root.mkdir()
    (root / "main_file_cache.dat").write_bytes(bytes(520) + sector.ljust(520, b"\0"))
    (root / "main_file_cache.idx0").write_bytes(bytes(12) + u24(len(archive)) + u24(1))
    for i in range(1, 5):
        (root / f"main_file_cache.idx{i}").touch()


def check(forge, root):
    cache = root / "cache"
    make_cache(cache)
    before = {p.name: p.read_bytes() for p in cache.iterdir()}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(token, *args, error=None):
        client = dict(env)
        if token:
            client["ELDORIA_FORGE_SESSION"] = token
        run = subprocess.run([forge, "live", *map(str, args)], env=client, text=True,
                             capture_output=True, timeout=15, check=False)
        if not run.stdout:
            raise AssertionError((args, run.stderr))
        reply = json.loads(run.stdout)
        if run.returncode != int(error is not None) or reply["ok"] != (error is None):
            raise AssertionError((args, reply))
        if error and reply["category"] != error:
            raise AssertionError((args, reply))
        return reply

    with serve(forge, root, env):
        owner = live(None, "join", "owner")["session"]
        peer = live(None, "join", "builder")["session"]
        asset = ["project", "asset", "family=npc", "id=0"]
        uses = ["project", "uses", "family=model", "id=0", "search_family=npc", "last=0"]
        target = ["definition", "family=npc", "id=0", "shared=true", "document=true"]
        original = live(peer, *asset)["result"]
        assert original["fields"]["modelIds"] == [0]
        assert live(peer, "project", "list", "family=npc")["result"]["assets"][0]["id"] == 0
        assert live(peer, "status")["active_documents"] == 0
        opened = live(owner, "open", "actor", *target)
        linked = live(peer, "open", "via-browser", *target)
        assert linked["draft"] == "actor" and linked["reused"] and not opened["reused"]
        assert linked["document_id"] == opened["document_id"]
        live(peer, "apply", linked["draft"], 0, "definition.set", 'fields={"name":"Scout","modelIds":[]}')
        assert live(owner, "status")["active_documents"] == 1
        live(owner, "save_document", "actor", 0, error="conflict")
        working = live(owner, *asset)
        assert working["result"]["fields"]["name"] == "Scout" and not working["diagnostics"], working
        assert not live(owner, *uses)["result"]["usages"]
        assert live(owner, *uses, "view=source")["result"]["coverage"] == "partial"
        live(owner, "save_document", "actor", 1)
        for layer in ("committed", "source"):
            assert live(peer, *asset, f"view={layer}")["result"] == original
        live(peer, *asset, "view=unknown", error="recipe")

    with serve(forge, root, env):
        resumed = live(peer, "open", "resumed", *target)
        assert resumed["revision"] == 2 and resumed["document_id"] == opened["document_id"]
        assert live(owner, *asset)["result"] == working["result"]
        live(peer, "undo", "actor", 2)
        assert live(owner, *asset)["result"] == original
        assert live(peer, *uses)["result"]["usages"][0]["source"]["id"] == 0
        live(peer, "redo", "actor", 3)
        assert live(owner, *asset)["result"] == working["result"]
        live(owner, "discard_document", "actor", 4, error="conflict")
        def diff(draft, basis):
            return live(peer, "inspect", draft, "definition_original", f"basis={basis}")["result"]

        delta = diff("actor", "draft")
        assert delta["modified"] and delta["original"] == original["fields"]
        assert delta["current"] == working["result"]["fields"]
        live(peer, "reset_definition", "actor", 3, error="conflict")
        for invalid in ('fields=[]', 'fields=["name","name"]', 'fields=["name","bad"]',
                        'fields=[1]', 'basis=unknown'):
            live(peer, "reset_definition", "actor", 4, invalid, error="recipe")
        assert diff("actor", "draft") == delta
        live(peer, "reset_definition", "actor", 4, 'fields=["name"]')
        assert diff("actor", "draft")["current"] == {**original["fields"], "modelIds": []}
        live(peer, "undo", "actor", 5)
        assert diff("actor", "draft") == delta
        live(peer, "redo", "actor", 6)
        live(peer, "reset_definition", "actor", 7)
        assert not diff("actor", "draft")["modified"]
        assert live(owner, *asset)["result"] == original
        live(owner, "apply", "actor", 8, "definition.set", 'fields={"name":"Guide"}')
        live(owner, "deliver", "actor", 9)
        assert live(owner, *asset, "view=committed")["result"]["fields"]["name"] == "Guide"

    with serve(forge, root, env):
        new = live(peer, "open", "followup", *target)
        assert not new["reused"]
        assert not diff("followup", "draft")["modified"]
        assert diff("followup", "source")["modified"]
        live(peer, "reset_definition", "followup", 0, "basis=source")
        assert live(peer, *asset)["result"] == original
        # The same config member now has a committed name and a restored working name.
        member = ["index=0", "file=2", "member=0"]
        for view in ("source", "working", "committed"):
            args = [*member, f"view={view}"]
            read = live(peer, "project", "binary", *args)
            payload = bytes(read["result"]["bytes"])
            assert (b"Guide" in payload) == (view == "committed"), (view, payload)
            destination = root / (view + ".bin")
            live(peer, "asset", "export", "-", "family=binary", *args,
                 f"project_revision={read['project_revision']}", f"output={destination}")
            assert destination.read_bytes() == payload
        live(peer, "reset_definition", "followup", 1)
        assert not diff("followup", "draft")["modified"]
        assert live(peer, *asset)["result"]["fields"]["name"] == "Guide"
    assert {p.name: p.read_bytes() for p in cache.iterdir()} == before


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-project-") as directory:
        check(args.forge.resolve(), Path(directory))
