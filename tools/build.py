#!/usr/bin/env python3
"""Build driver for the Chrono Trigger decomp (stdlib only).

Windows: VS 2022 BuildTools vcvars64 -> cmake -S . -B build -G Ninja (RelWithDebInfo; CT_BUILD_TYPE overrides) ->
cmake --build. macOS/Linux use cmake and ninja from PATH; CMake discovers system SDL2. Native executables have .exe
compatibility aliases for the existing asset and test tools. tools/build.bat is a thin wrapper around this script.

It guards against four ways a build can look OK when it is not:

  1. LNK1168 on a locked exe leaves the old exe runnable while the failure scrolls away -> the pre-flight fails if a
     ct*.exe from build/ is running, and every failure ends in a '=== BUILD FAILED ===' banner.
  2. A banner that ignores skipped or unscheduled targets -> a per-target status table (BUILT / UP-TO-DATE / SKIPPED /
     FAILED); 'Build OK:' prints only when every expected target verified.
  3. mtime/clock skew: a source whose mtime did not advance past its .obj is silently not recompiled -> after the
     build, per-target source-content hashes (sha1) are compared against build/.ctbuildstamp.json; a changed source
     whose exe hash did not change is the skew trap: auto-heal by os.utime(now) on the changed sources, rebuild once,
     re-verify, and fail ('STALE: ...') if the exe still does not change -- unless the re-run provably compiled every
     changed source (its object is newer than the bump): then the edit changes no code (a comment) and the build is
     certified.
  4. src/data/*.h made by an older generator (git does not track them, so a pull leaves them behind) -> refused before
     anything compiles, naming the tables and the command that makes them again (tools/gen_stamp.py).

Usage:  python tools/build.py [ct|Belthasar|ct_world|ct_viewer|ct_tables_proof|ct_player_files|ct_state_file]
        CT_DATAFREE=1: Belthasar without the generated tables compiled in (docs/ROM.md)
        CT_BUILD_DIR=<dir under the repo>: build into another tree (e.g. build_alt)
        CT_COVERAGE=1: gcc --coverage on every executable but ct_oracle (tools/covmap.py)
        (no argument = build all configured targets)

Read-only with respect to the engine: it uses CMake's configured targets and source lists for freshness checks
(including conditional target_sources and file(GLOB)); it never edits source content.
"""
import glob as globmod
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time

import gen_stamp

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
# CT_BUILD_DIR=<dir under the repo>: build into another tree (e.g. build_alt) -- a second set of exes to test with while the
# player's build\Belthasar.exe is running. Everything else (the suite, the tools) keeps reading build\.
BUILD = os.path.join(ROOT, os.environ.get("CT_BUILD_DIR") or "build")
STAMP_PATH = os.path.join(BUILD, ".ctbuildstamp.json")
VCENV_BAT = os.path.join(BUILD, ".ctvcenv.bat")

BUILD_PATH_MAX = 165   # the longest build-tree path measured to build on Windows (MAX_PATH; see main)
VS_INSTALLER_DIR = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer"
VS_HARDCODED = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
VCVARS_REL = r"VC\Auxiliary\Build\vcvars64.bat"
CMAKE_REL = r"Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
NINJA_REL = r"Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"

KNOWN_TARGETS = ("ct", "ct_oracle", "Belthasar", "ct_world", "ct_viewer", "ct_tables_proof", "ct_player_files", "ct_state_file")
# Built only when named (EXCLUDE_FROM_ALL in CMake): the table pack's byte-for-byte proof (tools/gen/tables_proof.py) and
# the player's files as the Android app takes them (tools/player_files_check.py), a saved moment's container (tests/test_state_file.py).
OPTIONAL_TARGETS = ("ct_tables_proof", "ct_player_files", "ct_state_file")
# The old name ct_field still selects the playable host.
TARGET_ALIASES = {"ct_field": "Belthasar"}


def fail(reason, code=1):
    print("", flush=True)
    print("=== BUILD FAILED ===", flush=True)
    print(reason, flush=True)
    print("NOTE: any exes already in build\\ are the OLD binaries - do NOT test with them.", flush=True)
    sys.exit(code)


def sha1_file(path):
    """sha1 of file content, or None if the file does not exist."""
    try:
        h = hashlib.sha1()
        with open(path, "rb") as f:
            for chunk in iter(lambda: f.read(1 << 20), b""):
                h.update(chunk)
        return h.hexdigest()
    except OSError:
        return None


def rel(path):
    return os.path.relpath(path, ROOT).replace("\\", "/")


