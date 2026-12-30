#!/usr/bin/env python3
r"""Which generator made each table of src/data/: the stamp that keeps a build from compiling an older generator's.

    python tools/gen_stamp.py check       is every src/data/*.h what today's generators make? (exit 1 if not)
    python tools/gen_stamp.py make        make again, from your ROM, the ones that are not, and stamp them

src/data/*.h are made from the ROM by tools/gen/*.py and git does not track them, so a pull that changes a generator
leaves the old tables in place and the engine compiles them: ctEqAyla grew from 100 to 128 words and two trees built with
the old 100 the same day (2026-12-25). tools/build.py asks verdict() before it compiles anything.

The stamp is src/data/gen_stamp.json (ignored by git, like the tables; a mutation lab copies it with them). For each
table it holds two hashes:

    generator   its entry of tools/gen/manifest*.json (command, recipes) and the generator's script with every module of
                tools/gen/, assets/ and tools/ it imports, directly or not, and the same for a generator whose file it
                reads (makers()); by tools/gen/data_revision.py's rule, empty lines and whole-line `#` comments do not
                count. A generator's edit makes its own tables old, a shared module's edit the tables of all it serves.
    file        the table itself (line endings aside), so a table copied over by hand is not taken for the stamped one.

tools/setup.py and `make` write a table's entry after its generator ended well, with the hash the generator had when it
started: a run cut short leaves an entry that does not match the table, or none, and the build refuses either. As with the data's revision, the oracle's source
and the recipes' own scripts are not in the hash.

verdict() answers one of:

    none        no src/data, or only shapes in it (tools/gen/shapes.py: a build without the ROM) -- nothing to ask
    current     every table carries its generator's stamp
    unstamped   a folder from before the stamp whose tables declare what tools/gen/shapes/ does: nothing says they are
                old and nothing says they are not -- the build warns and goes on
    stale       a table of another generator, one that is not the file stamped, one with no entry, one missing; or, with
                no stamp at all, a table that declares something else than its shape
"""
import ast
import functools
import hashlib
import json
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(ROOT, 'src', 'data')
STAMP = os.path.join(DATA, 'gen_stamp.json')
SHAPE_MARK = b'/* SHAPE of a generated file'
MODULE_DIRS = ('tools/gen', 'assets', 'tools')
MAKE = 'python tools/gen_stamp.py make'
BOOTSTRAP = 'CT_BUILD_BOOTSTRAP'      # set by the setup and `make`: the oracle that runs the generators is built first


def rooted(rel):
    return os.path.join(ROOT, *rel.split('/'))


def read(rel):
    """The file's bytes with LF line endings, or None."""
    try:
        with open(rooted(rel), 'rb') as f:
            return f.read().replace(b'\r\n', b'\n')
    except OSError:
        return None


@functools.lru_cache(None)
def generators():
    """Every entry of tools/gen/manifest*.json."""
    out, d = [], rooted('tools/gen')
    for n in sorted(os.listdir(d)):
        if n.startswith('manifest') and n.endswith('.json'):
            with open(os.path.join(d, n), encoding='utf-8') as f:
                out += json.load(f)['generators']
    return out


def tables():
    """{'src/data/x.h': its manifest entry}, for every table the manifests say a generator makes."""
    return {o: g for g in generators() for o in g['out'] if o.startswith('src/data/')}


@functools.lru_cache(None)
def parsed(rel):
    return ast.parse(read(rel) or b'', rel)


@functools.lru_cache(None)
def sources(script):
    """The generator's script and every module of MODULE_DIRS it imports, directly or not."""
    seen, todo = set(), [script]
    while todo:
        rel = todo.pop()
        if rel in seen:
            continue
        seen.add(rel)
        for node in ast.walk(parsed(rel)):
            names, dirs = [], MODULE_DIRS
            if isinstance(node, ast.Import):
                names = [a.name for a in node.names]
            elif isinstance(node, ast.ImportFrom):          # `from pkg import mod` may name a module of the package
                base = node.module + '.' if node.module else ''
                names = [base[:-1]] * bool(base) + [base + a.name for a in node.names]
                if node.level:
                    dirs = [os.path.dirname(rel)]
            for name in names:
                parts = name.split('.')
                for d in dirs:
                    for k in range(1, len(parts) + 1):
                        p = '/'.join([d] + parts[:k])
                        todo += [q for q in (p + '.py', p + '/__init__.py') if os.path.isfile(rooted(q))]
    return tuple(sorted(seen))


