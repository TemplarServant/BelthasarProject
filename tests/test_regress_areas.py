#!/usr/bin/env python3
"""tools/regress.py --area and --ran (tools/ctlib/checkareas.py): every check has an area, and a check of an area that ran in
no saved output is named (ROM-free).

The suite is the real tools/regress.py in a git repository of its own; its checks are one-line Python commands.

    python -m unittest discover -s tests
"""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools" / "ctlib"))
import checkareas  # noqa: E402


def check(name, code="print('good')", **more):
    return dict({"name": name, "tier": "full", "argv": ["python", "-c", code], "inputs": [], "expect": ["good"]}, **more)


CHECKS = [check("map-walk", tier="quick"), check("map-boat"), check("fight-hit", tier="quick"),
          check("fight-map-exit"), check("fight-moved", mutations=[{"file": "src/core/world/world.c", "find": "a", "replace": "b"}])]
AREAS = {"map": {"names": ["^map-", "-map-"], "files": ["src/core/world"]}, "fight": {"names": ["^fight-"]}, "empty": {"names": ["zz"]}}


class TheRepositorysAreas(unittest.TestCase):
    def setUp(self):
        self.checks = json.loads((ROOT / checkareas.CHECKS).read_text(encoding="utf-8"))["checks"]
        self.areas = json.loads((ROOT / checkareas.AREAS).read_text(encoding="utf-8"))["areas"]

    def test_every_check_has_an_area(self):
        none = [c["name"] for c in self.checks if not checkareas.areas_of(c, self.areas)]
        self.assertEqual(none, [], "in no area of tools/regress_areas.json: --area would never run them")

    def test_every_pattern_finds_a_check(self):
        """A pattern or a name that finds nothing is a misspelling, or a check that went away."""
        names = {c["name"] for c in self.checks}
        for area, rule in self.areas.items():
            self.assertLessEqual(set(rule), {"what", "names", "argv", "files", "also"})
            self.assertEqual([n for n in rule.get("also", []) if n not in names], [], area)
            for kind in ("names", "argv", "files"):
                for p in rule.get(kind, []):
                    with self.subTest(area=area, pattern=p):
                        self.assertTrue(any(checkareas.areas_of(c, {area: {kind: [p]}}) for c in self.checks))


