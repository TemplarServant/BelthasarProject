#!/usr/bin/env python3
"""The oracle cache stores each run whole, whoever else writes the same path at the time (ROM-free).

The false oracle fills its dumps with one letter, the state's. A slow one stops with half of each file written until the
test lets it go on, so the order of the two runs is the test's, not the clock's.

    python -m unittest discover -s tests
"""
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock
import zlib

ROOT = Path(__file__).resolve().parent.parent
SIZES = {"": 983040, ".wram": 131072, ".vram": 65536, ".oam": 1568}
THUMBS = 400000                              # a file whose size the cache cannot check

PROGRAM = """
import os, sys, time
state, out = sys.argv[2:4]
letter = open(state, 'rb').read(1)
sizes = %r
files = {out + ext: n for ext, n in sizes.items()}
if os.environ.get('PEEK_THUMBS'):
    files[os.environ['PEEK_THUMBS']] = %d
half = {p: open(p, 'wb') for p in files}
for p, f in half.items():
    f.write(letter * (files[p] // 2)); f.flush()
if os.environ.get('FALSE_GATE'):
    gate = os.environ['FALSE_GATE']
    open(gate + '.half', 'w').close()
    end = time.time() + 30
    while not os.path.exists(gate + '.go') and time.time() < end:
        time.sleep(0.01)
for p, f in half.items():
    f.write(letter * (files[p] - files[p] // 2)); f.close()
print('peek: fb -> ' + out)
sys.exit(int(os.environ.get('FALSE_EXIT', '0')))
""" % (SIZES, THUMBS)


def load_cache():
    spec = importlib.util.spec_from_file_location("oracle_cache", ROOT / "tools" / "ctlib" / "oracle_cache.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class RunsAtTheSamePath(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        (self.root / "program.py").write_text(PROGRAM)
        self.exe = self.root / "ct.exe"
        self.exe.write_bytes(b"PEEK_THUMBS\0")
        for letter in "ab":
            (self.root / letter).write_text(letter)
        self.out = self.root / "out" / "dump.raw"
        self.thumbs = self.root / "out" / "thumbs"
        self.out.parent.mkdir()
        self.oracle_cache = load_cache()

    def real(self, argv, **kw):
        return subprocess.run([sys.executable, str(self.root / "program.py")] + argv[1:], **kw)

    def refuse(self, argv, **kw):
        self.fail("the run was not in the cache")

    def run_state(self, state, real=None, **env):
        env = dict(os.environ, PEEK_THUMBS=str(self.thumbs), **env)
        return self.oracle_cache.run([str(self.exe), "--peek", str(self.root / state), str(self.out)],
                                     dict(cwd=str(self.root), env=env, capture_output=True, text=True),
                                     real or self.real, cache=str(self.root / "cache"))

    def wait_for(self, path):
        end = time.time() + 20
        while not path.exists():
            self.assertLess(time.time(), end, "%s never came" % path.name)
            time.sleep(0.01)

    def assert_files(self, letter):
        for path, size in [(Path(str(self.out) + ext), n) for ext, n in SIZES.items()] + [(self.thumbs, THUMBS)]:
            data = path.read_bytes()
            self.assertEqual((len(data), set(data)), (size, {ord(letter)}), path.name)

    def assert_stored(self, letter):
        for path in self.out.parent.iterdir():
            path.unlink()
        result = self.run_state(letter, self.refuse)
        self.assertEqual((result.returncode, result.stdout.strip()), (0, "peek: fb -> %s" % self.out))
        self.assert_files(letter)

    def start_slow(self, state):
        gate = self.root / "gate"
        slow = threading.Thread(target=self.run_state, args=(state,), kwargs={"FALSE_GATE": str(gate)})
        slow.start()

        def release():
            Path(str(gate) + ".go").touch()
            slow.join()
        self.addCleanup(release)
        self.wait_for(Path(str(gate) + ".half"))
        return release

    def test_a_fast_run_inside_a_slow_one(self):
        release = self.start_slow("a")
        self.run_state("b")
        self.assert_files("b")
        release()
        self.assert_files("a")
        self.assert_stored("a")
        self.assert_stored("b")

    def test_a_run_that_starts_before_the_other_is_stored(self):
        release = []

        def then_the_other(argv, **kw):
            result = self.real(argv, **kw)
            release.append(self.start_slow("a"))
            return result
        self.run_state("b", then_the_other)
        release[0]()
        self.assert_stored("b")
        self.assert_stored("a")

    def test_a_hit_while_a_run_writes(self):
        self.run_state("b")
        release = self.start_slow("a")
        self.assert_stored("b")
        release()
        self.assert_stored("a")

    def test_a_relative_cache_and_a_run_in_another_folder(self):
        here = os.getcwd()
        self.addCleanup(os.chdir, here)
        os.chdir(self.root)
        (self.root / "elsewhere").mkdir()

        def run(real):
            return self.oracle_cache.run([str(self.exe), "--peek", str(self.root / "a"), str(self.out)],
                                         dict(cwd=str(self.root / "elsewhere"), capture_output=True, text=True,
                                              env=dict(os.environ, PEEK_THUMBS=str(self.thumbs))), real, cache="cache")
        make = tempfile.mkdtemp

        def before_3_12(dir, **kw):              # (Python 3.12 answers an absolute path whatever `dir` is)
            made = make(dir=dir, **kw)
            return made if os.path.isabs(dir) else os.path.relpath(made)
        with mock.patch.object(tempfile, "mkdtemp", before_3_12):
            self.assertEqual(run(self.real).returncode, 0)
        self.assert_files("a")
        self.assertEqual(run(self.refuse).returncode, 0)
        self.assertEqual(list((self.root / "elsewhere").iterdir()), [])

    def test_a_failed_run_is_not_stored(self):
        self.assertEqual(self.run_state("a", FALSE_EXIT="3").returncode, 3)
        self.assert_files("a")               # (what it wrote is where the call named it)
        calls = []

        def count(argv, **kw):
            calls.append(argv)
            return self.real(argv, **kw)
        self.run_state("a", count)
        self.assertEqual(len(calls), 1)

    def test_a_bad_entry_is_replaced_when_asked(self):
        self.run_state("a")
        for thumbs in (self.root / "cache").glob("*/*/r_env_PEEK_THUMBS"):
            thumbs.write_bytes(zlib.compress(b"b" * THUMBS))
        with mock.patch.dict(os.environ, CT_ORACLE_FRESH="1"):
            self.run_state("a")
        self.assert_stored("a")

    def test_nothing_is_left_behind(self):
        self.run_state("a")
        self.assert_stored("a")
        self.assertEqual(list((self.root / "cache" / "_run").iterdir()), [])
        self.assertEqual(len(list(self.out.parent.iterdir())), len(SIZES) + 1)

    def test_an_output_that_is_no_file_stays_as_named(self):
        argv = ["ct.exe", "--peek", "state", os.devnull]
        own, _, places, names = self.oracle_cache._own_outputs(argv, {}, str(self.root), str(self.root / "own"))
        self.assertEqual((own, places, names), (argv, [], []))


if __name__ == "__main__":
    unittest.main()
