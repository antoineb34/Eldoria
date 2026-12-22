"""Exercise independent map creation, approvals and region-isolated commit over the CLI."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

from live_shared_documents import serve
from live_world_tools import make_world_cache


def check(forge, root):
    cache = root / "cache"
    make_world_cache(cache)
    before = {p.name: p.read_bytes() for p in cache.iterdir()}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(session, *args, error=False):
        client = dict(env)
        if session:
            client["ELDORIA_FORGE_SESSION"] = session
        run = subprocess.run([forge, "live", *map(str, args)], env=client,
                             capture_output=True, text=True, timeout=25)
        assert run.returncode == int(error), (args, run.stdout, run.stderr)
        reply = json.loads(run.stdout)
        assert reply["ok"] != error, (args, reply)
        return reply

    with serve(forge, root, env):
        owner = live(None, "join", "owner")["session"]
        agent = live(None, "join", "codex")["session"]
        live(owner, "asset", "new", "legacy", "family=region", "id=20560")
        island = live(agent, "asset", "new", "island", "family=region", "id=4132", "document=true")
        assert island["independent_world"] and island["owner"] == "codex"
        live(agent, "asset", "new", "conflict", "family=region", "id=20560", "document=true", error=True)
        live(agent, "request_handoff", "legacy", 1, 0)
        status = live(owner, "status")
        assert status["handoff_requests"][0]["requester"] == "codex"
        assert status["drafts"]["legacy"]["owner"] == "owner"
        live(owner, "take_over", "legacy", 1, 0, "assignee=codex")
        assert live(agent, "status")["handoff_requests"] == []
        live(agent, "take_over", "legacy", 2, 1, "assignee=owner")
        live(agent, "deliver", "island", island["revision"])
        status = live(agent, "status")
        assert status["drafts"]["legacy"]["history_cursor"] == 1
        assert status["drafts"]["legacy"]["owner"] == "owner"
        assert status["drafts"]["island"]["history_cursor"] == 0
        assert status["commit_revision"] == 1
        assert status["max_active_documents"] >= 64
        summary = live(agent, "status", "--compact")
        assert summary["compact"] and summary["publication"] == status["publication"]
        assert summary["publication"]["steps"] == 1 and summary["publication"]["journal_bytes"] > 0
        assert not {"commits", "events", "operations"} & summary.keys()
        assert summary["drafts"]["island"]["target"]["regions"] == [4132]
        assert summary["drafts"]["legacy"]["owner"] == "owner"
        assert "transaction_authors" not in summary["drafts"]["legacy"]
        focus = live(agent, "status", "--compact", "draft=island")
        assert focus["drafts"] == {"island": status["drafts"]["island"]}
        live(agent, "status", "--compact", "draft=missing", error=True)

    with serve(forge, root, env):
        status = live(agent, "status")
        assert status["drafts"]["island"]["target"]["regions"] == [4132]
        assert status["drafts"]["legacy"]["history_cursor"] == 1
        assert status["commit_revision"] == 1
        live(agent, "inspect", "island", "validate")
    assert {p.name: p.read_bytes() for p in cache.iterdir()} == before


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-map-documents-") as root:
        check(args.forge.resolve(), Path(root))