# ---------------------------------------------------------------- CMake sources
def request_cmake_sources():
    """Ask CMake's file API (available since 3.15) for configured source lists."""
    query = os.path.join(BUILD, ".cmake", "api", "v1", "query", "client-ct-build")
    try:
        os.makedirs(query, exist_ok=True)
        with open(os.path.join(query, "codemodel-v2"), "w"):
            pass
    except OSError as error:
        fail("cannot request CMake's configured source lists: {}".format(error))


def configured_source_lists():
    """Read active sources, with CMake conditions and generator expressions resolved."""
    reply = os.path.join(BUILD, ".cmake", "api", "v1", "reply")
    try:
        indexes = sorted(globmod.glob(os.path.join(reply, "index-*.json")))
        if not indexes:
            fail("CMake did not return configured source lists")

        def read_json(filename):
            with open(os.path.join(reply, filename), "r", encoding="utf-8") as f:
                return json.load(f)

        index = read_json(indexes[-1])
        model_file = index["reply"]["client-ct-build"]["codemodel-v2"]["jsonFile"]
        model = read_json(model_file)
        configurations = model["configurations"]
        if len(configurations) != 1:
            fail("expected one CMake configuration for the Ninja build")
        sources = {}
        for target in configurations[0]["targets"]:
            if target["name"] not in KNOWN_TARGETS:
                continue
            description = read_json(target["jsonFile"])
            sources[target["name"]] = sorted({
                os.path.normpath(os.path.join(model["paths"]["source"], source["path"]))
                for source in description["sources"]})
        return sources
    except (OSError, ValueError, KeyError, TypeError) as error:
        fail("cannot read CMake's configured source lists: {}".format(error))


# ------------------------------------------------------------------ pre-flight
def running_ct_processes():
    """[(pid, path)] of ct*.exe processes whose image lives in this repo's build/.
    Returns None if the check itself could not run."""
    ps = ("Get-Process -Name " + ",".join(KNOWN_TARGETS) +
          " -ErrorAction SilentlyContinue | ForEach-Object { \"$($_.Id)|$($_.Path)\" }")
    try:
        p = subprocess.run(["powershell", "-NoProfile", "-Command", ps],
                           capture_output=True, text=True, errors="replace", timeout=60)
    except Exception:
        return None
    hits = []
    # only an exe IN build/ locks this link: one deeper (a mutation lab's, build/_mutlabs/<k>/build/; tools/regress.py
    # --mutate) is another build tree's
    here = os.path.normcase(os.path.normpath(BUILD))
    for line in p.stdout.splitlines():
        pid, _, path = line.partition("|")
        path = path.strip()
        if path and os.path.normcase(os.path.dirname(os.path.normpath(path))) == here:
            hits.append((pid.strip(), path))
    return hits


