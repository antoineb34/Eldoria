#!/usr/bin/env python3
"""Observe two stock v4 skilling clients through separate loopback relays."""
import argparse
import asyncio
from collections import Counter
from dataclasses import dataclass, field
import json
import struct

DRAFT = 0x534B4C01
MINE, LIGHT, TAKE = 0x0B, 0x0C, 0x05
ACCEPTED, COMPLETED, UNAVAILABLE = 0, 1, 8
PICKAXE, TINDERBOX, LOG, ORE, ASH = 1265, 590, 1511, 436, 592
COPPER = "varrock-southeast-copper"


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


class Reader:
    def __init__(self, payload):
        self.payload = payload
        self.offset = 0

    def read(self, fields):
        layout = ">" + fields
        values = struct.unpack_from(layout, self.payload, self.offset)
        self.offset += struct.calcsize(layout)
        return values

    def end(self):
        require(self.offset == len(self.payload), "Unexpected payload tail")


@dataclass
class Tick:
    number: int
    players: dict
    owner: int = 0
    revision: int = 0
    bag: tuple = ()
    skills: tuple = ()
    rocks: dict = field(default_factory=dict)
    fires: dict = field(default_factory=dict)
    poses: list = field(default_factory=list)
    piles: dict = field(default_factory=dict)
    events: list = field(default_factory=list)
    pile_pages: list = field(default_factory=list)

    def items(self):
        result = Counter()
        for item, quantity in self.bag:
            if item:
                result[item] += quantity
        return +result


class Trace:
    def __init__(self):
        self.connected = False
        self.error = None
        self.owner = None
        self.tick_milliseconds = None
        self.catalog = None
        self.pending = None
        self.ticks = {}
        self.requests = []

    def ticks_for(self, milliseconds):
        require(self.tick_milliseconds, "Missing server tick interval")
        ticks, remainder = divmod(milliseconds, self.tick_milliseconds)
        require(ticks > 0 and remainder == 0, "Duration does not match the server tick interval")
        return ticks

    def frame(self, server, opcode, payload):
        if not server:
            if opcode == 0x03:
                self.catalog, = struct.unpack(">I", payload)
                require(self.catalog == DRAFT, "Stock client must use --skilling-draft")
            if opcode in (MINE, LIGHT, TAKE):
                layout = {MINE: ">IIQ", LIGHT: ">IBBQ", TAKE: ">II"}[opcode]
                self.requests.append((opcode, struct.unpack(layout, payload)))
            return
        if opcode == 0x02:
            raise RuntimeError("Server refused draft content admission")
        if opcode == 0x03:
            require(self.catalog == DRAFT and self.owner is None, "Unexpected admission")
            self.owner, self.tick_milliseconds = struct.unpack(">IH", payload)
            return
        reader = Reader(payload)
        if opcode == 0x04:
            number, _, _, _, count = reader.read("IIBHH")
            require(self.pending is None and self.owner is not None, "Overlapping ticks or no admission")
            require(not self.ticks or number > max(self.ticks), "Tick order regressed")
            players = {}
            for _ in range(count):
                player, x, y, plane, _ = reader.read("IHHBB")
                players[player] = x, y, plane
            reader.end()
            self.pending = Tick(number, players)
            return
        if opcode not in (0x05, 0x08, 0x09, 0x0A, 0x0B, 0x10):
            return
        tick = self.pending
        number, = reader.read("I")
        require(tick is not None and tick.number == number, "Frame is outside its tick")
        if opcode == 0x05:
            require(tick.owner == 0, "Duplicate bag frame")
            tick.owner, tick.revision = reader.read("IQ")
            tick.bag = tuple(reader.read("II") for _ in range(28))
            reader.read("IBBBI")
        elif opcode == 0x10:
            require(not tick.skills, "Duplicate skilling frame")
            owner, mine, mine_level, fire, fire_level = reader.read("IIBIB")
            require(owner == tick.owner == self.owner, "Skilling XP owner mismatch")
            tick.skills = mine, fire, mine_level, fire_level
            count, = reader.read("H")
            for _ in range(count):
                rock, rev, definition, x, y, plane, width, length, stage, size = reader.read("IQIHHBBBBB")
                key = reader.read(f"{size}s")[0].decode()
                require(key not in tick.rocks, "Duplicate placement key")
                tick.rocks[key] = rock, rev, definition, (x, y, plane), width, length, stage
            count, = reader.read("H")
            for _ in range(count):
                tick.poses.append(reader.read("IBIII"))
            count, = reader.read("H")
            for _ in range(count):
                fire, x, y, plane, start, expires = reader.read("IHHBIQ")
                require(fire not in tick.fires and start <= number < expires, "Invalid fire lifetime")
                tick.fires[fire] = (x, y, plane), start, expires
        elif opcode == 0x08:
            index, pages, count = reader.read("HHH")
            require(index == len(tick.pile_pages) and index < pages, "Wrong pile page order")
            tick.pile_pages.append(pages)
            for _ in range(count):
                pile, item, quantity, x, y, plane = reader.read("IIIHHB")
                require(pile not in tick.piles, "Duplicate pile ID")
                tick.piles[pile] = item, quantity, (x, y, plane)
        elif opcode in (0x09, 0x0A):
            sequence, code = reader.read("IB")
            if opcode == 0x09:
                reader.read("I")
            tick.events.append((opcode, sequence, code))
        else:
            require(tick.owner == self.owner and tick.skills and self.owner in tick.players,
                    "Incomplete tick or inconsistent recipient")
            require(tick.pile_pages and all(pages == len(tick.pile_pages) for pages in tick.pile_pages),
                    "Incomplete ground-pile pages")
            self.ticks[number] = tick
            self.pending = None
            require(len(self.ticks) <= 4096, "Replay exceeded the retained tick budget")
        reader.end()


