#!/usr/bin/env python3
r"""The endings the player walks, and the endings' scenes no other check has: the port against the rule's cartridge.

    python tools/ending_rooms_cmp.py <case> [--frames N] [-v] [--pad P] [--px K] [--png DIR] [--late N:ADDR=HH,...]
    python tools/ending_rooms_cmp.py list

The start is tools/endings_cmp.py's: scene 052 after Lavos's fall (saves/ending_re/ending_052_f1745, a recipe), the
counter $7F0000 and what else the ending asks for poked on both sides. From there each side chooses, loads, walks and
plays alone, on one pad. IT PROVES THE SCENES, NOT THE WAY TO THEM: no file was played to that counter.

Graded, every frame, each against the cartridge's at the picture's own shift d (endings_cmp.py):
  the picture (256x224);
  `state`: $0100 (the location), $011F (who has control), $1800 / $1880 (every object's place: the lead's is what the
  pad moves), $2980 (the roster, the active party first), $7F0000-$7F01FF (the story's flags) -- in each scene from the
  first wait after its load, which the screen's black covers.

    ending-rooms: <case> <scene> f<a>-f<b> d=<d>.. picture <k>/<n>, state <k>/<n>
    ending-rooms: <case> places <scenes in order>: the cartridge's | DIFFERENT, <they are>
    ending-rooms: <case> <v> scene visit(s): picture <k>/<n> frames identical, state <k>/<n>; control <c> frames, <w> of them walking
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import endings_cmp as E   # noqa: E402

# (address in the port's CT_FIELD_MEMMON spelling, bytes, name)
WATCH = [(0x0100, 2, 'location'), (0x011F, 1, 'control'), (0x1800, 0x50, 'x'), (0x1880, 0x50, 'y'),
         (0x2980, 9, 'roster'), (0x10000, 0x200, 'flags')]
WAIT = (0x0158, 2, 'waits')   # the field frame's own counter (C0/EC60): it stands while a load runs, and starts it again at 0

# name: (the story counter, other pokes, the pad after the cut, frames)
CASES = {
}


def key(a):
    return '%04X' % a


def parse(text, port):
    """{frame: {address: hex}} on the frames something changed."""
    rx = re.compile(r'fmemmon f(\d+) ') if port else re.compile(r'\s+f(\d+)\s')
    out, cur = [], {}
    for line in text.splitlines():
        m = rx.match(line)
        if not m:
            continue
        for a, n, _ in WATCH + [WAIT]:
            k = key(a) if port else ('7F%04X' % (a - 0x10000) if a > 0xFFFF else '7E%04X' % a)
            v = re.search(r'(?<![0-9A-F])%s=([0-9A-F]{%d})' % (k, 2 * n), line)
            if v:
                cur[a] = v.group(1)
        out.append((int(m.group(1)), dict(cur)))
    return out


def held(rows, last):
    """The rows as one entry a frame, each held until the next change."""
    out, i, cur = [], 0, {}
    for f in range(last + 1):
        while i < len(rows) and rows[i][0] <= f:
            cur = rows[i][1]; i += 1
        out.append(cur)
    return out


def cart_state(state, pokes, pad, frames):
    spec = ','.join(('7F%04X:%d' % (a - 0x10000, n)) if a > 0xFFFF else '7E%04X:%d' % (a, n) for a, n, _ in WATCH + [WAIT])
    r = subprocess.run([E.CT, '--monitor', spec, '--diff', '--from', state, '--btnscript',
                        ','.join('%X:%d' % t for t in pad), '--frames', str(frames)], cwd=E.ROOT,
                       env=dict(E.RULE, PEEK_POKE=E.poke_env(pokes)), capture_output=True, text=True)
    return held(parse(r.stdout, False), frames)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('case'); ap.add_argument('--frames', type=int); ap.add_argument('-v', action='store_true')
    ap.add_argument('--pad'); ap.add_argument('--story'); ap.add_argument('--poke', default='')
    o = ap.parse_args()
    if o.case == 'list':
        for k, v in CASES.items():
            print('%-10s story %02X, %d frames' % (k, v[0], v[3]))
        return
    story, pokes, text, frames = CASES.get(o.case, (0, {}, '', 3000))
    if o.story: story = int(o.story, 16)
    pokes = dict(pokes, **{}); pokes[0x10000] = story
    for t in filter(None, o.poke.split(',')):
        a, v = t.split('='); pokes[int(a, 16)] = int(v, 16)
    frames = o.frames or frames
    pad = E.pad_of(o.pad if o.pad is not None else text, frames + 20)
    shutil.rmtree(E.OUT, ignore_errors=True); os.makedirs(E.OUT)
    state = E.cut(E.STATE, pokes, 3)
    side = {}
    ts = [threading.Thread(target=lambda: side.update(c=E.cart_hashes(state, {}, pad, frames + 14))),
          threading.Thread(target=lambda: side.update(m=cart_state(state, {}, pad, frames + 14)))]
    for t in ts: t.start()
    os.environ['CT_FIELD_MEMMON'] = ''
    pg, pl = port_run(state, pad, frames)
    log = open(os.path.join(E.OUT, 'p.log'), errors='replace').read()
    ps = held(parse(log, True), frames)
    for t in ts: t.join()
    cg, cl = side['c']; cs = side['m']
    vis = E.spans(pl, 1, frames)
    fr = [f for _, a, b in vis for f in range(a, b + 1) if f in pg]
    at = dict(zip(fr, E.align(pg, cg, fr)))
    tot = [0, 0, 0, 0]; free = walk = 0
    for l, a, b in vis:
        here = [f for f in range(a, b + 1) if f in at]
        pic = [f for f in here if pg[f] != cg.get(f + 2 + at[f])]
        st = []
        up = next((f for f in here[2:] if f + at[f] > 0 and cs[f + at[f]].get(WAIT[0]) != cs[f + at[f] - 1].get(WAIT[0])), b)
        run = [f for f in here if f >= up]     # (from the first wait after the load: the port sets the new room's bytes at once)
        for f in run:
            c = cs[f + at[f]]
            bad = [n for w, _, n in WATCH if ps[f].get(w) != c.get(w)]
            if bad: st.append((f, bad))
            if c.get(0x011F) == '01':
                free += 1
                walk += f > a and (c.get(0x1800), c.get(0x1880)) != (cs[f - 1 + at[f]].get(0x1800), cs[f - 1 + at[f]].get(0x1880))
        ds = []
        for f in here:
            if not ds or ds[-1][1] != at[f]: ds.append((f, at[f]))
        tot[0] += len(here); tot[3] += len(run); tot[1] += len(pic); tot[2] += len(st)
        print('ending-rooms: %s %s f%d-f%d d=%s picture %d/%d, state %d/%d' % (
            o.case, l, a, b, ','.join('%+d' % d if i == 0 else '%+d@f%d' % (d, f) for i, (f, d) in enumerate(ds)),
            len(here) - len(pic), len(here), len(run) - len(st), len(run)))
        if o.v and pic: print('   picture: ' + runs(pic))
        if o.v and st:
            for n in [w[2] for w in WATCH]:
                fs = [f for f, bad in st if n in bad]
                if not fs: continue
                a0 = next(w[0] for w in WATCH if w[2] == n); f = fs[0]
                p, c = ps[f].get(a0, ''), cs[f + at[f]].get(a0, '')
                at0 = [i // 2 for i in range(0, len(c), 2) if p[i:i + 2] != c[i:i + 2]]
                print('   %s: %s; f%d %s' % (n, runs(fs), f, ' '.join('%X:%s/%s' % (a0 + i, p[2 * i:2 * i + 2], c[2 * i:2 * i + 2]) for i in at0[:10])))
    pp, cp = [l for _, l in pl], [l for f, l in cl if f <= frames + 2]
    print('ending-rooms: %s places %s: %s' % (o.case, ' '.join(pp), "the cartridge's" if pp == cp else 'DIFFERENT, ' + ' '.join(map(str, cp))))
    print('ending-rooms: %s %d scene visit(s): picture %d/%d frames identical, state %d/%d; control %d frames, %d of them walking' % (
        o.case, len(vis), tot[0] - tot[1], tot[0], tot[3] - tot[2], tot[3], free, walk))
    shutil.rmtree(E.OUT, ignore_errors=True)


def runs(fs):
    r = []
    for f in fs:
        if r and r[-1][1] == f - 1: r[-1][1] = f
        else: r.append([f, f])
    return ' '.join('%d-%d' % tuple(x) for x in r[:14]) + (' ... (%d runs)' % len(r) if len(r) > 14 else '')


def port_run(state, pad, frames):
    """endings_cmp's run of the port, with this tool's regions in its log."""
    old = subprocess.Popen

    def popen(a, **k):
        if a and a[0] == E.FIELD:
            k['env'] = dict(k['env'], CT_FIELD_MEMMON=','.join('%s:%X' % (key(x), n) for x, n, _ in WATCH + [WAIT]))
        return old(a, **k)
    E.subprocess.Popen = popen
    try:
        return E.port_run(state, {}, pad, range(0, frames + 1), {})
    finally:
        E.subprocess.Popen = old


if __name__ == '__main__':
    main()
