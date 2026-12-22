"""Two Forge CLI clients editing one managed document through the live socket."""

import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import select
import subprocess
import tempfile


@contextmanager
def serve(forge, root, env, project=None):
    command = [forge, "live", "serve", root / "cache", root / "state", "owner"]
    if project is not None:
        command.append(project)
    with subprocess.Popen(command, env=env, stdout=subprocess.PIPE, text=True) as process:
        try:
            if not select.select([process.stdout], [], [], 15)[0]:
                raise TimeoutError("Timed out starting Forge")
            if not process.stdout.readline().startswith("Forge listening at "):
                raise RuntimeError("Forge stopped before it opened the live socket")
            yield
        finally:
            process.terminate()
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                raise
        if process.returncode != 0:
            raise RuntimeError(f"Forge stopped with status {process.returncode}")


def check(forge, root, family):
    # Neither a blank image nor a new frame set needs an existing native record.
    source = root / "cache"
    source.mkdir()
    for suffix in ("dat", "idx0", "idx1", "idx2", "idx3", "idx4"):
        (source / f"main_file_cache.{suffix}").touch()
    before = {p.name: p.read_bytes() for p in source.iterdir()}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(session, *args, error=None):
        client = dict(env)
        if session:
            client["ELDORIA_FORGE_SESSION"] = session
        run = subprocess.run([forge, "live", *map(str, args)], env=client, text=True,
                             stdout=subprocess.PIPE, timeout=15, check=False)
        reply = json.loads(run.stdout)
        if run.returncode != int(error is not None) or reply["ok"] != (error is None):
            raise AssertionError((args, reply))
        if error and reply["category"] != error:
            raise AssertionError((args, reply))
        return reply

    if family == "image":
        target = ["new", "width=2", "height=2", 'destination={"type":"texture"}']
        initial = [{"type": "fill", "selection": "all", "colour": [255, 0, 0, 255]}]
        edit = ["fill", "selection=all", "colour=[0,255,0,255]"]
        unsaved = ["fill", "selection=all", "colour=[255,0,0,255]"]
        # Four opaque pixels at index 1 in a 2x2 row-major green image.
        golden = {"data": [0, 0, 1, 1, 1, 1],
                  "index": [0, 2, 0, 2, 2, 0, 255, 0, 0, 0, 0, 2, 0, 2, 0]}
    else:
        target = ["frame_set"]
        initial = [{"type": "insert_slot", "slot": 0, "transform_type": 1, "groups": [0]},
                   {"type": "create_frame", "id": 0, "delay": 1},
                   {"type": "set_transform", "id": 0, "slot": 0, "components": [5, 0, 0]}]
        edit = ["set_delay", "id=0", "delay=3"]
        unsaved = ["set_delay", "id=0", "delay=1"]
        # One frame, one X translation (+5), delay 3, one skeleton slot and group.
        golden = {"bytes": [0, 1, 0, 0, 1, 1, 69, 3, 1, 1, 1, 0, 0, 3, 0, 1, 0, 1, 0, 1]}

    def native(session, revision):
        reply = live(session, "inspect", family, family + "_native")
        result = reply["result"]
        assert reply["revision"] == result["revision"] == revision, reply
        return {key: result[key] for key in golden}

    commands = root / "initial.json"
    commands.write_text(json.dumps(initial), encoding="utf-8")
    with serve(forge, root, env):
        owner = live(None, "join", "owner")["session"]
        peer = live(None, "join", "collaborator")["session"]
        opened = live(owner, "open", family, *target, "shared=true", "document=true")
        assert opened["shared"] and opened["document_managed"] and opened["document_dirty"], opened
        live(owner, "batch", family, 0, commands)
        live(owner, "save_document", family, 1)
        baseline = native(peer, 2)
        assert baseline != golden

        changed = live(peer, "apply", family, 2, *edit)
        assert changed["document_dirty"] and changed["document_collaborator_edited"], changed
        assert native(owner, 3) == golden
        live(owner, "apply", family, 2, *edit, error="conflict")
        live(peer, "save_document", family, 3, error="conflict")
        live(peer, "deliver", family, 3, error="conflict")
        live(peer, "discard_document", family, 3, error="conflict")
        live(owner, "discard_document", family, 3, error="conflict")
        live(owner, "undo", family, 3, error="conflict")
        live(peer, "undo", family, 3)
        assert native(owner, 4) == baseline
        live(peer, "redo", family, 4)
        saved = live(owner, "save_document", family, 5)
        assert saved["document_saved"] and not saved["document_dirty"], saved
        assert native(peer, 6) == golden
        live(owner, "apply", family, 6, *unsaved)
        assert native(peer, 7) == baseline

    # Reconnect with the original tokens. Recover the working copy first, then
    # discard only the owner's unsaved edit to restore the earlier checkpoint.
    with serve(forge, root, env):
        recovered = live(peer, "inspect", family)["result"]
        assert recovered["owner"] == "owner" and recovered["shared"], recovered
        assert recovered["document_saved"] and recovered["document_dirty"], recovered
        assert recovered["transaction_authors"] == ["owner", "collaborator", "owner"], recovered
        assert native(owner, 7) == baseline
        restored = live(owner, "discard_document", family, 7)
        assert not restored["document_dirty"] and not restored["can_redo"], restored
        assert native(peer, 8) == golden
        live(peer, "undo", family, 8)
        assert native(owner, 9) == baseline
        live(owner, "discard_document", family, 9, error="conflict")
        live(peer, "redo", family, 9)
        live(owner, "save_document", family, 10)
        assert native(peer, 11) == golden

        live(peer, "history_policy", family, 11, "policy=collaborative", error="conflict")
        policy = live(owner, "history_policy", family, 11, "policy=owner_only")
        assert policy["history_policy"] == "owner_only" and policy["revision"] == 12, policy
        live(peer, "undo", family, 12, error="conflict")
        for action in (["expand_world", "regions=[13107]"], ["reservations", "enabled=true"],
                       ["reserve_region", "region=13107", "assignee=collaborator"]):
            live(peer, action[0], family, 12, *action[1:], error="conflict")
            live(owner, action[0], family, 12, *action[1:], error="target")
        assert native(owner, 12) == golden

        private = live(owner, "open", "private", *target, "document=true")
        assert private["document_managed"] and not private["shared"], private
        live(peer, "batch", "private", 0, commands, error="conflict")
        live(owner, "discard_document", "private", 0)
        temporary = live(owner, "open", "abandoned", *target, "document=true", "shared=true")
        assert temporary["revision"] == 0
        live(owner, "batch", "abandoned", 0, commands)
        live(owner, "save_document", "abandoned", 1)
        live(peer, "apply", "abandoned", 2, *edit)
        live(peer, "abandon_document", "abandoned", 3, error="conflict")
        live(owner, "abandon_document", "abandoned", 2, error="conflict")
        live(owner, "discard_document", "abandoned", 3, error="conflict")
        assert live(owner, "abandon_document", "abandoned", 3)["removed"]
        assert "abandoned" not in live(owner, "status")["drafts"]
        live(peer, "open", "unauthorized", "world", "regions=[13107]", "shared=true", error="conflict")
    assert {p.name: p.read_bytes() for p in source.iterdir()} == before


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    parser.add_argument("family", choices=("image", "frame"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-doc-") as directory:
        check(args.forge.resolve(), Path(directory), args.family)
