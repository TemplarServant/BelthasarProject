#!/usr/bin/env python3
r"""Every planted fault in C must compile: a fault the compiler refuses proves nothing, and `--mutate` says so only when
someone runs it.

    python tools/mutation_compile.py [NAME ...] [--jobs N]

Applies each mutation of tools/regress_checks.json that edits a .c / .h file (the edits resolved as `regress.py
--mutate` does) to a copy of src/ and snes/ in a temporary folder, and runs the compiler's syntax check over the file it
edits -- for a header, or a .c that is part of another, over every source that includes it -- wherever the fault is part
of what the compiler reads: where the preprocessor's output is another with it. A source that includes the header and
never uses the macro proves nothing. Nothing is built and no check runs. A call to a function that does not exist is an error too: the link would refuse it. NAME limits it to those
checks. A change to the CODE breaks a fault as easily as one to the fault, so the CI runs the whole sweep on every pull
request (.github/workflows/ci.yml, a job of its own). Prints

    mutation-compile: <n> planted fault(s) in C and C++: <c> compile, <r> refused, <s> stale, <b> unproven, <e> unread, <u> not checked
    mutation-compile: OK              (or one REFUSED / STALE / UNPROVEN / UNREAD line a fault, and "mutation-compile: FAIL")

"Unproven" is a fault in a file that does not compile here unedited, or that no source includes: nothing was learned about
it, so the run fails. So does an "unread" one, with an edit no source read here contains (under an #if none of the
definitions turns on, in a macro nobody uses), unless the mutation says why in a field of its own, "unread". "Not checked"
is a fault this tool cannot judge: in code another system builds (its "os"; a source whose only trouble unedited is that
there is no jni.h, the Android NDK's), in C++, or unread and declared so. It is named, never counted among those that
compile, and is no failure. A NAME that is no check, and a run that compiled no fault at all, fail too.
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


# (gcc, clang: the first error of a source for the Android NDK, on a computer without it)
NO_JNI = re.compile(r"fatal error: (jni\.h: No such file|'jni\.h' file not found)")


def variants(tree, rel):
    """The sets of definitions rel is compiled with."""
    text = open(os.path.join(tree, rel), encoding='utf-8', errors='replace').read()
    return [GAME, ORACLE] if ASKS.search(text) else [GAME]


def syntax(cc, flags, tree, rel, defs):
    """'' when rel compiles in tree with these definitions, else the first error line."""
    r = subprocess.run([cc, '-std=gnu11', '-fsyntax-only', '-Werror=implicit-function-declaration', '-Isrc', '-Isnes', rel]
                       + defs + flags, cwd=tree, capture_output=True, text=True, errors='replace')
    if not r.returncode:                      # (no -w: with it gcc drops the missing function's error too)
        return ''
    return next((l for l in r.stderr.splitlines() if 'error' in l), 'error')


def read_by_compiler(cc, flags, tree, rel, defs):
    """What is left of rel after the preprocessor, its blanks as one; the line numbers are fixed, so that a fault that only
    moves the lines below it leaves the same text."""
    r = subprocess.run([cc, '-std=gnu11', '-E', '-P', '-w', '-D__LINE__=0', '-Isrc', '-Isnes', rel] + defs + flags,
                       cwd=tree, capture_output=True, text=True, errors='replace')
    return ' '.join(r.stdout.split()) if not r.returncode else r.stderr or 'error'


def includers(tree, name):
    """Every source under src/ that includes the file, itself or through another; src/xlat/'s too, in a tree that has the
    ROM's translations."""
    seen, names, units = set(), {name}, set()
    files = sorted(d + f for d in ('', 'xlat/') if os.path.isdir(os.path.join(tree, 'src', d))
                   for f in os.listdir(os.path.join(tree, 'src', d)) if f.endswith(('.c', '.h')))
    text = {f: open(os.path.join(tree, 'src', f), encoding='utf-8', errors='replace').read() for f in files}
    while names - seen:
        for n in sorted(names - seen):
            seen.add(n)
            hit = [f for f in files if re.search(r'#\s*include\s*"(?:\.\./)?%s"' % re.escape(n), text[f])]
            units |= {'src/' + f for f in hit if f.endswith('.c')}
            names |= set(hit)
    return sorted(units)


