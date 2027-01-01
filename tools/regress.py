#!/usr/bin/env python3
"""regress.py -- one-command regression suite for the CT decomp.

Runs the checks declared in tools/regress_checks.json (data, not code) against the
already-built binaries in build/ and the oracle inputs in the repo root.

    python tools/regress.py               # full suite, min(12, CPUs-2) parallel jobs
    python tools/regress.py --quick       # tier "quick" only
    python tools/regress.py --list        # list checks without running
    python tools/regress.py --area map    # the checks of an area of the game (tools/regress_areas.json)
    python tools/regress.py --area map --ran quick.txt map.txt   # those of them that ran in neither saved output
    python tools/regress.py --only vm-512-scene-actors vmdiff-bedslide
    python tools/check_select.py --run     # only the checks this change can reach (tools/covmap.py's map)
    python tools/regress.py --jobs 8
    python tools/regress.py --pin render-scene1-snapshot   # re-derive expect lines
    python tools/regress.py --build       # tools/build.py first (exit code + Build OK)
    python tools/regress.py --check-inputs  # verify tools/regress_inputs.json presence/sha256
    python tools/regress.py --refresh-input-hashes  # rewrite sha256/size for present files
    python tools/regress.py --mutate NAME...  # prove NAME grades its declared mutations, in labs at once
    python tools/regress.py --mutate-all --mutate-jobs 4

Note: most ct.exe self-checks return exit code 0 even on a mismatch, so this suite does not
use exit codes: a check passes iff every literal substring in its "expect" list appears in
the combined stdout+stderr.

Checks are read-only, so they run as parallel subprocesses. A check declaring
"exclusive": true (it writes a file) runs in the exclusive lane: one at a time, in declared
order, in one worker beside the batch. Checks that run the same command (argv, env and
env_rule: run_key) share one process and each is graded on its output (run_group);
tools/regress_share.py proves when several checks can be given the same command. A check of a few
route legs that names a whole-route check ("route_run") is graded on that check's output when both
run together, and runs its own command otherwise (route_grade). Checks
whose declared inputs are missing are skipped with the missing file named (they stay in the
suite so the needed capture stays discoverable). A check whose tool stops because a state of the
playthrough's route is not there is a SKIP too, read off the line the tool prints (ROUTE_SKIP).

Exit status: 1 iff any check FAILed (SKIPs do not fail the suite).
--check-inputs exits 1 if any input is missing or its sha256 disagrees with the
manifest (when a pin is recorded). See docs/TESTING.md and tools/regress_inputs.json.
"""

import argparse
import concurrent.futures
import errno
import hashlib
import json
import os
import queue
import re
import shutil
import signal
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CHECKS_JSON = os.path.join(ROOT, "tools", "regress_checks.json")
INPUTS_JSON = os.path.join(ROOT, "tools", "regress_inputs.json")
TIMES_JSON = os.path.join(ROOT, "build", "_regress_times.json")   # each check's last duration: longest first
LAST_JSON = os.path.join(ROOT, "build", "_regress_last.json")     # the last run's failures, with output (--repin-failed)
ORACLE_CACHE = None      # set by main() unless --no-oracle-cache: build/_oracle_cache

sys.path.insert(0, os.path.join(ROOT, "tools", "ctlib"))
import checkareas  # noqa: E402
import oracle_cache  # noqa: E402
import mutlabs  # noqa: E402
sys.path.pop(0)


def _cache_real_run(env, timeout):
    """subprocess.run under the check's timeout (a cached oracle run of a check whose argv is ct.exe itself)."""
    def real(argv, **kw):
        return subprocess.run(argv, timeout=timeout, **kw)
    return real


def load_checks():
    with open(CHECKS_JSON, "r", encoding="utf-8") as f:
        return json.load(f)


def resolve_argv(argv, root=ROOT):
    """CreateProcess does not resolve 'build/ct.exe' against the subprocess cwd on
    Windows -- make argv[0] absolute against the repo root when it exists there."""
    if argv[0] in ("python", "python3"):
        return [sys.executable] + list(argv[1:])
    exe = os.path.normpath(os.path.join(root, argv[0]))
    if os.path.exists(exe):
        return [exe] + list(argv[1:])
    return list(argv)


def missing_inputs(check, root=ROOT):
    return [p for p in check.get("inputs", [])
            if not os.path.exists(os.path.join(root, p))]


def missing_tool(check):
    """"needs_tool": programs any one of which the check needs on PATH ("gcc", "clang"). What is missing, or ''."""
    tools = check.get("needs_tool") or []
    return "" if not tools or any(shutil.which(t) for t in tools) else "no %s on PATH" % " or ".join(tools)


# Where a missing input comes from, and the command that makes it: (key, title, command). A SKIP's note names the files;
# the section after the table (skip_advice) says what to run for them, so a recipe-made state does not read like a
# capture nobody else has.
ORIGINS = (
    ("rom", "made from the ROM", "python tools/setup.py --rom <your ROM>"),
    ("recipe", "states made by a recipe", "python tools/fixtures.py make all"),
    ("third-party", "public battery saves", "python tools/fetch_saves.py"),
    ("route", "states of the playthrough's route", "python tools/playthrough.py play <leg>"),
    ("private", "the owner's captures, no recipe yet (tools/private_captures.json)", None),
    ("unknown", "from none of the above", None),
)
# What a tool prints when it stops for want of a state of the route (tools/playthrough.py need_state). No check declares
# those states as inputs -- most tools make the ones they lack -- so the SKIP is read off the run's own output.
ROUTE_SKIP = re.compile(r"^route state (.+) does not exist: SKIP\r?$", re.M)
ROM_MADE = ("Chrono_Trigger_USA_SNES.sfc", "ct_assets.dat", "ct_tables.dat")
_origins = None


def input_origin(path):
    """'rom' / 'recipe' / 'third-party' / 'private' / 'unknown' for a check's input (tools/input_provenance.py's
    classes, plus the ROM and what the setup makes from it)."""
    global _origins
    if _origins is None:
        def jl(*rel):
            try:
                with open(os.path.join(ROOT, *rel), encoding="utf-8") as f:
                    return json.load(f)
            except (OSError, ValueError):
                return {}
        recipe, third = set(), set()
        fdir = os.path.join(ROOT, "tools", "fixtures")
        for n in sorted(os.listdir(fdir)) if os.path.isdir(fdir) else []:
            if n.endswith(".json"):
                recipe |= {f["path"] for f in jl("tools", "fixtures", n).get("fixtures", [])}
        for f in jl("tools", "third_party_saves.json").get("files", []):
            third.add(f["path"])
            third |= {e["path"] for e in f.get("extract", [])}
        private = {e["path"] for e in jl("tools", "private_captures.json").get("captures", [])}
        _origins = (recipe, third, private)
    recipe, third, private = _origins
    path = path.replace("\\", "/")
    if path.startswith("saves/playthrough/"):
        return "route"
    base = re.sub(r"\.(wram|vram|oam)$", "", path)   # a `peek` fixture's sidecars: the origin of its path
    if path in ROM_MADE or path.startswith(("src/data/", "src/xlat/")):
        return "rom"
    if path in recipe or base in recipe:
        return "recipe"
    if path in third:
        return "third-party"
    if path in private or base in private:
        return "private"
    return "unknown"


def skip_advice(missing):
    """Lines for the end of a run. missing: {input path: number of checks that SKIPped on it}."""
    by = {}
    for p, n in missing.items():
        by.setdefault(input_origin(p), []).append((p, n))
    if not by:
        return []
    out = ["", "The SKIPs' missing inputs, by where each comes from:"]
    for key, title, cmd in ORIGINS:
        files = sorted(by.get(key, []))
        if not files:
            continue
        out.append("  %s: %d file(s)%s" % (title, len(files), "  ->  " + cmd if cmd else ""))
        for p, n in files[:6]:
            out.append("      %s  (%d check%s)" % (p, n, "" if n == 1 else "s"))
        if len(files) > 6:
            out.append("      ... and %d more" % (len(files) - 6))
        if key == "recipe" and len(files) <= 6:
            out.append("      one alone: python tools/fixtures.py make <path>")
    if "rom" in by and len(by) > 1:
        out.append("  (the recipes and the saves' states are made with the ROM: set it up first)")
    return out


