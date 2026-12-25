#!/usr/bin/env python3
r"""Every planted fault in C must compile: a fault the compiler refuses proves nothing, and `--mutate` says so only when
someone runs it.

    python tools/mutation_compile.py [NAME ...] [--jobs N]

Applies each mutation of tools/regress_checks.json that edits a .c / .h file (the edits resolved as `regress.py
--mutate` does) to a copy of src/ and snes/ in a temporary folder, and runs the compiler's syntax check over the file it
edits -- for a header, or a .c that is part of another, over the first source that includes it. Nothing is built and no
check runs. A call to a function that does not exist is an error too: the link would refuse it. NAME limits it to those
checks. A change to the CODE breaks a fault as easily as one to the fault, so the CI runs the whole sweep on every pull
request (.github/workflows/ci.yml, a job of its own). Prints

    mutation-compile: <n> planted fault(s) in C: <c> compile, <r> refused, <s> stale, <b> unproven, <u> not checked
    mutation-compile: OK              (or one REFUSED / STALE / UNPROVEN line a fault, and "mutation-compile: FAIL")

"Unproven" is a fault in a file that does not compile here unedited, or that no source includes: nothing was learned about
it, so the run fails. "Not checked" is a fault in code another system builds (its "os"): named, never counted among those
that compile, and no failure. A NAME that is no check, and a run that compiled no fault at all, fail too.
"""
import json
import os
import queue
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import obj_identity  # noqa: E402  the flags
import regress  # noqa: E402  how a mutation's edits are resolved

ROOT = obj_identity.ROOT
# What Belthasar and the oracle harness (ct.exe) each define: a fault may sit in code only one of them compiles. The second
# is tried only on the sources that ask for one of these definitions, themselves or through seq_xlat.h.
GAME = obj_identity.DEFS
ORACLE = ['-DCT_XLAT_HDMA_REF', '-DCT_XLAT_SEQ_C3', '-DCT_DATAFREE']
ASKS = re.compile(r'CT_XLAT_NO_GWARP|CT_XLAT_HDMA_REF|CT_XLAT_SEQ_C3|CT_AUDIO_SPC_DEFAULT|#\s*include\s*"seq_xlat\.h"')


def syntax(cc, flags, tree, rel):
    """'' when rel compiles in tree under every variant, else the first error line."""
    text = open(os.path.join(tree, rel), encoding='utf-8', errors='replace').read()
    for defs in [GAME, ORACLE] if ASKS.search(text) else [GAME]:
        r = subprocess.run([cc, '-std=gnu11', '-fsyntax-only', '-Werror=implicit-function-declaration', '-Isrc', '-Isnes', rel]
                           + defs + flags, cwd=tree, capture_output=True, text=True, errors='replace')
        if r.returncode:                      # (no -w: with it gcc drops the missing function's error too)
            return next((l for l in r.stderr.splitlines() if 'error' in l), 'error')
    return ''


def includer(tree, name):
    """The first source under src/ that includes the file, itself or through another; None when none does."""
    seen, names = set(), {name}
    files = sorted(f for f in os.listdir(os.path.join(tree, 'src')) if f.endswith(('.c', '.h')))
    text = {f: open(os.path.join(tree, 'src', f), encoding='utf-8', errors='replace').read() for f in files}
    while names - seen:
        for n in sorted(names - seen):
            seen.add(n)
            hit = [f for f in files if re.search(r'#\s*include\s*"%s"' % re.escape(n), text[f])]
            for f in hit:
                if f.endswith('.c'):
                    return 'src/' + f
            names |= set(hit)
    return None


def main():
    args = sys.argv[1:]
    jobs = os.cpu_count() or 4
    if '--jobs' in args:
        i = args.index('--jobs')
        jobs = int(args[i + 1])
        del args[i:i + 2]
    data = json.load(open(os.path.join(ROOT, 'tools', 'regress_checks.json'), encoding='utf-8'))
    todo = []
    for c in data['checks']:
        if args and c['name'] not in args:
            continue
        for k, m in enumerate(c.get('mutations', [])):
            files = [e['file'] for e in m.get('edits') or [m]]
            if all(f.endswith(('.c', '.h')) for f in files):
                todo.append((c['name'], k, m, sorted(set(files))))
    cc = os.environ.get('CC') or shutil.which('gcc') or shutil.which('clang')
    if not cc:
        sys.exit('mutation-compile: no C compiler on PATH (set CC)')
    flags = obj_identity.sdl_flags()
    tmp = tempfile.mkdtemp(prefix='mutsyn_')
    try:
        labs = queue.Queue()
        for i in range(jobs):
            lab = os.path.join(tmp, str(i))
            for d in ('src', 'snes'):
                shutil.copytree(os.path.join(ROOT, d), os.path.join(lab, d))
            labs.put(lab)
        first = os.path.join(tmp, '0')
        units = {f: includer(first, os.path.basename(f)) or (f if f.endswith('.c') else None) for t in todo for f in t[3]}
        with ThreadPoolExecutor(max_workers=jobs) as ex:
            bare = dict(ex.map(lambda u: (u, syntax(cc, flags, ROOT, u)), sorted({u for u in units.values() if u})))

            def one(t):
                name, k, m, files = t
                us = {units[f] for f in files}
                if m.get('os', os.name) != os.name:
                    return name, k, 'unchecked', 'code built where os.name is "%s"' % m['os']
                if None in us:
                    return name, k, 'unproven', 'no source includes ' + ', '.join(f for f in files if not units[f])
                if any(bare[u] for u in us):
                    return name, k, 'unproven', next(u + ' does not compile here: ' + bare[u] for u in sorted(us) if bare[u])
                lab = labs.get()
                try:
                    stale, originals, resolved = regress._resolve_mutation(lab, m)
                    if stale:
                        return name, k, 'stale', stale
                    try:
                        regress._apply_mutation(resolved)
                        err = next((e for e in (syntax(cc, flags, lab, u) for u in sorted(us)) if e), '')
                    finally:
                        for path, s in originals:
                            regress._write_exact(path, s)
                    return name, k, 'refused' if err else 'compile', err
                finally:
                    labs.put(lab)
            res = list(ex.map(one, todo))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    n = {w: sum(1 for r in res if r[2] == w) for w in ('compile', 'refused', 'stale', 'unproven', 'unchecked')}
    print('mutation-compile: %d planted fault(s) in C: %d compile, %d refused, %d stale, %d unproven, %d not checked'
          % (len(res), n['compile'], n['refused'], n['stale'], n['unproven'], n['unchecked']))
    for name, k, what, text in res:
        if what != 'compile':
            print('mutation-compile: %s %s@%d: %s' % ('NOT CHECKED' if what == 'unchecked' else what.upper(), name, k, text))
    unknown = sorted(set(args) - {c['name'] for c in data['checks']})
    for a in unknown:
        print('mutation-compile: no check is named ' + a)
    if not n['compile']:
        print('mutation-compile: no fault was compiled')
    bad = unknown or n['refused'] + n['stale'] + n['unproven'] or not n['compile']
    print('mutation-compile: ' + ('FAIL' if bad else 'OK'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