def makers(g):
    """The other generators whose output this one reads: a file of the manifests that its script names in a string
    (ow_gullmap reads saves/ow_gulls.spr, dlg_cursor saves/ct_window.bin)."""
    said = [n.value.replace('\\', '/') for n in ast.walk(parsed(g['cmd'][0]))
            if isinstance(n, ast.Constant) and isinstance(n.value, str)]
    return [m for m in generators() if m['cmd'][0] != g['cmd'][0] and
            any(('/' + s).endswith('/' + os.path.basename(o)) for o in m['out'] for s in said)]


def generator_hash(g):
    """Of all that decides the table: the generator, what it imports, and the generators whose files it reads."""
    h, todo, seen = hashlib.sha1(), [g], []
    while todo:
        g = todo.pop(0)
        if g in seen:
            continue
        seen.append(g)
        todo += makers(g)
        h.update(json.dumps([g['cmd'], g.get('recipes', []), bool(g.get('stdout'))]).encode())
        for rel in sources(g['cmd'][0]):
            h.update(b'\0' + rel.encode() + b'\0')
            for line in (read(rel) or b'').split(b'\n'):
                line = line.rstrip()
                if line and not line.lstrip().startswith(b'#'):
                    h.update(line + b'\n')
    return h.hexdigest()


def load():
    """The stamp's entries, or None when there is none (or it cannot be read)."""
    try:
        with open(STAMP, encoding='utf-8') as f:
            t = json.load(f)['tables']
        return t if isinstance(t, dict) else None
    except (OSError, ValueError, KeyError, TypeError):
        return None


def stamp(outs, generator):
    """Record that the generator with this generator_hash() (asked before it ran) has made these tables, now whole in
    their place (a shape is not one)."""
    made, have = tables(), load() or {}
    for o in outs:
        data = read(o) if o in made else None
        if data is not None and not data.startswith(SHAPE_MARK):
            have[o] = {'generator': generator, 'file': hashlib.sha1(data).hexdigest()}
    if have:
        with open(STAMP + '.tmp', 'w', encoding='utf-8', newline='\n') as f:
            json.dump({'tables': have}, f, indent=1, sort_keys=True)
        os.replace(STAMP + '.tmp', STAMP)


def unlike_shape(rels):
    """The tables that do not declare what their tracked shape does: older (or newer) than the tree, stamp or not."""
    sys.path.insert(0, rooted('tools/gen'))
    import shapes
    out = []
    for rel in rels:
        want = read(os.path.relpath(shapes.shape_path(rooted(rel)), ROOT).replace(os.sep, '/'))
        if want is not None and want.decode('utf-8') != shapes.shape_of(rooted(rel)):
            out.append(rel)
    return out


def verdict():
    """(state, [(table, why)]) -- the states are in the module's text."""
    made = tables()
    data = {o: read(o) for o in made}
    real = [o for o in sorted(made) if data[o] is not None and not data[o].startswith(SHAPE_MARK)]
    if not real:
        return 'none', []
    have = load()
    if have is None:
        old = unlike_shape(real)
        return ('stale', [(o, 'it does not declare what tools/gen/shapes/ does') for o in old]) if old \
            else ('unstamped', [(o, 'no stamp') for o in real])
    bad = [(o, 'missing') for o in sorted(made) if data[o] is None]
    hashes = {}                                     # one generator may make several tables
    for o in real:
        key = ' '.join(made[o]['cmd'])
        hashes.setdefault(key, generator_hash(made[o]))
        e = have.get(o)
        if not isinstance(e, dict):
            bad.append((o, 'no entry in the stamp'))
        elif e.get('generator') != hashes[key]:
            bad.append((o, '%s, or a file it is made with, changed since' % made[o]['cmd'][0]))
        elif e.get('file') != hashlib.sha1(data[o]).hexdigest():
            bad.append((o, 'not the file that was stamped'))
    return ('stale', bad) if bad else ('current', [])


