"""The areas of the game (tools/regress_areas.json) and what of an area ran: tools/regress.py --area, --ran.

A list of checks written by hand leaves checks out and nothing says so. Here the area says which checks a change of it
needs, and the saved outputs of the runs say which of them ran:

    python tools/regress.py --quick > quick.txt
    python tools/regress.py --area map > map.txt
    python tools/regress.py --area map --ran quick.txt map.txt

    regress: map: 171 asked, 171 ran (40 in quick.txt, 171 in map.txt), 0 not run, 0 failed

A check counts as run when an output has its verdict: PASS, or a FAIL graded on what it printed. A SKIP, a time limit and a
command that could not start are not a run. A run says at its start which tree it is made from (tree_line), and again before
its last line if that changed: outputs of two trees, or with a verdict outside a run that names one, are refused, and a run
with no last line does not count (its code may have been edited meanwhile). A list of single checks run one by one, a line
each (`10:49 PASS ow-mover 12s`), names no tree. Who ran it can name it, after an @ (`--ran result.log@440d3789`): then
such a list counts, and what passed in a run cut short, and the report says so.
"""
import hashlib
import json
import os
import re
import subprocess

AREAS = "tools/regress_areas.json"
CHECKS = "tools/regress_checks.json"
CODE = ("src", "snes", "vorbis", "tools", "assets", "tests", "android")     # where a new file is part of the tree (a saved output is not)
TREE = re.compile(r"^regress: tree (\S+)", re.M)
SUMMARY = re.compile(r"^regress: \d+ pass, \d+ fail, \d+ skip in ", re.M)
ROW = re.compile(r"^(PASS|FAIL|SKIP|ERROR) +(\S+) +\d+\.\d+s(?:  (.*))?$", re.M)       # the table at the end
LINE = re.compile(r"^(PASS|FAIL|SKIP|ERROR) +(\S+) \(\d+\.\d+s\)$", re.M)               # a check as it ends

LISTED = re.compile(r"^\d\d:\d\d +(PASS|FAIL|SKIP|ERROR) +(\S+) +\d+(?:\.\d+)?s\b *(.*)$", re.M)   # a list of single checks


class Refused(Exception):
    """The outputs cannot answer the question."""


# -- which checks an area has ----------------------------------------------------------------------------------------------

def areas_of(check, areas):
    """The areas one of whose patterns is found in the check: its name, its command, the files its planted faults edit."""
    env = dict(check.get("env") or {}, **(check.get("env_rule") or {}))
    where = {"names": [check["name"]],
             "argv": [" ".join(check["argv"] + ["%s=%s" % kv for kv in env.items()])],
             "files": sorted({e.get("file") or "" for m in check.get("mutations") or [] for e in [m] + (m.get("edits") or [])})}
    return [n for n, a in areas.items() if check["name"] in a.get("also", [])
            or any(re.search(p, text) for k, texts in where.items() for p in a.get(k, []) for text in texts)]


def pick(checks, areas, wanted):
    """The checks of any of the wanted areas, in their order."""
    unknown = [n for n in wanted if n not in areas]
    if unknown:
        raise Refused("no area %s (%s)" % (", ".join(unknown), " ".join(areas)))
    return [c for c in checks if set(areas_of(c, areas)) & set(wanted)]


# -- which tree a run was made from ----------------------------------------------------------------------------------------

def git(root, *args):
    r = subprocess.run(["git"] + list(args), cwd=root, capture_output=True)
    if r.returncode:
        raise OSError(r.stderr.decode("utf-8", "replace").strip())
    return r.stdout


def tree_id(root):
    """The git tree of a clean checkout; with changes, the tree and a sum of them (the tracked files' and the new files of
    the code's folders); 'unknown' outside a checkout of its own (a copy under build/, an exported folder)."""
    try:
        if not os.path.samefile(git(root, "rev-parse", "--show-toplevel").decode().strip(), root):
            return "unknown"
        tree = git(root, "rev-parse", "HEAD^{tree}").decode().strip()
        diff = git(root, "diff", "--binary", "--no-ext-diff", "HEAD")
        new = git(root, "ls-files", "-o", "--exclude-standard", "-z", "--", *CODE).split(b"\0")[:-1]
        if not diff and not new:
            return tree
        h = hashlib.sha1(diff)
        for name in sorted(new):
            with open(os.path.join(root, os.fsdecode(name)), "rb") as f:
                h.update(name + b"\0" + hashlib.sha1(f.read()).digest())
        return "%s+%s" % (tree, h.hexdigest()[:16])
    except OSError:
        return "unknown"


def tree_line(tree):
    return "regress: tree %s" % tree


# -- what ran --------------------------------------------------------------------------------------------------------------

def read_output(path):
    """A saved output's text, whatever the shell that saved it wrote (PowerShell's > makes UTF-16)."""
    with open(path, "rb") as f:
        b = f.read()
    text = b.decode("utf-16" if b[:2] in (b"\xff\xfe", b"\xfe\xff") else "utf-8-sig", "replace")
    return text.replace("\r\n", "\n")


def named_tree(root, arg):
    """(path, the tree named after its @, or None)."""
    path, _, rev = arg.rpartition("@")
    if os.path.exists(arg) or not path:
        return arg, None
    try:
        return path, git(root, "rev-parse", "--verify", "--quiet", rev + "^{tree}").decode().strip()
    except OSError:
        raise Refused("git does not know %s, the tree named for %s" % (rev, path))


