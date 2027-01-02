#!/usr/bin/env python3
"""check_select.py -- the regression checks a change can reach, from the coverage map (tools/covmap.py).

    python tools/check_select.py                     # the working tree against its merge-base with origin/main
    python tools/check_select.py --base REV [--head REV]
    python tools/check_select.py --why               # each selected check with the change that selected it
    python tools/check_select.py --run [-- ARGS...]  # run them: tools/regress.py --only-from <list> [ARGS]

A check is selected when the change can alter what it runs. The rule, by the changed file (docs/TESTING.md):

  * C (.c/.h under src/, snes/, vorbis/, tests/): each changed line is placed in the top-level item that holds it, in the old
    version for a removed line and in the new one for an added line (a hunk whose code is the same once comments and
    blanks are dropped changes nothing):
      - inside a function F                  -> the checks that executed F in that file;
      - a prototype of F                     -> the checks that executed any function named F;
      - a #define / #undef of NAME            -> wherever NAME is used, through the macros that use it (MacroIndex);
      - another preprocessor line, file-static data or a type in a .c -> the checks that executed anything in that file;
      - a whole new plain data declaration, of names the tree before had nowhere -> nothing (resolve_newdecls);
      - anything else at the top level (global data, a header's types or conditionals) -> ALL checks.
    A function no check executed (new, or never reached) selects nothing: only its callers can reach it, and they changed.
    A whole new file selects nothing by itself either: no old file calls or includes it unless that file changed too
    (and selects through its own items) -- except a new header whose name another file already has (an #include of
    that name might find the new one).
    A change to a file the oracle alone (ct_oracle) is built from also selects every check that runs the oracle alone
    (its runs leave no coverage: tools/covmap.py).
  * Python under tools/: the checks whose processes ran that file. The harness (regress.py, the oracle cache, the
    labs, covmap.py, this file) selects the quick tier; the data generators (tools/gen/, assets/, tools/setup.py)
    ALL; tools/recipes.py and tools/fixtures.py every check with a made
    state among its inputs.
  * tools/regress_checks.json: the checks added or changed. tools/recipes/*.json, tools/fixtures/*.json: the checks
    that read a state the changed recipe makes (through every recipe made from it).
  * docs, notes, Markdown, .github, .claude: nothing. CMakeLists.txt when the change only inserts the names of files
    the same change adds (every other token as it was, in the same order): nothing -- the new code runs only through
    its callers; the link order it moves lays out the image, which correct C cannot see. Any other file
    (CMakeLists.txt otherwise, tools/build.py, generators, data the build reads): ALL checks.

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

def strip_c(text, keep_strings=False):
    """The source with comments, string and char literals blanked (newlines kept), and a set of the preprocessor lines
    (1-based, continuations included). keep_strings: the literals as they are (what a change to code compares)."""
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
            out.append(text[i:j] if keep_strings else c + " " * max(0, j - i - 2) + (c if j - i >= 2 else ""))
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
    type (a typedef, or a struct / union / enum definition that declares no object), global (data, anything else at
    the top level)."""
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
                elif text_seg.startswith("typedef") or re.match(r"(struct|union|enum)\b[^{}=;]*\{\}\s*$", text_seg):
                    kind = "type"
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


_DEFINE = re.compile(r"\s*#\s*(?:define|undef)\s+([A-Za-z_]\w*)")
_IDENT = re.compile(r"[A-Za-z_]\w*")


def _define_at(lines, ln):
    """The macro a preprocessor line (or a continuation line of one) defines or undefines, else None."""
    k = ln
    while k > 1 and lines[k - 2].rstrip().endswith("\\"):
        k -= 1
    m = _DEFINE.match(lines[k - 1])
    return m.group(1) if m else None


