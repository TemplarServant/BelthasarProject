#!/usr/bin/env python3
"""A check never reads the player's own files: the options and the battery save beside the game (ROM-free).

    python -m unittest discover -s tests
"""
import importlib.util
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
spec = importlib.util.spec_from_file_location("regress", ROOT / "tools" / "regress.py")
regress = importlib.util.module_from_spec(spec)
spec.loader.exec_module(regress)

SHOW = "import os; [print(k, os.path.exists(os.environ[k]), os.environ[k]) for k in ('CT_SETTINGS', 'CT_SRAM')]"


class PlayerFiles(unittest.TestCase):
    def run_check(self, root, env=None):
        check = {"name": "shows-its-files", "argv": [sys.executable, "-c", SHOW], "expect": ["CT_SRAM"],
                 "env": env or {}, "timeout_s": 60}
        return regress.run_check(check, root)["out"]

    def test_options_of_the_shell_are_not_read(self):
        with tempfile.TemporaryDirectory() as root:
            mine = os.path.join(root, "ct_settings.ini")
            Path(mine).write_text("sync=free\n")
            with mock.patch.dict(os.environ, {"CT_SETTINGS": mine, "CT_SRAM": mine}):
                out = self.run_check(root)
            self.assertIn("CT_SETTINGS False", out)
            self.assertIn("CT_SRAM False", out)
            self.assertNotIn(mine, out)

    def test_an_options_file_left_by_the_last_run_is_removed(self):
        with tempfile.TemporaryDirectory() as root:
            left = Path(root, "build", "_regress_options", "shows-its-files.ini")
            left.parent.mkdir(parents=True)
            left.write_text("sync=free\n")
            self.assertIn("CT_SETTINGS False", self.run_check(root))

    def test_a_check_may_name_its_own(self):
        with tempfile.TemporaryDirectory() as root:
            own = Path(root, "own.ini")
            own.write_text("sync=free\n")
            self.assertIn("CT_SETTINGS True " + str(own), self.run_check(root, {"CT_SETTINGS": str(own)}))


if __name__ == "__main__":
    unittest.main()
