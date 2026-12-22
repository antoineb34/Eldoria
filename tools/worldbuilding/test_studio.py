"""External workspace smoke tests. The fixture implements CLI responses without a game cache."""
import concurrent.futures
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import studio

HERE = Path(__file__).resolve().parent
CLIENT = r'''#!/usr/bin/env python3
import json
import os
from pathlib import Path
import sys

args = sys.argv[1:]
token = os.getenv("ELDORIA_FORGE_SESSION")
assert token != "ambient"
if args[0] == "catalogue":
    print(json.dumps({"arguments": args, "map_document":"document=true"}))
    sys.exit(0)
assert args[0] == "live"
record = Path(os.environ["ELDORIA_FORGE_SOCKET"]).parent / "host.json"
data = json.loads(record.read_text())
if args[1] == "status":
    assert args[2] == "--compact"
    if token:
        assert token in data["agents"].values()
    print(json.dumps({"agents":[{"agent": a} for a in data["agents"]],
        "source_snapshot":data["snapshot"], "profile":"317", "project":data["project"],
        "commit_revision":30, "publication":{"steps":119}, "active_documents":14,
        "max_active_documents":128, "filters":args[3:]}))
elif args[1] == "join":
    assert not token and args[3] == "--token-only" and args[2] not in data["agents"]
    key = "a"*46 + f"{len(data['agents']):02d}"
    data["agents"][args[2]] = key
    record.write_text(json.dumps(data))
    print(key)
else:
    assert token in data["agents"].values()
    if args[1] == "apply":
        print(json.dumps({"ok":False, "category":"conflict","message":"Stale revision","request_id":"retry-1"}))
        sys.exit(1)
    print(json.dumps({"ok":True, "args": args, "name":next(a for a,k in data["agents"].items() if k == token)}))
'''


class StudioTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.workspace = self.home / "workspace"
        self.host = self.home / "state/host.json"
        self.host.parent.mkdir(mode=0o700)
        self.socket = self.home / "state/forge.sock"
        # Only the permissions/type are checked in this test. The fixture never connects.
        os.mknod(self.socket, stat.S_IFSOCK | 0o600)
        self.forge = self.home / "forge"
        self.forge.write_text(CLIENT)
        self.forge.chmod(0o700)
        self.project = self.home / "content"
        self.project.mkdir()
        self.host.write_text(json.dumps({"project":str(self.project), "agents":{}, "snapshot":"abc"}))
        self.env = dict(os.environ, ELDORIA_FORGE_SESSION="ambient", ELDORIA_STUDIO_AGENT="main",
                        ELDORIA_FORGE_SOCKET="/wrong/socket", PYTHONDONTWRITEBYTECODE="1")

    def run_cli(self, args, error=False, cwd=None):
        p = subprocess.run([sys.executable, *args], env=self.env, cwd=cwd, text=True,
                           capture_output=True, timeout=20)
        self.assertNotIn("a"*46, p.stdout + p.stderr)
        self.assertEqual(p.returncode != 0, error, (args, p.stderr, p.stdout))
        return p.stdout or p.stderr

    def install(self, error=False):
        return self.run_cli([HERE / "install.py", "--directory", self.workspace,
                             "--project", self.project, "--socket", self.socket, "--forge", self.forge], error)

    def studio(self, *args, error=False):
        return self.run_cli(["studio.py", *args], error, self.workspace)

    def test_connection_and_updates(self):
        self.install()
        self.assertTrue((self.workspace / "references/board/index.json").is_file())
        self.assertTrue((self.workspace / "work/cameras").is_dir())
        self.assertIn("world.set_shape", (self.workspace / "Discovery.md").read_text())
        self.assertEqual(json.loads(self.studio("check"))["publication"]["steps"],119)
        self.assertEqual(json.loads(self.studio("status","field"))["filters"],["draft=field"])
        self.assertEqual(json.loads(self.studio("find","river"))["arguments"],["catalogue","find","river"])
        self.assertFalse(json.loads(self.host.read_text())["agents"])
        # Two simultaneous first calls share the same durable credential.
        with concurrent.futures.ThreadPoolExecutor(2) as workers:
            one,two = workers.map(lambda _: self.studio("connect"), range(2))
        self.assertEqual(one, two)
        second = self.studio("--agent", "trees", "connect")
        self.assertNotEqual(one, second)
        self.assertEqual(len(json.loads(self.host.read_text())["agents"]), 2)
        recipe = self.workspace / "recipes/my-shape.json"
        recipe.write_text("[]")
        self.install()
        self.forge.unlink()
        self.assertEqual(recipe.read_text(),"[]")
        self.assertEqual(one,self.studio("connect"))
        native = ["--id","proof","commit_set","30","recipes/members.json"]
        result = json.loads(self.studio("--agent","trees","live",*native))
        self.assertIn(result["name"],second)
        self.assertEqual(result["args"],["live",*native])
        session = self.workspace / ".studio/sessions/main.json"
        self.assertEqual(session.stat().st_mode & 0o777, 0o600)
        session.chmod(0o644)
        self.assertIn("private",self.studio("connect", error=True))

    def test_guardrails_and_recovery(self):
        self.install()
        (self.workspace / "fields.json").write_text('{"family":"region","id":1}')
        for args in (["live","--socket","elsewhere","status"], ["live","--async","join","new"], ["live","stream"],
                     ["live","prepare_release", "0"], ["live","asset","new","camp","@fields.json"],
                     ["live","open","camp","world"], ["live","capture","camp","../over.png"],
                     ["live","asset","export","camp","output=studio.py"],
                     ["live","playtest","capture","--png",".studio/new.txt","tab=1"],
                     ["--agent","../trees","connect"]):
            self.studio(*args,error=True)
        self.assertFalse(json.loads(self.host.read_text())["agents"])
        self.studio("live","asset","new","camp","@fields.json","document=true")
        failure = json.loads(self.studio("live","apply","field","0","raise",error=True))
        self.assertEqual(failure["request_id"],"retry-1")
        self.assertIn("generation",failure["studio_hint"])
        state = json.loads(self.host.read_text())
        for key, value in (("project","other"),("snapshot","other"),("agents",{})):
            self.host.write_text(json.dumps({**state,key:value}))
            self.studio("live","deliver","camp","1",error=True)
        self.socket.chmod(0o666)
        self.assertIn("private",self.studio("check",error=True))

    def test_preserve_unmanaged_and_customized_files(self):
        self.workspace.mkdir(mode=0o700)
        marker = self.workspace / "AGENTS.md"
        marker.write_text("Mine")
        self.assertIn("unmanaged",self.install(error=True))
        self.assertEqual(marker.read_text(),"Mine")
        self.workspace = self.home / "new"
        self.install()
        guide = self.workspace / "AGENTS.md"
        guide.write_text("Custom")
        self.assertIn("Preserve",self.install(error=True))
        self.assertEqual(guide.read_text(),"Custom")
        self.assertFalse((self.workspace / ".studio/sessions/main.json").exists())

    def test_route_requires_confirmed_arrivals_and_loaded_blockers(self):
        client = studio.Studio()
        client.name = "builder"
        steps = [{"name":"ford","tile":[105,102,0]}, {"name":"bank","tile":[105,103,0],"blocked": True}]
        position = [104,102,0]
        calls = []

        def fake(*args, **fields):
            action = args[3] if args[0] == "--id" else args[1]
            calls.append(action)
            if action == "wait":
                self.assertEqual(fields["after"], 4)
                position[:] = steps[0]["tile"]
            if action == "inspect":
                new = position == steps[0]["tile"]
                return dict(tick=5 if new else 4, native_revision=7, controller="builder", paused=False,
                            player=dict(tile=position.copy(),walk=dict(sequence=int(new),
                                            awaiting_reply=False, outcome="accepted")),
                            tiles=[dict(tile=steps[1]["tile"],loaded=True,blocked=True)])
            return {"frame_tick": 6}

        client.live = fake
        with patch.object(studio, "ROOT", self.home):
            output = self.home / "proof"
            result = client.route(9, output, steps)
            saved = json.loads(Path(result["report"]).read_text())
            self.assertTrue(saved["complete"])
            self.assertEqual([s["outcome"] for s in saved["steps"]], ["arrived", "blocked_tile"])
            self.assertEqual(calls.count("walk"), 1)
            self.assertEqual(calls.count("capture"), 2)
            with self.assertRaises(ValueError):
                client.route(9, output, steps)
            with self.assertRaises(ValueError):
                client.route(9, self.home / "absent", [dict(steps[1],tile=[106,103,0])])
            self.assertFalse(json.loads((self.home / "absent/route.json").read_text())["complete"])

    def test_launch_without_token(self):
        self.install()
        fake_codex = self.home / "codex"
        fake_codex.write_text('#!/bin/sh\ntest -z "$ELDORIA_FORGE_SESSION" || exit 3\npwd\necho "$ELDORIA_STUDIO_AGENT"\n')
        fake_codex.chmod(0o700)
        self.env["PATH"] = str(self.home)+os.pathsep+self.env["PATH"]
        output = self.studio("--agent","trees","start")
        self.assertEqual(output.splitlines()[-2:],[str(self.workspace),"trees"])


if __name__ == "__main__":
    unittest.main()
