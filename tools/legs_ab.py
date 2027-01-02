#!/usr/bin/env python3
"""legs_ab.py -- port against port over the whole game: do two builds play the same frames?

    python tools/legs_ab.py <A.exe> <B.exe> [<leg> ...] [-j N] [--painted] [--lengths] [--skip <bytes>] [--where [<frame>]]
    python tools/legs_ab.py <A.exe> <B.exe> --few
    python tools/legs_ab.py --self-test <exe>

Each leg of the route (tools/playthrough/route.txt: New Game to "The End", and its side branches) is played by both builds
from the leg's own start with its pad, and every frame's 128 KB of WRAM, VRAM, CGRAM, sound so far and picture shown are
compared by their hashes (CT_STATEHASH). Nothing is asked of the cartridge. It is the gate of a change that must not change
the game: when A is a build the route was graded on, equal frames here say of B what the route said of A. It does not say
that A is right.

--few: a dozen legs that reach different parts of the game (the title, a house, the world, fights, menus, a shop, a save, a
stage, the ending), for while one works. --painted: every frame is painted; without it only those near a leg's end are, which
leaves WRAM the same (playthrough.py port_timeline) and takes a third of the time. A's frames are kept under
build/_legs_ab, by the program's bytes: the second run against the same A plays B alone.

--lengths: B keeps each load black for the frames A did (A writes the list, B plays it back: src/core/load_lengths.c), for a
change that is meant to move those lengths and nothing else. Both programs must know the switches.

--skip: WRAM bytes left out of the comparison, for a change that is meant to move them: `1180-11FF,1C00-1C7F/2,10580-10BFF`
(hex, $7F at 10000; /2 = every second byte). Both programs must know the switch (CT_STATEHASH_SKIP, from 2027-01-02 on). The
list is printed with the result: a list too wide hides a fault. --where: for each leg that differs, the bytes of WRAM that do
at its first such frame, with their names, the skipped ones marked; with a frame, every leg's at that frame, differing or not.

--self-test: the program's --skip and --where against this tool's reading of a list, on a minute of power-on.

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


def pair(jobs):
    """One leg by both builds, A first: B may need A's list."""
    return [play(j) for j in jobs]


def play(job):
    """One leg by one build: its hash lines, or why there are none; with `frame`, that frame's 128 KB instead. `loads`: '', or 'log:<A's
    program>' to write the leg's list of loads, 'play:<A's program>' to play it."""
    exe, tag, name, painted, keep, skip, frame, loads, *short = job     # short: only so many frames of the pad
    import playthrough as pt
    legs = pt.route()
    i = next(k for k, l in enumerate(legs) if l['name'] == name)
    start, pad, first = pt.start_of(legs, i), legs[i]['pad'], pt.last_key(legs, i)
    if short:
        pad = [(0, short[0])]
    if start != 'boot' and not os.path.exists(start):
        return name, None, 'its start state is not here'
    key = hashlib.sha1(repr((tag, sha(start) if start != 'boot' else 'boot', pad, first, painted) + ((skip,) if skip else ())).encode()).hexdigest()
    kept = os.path.join(KEPT, key[:2], key)
    how, _, whose = loads.partition(':')
    lengths = os.path.join(KEPT, 'loads', whose[:16], name + '.list') if loads else ''
    if keep and not frame and os.path.exists(kept) and (how != 'log' or os.path.exists(lengths)):
        return name, zlib.decompress(open(kept, 'rb').read()).decode().splitlines(), ''
    tmp = os.path.join(KEPT, 'run', '%s_%d' % (key[:12], os.getpid()))
    os.makedirs(tmp, exist_ok=True)
    try:
        pt.FIELD, pt.TMP = os.path.abspath(exe), tmp
        os.environ['PATH'] = os.path.join(ROOT, 'build') + os.pathsep + os.environ['PATH']   # (SDL2.dll, for a program kept elsewhere)
        os.environ['CT_STATEHASH'] = out = os.path.join(tmp, 'hash.txt')
        os.environ['CT_STATEHASH_SKIP'], image = skip, os.path.join(tmp, 'wram.bin')
        os.environ['CT_STATEHASH_IMAGE'] = '%s,%s' % (frame, image) if frame else ''
        os.environ['CT_LOADLEN_LOG'], os.environ['CT_LOADLEN_PLAY'] = lengths if how == 'log' else '', lengths if how == 'play' else ''
        if how == 'log':
            os.makedirs(os.path.dirname(lengths), exist_ok=True)
        pt.port_timeline(start, pad, first, near=not painted)
        if pt.PORT_EXIT or not os.path.exists(out):
            return name, None, ' '.join(['the program ended with %s' % pt.PORT_EXIT] + (pt.PORT_STDERR or '').splitlines()[-1:])
        if frame:
            return (name, open(image, 'rb').read(), '') if os.path.exists(image) else (name, None, 'it shows no frame %s, or is older than --where' % frame)
        with open(out) as f:
            text = f.read()
        if text.startswith('skip ') != bool(skip):
            return name, None, 'the program does not know --skip'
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


