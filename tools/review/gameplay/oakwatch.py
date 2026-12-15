#!/usr/bin/env python3
"""Replay Woodcutting or melee through the stock combined review interface."""

import argparse
import asyncio
from collections import Counter
from contextlib import AsyncExitStack
from pathlib import Path
import signal
import struct

from session import Session, command, require, wait_for

ACCEPTED, COMPLETED = 0, 1
CHOP, EQUIP, ATTACK = 0x04, 0x08, 0x0A
LOGS, BRONZE_SWORD, BONES = 1511, 5, 6
TREE_TILE = [3235, 3230, 0]
WEAPON_SLOT = 3
GOBLIN_PICKS = {
    (3228, 3234, 0): (176, 157),
    (3227, 3235, 0): (162, 155),
    (3228, 3235, 0): (182, 158),
}


def items(snapshot):
    result = Counter()
    for slot in snapshot["inventory"]:
        if slot:
            item, count = slot
            result[item] += count
    return result


async def request(trace, offset, opcode, layout):
    def probe():
        requests = [payload for code, payload in trace.requests[offset:] if code == opcode]
        require(len(requests) <= 1, f"Received multiple requests for opcode {opcode:#x}")
        return struct.unpack(layout, requests[0]) if requests else None

    return await wait_for(f"stock request {opcode:#x}", probe, 4)


def tree(snapshot):
    return next(obj for obj in snapshot["objects"] if obj["tile"] == TREE_TILE)


def goblin(snapshot):
    return next((npc for npc in snapshot["npcs"] if npc["definition"] == 1), {})


async def woodcutting(session, before):
    a, b = session.windows
    expected_tree = tree(before[0])
    require(expected_tree["stage"] == 0 and tree(before[1]) == expected_tree, "Expected a shared standing oak")
    require(all(items(view)[LOGS] == 2 for view in before), "Expected two starting Logs per player")

    offset = len(session.traces[0].requests)
    await a.menu((349, 182), (344, 208), "02-chop-menu")
    sequence, target, revision = await request(session.traces[0], offset, CHOP, ">IIQ")
    require((target, revision) == (expected_tree["id"], expected_tree["revision"]),
            "Chop targeted a different tree or revision")
    receipt = dict(receipt=sequence, action_sequence=0, outcome=ACCEPTED)
    accepted = await session.match("Chop receipt", before[0]["tick"], lambda pair: receipt in pair[0]["events"])
    kind, _, action_sequence = accepted[0]["action"]
    require(kind == 1 and action_sequence == sequence and not accepted[1]["events"],
            "Chop acceptance did not start the actor's private action")
    session.checkpoint("chop-accepted", accepted)

    completion = dict(action_sequence=sequence, outcome=COMPLETED)
    reward = await session.match("Chop completion", accepted[0]["tick"],
                                 lambda pair: completion in pair[0]["events"], timeout=45)
    await asyncio.sleep(0.45)
    await a.capture("03-chop-reward")
    await b.capture("04-chop-observer")
    stump = dict(expected_tree, revision=revision + 1, stage=1)
    require(all(tree(view) == stump for view in reward), "Both clients must see the same stump")
    require(items(reward[0]) == items(before[0]) + Counter({LOGS: 1})
            and reward[0]["inventory_revision"] == before[0]["inventory_revision"] + 1
            and reward[0]["woodcutting_xp"] == before[0]["woodcutting_xp"] + 250,
            "Expected one Log and 25 Woodcutting XP")
    require(all(reward[1][key] == before[1][key] for key in ("inventory", "inventory_revision", "woodcutting_xp"))
            and not reward[1]["events"], "Chop reward leaked to the observer")
    session.checkpoint("chop-completed", reward)

    await a.click((669, 265), 3)
    await asyncio.sleep(0.45)
    await a.capture("05-examine-logs")


async def attack_from_menu(session):
    a = session.windows[0]
    for _ in range(6):
        target = await session.match("Goblin at a visible tile", session.observed_tick(), lambda pair:
                                     tuple(goblin(pair[0]).get("tile", [])) in GOBLIN_PICKS, timeout=20)
        npc = goblin(target[0])
        x, y = GOBLIN_PICKS[tuple(npc["tile"])]
        await asyncio.sleep(0.6)  # Allow the renderer to settle the NPC's step.
        await a.click((x, y), 3)
        await asyncio.sleep(0.35)
        # The full Attack Goblin label makes this menu wider than Walk here.
        color = await command("import", "-window", a.id, "-crop", f"1x1+{x + 68}+{y}",
                              "-depth", 8, "-format", "%[hex:p{0,0}]", "info:")
        if color == "5D5447":
            await a.capture("04-attack-menu")
            await a.click((x, y + 25))
            return target
        await a.key("Escape")
    raise RuntimeError("Could not open the Goblin's Attack menu")


