"""Create a held model and a native item, then exercise the paired gameplay document."""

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
    sword = bytes([1, 0, 0, 23, 0, 0, 2, 25, 0, 0, 0, 0])
    bones = bytes([1, 0, 0, 0])
    shield = bytes([13, 5]) + sword
    make_cache(cache, extra_definitions={
        "obj.dat": b"\x00\x03" + sword + bones + shield,
        "obj.idx": struct.pack(">HHHH", 3, len(sword), len(bones), len(shield))
    })
    project = root / "content"
    (project / "worlds").mkdir(parents=True)
    profile = {"gameplay": "rules.json", "appearance": "appearance.json"}
    rules = {"version": 1, "items": [{"id": 5}, {"id": 6}],
             "equipment": [{"item": 5, "required_attack": 1, "attack_ticks": 4}],
             "starting_items": [{"item": 5, "quantity": 1}],
             "npcs": [{"id": 2, "health": 4, "loot": {"item": 6, "quantity": 3}}]}
    appearance = {"version": 1, "items": [{"id": 5, "native": 0}, {"id": 6, "native": 1}],
                  "npcs": [{"id": 2, "native": 1}], "melee": {"weapon": 5, "attack": 0, "death": 0}}
    (project / "worlds/demo.json").write_text(json.dumps({"version": 1, "profiles": {"melee": profile}}))
    (project / "rules.json").write_text(json.dumps(rules))
    (project / "appearance.json").write_text(json.dumps(appearance))
    original = {p: p.read_bytes() for p in [*cache.iterdir(), *project.rglob("*.json")]}
    env = {**os.environ, "ELDORIA_FORGE_SOCKET": str(root / "live.sock")}
    env.pop("ELDORIA_FORGE_SESSION", None)

    def live(*args, error=False, session=None):
        child = dict(env)
        if session:
            child["ELDORIA_FORGE_SESSION"] = session
        run = subprocess.run([forge, "live", *map(str, args)], env=child, text=True, capture_output=True, timeout=25)
        assert run.stdout, (args, run.stderr)
        result = json.loads(run.stdout)
        assert run.returncode == int(error) and result["ok"] == (not error), (args, result)
        return result

    def gameplay(action, *args, **options):
        return live("gameplay", action, "world=demo", "profile=melee", *args, **options)

    def apply(revision, *commands, **options):
        return gameplay("apply", f"revision={revision}", "commands=" + json.dumps(commands), **options)

    def native_commit(name, base, *options):
        draft = live("asset", "new", name, *options)
        members = root / (name + ".json")
        members.write_text(json.dumps([{"draft": name, "revision": draft["revision"]}]))
        result = live("commit_set", base, members)
        return next(a["ids"][0] for a in result["assets"] if a["name"] == name)

    with serve(forge, root, env, project):
        peer = live("join", "peer")["session"]
        env["ELDORIA_FORGE_SESSION"] = live("join", "owner")["session"]
        gameplay("open")
        held = native_commit("held", 0, "family=model", "held_from=0", "reference_item=0", "gender=male")
        native = native_commit("hammer", 1, "family=item", "model=0", "weapon=true",
                               "name=Test hammer", f"male_model={held}")
        assert held == 1 and native == 3, (held, native)
        fields = live("project", "asset", "family=item", f"id={native}", "view=committed")["result"]["fields"]
        assert fields["maleModelIds"][0] == held and fields["inventoryModelId"] == 0
        weapon = {"attack": 0, "required_attack": 1, "stab_attack": 20, "melee_strength": 128,
                  "crush_defence": 2, "attack_ticks": 5}
        binding = {"id": 7, "native": native, "ground_model": True}
        hammer = {"type": "item.upsert", "rule": {"id": 7}, "appearance": binding, "equipment": weapon}
        drop = {"type": "npc.loot", "npc": 2, "loot": {"item": 7, "quantity": 1}}
        starter = {"type": "starter.set", "item": 7, "quantity": 1}
        remove = {"type": "item.remove", "id": 7}
        before = gameplay("inspect")
        assert apply(0, hammer, session=peer, error=True)["category"] == "conflict"
        for bad in [
            {**hammer, "rule": {"id": 8}},
            {**hammer, "rule": {"id": 7, "stack_limit": 2}},
            {**hammer, "appearance": {**binding, "native": 60000}},
            {**hammer, "appearance": {**binding, "native": 1}},
            {**hammer, "appearance": {**binding, "native": 2}},
            {**hammer, "appearance": {**binding, "ground_model": 1}},
            *[{**hammer, "equipment": {**weapon, **bad_stats}} for bad_stats in (
                {"attack": 1}, {"required_attack": 0}, {"required_attack": 100},
                {"attack_ticks": 0}, {"attack_ticks": 32768}, {"stab_attack": 32768},
                {"melee_strength": 0.8}, {"invalid": True})]
        ]:
            apply(0, drop, bad, error=True)
        apply(0, {"type": "item.remove", "id": 5}, error=True)
        apply(0, {"type": "item.remove", "id": 6}, error=True)
        apply(0, hammer, {**starter, "quantity": 28}, error=True)
        assert gameplay("inspect")["working"] == before["working"]
        assert apply(0, drop, starter, hammer)["revision"] == 1
        after = gameplay("inspect")
        working = after["working"]
        assert after["committed"] == {"rules": rules, "appearance": appearance}
        assert working["appearance"]["items"][-1] == {**binding, "attack": 0}
        assert working["appearance"]["melee"] == appearance["melee"]
        assert working["rules"]["equipment"][-1] == {**{k: v for k, v in weapon.items() if k != "attack"}, "item": 7}
        assert working["rules"]["npcs"][0] == {"id": 2, "health": 4, "loot": drop["loot"]}
        assert working["rules"]["starting_items"] == [*rules["starting_items"], {"item": 7, "quantity": 1}]
        assert apply(0, remove, error=True)["category"] == "conflict"
        apply(1, remove, error=True)
        gameplay("undo", "revision=1")
        assert gameplay("inspect")["working"] == before["working"]
        gameplay("redo", "revision=2")
        assert gameplay("inspect")["working"] == working
        assert gameplay("commit", "revision=3")["gameplay_commit_revision"] == 1
        assert live("status")["commit_revision"] == 2

    with serve(forge, root, env, project):
        result = gameplay("inspect")
        assert result["committed"] == result["working"] == working and not result["dirty"]
        assert apply(4, {**drop, "loot": None}, {**starter, "quantity": 0}, remove)["revision"] == 5
        remaining = gameplay("inspect")["working"]
        assert "loot" not in remaining["rules"]["npcs"][0]
        for field in ("items", "equipment", "starting_items"):
            assert remaining["rules"][field] == rules[field]
        assert remaining["appearance"] == appearance
        gameplay("revert", "revision=5")
        assert gameplay("inspect")["working"] == working
        primary = {"type": "item.upsert", "rule": {"id": 5}, "appearance": {"id": 5, "native": 0}}
        apply(6, primary, error=True)
        apply(6, {**primary, "equipment": {**weapon, "attack": 100}}, error=True)
        apply(6, {**primary, "equipment": weapon})
        revised = gameplay("inspect")["working"]
        assert revised["appearance"]["melee"] == appearance["melee"]
        assert "attack" not in revised["appearance"]["items"][0]
        assert revised["rules"]["equipment"][0]["attack_ticks"] == 5
        assert revised["rules"]["equipment"][1] == working["rules"]["equipment"][1]
        assert live("status")["commit_revision"] == 2
        assert all(path.read_bytes() == data for path, data in original.items())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    with tempfile.TemporaryDirectory(prefix="forge-items-") as directory:
        check(parser.parse_args().forge.resolve(), Path(directory))