def wram_names():
    """{flat address: its names} from the enums of the headers that name WRAM."""
    import re
    import src_tree
    out = {}
    for f in src_tree.files(ROOT, ('.h',)):
        if f.endswith('_ram.h') or f.endswith('/field_vm.h'):
            for n, v in re.findall(r'(?m)^\s*([A-Z]\w+)\s*=\s*(0x[0-9A-Fa-f]+)\s*,', open(os.path.join(ROOT, f), encoding='utf-8').read()):
                out.setdefault(int(v, 16) + (0x10000 if n.startswith('B7_') else 0), []).append(n)
    return out


def skipped(text):
    """The flat addresses of a --skip list."""
    out = set()
    for part in filter(None, text.split(',')):
        span, _, step = part.partition('/')
        a, _, b = span.partition('-')
        a, b = (int(x, 16) - (0x7E0000 if int(x, 16) >= 0x7E0000 else 0) for x in (a, b or a))
        out.update(range(a, b + 1, int(step or '1', 16)))
    return out


def print_bytes(name, frame, a, b, skip, known, most=40):
    """The bytes that differ between two images of one frame, each with the names at or just below it: a header's nearest, since each mode
    names the same bytes for itself."""
    at = [k for k in range(len(a)) if a[k] != b[k]]
    hid = skipped(skip)
    print('legs-ab: %s f%s: %d byte(s) of WRAM differ%s' % (name, frame, len(at), ', %d of them skipped' % len(hid & set(at)) if hid else ''))
    for k in sorted(at, key=lambda k: (k in hid, k))[:most]:
        near = {}
        for j in range(k, max(-1, k - 0x80), -1):
            for n in known.get(j, ()):
                near.setdefault(n.split('_')[0], n + (' + %X' % (k - j) if k != j else ''))
        who = ' / '.join(near.values())
        print('  $%s:%04X  %02X -> %02X  %s%s' % ('7F' if k >> 16 else '7E', k & 0xFFFF, a[k], b[k], who, '  (skipped)' if k in hid else ''))
    if len(at) > most:
        print('  ... and %d more' % (len(at) - most))


def self_test(exe):
    """A list hides its own bytes, all of them and no other: the program's hash and image against this tool's reading."""
    import playthrough as pt
    legs = pt.route()
    first = next(l['name'] for i, l in enumerate(legs) if pt.start_of(legs, i) == 'boot')
    lists = ('', '0-1FFFF', '1180-11FF,7E1C00-7E1C7F/2,7F0580-7F0BFF', '7E1180,1180-1180')
    run = lambda skip, frame=None: play((exe, '', first, False, False, skip, frame, '', 60))[1:]
    bad, got = [], {}
    for s in lists:
        got[s], why = run(s)
        if got[s] is None:
            sys.exit('legs-ab: self-test: not played with "%s": %s' % (s, why))
        if s and got[s][0] != 'skip %d' % len(skipped(s)):
            bad.append('"%s": the program says %s, the tool %d bytes' % (s, got[s][0], len(skipped(s))))
    wram = lambda s: [x.split()[1] for x in got[s] if x[0] == 'f']
    rest = lambda s: [x.split()[2:] for x in got[s] if x[0] == 'f']
    if len(wram('')) < 60 or len(set(wram(''))) < 2:
        bad.append('the memory of power-on does not move: nothing is tested')
    if len(set(wram('0-1FFFF'))) != 1:
        bad.append('all 128 KB skipped, and the hash still moves')
    if wram(lists[2]) == wram(''):
        bad.append('a list of %d bytes leaves the hash as it was' % len(skipped(lists[2])))
    if any(rest(s) != rest('') for s in lists):
        bad.append('a list moves the video memory, the sound or the picture')
    img, why = run('', '50')
    if img is None or len(img) != 0x20000 or not any(img):
        bad.append('no image of frame 50: %s' % why)
    for b in bad:
        print('legs-ab: self-test: ' + b)
    print('legs-ab: self-test %s: %d lists, %d frames' % ('FAIL' if bad else 'OK', len(lists), len(wram(''))))
    return 1 if bad else 0


