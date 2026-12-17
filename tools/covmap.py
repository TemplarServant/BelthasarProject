#!/usr/bin/env python3
"""covmap.py -- the coverage map: which functions of the engine each regression check executes, and which of the
repository's Python files and oracle runs it uses. tools/check_select.py reads it to pick the checks a change can reach.

    python tools/covmap.py build                    # every check (Linux + gcc; hours: run it on a big machine)
    python tools/covmap.py build --quick            # the quick tier only (a partial map: see below)
    python tools/covmap.py build --only NAME...     # these checks, merged into the existing map
    python tools/covmap.py info                     # what the map holds: its commit, its checks, its size

How. The tree is mirrored into a lab (build/_mutlabs/cov, tools/ctlib/mutlabs.py) and built there with gcc --coverage
(tools/build.py, CT_COVERAGE=1; CMakeLists.txt). The oracle alone (ct_oracle) is the main tree's own binary, copied over
the lab's, so the suite's oracle cache still hits (tools/ctlib/oracle_cache.py keys on its bytes): its runs leave no
coverage, and each check logs that it made one (CT_COVMAP_ORACLE_LOG). Each check runs as tools/regress.py runs it, with
GCOV_PREFIX pointing at a folder of its own; gcov --json-format then reduces the counters to the functions that ran
(file, name) and their lines. Every Python process the check starts logs the repository files it ran
(CT_COVMAP_PYLOG, tools/oracle_cache_site/sitecustomize.py).

The map (build/_covmap/map.json.gz) is keyed by the commit it was built at, which must be the tree's own: tracked files
unmodified (--allow-dirty records the diff's hash and check_select.py then refuses to trust it). A check that SKIPs
(missing input) has no entry, and check_select.py selects it whenever it selects by coverage at all: it is unknown.
A map of part of the suite (--quick, --only) is marked partial; the checks it lacks are unknown too.

Needs gcc and gcov (Linux, or WSL on Windows: MSVC has no gcov). The checks' inputs must be present in the main tree
(python tools/fixtures.py make all; python tools/fetch_saves.py), and the main tree built (its ct_oracle.exe).
"""
import argparse
import concurrent.futures
import gzip
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAP_DIR = os.path.join(ROOT, "build", "_covmap")
MAP_PATH = os.path.join(MAP_DIR, "map.json.gz")
LAB_K = "cov"
FORMAT = 1
TIMEOUT_SCALE = 3.0           # covmap build --timeout-scale

sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.join(ROOT, "tools", "ctlib"))
import regress  # noqa: E402
import mutlabs  # noqa: E402


def git(*args, cwd=ROOT):
    return subprocess.run(["git"] + list(args), cwd=cwd, capture_output=True, text=True, errors="replace").stdout


def tree_state():
    """(commit, dirty-hash or None): the hash of the tracked files' diff against the commit, when there is one."""
    head = git("rev-parse", "HEAD").strip()
    diff = git("diff", "HEAD", "--binary")
    return head, (hashlib.sha256(diff.encode("utf-8", "replace")).hexdigest() if diff else None)


def load_map(path=MAP_PATH):
    try:
        with gzip.open(path, "rt", encoding="utf-8") as fh:
            m = json.load(fh)
    except (OSError, ValueError):
        return None
    return m if m.get("format") == FORMAT else None


def save_map(m, path=MAP_PATH):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with gzip.open(tmp, "wt", encoding="utf-8") as fh:
        json.dump(m, fh, separators=(",", ":"), sort_keys=True)
    os.replace(tmp, path)


def ranges(lines):
    """[1,2,3,7,8] -> [[1,3],[7,8]]"""
    out = []
    for n in sorted(lines):
        if out and n == out[-1][1] + 1:
            out[-1][1] = n
        else:
            out.append([n, n])
    return out


def rel_to(path, root):
    """A path under the lab (or the main tree) as repository-relative, '/'-separated; None outside both."""
    p = os.path.normpath(path)
    for r in (root, ROOT):
        r = os.path.normpath(r)
        if os.path.normcase(p).startswith(os.path.normcase(r) + os.sep):
            return os.path.relpath(p, r).replace(os.sep, "/")
    return None