# ------------------------------------------------------------------- toolchain
def find_vs():
    """VS installation root: vswhere if available, else the hardcoded path."""
    vswhere = os.path.join(VS_INSTALLER_DIR, "vswhere.exe")
    if os.path.isfile(vswhere):
        try:
            p = subprocess.run(
                [vswhere, "-latest", "-products", "*",
                 "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                 "-property", "installationPath"],
                capture_output=True, text=True, errors="replace", timeout=60)
            for cand in p.stdout.splitlines():
                cand = cand.strip()
                if cand and os.path.isfile(os.path.join(cand, VCVARS_REL)):
                    return cand
        except Exception:
            pass
    if os.path.isfile(os.path.join(VS_HARDCODED, VCVARS_REL)):
        return VS_HARDCODED
    fail("could not locate VS 2022 Build Tools (vswhere found nothing and the "
         "fallback path is gone): " + VS_HARDCODED)


def vcvars_env(vs_root):
    """Environment dict after vcvars64.bat (with the VS Installer dir prepended
    to PATH first, so vcvars' internal vswhere call stops printing
    \"'vswhere.exe' is not recognized\", in the shell's Portuguese locale)."""
    vcvars = os.path.join(vs_root, VCVARS_REL)
    os.makedirs(BUILD, exist_ok=True)
    with open(VCENV_BAT, "w", encoding="ascii", errors="replace") as f:
        f.write("@echo off\r\n")
        f.write('set "PATH={};%PATH%"\r\n'.format(VS_INSTALLER_DIR))
        f.write('call "{}" >nul\r\n'.format(vcvars))
        f.write("if errorlevel 1 exit /b 1\r\n")
        f.write("set\r\n")
    p = subprocess.run(["cmd", "/d", "/c", VCENV_BAT],
                       capture_output=True, text=True, errors="replace", timeout=300)
    env = {}
    for line in p.stdout.splitlines():
        k, sep, v = line.partition("=")
        if sep and k:
            env[k] = v
    lower = {k.lower() for k in env}
    if p.returncode != 0 or ("vctoolsinstalldir" not in lower and "include" not in lower):
        sys.stderr.write(p.stderr or "")
        fail("vcvars64.bat did not produce an MSVC environment ({})".format(vcvars))
    return env


def find_tool(vs_root, env, rel_path, name):
    cand = os.path.join(vs_root, rel_path)
    if os.path.isfile(cand):
        return cand
    for d in env.get("PATH", env.get("Path", "")).split(os.pathsep):
        cand = os.path.join(d, name)
        if os.path.isfile(cand):
            return cand
    fail("could not find {} (looked in the VS layout and on the vcvars PATH)".format(name))


def run_step(cmd, env, label):
    print(">> {}".format(label), flush=True)
    try:
        return subprocess.run(cmd, env=env, cwd=ROOT).returncode
    except OSError as e:
        print("failed to launch {}: {}".format(cmd[0], e), flush=True)
        return 127


def object_path(target, relpath):
    """The object Ninja compiles `relpath` (a source of `target`) into, or None: CMake's
    build/CMakeFiles/<target>.dir/<relpath>.o (.obj with MSVC)."""
    base = os.path.join(BUILD, "CMakeFiles", target + ".dir", relpath.replace("/", os.sep))
    for ext in (".o", ".obj"):
        if os.path.isfile(base + ext):
            return base + ext
    return None


# ----------------------------------------------------------------------- stamp
def load_stamp():
    try:
        with open(STAMP_PATH, "r", encoding="utf-8") as f:
            data = json.load(f)
        return data.get("targets", {}) if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def save_stamp(entries):
    tmp = STAMP_PATH + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump({"targets": entries}, f, indent=1, sort_keys=True)
    os.replace(tmp, STAMP_PATH)


def hash_sources(sources):
    out = {}
    for s in sources:
        h = sha1_file(s)
        if h is None:
            print("WARNING: source listed in CMakeLists.txt not found: {}".format(rel(s)), flush=True)
        else:
            out[rel(s)] = h
    return out


# ------------------------------------------------------------ generated tables
def check_tables(want):
    """Refuse src/data/*.h that today's generators did not make (tools/gen_stamp.py). A tree without them (or with the
    shapes, a build without the ROM) has nothing to ask, nor has a data-free Belthasar alone: it compiles none."""
    if want == "Belthasar" and os.environ.get("CT_DATAFREE", "") not in ("", "0"):
        return
    state, bad = gen_stamp.verdict()
    if state == "unstamped":
        print("WARNING: src/data has no stamp to say which generators made its {} tables; they may be old. Make them "
              "again: {}".format(len(bad), gen_stamp.MAKE), flush=True)
    elif state == "stale":
        print("STALE TABLES: {} file(s) of src/data are not what today's generators make:".format(len(bad)), flush=True)
        print("\n".join(gen_stamp.lines(bad)), flush=True)
        if os.environ.get(gen_stamp.BOOTSTRAP):
            print("building all the same ({}): the oracle that makes them again".format(gen_stamp.BOOTSTRAP), flush=True)
            return
        fail("src/data was made by other generators than this tree's (listed above); nothing was compiled or deleted.\n"
             "Make those tables again from your ROM, then build:  {}".format(gen_stamp.MAKE), 2)


# ------------------------------------------------------------------------ main
def main(argv):
    want = None
    args = [a for a in argv if a not in ("-h", "--help")]
    if len(args) != len(argv):
        print(__doc__)
        return 0
    if len(args) > 1:
        fail("usage: build.py [{}]".format("|".join(KNOWN_TARGETS)), 2)
    if args:
        want = args[0] = TARGET_ALIASES.get(args[0], args[0])
        if want not in KNOWN_TARGETS:
            fail("unknown target '{}' (know: {})".format(want, ", ".join(KNOWN_TARGETS)), 2)

    check_tables(want)

    # ---- pre-flight: refuse to build over a running exe (the LNK1168 class).
    procs = running_ct_processes() if os.name == "nt" else []
    # A single-target build links only that exe: another one running (the player's Belthasar while ct.exe is rebuilt) is
    # not in its way. `ct` also links ct_oracle (CMakeLists.txt: add_dependencies), so a running ct_oracle is in its way.
    if procs and args:
        links = {args[0].lower() + ".exe"} | ({"ct_oracle.exe"} if args[0].lower() == "ct" else set())
        procs = [(pid, path) for pid, path in procs if os.path.basename(path).lower() in links]
    if procs is None:
        print("WARNING: could not check for running ct*.exe processes (powershell "
              "unavailable?) - a locked exe will still fail the link loudly.", flush=True)
    elif procs:
        for pid, path in procs:
            print("RUNNING: PID {} -> {}".format(pid, path), flush=True)
        fail("{} process(es) from this repo's build\\ are RUNNING (listed above). "
             "Close them and re-run; refusing to link over a locked exe. "
             "(Nothing was killed.)".format(len(procs)), 2)

    exe_path = {n: os.path.join(BUILD, n + ".exe") for n in KNOWN_TARGETS}
    pre_hash = {n: sha1_file(p) for n, p in exe_path.items()}
    stamp = load_stamp()

    # ---- toolchain + the configure/build flow.
    if os.name == "nt":
        # MAX_PATH: CMake's own compiler check writes a .pdb ~90 characters below the build tree
        # (CMakeFiles\CMakeScratch\TryCompile-*\CMakeFiles\cmTC_*.dir\vc140.pdb), and cl.exe fails on it (C1041 /
        # C1083) once the whole path passes 260. Measured 2026-12-16 (VS 2022 17.14, CMake 3.31): a build tree of 165
        # characters configures and builds, one of 172 does not. Say so instead of the compiler's message.
        if len(os.path.abspath(BUILD)) > BUILD_PATH_MAX:
            fail("the build directory's path is {} characters ({}); on Windows the compiler fails past about {} "
                 "(the 260-character MAX_PATH less CMake's compiler check). Clone the repository into a shorter "
                 "path, for example C:\\src\\BelthasarProject.".format(len(os.path.abspath(BUILD)),
                                                                     os.path.abspath(BUILD), BUILD_PATH_MAX), 2)
        vs_root = find_vs()
        print("VS: {}".format(vs_root), flush=True)
        env = vcvars_env(vs_root)
        cmake = find_tool(vs_root, env, CMAKE_REL, "cmake.exe")
        ninja = find_tool(vs_root, env, NINJA_REL, "ninja.exe")
    else:
        env = dict(os.environ)
        cmake, ninja = shutil.which("cmake"), shutil.which("ninja")
        if not cmake or not ninja:
            fail("cmake and ninja must be installed and available on PATH", 2)

    # Build type: RelWithDebInfo (/O2 /Zi) keeps full symbols and line info for a crash while the ROM/engine loops run
    # at speed (every check is an oracle or engine run). CT_BUILD_TYPE overrides (Debug for a stepping session); the
    # configure is re-run when the type changes, since the cache remembers it.
    btype = os.environ.get("CT_BUILD_TYPE", "RelWithDebInfo")
    # CT_DATAFREE=1: Belthasar without the generated tables compiled in; it loads them from the pack made from the
    # player's ROM (ct_tables.dat, docs/ROM.md). Passed both ways so the cache follows the environment.
    datafree = os.environ.get("CT_DATAFREE", "") not in ("", "0")
    # CT_REFERENCE: the emulator linked beside the game, for the checks. On, but for the data-free build, which is the one
    # released; CT_REFERENCE=1 CT_DATAFREE=1 is its twin for the route (docs/INFRA.md).
    reference = os.environ.get("CT_REFERENCE", "0" if datafree else "1") not in ("", "0")
    cfg = [cmake, "-S", ROOT, "-B", BUILD, "-G", "Ninja",
           "-DCMAKE_MAKE_PROGRAM=" + ninja, "-DCMAKE_BUILD_TYPE=" + btype,
           "-DCT_DATAFREE=" + ("ON" if datafree else "OFF"),
           "-DCT_REFERENCE=" + ("ON" if reference else "OFF"),
           # CT_COVERAGE=1: the coverage tree tools/covmap.py builds (CMakeLists.txt). Passed both ways, as CT_DATAFREE.
           "-DCT_COVERAGE=" + ("ON" if os.environ.get("CT_COVERAGE", "") not in ("", "0") else "OFF")]
    request_cmake_sources()
    if run_step(cfg, env, "cmake configure (Ninja, " + btype + (", data-free" if datafree else "") + ")") != 0:
        fail("cmake configure step failed (see errors above)")
    source_lists = configured_source_lists()
    if want is not None and want not in source_lists:
        fail("target '{}' is not configured; install SDL2 for graphical targets".format(want), 2)
    requested = [want] if want is not None else [n for n in KNOWN_TARGETS
                                                  if n in source_lists and n not in OPTIONAL_TARGETS]
    if not requested:
        fail("CMake did not configure any known targets")

    bld = [cmake, "--build", BUILD]
    if want is not None:
        bld += ["--target", want]
    label = "cmake --build" + (" --target " + want if want else " (all targets)")
    if run_step(bld, env, label) != 0:
        fail("cmake --build failed (see the compiler/linker errors above; a "
             "LNK1168 means an exe in build\\ is open in another process)")

    # ---- freshness verification (kills the mtime/clock-skew false OK).
    status = {}     # name -> (STATUS, detail)
    cur_src = {}    # name -> {relpath: sha1}
    skewed = {}     # name -> [changed relpaths]
    for n in requested:
        cur_src[n] = hash_sources(source_lists[n])
        post = sha1_file(exe_path[n])
        if post is None:
            status[n] = ("FAILED", "exe missing after a 'successful' build")
            continue
        st = stamp.get(n)
        if st:
            changed = [p for p, h in cur_src[n].items()
                       if st.get("sources", {}).get(p) != h]
            if changed and post == st.get("exe"):
                skewed[n] = changed   # edit on disk, exe provably the old build

    if skewed:
        print("", flush=True)
        for n, files in skewed.items():
            print("CLOCK-SKEW TRAP on {}: source content changed since the last certified "
                  "build but the exe was NOT relinked (ninja saw a stale mtime):".format(n), flush=True)
            for p in files:
                print("    changed: {}".format(p), flush=True)
        heal = sorted({p for files in skewed.values() for p in files})
        print("auto-heal: bumping mtime to now on {} file(s) and rebuilding once...".format(len(heal)), flush=True)
        now = time.time()
        for p in heal:
            os.utime(os.path.join(ROOT, p.replace("/", os.sep)), (now, now))
        if run_step(bld, env, label + " [skew re-run]") != 0:
            fail("re-build after the clock-skew auto-heal failed (see errors above)")
        for n, files in skewed.items():
            post = sha1_file(exe_path[n])
            # Newly tracked sources must also be rebuilt before certification.
            # With no earlier content hash, an identical rebuilt exe is valid.
            previous_sources = stamp.get(n, {}).get("sources", {})
            if post == stamp.get(n, {}).get("exe") and any(p in previous_sources for p in files):
                # An edit that changes no code (a comment, on lines that keep their numbers) leaves the exe byte for byte:
                # that is not the skew trap when the re-run provably compiled every changed source -- its object is
                # newer than the bump. A source that is not compiled itself (a header) cannot be proven that way.
                objs = [object_path(n, p) for p in files]
                if all(o and os.path.getmtime(o) >= now - 1 for o in objs):
                    status[n] = ("UP-TO-DATE", "the edit to {} changes no code: recompiled, the exe is the same"
                                 .format(", ".join(files)))
                    stamp[n] = {"exe": post, "sources": cur_src[n], "when": time.strftime("%Y-%m-%d %H:%M:%S")}
                else:
                    status[n] = ("STALE", files)
            # else: healed; final status decided below from pre/post hashes

    # ---- final statuses + stamp update for every target that verified.
    for n in requested:
        if n in status:
            continue
        post = sha1_file(exe_path[n])
        status[n] = ("BUILT", None) if post != pre_hash[n] else ("UP-TO-DATE", None)
        stamp[n] = {"exe": post, "sources": cur_src[n],
                    "when": time.strftime("%Y-%m-%d %H:%M:%S")}
    save_stamp(stamp)

    # ---- per-target banner.
    print("", flush=True)
    print("--- build status " + "-" * 45, flush=True)
    ok = True
    for n in KNOWN_TARGETS:
        if n in status:
            s, detail = status[n]
            if s == "BUILT":
                line = "BUILT        ({} updated)".format(rel(exe_path[n]))
            elif s == "UP-TO-DATE":
                line = "UP-TO-DATE" + ("   ({})".format(detail) if detail else "")
            elif s == "STALE":
                ok = False
                line = "STALE        (exe did NOT change after rebuilding)"
            else:
                ok = False
                line = "FAILED       ({})".format(detail)
        elif n not in source_lists:
            line = "SKIPPED      (not configured by CMake; graphical targets require SDL2)"
        else:
            line = "not requested"
        print("  {:<11} {}".format(n, line), flush=True)
    print("-" * 62, flush=True)

    if not ok:
        for n, (s, detail) in status.items():
            if s == "STALE":
                for p in detail:
                    print("STALE: {} does not contain your edit to {}".format(rel(exe_path[n]), p), flush=True)
        fail("one or more targets failed verification (see the table above)")

    print("Build OK: {}".format(BUILD), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