def run_check(check, root=ROOT, extra_env=None):
    """Returns dict: status PASS/FAIL/SKIP/ERROR, secs, note, out, first_miss.
    root: the tree the check runs in -- the repo, or a mutation lab (tools/ctlib/mutlabs.py), a copy of it.
    extra_env: set last, over the check's own (tools/covmap.py: where its run leaves its coverage)."""
    t0 = time.time()
    miss = missing_inputs(check, root)
    if miss:
        return {"status": "SKIP", "secs": 0.0,
                "note": "missing input: " + ", ".join(miss), "out": ""}
    if missing_tool(check):
        return {"status": "SKIP", "secs": 0.0, "note": missing_tool(check), "out": ""}
    env = dict(os.environ)
    if root != ROOT:
        # a lab's checks run its own build (the rule _build applies): the shell's other tree (CT_BUILD_DIR: battle_ab,
        # battle_sim, the *_cmp tools; PT_FIELD: playthrough.py) is not the mutant. A check's own "env" may still set
        # one.
        env.pop("CT_BUILD_DIR", None)
        env.pop("PT_FIELD", None)
    if ORACLE_CACHE:
        # the oracle cache (tools/ctlib/oracle_cache.py): a check's own oracle runs and its tools' (sitecustomize)
        env["CT_ORACLE_CACHE"] = ORACLE_CACHE
        env["PYTHONPATH"] = os.pathsep.join([os.path.join(root, "tools", "oracle_cache_site")]
                                            + [p for p in [os.environ.get("PYTHONPATH")] if p])
        if root != ROOT:
            # a lab's runs key as the repo's (oracle_cache._alias): the cartridge side of a mutant is the baseline's hit
            env["CT_ORACLE_CACHE_ALIAS"] = root + "|" + ROOT
    for k, v in (check.get("env") or {}).items():
        env[k] = str(v)
    # The player's battery save (the working folder's ct_sram.srm, src/app/field.c fieldSramPath) is no check's input: a
    # save there changes the menu checks' timing (a fresh clone has none), and a check that saved would write over it.
    # A check that wants a save names it (CT_SRAM); every other one reads a blank cart from a file of its own under
    # build/, made anew each run.
    if "CT_SRAM" not in (check.get("env") or {}):
        sram = os.path.join(root, "build", "_regress_sram", check["name"] + ".srm")
        os.makedirs(os.path.dirname(sram), exist_ok=True)
        if os.path.exists(sram):
            os.remove(sram)
        env["CT_SRAM"] = sram
    # Nor are the player's options (ct_settings.ini beside the executable, src/platform/settings.c CtSettingsPath), which an
    # interactive run reads -- the attract's checks (--scene 433) are such runs: every check plays the game with its
    # options at their defaults, whatever the shell names, unless it names a file itself.
    if "CT_SETTINGS" not in (check.get("env") or {}):
        options = os.path.join(root, "build", "_regress_options", check["name"] + ".ini")
        os.makedirs(os.path.dirname(options), exist_ok=True)
        if os.path.exists(options):
            os.remove(options)
        env["CT_SETTINGS"] = options
    # "env_rule": what a check needs only under the infinitely fast CPU's switches (CT_ORACLE_NMION_HOLD=1 and
    # CT_ORACLE_IFAST=1, CLAUDE.md) because its premise changes there, e.g. a lockstep whose port runs the rule's clock
    # needs the oracle under the rule too. Without both switches it is not read: the check runs as declared.
    if os.environ.get("CT_ORACLE_NMION_HOLD", "1") != "0" and os.environ.get("CT_ORACLE_IFAST", "1") != "0":
        for k, v in (check.get("env_rule") or {}).items():
            env[k] = str(v)
    env.update(extra_env or {})
    timeout = check.get("timeout_s", 120)
    if STOPPED:
        raise Stopped(check["name"])
    try:
        # Popen + communicate instead of run(): on a timeout the whole process tree is killed. A check whose argv is a
        # python tool spawns build\ct*.exe as a grandchild; run() would kill only the python child, leaving the exe as
        # an orphan that holds build\'s file lock, and every later build of a --mutate run would fail "inconclusive".
        argv = resolve_argv(check["argv"], root)
        if ORACLE_CACHE and os.path.basename(argv[0]).lower() == "ct.exe" and oracle_cache.mode_of(argv)[0]:
            r = oracle_cache.run(argv, dict(cwd=root, env=env, capture_output=True, text=True, errors="replace"),
                                 _cache_real_run(env, timeout), cache=ORACLE_CACHE)
            out = (r.stdout or "") + (r.stderr or "")
            return grade(check, out, time.time() - t0)
        p = subprocess.Popen(argv, cwd=root, env=env, start_new_session=os.name != "nt",
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace")
        LIVE.add(p)
        try:
            if STOPPED:                      # (the signal came between the launch and the line above)
                kill_tree(p)
            so, se = p.communicate(timeout=timeout)
        except subprocess.TimeoutExpired:
            kill_tree(p)
            so, se = p.communicate()
            raise subprocess.TimeoutExpired(p.args, timeout, output=so, stderr=se)
        finally:
            LIVE.discard(p)
        if STOPPED:
            raise Stopped(check["name"])
        out = (so or "") + (se or "")
    except subprocess.TimeoutExpired as e:
        out = ""
        for s in (e.stdout, e.stderr):
            if s:
                out += s.decode("utf-8", "replace") if isinstance(s, bytes) else s
        return {"status": "FAIL", "secs": time.time() - t0,
                "note": "TIMEOUT after %ds" % timeout, "out": out,
                "first_miss": "(timed out -- no signature matched)"}
    except OSError as e:
        return {"status": "ERROR", "secs": time.time() - t0,
                "note": "cannot exec: %s" % e, "out": ""}
    return grade(check, out, time.time() - t0)


def debug_captures():
    """The player's F5 captures at the root (ct_debug*, the slot his F9 loads among them), each with its last write."""
    with os.scandir(ROOT) as d:
        return {e.name: e.stat().st_mtime for e in d if e.name.startswith("ct_debug")}


def captures_touched(before, spans):
    """What a run did to those files, one line a file: no check may write them (one that presses F5 or F9 runs the game in
    a folder of its own). spans: name -> (began, ended); the checks running at the write are named. Not a failure: the
    player may have pressed F5 in this very folder meanwhile."""
    after = debug_captures()
    return ["regress: WARNING: %s %s, while these ran: %s"
            % (f, "was written" if f in after else "was removed",
               ", ".join(n for n, (a, b) in spans.items() if f not in after or a - 2 <= after[f] <= b + 2) or "none")
            for f in sorted(set(before) | set(after)) if before.get(f) != after.get(f)]


# The checks running now, each with every process it started. On Linux and macOS a check runs in a session of its own, so one
# signal reaches all of it; for the same reason neither the terminal's Ctrl+C nor `timeout`'s signal reaches it by itself,
# and stop_checks_on_signals passes them on. On Windows taskkill finds the tree and the console tells every process.
LIVE = set()
STOPPED = []


class Stopped(Exception):
    """The suite was told to stop: this check was killed or never started, and has no verdict."""


def kill_tree(p):
    if os.name == "nt":
        subprocess.run(["taskkill", "/F", "/T", "/PID", str(p.pid)], capture_output=True)
        return
    try:
        os.killpg(p.pid, signal.SIGKILL)     # (the session's leader: its pid is the group's)
    except OSError:                          # (the group is gone)
        p.kill()


def stop_checks_on_signals():
    if os.name == "nt":
        return

    def stop(num, _frame):
        STOPPED.append(num)
        for p in list(LIVE):
            kill_tree(p)
        if num == signal.SIGINT:
            raise KeyboardInterrupt
        sys.exit(128 + num)
    for num in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        if signal.getsignal(num) is not signal.SIG_IGN:      # (nohup, or a shell's background job)
            signal.signal(num, stop)


SUITE_LOCK = None         # (kept open while the suite runs: the system frees the lock with the process, however it ends)


def one_suite_per_tree(root=ROOT, labs=False):
    """Refuse to start while another suite runs in this tree: the checks of both would write the same files (their
    captures, build/_regress_sram). The lock is the system's, on build/_regress.lock: a suite that died holds nothing.
    labs: a --mutate that works in the mutation labs, which are trees of their own: it runs beside a suite, and only
    another one in the same labs keeps it out (build/_mutlabs.lock)."""
    global SUITE_LOCK
    os.makedirs(os.path.join(root, "build"), exist_ok=True)
    f = open(os.path.join(root, "build", "_mutlabs.lock" if labs else "_regress.lock"), "a+", encoding="utf-8", errors="replace")
    try:
        if os.name == "nt":
            import msvcrt
            f.seek(1 << 30)                  # (far past the text: nobody reads across a locked byte)
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError as e:
        if e.errno not in (errno.EACCES, errno.EAGAIN, errno.EWOULDBLOCK, errno.EDEADLK):
            print("regress: this file system locks no file (%s): two suites here would not be told apart" % e)
            f.close()
            return
        f.seek(0)
        print("regress: another %s (%s): %s" % ("--mutate is running in this tree's labs" if labs else
                                               "suite is running in this tree", root, f.readline().strip()))
        print("regress: wait for it, stop it, or use another worktree")
        f.close()
        sys.exit(2)
    f.seek(0)
    f.truncate()
    f.write("process %d: %s\n" % (os.getpid(), " ".join(sys.argv[1:]) or "the full suite"))
    f.flush()
    SUITE_LOCK = f


def run_key(check):
    """Two checks with this key run the same process: the same argv, env and env_rule."""
    return json.dumps([check["argv"], check.get("env") or {}, check.get("env_rule") or {}], sort_keys=True)


def run_group(group):
    """One process for checks that run the same command (run_key): a run is a pure function of its argv and env, so the
    first check that can run (all its inputs present) runs it and every other one is graded on the same output. A check
    with a missing input SKIPs on its own. tools/regress_share.py proves when checks can be given the same env.
    Returns [(check, result)]."""
    out = [(c, run_check(c)) for c in group if missing_inputs(c) or missing_tool(c)]
    live = [c for c in group if not missing_inputs(c) and not missing_tool(c)]
    if live:
        r = run_check(live[0])
        out.append((live[0], r))
        for c in live[1:]:
            if r["status"] == "ERROR" or r.get("note", "").startswith("TIMEOUT"):
                out.append((c, dict(r)))
            else:
                out.append((c, grade(c, r.get("out", ""), r["secs"])))
    return out


# ---- a few legs of the route, graded on the whole route's run ("route_run")
#
# `playthrough.py cmp all` plays every leg as its own `cmp <leg>`, so a check of a few legs beside it would play them a
# second time. Such a check names the whole-route check on its clock in "route_run"; when this suite runs both, what its
# own command would print is taken out of the route's output and graded as ever. Alone (--only, --mutate, --pin) it runs
# its command, and so it does whenever the route's run does not hold its legs: a time limit, an error, a leg with no
# verdict, a program or an input that changed since the route started.
ROUTE_NOTE = "graded on the route's output"


def route_legs(check):
    """The legs a `playthrough.py cmp <a,b,c>` check plays, [] for any other command."""
    a = check["argv"]
    ok = len(a) > 3 and a[1:3] == ["tools/playthrough.py", "cmp"] and a[3] != "all" and a[4:] in ([], ["--clock"])
    return a[3].split(",") if ok else []


def route_pictures(check):
    """The pictures a tools/field_picture_cmp.py check grades (its expected lines name them), [] for any other command."""
    if "tools/field_picture_cmp.py" not in check["argv"]:
        return []
    return [m.group(1) for m in (re.match(r"fieldpicture: (\S+) leg ", w) for w in check.get("expect", [])) if m]


def route_run_fits(check, whole):
    """The whole-route check plays check's legs as check does: `cmp all` on the same clock, under the same environment.
    With `--pictures` it also prints the lines of the field pictures its run shows (playthrough.leg_pictures)."""
    a = whole["argv"]
    if route_pictures(check):
        return bool(a[1:4] == ["tools/playthrough.py", "cmp", "all"] and "--pictures" in a
                    and all((check.get(k) or {}) == (whole.get(k) or {}) for k in ("env", "env_rule")))
    return bool(route_legs(check) and a[1:4] == ["tools/playthrough.py", "cmp", "all"]
                and [x for x in a[4:] if not x.startswith("-j") and x != "--pictures"] == check["argv"][4:]
                and all((check.get(k) or {}) == (whole.get(k) or {}) for k in ("env", "env_rule")))


def route_stamp(checks, root=None):
    """What a route run is made of: the programs and the game's data by their sum (an old program with a new date, or a new
    one of the same size, is told), the checks' other inputs by size and time."""
    root = root or ROOT
    build = os.environ.get("CT_BUILD_DIR") or os.path.join(root, "build")
    paths = {os.path.join(build, n + x) for n in ("Belthasar", "ct", "ct_oracle") for x in ("", ".exe")}
    paths |= {p for p in (os.environ.get("PT_FIELD"),) if p}
    paths.add(os.path.join(root, "ct_assets.dat"))
    summed = set(paths)
    paths |= {os.path.join(root, p) for c in checks for p in c.get("inputs") or []}
    stamp = []
    for p in sorted(paths):
        try:
            if p in summed:
                with open(p, "rb") as f:
                    stamp.append((p, hashlib.sha256(f.read()).hexdigest()))
                continue
            s = os.stat(p)
            stamp.append((p, s.st_size, s.st_mtime_ns))
        except OSError:
            stamp.append((p, None, None))
    return stamp


def route_output(legs, out):
    """What `cmp <legs>` prints, taken from the output of `cmp all`; None unless every leg has one verdict there."""
    lines, block = {n: [] for n in legs}, None
    for line in out.splitlines():
        m = re.match(r"playthrough: (\S+) ", line)
        if m:
            block = lines.get(m.group(1))
        elif not line.startswith("  "):
            block = None
        if block is not None:
            block.append(line)
    verdicts = [[l for l in lines[n] if re.match(r"playthrough: \S+ (SAME|DIFFERENT) -- ", l)] for n in legs]
    if any(len(v) != 1 for v in verdicts):
        return None
    same = sum(v[0].split()[2] == "SAME" for v in verdicts)
    return "\n".join([l for n in legs for l in lines[n]] + ["playthrough: %d/%d legs SAME" % (same, len(legs))]) + "\n"


def route_grade(check, whole, result, before, after):
    """check's result on the whole-route check's `result`, or None: check then runs its own command. before / after:
    route_stamp when the route started and now."""
    if result["status"] not in ("PASS", "FAIL") or result.get("note", "").startswith("TIMEOUT"):
        return None
    if before != after or not route_run_fits(check, whole) or missing_inputs(check) or missing_tool(check):
        return None
    names = route_pictures(check)
    if names:                                                 # (a picture this route's run did not show has no line: its own command)
        got = [l for l in result.get("out", "").splitlines() if l.startswith("fieldpicture: ") and l.split()[1] in names]
        out = "\n".join(got) + "\n" if len(got) == len(names) else None
    else:
        out = route_output(route_legs(check), result.get("out", ""))
    if out is None:
        return None
    r = grade(check, out, 0.0)
    if r["status"] == "PASS":                                 # a line is compared whole
        lines = out.splitlines()
        miss = next((w for w in check.get("expect", []) if w not in lines), None)
        if miss is not None:
            r = {"status": "FAIL", "secs": 0.0, "note": "signature missing", "out": out, "first_miss": miss}
    r["note"] = "; ".join(n for n in (ROUTE_NOTE, r.get("note")) if n)
    r["route"] = True
    return r


def route_plan(groups):
    """Splits run_key groups into (those to start now, {whole-route check's name: [groups that wait for it]})."""
    here = {c["name"]: c for g in groups for c in g}
    now, wait = [], {}
    for g in groups:
        w = here.get(g[0].get("route_run"))
        if w is not None and all(c.get("route_run") == w["name"] and route_run_fits(c, w) for c in g):
            wait.setdefault(w["name"], []).append(g)
        else:
            now.append(g)
    return now, wait


def run_batch(ex, groups, report):
    """Runs the groups in the executor, each result through report([(check, result)]) as it comes. The checks of a few
    route legs wait for the whole route's run (route_plan), holding no worker, and are graded on it or run."""
    now, wait = route_plan(groups)
    waiting = [c for gs in wait.values() for g in gs for c in g]

    def one(g):
        stamp = route_stamp(waiting) if any(c["name"] in wait for c in g) else None
        return run_group(g), stamp

    futs = {ex.submit(one, g) for g in now}
    while futs:
        done, futs = concurrent.futures.wait(futs, return_when=concurrent.futures.FIRST_COMPLETED)
        for fut in done:
            pairs, stamp = fut.result()
            report(pairs)
            for whole, result in pairs:
                for g in wait.pop(whole["name"], []):
                    after = route_stamp(waiting)
                    graded = [(c, route_grade(c, whole, result, stamp, after)) for c in g]
                    report([(c, r) for c, r in graded if r])
                    alone = [c for c, r in graded if not r]
                    if alone:
                        futs.add(ex.submit(one, alone))


def grade(check, out, secs):
    m = ROUTE_SKIP.search(out)
    if m:
        # A SKIP only when the run stopped there with nothing graded: a result printed before the stop is not hidden.
        wants, pins = check.get("expect", []), check.get("pin") or []
        if any(any(w in l for w in wants) or any(re.search(rx, l) for rx in pins)
               for l in out.splitlines() if not ROUTE_SKIP.match(l)):
            return {"status": "FAIL", "secs": secs, "out": out,
                    "note": "stopped part way, missing route state: " + m.group(1),
                    "first_miss": next((w for w in wants if w not in out), m.group(0).strip())}
        return {"status": "SKIP", "secs": secs, "note": "missing route state: " + m.group(1), "out": out,
                "missing": [m.group(1)]}
    for want in check.get("expect", []):
        if want not in out:
            return {"status": "FAIL", "secs": secs,
                    "note": "signature missing", "out": out, "first_miss": want}
    return {"status": "PASS", "secs": secs, "note": check.get("note_pass", ""),
            "out": out}


def nearby_lines(out, want, n=8):
    """Actual output lines near the missed expectation: lines sharing its first
    token (e.g. 'checkowcam:'), else the last n non-empty lines."""
    lines = [l for l in out.splitlines() if l.strip()]
    token = want.split()[0] if want.split() else ""
    hits = [l for l in lines if token and token in l]
    return (hits or lines[-n:])[:n]


def print_failure_detail(name, check, res):
    print("--- FAIL %s" % name)
    print("    cmd: %s" % " ".join(check["argv"]))
    if check.get("env"):
        print("    env: %s" % " ".join("%s=%s" % kv for kv in check["env"].items()))
    print("    first missing expectation:")
    print("      %r" % res.get("first_miss", ""))
    print("    actual nearby output:")
    near = nearby_lines(res.get("out", ""), res.get("first_miss", "") or "")
    if not near:
        print("      (no output)")
    for l in near:
        print("      | %s" % l)


def pin_from_output(check, out):
    """The check's new expect lines from an output: every line matching one of its pin regexes. (lines, unmatched)."""
    new_expect, problems = [], []
    for rx in check.get("pin") or []:
        matched = [l for l in out.splitlines() if re.search(rx, l)]
        if not matched:
            problems.append(rx)
            continue
        for l in matched:
            if l not in new_expect:
                new_expect.append(l)
    return new_expect, problems


def write_checks(data):
    # indent=2 + ensure_ascii=False = the format the file is already in. With json.dump's defaults a
    # one-line re-pin would rewrite the whole file (other indent, every non-ASCII character escaped)
    # and hide the actual change in the diff.
    with open(CHECKS_JSON, "w", encoding="utf-8", newline="\n") as f:
        json.dump(data, f, indent=2, ensure_ascii=False)
        f.write("\n")


def print_pin_diff(name, old, new):
    print("regress: pinned %s" % name)
    for l in old:
        if l not in new:
            print("    - %s" % l)
    for l in new:
        if l not in old:
            print("    + %s" % l)
    if old == new:
        print("    (unchanged)")


def do_pin(data, names, jobs):
    """Re-pin NAMES: run them (in parallel, without expectations) and rewrite each one's expect lines."""
    checks = {c["name"]: c for c in data["checks"]}
    for name in names:
        if name not in checks:
            print("regress: no check named %r" % name)
            return 2
        miss = missing_inputs(checks[name])
        if miss:
            print("regress: cannot pin %s -- missing input: %s" % (name, ", ".join(miss)))
            return 2
        if not checks[name].get("pin"):
            print("regress: check %s has no 'pin' regexes" % name)
            return 2
    print("regress: running %d check(s) to re-pin..." % len(names))
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, jobs)) as ex:
        outs = dict(zip(names, ex.map(lambda n: run_check(dict(checks[n], expect=[])).get("out", ""), names)))
    return apply_pins(data, checks, outs)


