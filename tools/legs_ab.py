#!/usr/bin/env python3
"""legs_ab.py -- port against port over the whole game: do two builds play the same frames?

    python tools/legs_ab.py <A.exe> <B.exe> [<leg> ...] [-j N] [--painted]
    python tools/legs_ab.py <A.exe> <B.exe> --few

Each leg of the route (tools/playthrough/route.txt: New Game to "The End", and its side branches) is played by both builds
from the leg's own start with its pad, and every frame's 128 KB of WRAM, VRAM, CGRAM, sound so far and picture shown are
compared by their hashes (CT_STATEHASH). Nothing is asked of the cartridge. It is the gate of a change that must not change
the game: when A is a build the route was graded on, equal frames here say of B what the route said of A. It does not say
that A is right.

--few: a dozen legs that reach different parts of the game (the title, a house, the world, fights, menus, a shop, a save, a
stage, the ending), for while one works. --painted: every frame is painted; without it only those near a leg's end are, which
leaves WRAM the same (playthrough.py port_timeline) and takes a third of the time. A's frames are kept under
build/_legs_ab, by the program's bytes: the second run against the same A plays B alone.

Prints a line a leg that differs, with its first frame and what differs there, then
`legs-ab: <n> legs, <f> frames: <s> the same, <d> differ, <u> not played`; exit 0 when every leg is the same.
"""
import argparse
import hashlib
import os
import shutil
import sys
import time
import zlib
from concurrent.futures import ProcessPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEPT = os.path.join(ROOT, 'build', '_legs_ab')
WHAT = ('WRAM', 'VRAM or CGRAM', 'sound', 'picture')


def sha(path):
    h = hashlib.sha1()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def play(job):
    """One leg by one build: its hash lines, or why there are none."""
    exe, tag, name, painted, keep = job
    import playthrough as pt
    legs = pt.route()
    i = next(k for k, l in enumerate(legs) if l['name'] == name)
    start, pad, first = pt.start_of(legs, i), legs[i]['pad'], pt.last_key(legs, i)
    if start != 'boot' and not os.path.exists(start):
        return name, None, 'its start state is not here'
    key = hashlib.sha1(repr((tag, sha(start) if start != 'boot' else 'boot', pad, first, painted)).encode()).hexdigest()
    kept = os.path.join(KEPT, key[:2], key)
    if keep and os.path.exists(kept):
        return name, zlib.decompress(open(kept, 'rb').read()).decode().splitlines(), ''
    tmp = os.path.join(KEPT, 'run', '%s_%d' % (key[:12], os.getpid()))
    os.makedirs(tmp, exist_ok=True)
    try:
        pt.FIELD, pt.TMP = os.path.abspath(exe), tmp
        os.environ['PATH'] = os.path.join(ROOT, 'build') + os.pathsep + os.environ['PATH']   # (SDL2.dll, for a program kept elsewhere)
        os.environ['CT_STATEHASH'] = out = os.path.join(tmp, 'hash.txt')
        pt.port_timeline(start, pad, first, near=not painted)
        if pt.PORT_EXIT or not os.path.exists(out):
            return name, None, 'the program ended with %s' % pt.PORT_EXIT
        with open(out) as f:
            text = f.read()
        if keep:
            os.makedirs(os.path.dirname(kept), exist_ok=True)
            with open(kept + '.%d' % os.getpid(), 'wb') as f:
                f.write(zlib.compress(text.encode()))
            os.replace(kept + '.%d' % os.getpid(), kept)
        return name, text.splitlines(), ''
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def first_difference(a, b):
    for x, y in zip(a, b):
        if x != y:
            p, q = x.split(), y.split()
            return p[0] + ': ' + ', '.join(w for w, u, v in zip(WHAT, p[1:], q[1:]) if u != v) if p[0] == q[0] else '%s against %s' % (p[0], q[0])
    return None if len(a) == len(b) else '%d frames against %d' % (len(a), len(b))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('a'); ap.add_argument('b'); ap.add_argument('legs', nargs='*')
    ap.add_argument('--few', action='store_true'); ap.add_argument('--painted', action='store_true')
    ap.add_argument('-j', type=int, default=max(2, min(16, (os.cpu_count() or 4) - 4)))
    o = ap.parse_args()
    import playthrough as pt
    legs = {l['name']: l for l in pt.route() if not l['oracle_only']}
    few = [n for n in legs if n.split('_')[0] in FEW]
    names = few if o.few else o.legs or list(legs)
    odd = [n for n in names if n not in legs]
    if odd:
        sys.exit('legs-ab: no such leg: ' + ', '.join(odd))
    began = time.time()
    data = '%d %d' % (os.path.getsize(os.path.join(ROOT, 'ct_assets.dat')), int(os.path.getmtime(os.path.join(ROOT, 'ct_assets.dat'))))
    jobs = [(e, sha(e) + data, n, o.painted, k) for n in sorted(names, key=lambda n: -sum(c for _, c in legs[n]['pad']))
            for e, k in ((o.a, True), (o.b, False))]
    with ProcessPoolExecutor(o.j) as ex:
        res = list(ex.map(play, jobs))
    got = {n: (a, b) for a, b in zip(res[::2], res[1::2]) for n in [a[0]]}
    same = differ = unplayed = frames = 0
    for n in names:
        (_, a, wa), (_, b, wb) = got[n]
        if a is None or b is None:
            unplayed += 1
            print('legs-ab: %s NOT PLAYED: %s' % (n, 'A: ' + wa if a is None else 'B: ' + wb))
            continue
        d = first_difference(a, b) if a else 'no frame'
        frames += len(a)
        same += d is None; differ += d is not None
        if d:
            print('legs-ab: %s DIFFERS from %s' % (n, d))
    print('legs-ab: %d legs, %d frames: %d the same, %d differ, %d not played' % (len(names), frames, same, differ, unplayed))
    print('legs-ab: %.0f s' % (time.time() - began), file=sys.stderr)
    sys.exit(0 if same == len(names) and names else 1)


FEW = ('00', '04', '20', '30', '45', '60', '71', '90', '105', '120', '137ab', '150', '160')

if __name__ == '__main__':
    main()
