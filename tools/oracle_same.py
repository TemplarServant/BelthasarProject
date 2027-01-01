#!/usr/bin/env python3
"""oracle_same.py -- prove that the oracle is the same program as at <base>, and accept the states made with that one.

    python tools/oracle_same.py <base ref> [--write]

The cartridge's states and runs are keyed on the oracle's source text (tools/playthrough.py oracle_source_sha). A file moved
to another folder, an include nothing uses or a port's declaration changes that text and not the program. This compiles
what ct_oracle is built from, each side as its own CMakeLists.txt lists it and with ct_oracle's own definition, and compares
the objects as tools/obj_identity.py does (the bytes of every section, and where each one refers to what). It prints

    oracle-same: <n> file(s) of ct_oracle against <base>: <i> identical, <d> differ

and exits 1 when one differs. With --write and no difference, the pair goes into playthrough.py's SAME_PROGRAM: what was
made with <base>'s oracle counts for this one. Needs gcc or clang and objdump (on Windows: run it inside WSL).
"""
import os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

import obj_identity
import playthrough

ROOT = obj_identity.ROOT


def sources(tree):
    """ct_oracle's C files by name, and the source key of `tree`."""
    block, files, texts = playthrough._oracle_closure(tree)
    c = {os.path.basename(f) if f.startswith('src/') else f: f for f in files if f.endswith('.c')}
    if len(c) != sum(f.endswith('.c') for f in files):
        sys.exit('oracle-same: two sources of one name')
    return c, playthrough.oracle_source_sha(tree)


def main():
    args = [a for a in sys.argv[1:] if a != '--write']
    if len(args) != 1:
        sys.exit(__doc__)
    cc = os.environ.get('CC') or shutil.which('gcc') or shutil.which('clang')
    if not cc:
        sys.exit('oracle-same: no C compiler on PATH (set CC)')
    obj_identity.DEFS = ['-DCT_ORACLE_ONLY']
    flags = obj_identity.sdl_flags()
    tmp = tempfile.mkdtemp(prefix='orasame_')
    try:
        old = os.path.join(tmp, 'old'); os.makedirs(old)
        ar = subprocess.run(['git', 'archive', args[0], 'CMakeLists.txt', 'src', 'snes'], cwd=ROOT, capture_output=True)
        if ar.returncode != 0:
            sys.exit('oracle-same: git archive %s failed: %s' % (args[0], ar.stderr.decode(errors='replace').strip()))
        subprocess.run(['tar', '-x', '-C', old], input=ar.stdout, check=True)
        (a, was), (b, now) = sources(old), sources(ROOT)

        def one(name):
            r = [obj_identity.compile_one(cc, flags, t, s[name], os.path.join(tmp, '%d_%s.o' % (k, name.replace('/', '_'))))
                 if name in s else None for k, (t, s) in enumerate(((old, a), (ROOT, b)))]
            return name, r[0] is not None and r[0] == r[1]
        names = sorted(set(a) | set(b))
        with ThreadPoolExecutor(max_workers=min(16, os.cpu_count() or 4)) as ex:
            differ = [n for n, same in ex.map(one, names) if not same]
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print('oracle-same: %d file(s) of ct_oracle against %s: %d identical, %d differ'
          % (len(names), args[0], len(names) - len(differ), len(differ)))
    for n in differ:
        print('  DIFFERS %s' % n)
    if differ:
        return 1
    known = now == was or playthrough.SAME_PROGRAM.get(now) == was
    print('oracle-same: %s is %s%s' % (now, was, ' (already accepted)' if known else ''))
    if '--write' in sys.argv and not known:
        if now in playthrough.SAME_PROGRAM:
            sys.exit('oracle-same: %s is paired with another one already' % now)
        path = os.path.join(ROOT, 'tools', 'playthrough.py')
        with open(path, encoding='utf-8', newline='') as f:
            s = f.read()
        s, n = re.subn(r"(?m)^SAME_PROGRAM = \{", lambda m: m.group(0) + "'%s': '%s',%s                " %
                       (now, was, '\r\n' if '\r\n' in s else '\n'), s)
        assert n == 1
        with open(path, 'w', encoding='utf-8', newline='') as f:
            f.write(s)
        print('oracle-same: the pair is in tools/playthrough.py')
    return 0


if __name__ == '__main__':
    sys.exit(main())
