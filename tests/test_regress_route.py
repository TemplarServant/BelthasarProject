#!/usr/bin/env python3
"""A check of a few route legs is graded on the whole route's run when the suite makes both, by the same whole lines, and
runs its own command whenever that run does not hold its legs (tools/regress.py route_grade; ROM-free).

The suite is the real tools/regress.py in a tree of its own, over a playthrough.py that plays nothing: it prints the lines
of the file `legs` and notes each of its runs in the folder `runs`.

    python -m unittest discover -s tests
"""
import importlib.util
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
ROUTES = ("playthrough-legs-vs-rule-cartridge", "playthrough-legs-on-the-cartridges-clock")

PLAYTHROUGH = """
import os, sys, time
a = sys.argv[2:]
open('runs/%d' % os.getpid(), 'w').write(' '.join(a))        # (a file each: two run at once)
todo = None if a[0] == 'all' else a[0].split(',')
legs = [l.rstrip().split('|', 1) for l in open('legs')]
if todo is None and os.path.exists('swap'):           # a file changes while the route runs, its size and date the same
    f, text = open('swap').read().split('|')
    s = os.stat(f)
    open(f, 'w').write(text)
    os.utime(f, ns=(s.st_atime_ns, s.st_mtime_ns + 10**9 * ('later' in text)))
n = 0
for name, text in legs:
    if todo is None or name in todo:
        if todo is None and text.startswith('ALONE '):   # only a run of the leg alone has its line
            continue
        print('playthrough: ' + name + ' ' + text.replace('ALONE ', ''), flush=True)
        n += ' SAME -- ' in ' ' + text
if todo is None and os.path.exists('hang'):
    time.sleep(60)
print('playthrough: %d/%d legs SAME' % (n, len(legs) if todo is None else len(todo)))
"""
LINE = "SAME -- locs 0B1 | gold %d | end picture 0 px at port -2"
LEGS = {"10_a": LINE % 10, "20_b": LINE % 20, "30_c": LINE % 30}


def check(name, legs, *args, route=None, **more):
    c = {"name": name, "tier": "full", "argv": ["python", "tools/playthrough.py", "cmp", legs, *args], "env": {},
         "inputs": [], "timeout_s": 60,
         "expect": ["playthrough: %s %s" % (n, LEGS[n]) for n in (LEGS if legs == "all" else legs.split(","))]
         + ["playthrough: %d/%d legs SAME" % ((3, 3) if legs == "all" else (len(legs.split(",")),) * 2)]}
    if route:
        c["route_run"] = route
    c.update(more)
    return c


