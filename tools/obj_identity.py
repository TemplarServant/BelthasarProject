#!/usr/bin/env python3
"""obj_identity.py -- prove that a change of NAMES changes no code: the objects compile to the same bytes.

    python tools/obj_identity.py [<base ref, default origin/main>] [--jobs N] [--all]

A rename-only change (a raw WRAM offset given its enum name, docs/DECOUPLING_PLAN.md phase P1; a comment; a moved
declaration) must leave every compiled object byte-identical. This compiles each C file under src/ that the change can
reach -- the changed .c files, and every .c file when a header changed (or with --all) -- twice with the same flags
and no debug information: once from the base ref's tree (git archive into a temp folder) and once from the working
tree, each from its tree's root so that __FILE__ is the same text. It prints

    obj-identity: <n> file(s) compiled against <base>: <i> identical, <d> differ, <s> not compiled on either side

and exits 1 when an object differs (the files are listed). A file that does not compile on either side with these
flags (it needs a library this machine lacks) is counted apart and is not a failure; one that compiles on one side only
is a difference. The flags are Belthasar's own definitions at -O2 (gcc or clang from PATH; CC overrides).
"""
import hashlib, os, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFS = ['-DCT_XLAT_NO_GWARP', '-DCT_AUDIO_SPC_DEFAULT=1', '-DCT_DATAFREE']


def sdl_flags():
    try:
        return subprocess.run(['sdl2-config', '--cflags'], capture_output=True, text=True).stdout.split()
    except OSError:
        return []


def compile_one(cc, flags, tree, rel, out):
    r = subprocess.run([cc, '-std=c11', '-O2', '-w', '-c', rel, '-o', out, '-Isrc', '-Isnes'] + DEFS + flags,
                       cwd=tree, capture_output=True, text=True)
    if r.returncode != 0 or not os.path.exists(out):
        return None
    return hashlib.sha256(open(out, 'rb').read()).hexdigest()


def main():
    args = [a for a in sys.argv[1:]]
    jobs = os.cpu_count() or 4
    if '--jobs' in args:
        i = args.index('--jobs'); jobs = int(args[i + 1]); del args[i:i + 2]
    every = '--all' in args
    args = [a for a in args if a != '--all']
    base = args[0] if args else 'origin/main'
    git = lambda *a: subprocess.run(['git'] + list(a), cwd=ROOT, capture_output=True, text=True).stdout
    changed = [f for f in git('diff', '--name-only', base, '--', 'src', 'snes').split() if f]
    headers = [f for f in changed if f.endswith('.h')]
    allc = sorted(f for f in git('ls-files', 'src/*.c').split() if f.count('/') == 1)
    files = allc if (headers or every) else sorted(f for f in changed if f.endswith('.c') and f in allc)
    if not files:
        print('obj-identity: 0 file(s) compiled against %s: nothing under src/ changed' % base)
        return 0
    cc = os.environ.get('CC') or shutil.which('gcc') or shutil.which('clang')
    if not cc:
        sys.exit('obj-identity: no C compiler on PATH (set CC)')
    flags = sdl_flags()
    tmp = tempfile.mkdtemp(prefix='objid_')
    try:
        old = os.path.join(tmp, 'old'); os.makedirs(old)
        ar = subprocess.run(['git', 'archive', base, 'src', 'snes'], cwd=ROOT, capture_output=True)
        if ar.returncode != 0:
            sys.exit('obj-identity: git archive %s failed: %s' % (base, ar.stderr.decode(errors='replace').strip()))
        subprocess.run(['tar', '-x', '-C', old], input=ar.stdout, check=True)
        objs = os.path.join(tmp, 'o'); os.makedirs(objs)

        def both(rel):
            n = rel.replace('/', '_')
            a = compile_one(cc, flags, old, rel, os.path.join(objs, n + '.old.o')) \
                if os.path.exists(os.path.join(old, rel)) else None
            b = compile_one(cc, flags, ROOT, rel, os.path.join(objs, n + '.new.o'))
            return rel, a, b
        with ThreadPoolExecutor(max_workers=jobs) as ex:
            res = list(ex.map(both, files))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    same = [r for r, a, b in res if a and a == b]
    neither = [r for r, a, b in res if a is None and b is None]
    differ = [r for r, a, b in res if (a or b) and a != b]
    print('obj-identity: %d file(s) compiled against %s: %d identical, %d differ, %d not compiled on either side'
          % (len(res), base, len(same), len(differ), len(neither)))
    for r in differ:
        print('  DIFFERS %s' % r)
    for r in neither:
        print('  not compiled: %s' % r)
    return 1 if differ else 0


if __name__ == '__main__':
    sys.exit(main())