def reduce_gcov(prefix, lab_root):
    """The counters a check left under its GCOV_PREFIX folder -> ({file: [function, ...]}, {file: [[a, b], ...]})."""
    gcdas = []
    for dp, _dns, fns in os.walk(prefix):
        gcdas += [os.path.join(dp, f) for f in fns if f.endswith(".gcda")]
    funcs, lines = {}, {}
    if not gcdas:
        return funcs, lines
    # gcov looks for the notes file (.gcno, written by the compiler beside the object in the lab) next to the counters:
    # link each one in
    for g in gcdas:
        orig = g[len(prefix):]                         # GCOV_PREFIX_STRIP=0: the object's absolute path follows
        gcno = orig[:-5] + ".gcno"
        dst = g[:-5] + ".gcno"
        if os.path.isfile(gcno) and not os.path.exists(dst):
            os.symlink(gcno, dst)
    with tempfile.TemporaryDirectory() as tmp:
        for i in range(0, len(gcdas), 64):
            p = subprocess.run(["gcov", "--json-format", "--stdout"] + gcdas[i:i + 64], cwd=tmp,
                               capture_output=True, text=True, errors="replace")
            for doc in p.stdout.splitlines():
                doc = doc.strip()
                if not doc.startswith("{"):
                    continue
                d = json.loads(doc)
                cwd = d.get("current_working_directory") or ""
                for f in d.get("files", []):
                    src = f["file"]
                    if not os.path.isabs(src):
                        src = os.path.join(cwd, src)
                    rel = rel_to(src, lab_root)
                    if rel is None:
                        continue
                    fs = funcs.setdefault(rel, set())
                    for fn in f.get("functions", []):
                        if fn.get("execution_count", 0) > 0:
                            fs.add(fn.get("demangled_name") or fn["name"])
                    ls = lines.setdefault(rel, set())
                    for ln in f.get("lines", []):
                        if ln.get("count", 0) > 0:
                            ls.add(ln["line_number"])
    funcs = {k: sorted(v) for k, v in funcs.items() if v}
    lines = {k: ranges(v) for k, v in lines.items() if v}
    return funcs, lines


def derive_functions(m):
    """Each check's functions from its LINES, with check_select.py's own reader of the map's commit: gcc inlines small
    static functions before it instruments (early inlining), so their counters are the caller's and gcov lists them as
    never run, while their lines are counted. A function holds an executed line -> it ran. Idempotent."""
    import check_select
    spans = {}

    def funcs_of(path):
        if path not in spans:
            try:
                text = subprocess.run(["git", "show", "%s:%s" % (m["commit"], path)], cwd=ROOT, capture_output=True,
                                      text=True, errors="replace").stdout
            except OSError:
                text = ""
            spans[path] = [(a, b, n) for a, b, k, n in check_select.items(text)[0] if k == "func"] if text else []
        return spans[path]

    for e in m["checks"].values():
        for path, rs in e["l"].items():
            if not path.endswith((".c", ".h")):
                continue
            fs = set(e["f"].get(path, ()))
            sp = funcs_of(path)
            k = 0
            for a, b in rs:                              # both sorted: one pass
                for ln in range(a, b + 1):
                    while k < len(sp) and sp[k][1] < ln:
                        k += 1
                    if k < len(sp) and sp[k][0] <= ln:
                        fs.add(sp[k][2])
            if fs:
                e["f"][path] = sorted(fs)
    m["fn_from_lines"] = True


