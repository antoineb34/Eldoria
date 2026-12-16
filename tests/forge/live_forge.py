"""Exercise the live workflow through ordinary Forge CLI invocations."""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import socket
import struct
import stat
import subprocess
import sys
import tempfile
import time


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_json(path, value):
    path.write_text(json.dumps(value, separators=(",", ":")), encoding="utf-8")


def check(forge, source, root):
    endpoint = root / "live.sock"
    state = root / "state"
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(endpoint)}
    env.pop("ELDORIA_FORGE_SESSION", None)
    diagnostics_dir = state / "diagnostics"

    def diagnostics(*args):
        return json.loads(subprocess.check_output(
            [forge, "diagnostics", *map(str, args), "--state", str(state), "--json"], env=env, timeout=30))

    def observer_capture():
        payload = json.dumps({"op": "capture", "draft": "camp", "client": "elforge-observer",
                              "trigger": "draft-refresh",
                              "capture": {"region": 12850, "plane": 0, "view": "orbit",
                                          "width": 192, "height": 144}}).encode()
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
            connection.settimeout(30)
            connection.connect(str(endpoint))
            connection.sendall(struct.pack("!II", len(payload), 0) + payload)
            with connection.makefile("rb") as stream:
                size, attached = struct.unpack("!II", stream.read(8))
                assert attached == 0
                return json.loads(stream.read(size))["operation"]

    def standalone(cache, *args):
        standalone_env = {**env, "ELDORIA_FORGE_DIAGNOSTICS_DIR": str(diagnostics_dir),
                          "ELDORIA_FORGE_DIAGNOSTICS_AGENT": "world-builder"}
        return json.loads(subprocess.check_output([forge, str(cache), *map(str, args)], env=standalone_env, timeout=90))

    def live(*args, session=None, fail=False, request_id=None, asynchronous=False):
        client_env = dict(env)
        if session:
            client_env["ELDORIA_FORGE_SESSION"] = session
        flags = ["--id", request_id] if request_id else []
        if asynchronous:
            flags.append("--async")
        run = subprocess.run([forge, "live", *flags, *map(str, args)], env=client_env, text=True,
                             capture_output=True, timeout=90, check=False)
        assert (run.returncode != 0) == fail, (args, run.stdout, run.stderr)
        return json.loads(run.stdout)

    def start():
        service = subprocess.Popen([forge, "live", "serve", str(source), str(state), "world-builder"],
                                   env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            assert service.stdout.readline().startswith("Forge listening at "), service.communicate(timeout=5)
            assert stat.S_IMODE(endpoint.stat().st_mode) == 0o600
            assert stat.S_IMODE(state.stat().st_mode) == 0o700
            return service
        except BaseException:
            service.kill()
            service.communicate(timeout=5)
            raise

    def stop(service, crashed=False):
        if crashed:
            service.kill()
        else:
            service.terminate()
        _, error = service.communicate(timeout=15)
        assert service.returncode == (-signal.SIGKILL if crashed else 0), error
        assert endpoint.exists() == crashed

    def execute(session, draft_name, revision, command, **fields):
        return live("apply", draft_name, revision, command,
                    *(key + "=" + json.dumps(value) for key, value in fields.items()), session=session)

    source_before = {file.name: digest(file) for file in source.glob("main_file_cache.*")}
    assert len(source_before) == 6
    position = {"x": 3237, "y": 3232, "width": 1, "height": 1, "plane": 0}
    region = 12850
    first_request = ["apply", "camp", 0, "raise", "area=" + json.dumps(position), "strength=0.0625"]
    capture_args = ["region=12850", "plane=0", "style=lit_world", "view=orbit", "width=192", "height=144"]
    service = start()
    try:
        world = live("join", "world-builder")["session"]
        architecture = live("join", "architecture-builder")["session"]
        nature = live("join", "nature-builder")["session"]
        assert len(live("status")["agents"]) == 3
        live("annotate", "objective", "terrain", "camp", session=world)
        live("annotate", "blocker", "waiting-for-asset", "cabin", session=world)
        live("open", "camp", "world", "regions=[12850,12851,13106,13107]", session=world)
        live("open", "cabin", "new_model", session=architecture)
        live("open", "leaves", "new", "width=64", "height=64", "fill=[38,92,48,255]",
             'destination={"type":"texture"}', session=nature)
        live("open", "sapling", "new_model", session=nature)
        initial = root / "first.png"
        changed = root / "changed.png"
        live("capture", "camp", initial, *capture_args, session=world)
        assert live("wait", observer_capture())["state"] == "completed"
        assert live("inspect", "camp", session=world)["result"]["built_regions"] == 4
        with concurrent.futures.ThreadPoolExecutor(max_workers=3) as executor:
            futures = [
                executor.submit(live, *first_request, session=world, request_id="terrain-1"),
                executor.submit(execute, architecture, "cabin", 0, "primitive",
                                kind="cube", name="Cabin", size=[96, 64, 80]),
                executor.submit(execute, nature, "leaves", 0, "select_rectangle", save_as="vein", bounds=[0, 4, 64, 3]),
            ]
            assert all(task.result()["revision"] == 1 for task in futures)
        live("capture", "camp", changed, *capture_args, session=world)
        warm = live("inspect", "camp", session=world)["result"]
        before = len(warm["regions"]["loaded"])
        execute(world, "camp", 1, "raise", area=position, strength=0.0625)
        live("capture", "camp", changed, *capture_args, session=world)
        rebuilt = live("inspect", "camp", session=world)["result"]["built_regions"] - warm["built_regions"]
        assert 0 < rebuilt < before, (rebuilt, before)
        result = live(*first_request, session=world, request_id="terrain-1")
        assert result["revision"] == 1
        conflict = live(*first_request, session=world, request_id="old-revision", fail=True)
        assert conflict["category"] == "conflict" and conflict["actual_revision"] == 2
        assert live("apply", "camp", 2, "raise", "area=" + json.dumps(position),
                    session=architecture, fail=True)["category"] == "conflict"
        batch = root / "invalid-batch.json"
        write_json(batch, [{"type": "raise", "area": position, "strength": 0.0625},
                           {"type": "place", "definition": 65535, "anchor": [3237, 3232, 0]}])
        tile_args = ["inspect", "camp", "tile", "x=3237", "y=3232", "plane=0"]
        tile_before = live(*tile_args, session=world)
        live("batch", "camp", 2, batch, session=world, fail=True)
        assert live(*tile_args, session=world) == tile_before
        live("capture", "camp", root / "rollback.png", *capture_args, session=world)
        assert digest(root / "rollback.png") == digest(changed)

        execute(nature, "leaves", 1, "fill", selection="vein", colour=[84, 128, 62, 255])
        execute(nature, "sapling", 0, "primitive", kind="cube", name="Sapling", size=[32, 80, 32])
        live("deliver", "leaves", 2, session=nature)
        live("open", "leaf_floor", "new_definition", "family=floor", session=nature)
        execute(nature, "leaf_floor", 0, "definition.set",
                fields={"name": "Socket leaf litter", "textureId": {"ref": "leaves", "kind": "texture"},
                        "overlay": True, "occlude": False})
        live("deliver", "leaf_floor", 1, session=nature)
        live("deliver", "sapling", 1, "quantize_colour=true", session=nature)
        live("deliver", "cabin", 1, "quantize_colour=true", session=architecture)
        live("annotate", "blocker", "resolved", "cabin", session=world)
        live("open", "camp_cabin", "new_definition", "family=location", session=architecture)
        execute(architecture, "camp_cabin", 0, "definition.set",
                fields={"name": "Socket cabin", "models": [{"id": {"ref": "cabin", "kind": "model"}, "type": None}],
                        "width": 1, "length": 1, "solid": False, "impenetrable": False})
        cabin = live("deliver", "camp_cabin", 1, session=architecture)["assets"][-1]["ids"][0]

        live("open", "breeze", "frame_set", session=nature)
        frame_batch = root / "frames.json"
        write_json(frame_batch, [{"type": "insert_slot", "slot": 0, "transform_type": 1, "groups": [0]},
                                 {"type": "create_frame", "id": 10, "delay": 6},
                                 {"type": "set_transform", "id": 10, "slot": 0, "components": [0, 8, 0]}])
        live("batch", "breeze", 0, frame_batch, session=nature)
        live("deliver", "breeze", 1, session=nature)
        live("open", "sway", "new_definition", "family=sequence", session=nature)
        execute(nature, "sway", 0, "definition.set",
                fields={"frames": [{"primaryFrameId": {"ref": "breeze", "kind": "frame", "ordinal": 0},
                                    "secondaryFrameId": None, "duration": 6}],
                        "frameStep": 1, "maximumLoops": 3})
        live("deliver", "sway", 1, session=nature)

        location = {"ref": "camp_sapling", "kind": "location"}
        live("open", "camp_sapling", "new_definition", "family=location", session=nature)
        execute(nature, "camp_sapling", 0, "definition.set",
                fields={"name": "Socket sapling", "models": [{"id": {"ref": "sapling", "kind": "model"}, "type": None}],
                        "width": 1, "length": 1, "solid": False, "impenetrable": False,
                        "animationId": {"ref": "sway", "kind": "sequence"}})
        delivered = live("deliver", "camp_sapling", 1, session=nature)
        definition = delivered["assets"][-1]["ids"][0]
        integration_batch = root / "integration.json"
        write_json(integration_batch, [
            {"type": "noise", "area": {"x": 3239, "y": 3235, "width": 2, "height": 2, "plane": 0},
             "strength": 0.0625, "seed": 23},
            {"type": "scatter", "area": {"x": 3240, "y": 3236, "width": 6, "height": 6, "plane": 0},
             "definitions": [location], "seed": 2026, "count": 1, "spacing": 1, "shape": 10},
            {"type": "paint_overlay", "area": position, "value": {"ref": "leaf_floor", "kind": "floor"}},
            {"type": "place", "definition": {"ref": "camp_cabin", "kind": "location"}, "anchor": [3238, 3232, 0], "shape": 10},
            {"type": "place", "definition": location, "anchor": [3237, 3232, 0], "shape": 10},
        ])
        live("batch", "camp", 2, integration_batch, session=world)
        placement_args = ["inspect", "camp", "placements", "x=3237", "y=3232", "width=2", "height=1", "plane=0"]
        placements = live(*placement_args, session=world)
        visible_regions = live("inspect", "camp", session=world)["result"]["regions"]["loaded"]
        assert {definition, cabin} <= {row["definition"] for row in placements["result"]["placements"]}, placements
        preview = root / "placed.png"
        job = live("capture", "camp", preview, *capture_args, session=world, asynchronous=True)["operation"]
        assert live("wait", job, preview)["state"] == "completed"
        assert preview.read_bytes().startswith(b"\x89PNG")
        pick = live("pick", "camp", 96, 72, *capture_args, session=world)
        assert "terrain" in pick["result"]
        live("leave", session=architecture)
        assert not next(a for a in live("status")["agents"] if a["agent"] == "architecture-builder")["connected"]
        live("status", session=architecture)
        assert next(a for a in live("status")["agents"] if a["agent"] == "architecture-builder")["connected"]
        plan = root / "camp.plan.json"
        exported = live("export-plan", plan, session=world)
        recipe_file = root / "camp.json"
        live("export", "camp", recipe_file, "--symbolic", session=world)
        assert json.loads(recipe_file.read_text())["commands"][-1]["definition"] == location
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            before_restart = diagnostics("timeline", "--operation", "export", "--target", "camp")
            if any(row["kind"] == "operation" for row in before_restart):
                break
            time.sleep(0.025)
        else:
            raise AssertionError("Expected authoring diagnostics before the interrupted service")
        session_id = diagnostics("status")["session"]
    finally:
        stop(service, crashed=True)

    with (state / "journal.jsonl").open("ab") as journal:
        journal.write(b'{"incomplete":')
    segment = max(diagnostics_dir.glob("events-*.jsonl"), key=lambda file: int(file.stem.split("-")[1]))
    with segment.open("ab") as history:
        history.write(b'{"partial-diagnostic":')
    service = start()
    try:
        assert live(*first_request, session=world, request_id="terrain-1")["revision"] == 1
        assert live(*placement_args, session=world) == placements
        replayed = root / "replayed.plan.json"
        live("export-plan", replayed, session=world)
        assert replayed.read_bytes() == plan.read_bytes()
    finally:
        stop(service)

    destination = root / "publish"
    shutil.copytree(source, destination)
    (destination / ".asset-pipeline-copy").write_text("Disposable live Forge acceptance cache\n")
    checked = standalone(destination, "inspect-plan", plan)
    assert checked["source_snapshot"] == exported["source_snapshot"]
    published = standalone(destination, "publish-plan", plan, checked["source_snapshot"], checked["candidate_snapshot"])
    assert published["published_snapshot"] == checked["candidate_snapshot"]
    native_assets = standalone(destination, "asset", "location", definition)
    assert "Socket sapling" in json.dumps(native_assets)
    cold_recipe = root / "cold.json"
    write_json(cold_recipe, {"format": "eldoria.forge", "version": 1,
                            "target": {"type": "world", "regions": visible_regions}, "commands": []})
    cold_capture = root / "cold-capture.json"
    write_json(cold_capture, {"region": region, "plane": 0, "style": "lit_world", "view": "orbit", "width": 192, "height": 144})
    standalone(destination, "capture", cold_recipe, cold_capture, root / "cold")
    assert digest(root / "cold.color.png") == digest(preview)
    assert {file.name: digest(file) for file in source.glob("main_file_cache.*")} == source_before

    status = diagnostics("status")
    assert status["session"] == session_id and status["skipped_records"] == 0, status
    events = diagnostics("timeline", "--limit", 10000)
    operations = [row for row in events if row["kind"] == "operation"]
    assert {entry["agent"] for entry in operations if entry.get("source") == "agent"} == {
        "world-builder", "architecture-builder", "nature-builder"}
    final_capture = next(row for row in operations if row.get("job") == job and row["category"] == "capture")
    assert final_capture["agent"] == "world-builder" and final_capture["draft_revision"] == 3
    phases = diagnostics("timeline", "--operation", final_capture["operation_id"], "--agent", "world-builder")
    assert {row["status"] for row in phases if row["kind"] == "queue"} == {"queued", "running"}
    assert all(row["correlation_id"] == final_capture["correlation_id"] for row in phases)
    assert final_capture["result"]["attachment_bytes"] == preview.stat().st_size
    assert any(row["source"] == "observer" and row["category"] == "capture" for row in operations)
    assert any(row["category"] == "publication" and row["status"] == "ok" for row in operations)
    assert sum(row["operation"] == "start" for row in operations) == 2
    assert sum(row.get("retry", False) for row in operations) == 2
    assert any(row.get("result", {}).get("recovery_records", 0) > 0 for row in operations)
    assert any(row.get("error", {}).get("category") == "conflict" and
               row["result"].get("actual_revision") == 2 for row in operations)
    summary = diagnostics("report")
    assert summary["commands"]["place"] == 2 and summary["commands"]["raise"] == 2, summary["commands"]
    assert summary["rejected_commands"]["raise"] == 3, summary["rejected_commands"]
    assert summary["commands"]["noise"] == 1 and summary["commands"]["scatter"] == 1
    assert sum(row.get("agent") == "world-builder" and row["category"] == "capture" and row["source"] == "agent"
               for row in operations) == 6
    assert summary["agents"]["world-builder"]["captures_and_picks"] == 7, summary["agents"]["world-builder"]
    assert summary["agents"]["world-builder"]["revision_conflicts"] == 1
    assert "terrain" in summary["performance"]["stages"] and "rendering" in summary["performance"]["stages"]
    evidence = Path(os.environ.get("ELDORIA_FORGE_DIAGNOSTIC_EVIDENCE", str(root / "share")))
    diagnostics("export", evidence, "--recipe", recipe_file, "--screenshot", final_capture["operation_id"], preview)
    manifest = json.loads((evidence / "manifest.json").read_text())
    assert manifest["events"] == len(events) and manifest["session"] == session_id
    assert digest(evidence / manifest["screenshots"][0]["file"]) == digest(preview)
    for file in evidence.iterdir():
        if file.suffix != ".png":
            content = file.read_text()
            assert all(token not in content for token in [world, architecture, nature])
            assert str(source) not in content and str(root) not in content
    print(json.dumps({"agents": 3, "initial_regions": before, "rebuilt_regions": rebuilt,
                      "allocated_location": definition, "candidate": published["published_snapshot"],
                      "live_and_cold_png_sha256": digest(preview)}))


def main():
    source = os.environ.get("ELDORIA_ASSET_TEST_CACHE")
    if not source:
        print("Provide ELDORIA_ASSET_TEST_CACHE for live Forge native acceptance.")
        return 77
    with tempfile.TemporaryDirectory(prefix="eldoria-live-") as root:
        check(sys.argv[1], Path(source), Path(root))
    return 0


if __name__ == "__main__":
    sys.exit(main())
