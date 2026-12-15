"""Socket-free checks for the paired skilling relay's observed wire data."""
from dataclasses import replace
import struct
import unittest

import paired_replay as replay


def pack(layout, *values):
    return struct.pack(">" + layout, *values)


class PairedReplayTest(unittest.TestCase):
    def setUp(self):
        self.traces = (replay.Trace(), replay.Trace())
        for owner, trace in enumerate(self.traces, 1):
            trace.frame(False, 0x03, pack("I", replay.DRAFT))
            trace.frame(True, 0x03, pack("IH", owner, 600))
        self.starter = [(replay.PICKAXE, 1), (replay.TINDERBOX, 1), (replay.LOG, 1), (replay.LOG, 1)]
        self.with_ore = self.starter + [(replay.ORE, 1)]
        self.after_light = self.with_ore.copy()
        self.after_light[2] = (0, 0)

    def emit_pair(self, number, bags, xp, revisions, stage, *, fire=None, ashes=False, outcomes=()):
        for index, trace in enumerate(self.traces):
            owner = index + 1
            roster = b"".join(pack("IHHBB", player, 3286, 3362, 0, 0) for player in (1, 2))
            trace.frame(True, 0x04, pack("IIBHH", number, 0, 0, 0, 2) + roster)
            bag = b"".join(pack("II", *slot) for slot in bags[index]) + bytes(8 * (28 - len(bags[index])))
            trace.frame(True, 0x05, pack("IIQ", number, owner, revisions[index]) + bag + pack("IBBBI", 0, 1, 0, 0, 0))
            key = replay.COPPER.encode()
            rock = pack("IQIHHBBBBB", 4, stage[0], 1, 3286, 3361, 0, 1, 1, stage[1], len(key)) + key
            mining, firemaking = xp[index]
            skill = pack("IIIBIBH", number, owner, mining, 1, firemaking, 1, 1)
            pose_count = pack("H", 0)
            fires = pack("H", int(fire is not None))
            if fire:
                fires += pack("IHHBIQ", *fire)
            trace.frame(True, 0x10, skill + rock + pose_count + fires)
            piles = pack("IHHH", number, 0, 1, int(ashes))
            if ashes:
                piles += pack("IIIHHB", 42, replay.ASH, 1, 3286, 3362, 0)
            trace.frame(True, 0x08, piles)
            if outcomes:
                trace.frame(True, 0x0A, pack("IIB", number, *outcomes[index]))
            self.assertNotIn(number, trace.ticks)
            trace.frame(True, 0x0B, pack("I", number))
        return tuple(trace.ticks[number] for trace in self.traces)

    def test_paired_authoritative_observations(self):
        initial = self.emit_pair(1, (self.starter,) * 2, ((0, 0),) * 2, (4, 4), (1, 0))
        mined = self.emit_pair(9, (self.with_ore, self.starter), ((175, 0), (0, 0)), (5, 4), (2, 1))
        ready = self.emit_pair(13, (self.with_ore, self.starter), ((175, 0), (0, 0)), (5, 4), (3, 0))
        for pair, revision, stage in ((initial, 1, 0), (mined, 2, 1), (ready, 3, 0)):
            rock, other = (tick.rocks[replay.COPPER] for tick in pair)
            self.assertEqual(rock, other)
            self.assertEqual((rock[0], rock[1], rock[-1]), (4, revision, stage))
        replay.check_rewards(initial, mined, 0, {replay.ORE: 1}, (175, 0))

        fields = (7, 3286, 3362, 0, 18, 118)
        fire = self.emit_pair(18, (self.after_light, self.starter), ((175, 400), (0, 0)), (6, 4), (3, 0), fire=fields)
        self.assertEqual(replay.shared_fire(fire), (7, ((3286, 3362, 0), 18, 118)))
        replay.check_rewards(ready, fire, 0, {replay.LOG: -1}, (0, 400))
        divergent = (((3286, 3362, 1), 18, 118),
                     ((3286, 3362, 0), 19, 118),
                     ((3286, 3362, 0), 18, 119))
        for lifetime in divergent:
            with self.subTest(lifetime=lifetime), self.assertRaisesRegex(RuntimeError, "active fire"):
                replay.shared_fire((fire[0], replace(fire[1], fires={7: lifetime})))
        expiry = self.emit_pair(118, (self.after_light, self.starter), ((175, 400), (0, 0)), (6, 4), (3, 0), ashes=True)
        self.assertEqual(expiry[0].fires, expiry[1].fires)
        self.assertFalse(expiry[0].fires)
        self.assertEqual(expiry[0].piles, expiry[1].piles)
        self.assertEqual(expiry[0].piles, {42: (replay.ASH, 1, (3286, 3362, 0))})

        observer_awarded = self.starter + [(replay.ASH, 1)]
        taken = self.emit_pair(119, (self.after_light, observer_awarded), ((175, 400), (0, 0)),
                               (6, 5), (3, 0), outcomes=((11, replay.UNAVAILABLE), (12, replay.COMPLETED)))
        for trace, sequence in zip(self.traces, (11, 12)):
            trace.frame(False, replay.TAKE, pack("II", sequence, 42))
            self.assertEqual(trace.requests, [(replay.TAKE, (sequence, 42))])
        self.assertEqual(replay.check_ashes_take(expiry, taken, 42, (11, 12)), 1)
        self.assertEqual(taken[1].items()[replay.ASH], 1)
        taken[0].events.append((0x0A, 11, replay.COMPLETED))
        with self.assertRaisesRegex(RuntimeError, "Exactly one Ashes completion"):
            replay.check_ashes_take(expiry, taken, 42, (11, 12))

    def test_rejects_owner_xp_leak(self):
        trace = self.traces[0]
        trace.frame(True, 0x04, pack("IIBHHIHHBB", 1, 0, 0, 0, 1, 1, 3286, 3362, 0, 0))
        trace.frame(True, 0x05, pack("IIQ", 1, 1, 4) + bytes(224) + pack("IBBBI", 0, 1, 0, 0, 0))
        with self.assertRaisesRegex(RuntimeError, "XP owner mismatch"):
            trace.frame(True, 0x10, pack("IIIBIBHHH", 1, 2, 175, 1, 0, 1, 0, 0, 0))

    def test_ignition_durations_follow_negotiated_tick_interval(self):
        for interval, ignition, lifetime in ((600, 4, 100), (300, 8, 200)):
            with self.subTest(interval=interval):
                trace = replay.Trace()
                trace.frame(False, 0x03, pack("I", replay.DRAFT))
                trace.frame(True, 0x03, pack("IH", 1, interval))
                self.assertEqual(trace.ticks_for(2400), ignition)
                self.assertEqual(trace.ticks_for(60_000), lifetime)


if __name__ == "__main__":
    unittest.main()
