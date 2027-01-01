#!/usr/bin/env python3
"""src_tree.py -- the port's sources, whatever folder of src/ they lie in: the one place the tools ask.

    python tools/src_tree.py flags [<tree>]          the compiler's -I flags for the tree's folders
    python tools/src_tree.py having <text> [<tree>]  the .c files with this text in them, one a line

Included by their path (`sound/driver.h`), so no folder to search: src/data and src/xlat (made by the build), src/tables,
src/sound, src/art. Any other folder with a header in it is searched, src/ and snes/ first.
"""
import functools
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GENERATED = ('data', 'xlat')
BY_PATH = GENERATED + ('tables', 'sound', 'art')


def files(tree=ROOT, exts=('.c', '.h'), skip=GENERATED):
    """The sources under src/, as `src/<folders>/<file>`, sorted; `skip` are folders directly under src/ left out."""
    top, out = os.path.join(tree, 'src'), []
    for d, dirs, names in os.walk(top):
        if d == top:
            dirs[:] = [x for x in dirs if x not in skip]
        out += [os.path.relpath(os.path.join(d, n), tree).replace(os.sep, '/') for n in names if n.endswith(tuple(exts))]
    return sorted(out)


def find(name, tree=ROOT):
    """The one file of src/ called `name` (`move.c`), as a path from the tree's root; an error if there is none or two."""
    hit = [f for f in files(tree, (os.path.splitext(name)[1],)) if f.endswith('/' + name)]
    if len(hit) != 1:
        raise SystemExit('src_tree: %d files of src/ are called %s: %s' % (len(hit), name, ', '.join(hit)))
    return hit[0]


@functools.lru_cache(None)
def _op_numbers(tree):
    """{name: '0xNN'} of the script instructions named in the *_ops.h headers (field_ops.h, anim_ops.h, fx_ops.h, ai_ops.h)."""
    return {n: v for f in files(tree, ('.h',)) if f.endswith('_ops.h')
            for n, v in re.findall(r'(?m)^  (\w+) = (0x[0-9A-F]{2}),', open(os.path.join(tree, f), encoding='utf-8').read())}


def numbered(text, tree=ROOT):
    """C text with each instruction's name given back as its number, for a tool that counts a switch's cases."""
    num = _op_numbers(tree)
    return re.sub(r'\b(?:FOP|ASC|FXOP|AI[CETL])_\w+', lambda m: num.get(m.group(), m.group()), text)


def include_dirs(tree=ROOT):
    dirs = {os.path.dirname(f) for f in files(tree, ('.h',), BY_PATH)} - {'src'}
    return ['src', 'snes'] + sorted(d for d in dirs if d.split('/')[1] not in BY_PATH)


def include_flags(tree=ROOT):
    return ['-I' + d for d in include_dirs(tree)]


if __name__ == '__main__':
    a = sys.argv[1:]
    if a[:1] == ['flags']:
        print(' '.join(include_flags(a[1] if len(a) > 1 else ROOT)))
    elif a[:1] == ['having'] and len(a) > 1:
        tree = a[2] if len(a) > 2 else ROOT
        for f in files(tree, ('.c',)):
            if a[1] in open(os.path.join(tree, f), encoding='utf-8', errors='replace').read():
                print(f)
    else:
        sys.exit(__doc__)