class MacroIndex:
    """Where every identifier occurs in the C files of a tree (rev None = the working tree): ident -> {(path, kind,
    name)}, kind as items() gives it, with a preprocessor line split into 'define' (name = the macro it defines, the
    identifier is in its body) and 'pp' (a conditional, an include ...)."""

    def __init__(self, files):
        """files: (path, text) pairs, e.g. _c_files(rev)."""
        self.occ, self.pasted = {}, set()
        for path, text in files:
            its, lines = items(text)
            for a, b, kind, name in its:
                if kind == "pp":
                    continue
                for ln in range(a, b + 1):
                    for ident in _IDENT.findall(lines[ln - 1]):
                        self.occ.setdefault(ident, set()).add((path, kind, name))
            for a, _b, kind, _n in its:
                if kind != "pp":
                    continue
                l = lines[a - 1]
                # a name ## pasting builds: the fixed pieces beside a ## (not the macro's parameters) are its affixes
                pm = re.match(r"\s*#\s*define\s+\w+\(([^)]*)\)", l)
                params = {x.strip() for x in pm.group(1).split(",")} if pm else set()
                self.pasted.update(("pre", x) for x in re.findall(r"([A-Za-z_]\w*)\s*##", l) if x not in params)
                self.pasted.update(("suf", x) for x in re.findall(r"##\s*([A-Za-z_]\w*)", l) if x not in params)
                d = _define_at(lines, a)
                m = _DEFINE.match(l)
                body = l[m.end():] if m else l
                for ident in _IDENT.findall(body):
                    if ident in ("define", "undef", "if", "ifdef", "ifndef", "elif", "include", "defined"):
                        continue
                    self.occ.setdefault(ident, set()).add((path, "define" if d else "pp", d))

    def expand(self, macro):
        """A changed macro -> the effects of every place its name reaches, through the macros that use it."""
        eff, seen, todo = set(), set(), [macro]
        while todo:
            name = todo.pop()
            if name in seen:
                continue
            seen.add(name)
            if any(name.startswith(x) if k == "pre" else name.endswith(x) for k, x in self.pasted):
                eff.add((ALL, "macro %s: a name ## pasting may build" % name))
                continue
            for path, kind, fn in self.occ.get(name, ()):
                header = path.endswith(".h")
                if kind == "func":
                    eff.add(("fn", (path, fn)))
                elif kind == "proto":
                    eff.add(("anyfn", fn))
                elif kind == "define":
                    if fn != name:
                        todo.append(fn)
                elif kind in ("pp", "static") and not header:
                    eff.add(("file", path))
                else:
                    eff.add((ALL, "macro %s is used in %s %s at the top level of %s" % (
                        name, "a" if kind != "pp" else "a conditional or", kind, path)))
        return eff


def _c_files(rev):
    """(path, text) of every C file under src/, snes/, vorbis/, tests/ at rev (None = the working tree)."""
    if rev is None:
        for top in ("src", "snes", "vorbis", "tests"):
            for dp, _d, fns in os.walk(os.path.join(ROOT, top)):
                for f in fns:
                    if f.endswith(C_EXT):
                        full = os.path.join(dp, f)
                        with open(full, encoding="utf-8", errors="replace") as fh:
                            yield os.path.relpath(full, ROOT).replace(os.sep, "/"), fh.read()
        return
    paths = [p for p in git("ls-tree", "-r", "--name-only", rev, "--", "src", "snes", "vorbis", "tests").splitlines()
             if p.endswith(C_EXT)]
    p = subprocess.run(["git", "cat-file", "--batch"], cwd=ROOT, input="".join("%s:%s\n" % (rev, q) for q in paths).encode(),
                       capture_output=True)
    data, i = p.stdout, 0
    for q in paths:
        nl = data.index(b"\n", i)
        size = int(data[i:nl].split()[2])
        yield q, data[nl + 1:nl + 1 + size].decode("utf-8", "replace")
        i = nl + 1 + size + 1


_macro_index = {}


def expand_macros(effects, rev):
    """Replace each ('macro', NAME) effect with where NAME reaches in the tree at rev."""
    out = []
    for e in effects:
        if e[0] != "macro":
            out.append(e)
            continue
        if rev not in _macro_index:
            _macro_index[rev] = MacroIndex(_c_files(rev))
        out += sorted(_macro_index[rev].expand(e[1]), key=lambda x: (x[0], str(x[1])))
    return out


