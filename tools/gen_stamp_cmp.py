#!/usr/bin/env python3
r"""tools/build.py refuses src/data tables that an older generator made (tools/gen_stamp.py). No ROM needed.

    python tools/gen_stamp_cmp.py

Makes a small project of its own in build/_gen_stamp/ -- this tree's build.py, setup.py, gen_stamp.py, shapes.py, five
toy generators and one C file that includes their tables -- and drives the real build.py through every state of the
stamp: what must build is compiled and run (the program prints the tables), what must be refused has to say which table
and which command, and leave the tables and the program as they were.
"""
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
W = os.path.join(ROOT, 'build', '_gen_stamp')
COPY = ('tools/build.py', 'tools/gen_stamp.py', 'tools/setup.py', 'tools/disasm65816.py', 'tools/gen/shapes.py',
        'tools/ctlib/__init__.py', 'tools/ctlib/rom.py')
GEN = '''import sys
N = %d
%s
open('src/data/%s.h', 'w').write('#ifndef %s_H\\n#define %s_H\\nstatic const int %s[%%d] = { %%s };\\n#endif\\n'
                                 %% (N, ', '.join(str(%s) for i in range(N))))
'''
# cur reads a file that a fifth generator, toy_bin, makes
TOYS = {'one': (4, '', 'i + 1'), 'two': (3, 'from toylib import K', 'i * K'),
        'six': (2, 'import toylib; sys.path.insert(0, "tools"); from ctlib import toyk', 'i + toyk.SIX'),
        'cur': (2, 'B = int(open("saves/toy.bin").read())', 'i + B')}
ALL = '1 2 3 4 0 5 10 6 7 9 10'
NEW = '1 2 3 4 5 0 5 10 6 7 9 10'                    # after `one` grows a word
MAKE = 'python tools/gen_stamp.py make'
bad = []


def at(rel):
    return os.path.join(W, *rel.split('/'))


def write(rel, text):
    os.makedirs(os.path.dirname(at(rel)), exist_ok=True)
    with open(at(rel), 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)


def get(rel):
    try:
        with open(at(rel), encoding='utf-8') as f:
            return f.read()
    except OSError:
        return None


def edit(rel, a, b):
    t = get(rel)
    if t.count(a) != 1:
        sys.exit('gen_stamp_cmp: %r is not once in %s' % (a, rel))
    write(rel, t.replace(a, b))


def run(*args, **env):
    e = {k: v for k, v in os.environ.items() if not k.startswith(('CT_BUILD', 'CT_DATAFREE', 'CT_COVERAGE'))}
    p = subprocess.run([sys.executable] + list(args), cwd=W, env=dict(e, **env), capture_output=True, text=True,
                       encoding='utf-8', errors='replace')
    return p.returncode, p.stdout + p.stderr


def tables():
    return {n: get('src/data/' + n) for n in sorted(os.listdir(at('src/data')))} if os.path.isdir(at('src/data')) else {}


def expect(name, ok, detail=''):
    print('genstamp: %-52s %s' % (name, 'ok' if ok else 'WRONG'), flush=True)
    if not ok:
        bad.append(name)
        print(detail[-1500:])


def builds(name, prints, says=(), silent=('STALE TABLES', 'WARNING: src/data'), target='ct', **env):
    rc, out = run('tools/build.py', target, **env)
    exe = at('build/%s.exe' % target)
    got = subprocess.run([exe], capture_output=True, text=True).stdout.strip() if rc == 0 else None
    expect(name, rc == 0 and got == prints and all(s in out for s in says) and not any(s in out for s in silent),
           '%s printed %r, not %r\n%s' % (target, got, prints, out))


