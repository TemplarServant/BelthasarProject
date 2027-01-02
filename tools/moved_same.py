#!/usr/bin/env python3
"""moved_same.py -- prove that functions moved between files are the functions they were.

    python tools/moved_same.py [<base ref, default origin/main>] [--jobs N] [--show <function>]

tools/obj_identity.py compares file with file, so a function that changes file is a difference there. This compares function with
function, wherever each stands: every C file under src/ whose object can differ is compiled from the base's tree and from the
working tree, without optimisation (a function is then its own source and nothing of its neighbours'), and each function's
assembly is compared by the function's name, its constants written out in place of their labels. It prints the functions that
differ, that are gone and that are new, then

    moved-same: <n> function(s) in <f> file(s) against <base>: <s> the same (<m> in another file), <d> differ, <g> gone, <a> new

and exits 1 when one differs or is gone. Data (a table, a global's first value) is compared the same way. gcc or clang from PATH.
"""
import difflib, os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

import src_tree
from obj_identity import DEFS, ROOT, sdl_flags

LABEL = re.compile(r'^([A-Za-z_.$][\w.$]*):')
NUMBERED = re.compile(r'\b([A-Za-z_]\w*)\.\d+\b')          # a static inside a function: its number is its place in the file


def pieces(asm):
    """{name: its assembly} of the functions and the data of one file"""
    const, out, name, body, lab = {}, {}, None, [], None
    for line in asm.splitlines():
        m = LABEL.match(line)
        if m and m[1].startswith('.LC'):
            lab, name = m[1], None; const[lab] = []; continue
        if m and not m[1].startswith('.L'):
            name, lab, body = NUMBERED.sub(r'\1', m[1]), None, []
            out.setdefault(name, []).append(body); continue
        s = line.strip()
        if re.match(r'\.(section|text|data|bss|globl|type|size|ident|file|align|p2align|weak|local|comm|lcomm)\b', s):
            if s.startswith(('.section', '.text', '.data', '.bss')): lab = None
            continue
        if lab: const[lab].append(s)
        elif name: body.append(line.strip())
    def done(b):
        t, seen = '\n'.join(b), {}
        t = re.sub(r'\.LC\d+', lambda m: '<' + ' '.join(const.get(m[0], ['?'])) + '>', t)
        t = re.sub(r'\.L[A-Z]*\d+', lambda m: seen.setdefault(m[0], '.L%d' % len(seen)), t)
        return NUMBERED.sub(r'\1', t)
    return {k: sorted(done(b) for b in v) for k, v in out.items()}


def assembly(cc, flags, tree, rel):
    r = subprocess.run([cc, '-std=c11', '-O0', '-w', '-S', '-fno-pic', '-fno-asynchronous-unwind-tables', '-fcf-protection=none', rel, '-o', '-']
                       + src_tree.include_flags(tree) + DEFS + flags, cwd=tree, capture_output=True, text=True, errors='replace')
    return pieces(r.stdout) if r.returncode == 0 else None


def main():
    a = sys.argv[1:]; jobs = os.cpu_count() or 4; show = None
    if '--jobs' in a: i = a.index('--jobs'); jobs = int(a[i + 1]); del a[i:i + 2]
    if '--show' in a: i = a.index('--show'); show = a[i + 1]; del a[i:i + 2]
    base = a[0] if a else 'origin/main'
    cc = os.environ.get('CC') or shutil.which('gcc') or shutil.which('clang')
    if not cc: sys.exit('moved-same: no C compiler on PATH (set CC)')
    git = lambda *x: subprocess.run(['git'] + list(x), cwd=ROOT, capture_output=True, text=True).stdout
    skip = src_tree.GENERATED + ('tables',)
    take = lambda l: sorted(f for f in l if f.endswith('.c') and f.startswith('src/') and f.split('/')[1] not in skip)
    changed = [l.split('\t') for l in git('diff', '--name-status', '--no-renames', base, '--', 'src', 'snes', 'vorbis').splitlines()]
    header = any(p[-1].endswith('.h') for p in changed)
    olds = take(git('ls-tree', '-r', '--name-only', base, 'src').split()) if header else take(p[1] for p in changed if p[0] != 'A')
    news = take(git('ls-files', 'src').split()) if header else take(p[1] for p in changed if p[0] != 'D')
    news = [f for f in news if os.path.exists(os.path.join(ROOT, f))]
    flags = sdl_flags(); tmp = tempfile.mkdtemp(prefix='moved_')
    try:
        ar = subprocess.run(['git', 'archive', base, 'src', 'snes'] + (['vorbis'] if git('ls-tree', base, 'vorbis') else []), cwd=ROOT, capture_output=True)
        if ar.returncode: sys.exit('moved-same: git archive %s failed' % base)
        subprocess.run(['tar', '-x', '-C', tmp], input=ar.stdout, check=True)
        with ThreadPoolExecutor(max_workers=jobs) as ex:
            A = dict(zip(olds, ex.map(lambda f: assembly(cc, flags, tmp, f), olds)))
            B = dict(zip(news, ex.map(lambda f: assembly(cc, flags, ROOT, f), news)))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    bad = [f for f in set(A) | set(B) if A.get(f, {}) is None or B.get(f, {}) is None]
    for f in sorted(bad): print('  not compiled: %s' % f)
    def table(T):
        t = {}
        for f, p in T.items():
            if f in bad or not p: continue
            for k, v in p.items():
                for body in v: t.setdefault(k, []).append((body, f))
        return t
    a, b = table(A), table(B); same = moved = 0; differ, gone, new = [], [], []
    for k in sorted(set(a) | set(b)):
        x, y = list(a.get(k, [])), list(b.get(k, []))
        for p in list(x):                                       # the same text, in the same file first
            q = p if p in y else next((q for q in y if q[0] == p[0]), None)
            if q: same += 1; moved += q[1] != p[1]; x.remove(p); y.remove(q)
        while x and y: differ.append((k, x.pop(0), y.pop(0)))
        gone += [(k, p[1]) for p in x]; new += [(k, p[1]) for p in y]
    for k, p, q in differ:
        print('  DIFFERS %s: %s%s' % (k, p[1], '' if p[1] == q[1] else ' -> ' + q[1]))
        if show == k: print('\n'.join(difflib.unified_diff(p[0].splitlines(), q[0].splitlines(), lineterm='', n=2)))
    for k, f in gone: print('  GONE %s: %s' % (k, f))
    for k, f in new: print('  new %s: %s' % (k, f))
    print('moved-same: %d function(s) in %d file(s) against %s: %d the same (%d in another file), %d differ, %d gone, %d new'
          % (same + len(differ) + len(gone), len(olds), base, same, moved, len(differ), len(gone), len(new)))
    return 1 if differ or gone else 0


if __name__ == '__main__':
    sys.exit(main())