def _declared_names(lines, first, last):
    """The names a plain data declaration (lines first..last of the stripped text) declares: each declarator's last
    identifier, its initializer and array bounds dropped. None when the item is not such a declaration (a struct or
    enum body, a function pointer, a typedef, anything with braces before an `=`)."""
    text = " ".join(lines[first - 1:last])
    if text.lstrip().startswith("typedef") or "(" in text.split("=")[0]:
        return None
    out, depth, cur, skip = [], 0, [], False
    for ch in text:
        if ch in "([{":
            if ch == "{" and not skip:
                return None                        # a struct, union or enum body: a type
            depth += 1
            continue
        if ch in ")]}":
            depth -= 1
            continue
        if depth:
            continue
        if ch == "=":
            skip = True                            # the initializer, to the declarator's end
        elif ch in ",;":
            ids = _IDENT.findall("".join(cur))
            if not ids:
                return None
            out.append(ids[-1])
            cur, skip = [], False
        elif not skip:
            cur.append(ch)
    return out or None


def _new_decls(its, lines, ln, added):
    """The names declared by every item on line ln (a line may hold several), when each is a whole new plain data
    declaration (all its code lines added); else None."""
    names = []
    for it in its:
        if not it[0] <= ln <= it[1]:
            continue
        if it[2] not in ("global", "static") or not all(k in added for k in range(it[0], it[1] + 1) if lines[k - 1].strip()):
            return None
        got = _declared_names(lines, it[0], it[1])
        if not got:
            return None
        names += [n for n in got if n not in names]     # items sharing a line parse the same lines
    return tuple(names) or None


_idents = {}


def resolve_newdecls(effects, rev):
    """Replace each ('newdecl', (path, line, names)) effect: nothing when none of its names occurs in the tree at rev (the
    tree before the change: no code there can read a name it never had), else ALL (the name was a macro, another
    declaration, a function's: the old code may read the new item)."""
    out = []
    for e in effects:
        if e[0] != "newdecl":
            out.append(e)
            continue
        if rev not in _idents:
            _idents[rev] = set()
            for _p, text in _c_files(rev):
                for l in strip_c(text)[0]:
                    _idents[rev].update(_IDENT.findall(l))
        path, ln, names = e[1]
        had = [n for n in names if n in _idents[rev]]
        if had:
            out.append((ALL, "%s:%d: a declaration at the top level, of a name the tree had before (%s)" % (
                path, ln, ", ".join(had))))
    return out


def c_effects(path, old, new, diff_text):
    """The effects of a C file's change: a set of (kind, arg): ('fn', (path, name)), ('anyfn', name), ('file', path),
    ('newdecl', (path, line, names)), (ALL, reason)."""
    eff = set()
    oits, olines = items(old) if old else ([], [])
    nits, nlines = items(new) if new else ([], [])
    ocode = strip_c(old, keep_strings=True)[0] if old else []
    ncode = strip_c(new, keep_strings=True)[0] if new else []
    header = path.endswith(".h")
    added = set()                                     # the new side's added lines
    for a, b, c, d in hunks(diff_text):
        added.update(range(c, c + d))
    for a, b, c, d in hunks(diff_text):
        if _code(ocode, a, b) == _code(ncode, c, d):
            continue                                  # comments and blanks only (a string literal is code)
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
            elif kind == "pp" and _define_at(olines if side == "old" else nlines, ln):
                # a macro's definition: what reaches it is where its name is used (expand_macros)
                eff.add(("macro", _define_at(olines if side == "old" else nlines, ln)))
            elif (kind in ("global", "static") and side == "new" and _new_decls(nits, nlines, ln, added) and
                  not set(_new_decls(nits, nlines, ln, added)) & set(_IDENT.findall(" ".join(olines)))):
                # whole new data declarations: old code cannot read a name it never had (resolve_newdecls checks the
                # names are new to the old tree); their readers are new or changed lines, selected by their own items
                eff.add(("newdecl", (path, ln, _new_decls(nits, nlines, ln, added))))
            elif kind in ("pp", "static", "type") and not header:
                eff.add(("file", path))                   # a type a .c defines is the file's own: only its code uses it
            else:
                eff.add((ALL, "%s:%d: %s %s at the top level" % (
                    path, ln, "a header's" if header else "a", {"pp": "preprocessor line", "static": "static item",
                                                                "type": "type", "global": "declaration"}[kind])))
    return eff


