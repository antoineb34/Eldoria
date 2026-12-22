"""Gameplay authoring uses the same authenticated Forge journal as cache assets."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
from live_npc import make_cache
from live_shared_documents import serve


def check(forge, root):
    cache = root / "cache"
    make_cache(cache, extra_definitions={"obj.dat": b"\x00\x01\x00", "obj.idx": b"\x00\x01\x00\x01"})
    project = root / "content"
    (project / "worlds").mkdir(parents=True)
    def write(path, value):
        path.write_text(json.dumps(value), encoding="utf-8")
    write(project / "worlds/demo.json", {"version": 1, "profiles": {
        "test": {"gameplay": "rules.json", "appearance": "appearance.json"},
        "other": {"gameplay": "rules.json", "appearance": "appearance.json"}}})
    write(project / "rules.json", {"version": 1, "items": [{"id": 7}], "npcs": [], "npc_spawns": []})
    write(project / "appearance.json", {"version": 1, "items": [{"id":7,"native":0}], "npcs": []})
    originals = {p: p.read_bytes() for p in list(cache.iterdir()) + list(project.rglob("*.json"))}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(session, *args, error=None):
        child = dict(env)
        if session: child["ELDORIA_FORGE_SESSION"] = session
        run = subprocess.run([forge, "live", *map(str,args)], env=child, capture_output=True, text=True, timeout=25)
        assert run.stdout, (args, run.stderr)
        reply = json.loads(run.stdout)
        assert run.returncode == (1 if error else 0) and reply["ok"] == (not error), (args, reply)
        if error is not None and error is not True: assert reply["category"] == error, reply
        return reply

    def gameplay(session, action, *args, profile="test", **kwargs):
        return live(session, "gameplay", action, "world=demo", "profile="+profile, *args, **kwargs)
    rule = {"id": 700, "health": 35, "attack_roll": 20, "max_hit": 3, "loot": {"item": 7, "quantity": 2}}
    appearance = {"id": 700, "native": 1, "attack": 0, "block": 0, "death": 0}
    upsert = {"type": "npc.upsert", "rule": rule, "appearance": appearance}
    spawn = {"type": "spawn.add", "npc": 700, "tile": [3200, 3201, 0]}
    commands = "commands=" + json.dumps([upsert, spawn])
    with serve(forge, root, env, project):
        owner = live(None, "join", "owner")["session"]
        peer = live(None, "join", "peer")["session"]
        gameplay(None, "inspect", error=True)
        profiles=live(owner,"gameplay","profiles","world=demo")["profiles"]
        assert {entry["profile"] for entry in profiles} == {"test","other"}
        assert not any(entry["open"] for entry in profiles)
        assert not gameplay(owner, "inspect")["open"]
        gameplay(owner, "open")
        assert next(x for x in live(owner,"gameplay","profiles","world=demo")["profiles"] if x["profile"]=="test")["open"]
        assert gameplay(owner, "inspect")["committed"]["rules"]["npcs"] == []
        gameplay(peer, "apply", "revision=0", commands, error="conflict")
        bad = {**upsert, "rule": {**rule, "health": 0}}
        gameplay(owner, "apply", "revision=0", "commands="+json.dumps([bad,spawn]), error="compilation")
        bad = {**upsert, "appearance": {**appearance, "native": 65535}}
        gameplay(owner, "apply", "revision=0", "commands="+json.dumps([bad,spawn]), error="compilation")
        assert gameplay(owner, "inspect")["revision"] == 0
        assert gameplay(owner, "apply", "revision=0", commands)["revision"] == 1
        info = gameplay(peer, "inspect")
        assert info["working"]["appearance"]["npcs"] == [appearance]
        assert info["working"]["rules"]["npc_spawns"] == [{"npc":700,"tile":[3200,3201,0]}]
        assert info["committed"]["rules"]["npcs"] == [] and info["dirty"]
        gameplay(owner, "apply", "revision=0", commands, error="conflict")
        gameplay(owner, "apply", "revision=1", "commands="+json.dumps([{"type":"npc.remove","id":700}]), error="compilation")
        gameplay(owner, "undo", "revision=1")
        assert gameplay(owner, "inspect")["working"]["rules"]["npcs"] == []
        gameplay(owner, "redo", "revision=2")
        result=gameplay(owner,"commit","revision=3")
        assert result["gameplay_commit_revision"] == 1 and not result["dirty"]
        assert live(owner,"status")["commit_revision"] == 0
        assert "demo/test" in live(owner,"status")["gameplay_documents"]
        gameplay(owner,"open",profile="other")
        assert gameplay(owner,"inspect",profile="other")["working"]["rules"]["npcs"] == []
        gameplay(owner,"take_over","revision=4","assignee=peer")
        gameplay(owner,"apply","revision=5",commands,error="conflict")
        gameplay(peer,"apply","revision=5","commands="+json.dumps([{"type":"spawn.remove","npc":700,"tile":[3200,3201,0]}]))
    with serve(forge, root, env, project):
        recovered=gameplay(peer,"inspect")
        assert recovered["revision"] == 6 and recovered["owner"] == "peer"
        assert recovered["committed"]["rules"]["npc_spawns"] and not recovered["working"]["rules"]["npc_spawns"]
        gameplay(peer,"revert","revision=6")
        result=gameplay(peer,"inspect")
        assert not result["dirty"] and result["working"] == result["committed"]
        assert result["runtime_validation_required"]
        # Spawn operations share the same transaction, owner and revision
        # semantics; moves preserve facing, and duplicates are independent.
        old=[3200,3201,0]
        moved=[3202,3201,1]
        copied=[3203,3201,1]
        def command(kind, tile=old, **extra):
            return {"type":"spawn."+kind,"npc":700,"tile":tile,**extra}
        def edit(revision,*ops,error=None):
            return gameplay(peer,"apply",f"revision={revision}","commands="+json.dumps(ops),error=error)
        def homes():
            return gameplay(owner,"inspect")["working"]["rules"]["npc_spawns"]
        edit(7,command("face",facing=8),error=True)
        edit(7,command("move",destination=[-1,0,0]),error=True)
        edit(7,command("face",facing=1))
        edit(8,command("move",destination=moved))
        edit(9,command("duplicate",tile=moved,destination=copied))
        assert homes()==[{"npc":700,"tile":moved,"facing":1},{"npc":700,"tile":copied,"facing":1}]
        edit(10,command("move",tile=moved,destination=copied),error="compilation")
        edit(10,command("duplicate",tile=moved,destination=moved),error="conflict")
        edit(10,command("face",tile=copied,facing=6),command("remove",tile=[0,0,0]),error="target")
        assert homes()[1]["facing"]==1
        assert gameplay(peer,"inspect")["revision"]==10
        edit(10,command("face",tile=copied,facing=6))
        edit(11,command("remove",tile=moved))
        assert homes()==[{"npc":700,"tile":copied,"facing":6}]
        gameplay(peer,"undo","revision=12")
        assert len(homes())==2
        gameplay(peer,"redo","revision=13")
        assert len(homes())==1
        gameplay(peer,"commit","revision=14")
    with serve(forge, root, env, project):
        result=gameplay(peer,"inspect")
        assert result["revision"]==15 and not result["dirty"]
        assert result["committed"]["rules"]["npc_spawns"]==[{"npc":700,"tile":[3203,3201,1],"facing":6}]
        assert result["committed"]["appearance"]["npcs"]==[appearance]
        assert live(peer,"status")["commit_revision"]==0
    assert all(p.read_bytes() == data for p,data in originals.items())

if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge",type=Path)
    args=parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="forge-gameplay-") as directory:
        check(args.forge.resolve(),Path(directory))
