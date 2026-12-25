#!/usr/bin/env python3
"""One suite at a time in a tree, and a suite that died does not hold the next one back (ROM-free).

    python -m unittest discover -s tests
"""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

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


if __name__ == "__main__":
    unittest.main()
