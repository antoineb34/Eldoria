"""Verify the live commit, review and compensation lifecycle through the author CLI."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import subprocess
import tempfile

from live_project import make_cache
from live_shared_documents import serve


def check(forge, root):
    source = root / "cache"
    make_cache(source)
    before = {p.name: p.read_bytes() for p in source.iterdir()}
    project = root / "project"
    project.mkdir()
    manifest = project / ".forge-release.json"
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(*args, conflict=False):
        run = subprocess.run([forge, "live", *map(str, args)], env=env, text=True,
                             capture_output=True, timeout=25, check=False)
        assert run.returncode == int(conflict) and run.stdout, (args, run)
        reply = json.loads(run.stdout)
        assert reply["ok"] is not conflict, reply
        if conflict:
            assert reply["category"] == "conflict", reply
        return reply

    member_file = root / "members.json"
    member_file.write_text(json.dumps([{"draft": "actor", "revision": 1}]), encoding="utf-8")
    plan = root / "committed.json"
    commit = ["--id", "commit-actor", "commit_set", 0, member_file]
    asset = ["project", "asset", "family=npc", "id=0", "view=committed"]
    with serve(forge, root, env, project):
        env["ELDORIA_FORGE_SESSION"] = live("join", "owner")["session"]
        original = live(*asset)["result"]
        live("open", "actor", "definition", "family=npc", "id=0", "document=true")
        live("apply", "actor", 0, "definition.set", 'fields={"name":"Scout","modelIds":[]}')
        assert live(*asset)["result"] == original
        live("commit_set", 1, member_file, conflict=True)
        live(*commit)
        assert live("status")["commit_revision"] == 1
        assert live(*asset)["result"]["fields"]["name"] == "Scout"
        live("export-plan", plan)
        live("prepare_release", 0, conflict=True)
        receipt = live("prepare_release", 1)
        reviewed = json.loads(manifest.read_text(encoding="utf-8"))
        assert reviewed["plan"] == json.loads(plan.read_text(encoding="utf-8"))
        assert reviewed["commit_revision"] == 1
        assert reviewed["candidate_snapshot"] == receipt["candidate_snapshot"]
        assert reviewed["source_snapshot"] != receipt["candidate_snapshot"]
        assert not (project / "main_file_cache.dat").exists()

    # A lost commit response must not repeat a native write after restart.
    with serve(forge, root, env, project):
        live(*commit)
        assert live("status")["commit_revision"] == 1
        assert live(*asset)["result"]["fields"]["name"] == "Scout"
        live("prepare_release", 1)
        assert json.loads(manifest.read_text(encoding="utf-8")) == reviewed
        live("compensate", 0, conflict=True)
        # An active publisher holds a shared lock during its final check and
        # promotion. A conflicting commit cannot invalidate this review.
        with manifest.open("r", encoding="utf-8") as review:
            fcntl.flock(review, fcntl.LOCK_SH)
            live("compensate", 1, conflict=True)
            assert json.load(review) == reviewed
            assert live("status")["commit_revision"] == 1
        live("compensate", 1)
        assert live("status")["commit_revision"] == 2
        assert live(*asset)["result"] == original
        assert manifest.read_bytes() == b""
        live("prepare_release", 1, conflict=True)

    # Neither a valid recipe nor an exported plan and both fingerprints can
    # authorize a direct write through the authoring executable.
    recipe = root / "actor.json"
    recipe.write_text(json.dumps(reviewed["plan"]["steps"][0]["recipe"]), encoding="utf-8")
    for arguments in (["commit", recipe], ["duplicate", recipe],
                      ["publish-plan", plan, reviewed["source_snapshot"], reviewed["candidate_snapshot"]]):
        run = subprocess.run([forge, source, *arguments], env=env, text=True,
                             capture_output=True, timeout=15, check=False)
        assert run.returncode == 1 and json.loads(run.stderr)["category"] == "publication", run
    assert {p.name: p.read_bytes() for p in source.iterdir()} == before


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-commit-") as directory:
        check(args.forge.resolve(), Path(directory))
