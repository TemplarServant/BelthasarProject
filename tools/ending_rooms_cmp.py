#!/usr/bin/env python3
r"""The endings the player walks, and the endings' scenes no other check has: the port against the rule's cartridge.

    python tools/ending_rooms_cmp.py <case> | list [--story HH] [--poke a=v,...] [--pad P] [--frames N] [-v]

The start is tools/endings_cmp.py's: scene 052 after Lavos's fall (saves/ending_re/ending_052_f1745, a recipe), the
counter $7F0000 and what else the ending asks for poked on both sides. From there each side chooses, loads, walks and
plays alone, on one pad. IT PROVES THE SCENES, NOT THE WAY TO THEM: no file was played to that counter.

Graded, every frame, each against the cartridge's at the picture's own shift d (endings_cmp.py):
  the picture (256x224);
  `state`: $0100 (the location), $011F (who has control), $1800 / $1880 (every object's place: the lead's is what the
  pad moves), $2980 (the roster, the active party first), $7F0000-$7F01FF (the story's flags) -- on every frame the
  cartridge's field loop makes a pass, i.e. the ones $0153 bit 0 flips on (FD/C2C1): not in a load, a song's upload or a stage.

    ending-rooms: <case> <scene> f<a>-f<b> d=<d>.. picture <k>/<n>, state <k>/<n>
    ending-rooms: <case> places <scenes in order>: the cartridge's | DIFFERENT, <they are>
    ending-rooms: <case> <v> scene visit(s): picture <k>/<n> frames identical, state <k>/<n>; control <c> frames, <w> of them walking
"""
import argparse
import hashlib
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
PASS = (0x0153, 1, 'pass')   # the field loop's own: FD/C2C1 flips bit 0 once a pass (C0/00C7), and nothing does in a load or a stage

A_ON = ',(100:2,0:58)*400'   # A once a second, to the end of the run
# Ending B's variants 2 and 4 (the fair without Crono) walk the same way up to the farewell in 051.
FAIR = ('0:900,20:96,80:16,10:16,0:4,100:2,0:30,100:2,0:50,100:2,0:40,100:2,0:100,80:16,0:4,100:2,0:30,100:2,0:50,'
        '(100:2,0:40)*2,100:2,0:160,10:16,0:4,100:2,0:30,100:2,0:50,(100:2,0:40)*2,100:2,0:160,20:32,40:3,0:2,100:2,'
        '0:30,100:2,0:50,(100:2,0:40)*3,100:2,0:160,10:16,40:32,10:16,40:16,0:4,(100:2,0:40)*13,100:2,0:160,10:96,'
        '40:32,10:112,0:60,(100:2,0:58)*46,100:2,0:358,(100:2,0:58)*60,10:112,40:48,10:48,80:16,10:208,0:200,10:80,'
        '40:16,10:16,40:16,10:10,40:4,0:2,(100:2,0:40)*26,(100:2,0:58)*44,100:2,0:1258')

