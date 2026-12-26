#!/usr/bin/env python3
"""A check that is stopped -- by its time limit or with the suite -- leaves no process of its own running (ROM-free).

The false check is a script that starts a program of its own, as a tool of tools/ starts Belthasar.exe, and waits for it.
The program writes a byte every 50 ms: it is dead when its file stops growing.

    python -m unittest discover -s tests
"""
import importlib.util
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parent.parent

PROGRAM = """
import os, sys, time
open(sys.argv[1] + '.pid', 'w').write(str(os.getpid()))
end = time.time() + 60
while time.time() < end:
    with open(sys.argv[1], 'a') as f:
        f.write('.')
    time.sleep(0.05)
"""
CHECK = """
import subprocess, sys
print('the check started', flush=True)
subprocess.run([sys.executable, sys.argv[1], sys.argv[2]], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
"""
SUITE = """
import importlib.util, sys
spec = importlib.util.spec_from_file_location('regress', sys.argv[1])
regress = importlib.util.module_from_spec(spec)
spec.loader.exec_module(regress)
regress.stop_checks_on_signals()
check = {'name': 'false-check', 'argv': [sys.executable] + sys.argv[3:], 'timeout_s': 50}
with regress.concurrent.futures.ThreadPoolExecutor(max_workers=1) as ex:
    futs = [ex.submit(regress.run_check, check, sys.argv[2]) for _ in range(2)]
    for f in futs:
        f.result()
"""


def load_regress():
    spec = importlib.util.spec_from_file_location("regress", ROOT / "tools" / "regress.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class StoppedCheckLeavesNothing(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.beat = self.root / "beat"
        for name, text in (("program.py", PROGRAM), ("check.py", CHECK), ("suite.py", SUITE)):
            (self.root / name).write_text(text)
        self.args = [str(self.root / "check.py"), str(self.root / "program.py"), str(self.beat)]
        self.addCleanup(self.kill_program)

    def kill_program(self):
        """A failed test leaves the program alive: it is stopped here, by the pid it wrote."""
        pid = Path(str(self.beat) + ".pid")
        if pid.exists():
            try:
                os.kill(int(pid.read_text()), signal.SIGTERM)
            except OSError:
                pass

    def size(self):
        return self.beat.stat().st_size if self.beat.exists() else 0

    def assert_program_dead(self):
        self.assertGreater(self.size(), 0, "the program never ran: nothing was tested")
        time.sleep(0.5)                      # (a write already on its way)
        before = self.size()
        time.sleep(1.0)
        self.assertEqual(self.size(), before, "the check's program outlived it")

    def test_time_limit(self):
        check = {"name": "false-check", "argv": [sys.executable] + self.args, "timeout_s": 4}
        result = load_regress().run_check(check, str(self.root))
        self.assertEqual((result["status"], result["note"]), ("FAIL", "TIMEOUT after 4s"))
        self.assertIn("the check started", result["out"])
        self.assert_program_dead()

    def stop_suite(self, num):
        suite = subprocess.Popen([sys.executable, str(self.root / "suite.py"), str(ROOT / "tools" / "regress.py"),
                                  str(self.root)] + self.args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.addCleanup(suite.wait)
        self.addCleanup(suite.kill)
        end = time.time() + 20
        while not self.size() and time.time() < end:
            time.sleep(0.05)
        suite.send_signal(num)
        self.assertNotEqual(suite.wait(timeout=20), 0)
        self.assert_program_dead()           # (and the second check in the queue never started)

    @unittest.skipIf(os.name == "nt", "the console tells every process")
    def test_ctrl_c(self):
        self.stop_suite(signal.SIGINT)

    @unittest.skipIf(os.name == "nt", "Windows has no SIGTERM")
    def test_terminated(self):
        self.stop_suite(signal.SIGTERM)


if __name__ == "__main__":
    unittest.main()