def apply_pins(data, checks, outs):
    rc = 0
    for name, out in outs.items():
        check = checks[name]
        new_expect, problems = pin_from_output(check, out)
        if problems:
            print("regress: PIN FAILED %s -- no output line matched:" % name)
            for rx in problems:
                print("    %r" % rx)
            for l in nearby_lines(out, "", 12):
                print("    | %s" % l)
            rc = 1
            continue
        old = check.get("expect", [])
        check["expect"] = new_expect
        print_pin_diff(name, old, new_expect)
    write_checks(data)
    return rc


def do_repin_failed(data):
    """Re-pin every check that failed on the last suite run from the output that run saved; nothing is run again.
    A failure with no pin regexes, or a timeout, is listed and left alone."""
    try:
        with open(LAST_JSON, encoding="utf-8") as f:
            last = json.load(f)
    except (OSError, ValueError):
        print("regress: no saved run (%s) -- run the suite first" % LAST_JSON)
        return 2
    checks = {c["name"]: c for c in data["checks"]}
    outs, skipped = {}, []
    for name, r in sorted(last.get("failed", {}).items()):
        c = checks.get(name)
        if c is None or not c.get("pin") or r.get("note", "").startswith("TIMEOUT") or r.get("status") == "ERROR":
            skipped.append("%s (%s)" % (name, "gone" if c is None else "no pin regexes" if not c.get("pin")
                                        else r.get("note") or r.get("status")))
            continue
        if c.get("argv") != r.get("argv") or (c.get("env") or {}) != (r.get("env") or {}):
            skipped.append("%s (its argv/env changed since that run -- --pin it)" % name)
            continue
        outs[name] = r.get("out", "")
    for sk in skipped:
        print("regress: NOT re-pinned: %s" % sk)
    if not outs:
        print("regress: nothing to re-pin from %s (run of %s)" % (LAST_JSON, last.get("when", "?")))
        return 1 if skipped else 0
    print("regress: re-pinning %d check(s) from the run of %s (no re-run)" % (len(outs), last.get("when", "?")))
    rc = apply_pins(data, checks, outs)
    return rc or (1 if skipped else 0)