async def relay(trace, client, client_writer, upstream_port):
    if trace.connected:
        trace.error = "A replay port received a second connection"
        client_writer.close()
        return
    trace.connected = True
    upstream_writer = None
    tasks = []

    async def copy(reader, writer, server):
        while True:
            header = await reader.readexactly(3)
            length, opcode = struct.unpack(">HB", header)
            require(length <= 4096, "Oversized frame")
            payload = await reader.readexactly(length)
            trace.frame(server, opcode, payload)
            writer.write(header + payload)
            await writer.drain()

    try:
        upstream, upstream_writer = await asyncio.open_connection("127.0.0.1", upstream_port)
        tasks = [asyncio.create_task(copy(client, upstream_writer, False)),
                 asyncio.create_task(copy(upstream, client_writer, True))]
        done, _ = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
        for task in done:
            task.result()
    except (RuntimeError, OSError, EOFError, struct.error) as error:
        trace.error = f"{type(error).__name__}: {error}"
    finally:
        for task in tasks:
            task.cancel()
        await asyncio.gather(*tasks, return_exceptions=True)
        client_writer.close()
        if upstream_writer:
            upstream_writer.close()


def emit(label, tick, **data):
    print(json.dumps(dict(label=label, tick=tick, **data), sort_keys=True), flush=True)


def report_pair(label, pair):
    sample = pair[0]
    emit(label, sample.number, players=sample.players, rocks=sample.rocks, fires=sample.fires,
         piles=sample.piles, poses=sample.poses, owners=[
             dict(id=t.owner, inventory_revision=t.revision, bag=t.bag, skills=t.skills, events=t.events)
             for t in pair])


def check_rewards(before, after, actor, changes, xp):
    for index, (old, new) in enumerate(zip(before, after)):
        expected = old.items()
        if index == actor:
            expected.update(changes)
        require(new.owner == old.owner, "Reward compared across different recipients")
        require(new.items() == +expected, f"Unexpected bag delta for owner {new.owner}")
        require(new.revision == old.revision + (index == actor), "Inventory revision delta mismatch")
        require(new.skills[:2] == tuple(value + (xp[i] if index == actor else 0)
                                       for i, value in enumerate(old.skills[:2])),
                f"Unexpected private XP delta for owner {new.owner}")
        if index != actor:
            require(new.bag == old.bag, "Observer's private slots changed")


def shared_fire(pair):
    require(len(pair[0].fires) == 1 and pair[0].fires == pair[1].fires,
            "Peers disagree on active fire")
    return next(iter(pair[0].fires.items()))


