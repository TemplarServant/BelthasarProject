"""The container of a saved moment (src/core/state/state_file.c): tests/state_file_test.c built and run, with the compiler's
watch over memory on Linux and macOS."""
import os
import subprocess
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, os.environ.get('CT_BUILD_DIR') or 'build', 'ct_state_file' + ('.exe' if os.name == 'nt' else ''))


class StateFile(unittest.TestCase):
    def test_container(self):
        b = subprocess.run([sys.executable, 'tools/build.py', 'ct_state_file'], cwd=ROOT, capture_output=True, text=True, errors='replace')
        self.assertEqual(b.returncode, 0, b.stdout[-3000:] + b.stderr[-1000:])
        r = subprocess.run([EXE], capture_output=True, text=True, errors='replace', timeout=120)
        print(r.stdout, end='')
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])


if __name__ == '__main__':
    unittest.main()
