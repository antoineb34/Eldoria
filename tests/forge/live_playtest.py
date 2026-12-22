"""Check authenticated playtest routing, the CLI envelope and player tick polling."""
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile

from live_shared_documents import serve


def check(forge, root):
    cache = root / "cache"
    cache.mkdir()
    for suffix in ("dat", "idx0", "idx1", "idx2", "idx3", "idx4"):
        (cache / f"main_file_cache.{suffix}").touch()
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def run(*args, error=None):
        child = subprocess.run([forge, "live", *args], env=env, capture_output=True, timeout=15)
        assert child.returncode == int(error is not None), (args, child.stdout, child.stderr)
        result = json.loads(child.stdout or child.stderr)
        if error:
            assert result["category"] == error, (args, result)
        return result

    with serve(forge, root, env):
        run("playtest", "list", error="conflict")
        env["ELDORIA_FORGE_SESSION"] = "invalid"
        run("playtest", "list", error="conflict")
        env["ELDORIA_FORGE_SESSION"] = run("join", "owner")["session"]
        before = run("status")
        # A standalone Forge service can author content but cannot create
        # a screen or drive ElForge. It must report that fact explicitly.
        refusal = run("playtest", "start", "profile=melee", "near_npc=2", error="target")
        assert "ElForge" in refusal["message"] and refusal["request_id"], refusal
        for args in [
            ("playtest", "inspect", "tab=1", "session=override"),
            ("playtest", "start", "op=deliver"),
            ("playtest", "start", "action=attack"),
            ("playtest", "start", "id=override"),
            ("playtest", "attack", "npc=1", "npc=2"),
            ("playtest", "capture", "tab=1"),
            ("playtest", "wait", "tab=1", "after=3", "timeout_ms=0"),
            ("playtest", "wait", "tab=1", "after=3", "timeout_ms=30001"),
            ("playtest", "wait", "tab=1", "after=-1"),
            ("playtest", "wait", "tab=1", "after=0", "extra=true"),
            ("--async", "playtest", "start"),
            ("--id", "bad", "playtest", "list"),
            ("--generation", "2", "playtest", "start"),
        ]:
            run(*args, error="recipe")
        after = run("status")
        for field in ("change", "commit_revision", "committed_snapshot", "drafts"):
            assert before[field] == after[field], field


@contextmanager
def exchange(forge, root, args):
    """Inspect the real wire envelope without requiring a graphical test host."""
    path = root / "mock.sock"
    path.unlink(missing_ok=True)
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(path), "ELDORIA_FORGE_SESSION": "fixture"}
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as listener:
        listener.bind(str(path))
        listener.listen(1)
        listener.settimeout(5)
        with subprocess.Popen([forge, "live", *args], env=env, stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE) as proc:
            with listener.accept()[0] as peer:
                peer.settimeout(5)
                yield proc, peer


def check_transport(forge, root):
    envelope = {"op": "playtest", "session": "fixture"}

    def call(args, expected, replies, *, error=None, attachment=b""):
        with exchange(forge, root, args) as (proc, peer):
            with peer.makefile("rb") as data:
                for reply in replies:
                    length, binary = struct.unpack("!II", data.read(8))
                    assert not binary and json.loads(data.read(length)) == {**envelope, **expected}
                    if reply is None:
                        peer.shutdown(socket.SHUT_RDWR)
                        break
                    payload = json.dumps(reply).encode()
                    peer.sendall(struct.pack("!II", len(payload), len(attachment)) + payload + attachment)
            out, err = proc.communicate(timeout=5)
            assert proc.returncode == int(error is not None), (args, out, err)
            result = json.loads(out or err)
            if error:
                assert result["category"] == error, result
            return result

    call(["playtest", "list"], {"action": "list"}, [{"ok": True, "tabs": []}])
    start = ["--id", "test-a", "playtest", "start", "profile=melee", "near_npc=2", "working=true"]
    expected = {"action": "start", "profile": "melee", "near_npc": 2, "working": True, "id": "test-a"}
    lost = call(start, expected, [None], error="io")
    assert lost["request_id"] == "test-a"
    result = call(start, expected, [{"ok": True, "tab": 7}])
    assert result["tab"] == 7 and result["request_id"] == "test-a"
    call(["--id", "attack-1", "playtest", "attack", "tab=7", "npc=23", "generation=4"],
         {"action": "attack", "id": "attack-1", "tab": 7, "npc": 23, "generation": 4},
         [{"ok": True, "state": "queued", "sequence": 5}])
    call(["--id", "camera-1", "playtest", "camera", "tab=7", "orbit_yaw=0.65", "orbit_pitch=0.55", "distance=12"],
         {"action": "camera", "id": "camera-1", "tab": 7, "orbit_yaw": 0.65, "orbit_pitch": 0.55, "distance": 12},
         [{"ok": True, "camera_updated": True}])
    png = root / "game-frame.png"
    args = ["playtest", "capture", "--png", png, "tab=7"]
    capture = {"action": "capture", "tab": 7}
    # PNG data is opaque to the CLI. Only the attachment reaches the file.
    raw = b"\x89PNG\r\n\x1a\n\x00fixture"
    call(args, capture, [{"ok": True}], attachment=raw)
    call(args, capture, [{"ok": True}], error="operation")
    assert png.read_bytes() == raw
    args = ["playtest", "wait", "tab=7", "after=15"]
    events = {"action": "events", "tab": 7, "since": 15}
    view = {"ok": True, "tick": 15, "paused": False}
    new = {**view, "tick": 16, "events": [{"sequence": 5}]}
    assert call(args, events, [view, new]) == new
    call(args, events, [{**view, "paused": True}], error="conflict")
    call(args, events, [{"ok": False, "category": "target"}], error="target")
    call([*args, "timeout_ms=50"], events, [view], error="timeout")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    binary = parser.parse_args().forge.resolve()
    with tempfile.TemporaryDirectory(prefix="forge-playtest-") as directory:
        check(binary, Path(directory))
        check_transport(binary, Path(directory))