def refused(name, named, others):
    """The build stops before the compiler, names `named` and none of `others`, and touches nothing."""
    before, exe = tables(), os.path.getmtime(at('build/ct.exe'))
    rc, out = run('tools/build.py', 'ct')
    expect(name, rc == 2 and '=== BUILD FAILED ===' in out and MAKE in out and 'cmake' not in out
           and all('src/data/%s.h' % n in out for n in named) and not any('src/data/%s.h' % n in out for n in others)
           and tables() == before and os.path.getmtime(at('build/ct.exe')) == exe, 'exit %d\n%s' % (rc, out))


def make(name, made):
    rc, out = run('tools/gen_stamp.py', 'make')
    ran = sorted(n for n in TOYS if ('gen_stamp: %s.h' % n) in out)
    expect(name, rc == 0 and ran == sorted(made), 'exit %d, ran %s\n%s' % (rc, ran, out))


def project():
    shutil.rmtree(W, ignore_errors=True)            # (this check's own folder)
    for rel in COPY:
        os.makedirs(os.path.dirname(at(rel)), exist_ok=True)
        shutil.copyfile(os.path.join(ROOT, *rel.split('/')), at(rel))
    os.makedirs(at('src/data'))
    os.makedirs(at('assets'))
    os.makedirs(at('saves'))
    write('tools/ctlib/toyk.py', 'SIX = 6\n')
    write('tools/gen/toy_bin.py', 'open("saves/toy.bin", "w").write("9")\n')
    write('tools/gen/toylib.py', '# shared by two and six\nK = 5\n')
    for n, (count, imp, value) in TOYS.items():
        write('tools/gen/toy_%s.py' % n, GEN % (count, imp, n, n, n, n, value))
    write('tools/gen/manifest.json', json.dumps({'generators': [
        {'cmd': ['tools/gen/toy_bin.py'], 'out': ['saves/toy.bin'], 'status': 'rom', 'stage': 'assets'}] + [
        {'cmd': ['tools/gen/toy_%s.py' % n], 'out': ['src/data/%s.h' % n], 'status': 'rom'} for n in TOYS]}))
    names = list(TOYS)
    write('src/main.c', '#include <stdio.h>\n#ifdef TABLES\n' + ''.join('#include "data/%s.h"\n' % n for n in names) +
          '#define SHOW(t) for (i = 0; i < (int)(sizeof t / sizeof *t); i++) printf("%d ", t[i])\n'
          'int main(void) { int i; ' + ' '.join('SHOW(%s);' % n for n in names) + ' return 0; }\n'
          '#else\nint main(void) { puts("no tables"); return 0; }\n#endif\n')
    write('CMakeLists.txt', 'cmake_minimum_required(VERSION 3.15)\nproject(toy C)\n'
          'foreach(t ct Belthasar)\n  add_executable(${t} src/main.c)\n'
          '  set_target_properties(${t} PROPERTIES SUFFIX .exe)\n'
          '  if(EXISTS ${CMAKE_SOURCE_DIR}/src/data/one.h AND NOT (CT_DATAFREE AND t STREQUAL "Belthasar"))\n'
          '    target_compile_definitions(${t} PRIVATE TABLES)\n  endif()\nendforeach()\n')


