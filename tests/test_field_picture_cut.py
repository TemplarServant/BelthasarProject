#!/usr/bin/env python3
"""tools/field_picture_cmp.py from a frame inside a leg (ROM-free): the cartridge and the port are stand-ins that note what
they are asked to play, so what is tested is which frames of the leg's pad each side gets and how a cut state is kept.

    python -m unittest discover -s tests
"""
import contextlib
import io
import os
from pathlib import Path
import sys
import tempfile
import threading
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
with mock.patch.object(sys, "argv", ["test"]):
    import field_picture_cmp as F
P = F.P

PAD = [(1, 40), (0, 5), (2, 25), (4, 30)]
KEYS = [b for b, k in PAD for _ in range(k)]                   # the leg, a key a frame
LEGS = [{"name": "10_before", "pad": [(8, 3)]}, {"name": "20_leg", "pad": PAD}]
PICTURES = {
    "whole": dict(leg="20_leg", at=0, frames=90, own=True, clock=True),
    "early": dict(leg="20_leg", at=0, frames=30, own=True, clock=True),
    "cut-b": dict(leg="20_leg", at=50, frames=35, own=True, clock=True),
    "cut-a": dict(leg="20_leg", at=50, frames=10, own=True, clock=True, lag=-1),
    "other-cut": dict(leg="20_leg", at=70, frames=10, own=True, clock=True),
    "own-pace": dict(leg="20_leg", at=50, frames=10, own=True),
}