def _build(root=ROOT):
    """tools/build.py of the tree at root, every target. (ok, its output, seconds)"""
    env = dict(os.environ)
    if root != ROOT:
        env.pop("CT_BUILD_DIR", None)    # a lab's checks run its build/ct*.exe: it builds there whatever the shell says
    t0 = time.time()
    p = subprocess.run([sys.executable, os.path.join(root, "tools", "build.py")], cwd=root, env=env,
                       capture_output=True, text=True, errors="replace", timeout=600)
    out = (p.stdout or "") + (p.stderr or "")
    ok = p.returncode == 0 and ("Build OK" in out or "BUILT" in out or "UP-TO-DATE" in out)
    return ok, out, time.time() - t0


def do_build():
    """Drive tools/build.py (it verifies each target's artifact). Prefer its exit code.

    build.py only prints 'Build OK' after per-target verification and fails if a
    ct*.exe from this build/ is still running (locked). Fall back message if the
    banner is missing despite exit 0.
    """
    print("regress: building (python tools/build.py)...")
    ok, out, secs = _build()
    print("regress: build %s (%.1fs)" % ("OK" if ok else "FAILED", secs))
    if not ok:
        for l in out.splitlines()[-25:]:
            print("    | %s" % l)
        print("regress: aborting (build.py failed). If a ct*.exe is running it holds "
              "the file lock — kill it and rebuild.")
    return ok