# name: (the story counter, other pokes, the pad after the cut, frames, first frame graded). A first frame past 0: the cartridge
# alone plays the pad up to it, and both sides start from its state there.
CASES = {
    # 17B, the developers' room: its nine rooms, each entered and left on foot, the talk that opens 157 and 157's five
    '17b': (0x00, {}, (
        '0:900,10:160,40:48,10:112,40:48,10:16,0:60,10:58,0:2,100:2,0:40,20:64,10:16,0:60,40:32,10:48,40:16,10:32,'
        '40:16,10:16,0:60,20:32,80:32,20:16,80:48,10:26,0:2,100:2,0:40,40:48,10:32,40:16,10:64,0:60,10:48,0:60,20:32,'
        '80:64,20:16,80:64,20:20,80:4,0:2,100:2,0:50,(100:2,0:40)*2,10:16,40:64,10:32,40:48,10:16,40:16,10:48,0:60,'
        '80:32,10:16,0:60,40:48,10:16,40:16,10:16,0:4,100:4,0:60,100:4,0:120,20:16,40:32,10:112,0:4,100:2,0:50,20:96,'
        '80:128,10:16,0:60,80:32,10:16,0:100,20:32,80:16,20:16,80:3,0:2,100:2,0:30,100:2,0:50,10:112,0:60,20:16,10:16,'
        '80:16,10:32,80:16,10:64,0:100,(20:32,80:16)*2,20:64,40:48,20:4,10:4,0:2,100:2,0:30,100:2,0:50,80:16,10:32,'
        '80:32,10:64,40:48,10:64,0:60,(10:16,40:16)*2,10:32,0:100,10:16,40:16,10:16,0:60,40:48,10:16,0:100,20:16,'
        '10:16,0:60,40:48,10:16,0:244,100:2,0:30,100:2,0:50,(100:2,0:40)*2,100:2,0:100,(100:2,0:58)*2,20:16,80:16,'
        '20:128,80:80,20:192,80:32,20:32,80:32,10:16,80:16,10:16,40:16,20:4,10:4,0:2,100:2,0:30,100:2,0:110,'
        '(100:2,0:58)*3,100:2,0:178,20:16,40:96,10:32,80:16,10:64,40:128,10:32,40:112,20:16,10:16,0:100,20:32,'
        '(80:64,20:16)*2,10:4,80:4,0:2,(100:2,0:40)*5,100:2,0:70,40:48,10:32,40:16,10:16,40:64,10:64,0:60,10:16,80:32,'
        '10:16,0:100,40:48,10:16,40:16,10:16,0:4,100:4,0:60,100:4,0:120,20:16,40:32,10:112,0:4,(100:2,0:40)*6,20:96,'
        '80:80,10:16,80:32,10:16,0:60,20:80,80:80,20:192,80:32,20:32,80:32,10:16,80:16,10:16,40:16,20:4,10:4,0:2,'
        '(100:2,0:40)*7,100:2,0:100,80:16,10:144,0:100,10:32,80:16,10:64,0:4,(100:2,0:40)*8,100:2,0:70,20:32,80:16,'
        '20:16,80:16,20:4,10:4,0:2,(100:2,0:40)*8,100:2,0:70,40:48,20:4,10:4,0:2,(100:2,0:40)*8,100:2,0:70,40:36,'
        '10:16,0:2,(100:2,0:40)*8,100:2,0:70,40:16,20:16,40:16,20:4,10:4,0:2,(100:2,0:40)*10,100:2,0:70,'
        '(100:2,0:58)*10'), 14460, 0),
    # ending K: Marle walks out of 005 (`$7F006E` = 5), 04F, 057
    'k': (0x27, {}, (
        '0:900,20:128,40:16,10:16,0:120,20:320,10:16,0:120,20:144,80:16,20:48,40:16,20:160,40:17,20:16,0:4,100:4,0:60,'
        '(100:2,0:58)*5,100:2,0:158'), 5600, 0),
    # ending E's short chain: 002, 001, 00C, 0FC, 10E between the captions of 10F (`$7F006E` = 0)
    'e': (0x8D, {0x1006E: 0}, '(100:2,0:58)*300', 17500, 0),
    # ending B, variant 2 (`$7F006D` = 8D): 054's farewells, the fair 050, 051, and 056, which holds
    'b2': (0xD4, {0x2980: 2, 0x2981: 5, 0x2982: 1, 0x2985: 0x80, 0x1006F: 0x0F, 0x1006D: 0x8D}, FAIR, 15900, 0),
    # ending B, variant 4 (`$7F006D` = 0D): `FF 2B`, 02D, 105, 059, 05A; then, from 059, `FF 2F`, 056 and 058, which holds
    'b4': (0xD4, {0x2980: 2, 0x2981: 5, 0x2982: 1, 0x2985: 0x80, 0x1006F: 0x0F, 0x1006D: 0x0D}, FAIR + A_ON, 10000, 10700),
    'b4-end': (0xD4, {0x2980: 2, 0x2981: 5, 0x2982: 1, 0x2985: 0x80, 0x1006F: 0x0F, 0x1006D: 0x0D}, FAIR + A_ON, 13500, 19700),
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
        for a, n, _ in WATCH + [PASS]:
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
    spec = ','.join(('7F%04X:%d' % (a - 0x10000, n)) if a > 0xFFFF else '7E%04X:%d' % (a, n) for a, n, _ in WATCH + [PASS])
    r = subprocess.run([E.CT, '--monitor', spec, '--diff', '--from', state, '--btnscript',
                        ','.join('%X:%d' % t for t in pad), '--frames', str(frames)], cwd=E.ROOT,
                       env=dict(E.RULE, PEEK_POKE=E.poke_env(pokes)), capture_output=True, text=True)
    return held(parse(r.stdout, False), frames)


def further(state, pad, first):
    """The cartridge's state `first` frames of the pad on, and the pad from there (kept in build/_endings/cart, as its pictures)."""
    head, tail, t = [], [], 0
    for m, n in pad:
        if t < first: head.append((m, min(n, first - t)))
        if t + n > first: tail.append((m, min(n, t + n - first)))
        t += n
    script = ','.join('%X:%d' % x for x in head)
    h = hashlib.sha1(open(state, 'rb').read() + script.encode() + open(os.path.realpath(E.CT), 'rb').read())
    out = os.path.join(E.CACHE, h.hexdigest() + '.state')
    if not os.path.exists(out):
        os.makedirs(E.CACHE, exist_ok=True)
        subprocess.run([E.CT, '--peek', state, os.path.join(E.OUT, 'far.raw'), '--btnscript', script], cwd=E.ROOT,
                       env=dict(E.RULE, PEEK_SAVE=out + '.%d' % os.getpid()), capture_output=True)
        os.replace(out + '.%d' % os.getpid(), out)
    return out, tail


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('case'); ap.add_argument('--frames', type=int); ap.add_argument('-v', action='store_true')
    ap.add_argument('--pad'); ap.add_argument('--first', type=int); ap.add_argument('--story'); ap.add_argument('--poke', default='')
    o = ap.parse_args()
    if o.case == 'list':
        for k, v in CASES.items():
            print('%-10s story %02X, %d frames' % (k, v[0], v[3]))
        return
    story, pokes, text, frames, first = CASES.get(o.case, (0, {}, '', 3000, 0))
    if o.story: story = int(o.story, 16)
    pokes = dict(pokes, **{}); pokes[0x10000] = story
    for t in filter(None, o.poke.split(',')):
        a, v = t.split('='); pokes[int(a, 16)] = int(v, 16)
    frames = o.frames or frames
    first = first if o.first is None else o.first
    pad = E.pad_of(o.pad if o.pad is not None else text, first + frames + 20)
    shutil.rmtree(E.OUT, ignore_errors=True); os.makedirs(E.OUT)
    state = E.cut(E.STATE, pokes, 3)
    if first:
        state, pad = further(state, pad, first)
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

    def differs(f, d):
        """The cells that differ from the cartridge's at the shift d; None on a frame its field loop is not running."""
        if f + d < 1 or f + d >= len(cs) or cs[f + d].get(PASS[0]) == cs[f + d - 1].get(PASS[0]): return None
        return [n for w, _, n in WATCH if ps[f].get(w) != cs[f + d].get(w)]
    at = dict(zip(fr, E.align(pg, cg, fr, lambda f, d: 0.25 * bool(differs(f, d)))))
    tot = [0, 0, 0, 0]; free = walk = 0
    for l, a, b in vis:
        here = [f for f in range(a, b + 1) if f in at]
        pic = [f for f in here if pg[f] != cg.get(f + 2 + at[f])]
        st = []
        run = [f for f in here if differs(f, at[f]) is not None]
        for f in run:
            c = cs[f + at[f]]
            bad = differs(f, at[f])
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
            k['env'] = dict(k['env'], CT_FIELD_MEMMON=','.join('%s:%X' % (key(x), n) for x, n, _ in WATCH + [PASS]))
        return old(a, **k)
    E.subprocess.Popen = popen
    try:
        return E.port_run(state, {}, pad, range(0, frames + 1), {})
    finally:
        E.subprocess.Popen = old


if __name__ == '__main__':
    main()