def read_lines(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as fh:
            return [l.strip() for l in fh if l.strip()]
    except OSError:
        return []


def build_lab(lab):
    print("covmap: mirroring the tree into %s" % lab.root, flush=True)
    lab.sync()
    env = dict(os.environ)
    env.pop("CT_BUILD_DIR", None)
    env["CT_COVERAGE"] = "1"
    print("covmap: building it with gcc --coverage (tools/build.py, CT_COVERAGE=1)", flush=True)
    p = subprocess.run([sys.executable, os.path.join(lab.root, "tools", "build.py")], cwd=lab.root, env=env,
                       capture_output=True, text=True, errors="replace")
    out = (p.stdout or "") + (p.stderr or "")
    if p.returncode != 0:
        print("\n".join(out.splitlines()[-25:]))
        sys.exit("covmap: the coverage build failed")
    # the oracle alone: the main tree's own binary, so the oracle cache hits as it does for the suite
    src = os.path.join(ROOT, "build", "ct_oracle.exe")
    if not os.path.isfile(src):
        sys.exit("covmap: build the main tree first (python tools/build.py): its build/ct_oracle.exe is the map's oracle")
    shutil.copyfile(src, os.path.join(lab.root, "build", "ct_oracle.exe"))
    shutil.copymode(src, os.path.join(lab.root, "build", "ct_oracle.exe"))


def run_one(group, lab, runs_dir):
    """Run a group of checks that share one command (regress.run_key) in the lab under coverage; every member gets the
    group's coverage. Returns [(name, entry or None, result)]."""
    live = [c for c in group if not regress.missing_inputs(c, lab.root)]
    out = [(c["name"], None, regress.run_check(c, lab.root)) for c in group if c not in live]
    if not live:
        return out
    c0 = live[0]
    d = os.path.join(runs_dir, c0["name"])
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    pylog, orlog = os.path.join(d, "_py.log"), os.path.join(d, "_oracle.log")
    env = {"GCOV_PREFIX": os.path.join(d, "gcda"), "GCOV_PREFIX_STRIP": "0",
           "CT_COVMAP_PYLOG": pylog, "CT_COVMAP_ORACLE_LOG": orlog}
    # instrumented binaries run slower: the check's own timeout, scaled (a timed-out run's coverage is partial)
    c0x = dict(c0, timeout_s=int(c0.get("timeout_s", 120) * TIMEOUT_SCALE))
    r = regress.run_check(c0x, lab.root, extra_env=env)
    funcs, lines = reduce_gcov(os.path.join(d, "gcda"), lab.root)
    logged = read_lines(pylog)
    py = sorted({x for x in (rel_to(p, lab.root) for p in logged if not p.startswith("read ")) if x})
    reads = sorted({x for x in (rel_to(p[5:], lab.root) for p in logged if p.startswith("read ")) if x}
                   - set(py))
    ent = {"status": r["status"], "secs": round(r["secs"], 1), "f": funcs, "l": lines, "py": py, "reads": reads,
           "oracle": len(read_lines(orlog))}
    if r.get("note", "").startswith("TIMEOUT"):
        ent["timeout"] = True
    shutil.rmtree(d, ignore_errors=True)
    for c in live:
        rr = r if c is c0 else regress.grade(c, r.get("out", ""), r["secs"])
        e = dict(ent, status=rr["status"])
        out.append((c["name"], e, rr))
    return out


MAPPING_TOOLS = ("tools/covmap.py", "tools/check_select.py")


def only_mapping_tools_changed(a, b):
    """True when commits a and b differ only in the mapping's own tools or in docs: a map made at a is the map of b."""
    if not a:
        return False
    p = subprocess.run(["git", "diff", "--name-only", a, b], cwd=ROOT, capture_output=True, text=True)
    return p.returncode == 0 and all(f in MAPPING_TOOLS or f.startswith("docs/") or f.endswith(".md")
                                     for f in p.stdout.split())


def do_build(args):
    global TIMEOUT_SCALE
    TIMEOUT_SCALE = args.timeout_scale
    if not shutil.which("gcov"):
        sys.exit("covmap: needs gcc and gcov (Linux, or WSL on Windows)")
    commit, dirty = tree_state()
    if dirty and not args.allow_dirty:
        sys.exit("covmap: the tracked files differ from HEAD; commit first (or --allow-dirty, a map check_select.py "
                 "will not trust)")
    data = regress.load_checks()
    checks = data["checks"]
    partial = bool(args.quick or args.only)
    if args.quick:
        checks = [c for c in checks if c.get("tier") == "quick"]
    if args.only:
        byname = {c["name"]: c for c in checks}
        bad = [n for n in args.only if n not in byname]
        if bad:
            sys.exit("covmap: unknown check(s): " + ", ".join(bad))
        checks = [byname[n] for n in args.only]
    lab = mutlabs.Lab(ROOT, LAB_K)
    if args.no_build:
        lab.sync()                                         # the tools and inputs as they are; the binaries as built
    else:
        build_lab(lab)
    regress.ORACLE_CACHE = os.path.join(ROOT, "build", "_oracle_cache")
    runs_dir = os.path.join(MAP_DIR, "runs")
    os.makedirs(runs_dir, exist_ok=True)

    old = load_map()
    if old and (args.only or args.resume) and old.get("dirty") == dirty and (
            old.get("commit") == commit or (args.resume and (args.keep_commit
                                                            or only_mapping_tools_changed(old.get("commit"), commit)))):
        m = old                                            # --only / --resume add to a map of the same tree
        if args.resume:
            # a run cut short (a restart), or checks that failed for a reason of the machine's (a missing Python
            # module): every check not mapped yet or not PASS when it was, again. The map keeps its commit: the
            # tree's code is the same (only_mapping_tools_changed)
            done = {n for n, e in m["checks"].items() if e.get("status") == "PASS" and not e.get("timeout")}
            checks = [c for c in checks if c["name"] not in done]
            print("covmap: resuming, %d check(s) mapped PASS, %d to run" % (len(done), len(checks)), flush=True)
    else:
        m = {"format": FORMAT, "commit": commit, "dirty": dirty, "checks": {}}
    m["partial"] = partial or bool(m.get("partial"))
    m["built"] = time.strftime("%Y-%m-%d %H:%M:%S")

    try:
        with open(regress.TIMES_JSON, encoding="utf-8") as fh:
            times = json.load(fh)
    except (OSError, ValueError):
        times = {}
    groups = {}
    for c in checks:
        groups.setdefault(regress.run_key(c), []).append(c)
    # the exclusive checks write shared files: one at a time, as regress.py's lane
    par = sorted((g for g in groups.values() if not any(c.get("exclusive") for c in g)),
                 key=lambda g: -max(times.get(c["name"], 1e9) for c in g))
    ser = [g for g in groups.values() if any(c.get("exclusive") for c in g)]
    t0, n, total = time.time(), 0, len(checks)

    def report(rows):
        nonlocal n
        for name, ent, r in rows:
            n += 1
            if ent is not None:
                m["checks"][name] = ent
            else:
                m["checks"].pop(name, None)
            print("[%d/%d] %-4s %s (%.1fs)%s" % (n, total, r["status"], name, r["secs"],
                                                 "" if ent is not None else "  -- no coverage: " + r.get("note", "")),
                  flush=True)
        if n % 25 == 0:
            save_map(m)

    def lane():
        for g in ser:
            report(run_one(g, lab, runs_dir))

    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as ex:
        lane_fut = ex.submit(lane) if ser else None
        for fut in concurrent.futures.as_completed([ex.submit(run_one, g, lab, runs_dir) for g in par]):
            report(fut.result())
        if lane_fut:
            lane_fut.result()
    derive_functions(m)
    save_map(m)
    print("covmap: %d checks mapped in %.0fs -> %s (commit %s%s%s)" % (
        len(m["checks"]), time.time() - t0, os.path.relpath(MAP_PATH, ROOT), commit[:10],
        ", dirty" if dirty else "", ", partial" if m["partial"] else ""))


def do_info(_args):
    m = load_map()
    if not m:
        sys.exit("covmap: no map (python tools/covmap.py build)")
    ck = m["checks"]
    nf = [sum(len(v) for v in e["f"].values()) for e in ck.values()]
    print("map: commit %s%s%s, built %s" % (m["commit"][:10], " (dirty)" if m.get("dirty") else "",
                                           " (partial)" if m.get("partial") else "", m.get("built")))
    print("checks: %d (%d fail/timeout when mapped), oracle users: %d" % (
        len(ck), sum(1 for e in ck.values() if e["status"] != "PASS"), sum(1 for e in ck.values() if e["oracle"])))
    if nf:
        nf.sort()
        print("functions per check: min %d, median %d, max %d" % (nf[0], nf[len(nf) // 2], nf[-1]))
    print("size: %.1f MB" % (os.path.getsize(MAP_PATH) / 1e6))


def do_refn(_args):
    m = load_map()
    if not m:
        sys.exit("covmap: no map")
    derive_functions(m)
    save_map(m)
    print("covmap: functions re-derived from the lines of %d checks" % len(m["checks"]))


def main():
    ap = argparse.ArgumentParser(description="the coverage map of the regression checks (tools/check_select.py)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build", help="run checks under coverage and write build/_covmap/map.json.gz")
    b.add_argument("--quick", action="store_true", help="the quick tier only (a partial map)")
    b.add_argument("--only", nargs="+", metavar="NAME", help="these checks (merged into a map of the same tree)")
    b.add_argument("--jobs", type=int, default=max(2, (os.cpu_count() or 4) - 2))
    b.add_argument("--resume", action="store_true",
                   help="keep a map of this same tree and run only the checks it lacks (a run cut short)")
    b.add_argument("--keep-commit", action="store_true",
                   help="with --resume: keep the map (and its commit) across commits you know change no code a check "
                        "runs -- cache keys, mutation text (the selection then treats the commits between as new)")
    b.add_argument("--no-build", action="store_true", help="reuse the lab's coverage build as it is")
    b.add_argument("--timeout-scale", type=float, default=TIMEOUT_SCALE,
                   help="each check's timeout times this under coverage (default 3)")
    b.add_argument("--allow-dirty", action="store_true", help="map a tree whose tracked files differ from HEAD")
    sub.add_parser("info", help="summarise the map")
    sub.add_parser("refn", help="re-derive each check's functions from its lines (a map made before that rule)")
    args = ap.parse_args()
    {"build": do_build, "info": do_info, "refn": do_refn}[args.cmd](args)


if __name__ == "__main__":
    main()