def judge(cc, flags, tree, units, base, originals, resolved):
    """(verdict, text) of a fault whose edits are resolved in tree. Each edit has to change what the compiler reads in one
    source at least, or it was not looked at; the whole fault then has to compile in every source it changes."""
    def read():
        return {(u, i): read_by_compiler(cc, flags, tree, u, d) for u in units for i, d in enumerate(variants(tree, u))
                if (u, i) in base}

    def restore():
        for path, s in originals:
            regress._write_exact(path, s)
    try:
        for k, e in enumerate(resolved if len(resolved) > 1 else []):
            regress._apply_mutation([e])
            if all(text == base[at] for at, text in read().items()):
                return 'unread', 'edit %d changes nothing the compiler reads here' % k
            restore()
        regress._apply_mutation(resolved)
        hit = [at for at, text in read().items() if text != base[at]]
        if not hit:
            return 'unread', 'it changes nothing the compiler reads here'
        err = next((e for e in (syntax(cc, flags, tree, u, variants(tree, u)[i]) for u, i in hit) if e), '')
        return ('refused', err) if err else ('compile', '')
    finally:
        restore()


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
            if all(f.endswith(('.c', '.h', '.cpp')) for f in files):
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
        units = {f: includers(first, os.path.basename(f)) or ([f] if f.endswith('.c') else []) for t in todo for f in t[3]}
        with ThreadPoolExecutor(max_workers=jobs) as ex:
            def bare(at):
                u, i, d = at
                return (u, i), syntax(cc, flags, ROOT, u, d), read_by_compiler(cc, flags, ROOT, u, d)
            broken, base = {}, {}
            for at, err, text in ex.map(bare, [(u, i, d) for u in sorted({u for us in units.values() for u in us})
                                               for i, d in enumerate(variants(ROOT, u))]):
                if err:
                    broken[at[0]] = err
                else:
                    base[at] = text

            def one(t):
                name, k, m, files = t
                if any(f.endswith('.cpp') for f in files):
                    return name, k, 'unchecked', 'C++'
                if m.get('os', os.name) != os.name:
                    return name, k, 'unchecked', 'code built where os.name is "%s"' % m['os']
                for f in files:
                    if not units[f]:
                        return name, k, 'unproven', 'no source includes ' + f
                    if all(u in broken for u in units[f]):
                        if all(NO_JNI.search(broken[u]) for u in units[f]):
                            return name, k, 'unchecked', f + ' is built only with the Android NDK: no jni.h here'
                        return name, k, 'unproven', units[f][0] + ' does not compile here: ' + broken[units[f][0]]
                lab = labs.get()
                try:
                    stale, originals, resolved = regress._resolve_mutation(lab, m)
                    if stale:
                        return name, k, 'stale', stale
                    us = sorted({u for f in files for u in units[f] if u not in broken})
                    what, text = judge(cc, flags, lab, us, base, originals, resolved)
                    if what == 'unread' and m.get('unread'):
                        what, text = 'unchecked', text + ': ' + m['unread']
                    return name, k, what, text
                finally:
                    labs.put(lab)
            res = list(ex.map(one, todo))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    n = {w: sum(1 for r in res if r[2] == w) for w in ('compile', 'refused', 'stale', 'unproven', 'unread', 'unchecked')}
    print('mutation-compile: %d planted fault(s) in C and C++: %d compile, %d refused, %d stale, %d unproven, %d unread, %d not checked'
          % (len(res), n['compile'], n['refused'], n['stale'], n['unproven'], n['unread'], n['unchecked']))
    for name, k, what, text in res:
        if what != 'compile':
            print('mutation-compile: %s %s@%d: %s' % ('NOT CHECKED' if what == 'unchecked' else what.upper(), name, k, text))
    unknown = sorted(set(args) - {c['name'] for c in data['checks']})
    for a in unknown:
        print('mutation-compile: no check is named ' + a)
    if not n['compile']:
        print('mutation-compile: no fault was compiled')
    bad = unknown or n['refused'] + n['stale'] + n['unproven'] + n['unread'] or not n['compile']
    print('mutation-compile: ' + ('FAIL' if bad else 'OK'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