def check_ashes_take(before, after, ash_id, sequences):
    require(all(ash_id not in tick.piles for tick in after), "Ashes pile still visible")
    completions = [(0x0A, sequence, COMPLETED) in tick.events
                   for tick, sequence in zip(after, sequences)]
    require(sum(completions) == 1, "Exactly one Ashes completion must accompany removal")
    winner = completions.index(True)
    loser = 1 - winner
    losing_events = after[loser].events
    require((0x0A, sequences[loser], UNAVAILABLE) in losing_events or
            (0x09, sequences[loser], UNAVAILABLE) in losing_events,
            "Both Takes must resolve in the same complete tick. Repeat if the second click arrived late.")
    check_rewards(before, after, winner, {ASH: 1}, (0, 0))
    return winner


async def run(port, timeout):
    traces = [Trace(), Trace()]
    listeners = []

    async def wait(label, probe):
        async def poll():
            while True:
                for trace in traces:
                    require(trace.error is None, trace.error)
                result = probe()
                if result is not None:
                    return result
                await asyncio.sleep(0.025)
        try:
            return await asyncio.wait_for(poll(), timeout)
        except TimeoutError as error:
            raise RuntimeError(f"Timed out waiting for {label}") from error

    def pair(number):
        return tuple(trace.ticks[number] for trace in traces)

    async def match(label, after, predicate):
        cursor = after

        def probe():
            nonlocal cursor
            common = traces[0].ticks.keys() & traces[1].ticks.keys()
            for number in sorted(number for number in common if number > cursor):
                cursor = number
                snapshots = pair(number)
                if predicate(snapshots):
                    return snapshots
            return None
        return await wait(label, probe)

    async def request(actor, start, opcode):
        def probe():
            requests = [r for code, r in traces[actor].requests[start:] if code == opcode]
            require(len(requests) <= 1, f"Repeated opcode {opcode} by client {actor + 1}")
            return requests[0] if requests else None
        return await wait("stock outbound request", probe)

    async def mine_round(actor, before):
        before_rock = before[0].rocks[COPPER]
        require(before[1].rocks[COPPER] == before_rock and before_rock[-1] == 0,
                "Peers disagree on the ready Copper rock")
        start = len(traces[actor].requests)
        print(f"Client {actor + 1}: Mine Copper once and let the action finish.", flush=True)
        sequence, rock, revision = await request(actor, start, MINE)
        require((rock, revision) == before_rock[:2], "Mine did not use the current rock reference")
        depleted = await match("shared depletion", before[0].number,
                               lambda ticks: ticks[actor].rocks[COPPER][-1] == 1)
        depleted_rock = depleted[actor].rocks[COPPER]
        require(depleted_rock == (rock, revision + 1, *before_rock[2:-1], 1)
                and depleted[1 - actor].rocks[COPPER] == depleted_rock,
                "Depletion changed identity or was not shared")
        require((0x0A, sequence, COMPLETED) in depleted[actor].events and not depleted[1 - actor].events,
                "Missing private Mine completion")
        check_rewards(before, depleted, actor, {ORE: 1}, (175, 0))
        report_pair(f"client-{actor + 1}-depletion", depleted)
        revived = await match("shared revival", depleted[0].number,
                              lambda ticks: ticks[actor].rocks[COPPER][-1] == 0)
        expected = (rock, revision + 2, *before_rock[2:-1], 0)
        require(revived[0].number == depleted[0].number + traces[actor].ticks_for(2400) and
                all(t.rocks[COPPER] == expected for t in revived), "Wrong shared revival revision or tick")
        report_pair(f"client-{actor + 1}-revival", revived)
        return revived

    try:
        for trace in traces:
            async def accept(reader, writer, trace=trace):
                await relay(trace, reader, writer, port)
            listeners.append(await asyncio.start_server(accept, "127.0.0.1", 0))
        emit("relay-ports", None, ports=[server.sockets[0].getsockname()[1] for server in listeners])
        before = await match("two admitted clients", 0, lambda ticks: all(COPPER in t.rocks for t in ticks))
        require(before[0].owner != before[1].owner, "Both relays reported the same owner")
        require(traces[0].tick_milliseconds == traces[1].tick_milliseconds,
                "Peers reported different server tick intervals")
        require(all(t.items() == Counter({PICKAXE: 1, TINDERBOX: 1, LOG: 2}) and
                    t.skills[:2] == (0, 0) for t in before), "Incorrect starter kit or XP")
        report_pair("starter", before)
        before = await mine_round(0, before)
        before = await mine_round(1, before)

        start = len(traces[0].requests)
        origin = before[0].players[before[0].owner]
        print("Client 1: walk to clear nearby ground, wait for arrival, then Use Tinderbox on Logs once.",
              flush=True)
        sequence, tool, log, revision = await request(0, start, LIGHT)
        accepted = await match("private ignition receipt", before[0].number,
                               lambda ticks: (0x09, sequence, ACCEPTED) in ticks[0].events)
        report_pair("ignition-accepted", accepted)
        site = accepted[0].players[accepted[0].owner]
        require(site != origin and site[2] == origin[2], "Client 1 did not walk on the Copper pit plane")
        require(accepted[0].revision == revision and accepted[0].bag[tool][0] == TINDERBOX and
                accepted[0].bag[log][0] == LOG and not accepted[1].events, "Invalid or leaked ignition receipt")
        lit = await match("both clients see one fire", accepted[0].number, lambda ticks: bool(ticks[0].fires))
        fire_id, (tile, start_tick, expiry) = shared_fire(lit)
        require(tile == site and lit[0].number == start_tick == accepted[0].number + traces[0].ticks_for(2400) and
                expiry == start_tick + traces[0].ticks_for(60_000), "Wrong authoritative fire site or timing")
        require((0x0A, sequence, COMPLETED) in lit[0].events and not lit[1].events,
                "Missing private ignition completion")
        actor = lit[0].owner
        west = (site[0] - 1, site[1], site[2])
        require(lit[0].players[actor] in (site, west) and
                lit[1].players[actor] == lit[0].players[actor],
                "Peers disagree on the actor's ignition position or west step")
        check_rewards(accepted, lit, 0, {LOG: -1}, (0, 400))
        report_pair("ignition", lit)

        print("Both clients: walk to the fire tile if you are off it. Capture both views while the fire is active. "
              "Both operators should be ready to Take the same Ashes as soon as the pile appears.",
              flush=True)
        expiry_pair = await match("both peers receive the expiry tick", expiry - 1, lambda _: True)
        require(expiry_pair[0].number == expiry, "Missing exact shared expiry tick")
        for number in range(start_tick, expiry):
            require(all(number in trace.ticks for trace in traces), f"Missing shared fire tick {number}")
            require(all(t.fires == {fire_id: (site, start_tick, expiry)} for t in pair(number)),
                    f"Fire visibility or identity changed at tick {number}")
        require(all(not t.fires and t.players[t.owner] == site for t in expiry_pair),
                "Both clients must stand on the fire site at exact expiry")
        require(len(expiry_pair[0].piles) == 1 and expiry_pair[0].piles == expiry_pair[1].piles,
                "Expiry must publish exactly one shared Ashes pile")
        ash_id, stack = next(iter(expiry_pair[0].piles.items()))
        require(stack == (ASH, 1, site), "Wrong Ashes item, count, tile or plane")
        report_pair("expiry-with-public-ashes", expiry_pair)
        print("Both clients: Take the visible Ashes once. Use both operators together.", flush=True)

        takes = []
        for index, trace in enumerate(traces):
            seq, pile_id = await request(index, 0, TAKE)
            require(pile_id == ash_id, "Take used a different pile ID")
            takes.append(seq)
        removed = await match("one Ashes award and removal", expiry,
                              lambda ticks: all(ash_id not in t.piles for t in ticks))
        winner = check_ashes_take(expiry_pair, removed, ash_id, takes)
        report_pair("contested-ashes-removed", removed)
        emit("pass", removed[0].number, ash_id=ash_id, winner=removed[winner].owner)
    finally:
        for listener in listeners:
            listener.close()
            await listener.wait_closed()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server-port", type=int, required=True)
    parser.add_argument("--timeout", type=float, default=180)
    args = parser.parse_args()
    if not 1 <= args.server_port <= 65535 or args.timeout <= 0:
        parser.error("Expected a loopback port and a positive timeout")
    try:
        asyncio.run(run(args.server_port, args.timeout))
    except (RuntimeError, OSError, EOFError, struct.error, IndexError, KeyError) as error:
        parser.exit(1, f"FAIL {error}\n")
