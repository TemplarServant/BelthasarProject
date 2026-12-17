#!/usr/bin/env python3
"""check_select.py -- the regression checks a change can reach, from the coverage map (tools/covmap.py).

    python tools/check_select.py                     # the working tree against its merge-base with origin/main
    python tools/check_select.py --base REV [--head REV]
    python tools/check_select.py --why               # each selected check with the change that selected it
    python tools/check_select.py --run [-- ARGS...]  # run them: tools/regress.py --only-from <list> [ARGS]

A check is selected when the change can alter what it runs. The rule, by the changed file (docs/TESTING.md):

  * C (.c/.h under src/, snes/, tests/): each changed line is placed in the top-level item that holds it, in the old
    version for a removed line and in the new one for an added line (a hunk whose code is the same once comments and
    blanks are dropped changes nothing):
      - inside a function F                  -> the checks that executed F in that file;
      - a prototype of F                     -> the checks that executed any function named F;
      - a preprocessor line or file-static data or type in a .c -> the checks that executed anything in that file;
      - anything else at the top level (global data, types, a header's macros) -> ALL checks.
    A function no check executed (new, or never reached) selects nothing: only its callers can reach it, and they changed.
    A change to a file the oracle alone (ct_oracle) is built from also selects every check that runs the oracle alone
    (its runs leave no coverage: tools/covmap.py).
  * Python under tools/: the checks whose processes ran that file. The harness (regress.py, the oracle cache, the
    labs, covmap.py, this file) selects the quick tier; tools/recipes.py and tools/fixtures.py every check with a made
    state among its inputs.
  * tools/regress_checks.json: the checks added or changed. tools/recipes/*.json, tools/fixtures/*.json: the checks
    that read a state the changed recipe makes (through every recipe made from it).
  * docs, notes, Markdown, .github, .claude: nothing. Any other file (CMakeLists.txt, tools/build.py, generators, data
    the build reads): ALL checks.

A check the map does not know (added after the map, skipped or timed out when it was made, or a partial map) is
selected whenever any code is. When the map was built at another commit than the base, the checks that the
map-to-base change selects are added too: only their runs can differ from the map's (their coverage is unknown), and
a map-to-base change that selects ALL makes the answer ALL (rebuild the map). No map: ALL.
"""
import argparse
import gzip
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import covmap  # noqa: E402

ALL = "ALL"
QUICK = "QUICK"
HARNESS_PY = {"tools/regress.py", "tools/ctlib/oracle_cache.py", "tools/ctlib/mutlabs.py",
              "tools/oracle_cache_site/sitecustomize.py", "tools/covmap.py", "tools/check_select.py"}
STATE_MAKERS = {"tools/recipes.py", "tools/fixtures.py"}
NOTHING_PREFIX = ("docs/", "disasm/", ".github/", ".claude/")
NOTHING_EXT = (".md", ".txt", ".png", ".jpg", ".gif", ".html", ".svg")
C_EXT = (".c", ".h")


def git(*args):
    p = subprocess.run(["git"] + list(args), cwd=ROOT, capture_output=True, text=True, errors="replace")
    if p.returncode != 0:
        raise RuntimeError("git %s: %s" % (" ".join(args), p.stderr.strip()))
    return p.stdout


def show(rev, path):
    """The file at rev (None = the working tree); '' when it does not exist there."""
    if rev is None:
        try:
            with open(os.path.join(ROOT, path), encoding="utf-8", errors="replace") as fh:
                return fh.read()
        except OSError:
            return ""
    try:
        return git("show", "%s:%s" % (rev, path))
    except RuntimeError:
        return ""


# ---------------------------------------------------------------------------------------------------------------- C --