def _read_exact(path):
    with open(path, "r", encoding="utf-8", newline="") as f:
        return f.read()


def _write_exact(path, s):
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(s)


def _resolve_mutation(root, m):
    """The edits of mutation m in the tree at root: (stale, originals, resolved). stale is why the mutation cannot be
    applied (None when it can); originals [(path, text)] restore every file it touches; resolved [(path, find, replace)]
    carry the file's actual line endings."""
    # A mutation is a set of edits: one behaviour may live at more than one site, and an
    # edit that only covers one of them tests a path the check may never take. Single
    # find/replace stays as sugar for the common one-site case.
    originals, resolved = [], []
    for e in m.get("edits") or [m]:
        path = os.path.join(root, e["file"])
        s = _read_exact(path)
        originals.append((path, s))
        # Line endings: a working copy may be CRLF while a JSON "find" carries \n, so a multi-line
        # find would match zero times and read STALE although the source did not drift. Fit the
        # pattern to the file: try it verbatim, then with \n -> \r\n (translating "replace" the
        # same way, so a mutation never converts a CRLF file to LF). And the other way: a find
        # recorded from a CRLF working copy carries \r\n, which an LF checkout (Linux, macOS, the
        # CI, a cloud session) does not have.
        find, repl = e["find"], e["replace"]
        if find not in s and "\n" in find:
            crlf = find.replace("\r\n", "\n").replace("\n", "\r\n")
            lf = find.replace("\r\n", "\n")
            if crlf in s:
                find = crlf
                repl = repl.replace("\r\n", "\n").replace("\n", "\r\n")
            elif lf in s:
                find = lf
                repl = repl.replace("\r\n", "\n")
        resolved.append((path, find, repl))
        n_hits = s.count(find)
        if n_hits != 1:
            return "'find' matches %d times in %s (expected 1)" % (n_hits, e["file"]), originals, resolved
    return None, originals, resolved


def _apply_mutation(resolved):
    for path, find, repl in resolved:    # apply every edit, re-reading as we go so two
        _write_exact(path, _read_exact(path).replace(find, repl))  # edits to the same file compose


def _verdict_lines(mi, m, v):
    """The report of mutant mi: v is ("STALE", reason) | ("BUILD", build output) | ("RUN", run_check's result)."""
    kind, x = v
    if kind == "STALE":
        return ["  [%d] STALE -- %s. The mutation text drifted from the source; re-derive it." % (mi, x)]
    if kind == "BUILD":
        return ["  [%d] BUILD FAILED under the mutation -- inconclusive" % mi]
    if _timed_out(m, x):
        return ["  [%d] TIMED OUT %s -- the run was cut by its limit (%s), which proves nothing. Give the check a longer "
                "timeout_s, or mark the mutation \"hang\": true when the fault is an endless loop."
                % (mi, m.get("why", ""), x.get("note", ""))]
    if x["status"] == "FAIL":
        lines = ["  [%d] KILLED   %s" % (mi, m.get("why", ""))]
        if x.get("first_miss"):
            lines.append("       missed: %s" % x["first_miss"][:120])
        return lines
    return ["  [%d] SURVIVED %s  <-- the check does NOT grade this" % (mi, m.get("why", ""))]


def _timed_out(m, x):
    """The mutant's run hit the check's time limit and the mutation does not declare an endless loop ("hang": true)."""
    return x.get("note", "").startswith("TIMEOUT") and not m.get("hang")


def _killed(m, v):
    return v[0] == "RUN" and v[1]["status"] == "FAIL" and not _timed_out(m, v[1])


def _pick(check, only):
    """The mutations to run (`only`: NAME@i,j's), and a line for each whose code this system does not build ("os": "posix" or
    "nt", as os.name says it)."""
    ms = [(i, m) for i, m in enumerate(check["mutations"]) if only is None or i in only]
    return [i for i, m in ms if m.get("os", os.name) == os.name], [
        "  [%d] NOT HERE %s -- that code is built where os.name is \"%s\": run it there" % (i, m.get("why", ""), m["os"])
        for i, m in ms if m.get("os", os.name) != os.name]


def do_mutate(data, names, jobs=0):
    """Mutation testing: prove each named check grades something.

    A check may declare the edits that are supposed to break it:

        "mutations": [
          {"file": "src/app/field.c", "find": "<exact substring>",
           "replace": "<substring>", "why": "restores the rear-up gate"}
        ]

    For each one we apply the edit, rebuild, re-run the check, and require it to
    fail. A mutation the check still passes through has SURVIVED: the check does
    not grade that line, whatever its notes claim. A surviving mutation is an
    obligation of proof, not a verdict.

    jobs > 0: that many mutants at once, each in a mutation lab (_mutate_in_labs); the working tree is never edited.
    jobs == 0: one at a time in the working tree itself. The source file is always restored (finally), and rebuilt,
    before returning.
    """
    by_name = {c["name"]: c for c in data["checks"]}
    picked = {}                            # NAME@0,2: only those mutations (the ones a change touched); None: all of them
    for n in names:                        # (a name given twice is one check: NAME@0 NAME@2 is NAME@0,2)
        n, _, only = n.partition("@")
        only = {int(i) for i in only.split(",")} if only else None
        picked[n] = None if only is None or picked.get(n, only) is None else picked.get(n, set()) | only
    todo = []
    for n, only in picked.items():
        c = by_name.get(n)
        if not c:
            print("mutate: no such check '%s'" % n)
            return 2
        if not c.get("mutations"):
            print("mutate: check '%s' declares no mutations -- nothing to prove" % n)
            return 2
        todo.append((c, only))
    if jobs > 0:
        return _mutate_in_labs(todo, jobs)

    t0 = time.time()
    killed = survived = 0
    bad_base = []
    for check, only in todo:
        name = check["name"]
        base = run_check(check)
        if base["status"] != "PASS":
            print("mutate: %s -- BASELINE IS %s, fix that first (skipped)" % (name, base["status"]))
            bad_base.append(name)
            continue
        print("mutate: %s -- baseline PASS, %d mutation(s)%s" % (name, len(check["mutations"]),
              " (only %s)" % ",".join(map(str, sorted(only))) if only else ""))
        here, away = _pick(check, only)
        for l in away:
            print(l)
        for mi in here:
            m = check["mutations"][mi]
            stale, originals, resolved = _resolve_mutation(ROOT, m)
            if stale:
                v = ("STALE", stale)
            else:
                try:
                    _apply_mutation(resolved)
                    v = ("RUN", run_check(check)) if do_build() else ("BUILD", "")
                finally:
                    for path, s in originals:
                        _write_exact(path, s)
            for l in _verdict_lines(mi, m, v):
                print(l)
            if _killed(m, v):
                killed += 1
            else:
                survived += 1
        do_build()   # back to the restored source
    print("mutate: %d killed, %d survived (%.1fs)" % (killed, survived, time.time() - t0)
          + ("; %d baseline(s) not PASS: %s" % (len(bad_base), ", ".join(bad_base)) if bad_base else ""))
    return 1 if survived or bad_base else 0


