"""Inspect native 317 specialists and binary ranges, export, and round-trip browser aliases."""

import argparse
import gzip
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile

from live_npc import make_cache
from live_shared_documents import serve


def check(forge, root):
    def widget(widget_id, kind, width, height):
        return struct.pack(">HBBHHHBBBB", widget_id, kind, 0, 0, width, height, 0, 0, 0, 0)

    widgets = (struct.pack(">H", 2) + widget(0, 0, 100, 32) + struct.pack(">HBHHhh", 80, 0, 1, 1, -2, 3)
               + struct.pack(">HH", 65535, 0) + widget(1, 8, 40, 12) + b"Caf\xe9\n")
    # Member 0 spans multiple sectors. Each glyph in member 1 is a single opaque pixel.
    index = bytes(5) + bytes([0, 0, 0, 1, 0, 1, 0]) * 256
    title = {"index.dat": index, "p11_full.dat": bytes(2) + bytes([1]) * 256}
    # Store an RMID wrapper so normalized export differs from the original payload.
    events = bytes([0, 0x90, 60, 80, 12, 0x80, 60, 0, 0, 0xff, 0x2f, 0])
    song = b"MThd" + struct.pack(">IHHH", 6, 0, 1, 96) + b"MTrk" + struct.pack(">I", len(events)) + events
    riff = b"RMIDdata" + struct.pack("<I", len(song)) + song
    wrapped = b"RIFF" + struct.pack("<I", len(riff)) + riff

    cache = root / "cache"
    records = {}
    for stem in ("mes", "mesanim"):
        records[stem + ".dat"] = bytes([0, 1, 0])
        records[stem + ".idx"] = bytes([0, 1, 0, 1])
    triangle = make_cache(cache, extra_configs={1: title, 3: {"data": widgets}},
                          extra_definitions=records, midi_files=[wrapped])
    before = {p.name: p.read_bytes() for p in cache.iterdir()}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def invoke(*args, error=None):
        run = subprocess.run([forge, *map(str, args)], env=env, text=True,
                             capture_output=True, timeout=25, check=False)
        assert run.returncode == int(error is not None), (args, run.stdout, run.stderr)
        reply = json.loads(run.stdout or run.stderr)
        if error:
            assert not reply.get("ok") and (error is True or reply["category"] == error), (args, reply)
        return reply

    def live(*args, **kwargs):
        reply = invoke("live", *args, **kwargs)
        assert reply.get("ok", False) == (not kwargs.get("error")), (args, reply)
        return reply

    def project(*args, **kwargs):
        return live("project", *args, **kwargs).get("result")

    def export(family, path, *args, **kwargs):
        return live("asset", "export", "-", f"family={family}", *args, f"output={path}", **kwargs)

    with serve(forge, root, env):
        env["ELDORIA_FORGE_SESSION"] = live("join", "owner")["session"]
        for family in ("message", "message_animation"):
            selector = [f"family={family}", "id=0"]
            assert not project("asset", *selector)["fields"]
            path = root / (family + ".bin")
            export(family, path, "id=0")
            assert path.read_bytes() == bytes([0])
            live("asset", "copy", "empty", *selector, error="recipe")
            live("asset", "new", "empty", selector[0], error="recipe")

        parent = project("asset", "family=widget", "id=0", "dump=true")
        assert parent["children"] == [{"id": 1, "index": 0, "x": -2, "y": 3, "present": True}], parent
        assert "Café" in parent["dump"] and "pos=-2,3" in parent["dump"]
        child = project("list", "family=widget", "name=CAF")["assets"][0]
        assert child["name"] == "Café" and child["catalog_key"] == "index/0/archive/3/interfaces/1"
        use = project("uses", "family=widget", "id=1", "search_family=widget")["usages"][0]
        assert use["source"]["id"] == 0 and use["fields"] == ["children"]
        project("asset", "family=widget", "id=0", "project_revision=555", error="conflict")

        font = project("list", "family=font", "name=P11")["assets"][0]
        assert font["id"] == 1 and font["catalog_key"] == "index/0/archive/1/file/1"
        metrics = project("asset", "family=font", "id=1", "limit=1")
        assert metrics["glyph_count"] == 256 and metrics["line_height"] == metrics["next_offset"] == 1
        pixel = project("asset", "family=font", "id=1", "glyph=65")["glyph"]
        assert pixel["character"] == 65 and pixel["alpha"] == [255], pixel
        project("asset", "family=font", "id=1", "glyph=256", error="recipe")

        midi = project("asset", "family=midi", "id=0")
        assert midi["track_count"] == 1 and midi["tracks"][0]["event_count"] == 3
        assert midi["normalized_bytes"] == len(song) and midi["division"] == 96 and midi["total_ticks"] == 12
        page = project("asset", "family=midi", "id=0", "track=0", "offset=1", "limit=1")
        assert page["next_offset"] == 2 and page["events"][0]["tick"] == 12
        assert page["events"][0]["message"] == [0x80, 60, 0]
        output = root / "song.mid"
        export("midi", output, "id=0", "project_revision=555", error="conflict")
        export("midi", output, "id=0", "format=wav", error="recipe")
        assert not output.exists()
        export("midi", output, "id=0")
        assert output.read_bytes() == song
        export("binary", output, "index=3", "file=0", error=True)
        assert output.read_bytes() == song

        assert project("binary", "index=0", "limit=2")["next_first"] == 2
        archive = project("binary", "index=0", "file=2", "payload=archive", "limit=1")
        assert archive["members"][0]["name_hint"] == "npc.dat" and archive["next_first"] == 1
        member = ["index=0", "file=2", "member=0"]
        assert project("binary", *member)["bytes"][:2] == [0, 2]
        project("binary", *member, "project_revision=555", error="conflict")
        project("binary", *member, "offset=6666", error="operation")
        part = project("binary", "index=0", "file=1", "member=0", "offset=460", "length=80", "view=source")
        provenance = part["provenance"]
        assert provenance["mapping"] == "exact" and len(provenance["segments"]) == 2
        data = before["main_file_cache.dat"]
        raw = b"".join(data[s["physical_offset"]:s["physical_offset"] + s["length"]]
                       for s in provenance["segments"])
        assert raw == bytes(part["bytes"]) == index[460:540]
        model = ["index=1", "file=0"]
        assert list(gzip.decompress(bytes(project("binary", *model)["bytes"][:-2]))) == triangle
        decoded = project("binary", *model, "payload=decoded")
        assert decoded["bytes"] == triangle and decoded["provenance"]["mapping"] == "compressed"
        assert not decoded["provenance"]["segments"]
        native = root / "model.bin"
        export("binary", native, *model, "payload=decoded")
        assert list(native.read_bytes()) == triangle
        dump = root / "dump.txt"
        export("binary", dump, *member, "format=dump", "length=2")
        assert "00000000  00 02  .." in dump.read_text()

    key = invoke(cache, "asset", "midi", 0)["catalog_key"]
    assert key == midi["catalog_key"] == "index/3/midi/0"
    assert invoke(cache, "aliases", "set", key, "Cafe song", "")["changed"]
    invoke(cache, "aliases", "set", key, "Stale", "", error="conflict")
    assert invoke(cache, "aliases", "get", key)["alias"] == "Cafe song"
    assert invoke(cache, "aliases", "set", child["catalog_key"], "Cafe text")["changed"]
    first = invoke(cache, "aliases", "list", "CAFE", 0, 1)
    assert first["next_offset"] == 1 and first["aliases"][0]["key"] == child["catalog_key"]
    last = invoke(cache, "aliases", "list", "CAFE", 1, 1)
    assert last["next_offset"] is None and last["aliases"] == [{"key": key, "alias": "Cafe song"}]
    assert invoke(cache, "aliases", "clear", key, "Cafe song")["changed"]
    assert invoke(cache, "aliases", "get", key)["alias"] == ""
    assert before == {p.name: p.read_bytes() for p in cache.iterdir()}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("forge", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-specialists-") as tmp:
        check(args.forge, Path(tmp))
