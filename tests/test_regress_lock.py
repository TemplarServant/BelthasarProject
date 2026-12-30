#!/usr/bin/env python3
"""One suite at a time in a tree, and a suite that died does not hold the next one back (ROM-free).

    python -m unittest discover -s tests
"""
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent

SUITE = """
import importlib.util, sys
spec = importlib.util.spec_from_file_location('regress', sys.argv[1])
regress = importlib.util.module_from_spec(spec)
spec.loader.exec_module(regress)
regress.one_suite_per_tree(sys.argv[2], labs=sys.argv[3] == 'labs')
print('started', flush=True)
sys.stdin.readline()
"""


class OneSuitePerTree(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def start(self, tree="tree", where="tree"):
        suite = subprocess.Popen([sys.executable, "-c", SUITE, str(ROOT / "tools" / "regress.py"), str(self.root / tree), where],
                                 stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.addCleanup(self.end, suite)
        return suite, suite.stdout.readline()

    def end(self, suite):
        suite.kill()
        suite.communicate()

    def test_the_second_is_refused(self):
        first, line = self.start()
        self.assertEqual(line, "started\n")
        second, line = self.start()
        self.assertIn("another suite is running in this tree", line)
        self.assertIn("process %d:" % first.pid, line)
        self.assertEqual(second.wait(timeout=20), 2)
        self.assertEqual(self.start("another tree")[1], "started\n")

    def test_the_mutation_labs_are_not_the_tree(self):
        self.assertEqual(self.start()[1], "started\n")
        self.assertEqual(self.start(where="labs")[1], "started\n")
        self.assertIn("another --mutate is running in this tree's labs", self.start(where="labs")[1])

    def test_a_suite_that_was_killed_holds_nothing(self):
        first, line = self.start()
        self.assertEqual(line, "started\n")
        self.end(first)
        self.assertEqual(self.start()[1], "started\n")

    def test_what_runs_nothing_is_not_refused(self):
        main = """
import importlib.util, sys
spec = importlib.util.spec_from_file_location('regress', sys.argv[1])
regress = importlib.util.module_from_spec(spec)
spec.loader.exec_module(regress)
taken = []
regress.one_suite_per_tree = lambda *a, **k: taken.append(1) or sys.exit(2)
sys.argv = ['regress.py'] + sys.argv[2:]
try:
    regress.main()
finally:
    print('lock asked for: %d' % len(taken))
"""
        output = self.root / "output.log"
        output.write_text("")
        for options, asked in ((["--list"], 0), (["--ran", str(output)], 0), (["--quick"], 1), (["--clear-oracle-cache"], 1),
                               (["--mutate", "no-such-check"], 1)):
            r = subprocess.run([sys.executable, "-c", main, str(ROOT / "tools" / "regress.py"), *options],
                               capture_output=True, text=True, errors="replace", cwd=ROOT, timeout=60)
            self.assertIn("lock asked for: %d" % asked, r.stdout, options)


class MutationsNamed(unittest.TestCase):
    def test_a_check_named_twice_runs_every_fault_named(self):
        spec = importlib.util.spec_from_file_location("regress", ROOT / "tools" / "regress.py")
        regress = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(regress)
        data = {"checks": [{"name": n, "mutations": [{}] * 4} for n in ("one", "two")]}
        for names, picked in ((["one@0", "two@1,3", "one@2"], [("one", {0, 2}), ("two", {1, 3})]),
                              (["one", "one@2"], [("one", None)]), (["one@2", "one"], [("one", None)])):
            with mock.patch.object(regress, "_mutate_in_labs", side_effect=lambda todo, jobs: todo):
                todo = regress.do_mutate(data, names, 1)
            self.assertEqual([(c["name"], only) for c, only in todo], picked)


if __name__ == "__main__":
    unittest.main()