def _mutate_in_labs(todo, jobs):
    """--mutate in `jobs` mutation labs at once (tools/ctlib/mutlabs.py: copies of the working tree at
    build/_mutlabs/<k>, each with its own build/). Every lab is synced with the working tree first; then a check's
    baseline and, once it PASSes, each of its mutants is one job: take a free lab, apply the edits there, build it, run
    the check in it (cwd = the lab), restore the lab. The working tree is never edited, so other sessions and the player
    build and run in it meanwhile. The oracle cache is the repo's, keyed as the repo's (CT_ORACLE_CACHE_ALIAS), and
    ct_oracle.exe is the same bytes in every lab (CMakeLists.txt /PDBALTPATH), so a port mutant's cartridge side is a
    hit on its baseline's runs.

    The verdicts and their lines are the serial path's, printed per check in the order given once all are in (and one
    line per job as it lands). A baseline that does not PASS is reported and its mutants skipped; the other checks go
    on, and the exit status is 1, as for a survivor. todo: [(check, only)] -- only, NAME@i,j's mutation indices (None:
    every one)."""
    t0 = time.time()
    pool = mutlabs.labs(ROOT, jobs)
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        copied = list(ex.map(lambda lab: lab.sync(), pool))
    print("mutate: %d lab(s) in %s synced with the working tree (%d file(s) copied, %.1fs)"
          % (jobs, mutlabs.LABS_DIR, sum(copied), time.time() - t0), flush=True)
    free = queue.Queue()
    for lab in pool:
        free.put(lab)

    def job(check, mi):
        lab = free.get()
        try:
            if mi is None:
                ok, out, _ = _build(lab.root)
                return ("RUN", run_check(check, lab.root)) if ok else ("BUILD", out)
            stale, originals, resolved = _resolve_mutation(lab.root, check["mutations"][mi])
            if stale:
                return ("STALE", stale)
            try:
                _apply_mutation(resolved)
                ok, out, _ = _build(lab.root)
                return ("RUN", run_check(check, lab.root)) if ok else ("BUILD", out)
            finally:
                for path, s in originals:
                    _write_exact(path, s)
                    lab.touched(os.path.relpath(path, lab.root))
        finally:
            free.put(lab)

    try:
        with open(TIMES_JSON, encoding="utf-8") as f:
            times = json.load(f)
    except (OSError, ValueError):
        times = {}
    verdicts = {c["name"]: {} for c, _ in todo}
    picked = {c["name"]: _pick(c, only)[0] for c, only in todo}
    base_bad = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        pending = {}
        for c, _ in sorted(todo, key=lambda t: -times.get(t[0]["name"], 1e9)):  # the slowest checks' mutants first
            pending[ex.submit(job, c, None)] = (c, None)
        try:
            while pending:
                done, _ = concurrent.futures.wait(pending, return_when=concurrent.futures.FIRST_COMPLETED)
                for fut in done:
                    check, mi = pending.pop(fut)
                    name = check["name"]
                    v = fut.result()
                    if mi is not None:
                        verdicts[name][mi] = v
                        print("mutate: %s %s" % (name, _verdict_lines(mi, check["mutations"][mi], v)[0].strip()),
                              flush=True)
                    elif v[0] == "BUILD" or v[1]["status"] != "PASS":
                        base_bad[name] = "BUILD FAILED" if v[0] == "BUILD" else v[1]["status"]
                        print("mutate: %s -- BASELINE IS %s, fix that first" % (name, base_bad[name]), flush=True)
                        if v[0] == "BUILD":
                            for l in v[1].splitlines()[-25:]:
                                print("    | %s" % l)
                    else:
                        print("mutate: %s -- baseline PASS, %d mutation(s) queued" % (name, len(picked[name])),
                              flush=True)
                        for i in picked[name]:
                            pending[ex.submit(job, check, i)] = (check, i)
        except BaseException:
            for fut in pending:      # Ctrl-C / a job's error: the queued jobs never start; a running one restores
                fut.cancel()         # its lab on the way out (job's finally)
            raise
    for lab in pool:
        lab.save()

    print()
    killed = survived = 0
    for check, only in todo:
        name = check["name"]
        if name in base_bad:
            print("mutate: %s -- BASELINE IS %s, fix that first (skipped)" % (name, base_bad[name]))
            continue
        print("mutate: %s -- baseline PASS, %d mutation(s)%s" % (name, len(check["mutations"]),
              " (only %s)" % ",".join(map(str, sorted(only))) if only else ""))
        for l in _pick(check, only)[1]:
            print(l)
        for mi in picked[name]:
            m, v = check["mutations"][mi], verdicts[name][mi]
            for l in _verdict_lines(mi, m, v):
                print(l)
            if _killed(m, v):
                killed += 1
            else:
                survived += 1
    print("mutate: %d killed, %d survived (%d lab(s), %.1fs)" % (killed, survived, jobs, time.time() - t0)
          + ("; %d baseline(s) not PASS: %s" % (len(base_bad), ", ".join(base_bad)) if base_bad else ""))
    return 1 if survived or base_bad else 0


_TEXT_INPUTS = (".py", ".c", ".h", ".json", ".md", ".txt")


def _sha256_file(path):
    # A text input is pinned by its content, not its line endings: the working copy is CRLF or LF depending on
    # core.autocrlf and on which tool last wrote the file, and git stores LF either way, so a raw hash would read
    # MISMATCH after a fresh checkout that changed nothing.
    if path.lower().endswith(_TEXT_INPUTS):
        with open(path, "rb") as f:
            return hashlib.sha256(f.read().replace(b"\r\n", b"\n")).hexdigest()
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def load_inputs_manifest():
    if not os.path.isfile(INPUTS_JSON):
        return None
    with open(INPUTS_JSON, "r", encoding="utf-8") as f:
        return json.load(f)


def do_check_inputs():
    """Verify every tools/regress_inputs.json entry: present + sha256 when pinned.

    Exit 0 if all recorded pins match and nothing required is missing.
    Missing files with sha256=null (never recorded) count as WARN/MISS but still
    exit 1 so a fresh machine is forced to notice the capture kit gap.
    """
    man = load_inputs_manifest()
    if not man:
        print("regress: missing %s" % INPUTS_JSON)
        return 2
    # Also flag checks.json inputs not listed in the manifest.
    checks = load_checks()
    declared = set()
    for c in checks["checks"]:
        for p in c.get("inputs", []):
            declared.add(p.replace("\\", "/"))
    catalog = {e["path"].replace("\\", "/"): e for e in man.get("inputs", [])}
    n_ok = n_miss = n_mismatch = n_extra = 0
    print("regress: --check-inputs (%d catalogued, %d declared by checks)"
          % (len(catalog), len(declared)))
    for path in sorted(declared):
        if path not in catalog:
            print("  EXTRA  %s  (in regress_checks.json but not regress_inputs.json)" % path)
            n_extra += 1
    for path in sorted(catalog):
        e = catalog[path]
        abs_p = os.path.join(ROOT, path)
        want = e.get("sha256")
        how = (e.get("how") or "").strip()
        if not os.path.isfile(abs_p):
            print("  MISS   %s" % path)
            if how:
                print("         how: %s" % how)
            n_miss += 1
            continue
        got = _sha256_file(abs_p)
        size = os.path.getsize(abs_p)
        if want is None:
            print("  OK-NEW %s  (%d B, no pin yet — run --refresh-input-hashes)" % (path, size))
            n_ok += 1
            continue
        if got.lower() != want.lower():
            print("  MISMATCH  %s" % path)
            print("         want %s" % want)
            print("         got  %s  (%d B)" % (got, size))
            if how:
                print("         how: %s" % how)
            n_mismatch += 1
            continue
        print("  OK     %s  (%d B)" % (path, size))
        n_ok += 1
    print("regress: inputs %d ok, %d miss, %d mismatch, %d extra"
          % (n_ok, n_miss, n_mismatch, n_extra))
    return 1 if (n_miss or n_mismatch or n_extra) else 0