class RouteOutput(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        (self.root / "build").mkdir()
        (self.root / "build" / "Belthasar.exe").write_text("the port")
        shutil.copytree(ROOT / "tools" / "ctlib", self.root / "tools" / "ctlib",
                        ignore=shutil.ignore_patterns("__pycache__"))
        shutil.copy(ROOT / "tools" / "regress.py", self.root / "tools")
        (self.root / "tools" / "playthrough.py").write_text(PLAYTHROUGH)
        self.legs(LEGS)

    def legs(self, legs):
        (self.root / "legs").write_text("".join("%s|%s\n" % l for l in legs.items()))

    def suite(self, checks, *args):
        """({check: (status, its row's note)}, the commands that ran)"""
        (self.root / "tools" / "regress_checks.json").write_text(json.dumps({"checks": checks}))
        runs = self.root / "runs"
        shutil.rmtree(runs, ignore_errors=True)
        runs.mkdir()
        env = {k: v for k, v in os.environ.items() if not k.startswith(("CT_", "PT_"))}
        r = subprocess.run([sys.executable, "tools/regress.py", "--no-oracle-cache", "--jobs", "2", *args], cwd=self.root,
                           env=env, capture_output=True, text=True, timeout=120)
        rows = re.findall(r"^(PASS|FAIL|SKIP|ERROR)\s+(\S+)\s+[0-9.]+s  (.*)$", r.stdout, re.M)
        self.assertEqual(len(rows), len(checks) if "--only" not in args else 1, r.stdout + r.stderr)
        return {n: (s, note) for s, n, note in rows}, sorted(f.read_text() for f in runs.iterdir())

    ALL, PAIR = check("all", "all", "-j8"), check("pair", "10_a,30_c", route="all")

    def assert_alone(self, result, runs, status="PASS"):
        self.assertEqual(result["pair"][0], status)
        self.assertNotIn("route's output", result["pair"][1])
        self.assertEqual(runs, ["10_a,30_c", "all -j8"])

    def test_the_same_line_passes_without_a_run(self):
        result, runs = self.suite([self.PAIR, self.ALL])
        self.assertEqual(result["pair"], ("PASS", "graded on the route's output"))
        self.assertEqual(runs, ["all -j8"])

    def test_another_line_fails_on_both_ways(self):
        self.legs(dict(LEGS, **{"30_c": LINE % 31}))
        result, runs = self.suite([self.PAIR, self.ALL])
        self.assertEqual(result["pair"], ("FAIL", "graded on the route's output; signature missing"))
        self.assertEqual(runs, ["all -j8"])
        result, runs = self.suite([self.PAIR, self.ALL], "--only", "pair")
        self.assertEqual((result["pair"][0], runs), ("FAIL", ["10_a,30_c"]))

    def test_a_longer_line_fails(self):
        self.legs(dict(LEGS, **{"30_c": LINE % 30 + "3"}))
        self.assertEqual(self.suite([self.PAIR, self.ALL])[0]["pair"][0], "FAIL")

    def test_another_legs_difference_is_not_this_checks(self):
        self.legs(dict(LEGS, **{"20_b": "DIFFERENT -- locs 000"}))
        result, runs = self.suite([self.PAIR, self.ALL])
        self.assertEqual((result["pair"][0], result["all"][0], runs), ("PASS", "FAIL", ["all -j8"]))

    def test_a_leg_the_route_lacks_runs_alone(self):
        self.legs(dict(LEGS, **{"30_c": "ALONE " + LINE % 30}))
        self.assert_alone(*self.suite([self.PAIR, self.ALL]))

    def test_a_leg_with_no_verdict_runs_alone(self):
        self.legs(dict(LEGS, **{"30_c": "NOT FINISHED -- the port was stopped"}))
        self.assert_alone(*self.suite([self.PAIR, self.ALL]), status="FAIL")

    def test_a_route_past_its_time_limit(self):
        (self.root / "hang").write_text("")
        result, runs = self.suite([self.PAIR, dict(self.ALL, timeout_s=4)])
        self.assertIn("TIMEOUT", result["all"][1])
        self.assert_alone(result, runs)

    def test_a_file_that_changes_during_the_route(self):
        """A program or the game's data is known by its sum, another input by its size and date."""
        pair = dict(self.PAIR, inputs=["ct_assets.dat", "route.txt"])
        for name, old, new in (("build/Belthasar.exe", "the port", "old port"), ("build/ct.exe", "the cart", "old cart"),
                               ("ct_assets.dat", "the data", "old data"), ("route.txt", "earlier", "a later")):
            with self.subTest(name):
                for f, text in (("ct_assets.dat", "the data"), ("route.txt", "earlier"), (name, old)):
                    (self.root / f).write_text(text)
                (self.root / "swap").write_text(name + "|" + new)
                self.assertEqual(len(old), len(new))
                self.assert_alone(*self.suite([pair, self.ALL]))

    def test_the_same_port_built_again_is_the_same(self):
        (self.root / "swap").write_text("build/Belthasar.exe|the port, later")
        (self.root / "build" / "Belthasar.exe").write_text("the port, later")
        self.assertEqual(self.suite([self.PAIR, self.ALL])[1], ["all -j8"])

    def test_a_picture_is_graded_on_the_route(self):
        line = "fieldpicture: %s leg 10 +5 frames of the leg's pad: %d px differ at port -2"
        (self.root / "tools" / "playthrough.py").write_text(PLAYTHROUGH.replace("n = 0\n", "n = 0\nprint(open('pictures').read())\n", 1))
        (self.root / "tools" / "field_picture_cmp.py").write_text("import sys\nopen('runs/p', 'w').write('picture ' + sys.argv[1])\nprint(%r)\n" % (line % ("hill", 0)))
        whole = check("all", "all", "-j8", "--pictures")
        pic = dict(check("pic", "10_a", route="all"), argv=["python", "tools/field_picture_cmp.py", "hill"], expect=[line % ("hill", 0)])
        for shown, status, runs in ((line % ("hill", 0), "PASS", ["all -j8 --pictures"]), (line % ("hill", 7), "FAIL", ["all -j8 --pictures"]),
                                    (line % ("lake", 0), "PASS", ["all -j8 --pictures", "picture hill"])):
            with self.subTest(shown):
                (self.root / "pictures").write_text(shown)
                result, ran = self.suite([pic, whole])
                self.assertEqual((result["pic"][0], ran), (status, runs))

    def test_a_route_on_another_clock(self):
        pair = check("pair", "10_a,30_c", "--clock", route="all")
        result, runs = self.suite([pair, self.ALL])
        self.assertEqual((result["pair"][0], runs), ("PASS", ["10_a,30_c --clock", "all -j8"]))
        self.assertNotIn("route's output", result["pair"][1])

    def test_alone_it_runs_its_own_command(self):
        result, runs = self.suite([self.PAIR, self.ALL], "--only", "pair")
        self.assertEqual((result["pair"][0], runs), ("PASS", ["10_a,30_c"]))

    def test_the_checks_that_name_a_route(self):
        spec = importlib.util.spec_from_file_location("regress", ROOT / "tools" / "regress.py")
        regress = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(regress)
        checks = json.loads((ROOT / "tools" / "regress_checks.json").read_text(encoding="utf-8"))["checks"]
        by = {c["name"]: c for c in checks}
        named = [c for c in checks if "route_run" in c]
        self.assertTrue(named)
        for c in named:
            with self.subTest(c["name"]):
                whole = by[c["route_run"]]
                self.assertIn(whole["name"], ROUTES)
                self.assertTrue(regress.route_run_fits(c, whole))
                self.assertFalse(c.get("exclusive"))
                if regress.route_pictures(c):                              # (a picture of a leg: the route's run prints its line)
                    self.assertEqual(len(regress.route_pictures(c)), len(c["expect"]))
                    continue
                legs = regress.route_legs(c)
                wants = [w for w in c["expect"] if not re.match(r"playthrough: \d+/\d+ legs SAME$", w)]
                self.assertEqual({w.split()[1] for w in wants}, set(legs))
                self.assertLessEqual(set(wants), set(whole["expect"]))      # the route's own check asks for the same lines


if __name__ == "__main__":
    unittest.main()
