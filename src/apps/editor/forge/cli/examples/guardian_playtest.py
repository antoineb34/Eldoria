"""Watch the Mossbound Guardian smoke test in a hosted ElForge session.

Run with the agent's usual ELDORIA_FORGE_SESSION and ELDORIA_FORGE_SOCKET.
Only the new playtest is controlled. No project or cache edits are made.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def run(args, folder, report):
    tab = None

    def command(action, *options, **fields):
        argv = [args.forge, "live", "playtest", action, *options]
        if tab is not None:
            argv.append(f"tab={tab}")
        argv.extend(f"{key}={json.dumps(value)}" for key, value in fields.items())
        result = subprocess.run(argv, capture_output=True, text=True, timeout=45)
        data = json.loads(result.stdout or result.stderr)
        if not data.get("ok") or result.returncode:
            raise RuntimeError(f"{action} failed. {data.get('message',data)}")
        return data

    def photo(name):
        meta = command("capture", "--png", str(folder / (name + ".png")))
        report["captures"][name] = meta["frame_tick"]

    def inspect():
        view = command("inspect", radius=12)
        if view["paused"]:
            raise RuntimeError("Playtest paused. Leaving your selected tab alone.")
        return view

    def wait(tick):
        return command("wait", after=tick, timeout_ms=5000)

    def guard(view):
        actors = [n for n in view["npcs"] if n["definition"] == 2 and
                  n.get("native") == 2266 and n["phase"] == "alive"]
        if not actors:
            raise RuntimeError("No living Guardian 2 / 2266 visible. Check the melee profile and spawn.")
        x, y, _ = view["player"]["tile"]
        return min(actors, key=lambda n: abs(n["tile"][0] - x) + abs(n["tile"][1] - y))

    launch = command("start", profile="melee", near_npc=2, working=args.working)
    tab = launch["tab"]
    report["start"] = launch
    try:
        print(f"Watch {launch['label']} at {launch['spawn']}.", flush=True)
        first = inspect()
        report["guardian"] = guard(first)
        report["player"] = first["player"]
        photo("start")
        time.sleep(args.pace)
        view = inspect()
        weapon = next((i for i in view["inventory"] if i["can_equip"]), None)
        if weapon is None:
            raise RuntimeError("No equippable starter weapon in the melee inventory.")
        equip = command("equip", slot=weapon["slot"], inventory_revision=view["inventory_revision"],
                        equipment_revision=view["equipment_revision"])
        tick = equip["tick"]
        for _ in range(8):
            wait(tick)
            view = inspect()
            tick = view["tick"]
            if any(i["item"] == weapon["item"] for i in view["equipment"]):
                break
        else:
            raise RuntimeError("Server never confirmed the weapon in equipment.")
        report["weapon"] = weapon
        print(f"Weapon equipped at tick {tick}.", flush=True)
        photo("equipped")
        time.sleep(args.pace)
        npc = guard(inspect())
        target = {"kind": "npc", "id": npc["npc"], "generation": npc["generation"]}
        report["target"] = target
        attack = command("attack", npc=npc["npc"], generation=npc["generation"])
        tick = attack["tick"]
        print(f"Attack submitted at tick {tick}. Waiting for server events.", flush=True)
        deadline = time.monotonic() + args.seconds
        result = "time_limit"
        while time.monotonic() < deadline:
            page = wait(tick)
            if page["truncated"]:
                raise RuntimeError("Combat history overflowed. No complete verdict is available.")
            tick = page["tick"]
            report["events"].extend(page["events"])
            for event in page["events"]:
                if event["type"] == "swing" and target in (event["attacker"], event["target"]):
                    print(f"Tick {event['tick']}  {event['attacker']['kind']} dealt {event['damage']}  "
                          f"target HP {event['hp_after']}", flush=True)
                    if "combat" not in report["captures"]:
                        photo("combat")
                elif event["type"] == "life" and event["phase"] != "alive":
                    if event["actor"] == target:
                        result = "guardian_defeated"
                    elif event["actor"]["kind"] == "player" and event["actor"]["id"] == first["player"]["id"]:
                        result = "player_defeated"
                elif event["type"] in ("receipt", "outcome") and event["sequence"] == attack["sequence"]:
                    if event["outcome"] not in ("accepted", "completed", "already_active"):
                        report["attack_outcome"] = event["outcome"]
            if result != "time_limit" or "attack_outcome" in report:
                break
        report["result"] = result
        photo("finish")
        final = inspect()
        report["last_player"] = final["player"]
        report["nearby_drops"] = final["ground_items"]
        fought = any(e["type"] == "swing" and e["target"] == target and
                     e["attacker"]["kind"] == "player" for e in report["events"])
        if not fought:
            raise RuntimeError(f"No player swing confirmed. Outcome {report.get('attack_outcome', result)}.")
        print(f"Confirmed a player swing. Result {result}.", flush=True)
    finally:
        # A manual takeover revokes our permission. Never try to reacquire it.
        try:
            command("release")
            print("Manual control restored. The simulation is still running.", flush=True)
        except (RuntimeError, OSError, subprocess.SubprocessError, ValueError) as error:
            report["release_error"] = str(error)
            print(f"Could not confirm handoff. Use Take control if needed. {error}", file=sys.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--forge", default="forge", help="Path to the Batch 86 forge executable")
    parser.add_argument("--working", action="store_true", help="Include accepted uncommitted edits")
    parser.add_argument("--pace", type=float, default=3, help="Seconds between setup stages (0 to 30)")
    parser.add_argument("--seconds", type=int, default=25, help="Maximum combat watch time (1 to 180)")
    args = parser.parse_args()
    if not os.environ.get("ELDORIA_FORGE_SESSION"):
        parser.error("Run this inside the agent's joined Forge environment.")
    if not 0 <= args.pace <= 30 or not 1 <= args.seconds <= 180:
        parser.error("Use --pace 0..30 and --seconds 1..180.")
    folder = Path(tempfile.mkdtemp(prefix="eldoria-guardian-test-"))
    report = {"captures": {}, "events": []}
    try:
        run(args, folder, report)
    except (OSError, RuntimeError, ValueError, KeyError, subprocess.SubprocessError) as error:
        report["error"] = str(error)
        print(error, file=sys.stderr)
    finally:
        (folder / "report.json").write_text(json.dumps(report, indent=2) + "\n")
        print(f"Results in {folder}", flush=True)
    return int("error" in report or "release_error" in report)


if __name__ == "__main__":
    sys.exit(main())