class Suite(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        shutil.copytree(ROOT / "tools" / "ctlib", self.root / "tools" / "ctlib",
                        ignore=shutil.ignore_patterns("__pycache__"))
        shutil.copy(ROOT / "tools" / "regress.py", self.root / "tools")
        (self.root / ".gitignore").write_text("build/\n__pycache__/\n")
        (self.root / checkareas.AREAS).write_text(json.dumps({"areas": AREAS}))
        self.checks(CHECKS)
        self.git("init", "-q")
        self.commit()

    def git(self, *args):
        subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@t", "-c", "core.autocrlf=false", *args],
                       cwd=self.root, check=True, capture_output=True)

    def commit(self):
        self.git("add", "-A")
        self.git("commit", "-q", "--allow-empty", "-m", "x")

    def checks(self, checks):
        (self.root / checkareas.CHECKS).write_text(json.dumps({"checks": checks}))

    def regress(self, *args, save=None, encoding="utf-8"):
        env = {k: v for k, v in os.environ.items() if not k.startswith(("CT_", "PT_", "GIT_"))}
        r = subprocess.run([sys.executable, "tools/regress.py", "--no-oracle-cache", *args], cwd=self.root, env=env,
                           capture_output=True, text=True, timeout=120)
        if save:
            (self.root / save).write_text(r.stdout, encoding=encoding)
        return r.returncode, r.stdout + r.stderr

    def ran(self, *args):
        code, out = self.regress(*args)
        return code, re.findall(r"^NOT RUN (\S+)", out, re.M), out.strip().splitlines()[-1], out

    def test_an_area_is_its_names_and_its_files(self):
        names = lambda *a: re.findall(r"^(\S+) +(?:quick|full) ", self.regress("--list", "--area", *a)[1], re.M)
        self.assertEqual(names("map"), ["map-walk", "map-boat", "fight-map-exit", "fight-moved"])
        self.assertEqual(names("map", "fight"), [c["name"] for c in CHECKS])
        self.assertEqual(names("map", "--quick"), ["map-walk"])
        code, out = self.regress("--area", "mpa")
        self.assertEqual((code, out.strip()), (2, "regress: no area mpa (map fight empty)"))

    def test_the_forgotten_are_named(self):
        self.regress("--quick", save="quick.txt")
        self.regress("--only", "map-boat", save="hand.txt")
        code, missing, last, _ = self.ran("--area", "map", "--ran", "quick.txt", "hand.txt")
        self.assertEqual((code, missing), (1, ["fight-map-exit", "fight-moved"]))
        self.assertEqual(last, "regress: map: 4 asked, 2 ran (1 in quick.txt, 1 in hand.txt), 2 not run, 0 failed")

    def test_nothing_forgotten(self):
        self.regress("--quick", save="quick.txt")
        self.regress("--area", "map", save="map.txt")
        code, missing, last, _ = self.ran("--area", "map", "--ran", "quick.txt", "map.txt")
        self.assertEqual((code, missing), (0, []))
        self.assertEqual(last, "regress: map: 4 asked, 4 ran (1 in quick.txt, 4 in map.txt), 0 not run, 0 failed")
        self.assertEqual(self.ran("--ran", "quick.txt", "map.txt")[:2], (0, []))

    def test_a_skip_a_time_limit_and_no_program_are_no_run(self):
        slow = "import time; print('good', flush=True); time.sleep(30)"
        self.checks([check("map-skip", inputs=["not there"]), check("map-slow", slow, timeout_s=2),
                     check("map-exe", argv=["no-such-program"]), check("map-bad", "print('bad')"), check("map-good")])
        self.commit()
        self.regress(save="all.txt")
        code, missing, last, out = self.ran("--area", "map", "--ran", "all.txt")
        self.assertEqual((code, missing), (1, ["map-skip", "map-slow", "map-exe"]), out)
        self.assertIn("NOT RUN map-slow  (TIMEOUT after 2s in all.txt)", out)
        self.assertIn("FAILED  map-bad", out)
        self.assertTrue(last.endswith("2 ran (2 in all.txt), 3 not run, 1 failed"), last)

    def test_a_run_cut_short_counts_what_passed(self):
        self.checks(CHECKS + [check("map-bad", "print('bad')")])
        self.commit()
        _, out = self.regress(save="all.txt")
        text = out[:out.index("\n\n")]                        # (the lines as the checks end; no table, no summary)
        self.assertNotIn("regress: 5 pass", text)
        (self.root / "cut.txt").write_text(text.replace("PASS map-boat", "stopped"))
        code, missing, _, out = self.ran("--area", "map", "--ran", "cut.txt@HEAD")
        self.assertEqual((code, missing), (1, ["map-boat", "map-bad"]))
        self.assertIn("cut.txt has a run with no last line: that its code stayed the same is the word of", out)

    def test_a_run_cut_short_does_not_count_by_itself(self):
        """Its code may have been edited meanwhile: only the last lines of a run would say so."""
        self.checks([check("map-edits", "open('tools/new.py', 'w'); print('good')"), check("map-walk")])
        self.commit()
        _, out = self.regress()
        text = out[:out.index("\n\n")] + "\n"
        self.assertEqual(len(checkareas.TREE.findall(text)), 1)
        (self.root / "tools" / "new.py").unlink()
        (self.root / "cut.txt").write_text(text)
        code, missing, last, out = self.ran("--area", "map", "--ran", "cut.txt")
        self.assertEqual((code, missing), (1, ["map-edits", "map-walk"]), out)
        self.assertIn("NOT RUN map-walk  (PASS in a run with no last line in cut.txt)", out)
        self.assertIn("cut.txt has a run with no last line: its checks do not count (cut.txt@<commit> would take them)", out)
        self.assertTrue(last.endswith("0 ran (0 in cut.txt), 2 not run, 0 failed"), last)
        self.regress("--only", "map-walk", save="walk.txt")   # after it in the same file, a whole run: that one counts
        (self.root / "both.txt").write_text(text + (self.root / "walk.txt").read_text())
        self.assertEqual(self.ran("--area", "map", "--ran", "both.txt")[:2], (1, ["map-edits"]))

    def test_powershells_file_is_read(self):
        self.regress("--area", "map", save="map.txt", encoding="utf-16")
        self.assertEqual(self.ran("--area", "map", "--ran", "map.txt")[:2], (0, []))

    def test_a_list_of_single_checks(self):
        """It names no tree of its own: refused, or taken at the word of who names one."""
        self.regress("--only", "map-boat", save="boat.txt")
        (self.root / "result.log").write_text("10:45 BUILD\n10:49 PASS map-walk 12s \n10:50 PASS fight-map-exit 1.5s \n"
                                              "11:01 FAIL fight-moved 604s TIMEOUT after 600s | MISS\n11:27 QUICK END 0\n")
        self.assertIn("refused: result.log", self.ran("--ran", "result.log")[3])
        code, missing, last, out = self.ran("--area", "map", "--ran", "result.log@HEAD", "boat.txt")
        self.assertEqual((code, missing), (1, ["fight-moved"]), out)
        self.assertIn("the tree of result.log is the one named on the command line", out)
        self.assertTrue(last.startswith("regress: map: 4 asked, 3 ran (2 in result.log, 1 in boat.txt)"), last)
        self.assertIn("refused: git does not know nothing", self.ran("--ran", "result.log@nothing")[3])
        self.commit()                                         # (the saved outputs: another tree)
        self.assertIn("of different trees", self.ran("--ran", "result.log@HEAD", "boat.txt")[3])
        self.assertIn("holds runs of different trees", self.ran("--ran", "boat.txt@HEAD")[3])   # (its own says another)

    def test_a_verdict_outside_a_run_is_refused(self):
        """In a file with a run that names its tree, a verdict of no run is not that tree's."""
        self.regress("--only", "map-boat", save="boat.txt")
        boat = (self.root / "boat.txt").read_text()
        first = boat.index("PASS map-boat")
        lines = {"list": "10:49 PASS map-walk 12s\n", "ended": "PASS map-walk (1.0s)\n", "table": "PASS  map-walk   1.0s\n"}
        texts = [(kind, line + boat) for kind, line in lines.items()] + [(kind, boat + line) for kind, line in lines.items()]
        for kind, text in texts + [("list inside", boat[:first] + lines["list"] + boat[first:])]:
            with self.subTest(kind=kind, first=text[:20]):
                (self.root / "mixed.txt").write_text(text)
                code, _, _, out = self.ran("--area", "map", "--ran", "mixed.txt")
                self.assertEqual(code, 2, out)
                self.assertIn("refused: mixed.txt has verdicts that do not say which tree they are of", out)
                self.assertNotIn("map-walk", self.ran("--area", "map", "--ran", "mixed.txt@HEAD")[1])

    def test_outputs_of_two_trees_are_refused(self):
        self.regress("--quick", save="quick.txt")
        (self.root / "tools" / "new.py").write_text("")       # a change not committed is another tree
        self.regress("--area", "map", save="map.txt")
        code, _, _, out = self.ran("--area", "map", "--ran", "quick.txt", "map.txt")
        self.assertEqual(code, 2)
        self.assertIn("refused: the outputs are of different trees", out)
        joined = (self.root / "quick.txt").read_text() + (self.root / "map.txt").read_text()
        (self.root / "one.txt").write_text(joined)
        self.assertIn("one.txt holds runs of different trees", self.ran("--ran", "one.txt")[3])

    def test_an_edit_during_the_run_is_refused(self):
        self.checks([check("map-edits", "open('tools/new.py', 'w'); print('good')")])
        self.commit()
        self.regress(save="all.txt")
        self.assertIn("all.txt holds runs of different trees", self.ran("--ran", "all.txt")[3])

    def test_an_output_that_names_no_tree_is_refused(self):
        self.regress(save="all.txt")
        text = (self.root / "all.txt").read_text()
        for name, bad in (("old", checkareas.TREE.sub("", text)), ("both", text + checkareas.TREE.sub("", text)),
                          ("copy", checkareas.TREE.sub("regress: tree unknown", text))):
            with self.subTest(name):
                (self.root / "bad.txt").write_text(bad)
                code, _, _, out = self.ran("--ran", "bad.txt")
                self.assertEqual(code, 2)
                self.assertIn("refused: bad.txt", out)

    def test_an_older_tree_is_asked_by_its_own_checks(self):
        self.regress("--area", "map", save="map.txt")
        self.checks(CHECKS + [check("map-new")])
        self.commit()
        self.assertEqual(self.ran("--area", "map", "--ran", "map.txt")[:2], (0, []))

    def test_an_area_with_no_check_is_no_answer(self):
        self.regress(save="all.txt")
        code, _, _, out = self.ran("--area", "empty", "--ran", "all.txt")
        self.assertEqual((code, "no check was asked for" in out), (2, True))


if __name__ == "__main__":
    unittest.main()