async def melee(session, before):
    a, b = session.windows
    prior, observer = before
    require(prior["inventory"][5] == [BRONZE_SWORD, 1] and prior["equipment"][WEAPON_SLOT] is None,
            "Expected Bronze sword in starting inventory slot 5")
    offset = len(session.traces[0].requests)
    await a.menu((629, 265), (629, 290), "02-wield-menu")
    sequence, slot, inventory, equipment = await request(session.traces[0], offset, EQUIP, ">IBQQ")
    require((slot, inventory, equipment) == (5, prior["inventory_revision"], prior["equipment_revision"]),
            "Wield used an unexpected slot or container revision")
    equipped = await session.match("Wield transaction", prior["tick"], lambda pair: any(
        event.get("receipt") == sequence and event["outcome"] == COMPLETED for event in pair[0]["events"]))
    owner = equipped[0]
    require(owner["equipment"][WEAPON_SLOT] == [BRONZE_SWORD, 1] and owner["inventory"][slot] is None
            and owner["equipment_revision"] == equipment + 1 and owner["inventory_revision"] == inventory + 1
            and items(owner) == items(prior) - Counter({BRONZE_SWORD: 1})
            and not equipped[1]["events"], "Wield did not transfer one sword for its owner")
    session.checkpoint("sword-equipped", equipped)
    await a.click((683, 185))
    await asyncio.sleep(0.4)
    await a.capture("03-sword-equipped")

    offset = len(session.traces[0].requests)
    target = await attack_from_menu(session)
    sequence, npc_id, generation = await request(session.traces[0], offset, ATTACK, ">III")
    npc = goblin(target[0])
    require((npc_id, generation) == (npc["id"], npc["generation"]), "Attack used a different Goblin life")
    receipt = dict(receipt=sequence, action_sequence=0, outcome=ACCEPTED)
    accepted = await session.match("Attack receipt", target[0]["tick"],
                                   lambda pair: receipt in pair[0]["events"])
    kind, _, action_sequence = accepted[0]["action"]
    require(kind == 3 and action_sequence == sequence and not accepted[1]["events"],
            "Attack acceptance did not start the actor's private action")
    session.checkpoint("attack-accepted", accepted)

    npc_ref = [1, npc_id, generation]

    hit = await session.match("a damaging swing", accepted[0]["tick"] - 1, lambda pair: any(
        event.get("target") == npc_ref and event["damage"] > 0 for event in pair[0]["combat_events"]), timeout=50)
    require(hit[0]["combat_events"] == hit[1]["combat_events"], "The peers saw different swing events")
    session.checkpoint("goblin-hit", hit)
    await asyncio.sleep(0.35)
    await a.capture("05-combat-hit")

    def killed(pair):
        return any(event.get("actor") == npc_ref and event["phase"] == 1
                   for event in pair[0]["combat_events"])

    defeated = await session.match("Goblin defeat", accepted[0]["tick"] - 1, killed, timeout=75)
    require(goblin(defeated[0]) == goblin(defeated[1]) and goblin(defeated[0])["health"][0] == 0
            and defeated[0]["combat_events"] == defeated[1]["combat_events"], "Goblin defeat was not shared")
    swings = [event for number in range(accepted[0]["tick"], defeated[0]["tick"] + 1)
              for event in session.traces[0].ticks[number]["combat_events"]
              if event.get("target") == npc_ref]
    require(all(swing["weapon"] == BRONZE_SWORD and swing["attacker"][:2] == [0, owner["owner"]]
                for swing in swings) and sum(swing["damage"] for swing in swings) == npc["health"][0],
            "Expected damage to the chosen Goblin life from the equipped player")
    attack_xp = sum(40 * swing["damage"] for swing in swings)
    hp_xp = sum(133 * swing["damage"] // 10 for swing in swings)
    gained = [current - old for current, old in zip(defeated[0]["combat_xp"], prior["combat_xp"])]
    require(gained == [attack_xp, 0, 0, hp_xp] and defeated[1]["combat_xp"] == observer["combat_xp"],
            "Unexpected combat XP or observer received XP")
    session.checkpoint("goblin-defeated", defeated)
    await a.click((585, 185))
    await a.hover((571, 221))
    await asyncio.sleep(0.55)
    await a.capture("06-combat-reward")
    await b.capture("07-combat-observer")

    loot = await session.match("Bones pile", defeated[0]["tick"],
                               lambda pair: any(item["item"] == BONES for item in pair[0]["ground_items"]))
    bones = [item for item in loot[0]["ground_items"] if item["item"] == BONES]
    require(len(bones) == 1 and bones[0]["quantity"] == 1 and bones[0]["tile"] == goblin(defeated[0])["tile"],
            "Expected one Bones pile at the defeated Goblin's tile")
    session.checkpoint("bones-spawned", loot)


async def run(scenario, output, decoder):
    output.mkdir(parents=True)
    (output / "renderer.txt").write_text(await command("glxinfo", "-B") + "\n")
    async with AsyncExitStack() as resources:
        session = Session(resources, output)
        await session.start("combined", decoder)
        before = await session.match("both players in the same roster", session.observed_tick() - 1, lambda pair:
                                     pair[0]["players"] == pair[1]["players"]
                                     and len(pair[0]["players"]) == 2 and pair[0]["owner"] != pair[1]["owner"])
        a, b = session.windows
        await a.focus()
        await a.capture("01-a-arrival")
        await b.capture("01-b-arrival")
        session.checkpoint("arrival", before)
        await scenario(session, before)
    print("PASS", flush=True)


async def main(scenario, output, decoder):
    loop = asyncio.get_running_loop()
    loop.add_signal_handler(signal.SIGTERM, asyncio.current_task().cancel)
    try:
        await run(scenario, output, decoder)
    finally:
        loop.remove_signal_handler(signal.SIGTERM)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scenario", choices=("woodcutting", "melee"))
    parser.add_argument("output", type=Path, help="new evidence directory")
    parser.add_argument("--decoder", type=Path, default=Path("build/bin/eldoria_review_ticks"))
    args = parser.parse_args()
    scenario = woodcutting if args.scenario == "woodcutting" else melee
    try:
        asyncio.run(main(scenario, args.output.resolve(), args.decoder.resolve()))
    except (KeyboardInterrupt, asyncio.CancelledError) as error:
        parser.exit(130 if isinstance(error, KeyboardInterrupt) else 143, "Interrupted\n")
    except (OSError, RuntimeError, TimeoutError) as error:
        parser.exit(1, f"FAIL {error}\n")
