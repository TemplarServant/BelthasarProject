#!/usr/bin/env python3
"""A tool's folder is the same for the same run and another for any other; two at once never share one (ROM-free).

    python -m unittest discover -s tests
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent.parent

TOOL = """
import os, sys
sys.path.insert(0, sys.argv.pop(1))
root = sys.argv.pop(1)
from ctlib.workdir import run_folder
d = run_folder('_tool', root)
print(d, os.path.exists(os.path.join(root, d)), flush=True)
os.makedirs(os.path.join(root, d))
sys.stdin.readline()
"""


class RunFolder(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = temporary.name

    def start(self, *args, **env):
        p = subprocess.Popen([sys.executable, "-c", TOOL, str(ROOT / "tools"), self.root, *args], env=dict(os.environ, **env),
                             stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.addCleanup(self.end, p)
        folder, stale = p.stdout.readline().split()
        self.assertEqual(stale, "False", "the folder still holds an earlier run")
        return p, folder

    def end(self, p):
        p.kill()
        p.communicate()

    def folder(self, *args, **env):
        p, folder = self.start(*args, **env)
        self.end(p)
        return folder

    def test_the_same_run_comes_back_to_its_folder(self):
        one = self.folder("190", "--frames", "40")
        self.assertEqual(self.folder("190", "--frames", "40"), one)
        self.assertEqual(self.folder("190", "--frames", "40", CT_ORACLE_CACHE="elsewhere"), one)

    def test_another_case_or_setting_has_another(self):
        one = self.folder("190")
        self.assertNotEqual(self.folder("0ef"), one)
        self.assertNotEqual(self.folder("190", CT_NO_ROM="1"), one)

    def test_the_same_run_twice_at_once(self):
        first, one = self.start("190")
        second, two = self.start("190")
        self.assertNotEqual(one, two)
        self.end(second)
        self.end(first)
        self.assertEqual(self.folder("190"), one)


if __name__ == "__main__":
    unittest.main()
