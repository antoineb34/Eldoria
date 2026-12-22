"""Edit native 317 motion, sample the posed mesh, then reopen the committed assets."""

import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile

from live_npc import make_cache
from live_shared_documents import serve


def check(forge, root):
    cache = root / "cache"
    make_cache(cache)
    source = {p.name: p.read_bytes() for p in cache.iterdir()}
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

    def inspect(name, revision, query, *args):
        reply = live("inspect", name, query, f"revision={revision}", *args)
        assert reply["revision"] == revision, reply
        return reply["result"]

    def sample(name, revision, ms, *args, loop=False):
        return inspect(name, revision, "animation", "model=0", f"time_ms={ms}",
                       f"loop={str(loop).lower()}", *args)

    def picture(name, label, **args):
        path = root / f"{label}.png"
        live("capture", name, path, "style=software_preview", "width=96", "height=96",
             "view=front", "native_animation=" + json.dumps({"model": 0, **args}))
        data = path.read_bytes()
        assert data.startswith(b"\x89PNG\r\n\x1a\n")
        return data

    def write(name, commands):
        path = root / name
        path.write_text(json.dumps(commands), encoding="utf-8")
        return path

    # The synthetic triangle has all three vertices in skin group 0.
    rest = [[-8, -8, 0], [8, -8, 0], [0, 8, 0]]
    right = [[x + 6, y, z] for x, y, z in rest]
    left = [[x - 4, y + 2, z + 3] for x, y, z in rest]

    with serve(forge, root, env):
        env["ELDORIA_FORGE_SESSION"] = live("join", "owner")["session"]
        project = live("status")["project_revision"]
        opening = ["open", "steps", "frame_set", "id=0", "document=true", "shared=true"]
        first = 'commands=[{"type":"set_delay","id":7,"delay":2}]'
        live(*opening, f"project_revision={project+1}", first, error="conflict")
        live(*opening, f"project_revision={project}",
             'commands=[{"type":"delete_frame","id":7}]', error="operation")
        assert "steps" not in live("status")["drafts"]
        opened = live(*opening, f"project_revision={project}", first)
        assert opened["revision"] == 1 and opened["history_cursor"] == 1, opened
        assert sample("steps", 1, 20)["pose"]["vertices"] == rest
        live("undo", "steps", 1)
        assert sample("steps", 2, 20)["pose"]["vertices"] == right
        live("redo", "steps", 2)
        live("apply", "steps", 3, "delete_frame", "id=8", error="operation")

        # Insert a pivot before translation. Frame 8's existing transform must
        # move to slot 1, and its duplicate should be independently editable.
        batch = [
            {"type": "insert_slot", "slot": 0, "transform_type": 0, "groups": []},
            {"type": "assign_groups", "slot": 0, "groups": [0]},
            {"type": "duplicate_frame", "source": 8, "id": 9},
            {"type": "set_delay", "id": 9, "delay": 0},
            {"type": "set_transform", "id": 9, "slot": 1, "components": [-4, 2, 3]},
        ]
        live("batch", "steps", 3, write("batch.json", batch))
        summary = inspect("steps", 4, "summary")
        assert summary["slots"] == [{"type": 0, "groups": [0]}, {"type": 1, "groups": [0]}]
        assert summary["frames"] == [
            {"id": 7, "delay": 2, "transforms": []},
            {"id": 8, "delay": 1, "transforms": [{"slot": 1, "components": [6, 0, 0]}]},
            {"id": 9, "delay": 0, "transforms": [{"slot": 1, "components": [-4, 2, 3]}]},
        ], summary
        # Native stream order is headers, flags, biased signed smarts, delays,
        # skeleton and four big-endian section lengths. Implicit pivots stay absent.
        native = (struct.pack(">HHBHBHB", 3, 7, 0, 8, 2, 9, 2)
                  + bytes([0, 1, 0, 7, 70, 60, 66, 67, 2, 1, 0, 2, 0, 1, 1, 0, 1, 0])
                  + struct.pack(">4H", 9, 4, 4, 3))
        assert bytes(inspect("steps", 4, "frame_native")["bytes"]) == native
        pose = sample("steps", 4, 60)
        assert pose["primary"] == 9 and pose["pose"]["vertices"] == left
        assert pose["duration_ms"] == 80  # Zero frame delay falls back to one client cycle.
        live("apply", "steps", 4, "assign_groups", "slot=1", "groups=[42]")
        live("inspect", "steps", "animation", "revision=5", "model=0", error="target")
        live("undo", "steps", 5)
        assert bytes(inspect("steps", 6, "frame_native")["bytes"]) == native

        live("open", "walk", "definition", "family=sequence", "id=0", "document=true")
        entries = [
            {"primaryFrameId": 7, "secondaryFrameId": None, "duration": 0},
            {"primaryFrameId": 9, "secondaryFrameId": 8, "duration": 3},
            {"primaryFrameId": 8, "secondaryFrameId": None, "duration": 1},
        ]
        live("apply", "walk", 0, "definition.set", "fields=" + json.dumps({"frames": entries, "frameStep": 2}))
        sequence = struct.pack(">BB9HBHB", 1, 3, 7, 65535, 0, 9, 8, 3, 8, 65535, 1, 2, 2, 0)
        assert bytes(inspect("walk", 1, "definition_native")["bytes"]) == sequence
        overlay = ["frame_draft=steps", "frame_revision=6"]
        live("inspect", "walk", "animation", "revision=0", *overlay, error="conflict")
        live("inspect", "walk", "animation", "frame_draft=steps", "frame_revision=5", error="conflict")
        live("inspect", "walk", "animation", *overlay, "project_revision=9999", error="conflict")
        middle = sample("walk", 1, 40, *overlay)
        # Existing frame IDs are already visible through the editor's working
        # view. Explicit overlays also support new, unallocated frame sets.
        assert sample("walk", 1, 40)["pose"] == middle["pose"]
        assert middle["frame_count"] == 3 and middle["loop_start"] == 1
        assert middle["duration_ms"] == 120 and middle["index"] == 1
        assert middle["primary"] == 9 and middle["secondary"] == 8 and middle["delay"] == 0
        assert middle["pose"]["vertices"] == left and middle["pose"]["implicit_pivots"] == 1
        assert middle["transforms"] == [{"slot": 1, "type": 1, "groups": [0], "components": [-4, 2, 3]}]
        assert not middle["secondary_applied"]
        page = sample("walk", 1, 40, *overlay, "offset=1", "limit=1")
        assert page["pose"]["vertices"] == left[1:2] and page["next_offset"] == 2
        assert page["timeline"] == middle["timeline"][1:2]
        assert [(f["primary"], f["secondary"], f["start_ms"], f["end_ms"]) for f in middle["timeline"]] == [
            (7, None, 0, 40), (9, 8, 40, 100), (8, None, 100, 120)]
        assert sample("walk", 1, 39, *overlay)["pose"]["vertices"] == rest
        assert sample("walk", 1, 100, *overlay)["pose"]["vertices"] == right
        end = sample("walk", 1, 120, *overlay)
        assert end["completed"] and end["index"] == 2 and end["time_ms"] == 120
        again = sample("walk", 1, 120, *overlay, loop=True)
        assert not again["completed"] and again["index"] == 1 and again["time_ms"] == 40

        # A stable camera shows the displacement. Sampling the same pose via
        # sequence, frame draft or a sealed revision produces identical pixels.
        source_frames = {"frame_draft": "steps", "frame_revision": 6, "revision": 1}
        middle_image = picture("walk", "middle", time_ms=40, **source_frames)
        assert middle_image != picture("walk", "rest", time_ms=0, **source_frames)
        assert middle_image == picture("steps", "direct", time_ms=60, revision=6)
        assert middle_image == picture("walk", "loop", time_ms=120, loop=True, **source_frames)

        members = write("members.json", [{"draft": "steps", "revision": 6}, {"draft": "walk", "revision": 1}])
        commit = live("commit_set", 0, members)
        assert commit["commit_revision"] == 1 and commit["assets"][0]["frame_ids"] == [7, 8, 9]
        assert sample("walk", 2, 40)["pose"]["vertices"] == left
        assert middle_image == picture("walk", "committed", time_ms=40, revision=2)

    with serve(forge, root, env):
        assert live("status")["commit_revision"] == 1
        assert bytes(inspect("steps", 7, "frame_native")["bytes"]) == native
        assert bytes(inspect("walk", 2, "definition_native")["bytes"]) == sequence
        # A fresh draft reads back the committed sequence and frame set from
        # the project, with no dependency on the sealed draft's preview state.
        live("open", "reopened", "definition", "family=sequence", "id=0")
        replay = sample("reopened", 0, 40)
        assert replay["pose"] == middle["pose"] and replay["timeline"] == middle["timeline"]
        assert not replay["historical"]
        live("inspect", "walk", "animation", "frame_draft=steps", "frame_revision=7", error="conflict")

        # A linearly interpolated clip can be previewed as a model clip. It
        # cannot be implicitly flattened into native frame-set bytes.
        live("asset", "new", "mesh", "family=model", "primitive=cube", "name=Block", "size=[8,8,8]")
        track = {"clip": "Bend", "node": "Root", "property": "translation"}
        live("batch", "mesh", 1, write("clip.json", [
            {"type": "select_geometry", "save_as": "skin", "mesh": "Block", "element": "vertex",
             "query": {"type": "all"}},
            {"type": "animation_create_skeleton", "name": "Rig"},
            {"type": "animation_add_joint", "skeleton": "Rig", "name": "Root"},
            {"type": "animation_bind_skin", "node": "Block", "skeleton": "Rig"},
            {"type": "animation_assign_weights", "node": "Block", "vertices": "skin",
             "weights": [{"joint": "Root", "weight": 1}]},
            {"type": "animation_create_clip", "name": "Bend"},
            {"type": "animation_add_track", "track": track, "interpolation": "linear"},
            {"type": "animation_add_keyframe", "track": track, "key": {"time": 0, "value": [0, 0, 0, 0]}},
            {"type": "animation_add_keyframe", "track": track, "key": {"time": 0.08, "value": [4, 0, 0, 0]}},
        ]))
        assert "animation_clip" in live("inspect", "mesh", "animation", error="target")["message"]
        assert "compile-animation" in live("inspect", "mesh", "frame_native", error="target")["message"]
        refused = live("inspect", "mesh", "clip_native", "revision=2", "clip=Bend", "binding=0", error="compilation")
        assert "stepped translation" in refused["message"]
        capture = root / "clip.png"
        live("capture", "mesh", capture, "style=software_preview", "width=64", "height=64",
             "animation_clip=Bend", "animation_time_ms=40")
        assert capture.read_bytes().startswith(b"\x89PNG\r\n\x1a\n")

        # Overlay a new provisional frame and keep a secondary frame from
        # the project. Allocation during commit resolves only the new ID.
        live("asset", "new", "hop", "family=frame_set")
        live("batch", "hop", 0, write("hop.json", [
            {"type": "insert_slot", "slot": 0, "transform_type": 1, "groups": [0]},
            {"type": "create_frame", "id": 42, "delay": 2},
            {"type": "set_transform", "id": 42, "slot": 0, "components": [6, 0, 0]},
        ]))
        live("asset", "new", "jump", "family=sequence")
        entry = {"primaryFrameId": 42, "secondaryFrameId": 7, "duration": 0}
        live("apply", "jump", 0, "definition.set", "fields=" + json.dumps({"frames": [entry]}))
        live("inspect", "jump", "animation", "revision=1", error="target")
        draft = sample("jump", 1, 0, "frame_draft=hop", "frame_revision=1")
        assert draft["primary"] == 42 and draft["secondary"] == 7 and draft["pose"]["vertices"] == right
        entry["primaryFrameId"] = {"ref": "hop", "kind": "frame", "ordinal": 0}
        command = {"type": "definition.set", "fields": {"frames": [entry]}}
        members = write("allocate.json", [{"draft": "jump", "revision": 1, "commands": [command]},
                                           {"draft": "hop", "revision": 1}])
        receipt = live("commit_set", 1, members)
        assigned, sequence_id = receipt["assets"][-2:]
        assert assigned["frame_ids"] == [0] and sequence_id["name"] == "jump"
        sealed = sample("jump", 2, 0)
        assert sealed["historical"]
        assert inspect("hop", 2, "summary")["frame_ids"] == [0]
        assert sample("hop", 2, 0)["primary"] == 0
        assert bytes(inspect("hop", 2, "frame_native")["bytes"])[2:4] == b"\0\0"
        assert sealed["primary"] == 0 and sealed["secondary"] == 7 and sealed["pose"] == draft["pose"]
        live("compensate", 2)
        assert sample("jump", 2, 0)["pose"] == sealed["pose"]

    with serve(forge, root, env):
        # Compensated sequences preserve the dependency snapshot of their
        # original commit even though the project no longer contains frame 0.
        assert live("status")["commit_revision"] == 3
        assert sample("jump", 2, 0)["timeline"] == sealed["timeline"]
        assert sample("hop", 2, 0)["primary"] == 0
        assert middle_image == picture("walk", "reopened", time_ms=40, revision=2)
        assert sample("walk", 2, 40)["pose"] == middle["pose"]

    assert {p.name: p.read_bytes() for p in cache.iterdir()} == source


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-animation-") as directory:
        check(args.forge.resolve(), Path(directory))
