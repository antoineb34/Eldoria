"""Check Forge authority changes through independent CLI clients and a service restart."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import tempfile
from threading import Event

from live_project import make_cache
from live_shared_documents import serve


def check(forge, root):
    cache = root / "cache"
    make_cache(cache)
    before = {file.name: file.read_bytes() for file in cache.iterdir()}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(session, *args, conflict=False):
        client = dict(env)
        if session:
            client["ELDORIA_FORGE_SESSION"] = session
        run = subprocess.run([forge, "live", *map(str, args)], env=client, text=True,
                             capture_output=True, timeout=25, check=False)
        assert run.returncode == int(conflict) and run.stdout, (args, run)
        reply = json.loads(run.stdout)
        assert reply["ok"] is not conflict, reply
        if conflict:
            assert reply["category"] == "conflict", reply
        return reply

    def check_transfer(status):
        draft = status["drafts"]["actor"]
        assert (draft["owner"], draft["generation"], draft["revision"]) == ("artist", 1, 2), draft
        assert draft["shared"] and draft["transaction_authors"] == ["owner"], draft
        previous = next(a for a in status["agents"] if a["agent"] == "owner")
        notice = previous["last_handoff"]
        assert previous["active_draft"] is None, previous
        assert notice["draft"] == "actor" and notice["new_owner"] == "artist" and notice["generation"] == 1, notice

    paused = Event()
    resume = Event()
    stale_edit = ("definition.set", 'fields={"name":"Stale"}')

    def paused_writer(token):
        # Read before the transfer. Issue both direct and queued work only once it has completed.
        observed = live(token, "status")
        source = observed["drafts"]["actor"]
        generation = source["generation"]
        revision = source["revision"]
        paused.set()
        assert resume.wait(30)
        live(token, "--generation", generation, "apply", "actor", revision, *stale_edit, conflict=True)
        delivery = live(token, "--async", "--generation", generation, "deliver", "actor", revision)
        live(token, "wait", delivery["operation"], conflict=True)
        events = live(token, "events", observed["event"])["events"]
        handoffs = [e for e in events if e["type"] == "handoff"]
        assert len(handoffs) == 1, handoffs
        event = handoffs[0]
        assert (event["previous_owner"], event["new_owner"], event["action"]) == ("owner", "artist", "stop"), event
        assert event["draft"] == "actor" and event["generation"] == 1, event

    handoff = ["--id", "pass-actor", "take_over", "actor", 1, 0, "assignee=artist"]
    with serve(forge, root, env):
        owner = live(None, "join", "owner")["session"]
        artist = live(None, "join", "artist")["session"]
        peer = live(None, "join", "peer")["session"]
        live(owner, "open", "motion", "frame_set", "document=true")
        live(owner, "open", "actor", "definition", "family=npc", "id=0", "document=true", "shared=true")
        live(owner, "apply", "actor", 0, "definition.set", 'fields={"name":"Scout","modelIds":[]}')
        live(peer, "take_over", "actor", 1, 0, conflict=True)
        live(owner, "take_over", "actor", 0, 0, "assignee=artist", conflict=True)
        live(owner, "take_over", "actor", 1, 1, "assignee=artist", conflict=True)

        with ThreadPoolExecutor(max_workers=1) as pool:
            worker = pool.submit(paused_writer, owner)
            try:
                assert paused.wait(30)
                receipt = live(owner, *handoff)
                assert receipt["generation"] == 1 and receipt["revision"] == 2, receipt
                check_transfer(live(artist, "status"))
            finally:
                resume.set()
            worker.result(timeout=75)
        check_transfer(live(artist, "status"))

    with serve(forge, root, env):
        check_transfer(live(artist, "status"))
        assert live(owner, *handoff) == receipt
        # Even with fresh revision and generation, the displaced writer cannot use shared access.
        live(owner, "--generation", 1, "apply", "actor", 2, *stale_edit, conflict=True)
        live(owner, "--generation", 1, "deliver", "actor", 2, conflict=True)
        live(owner, "take_over", "actor", 2, 1, conflict=True)
        live(artist, "apply", "actor", 2, *stale_edit, conflict=True)
        live(artist, "--generation", 0, "apply", "actor", 2, *stale_edit, conflict=True)
        check_transfer(live(artist, "status"))

        # The previous writer's other document and an invited collaborator are unaffected.
        live(owner, "apply", "motion", 0, "insert_slot", "slot=0", "transform_type=1", "groups=[0]")
        live(peer, "--generation", 1, "apply", "actor", 2, "definition.set", 'fields={"name":"Shared"}')
        live(artist, "--generation", 1, "apply", "actor", 3, "definition.set", 'fields={"name":"Guard"}')
        live(artist, "--generation", 1, "undo", "actor", 4)
        live(artist, "--generation", 1, "redo", "actor", 5)
        live(artist, "--generation", 1, "save_document", "actor", 6)

        file = root / "members.json"
        for generation in (0, 1):
            file.write_text(json.dumps([{"draft": "actor", "revision": 7, "generation": generation}]), encoding="utf-8")
            live(artist, "commit_set", 0, file, conflict=generation == 0)
        status = live(artist, "status")
        assert status["drafts"]["actor"]["delivered"] and status["commit_revision"] == 1, status
        assert status["drafts"]["motion"]["revision"] == 1, status
        committed = live(artist, "project", "asset", "family=npc", "id=0", "view=committed")
        assert committed["result"]["fields"]["name"] == "Guard", committed

    assert {file.name: file.read_bytes() for file in cache.iterdir()} == before

    # Reject invalid requests during argument parsing, even without a running service.
    for args in (
        ["take_over", "actor", 1],
        ["take_over", "actor", 1, -1],
        ["take_over", "actor", 1, 0, "region=65536"],
        ["take_over", "actor", 1, 0, "revision=2"],
        ["--generation", 1, "take_over", "actor", 1, 0],
        ["--generation", 2**64, "undo", "actor", 2],
        ["--generation", 1, "--generation", 2, "undo", "actor", 2],
    ):
        run = subprocess.run([forge, "live", *map(str, args)], env={**env, "ELDORIA_FORGE_SESSION": artist},
                             capture_output=True, timeout=10, check=False)
        assert run.returncode == 1 and json.loads(run.stderr)["category"] == "recipe", run


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-handoff-") as directory:
        check(args.forge.resolve(), Path(directory))