def do_refresh_input_hashes():
    """Rewrite sha256/size/present_when_recorded for every catalogued path that exists."""
    man = load_inputs_manifest()
    if not man:
        print("regress: missing %s" % INPUTS_JSON)
        return 2
    # Merge any checks.json inputs that are not yet catalogued.
    checks = load_checks()
    by_path = {e["path"].replace("\\", "/"): e for e in man.get("inputs", [])}
    for c in checks["checks"]:
        for p in c.get("inputs", []):
            p = p.replace("\\", "/")
            if p not in by_path:
                by_path[p] = {
                    "path": p,
                    "kind": "unknown",
                    "regenerable": False,
                    "how": "Auto-added from regress_checks.json; fill in provenance.",
                    "used_by": [],
                    "sha256": None,
                    "size": None,
                    "present_when_recorded": False,
                }
            if c["name"] not in by_path[p].setdefault("used_by", []):
                by_path[p]["used_by"].append(c["name"])
                by_path[p]["used_by"] = sorted(by_path[p]["used_by"])
    n_upd = n_miss = 0
    for path in sorted(by_path):
        e = by_path[path]
        abs_p = os.path.join(ROOT, path)
        if not os.path.isfile(abs_p):
            e["sha256"] = None
            e["size"] = None
            e["present_when_recorded"] = False
            n_miss += 1
            print("  MISS  %s" % path)
            continue
        e["sha256"] = _sha256_file(abs_p)
        e["size"] = os.path.getsize(abs_p)
        e["present_when_recorded"] = True
        n_upd += 1
        print("  pin   %s  %s" % (path, e["sha256"][:16]))
    man["inputs"] = [by_path[p] for p in sorted(by_path)]
    with open(INPUTS_JSON, "w", encoding="utf-8", newline="\n") as f:
        json.dump(man, f, indent=2, ensure_ascii=False)   # the file's own format (its notes carry non-ASCII characters)
        f.write("\n")
    print("regress: refreshed %d hashes (%d still missing) -> %s"
          % (n_upd, n_miss, INPUTS_JSON))
    return 0


def save_run(checks, results):
    """build/_regress_times.json (durations, for the order) and build/_regress_last.json (failures + output, for
    --failed and --repin-failed); a partial run updates only the checks it ran."""
    try:
        with open(TIMES_JSON, encoding="utf-8") as f:
            times = json.load(f)
    except (OSError, ValueError):
        times = {}
    try:
        with open(LAST_JSON, encoding="utf-8") as f:
            last = json.load(f)
    except (OSError, ValueError):
        last = {}
    failed = last.get("failed", {})
    for c in checks:
        r = results[c["name"]]
        if r["status"] != "SKIP" and not r.get("route"):      # (no run of its own: the last one's time stands)
            times[c["name"]] = round(r["secs"], 1)
        failed.pop(c["name"], None)
        if r["status"] in ("FAIL", "ERROR"):
            failed[c["name"]] = {"status": r["status"], "note": r.get("note", ""), "out": r.get("out", ""),
                                 "argv": c["argv"], "env": c.get("env") or {}}
    os.makedirs(os.path.dirname(TIMES_JSON), exist_ok=True)
    with open(TIMES_JSON, "w", encoding="utf-8") as f:
        json.dump(times, f, indent=0, sort_keys=True)
    with open(LAST_JSON, "w", encoding="utf-8") as f:
        json.dump({"when": time.strftime("%Y-%m-%d %H:%M:%S"), "failed": failed}, f)


def do_summary(data):
    """--summary: the suite's counts, read from tools/regress_checks.json alone (nothing runs). The numbers the docs
    quote come from here (docs/TESTING_OVERVIEW.md)."""
    checks = data["checks"]
    tiers = {}
    for c in checks:
        tiers[c.get("tier")] = tiers.get(c.get("tier"), 0) + 1
    print("checks: %d" % len(checks))
    print("  quick: %d" % tiers.pop("quick", 0))
    print("  full: %d" % tiers.pop("full", 0))
    print("  untiered (run in the full run only): %d" % tiers.pop(None, 0))
    for t in sorted(tiers):
        print("  tier %r: %d" % (t, tiers[t]))
    print("excluded candidates: %d" % len(data.get("excluded", [])))
    print("exclusive (run one at a time): %d" % sum(1 for c in checks if c.get("exclusive")))
    print("checks with mutations: %d" % sum(1 for c in checks if c.get("mutations")))
    print("mutations: %d" % sum(len(c.get("mutations") or []) for c in checks))
    return 0


