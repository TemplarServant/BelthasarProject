#!/usr/bin/env python3
"""header_check.py -- every header under src/ compiles by itself: it includes what it uses.

    python tools/header_check.py

A header that leans on what its user included before it breaks as soon as that user drops an include, or its folder changes.
Prints `header-check: <n> headers, <k> that need another one first` and exits 1 when k > 0. Needs gcc or clang and SDL2's headers
(on Windows: run it inside WSL). Left out: generated data, and src/art/'s pixels, which are a part of scene_art.c.
"""
import os, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

import obj_identity
import src_tree

OUT = src_tree.GENERATED + ('tables', 'art')


def main():
    cc = os.environ.get('CC') or shutil.which('gcc') or shutil.which('clang')
    if not cc:
        sys.exit('header-check: no C compiler on PATH (set CC)')
    flags = [cc, '-std=gnu11', '-w', '-fsyntax-only'] + src_tree.include_flags(src_tree.ROOT) + obj_identity.sdl_flags() + ['-x', 'c', '-']
    hs = sorted(os.path.relpath(os.path.join(d, n), src_tree.ROOT).replace(os.sep, '/')
                for d, _, ns in os.walk(os.path.join(src_tree.ROOT, 'src')) for n in ns if n.endswith('.h'))
    hs = [h for h in hs if h.split('/')[1] not in OUT]

    def one(h):
        r = subprocess.run(flags, input='#include "%s"\n' % h, cwd=src_tree.ROOT, capture_output=True, text=True)
        return next((l for l in r.stderr.splitlines() if 'error:' in l), 'failed') if r.returncode else None
    with ThreadPoolExecutor(os.cpu_count() or 4) as ex:
        bad = [(h, e) for h, e in zip(hs, ex.map(one, hs)) if e]
    print('header-check: %d headers, %d that need another one first' % (len(hs), len(bad)))
    for h, e in bad:
        print('  %s: %s' % (h, e))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