def main():
    if sys.argv[1:2] == ['--self-test'] and len(sys.argv) == 3:
        sys.exit(self_test(sys.argv[2]))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('a'); ap.add_argument('b'); ap.add_argument('legs', nargs='*')
    ap.add_argument('--few', action='store_true'); ap.add_argument('--painted', action='store_true'); ap.add_argument('--lengths', action='store_true')
    ap.add_argument('--skip', default=''); ap.add_argument('--where', nargs='?', const='first')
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
    tag = {e: sha(e) + data for e in (o.a, o.b)}
    how = ['log:' + tag[o.a], 'play:' + tag[o.a]] if o.lengths else ['', '']
    jobs = [[(e, tag[e], n, o.painted, k, o.skip, None, h) for e, k, h in ((o.a, True, how[0]), (o.b, False, how[1]))]
            for n in sorted(names, key=lambda n: -sum(c for _, c in legs[n]['pad']))]
    with ProcessPoolExecutor(o.j) as ex:
        got = {a[0]: (a, b) for a, b in ex.map(pair, jobs)}
    same = differ = unplayed = frames = 0
    look = []                                    # (leg, frame) whose bytes --where lists
    for n in names:
        (_, a, wa), (_, b, wb) = got[n]
        if a is None or b is None:
            unplayed += 1
            print('legs-ab: %s NOT PLAYED: %s' % (n, 'A: ' + wa if a is None else 'B: ' + wb))
            continue
        d = first_difference(a, b) if a else 'no frame'
        frames += len(a) - bool(o.skip)          # (a list's own first line)
        same += d is None; differ += d is not None
        if d:
            print('legs-ab: %s DIFFERS from %s' % (n, d))
        at = o.where if o.where != 'first' else next((x.split()[0][1:] for x, y in zip(a, b) if x.split()[:2] != y.split()[:2]), None)
        if at:
            look.append((n, at))
    if look:
        known = wram_names()
        with ProcessPoolExecutor(o.j) as ex:
            img = list(ex.map(play, [(e, tag[e], n, o.painted, False, o.skip, f, h) for n, f in look for e, h in ((o.a, how[0]), (o.b, how[1]))]))
        for (n, f), a, b in zip(look, img[::2], img[1::2]):
            if a[1] and b[1]:
                print_bytes(n, f, a[1], b[1], o.skip, known)
            else:
                print('legs-ab: %s f%s: no image: %s' % (n, f, a[2] or b[2]))
    if o.lengths:
        print('legs-ab: each load of B as long as A\'s')
    if o.skip:
        print('legs-ab: %d byte(s) of WRAM NOT COMPARED: %s' % (len(skipped(o.skip)), o.skip))
    print('legs-ab: %d legs, %d frames: %d the same, %d differ, %d not played' % (len(names), frames, same, differ, unplayed))
    print('legs-ab: %.0f s' % (time.time() - began), file=sys.stderr)
    sys.exit(0 if same == len(names) and names else 1)


FEW = ('00', '04', '20', '30', '45', '60', '71', '90', '105', '120', '137ab', '150', '160')

if __name__ == '__main__':
    main()