def main():
    ap = argparse.ArgumentParser(description="CT decomp regression suite")
    ap.add_argument("--list", action="store_true", help="list checks, don't run")
    ap.add_argument("--summary", action="store_true",
                    help="print the suite's counts (checks, tiers, excluded, mutations) from the JSON and exit")
    ap.add_argument("--quick", action="store_true", help="tier 'quick' checks only")
    ap.add_argument("--only", nargs="+", metavar="NAME", help="run only these checks")
    ap.add_argument("--area", nargs="+", metavar="AREA", help="only the checks of these areas of the game "
                    "(tools/regress_areas.json); with --list, which they are")
    ap.add_argument("--ran", nargs="+", metavar="OUTPUT", help="run nothing: name the checks (of --area, or all) that ran "
                    "in none of these saved outputs of one tree, a SKIP and a time limit being no run; exits 1 if any")
    ap.add_argument("--only-from", metavar="FILE",
                    help="run only the checks named in FILE, one a line (tools/check_select.py --run)")
    # Default parallelism: the checks are independent subprocesses, so the suite is bound by the
    # machine. Past about 12 jobs the wall time is floored by the single slowest check, so there is
    # little left to overlap; cpu_count-2 keeps the box usable while a run is going. --jobs overrides.
    _cpus = os.cpu_count() or 4
    ap.add_argument("--jobs", type=int, default=max(4, min(12, _cpus - 2)),
                    help="parallel subprocesses (default: max(4, min(12, CPUs-2)))")
    ap.add_argument("--pin", nargs="+", metavar="NAME", help="run NAME(s) in parallel and rewrite their expect "
                    "lines from their pin regexes (baseline re-pin)")
    ap.add_argument("--repin-failed", action="store_true",
                    help="re-pin every check that failed on the last run FROM ITS SAVED OUTPUT (no re-run); "
                         "prints each old -> new line")
    ap.add_argument("--failed", action="store_true", help="run only the checks that failed on the last run")
    ap.add_argument("--no-oracle-cache", action="store_true",
                    help="run every oracle (ct.exe --peek/--monitor/--hdma) for real (tools/ctlib/oracle_cache.py)")
    ap.add_argument("--clear-oracle-cache", action="store_true", help="empty build/_oracle_cache and exit")
    ap.add_argument("--build", action="store_true",
                    help="run tools/build.py first (honest artifact check)")
    ap.add_argument("--check-inputs", action="store_true",
                    help="verify tools/regress_inputs.json presence + sha256 pins")
    ap.add_argument("--refresh-input-hashes", action="store_true",
                    help="rewrite sha256/size in tools/regress_inputs.json from disk")
    ap.add_argument("--mutate", nargs="+", metavar="NAME",
                    help="prove these checks GRADE something: apply each declared mutation, "
                         "rebuild, and require the check to FAIL (a survivor is reported)")
    ap.add_argument("--mutate-all", action="store_true",
                    help="--mutate every check that declares mutations")
    # Mutation labs (tools/ctlib/mutlabs.py): each mutant builds and runs in its own copy of the working tree, so N run at
    # once and the tree itself is never edited. A mutant is a build on every core plus a check, so past a few labs they
    # share the compiler: CPUs/2 capped at 8. A lab is ~0.7 GB on disk.
    ap.add_argument("--mutate-jobs", type=int, default=max(2, min(8, _cpus // 2)), metavar="N",
                    help="mutants at once, each in a lab at build/_mutlabs/<k> (default min(8, CPUs/2)); 0 = one at a "
                         "time in the working tree itself (the old path)")
    args = ap.parse_args()
    stop_checks_on_signals()

    if args.check_inputs:
        sys.exit(do_check_inputs())
    if args.refresh_input_hashes:
        sys.exit(do_refresh_input_hashes())

    global ORACLE_CACHE
    cache_dir = os.path.join(ROOT, "build", "_oracle_cache")
    if args.clear_oracle_cache:
        one_suite_per_tree()                 # (a suite that runs writes in it)
        shutil.rmtree(cache_dir, ignore_errors=True)
        print("regress: emptied %s" % cache_dir)
        sys.exit(0)
    if not args.no_oracle_cache:
        ORACLE_CACHE = cache_dir

    data = load_checks()
    checks = data["checks"]

    if args.summary:
        sys.exit(do_summary(data))
    if args.repin_failed:
        sys.exit(do_repin_failed(data))
    if not (args.list or args.ran):          # (those two run nothing)
        one_suite_per_tree(labs=bool((args.mutate or args.mutate_all) and args.mutate_jobs > 0 and not args.pin))
    if args.pin:
        sys.exit(do_pin(data, args.pin, args.jobs))

    if args.ran:
        try:
            sys.exit(1 if checkareas.report(ROOT, args.area, args.ran) else 0)
        except (checkareas.Refused, OSError) as e:
            print("regress: refused: %s" % e)
            sys.exit(2)
    if args.area:
        with open(os.path.join(ROOT, checkareas.AREAS), encoding="utf-8") as f:
            areas = json.load(f)["areas"]
        try:
            checks = checkareas.pick(checks, areas, args.area)
        except checkareas.Refused as e:
            print("regress: %s" % e)
            sys.exit(2)

    if args.mutate or args.mutate_all:
        names = args.mutate if args.mutate else [c["name"] for c in checks if c.get("mutations")]
        if not names:
            print("mutate: no check declares mutations yet")
            sys.exit(2)
        sys.exit(do_mutate(data, names, max(0, args.mutate_jobs)))

    if args.quick:
        checks = [c for c in checks if c.get("tier") == "quick"]
    if args.failed:
        try:
            with open(LAST_JSON, encoding="utf-8") as f:
                failed = set(json.load(f).get("failed", {}))
        except (OSError, ValueError):
            failed = set()
        checks = [c for c in checks if c["name"] in failed]
        print("regress: %d check(s) failed on the last run" % len(checks))
    if args.only_from:
        with open(args.only_from, encoding="utf-8") as f:
            args.only = (args.only or []) + [l.strip() for l in f if l.strip()]
        if not args.only:
            print("regress: %s names no check" % args.only_from)
            sys.exit(0)
    if args.only:
        byname = {c["name"]: c for c in checks}
        unknown = [n for n in args.only if n not in byname]
        if unknown:
            print("regress: unknown check(s): %s" % ", ".join(unknown))
            print("known: %s" % ", ".join(sorted(byname)))
            sys.exit(2)
        checks = [byname[n] for n in args.only]

    if args.list:
        w = max(len(c["name"]) for c in checks) if checks else 4
        for c in checks:
            print("%-*s  %-5s  %s" % (w, c["name"], c.get("tier", "?"),
                                      " ".join(c["argv"])))
        print("(%d checks; excluded: %d -- see tools/regress_checks.json)"
              % (len(checks), len(data.get("excluded", []))))
        sys.exit(0)

    if args.build and not do_build():
        sys.exit(1)

    tree = checkareas.tree_id(ROOT)
    print(checkareas.tree_line(tree), flush=True)
    t0 = time.time()
    captures, spans = debug_captures(), {}
    results = {}
    # Longest first (the last run's durations, build/_regress_times.json; a check never timed counts as long): the wall
    # time of a parallel batch is bound below by its slowest check, and a slow check submitted last would run alone at
    # the end.
    try:
        with open(TIMES_JSON, encoding="utf-8") as f:
            times = json.load(f)
    except (OSError, ValueError):
        times = {}
    groups = {}
    for c in checks:
        groups.setdefault(run_key(c), []).append(c)
    groups = list(groups.values())
    par = sorted((g for g in groups if not any(c.get("exclusive") for c in g)),
                 key=lambda g: -max(times.get(c["name"], 1e9) for c in g))
    ser = [g for g in groups if any(c.get("exclusive") for c in g)]
    nshared = sum(len(g) - 1 for g in groups)
    if nshared:
        print("regress: %d checks in %d processes (%d share another check's run)" % (len(checks), len(groups), nshared))

    def report(pairs):
        for c, r in pairs:
            results[c["name"]] = r
            spans[c["name"]] = (time.time() - r["secs"], time.time())
            print("%-4s %s (%.1fs)" % (r["status"], c["name"], r["secs"]), flush=True)

    # The exclusive lane: the exclusive checks run one at a time, in their declared order, in one worker of the pool,
    # alongside the parallel batch, not after it. "exclusive" means a check that writes a file, and the files they
    # write (build/_nmsfx.raw, build/_svsfx.srm, the battleshot dumps ...) are shared only among themselves: no
    # read-only check names any of them, and none is graded on wall-clock time (all CT_NOPACE).
    def lane():
        for g in ser:
            report(run_group(g))

    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as ex:
        lane_fut = ex.submit(lane) if ser else None       # first: the lane is the longest single job of the batch
        run_batch(ex, par, report)
        if lane_fut:
            lane_fut.result()
    total = time.time() - t0
    save_run(checks, results)
    if ORACLE_CACHE:
        # 24 GB: room for the entries of many builds, so a branch switch or a reverted change finds a warm cache.
        # One generation of the quick tier is ~0.13 GB.
        kept, size = oracle_cache.prune(ORACLE_CACHE, int(float(os.environ.get("CT_ORACLE_CACHE_GB", "24")) * (1 << 30)))
        print("regress: oracle cache %d entries, %.2f GB (CT_ORACLE_CACHE_GB caps it, default 24)" % (kept, size / (1 << 30)))

    # failure details first, then the aligned table in declaration order
    for c in checks:
        r = results[c["name"]]
        if r["status"] in ("FAIL", "ERROR") and "first_miss" in r:
            print_failure_detail(c["name"], c, r)

    print()
    w = max(len(c["name"]) for c in checks) if checks else 4
    for c in checks:
        r = results[c["name"]]
        note = r.get("note", "")
        print("%-5s %-*s %7.1fs  %s" % (r["status"], w, c["name"], r["secs"], note))
    npass = sum(1 for r in results.values() if r["status"] == "PASS")
    nfail = sum(1 for r in results.values() if r["status"] in ("FAIL", "ERROR"))
    nskip = sum(1 for r in results.values() if r["status"] == "SKIP")
    missing = {}
    for c in checks:
        if results[c["name"]]["status"] == "SKIP":
            for p in missing_inputs(c) or results[c["name"]].get("missing", []):
                missing[p] = missing.get(p, 0) + 1
    for line in skip_advice(missing):
        print(line)
    for line in captures_touched(captures, spans):
        print(line)
    now = checkareas.tree_id(ROOT)
    if now != tree:                      # (edited meanwhile: its verdicts are of no one tree, and --ran refuses it)
        print(checkareas.tree_line(now))
    print("regress: %d pass, %d fail, %d skip in %.1fs" % (npass, nfail, nskip, total))
    sys.exit(1 if nfail else 0)


if __name__ == "__main__":
    main()