# ------------------------------------------------------------------------------------------------------------ files --

def oracle_sources():
    """The files ct_oracle is built from (CMakeLists.txt's add_executable(ct_oracle ...), its ${SNES_SRC} = snes/*.c)."""
    try:
        with open(os.path.join(ROOT, "CMakeLists.txt"), encoding="utf-8") as fh:
            s = fh.read()
    except OSError:
        return set()
    m = re.search(r"add_executable\(ct_oracle(.*?)\)", re.sub(r"#[^\n]*", "", s), re.S)
    out = set()
    if m:
        body = m.group(1)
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


_tree_files = {}


def tree_files(rev):
    """The tracked files at rev (None = the working tree's index)."""
    if rev not in _tree_files:
        _tree_files[rev] = git(*(["ls-tree", "-r", "--name-only", rev] if rev else ["ls-files"])).splitlines()
    return _tree_files[rev]


def new_c_file_effects(path, files):
    """A whole new C file: nothing (its code runs only through callers and includers, which changed and select through
    their own items), unless it is a header whose name another file has (an #include of that name might now find it)."""
    base = path.rsplit("/", 1)[-1]
    if path.endswith(".h") and any(f != path and f.rsplit("/", 1)[-1] == base for f in files):
        return {(ALL, "%s: a new header named like %s" % (
            path, ", ".join(f for f in files if f != path and f.rsplit("/", 1)[-1] == base)))}
    return set()


def cmake_only_adds(old, new, added):
    """True when new is old with only names from added (the change's new files) inserted, every other token in order."""
    tok = lambda s: re.findall(r"[^\s()]+|[()]", s)
    left = [x for x in tok(new) if not any(x == a or x.endswith("/" + a) or x.endswith("}/" + a) for a in added)]
    return left == tok(old) and len(left) < len(tok(new))


def file_effects(path, status, base, head, added=()):
    """The effects of one changed file (see the module's doc); added = the paths the same change adds."""
    if path.startswith(NOTHING_PREFIX) or path.endswith(NOTHING_EXT):
        return set()
    if path.endswith(C_EXT) and path.split("/")[0] in ("src", "snes", "vorbis", "tests") and status == "A":
        return new_c_file_effects(path, tree_files(head))
    if path == "CMakeLists.txt" and status == "M" and added and cmake_only_adds(show(base, path), show(head, path), added):
        return set()
    if path.endswith(C_EXT) and path.split("/")[0] in ("src", "snes", "vorbis", "tests"):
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
    if path.startswith(("tools/gen/", "assets/")) or path == "tools/setup.py":
        return {(ALL, path + ": makes the data every run reads (ct_assets.dat, src/data/)")}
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
    effects = []
    changed = changed_files(base, head)
    added = [p for s, p in changed if s == "A"]
    for status, path in changed:
        effects += sorted(file_effects(path, status, base, head, added), key=lambda e: (e[0], str(e[1])))
        effects.append(("read", path))                # a check that reads the file as data (a lint, a census)
    # a macro reaches where its name is used: in the new tree, and in the old one (a use the change removed)
    effects = expand_macros(effects, head) + [e for e in expand_macros(effects, base) if e[0] != "macro"]
    return resolve(resolve_newdecls(effects, base), m, checks, base_checks)


def resolve(effects, m, checks, base_checks=None):
    """The effects of a change -> (selected {name: [reasons]}, all_reason or None)."""
    sel = {}

    def add(name, why):
        sel.setdefault(name, [])
        if why not in sel[name] and len(sel[name]) < 4:
            sel[name].append(why)

    names = [c["name"] for c in checks]
    mc = m["checks"]
    code = False
    if True:
        for kind, arg in effects:
            if kind == "read":
                for n, e in mc.items():
                    if arg in e.get("reads", ()):
                        add(n, "%s: read by the check" % arg)
                continue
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
            elif e.get("status") != "PASS":
                add(n, "failed when the map was made: its passing run's coverage is unknown")
    return sel, None