def lines(bad, most=8):
    return ['    %s: %s' % b for b in bad[:most]] + (['    ... and %d more' % (len(bad) - most)] if len(bad) > most else [])


def make():
    """Run again the generators whose tables are not today's; a generator that fails leaves its tables as they were."""
    state, bad = verdict()
    if state in ('none', 'current'):
        print('gen_stamp: ' + ('no table here: python tools/setup.py --rom <file> makes them' if state == 'none'
                               else 'every table is current'))
        return 1 if state == 'none' else 0
    sys.path.insert(0, rooted('tools'))
    import setup
    made, gens, failed = tables(), [], 0
    # (with no stamp, verdict() names only the tables it can tell are old: none of the others is known to be today's)
    for o in [o for o, _ in bad] if load() is not None else sorted(made):
        if made[o] not in gens:
            gens.append(made[o])
    order = []                                      # a generator whose file another reads runs before it
    for g in [q for p in gens for q in makers(p) + [p]]:
        if g not in order:
            order.append(g)
    gens = order
    if any(g.get('status') != 'rom' for g in gens) and not os.path.isfile(rooted('build/ct.exe')):
        print('gen_stamp: building the oracle the generators run (build/ct.exe)', flush=True)
        if subprocess.run([sys.executable, rooted('tools/build.py'), 'ct'], cwd=ROOT,
                          env=dict(os.environ, **{BOOTSTRAP: '1'})).returncode:
            return 1
    for g in gens:
        before = {}
        for o in g['out']:
            if os.path.isfile(rooted(o)):
                with open(rooted(o), 'rb') as f:
                    before[o] = f.read()
        was = generator_hash(g)
        ok, msg = setup.run_generator(g)
        if ok:
            stamp(g['out'], was)
        else:
            failed += 1
            for o, b in before.items():
                with open(rooted(o), 'wb') as f:
                    f.write(b)
        print('gen_stamp: %-40s %s' % (', '.join(os.path.basename(o) for o in g['out'])[:40], msg), flush=True)
    if failed:
        print('gen_stamp: %d generator(s) failed; their tables are as they were. The whole setup: '
              'python tools/setup.py --rom <file>' % failed)
        return 1
    if os.path.isfile(rooted('ct_tables.dat')):     # the same tables, for a data-free Belthasar in this tree
        if subprocess.run([sys.executable, 'tools/gen/pack_tables.py', 'pack'], cwd=ROOT).returncode:
            return 1
    state, bad = verdict()
    print('gen_stamp: ' + ('every table is current' if state == 'current' else 'still %s:' % state))
    print('\n'.join(lines(bad)), end='\n' if bad else '')
    return 0 if state == 'current' else 1


def main():
    cmd = sys.argv[1] if len(sys.argv) == 2 else ''
    if cmd == 'make':
        return make()
    if cmd != 'check':
        print(__doc__)
        return 2
    state, bad = verdict()
    if state == 'stale':
        print('gen_stamp: STALE: %d table(s) are not what today\'s generators make -- %s' % (len(bad), MAKE))
    elif state == 'unstamped':
        print('gen_stamp: %d table(s) with no stamp to say which generators made them -- %s' % (len(bad), MAKE))
    else:
        print('gen_stamp: ' + ('no table here' if state == 'none' else '%d tables current' % len(tables())))
    print('\n'.join(lines(bad if state == 'stale' else [])), end='\n' if state == 'stale' else '')
    return 0 if state in ('none', 'current') else 1


if __name__ == '__main__':
    sys.exit(main())