class Cuts(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.work = Path(temporary.name) / "work"
        self.log = []
        self.oracle = "one"
        key = lambda legs, i, oracle=None: "%d|%s" % (i, oracle or self.oracle)
        fresh = lambda path, want: os.path.exists(path) and Path(path).read_text() == want(None)
        for where, name, new in (
                (F, "WORK", str(self.work)), (F, "SCRATCH", str(self.work / "run")), (F, "PICTURES", PICTURES),
                (P, "TMP", str(self.work)), (P, "route", lambda: LEGS), (P, "ensure_states", lambda legs, upto: None),
                (P, "start_of", lambda legs, i: "start"), (P, "key_of", key), (P, "key_fresh", fresh),
                (P, "oracle_play", self.play), (P, "oracle_picture", self.picture), (P, "port_timeline", self.port),
                (P, "oracle_tape", lambda *a: 0), (P, "oracle_timeline", lambda *a: []), (P, "load_tapes", lambda *a: None)):
            patch = mock.patch.object(where, name, new)
            patch.start()
            self.addCleanup(patch.stop)

    @staticmethod
    def keys(pad):
        return [b for b, k in pad for _ in range(k)]

    @staticmethod
    def frame(state):
        return 0 if state == "start" else int(Path(state).read_text())

    def play(self, start, pad, out, png=None):
        at, keys = self.frame(start), self.keys(pad)
        self.assertEqual(keys, KEYS[at:at + len(keys)])           # the leg's own next frames
        self.log.append(("play", at, len(keys)))
        os.makedirs(os.path.dirname(out), exist_ok=True)
        Path(out).write_text(str(at + len(keys)))
        return True

    def picture(self, start, pad, cache=False):
        self.play(start, pad, os.path.join(P.TMP, "cmp_end.state"))
        return bytes([self.frame(os.path.join(P.TMP, "cmp_end.state"))] * 6)

    def port(self, start, pad, first=0, near=False):
        """The port's picture P + 1 is the cartridge's P: every picture fits at -1."""
        at, end = self.frame(start), sum(k for _, k in pad)
        self.assertEqual(self.keys(pad), KEYS[at:at + end])
        self.log.append(("port", at, end, first or P.walkscript(pad).split(":")[0]))
        return [], {k: bytes([at + end + k + 1] * 6) for k in P.SHOTS}

    def leg(self, *at):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            rc = F.run_leg("20_leg", False, *at)
        self.assertEqual(rc, 0, out.getvalue())
        return out.getvalue().splitlines()

    def twice(self, ask, line, rc):
        """[`near` of each run], what is told; a run with few frames painted says `line` / `rc`, a fully painted one "full"."""
        runs, out = [], io.StringIO()

        def grade(near):
            runs.append(near)
            print(line if near else "full")
            return rc if near else "whole"
        with contextlib.redirect_stdout(out):
            told = ask(grade)
        return runs, out.getvalue().strip(), told

    def test_what_differs_with_few_frames_painted_is_told_from_a_full_run(self):
        same, other = ("fieldpicture: x leg 20 +9 frames of the leg's pad: %d px differ at port -1" % n for n in (0, 12))
        ask = lambda grade: F.told_once(lambda: grade(F.NEAR))
        self.assertEqual(self.twice(ask, same, 0), ([True], same, 0))
        self.assertEqual(self.twice(ask, other, 0), ([True, False], "full", "whole"))
        self.assertEqual(self.twice(ask, same, 1), ([True, False], "full", "whole"))
        self.assertTrue(F.NEAR)

        def leg(grade):
            with mock.patch.object(P, "cmp_leg_once", lambda legs, i, verbose, pictures, near: grade(near)):
                return P.cmp_leg(LEGS, 1, False, True)
        self.assertEqual(self.twice(leg, same, True), ([True], same, True))
        self.assertEqual(self.twice(leg, other, True), ([True, False], "full", "whole"))
        self.assertEqual(self.twice(leg, same, False), ([True, False], "full", "whole"))

    def test_the_legs_start_is_one_pass(self):
        lines = self.leg()
        self.assertEqual(lines, ["fieldpicture: %s leg 20 +%d frames of the leg's pad: 0 px differ at port -1" % x
                                 for x in (("early", 30), ("whole", 90))])
        self.assertEqual(self.log, [("port", 0, 90, 8), ("play", 0, 30), ("play", 30, 60)])

    def test_a_cut_is_one_pass_from_its_frame(self):
        lines = self.leg(50)
        self.assertEqual(lines, ["fieldpicture: %s leg 20 f50 +%d frames of the leg's pad: 0 px differ at port -1" % x
                                 for x in (("cut-a", 10), ("cut-b", 35))])
        self.assertEqual(self.log, [("play", 0, 50), ("port", 50, 35, KEYS[49]), ("play", 50, 10), ("play", 60, 25)])

    def test_the_line_of_a_pass_is_the_pictures_own(self):
        for at in (0, 50):
            for line in self.leg(at):
                out = io.StringIO()
                with contextlib.redirect_stdout(out):
                    F.run(line.split()[1], False)
                self.assertEqual(out.getvalue().strip(), line)

    def test_a_cut_is_kept_and_a_later_one_goes_on_from_it(self):
        first, again = F.state_at(LEGS, 1, 50), F.state_at(LEGS, 1, 50)
        self.assertEqual((first, self.frame(first), self.log), (again, 50, [("play", 0, 50)]))
        self.assertEqual(self.frame(F.state_at(LEGS, 1, 70)), 70)
        self.assertEqual(self.frame(F.state_at(LEGS, 1, 20)), 20)
        self.assertEqual(self.log[1:], [("play", 50, 20), ("play", 0, 20)])
        self.assertEqual(sorted(os.listdir(self.work)), sorted("leg20_f%d.state%s" % (n, x) for n in (20, 50, 70)
                                                               for x in ("", ".key")))

    def test_another_oracles_cut_is_made_again_and_starts_nothing(self):
        F.state_at(LEGS, 1, 50)
        self.oracle = "two"
        F.state_at(LEGS, 1, 70)
        F.state_at(LEGS, 1, 50)
        self.assertEqual(self.log, [("play", 0, 50), ("play", 0, 70), ("play", 0, 50)])

    def test_two_runs_at_once_each_get_a_whole_state(self):
        """The second starts while the first plays, and ends first: neither takes the other's file away."""
        inside, done, real, got = threading.Event(), threading.Event(), self.play, []

        def slow(start, pad, out, png=None):
            ok = real(start, pad, out)
            if threading.current_thread() is not threading.main_thread():
                inside.set()
                done.wait(10)
            return ok
        with mock.patch.object(P, "oracle_play", slow):
            t = threading.Thread(target=lambda: got.append(F.state_at(LEGS, 1, 50)))
            t.start()
            self.assertTrue(inside.wait(10))
            self.assertFalse(os.path.exists(F.cut_path(LEGS, 1, 50)))     # nothing in its place until it is whole
            mine = F.state_at(LEGS, 1, 50)
            self.assertEqual(self.frame(mine), 50)
            done.set()
            t.join(10)
        self.assertEqual((got, self.frame(mine), F.cut_fresh(LEGS, 1, 50)), ([mine], 50, True))


if __name__ == "__main__":
    unittest.main()