SELFTEST_C = """#include <stdint.h>
#define K 3
static const int tab[3] = {1, 2, 3};
int g_table[2] = {4, 5};
typedef struct { int a; } T;
int f(int x);
DEFINE_THING(foo);

/* a comment */
static int f(int x) {
  if (x) {           // a brace in a comment {
    return tab[x] + K;
  }
  return "}"[0];
}

int
h(void)
{
  return f(1);
}
"""


def _selftest_case(old, edit, path="src/t.c"):
    import difflib
    new = edit(old)
    ol, nl = old.splitlines(True), new.splitlines(True)
    diff = "".join(difflib.unified_diff(ol, nl, "a", "b", n=0))
    return c_effects(path, old, new, diff)


def selftest():
    """The scanner on every C file (each line of code in an item) and the classifier on known edits."""
    bad = 0
    files = []
    for top in ("src", "snes"):
        for dp, _d, fns in os.walk(os.path.join(ROOT, top)):
            files += [os.path.join(dp, f) for f in fns if f.endswith(C_EXT)]
    for f in sorted(files):
        with open(f, encoding="utf-8", errors="replace") as fh:
            its, lines = items(fh.read())
        miss = [i for i, l in enumerate(lines, 1) if l.strip() and _item_at(its, i) is None]
        if miss:
            bad += 1
            print("FAIL scanner: %s:%d holds code in no item" % (os.path.relpath(f, ROOT), miss[0]))
    print("scanner: %d C files, %d with code outside every item" % (len(files), bad))
    cases = [
        ("a statement in a function body", lambda s: s.replace("return f(1);", "return f(2);"),
         {("fn", ("src/t.c", "h"))}),
        ("a comment only", lambda s: s.replace("/* a comment */", "/* another comment */"), set()),
        ("a string literal", lambda s: s.replace('"}"[0]', '"]"[0]'), {("fn", ("src/t.c", "f"))}),
        ("a brace in a comment, a string", lambda s: s.replace("// a brace in a comment {", "// }}"), set()),
        ("a line inside a nested block", lambda s: s.replace("tab[x] + K", "tab[x] - K"),
         {("fn", ("src/t.c", "f"))}),
        ("a prototype", lambda s: s.replace("int f(int x);", "int f(unsigned x);"), {("anyfn", "f")}),
        ("a macro", lambda s: s.replace("#define K 3", "#define K 4"), {("macro", "K")}),
        ("an include", lambda s: s.replace("#include <stdint.h>", "#include <stddef.h>"), {("file", "src/t.c")}),
        ("file-static data", lambda s: s.replace("{1, 2, 3}", "{1, 2, 4}"), {("file", "src/t.c")}),
        ("global data", lambda s: s.replace("{4, 5}", "{4, 6}"), {ALL}),
        ("a type in a .c", lambda s: s.replace("int a; } T", "int a, b; } T"), {("file", "src/t.c")}),
        ("a new enum in a .c", lambda s: s + "\nenum { E_A = 1, E_B };\n", {("file", "src/t.c")}),
        ("a struct tag in a .c", lambda s: s + "\nstruct S2 { int q; };\n", {("file", "src/t.c")}),
        ("a top-level macro invocation", lambda s: s.replace("DEFINE_THING(foo)", "DEFINE_THING(bar)"), {ALL}),
        ("a new function", lambda s: s + "\nstatic int z(void) { return 0; }\n", {("fn", ("src/t.c", "z"))}),
        ("a return type on its own line", lambda s: s.replace("int\nh(void)", "long\nh(void)"),
         {("fn", ("src/t.c", "h"))}),
        ("a new global", lambda s: s + "\nint g_new[3], g_two = 4;\n", {("newdecl", ("src/t.c", 23, ("g_new", "g_two")))}),
        ("new declarations sharing a line", lambda s: s + "\nuint8_t gA; static int gB[8], gC[8];\n",
         {("newdecl", ("src/t.c", 23, ("gA", "gB", "gC")))}),
        ("a new declaration with a type body", lambda s: s + "\nstruct S { int a; } gs;\n", {ALL}),
        ("a new function pointer", lambda s: s + "\nint (*gp)(int);\n", {ALL}),
        ("a new declaration on a changed line", lambda s: s.replace("int g_table[2] = {4, 5};",
                                                                     "int g_table[2] = {4, 5}; int g_x;"), {ALL}),
    ]
    hcases = [
        ("a type in a header", lambda s: s.replace("int a; } T", "int a, b; } T"), {ALL}),
    ]
    for name, edit, want in cases + [(n, (e, "src/t.h"), w) for n, e, w in hcases]:
        edit, path = edit if isinstance(edit, tuple) else (edit, "src/t.c")
        got = {(k, a) if k != ALL else ALL for k, a in _selftest_case(SELFTEST_C, edit, path)}
        ok = got == want
        bad += not ok
        print("%s classify: %s -> %s" % ("PASS" if ok else "FAIL", name, sorted(map(str, got)) or "nothing"))
    # a macro reaches the functions that use it, through the macros that use it
    idx = MacroIndex([
        ("src/m.h", "#define A 1\n#define B (A + 1)\n#define P(x) x##_tail\nextern int arr[A];\n"
                    "static inline int hi(void) { return B; }\n"),
        ("src/u.c", "#include \"m.h\"\n#if A\nint q;\n#endif\nstatic int f(void) { return B; }\n"
                    "int g(void) { return 0; }\nstatic int t[B];\n"),
    ])
    mcases = [
        ("a macro used through another, in functions and file-static data", "B",
         {("fn", ("src/m.h", "hi")), ("fn", ("src/u.c", "f")), ("file", "src/u.c")}),
        ("a macro in a global declaration and a conditional", "A", ALL),
        ("a macro ## pasting may build", "x_tail", ALL),
        ("an unused macro", "UNUSED", set()),
    ]
    for name, mac, want in mcases:
        got = {e if e[0] != ALL else ALL for e in idx.expand(mac)}
        ok = (ALL in got) if want == ALL else got == want
        bad += not ok
        print("%s macro: %s -> %s" % ("PASS" if ok else "FAIL", name, sorted(map(str, got)) or "nothing"))
    # a new declaration selects nothing unless the tree before the change had one of its names
    _idents["selftest"] = {"g_old", "K"}
    dcases = [
        ("new names", ("g_new", "g_two"), []),
        ("a name the old tree had", ("g_new", "g_old"), [ALL]),
    ]
    for name, names, want in dcases:
        got = [e[0] for e in resolve_newdecls([("newdecl", ("src/t.c", 1, names))], "selftest")]
        ok = got == want
        bad += not ok
        print("%s newdecl: %s -> %s" % ("PASS" if ok else "FAIL", name, got or "nothing"))
    del _idents["selftest"]
    # a new file selects nothing, unless a header takes a name another file has; CMakeLists only naming new files
    files = ["src/a.c", "src/a.h", "snes/b.h", "src/new.c"]
    ncases = [
        ("a new .c file", new_c_file_effects("src/new.c", files), set()),
        ("a new header with its own name", new_c_file_effects("src/c.h", files + ["src/c.h"]), set()),
        ("a new header named like another", {e[0] for e in new_c_file_effects("src/b.h", files + ["src/b.h"])}, {ALL}),
    ]
    old = "set(SRC src/a.c src/z.c ${X})\nadd_executable(t ${SRC})\n"
    ccases = [
        ("CMakeLists naming a new file", cmake_only_adds(old, old.replace("src/a.c ", "src/a.c src/new.c "),
                                                         ["src/new.c"]), True),
        ("CMakeLists naming a file the change does not add", cmake_only_adds(
            old, old.replace("src/a.c ", "src/a.c src/old.c "), ["src/new.c"]), False),
        ("CMakeLists reordering the list", cmake_only_adds(
            old, old.replace("src/a.c src/z.c", "src/z.c src/new.c src/a.c"), ["src/new.c"]), False),
        ("CMakeLists with another change too", cmake_only_adds(
            old, old.replace("src/a.c ", "src/a.c src/new.c ").replace("t ${SRC}", "t2 ${SRC}"), ["src/new.c"]), False),
        ("CMakeLists unchanged", cmake_only_adds(old, old, ["src/new.c"]), False),
    ]
    for name, got, want in ncases + ccases:
        ok = got == want
        bad += not ok
        print("%s newfile: %s -> %s" % ("PASS" if ok else "FAIL", name, sorted(map(str, got)) if isinstance(got, set) else got))
    print("check_select selftest: %s" % ("OK" if not bad else "%d FAILED" % bad))
    return 1 if bad else 0


