"""Exercise NPC occurrences, posed selection and private model editing through Forge."""

import argparse
import gzip
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

from live_shared_documents import serve


def make_cache(root, *, extra_definitions=None, extra_metadata=None, extra_configs=None, midi_files=None):
    """Small 317 cache. Both NPCs use triangle 0, twice in NPC 0's body and once in its head."""
    def u24(n):
        return n.to_bytes(3, "big")

    def archive(members):
        headers = bytearray()
        for name, value in members.items():
            key = 0
            for ch in name.upper():
                key = (key * 61 + ord(ch) - 32) & 0xffffffff
            headers.extend(key.to_bytes(4, "big") + u24(len(value)) * 2)
        body = struct.pack(">H", len(members)) + headers + b"".join(members.values())
        return u24(len(body)) * 2 + body

    # Native triangle at (-8,-8,0), (8,-8,0), (0,8,0). One-byte signed smart
    # deltas carry a bias of 64. The footer names the stream lengths.
    triangle = (bytes([3, 1, 3, 1, 0, 0, 0, 64, 65, 65]) + struct.pack(">H", 5500)
                + bytes([56, 80, 56, 56, 80]) + struct.pack(">HH6B4H", 3, 1, 0, 0, 0, 0, 0, 1, 3, 2, 0, 3))
    compressed = gzip.compress(triangle, mtime=0)
    version = b"\0\1"
    metadata = archive({"model_version": version, "model_crc": struct.pack(">I", zlib.crc32(compressed)),
                        "model_index": b"\0", **(extra_metadata or {})})
    first = bytes([1, 2, 0, 0, 0, 0, 60, 1, 0, 0, 0])
    second = bytes([1, 1, 0, 0, 0])
    # Sequence 0 holds still on frame 7, then translates skin group 0 by +6 on frame 8.
    sequence = struct.pack(">BB6HB", 1, 2, 7, 65535, 1, 8, 65535, 2, 0)
    frames = (struct.pack(">HHBHB", 2, 7, 0, 8, 1) + bytes([1, 70, 1, 1, 1, 1, 1, 0])
              + struct.pack(">4H", 6, 1, 1, 2))
    definitions = archive({"npc.dat": b"\0\2" + first + second,
                           "npc.idx": struct.pack(">HHH", 2, len(first), len(second)),
                           "seq.dat": b"\0\1" + sequence,
                           "seq.idx": struct.pack(">HH", 1, len(sequence)),
                           **(extra_definitions or {})})
    configs = [b"\0", b"\0", definitions, b"\0", b"\0", metadata, archive({})]
    for archive_id, members in (extra_configs or {}).items():
        configs[archive_id] = archive(members)
    root.mkdir()
    data = bytearray(520)
    for index, files in enumerate([configs, [compressed + version], [frames], midi_files or [], []]):
        entries = bytearray()
        for file_id, payload in enumerate(files):
            entries.extend(u24(len(payload)) + u24(len(data) // 520))
            for chunk, start in enumerate(range(0, len(payload), 512)):
                end = start + 512
                following = len(data) // 520 + 1 if end < len(payload) else 0
                data.extend(struct.pack(">HH", file_id, chunk) + u24(following) + bytes([index + 1]))
                data.extend(payload[start:end].ljust(512, b"\0"))
        (root / f"main_file_cache.idx{index}").write_bytes(entries)
    (root / "main_file_cache.dat").write_bytes(data)
    return list(triangle)


def check(forge, root):
    cache = root / "cache"
    triangle = make_cache(cache)
    before = {p.name: p.read_bytes() for p in cache.iterdir()}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(*args, error=None):
        run = subprocess.run([forge, "live", *map(str, args)], env=env, text=True,
                             capture_output=True, timeout=25, check=False)
        assert run.returncode == int(error is not None) and run.stdout, (args, run.stdout, run.stderr)
        reply = json.loads(run.stdout)
        if error:
            assert not reply["ok"] and (error is True or reply["category"] == error), (args, reply)
        else:
            assert reply["ok"], (args, reply)
        return reply

    def npc(npc_id, *options, **kwargs):
        return live("project", "npc", f"id={npc_id}", *options, **kwargs)

    batch = root / "finish.json"

    def select_and_recolor(target):
        commands = [
            {"type": "select_geometry", "save_as": "surface", "element": "face",
             "mesh": target["mesh"], "query": {"type": "ids", "ids": [target["face"]]}},
            {"type": "recolor", "selection": "surface", "color": [0, 0, 0]},
        ]
        batch.write_text(json.dumps(commands), encoding="utf-8")

    def native(npc_id, slot=0, part="body", view="working"):
        return npc(npc_id, f"slot={slot}", f"part={part}", "native=true", f"view={view}")["result"]["native"]["bytes"]

    def link(active, revision):
        draft = live("status")["drafts"]["finish"]
        assert draft["revision"] == revision, draft
        assert draft["npc_link"] == {"id": 0, "part": "body", "model": 0,
                                    "slot": 0, "scope": "private", "active": active}, draft

    with serve(forge, root, env):
        env["ELDORIA_FORGE_SESSION"] = live("join", "owner")["session"]
        capture = 'capture={"view":"front","width":128,"height":128}'
        animation = ["sequence=0", "frame=1"]
        image = root / "scout.png"
        first = live("project", "npc", "--png", image, "id=0", capture, *animation,
                     "slot=0", "face=0", "uses=true", "native=true")
        assert image.read_bytes()[:8] == b"\x89PNG\r\n\x1a\n"
        result = first["result"]
        assert result["pose"]["frame_id"] == 8
        assert [part["model"] for part in result["components"]] == [0, 0]
        assert result["native"]["bytes"] == triangle
        assert result["selection"]["slot"] == 0 and result["selection"]["face"] == 0
        assert result["uses"]["coverage"] == "partial"
        users = {(item["id"], item["part"], item["slot"]) for item in result["uses"]["usages"]
                 if item["family"] == "npc"}
        assert users == {(0, "body", 0), (0, "body", 1), (0, "head", 0), (1, "body", 0)}, users
        assert npc(0, "part=head", "slot=0")["result"]["selection"]["part"] == "head"
        assert npc(0, "slot=1", "face=0")["result"]["selection"]["slot"] == 1
        pose = "pose_id=" + json.dumps(result["pose_id"])
        pick = [capture, *animation, "x=64", "y=64", pose]
        hit = npc(0, *pick)["result"]["selection"]
        assert hit["slot"] == 0 and hit["model"] == 0 and hit["face"] == 0, hit
        assert hit["editable"] == result["selection"]["editable"], hit
        npc(0, *pick, "slot=1", error="conflict")
        revision = f"project_revision={first['project_revision']}"
        target = ["id=0", "part=body", "slot=0", "model=0", revision]
        moved = 'capture={"view":"back","width":128,"height":128}'
        live("npc_model", "stale", *target, pose, moved, *animation, "x=64", "y=64", error="conflict")
        live("npc_model", "old", *target, pose, capture, "sequence=0", "frame=0", "x=64", "y=64", error="conflict")
        live("npc_model", "invalid", *target, 'commands=[{"type":"recolor","selection":"absent","color":[0,0,0]}]',
             error=True)
        assert live("status")["active_documents"] == 0
        opening = ["--id", "open-shape", "npc_model", "finish", *target, *pick]
        opened = live(*opening)
        assert live(*opening) == opened
        link(False, 0)
        assert native(0) == triangle
        live("apply", "finish", 0, "recolor", "selection=missing", "color=[0,0,0]", error=True)
        link(False, 0)
        select_and_recolor(hit["editable"])
        live("batch", "finish", 0, batch)
        active = npc(0, "slot=0", "face=0")["result"]["selection"]
        assert active["draft"] == "finish" and active["editable"]["identity"] == "draft"
        assert active["editable"]["face"] == hit["editable"]["face"]
        link(True, 1)
        changed = live("inspect", "finish", "model_native")["result"]["bytes"]
        assert changed != triangle
        assert native(0) == changed
        assert native(0, slot=1) == native(0, part="head") == native(1) == triangle
        assert native(0, view="committed") == native(0, view="source") == triangle
        assert live("status")["commit_revision"] == 0
        live("npc_model", "late", *target, error="conflict")
        live("undo", "finish", 1)
        link(False, 2)
        assert native(0) == triangle
        live("redo", "finish", 2)
        link(True, 3)
        assert native(0) == changed

    with serve(forge, root, env):
        link(True, 3)
        assert native(0) == changed and native(1) == triangle
        live("deliver", "finish", 2, error="conflict")
        assert live("status")["commit_revision"] == 0
        commit = ["--id", "commit-shape", "deliver", "finish", 3]
        receipt = live(*commit)
        assert receipt["commit_revision"] == 1

    with serve(forge, root, env):
        # The socket worker assigns a new operation number and timing on a retry.
        retry = live(*commit)
        for key in ("request_id", "commit_revision", "candidate_snapshot", "assets"):
            assert retry[key] == receipt[key], (key, receipt, retry)
        assert live("status")["commit_revision"] == 1
        fields = live("project", "asset", "family=npc", "id=0", "view=committed")["result"]["fields"]
        assert fields["modelIds"] == [1, 0] and fields["headModelIds"] == [0], fields
        assert native(0, view="committed") == changed
        assert native(0, slot=1) == native(0, part="head") == native(1) == triangle
        assert native(0, view="source") == triangle

        # The shared path modifies the source model's working document. It
        # cannot affect the separate model already committed to slot 0.
        current = npc(1, "slot=0", "uses=true")
        live("npc_model", "common", "id=1", "part=body", "slot=0", "model=0", "scope=shared",
             f"project_revision={current['project_revision']}")
        common = npc(1, "slot=0", "face=0")["result"]["selection"]
        assert common["draft"] == "common" and common["editable"]["identity"] == "draft"
        assert common["native_copy"] == hit["editable"]
        select_and_recolor(common["editable"])
        live("batch", "common", 0, batch)
        assert native(1) == native(0, slot=1) == native(0, part="head") == changed
        live("undo", "common", 1)
        assert native(1) == native(0, slot=1) == native(0, part="head") == triangle
        assert native(0) == changed

        # A fractional private component must not hide other native content
        # in the working view used by playtest preparation.
        current = npc(0, "slot=1", "face=0")
        live("npc_model", "fractional", "id=0", "part=body", "slot=1", "model=0",
             f"project_revision={current['project_revision']}")
        editable = npc(0, "slot=1", "face=0")["result"]["selection"]["editable"]
        batch.write_text(json.dumps([
            {"type": "select_geometry", "save_as": "surface", "element": "face",
             "mesh": editable["mesh"], "query": {"type": "ids", "ids": [editable["face"]]}},
            {"type": "translate", "selection": "surface", "offset": [0.5, 0, 0]},
        ]), encoding="utf-8")
        live("batch", "fractional", 0, batch)
        partial = live("project", "list", "family=model", "view=working")
        assert any("fractional" in issue and "native integer" in issue
                   for issue in partial["diagnostics"]), partial
        assert native(0, view="committed") == changed
        assert native(1) == triangle
        status = live("status")
        assert status["drafts"]["fractional"]["revision"] == 1
        assert status["commit_revision"] == 1
        saved = live("save_document", "fractional", 1)
        assert saved["document_saved"]
        live("abandon_document", "fractional", 1, error="conflict")
        assert live("abandon_document", "fractional", 2)["removed"]
        assert not live("project", "list", "family=model", "view=working").get("diagnostics")
        assert "fractional" not in live("status")["drafts"]
        assert native(0, view="committed") == changed
        assert live("status")["commit_revision"] == 1
        live("abandon_document", "finish", 3, error="conflict")
    with serve(forge, root, env):
        assert "fractional" not in live("status")["drafts"]
        assert not live("project", "list", "family=model", "view=working").get("diagnostics")
        assert native(0, view="committed") == changed
    assert {p.name: p.read_bytes() for p in cache.iterdir()} == before


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-npc-") as directory:
        check(args.forge.resolve(), Path(directory))