def strip_c(text):
    """The source with comments, string and char literals blanked (newlines kept), and a set of the preprocessor lines
    (1-based, continuations included)."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c == "/" and i + 1 < n and text[i + 1] == "*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("".join(ch if ch == "\n" else " " for ch in text[i:j]))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
            out.append(c + " " * max(0, j - i - 2) + (c if j - i >= 2 else ""))
            i = j
        else:
            out.append(c)
            i += 1
    s = "".join(out)
    # a header's C++ guard (`extern "C" {` ... `}` between #ifdef __cplusplus lines) holds no scope of C's
    m = re.search(r'extern\s*"\s*"\s*\{', s)
    if m:
        s = s[:m.start()] + " " * (m.end() - m.start()) + s[m.end():]
        k = s.rfind("\n}")
        if k >= 0 and s[k + 2:].split("\n", 1)[0].strip() == "":
            s = s[:k + 1] + " " + s[k + 2:]
    lines = s.split("\n")
    pp, cont = set(), False
    for k, l in enumerate(lines, 1):
        if cont or l.lstrip().startswith("#"):
            pp.add(k)
            cont = l.rstrip().endswith("\\")
        else:
            cont = False
    return lines, pp


_IDENT_BEFORE_PAREN = re.compile(r"([A-Za-z_]\w*)\s*$")


def _call_name(seg):
    """'static int foo(int a, int (*b)(void))' -> 'foo'; None if seg does not end in a parameter list."""
    s = seg.rstrip()
    while True:                       # trailing attributes or macros like CT_NORETURN after the list
        if s.endswith(")"):
            break
        m = re.search(r"\b[A-Z_][A-Z0-9_]*\s*$", s)
        if not m:
            return None
        s = s[:m.start()].rstrip()
    depth = 0
    for i in range(len(s) - 1, -1, -1):
        if s[i] == ")":
            depth += 1
        elif s[i] == "(":
            depth -= 1
            if depth == 0:
                m = _IDENT_BEFORE_PAREN.search(s[:i])
                if m and m.group(1) not in ("if", "for", "while", "switch", "return", "sizeof", "__attribute__"):
                    return m.group(1)
                return None
    return None


def items(text):
    """The top-level items of a C file: [(first line, last line, kind, name)], kind one of func, proto, pp, static,
    global (data, types, anything else at the top level)."""
    lines, pp = strip_c(text)
    out = []
    for k in sorted(pp):
        out.append((k, k, "pp", None))
    depth, seg, seg_line = 0, [], None
    brace_open = None                # (first line, name) of a function body being read
    for ln, l in enumerate(lines, 1):
        if ln in pp:
            continue
        for ch in l:
            if depth == 0 and seg_line is None and not ch.isspace():
                seg_line = ln
            if ch == "{":
                if depth == 0:
                    text_seg = "".join(seg)
                    name = _call_name(text_seg) if "=" not in text_seg else None
                    brace_open = (seg_line or ln, name, text_seg)
                depth += 1
            elif ch == "}":
                depth -= 1
                if depth == 0 and brace_open:
                    first, name, text_seg = brace_open
                    if name:
                        out.append((first, ln, "func", name))
                        seg, seg_line, brace_open = [], None, None
                    else:
                        seg.append("{}")      # a struct, an initializer: the item ends at its ';'
                        brace_open = (first, None, text_seg)
                    continue
                if depth < 0:
                    depth = 0
            elif ch == ";" and depth == 0:
                text_seg = "".join(seg).strip()
                first = brace_open[0] if brace_open else (seg_line or ln)
                head = (brace_open[2] if brace_open else text_seg).strip()
                name = _call_name(text_seg) if "=" not in text_seg and "{}" not in text_seg else None
                if name and not text_seg.startswith("typedef") and re.search(r"\w", text_seg[:text_seg.find(name)]):
                    kind = "proto"                    # a type before the name: not a macro invocation
                elif head.startswith("static"):
                    kind = "static"
                else:
                    kind = "global"
                out.append((first, ln, kind, name))
                seg, seg_line, brace_open = [], None, None
                continue
            if depth == 0:
                seg.append(ch)
        if depth == 0:
            seg.append(" ")
    out.sort()
    return out, lines


def _item_at(its, ln):
    for it in its:
        if it[0] <= ln <= it[1]:
            return it
    return None


_HUNK = re.compile(r"^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@")


def hunks(diff_text):
    out = []
    for l in diff_text.splitlines():
        m = _HUNK.match(l)
        if m:
            a, b, c, d = int(m.group(1)), int(m.group(2) or 1), int(m.group(3)), int(m.group(4) or 1)
            out.append((a, b, c, d))
    return out


def _code(lines, a, b):
    return "".join("".join(lines[i - 1].split()) for i in range(a, a + b) if 0 < i <= len(lines))


def c_effects(path, old, new, diff_text):
    """The effects of a C file's change: a set of (kind, arg): ('fn', (path, name)), ('anyfn', name), ('file', path),
    (ALL, reason)."""
    eff = set()
    oits, olines = items(old) if old else ([], [])
    nits, nlines = items(new) if new else ([], [])
    header = path.endswith(".h")
    for a, b, c, d in hunks(diff_text):
        if _code(olines, a, b) == _code(nlines, c, d):
            continue                                  # comments and blanks only
        touched = []                                  # the changed lines that hold code, each in its item
        if b:
            touched += [("old", _item_at(oits, ln), ln) for ln in range(a, a + b)
                        if ln <= len(olines) and olines[ln - 1].strip()]
        if d:
            touched += [("new", _item_at(nits, ln), ln) for ln in range(c, c + d)
                        if ln <= len(nlines) and nlines[ln - 1].strip()]
        for side, it, ln in touched:
            if it is None:
                eff.add((ALL, "%s:%d (%s): code outside any item the scanner knows" % (path, ln, side)))
                continue
            kind, name = it[2], it[3]
            if kind == "func":
                eff.add(("fn", (path, name)))
            elif kind == "proto":
                eff.add(("anyfn", name))
            elif kind in ("pp", "static") and not header:
                eff.add(("file", path))
            else:
                eff.add((ALL, "%s:%d: %s %s at the top level" % (
                    path, ln, "a header's" if header else "a", {"pp": "preprocessor line", "static": "static item",
                                                                "global": "declaration"}[kind])))
    return eff


# ------------------------------------------------------------------------------------------------------------ files --

def oracle_sources():
    """The files ct_oracle is built from (CMakeLists.txt's add_executable(ct_oracle ...), its ${SNES_SRC} = snes/*.c)."""
    try:
        with open(os.path.join(ROOT, "CMakeLists.txt"), encoding="utf-8") as fh:
            s = fh.read()
    except OSError:
        return set()
    m = re.search(r"add_executable\(ct_oracle(.*?)\)", s, re.S)
    out = set()
    if m:
        body = re.sub(r"#[^\n]*", "", m.group(1))
        for tok in body.split():
            if tok == "${SNES_SRC}":
                out |= {"snes/" + f for f in os.listdir(os.path.join(ROOT, "snes")) if f.endswith(".c")}
            elif tok.endswith(".c"):
                out.add(tok)
    return out


def check_paths(check):
    """Every string a check names (argv, inputs, env values): the paths it reads."""
    vals = list(check.get("argv", [])) + list(check.get("inputs", []))
    vals += [str(v) for v in (check.get("env") or {}).values()] + [str(v) for v in (check.get("env_rule") or {}).values()]
    out = set()
    for v in vals:
        for tok in re.split(r"[\s,;=:|]+", v):
            if "/" in tok or "." in tok:
                out.add(tok.replace("\\", "/"))
    return out


def recipe_closure(changed_recipes, rev):
    """Recipe names -> the state paths they and every recipe made from them produce, with the fixtures made from them."""
    recs = {}
    rdir = os.path.join(ROOT, "tools", "recipes")
    for f in os.listdir(rdir):
        if f.endswith(".json"):
            try:
                d = json.loads(show(rev, "tools/recipes/" + f) or "{}")
            except ValueError:
                continue
            recs[d.get("name", f[:-5])] = d.get("from")
    names, grew = set(changed_recipes), True
    while grew:
        grew = False
        for n, frm in recs.items():
            if frm in names and n not in names:
                names.add(n)
                grew = True
    paths = {"build/recipes/%s.state" % n for n in names}
    fx, grew = fixtures(rev), True
    while grew:                       # a fixture made from another fixture's state
        grew = False
        for e in fx:
            if (e.get("recipe") in names or e.get("from") in paths) and e["path"] not in paths:
                paths.add(e["path"])
                grew = True
    return paths


def fixtures(rev):
    out = []
    fdir = os.path.join(ROOT, "tools", "fixtures")
    for f in sorted(os.listdir(fdir)):
        if f.endswith(".json"):
            try:
                out += json.loads(show(rev, "tools/fixtures/" + f) or "{}").get("fixtures", [])
            except ValueError:
                pass
    return out


def file_effects(path, status, base, head):
    """The effects of one changed file (see the module's doc)."""
    if path.startswith(NOTHING_PREFIX) or path.endswith(NOTHING_EXT):
        return set()
    if path.endswith(C_EXT) and path.split("/")[0] in ("src", "snes", "tests"):
        old = show(base, path) if status != "A" else ""
        new = show(head, path) if status != "D" else ""
        diff = git(*(["diff", "-U0", "--no-color", base] + ([head] if head else []) + ["--", path]))
        eff = c_effects(path, old, new, diff)
        if eff and path in oracle_sources():
            eff.add(("oracle", path))
        return eff
    if path.endswith((".cpp", ".m")) and path.startswith("src/"):
        return {("file", path)}
    if path == "tools/regress_checks.json":
        return {("checksjson", None)}
    if path.endswith(".py") and path.startswith("tools/"):
        if path in HARNESS_PY:
            return {(QUICK, path + ": the suite's harness")}
        if path in STATE_MAKERS:
            return {("madestates", path)}
        return {("py", path)}
    m = re.match(r"tools/recipes/([^/]+)\.json$", path)
    if m:
        return {("paths", p) for p in recipe_closure({m.group(1)}, head)} | {("paths", p) for p in recipe_closure({m.group(1)}, base)}
    if re.match(r"tools/fixtures/[^/]+\.json$", path):
        old = {e["path"]: e for e in json.loads(show(base, path) or "{}").get("fixtures", [])} if status != "A" else {}
        new = {e["path"]: e for e in json.loads(show(head, path) or "{}").get("fixtures", [])} if status != "D" else {}
        ch = {p for p in set(old) | set(new) if old.get(p) != new.get(p)}
        return {("paths", p) for p in ch}
    if path in ("tools/regress_inputs.json", "tools/private_captures.json", "tools/rule_flip") or path.startswith(
            "tools/rule_flip/"):
        return set()
    return {(ALL, path + ": a file the build or every check may read")}


def changed_files(base, head):
    args = ["diff", "--name-status", "--no-renames", base] + ([head] if head else [])
    out = []
    for l in git(*args).splitlines():
        parts = l.split("\t")
        if len(parts) >= 2:
            out.append((parts[0][0], parts[-1]))
    return out


# -------------------------------------------------------------------------------------------------------- selection --

def select(base, head, m, checks, base_checks=None):
    """(selected {name: [reasons]}, all_reason or None) for the change base..head (head None = the working tree)."""
    sel = {}

    def add(name, why):
        sel.setdefault(name, [])
        if why not in sel[name] and len(sel[name]) < 4:
            sel[name].append(why)

    names = [c["name"] for c in checks]
    byname = {c["name"]: c for c in checks}
    mc = m["checks"]
    code = False
    for status, path in changed_files(base, head):
        for kind, arg in sorted(file_effects(path, status, base, head), key=lambda e: (e[0], str(e[1]))):
            if kind == ALL:
                return {}, arg
            if kind == QUICK:
                for c in checks:
                    if c.get("tier") == "quick":
                        add(c["name"], arg)
            elif kind == "fn":
                code = True
                p, fn = arg
                for n, e in mc.items():
                    if fn in e["f"].get(p, ()):
                        add(n, "%s: %s()" % (p, fn))
            elif kind == "anyfn":
                code = True
                for n, e in mc.items():
                    if any(arg in fs for fs in e["f"].values()):
                        add(n, "a prototype of %s()" % arg)
            elif kind == "file":
                code = True
                for n, e in mc.items():
                    if e["f"].get(arg):
                        add(n, "%s: a file-level change" % arg)
            elif kind == "oracle":
                for n, e in mc.items():
                    if e.get("oracle"):
                        add(n, "%s: the oracle's source, and this check runs the oracle alone" % arg)
            elif kind == "py":
                code = True
                for n, e in mc.items():
                    if arg in e.get("py", ()):
                        add(n, "%s: run by the check" % arg)
            elif kind == "madestates":
                for c in checks:
                    if any(p.startswith(("saves/", "build/recipes/")) for p in c.get("inputs", [])):
                        add(c["name"], "%s: makes its input states" % arg)
            elif kind == "paths":
                for c in checks:
                    if arg in check_paths(c):
                        add(c["name"], "reads %s (its recipe changed)" % arg)
            elif kind == "checksjson":
                old = {c["name"]: c for c in (base_checks or [])}
                for c in checks:
                    if old.get(c["name"]) != c:
                        add(c["name"], "tools/regress_checks.json: the check is new or changed")
    if code:
        for n in names:
            e = mc.get(n)
            if e is None:
                add(n, "not in the coverage map (added since, or skipped when it was made)")
            elif e.get("timeout"):
                add(n, "timed out when the map was made: its coverage is partial")
    return sel, None


def main():
    ap = argparse.ArgumentParser(description="the regression checks a change can reach (tools/covmap.py's map)")
    ap.add_argument("--base", help="the base revision (default: the merge-base of HEAD and origin/main)")
    ap.add_argument("--head", help="the head revision (default: the working tree)")
    ap.add_argument("--map", default=covmap.MAP_PATH, help="the map (default build/_covmap/map.json.gz)")
    ap.add_argument("--why", action="store_true", help="print each check with what selected it")
    ap.add_argument("--json", action="store_true", help="print {all, reason, checks: {name: [reasons]}}")
    ap.add_argument("--run", action="store_true", help="run the selection with tools/regress.py (args after --)")
    args, rest = ap.parse_known_args()
    rest = [a for a in rest if a != "--"]

    base = args.base or git("merge-base", "HEAD", "origin/main").strip()
    head = args.head
    with open(os.path.join(ROOT, "tools", "regress_checks.json"), encoding="utf-8") as fh:
        checks = json.load(fh)["checks"] if head is None else None
    if checks is None:
        checks = json.loads(show(head, "tools/regress_checks.json"))["checks"]
    base_checks = json.loads(show(base, "tools/regress_checks.json") or '{"checks": []}')["checks"]

    m = covmap.load_map(args.map)
    reason = None
    if not m:
        reason = "no coverage map (python tools/covmap.py build)"
    elif m.get("dirty"):
        reason = "the coverage map was made from a modified tree"
    sel = {}
    if reason is None:
        sel, reason = select(base, head, m, checks, base_checks)
    if reason is None and m["commit"] != git("rev-parse", base).strip():
        try:
            stale, sreason = select(m["commit"], base, m, base_checks,
                                    json.loads(show(m["commit"], "tools/regress_checks.json"))["checks"])
        except RuntimeError as e:
            stale, sreason = {}, "the map's commit %s is not in this clone (%s)" % (m["commit"][:10], e)
        if sreason:
            reason = "the map is stale (%s since it was made: %s); rebuild it" % (m["commit"][:10], sreason)
        elif sel:
            for n, why in stale.items():
                if n in {c["name"] for c in checks}:
                    sel.setdefault(n, []).append("changed since the map (%s): %s" % (m["commit"][:10], why[0]))
    names = [c["name"] for c in checks] if reason else [c["name"] for c in checks if c["name"] in sel]

    if args.json:
        print(json.dumps({"all": bool(reason), "reason": reason, "base": base, "checks": sel if not reason else {}},
                         indent=1))
    elif args.why and not reason:
        for n in names:
            print("%s\n    %s" % (n, "\n    ".join(sel[n])))
    elif not args.run:
        for n in names:
            print(n)
    print("check_select: %s%d of %d checks (base %s)" % (
        "ALL -- %s: " % reason if reason else "", len(names), len(checks), base[:10]), file=sys.stderr)
    if args.run:
        if not names:
            print("check_select: nothing to run", file=sys.stderr)
            return 0
        lst = os.path.join(ROOT, "build", "_check_select.txt")
        with open(lst, "w", encoding="utf-8") as fh:
            fh.write("\n".join(names) + "\n")
        return subprocess.call([sys.executable, os.path.join(ROOT, "tools", "regress.py"), "--only-from", lst] + rest,
                               cwd=ROOT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
