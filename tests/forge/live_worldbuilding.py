"""Install and exercise Studio against a temporary Forge host and synthetic 317 cache."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from live_shared_documents import serve
from live_world_tools import make_world_cache


def check(forge, root):
    kit = Path(__file__).resolve().parents[2] / "tools/worldbuilding"
    artist, project, cache = root / "artist", root / "content", root / "cache"
    project.mkdir()
    make_world_cache(cache)
    before = {p.name: p.read_bytes() for p in cache.iterdir()}
    socket = root / "host/studio.sock"
    socket.parent.mkdir(mode=0o700)
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(socket)}
    for key in ("ELDORIA_FORGE_SESSION", "ELDORIA_STUDIO_AGENT"):
        env.pop(key, None)

    def run(*args):
        call = subprocess.run([sys.executable, "-B", *map(str, args)], cwd=artist if artist.exists() else root,
                              env=env, capture_output=True, text=True, timeout=45)
        if call.returncode:
            raise RuntimeError(f"Failed {args}: {call.stderr} {call.stdout[:512]}")
        return call.stdout

    def install():
        run(kit / "install.py", "--directory", artist, "--project", project,
            "--forge", forge, "--socket", socket)

    def live(*args):
        return json.loads(run("studio.py", "live", *args))

    install()
    run("art/contour.py", "art/examples/footpath.json", "work/path")
    run("art/loft.py", "work/props", "--seed", 89)
    with serve(forge, root, env, project):
        assert json.loads(run("studio.py", "check"))["commit_revision"] == 0
        identity = run("studio.py", "connect")
        assert identity.startswith("ElForge Follow: ") and run("studio.py", "connect") == identity
        assert "world.grade_corridor" in run("studio.py", "find", "river")
        assert "set_shape" in run("studio.py", "show", "world.set_shape")
        west = live("asset", "new", "grove", "family=region", "document=true", "id=20560")
        east = live("asset", "new", "grove", "family=region", "document=true",
                    "id=20816", f"revision={west['revision']}")
        assert east["independent_world"]
        area = json.loads((artist / "art/examples/footpath.json").read_text())["area"]
        base = live("apply", "grove", east["revision"], "paint_underlay", "area="+json.dumps(area), "value=0")
        trail = live("batch", "grove", base["revision"], "work/path/batch.json")
        assert trail["changed_regions"] == [20560, 20816]
        assert live("inspect", "grove", "validate")["result"]["valid"]
        route = live("inspect", "grove", "path", 'from={"x":5182,"y":5132,"plane":0}',
                     'to={"x":5185,"y":5132,"plane":0}')
        assert route["result"]["status"] == "success"
        assert "read" in route["timing_us"]
        for name, yaw in (("approach", 0.6), ("reverse", 3.74)):
            camera = dict(style="software_preview", view="orbit", region=20560, plane=0,
                          width=128, height=128, orbit_yaw=yaw, orbit_pitch=0.55, distance=10,
                          focus_tile=dict(x=5182, y=5132, source_plane=0))
            (artist / f"work/cameras/{name}.json").write_text(json.dumps(camera))
        result = json.loads(run("studio.py", "views", "grove", "captures/set1", "approach", "reverse"))
        index = json.loads((artist / result["index"]).read_text())
        assert result["count"] == len(index["views"]) == 2
        assert str(index["revision"]) == str(trail["revision"])
        for item in index["views"]:
            assert (artist / "captures/set1" / item["image"]).read_bytes().startswith(b"\x89PNG")
            assert item["timing_us"]["client"] > 0
        sample = live("asset", "new", "sample-grove", "family=model")
        live("batch", "sample-grove", sample["revision"], "art/examples/grove.batch.json")
        grove = live("inspect", "sample-grove", "model_native", "quantize_colour=true")["result"]
        assert grove["conversion"]["faces"] == 1400 and grove["conversion"]["max_position_error"] == 0
        for shape in ("fir", "outcrop"):
            draft = live("asset", "import", shape, "family=model", f"file=work/props/{shape}.obj")
            live("batch", shape, draft["revision"], f"work/props/{shape}.paint.json")
            assert live("inspect", shape, "model_native", "quantize_colour=true")["result"]["bytes"]
            capture = f"captures/{shape}.png"
            live("capture", shape, capture, "style=software_preview", "width=256", "height=256")
            run("art/board.py", "add", capture, "--title", shape, "--tags", "test,props",
                "--source", "Original", "--camera", "Fixture", "--notes", "Native study")
        live("--id", "grove-commit", "deliver", "grove", trail["revision"])
        head = json.loads(run("studio.py", "status", "grove"))
        assert head["commit_revision"] == 1
    install()
    with serve(forge, root, env, project):
        assert run("studio.py", "connect") == identity
        restored = json.loads(run("studio.py", "status", "grove"))
        assert restored["committed_snapshot"] == head["committed_snapshot"]
        assert json.loads(run("art/board.py", "find", "props"))["total"] == 2
        assert (artist / "work/board.html").is_file()
    assert before == {p.name: p.read_bytes() for p in cache.iterdir()}
    print("Studio passed two-region editing, model previews, commit, refresh and session recovery.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    with tempfile.TemporaryDirectory(prefix="forge-studio-") as temp:
        check(parser.parse_args().forge.resolve(), Path(temp))