def runs(text):
    """[(tree, ended, text)]: each run from the line that names its tree to its last line, the summary (`ended`); what is in
    no run, with None for its tree."""
    out, tree, lines = [], None, []

    def close(ended):
        if lines:
            out.append((tree, ended, "\n".join(lines)))
    for line in text.split("\n"):
        named = TREE.match(line)
        if named:
            close(False)
            tree, lines = named[1], []
        lines.append(line)
        if SUMMARY.match(line):
            close(tree is not None)
            tree, lines = None, []
    close(False)
    return out


def output_tree(path, text, named=None):
    """The one tree an output (or several, one after the other in a file) was made from."""
    trees = TREE.findall(text) + ([named] if named else [])
    if len(set(trees)) > 1:
        raise Refused("%s holds runs of different trees: %s" % (path, ", ".join(sorted(set(trees)))))
    if not trees or (not named and (LISTED.search(text) or any(
            tree is None and (SUMMARY.search(part) or verdicts(part)) for tree, _, part in runs(text)))):
        raise Refused("%s has verdicts that do not say which tree they are of" % path)
    if trees[0] == "unknown":
        raise Refused("%s was made from a tree git does not know" % path)
    return trees[0]


def verdicts(text):
    """{check: (ran, 'PASS' / 'FAIL' / why it did not run)} of one run. The table at its end decides; a run cut short has
    only the lines of the checks that ended, where a FAIL may be a time limit: only its PASSes count."""
    out = {}
    table = LISTED.findall(text) + ROW.findall(text)
    rows = {name for _, name, _ in table}
    for status, name, note in table:
        if status in ("SKIP", "ERROR") or note.startswith("TIMEOUT"):
            stand(out, name, False, "%s: %s" % (status, note) if status != "FAIL" else note)
        else:
            stand(out, name, True, status)
    for status, name in LINE.findall(text):
        if name not in rows:
            stand(out, name, status == "PASS", status if status == "PASS" else "%s in a run with no table" % status)
    return out


def stand(out, name, ran, what):
    """(run twice in one file: a run stands over none, the last wins)"""
    if name not in out or ran >= out[name][0]:
        out[name] = (ran, what)


def output_verdicts(text, named=None):
    """The verdicts of every run of an output. One with no last line cannot say that its code stayed the same: it counts
    only when who ran it names its tree."""
    out = {}
    for _, ended, part in runs(text):
        for name, (ran, what) in verdicts(part).items():
            sure = ended or named or not ran
            stand(out, name, bool(ran and sure), what if sure else "%s in a run with no last line" % what)
    return out


def cut_short(text):
    """Is there a run with no last line?"""
    return any(tree and not ended for tree, ended, _ in runs(text))


def tables(root, tree):
    """(checks, areas) of the tree the outputs were made from: this checkout's when it is that tree, else git's."""
    def here(path):
        with open(os.path.join(root, path), encoding="utf-8") as f:
            return json.load(f)
    if tree == tree_id(root):
        return here(CHECKS)["checks"], here(AREAS)["areas"]
    try:
        if "+" in tree:
            raise OSError("it had changes that are not committed")
        checks = json.loads(git(root, "show", "%s:%s" % (tree, CHECKS)))["checks"]
    except OSError as e:
        raise Refused("the outputs' tree %s is not this checkout and git cannot give it (%s)" % (tree, e))
    try:
        return checks, json.loads(git(root, "show", "%s:%s" % (tree, AREAS)))["areas"]
    except OSError:                                          # (a tree older than the areas: this checkout's)
        return checks, here(AREAS)["areas"]


def report(root, wanted, paths):
    """Prints the checks of the wanted areas (None: every check) that ran in none of the outputs; the number of them."""
    named = dict(named_tree(root, p) for p in paths)
    paths = list(named)
    texts = {p: read_output(p) for p in paths}
    trees = {p: output_tree(p, t, named[p]) for p, t in texts.items()}
    if len(set(trees.values())) > 1:
        raise Refused("the outputs are of different trees:" + "".join("\n  %s  %s" % (t, p) for p, t in trees.items()))
    checks, areas = tables(root, trees[paths[0]])
    asked = [c["name"] for c in (pick(checks, areas, wanted) if wanted else checks)]
    if not asked:
        raise Refused("no check was asked for")
    ran = {p: output_verdicts(t, named[p]) for p, t in texts.items()}
    held = [p for p in paths if ran[p]]
    if len(held) < len(paths):
        raise Refused("no check in %s" % ", ".join(p for p in paths if p not in held))
    missing = [n for n in asked if not any(ran[p].get(n, (False,))[0] for p in paths)]
    failed = [n for n in asked if n not in missing
              and [ran[p][n][1] for p in paths if ran[p].get(n, (False,))[0]][-1] != "PASS"]
    for n in missing:
        why = ["%s in %s" % (ran[p][n][1], os.path.basename(p)) for p in paths if n in ran[p]]
        print("NOT RUN %s  (%s)" % (n, "; ".join(why) or "in no output"))
    for n in failed:
        print("FAILED  %s" % n)
    for p in paths:
        if named[p]:
            print("regress: the tree of %s is the one named on the command line, %s" % (os.path.basename(p), named[p][:12]))
        if cut_short(texts[p]):
            print("regress: %s has a run with no last line: %s" % (os.path.basename(p), "that its code stayed the same is the "
                  "word of the command line" if named[p] else "its checks do not count (%s@<commit> would take them)" % p))
    print("regress: %s: %d asked, %d ran (%s), %d not run, %d failed" % (
        " ".join(wanted or ["every area"]), len(asked), len(asked) - len(missing),
        ", ".join("%d in %s" % (sum(ran[p].get(n, (False,))[0] for n in asked), os.path.basename(p)) for p in paths),
        len(missing), len(failed)))
    return len(missing)
