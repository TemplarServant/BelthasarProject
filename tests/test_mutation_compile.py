#!/usr/bin/env python3
"""tools/mutation_compile.py's verdict on a source, and the SKIP of a check whose program is not on PATH.

Run with python3 -m unittest discover -s tests. Reads no source of the game and no ROM.
"""

import contextlib
import io
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import mutation_compile  # noqa: E402
import regress  # noqa: E402

CC = shutil.which("gcc") or shutil.which("clang")


class Verdict(unittest.TestCase):
    def setUp(self):
        self.tree = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tree)
        for d in ("src", "snes"):
            os.makedirs(os.path.join(self.tree, d))
        self.write("part.h", "struct S { int kept; };\n")

    def write(self, name, text):
        Path(self.tree, "src", name).write_text(text, encoding="utf-8")

    @unittest.skipUnless(CC, "no gcc or clang")
    def test_what_is_refused(self):
        for body, good in (("return s->kept;", True), ("int unused; return s->kept;", True), ("return s->gone;", False),
                           ("return moved(s);", False), ("else return 1;", False)):
            with self.subTest(body=body):
                self.write("a.c", '#include "part.h"\nint f(struct S* s) { %s }\n' % body)
                self.assertEqual(mutation_compile.syntax(CC, [], self.tree, "src/a.c") == "", good)

    def test_the_source_that_compiles_a_part(self):
        self.write("inner.h", "")
        self.write("outer.h", '#include "inner.h"\n')
        self.write("a.c", '#include "outer.h"\n#include "tail.c"\n')
        self.write("tail.c", "")
        self.assertEqual(mutation_compile.includer(self.tree, "inner.h"), "src/a.c")
        self.assertEqual(mutation_compile.includer(self.tree, "tail.c"), "src/a.c")
        self.assertIsNone(mutation_compile.includer(self.tree, "nobody.h"))


    @unittest.skipUnless(CC, "no gcc or clang")
    def test_nothing_proved_is_a_failure(self):
        fault = {"file": "src/a.c", "find": "return 0;", "replace": "return 1;"}
        cases = (("int f(void) { return 0; }\n", {}, [], 0),                         # it compiles
                 ("int f(void) { return 0; }\n", {}, ["nobody"], 1),                 # no check has that name
                 ("int f(void) { return 0; } broken\n", {}, [], 1),                  # the file never compiled
                 ("int f(void) { return 0; }\n", {"os": "none"}, [], 1))             # the only fault is another system's
        os.makedirs(os.path.join(self.tree, "tools"))
        for text, extra, names, want in cases:
            with self.subTest(text=text, extra=extra, names=names):
                self.write("a.c", text)
                Path(self.tree, "tools", "regress_checks.json").write_text(
                    json.dumps({"checks": [{"name": "c", "mutations": [dict(fault, **extra)]}]}), encoding="utf-8")
                with mock.patch.object(mutation_compile, "ROOT", self.tree), \
                     mock.patch.object(mutation_compile.obj_identity, "sdl_flags", lambda: []), \
                     mock.patch.object(sys, "argv", ["x", "--jobs", "1"] + names), contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(mutation_compile.main(), want)


class NeedsTool(unittest.TestCase):
    def test_skip(self):
        check = {"name": "x", "argv": ["python", "-c", "print('ran')"], "expect": ["ran"], "needs_tool": ["no-such-program", "nor-this"]}
        r = regress.run_check(check)
        self.assertEqual((r["status"], r["note"]), ("SKIP", "no no-such-program or nor-this on PATH"))
        self.assertEqual(regress.missing_tool(dict(check, needs_tool=["no-such-program", Path(sys.executable).name])),
                         "" if shutil.which(Path(sys.executable).name) else "no no-such-program or %s on PATH" % Path(sys.executable).name)


if __name__ == "__main__":
    unittest.main()