def main():
    project()
    os.rmdir(at('src/data'))
    builds('no src/data: builds as before', 'no tables')
    os.makedirs(at('src/data'))
    run('tools/gen/toy_bin.py')
    for n in TOYS:                                  # the tables once, only for their shapes
        run('tools/gen/toy_%s.py' % n)
    run('tools/gen/shapes.py', 'make')
    for n in TOYS:
        os.remove(at('src/data/%s.h' % n))
    run('tools/gen/shapes.py', 'install')
    builds('shapes only (no ROM): builds as before', '0 0 0 0 0 0 0 0 0 0 0')

    for n in TOYS:
        run('tools/gen/toy_%s.py' % n)
    before = tables()
    builds('tables with no stamp: a warning, and it builds', ALL,
           says=('WARNING: src/data has no stamp', MAKE), silent=('STALE TABLES',))
    expect('... and nothing deleted or changed', tables() == before)
    make('make runs all and stamps them', TOYS)
    builds('the stamp is right: builds, no word', ALL)

    edit('tools/gen/toy_one.py', 'N = 4', '# a comment\n\nN = 4')
    rc, out = run('tools/gen_stamp.py', 'check')
    expect("a generator's comment changes nothing", rc == 0 and '4 tables current' in out, out)
    edit('tools/gen/toy_one.py', 'N = 4', 'N = 5')
    refused('a generator changed: refused, its table named', ['one'], ['two', 'six', 'cur'])
    rc, out = run('tools/build.py', 'Belthasar', CT_DATAFREE='1')
    expect('... but not a data-free Belthasar, which has none', rc == 0, out)
    builds("... nor the oracle that makes them again", ALL, says=('STALE TABLES', 'building all the same'),
           silent=(), CT_BUILD_BOOTSTRAP='1')
    make('make runs that one alone', ['one'])
    builds('... and it builds, with the new table', NEW)

    edit('tools/gen/toylib.py', 'K = 5', 'K = 7')
    refused('a module two generators import: both named', ['two', 'six'], ['one', 'cur'])
    edit('tools/gen/toylib.py', 'K = 7', 'K = 5')
    edit('tools/ctlib/toyk.py', 'SIX = 6', 'SIX = 7')
    refused('a module of a package in tools/: its table named', ['six'], ['one', 'two', 'cur'])
    edit('tools/ctlib/toyk.py', 'SIX = 7', 'SIX = 6')
    edit('tools/gen/toy_bin.py', '"9"', '"8"')
    refused('the generator of a file another reads: that named', ['cur'], ['one', 'two', 'six'])
    make('make runs both, the file first', ['cur'])
    builds('... and it builds, from the new file', '1 2 3 4 5 0 5 10 6 7 8 9')
    edit('tools/gen/toy_bin.py', '"8"', '"9"')
    make('... and back', ['cur'])
    edit('src/data/two.h', '10', '11')
    refused('a table that is not the one stamped: refused', ['two'], ['one', 'six', 'cur'])
    edit('src/data/two.h', '11', '10')
    os.remove(at('src/data/gen_stamp.json'))
    # the shapes are the tree's: `one` had 4 words when they were made and has 5 now
    refused('no stamp, a table unlike its shape: refused', ['one'], ['two', 'six', 'cur'])

    # make killed while `one` is half written: `cur` is ready, `one` is not, and the others were never reached
    half = 'import os\nopen("src/data/one.h", "w").write("#ifndef")\nos.kill(os.getppid(), 9)\nos._exit(1)\n'
    whole = get('tools/gen/toy_one.py')
    write('tools/gen/toy_one.py', half + whole)
    run('tools/gen_stamp.py', 'make')
    write('tools/gen/toy_one.py', whole)
    expect('make killed half way: the table is half written', get('src/data/one.h') == '#ifndef')
    refused('... refused: only the finished one is known', ['one', 'six', 'two'], ['cur'])
    make('... and make runs the rest', ['one', 'six', 'two'])
    builds('... and it builds', NEW)
    write('tools/gen/toy_one.py', half + whole)     # the same with every entry in place
    run('tools/gen_stamp.py', 'make')
    write('tools/gen/toy_one.py', whole)
    refused('killed again, over a stamped table: refused', ['one'], ['two', 'six', 'cur'])
    make('... and make runs that one alone', ['one'])

    edit('tools/gen/toy_two.py', 'import sys', 'import sys\nsys.exit("no ROM")')
    before = get('src/data/two.h')
    rc, out = run('tools/gen_stamp.py', 'make')
    expect('make, a generator fails: said, its table kept', rc == 1 and 'no ROM' in out and '1 generator(s) failed' in out
           and get('src/data/two.h') == before, out)
    refused('... and the build still refuses it', ['two'], ['one', 'six', 'cur'])
    print('genstamp: %s' % ('every state right' if not bad else '%d WRONG' % len(bad)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