def text_effects(path, old, new):
    """file_effects for an edit held in memory (old -> new text of path)."""
    import difflib
    if path.endswith(C_EXT) and path.split("/")[0] in ("src", "snes", "vorbis", "tests"):
        diff = "".join(difflib.unified_diff(old.splitlines(True), new.splitlines(True), "a", "b", n=0))
        eff = c_effects(path, old, new, diff)
        if eff and path in oracle_sources():
            eff.add(("oracle", path))
        return eff
    return file_effects(path, "M", None, None)


def audit_mutations(m, checks, verbose=False):
    """Soundness against the suite's own proofs: every declared mutation is an edit its check is known to catch (the
    --mutate runs), so the selection for that edit must hold the check. Checks the map lacks are left out (the
    selection takes them as unknown anyway)."""
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    import regress
    n = miss = stale = allsel = 0
    sizes, mapped_sizes = [], []
    for c in checks:
        if c["name"] not in m["checks"]:
            continue
        for mi, mut in enumerate(c.get("mutations") or []):
            why, originals, resolved = regress._resolve_mutation(ROOT, mut)
            if why:
                stale += 1
                continue
            effects = []
            for (path, find, repl), (_p, text) in zip(resolved, originals):
                rel = os.path.relpath(path, ROOT).replace(os.sep, "/")
                effects += sorted(text_effects(rel, text, text.replace(find, repl, 1)),
                                  key=lambda e: (e[0], str(e[1]))) + [("read", rel)]
            sel, reason = resolve(resolve_newdecls(expand_macros(effects, None), None), m, checks)
            n += 1
            if reason:
                allsel += 1
                if verbose:
                    print("ALL  %s [%d]: %s" % (c["name"], mi, reason))
                continue
            sizes.append(len(sel))
            mapped_sizes.append(sum(1 for x in sel if x in m["checks"]))
            if c["name"] not in sel:
                miss += 1
                print("MISS %s [%d]: its mutation (%s) selects %d checks, not this one" % (
                    c["name"], mi, ", ".join(sorted({os.path.relpath(p, ROOT) for p, _f, _r in resolved})), len(sel)))
            elif verbose:
                print("ok   %s [%d]: %d checks" % (c["name"], mi, len(sel)))
    sizes.sort()
    print("audit: %d mutations of mapped checks: %d selected their check, %d MISSED, %d select ALL; %d stale skipped" % (
        n, n - miss - allsel, miss, allsel, stale))
    if sizes:
        print("audit: checks selected per mutation: median %d, 90th pct %d, max %d (of %d)" % (
            sizes[len(sizes) // 2], sizes[int(len(sizes) * 0.9)], sizes[-1], len(checks)))
    if mapped_sizes:
        mapped_sizes.sort()
        print("audit: of the %d mapped checks: median %d, 90th pct %d, max %d" % (
            len(m["checks"]), mapped_sizes[len(mapped_sizes) // 2], mapped_sizes[int(len(mapped_sizes) * 0.9)],
            mapped_sizes[-1]))
    return 1 if miss else 0


def main():
    if sys.argv[1:] == ["--selftest"]:
        return selftest()
    if sys.argv[1:2] == ["--audit-mutations"]:
        m = covmap.load_map()
        if not m:
            sys.exit("check_select: no coverage map (python tools/covmap.py build)")
        with open(os.path.join(ROOT, "tools", "regress_checks.json"), encoding="utf-8") as fh:
            return audit_mutations(m, json.load(fh)["checks"], "-v" in sys.argv)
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
