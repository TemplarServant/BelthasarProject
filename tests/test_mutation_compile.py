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
        for d in ("src", "snes", "vorbis"):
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
                self.assertEqual(mutation_compile.syntax(CC, [], self.tree, "src/a.c", []) == "", good)

    def test_the_source_that_compiles_a_part(self):
        self.write("inner.h", "")
        self.write("outer.h", '#include "inner.h"\n')
        self.write("a.c", '#include "outer.h"\n#include "tail.c"\n')
        self.write("tail.c", "")
        self.write("b.c", '#include "inner.h"\n')
        self.assertEqual(mutation_compile.includers(self.tree, "inner.h"), ["src/a.c", "src/b.c"])
        self.assertEqual(mutation_compile.includers(self.tree, "tail.c"), ["src/a.c"])
        self.assertEqual(mutation_compile.includers(self.tree, "nobody.h"), [])

    def sweep(self, *mutations):
        """The tool's exit code and what it prints over these faults."""
        os.makedirs(os.path.join(self.tree, "tools"), exist_ok=True)
        Path(self.tree, "tools", "regress_checks.json").write_text(
            json.dumps({"checks": [{"name": "c", "mutations": list(mutations)}]}), encoding="utf-8")
        out = io.StringIO()
        with mock.patch.object(mutation_compile, "ROOT", self.tree), \
             mock.patch.object(mutation_compile.obj_identity, "sdl_flags", lambda: []), \
             mock.patch.object(sys, "argv", ["x", "--jobs", "1"]), contextlib.redirect_stdout(out):
            return mutation_compile.main(), out.getvalue()

    @unittest.skipUnless(CC, "no gcc or clang")
    def test_a_macro_is_compiled_where_it_is_used(self):
        self.write("part.h", "#define KEPT(s) ((s) + 1)\n")
        self.write("a.c", '#include "part.h"\nint a;\n')                               # includes the header, no use of it
        self.write("b.c", '#include "part.h"\nint f(int s) { return KEPT(s); }\n')
        fault = {"file": "src/part.h", "find": "((s) + 1)", "replace": "(moved(s))"}
        code, out = self.sweep(fault)
        self.assertEqual(code, 1)
        self.assertIn("REFUSED c@0", out)
        self.assertEqual(self.sweep(dict(fault, replace="((s) + 2)"))[0], 0)
        self.write("b.c", "int f(int s) { return s; }\n")                                # and with no use at all
        self.assertIn("UNREAD c@0", self.sweep(fault)[1])

    @unittest.skipUnless(CC, "no gcc or clang")
    def test_a_fault_the_compiler_does_not_read(self):
        self.write("a.c", "#if defined(NOBODY_SETS_THIS)\nint f(void) { return 0; }\n#endif\n"
                          "int g(void) { return 7; }\nint h(void) { return __LINE__; }\n")
        dead = {"file": "src/a.c", "find": "return 0;", "replace": "\nreturn gone(0);"}
        live = {"file": "src/a.c", "find": "return 7;", "replace": "return 8;"}
        code, out = self.sweep(live, dead, {"edits": [live, dead]}, dict(live, replace="return gone(7);"),
                               {"file": "src/panel.cpp", "find": "x", "replace": "y"})
        self.assertEqual(code, 1)
        self.assertIn("5 planted fault(s) in C and C++: 1 compile, 1 refused, 0 stale, 0 unproven, 2 unread, 1 not checked", out)
        for line in ("UNREAD c@1: it changes nothing", "UNREAD c@2: edit 1 changes nothing", "REFUSED c@3", "NOT CHECKED c@4: C++"):
            self.assertIn(line, out)
        self.assertEqual(self.sweep(live, dead)[0], 1)                                      # nobody declared it: a failure
        code, out = self.sweep(live, dict(dead, unread="only elsewhere"))
        self.assertEqual(code, 0)
        self.assertRegex(out, "NOT CHECKED c@1: .*: only elsewhere")
        self.assertEqual(self.sweep(dict(live, replace="return gone(7);", unread="x"))[0], 1)   # the field hides no refusal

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
