#!/usr/bin/env python3
r"""The other endings' scenes, the port's picture against the rule's cartridge, every frame, the whole 256x224.

    python tools/endings_cmp.py <ending> [--frames N] [--from F] [--scenes 025,11A] [-v] [--px K] [--png DIR]
                                [--state S] [--story HH] [--poke a=v,...] [--pad P] [--cut N] [--dump FILE]
    python tools/endings_cmp.py list

After Lavos falls the game goes to scene 052, a black room whose object 0 chooses the ending by the story's counter
$7F0000 (script 9, `16 00 vv cc`: op 16 tests the byte). Both sides start on one state in that room before it has chosen
(saves/ending_re/ending_052_f1745, a recipe: tools/recipes/lg_end_core_defeated.json) with the counter -- and what else
an ending's own conditions name -- changed (PEEK_POKE on the cartridge, the same bytes in the port's seed). Everything
from there on is each side's own: the choice, the exits, the loads, the text, the credits.

Port frame f is set beside the cartridge's f + 2 + d (P + 2, docs/TESTING.md). d is looked for (-6..12: the fewest frames
that are not identical, a change of d counted as MOVE of them) and printed with the frame it changes on: under the rule
it is 0, and each change is something that took the two sides a different number of frames.

    ending: <name> <scene> f<a>-f<b> d=<d>[,<d>@f<n>...] <k>/<n> frames identical
    ending: <name> <k>/<n> frames identical over <v> scene(s)
    ending: <name> scene <id>: <v> visit(s), <k> frame(s) differ of <n>, d <d>      (--scenes: one line for each)

-v lists each run of frames that are not identical; --dump writes both sides' hashes and scene changes (JSON); --pad is a
pad script on the port's frames, `(...)*n` repeats a part of it; ENDINGS_PORT=<exe> is another build of the port. The
cartridge's hashes are kept in build/_endings/cart by the state, the pokes, the pad, the length and ct.exe.
--px K counts the pixels that differ on up to K of the frames that are not identical (a second run); --png DIR also
writes them side by side (the cartridge, the port, the pixels apart).
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import playthrough as P  # noqa: E402
from ctlib.workdir import run_folder  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CT = os.path.join(ROOT, 'build', 'ct.exe')
FIELD = os.environ.get('ENDINGS_PORT') or os.path.join(ROOT, 'build', 'Belthasar.exe')
OUT = os.path.join(ROOT, run_folder('_endings'))        # (its own: the suite runs checks side by side)
CACHE = os.path.join(ROOT, 'build', '_endings', 'cart')
STATE = os.path.join(ROOT, 'saves', 'ending_re', 'ending_052_f1745.state')
RULE = dict(os.environ, CT_ORACLE_LOGICAL='1')
W, H = 256, 224
SHIFTS = range(-6, 13)
MOVE = 6
MOST = 22000

# name: (the story counter, other pokes {flat address: byte}, the pad after the cut, frames)
ENDINGS = {
    '0ef': (0xA2, {}, '0:200,(100:2,0:58)*125', 7500),      # (its talk waits for A)
    '190': (0x99, {}, '', 13500),
    '10f': (0x8A, {}, '', 6000),
    '159': (0x84, {}, '', 16500),
    '05b': (0x75, {}, '', 8500),
    '025a': (0x66, {}, '', 13000),
    '025b': (0x54, {}, '', 12100),
    '0f0': (0x2D, {}, '', 14000),
    '008': (0x27, {}, '', 9000),
    '17b': (0x00, {}, '', 9000),
}


def pad_of(text, frames):
    """`mask:frames,...` with `(...)*n` (the recipes' masks: 100 = A), idle to the end."""
    text = re.sub(r'\(([^()]*)\)\*(\d+)', lambda m: ','.join([m.group(1)] * int(m.group(2))), text)
    pad, left = [], frames
    for t in filter(None, text.split(',')):
        m, n = t.split(':')
        n = min(int(n), left)
        if n:
            pad.append((int(m, 16), n)); left -= n
    return pad + ([(0, left)] if left > 0 else [])


def rgb_cart(d):
    """The cartridge's picture out of ct.exe's 512x480 [pad,B,G,R] buffer: each second dot, eight overscan lines down."""
    out = bytearray(W * H * 3)
    for y in range(H):
        o = (y + 8) * 2 * 2048
        row, k = d[o:o + 2048], y * W * 3
        out[k:k + W * 3:3], out[k + 1:k + W * 3:3], out[k + 2:k + W * 3:3] = row[3::8], row[2::8], row[1::8]
    return bytes(out)


def rgb_port(d):
    w = struct.unpack('<I', d[:4])[0]
    x0 = (w - W) // 2
    return b''.join(d[8 + (y * w + x0) * 3:8 + (y * w + x0 + W) * 3] for y in range(H))


def eat(proc, prefix, frames, rgb, keep):
    """The dumps <prefix>_f<n>.raw as the running process writes them: {n: sha1 of the picture}; a dump is read when the
    next one exists or the process has ended, and removed. `keep` ({n: None}) takes the pictures themselves."""
    got = {}
    order = sorted(frames)
    for i, n in enumerate(order):
        path = '%s_f%d.raw' % (prefix, n)
        nxt = '%s_f%d.raw' % (prefix, order[i + 1]) if i + 1 < len(order) else None
        while not (nxt and os.path.exists(nxt)) and proc.poll() is None:
            time.sleep(0.002)
        if not os.path.exists(path):
            if proc.poll() is not None and not (nxt and os.path.exists(nxt)):
                break
            continue
        with open(path, 'rb') as f:
            p = rgb(f.read())
        os.remove(path)
        got[n] = hashlib.sha1(p).hexdigest()
        if n in keep:
            keep[n] = p
    proc.wait()
    return got


def seed(state, pokes):
    raw = os.path.join(OUT, 'seed.raw')
    subprocess.run([CT, '--peek', state, raw, '--btnscript', '0:0'], cwd=ROOT, env=RULE, capture_output=True)
    w = bytearray(open(raw + '.wram', 'rb').read())
    for a, v in pokes.items():
        w[a] = v
    lw = os.path.join(OUT, 'seed.lakewram')
    open(lw, 'wb').write(b'#lakewram\nRAM:131072:' + w)
    return lw, raw + '.vram', (w[0x100] | w[0x101] << 8) & 0x1FF


def cut(state, pokes, frames):
    """The state `frames` further on, with the pokes made: 052 is still inside its load at f1745 (C0's loader clears
    `$011E` on the second frame), which a WRAM image does not carry, and its script has not chosen yet at the cut."""
    out = os.path.join(OUT, 'cut.state')
    subprocess.run([CT, '--peek', state, os.path.join(OUT, 'cut.raw'), '--btnscript', '0:%d' % frames], cwd=ROOT,
                   env=dict(RULE, PEEK_POKE=poke_env(pokes), PEEK_SAVE=out), capture_output=True)
    return out


def poke_env(pokes):
    return ','.join('%X=%02X' % (a, v) for a, v in sorted(pokes.items()))


def cart_run(state, pokes, pad, frames, keep):
    pre = os.path.join(OUT, 'c')
    env = dict(RULE, PEEK_POKE=poke_env(pokes), PEEK_SHOTS=pre, PEEK_SHOTS_AT=','.join(map(str, sorted(frames))))
    script = ','.join('%X:%d' % t for t in pad)
    p = subprocess.Popen([CT, '--peek', state, pre + '_end.raw', '--btnscript', script], cwd=ROOT, env=env,
                         stdout=open(pre + '.log', 'w'), stderr=subprocess.DEVNULL)
    got = eat(p, pre, frames, rgb_cart, keep)
    locs = [(0, None)]
    for line in open(pre + '.log', errors='replace'):
        m = re.search(r'location change ([0-9A-F]+) -> ([0-9A-F]+) at frame (\d+)', line)
        if m:
            locs[0] = (0, locs[0][1] or m.group(1)); locs.append((int(m.group(3)), m.group(2)))
    return got, locs


def port_run(state, pokes, pad, frames, keep):
    pre = os.path.join(OUT, 'p')
    lw, vram, loc = seed(state, pokes)
    fr = sorted(frames)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_AUDIO_SEEDSTATE=state, CT_SEED_VRAM=vram, CT_FIELD_MEMMON='0100:2', CT_SRAM_FRESH='1',
               CT_SRAM=os.path.join(OUT, 'port.srm'), CT_SHOTS=pre, CT_SHOTS_EXIT='1', CT_SHOTS_AT=str(fr[-1]))
    if len(fr) > 64:
        env['CT_SHOTS_EVERY'] = '1'
    else:
        env['CT_SHOTS_AT'] = ','.join(map(str, fr))
    walk = ','.join(['.:1'] + ['H%X:%d' % t if t[0] else '.:%d' % t[1] for t in pad])   # (the port's keys: a frame on)
    p = subprocess.Popen([FIELD, '--assets', 'ct_assets.dat', '--scene', str(loc), '--loadwram', lw, '--walkscript', walk],
                         cwd=ROOT, env=env, stdout=open(pre + '.log', 'w'), stderr=subprocess.STDOUT)
    if len(fr) > 64:
        fr = list(range(0, fr[-1] + 1))
    got = eat(p, pre, fr, rgb_port, keep)
    locs = []
    for line in open(pre + '.log', errors='replace'):
        m = re.match(r'fmemmon f(\d+) loc=\S+\s+0100=([0-9A-F]{4})', line)
        if m:
            v = '%03X' % (int(m.group(2)[2:] + m.group(2)[:2], 16) & 0x1FF)
            if not locs or locs[-1][1] != v:
                locs.append((int(m.group(1)), v))
    return got, locs


def cart_hashes(state, pokes, pad, last):
    """The cartridge's side, kept in build/_endings/cart: it never changes while the state, the pad and the oracle stand."""
    h = hashlib.sha1()
    for part in (open(state, 'rb').read(), poke_env(pokes).encode(), repr(pad).encode(), b'%d' % last,
                 hashlib.sha1(open(os.path.realpath(CT), 'rb').read()).digest(),
                 repr(P.oracle_env(RULE)).encode()):
        h.update(part + b'|')
    path = os.path.join(CACHE, h.hexdigest() + '.json')
    if os.path.exists(path):
        d = json.load(open(path))
        if len(d['got']) == last:
            return {int(k): v for k, v in d['got'].items()}, [tuple(x) for x in d['locs']]
    got, locs = cart_run(state, pokes, pad, range(1, last + 1), {})
    if len(got) != last:                                     # (a run stopped half way is never kept)
        sys.exit('endings_cmp: the cartridge made %d of %d frames' % (len(got), last))
    os.makedirs(CACHE, exist_ok=True)
    with open(path + '.%d' % os.getpid(), 'w') as f:
        json.dump(dict(got=got, locs=locs), f)
    os.replace(path + '.%d' % os.getpid(), path)
    return got, locs


def spans(locs, a, b):
    out = []
    for i, (f, l) in enumerate(locs):
        e = locs[i + 1][0] - 1 if i + 1 < len(locs) else b
        if e >= a and f <= b:
            out.append((l, max(a, f), min(e, b)))
    return out


def align(pg, cg, fr, also=None):
    """[d] for the frames `fr`, one each: the path with the fewest frames that are not identical, a change of d costing
    as much as MOVE of them (a still picture matches at many d; it must not look like a change of time). `also(f, d)`: what
    else a frame costs at d (ending_rooms_cmp.py: the state, which tells apart the shifts a black screen cannot)."""
    ds = sorted(SHIFTS, key=abs)
    cost = {d: abs(d) * 0.01 for d in ds}
    back = []
    for f in fr:
        lo = min(ds, key=lambda d: cost[d])
        step = {}
        new = {}
        for d in ds:
            src = d if cost[d] <= cost[lo] + MOVE else lo
            new[d] = cost[src] + (0 if src == d else MOVE) + (pg[f] != cg.get(f + 2 + d)) + (also(f, d) if also else 0)
            step[d] = src
        back.append(step); cost = new
    d = min(ds, key=lambda d: cost[d])
    out = []
    for step in reversed(back):
        out.append(d); d = step[d]
    return out[::-1]


def report(name, pg, pl, cg, first, last, verbose=False, only=None):
    """Print each scene visit's line and the total; the frames that are not identical, [(frame, d)]. With `only` (scene
    ids) a line more for those scenes alone, which holds while another scene of the ending moves them all by a frame."""
    vis, bad, total = spans(pl, first, last), [], 0
    sum_ = {l: [0, 0, 0, set()] for l in only or ()}
    fr = [f for _, a, b in vis for f in range(a, b + 1) if f in pg]
    at = dict(zip(fr, align(pg, cg, fr)))
    for l, a, b in vis:
        here = [f for f in range(a, b + 1) if f in pg]
        no = [f for f in here if pg[f] != cg.get(f + 2 + at[f])]
        ds = []
        for f in here:
            if not ds or ds[-1][1] != at[f]:
                ds.append((f, at[f]))
        total += len(here); bad += [(f, at[f]) for f in no]
        if l in sum_:
            t = sum_[l]; t[0] += 1; t[1] += len(no); t[2] += len(here); t[3] |= set(at[f] for f in here)
        print('ending: %s %s f%d-f%d d=%s %d/%d frames identical' % (
            name, l, a, b, ','.join('%+d' % d if i == 0 else '%+d@f%d' % (d, f) for i, (f, d) in enumerate(ds)),
            len(here) - len(no), len(here)))
        if verbose and no:
            runs = []
            for f in no:
                if runs and runs[-1][1] == f - 1: runs[-1][1] = f
                else: runs.append([f, f])
            print('   not identical: ' + ' '.join('%d-%d' % tuple(r) for r in runs[:40]) + (' ...' if len(runs) > 40 else ''))
    print('ending: %s %d/%d frames identical over %d scene(s)' % (name, total - len(bad), total, len(vis)))
    for l, (n, diff, of, ds) in sum_.items():
        print('ending: %s scene %s: %d visit(s), %d frame(s) differ of %d, d %s' % (
            name, l, n, diff, of, ' '.join('%+d' % d for d in sorted(ds)) or '-'))
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('ending'); ap.add_argument('--frames', type=int); ap.add_argument('--from', dest='first', type=int, default=1)
    ap.add_argument('--px', type=int, default=0); ap.add_argument('--png'); ap.add_argument('--state'); ap.add_argument('--story')
    ap.add_argument('--pad'); ap.add_argument('--poke', default='')
    ap.add_argument('--cut', type=int, default=3, help='frames past ending_052_f1745 both sides start on')
    ap.add_argument('--dump', help='write both sides\' frame hashes and scene changes (JSON)')
    ap.add_argument('--scenes', default='', help='a line more for each of these scenes (052,02D,...)')
    ap.add_argument('-v', action='store_true', help='each run of frames that are not identical')
    o = ap.parse_args()
    if o.ending == 'list':
        for k, v in ENDINGS.items():
            print('%-6s story %02X, %d frames' % (k, v[0], v[3]))
        return
    story, pokes, text, frames = ENDINGS.get(o.ending, (None, {}, '', 3000))
    if o.story: story = int(o.story, 16)
    pokes = dict(pokes)
    if story is not None: pokes[0x10000] = story
    for t in filter(None, o.poke.split(',')):
        a, v = t.split('='); pokes[int(a, 16)] = int(v, 16)
    frames = o.frames or frames
    state = os.path.abspath(o.state) if o.state else STATE
    pad = pad_of(o.pad if o.pad is not None else text, frames + 20)
    shutil.rmtree(OUT, ignore_errors=True); os.makedirs(OUT)
    if state == STATE:
        state, pokes = cut(state, pokes, o.cut), {}
    side = {}
    if frames > MOST:
        sys.exit('endings_cmp: at most %d frames a run (PEEK_SHOTS_AT names each one, and an environment string is 128 KB)' % MOST)
    t = threading.Thread(target=lambda: side.update(c=cart_hashes(state, pokes, pad, frames + 14)))
    t.start()
    pg, pl = port_run(state, pokes, pad, range(0, frames + 1), {})
    t.join()
    cg, cl = side['c']
    if o.v:
        print('cartridge', cl); print('port     ', pl)
    if o.dump:
        json.dump(dict(pg=pg, pl=pl, cg=cg, cl=cl), open(o.dump, 'w'))
    bad = report(o.ending, pg, pl, cg, o.first, frames, o.v, [x for x in o.scenes.split(',') if x])
    if (o.px or o.png) and bad:
        n = o.px or 8
        pick = bad[::max(1, len(bad) // n)][:n]
        pk, ck = {f: None for f, _ in pick}, {f + 2 + d: None for f, d in pick}
        t = threading.Thread(target=lambda: cart_run(state, pokes, pad, list(ck), ck)); t.start()
        port_run(state, pokes, pad, list(pk), pk); t.join()
        for f, d in pick:
            p, c = pk[f], ck[f + 2 + d]
            if not p or not c:
                continue
            px = [i for i in range(W * H) if p[3 * i:3 * i + 3] != c[3 * i:3 * i + 3]]
            box = (min(i % W for i in px), px[0] // W, max(i % W for i in px), px[-1] // W) if px else ()
            print('   f%d (cartridge f%d): %d px, box %s' % (f, f + 2 + d, len(px), box))
            if o.png:
                os.makedirs(o.png, exist_ok=True)
                s = set(px)
                m = b''.join(b'\xff\x00\xff' if i in s else bytes(v // 3 for v in c[3 * i:3 * i + 3]) for i in range(W * H))
                with open(os.path.join(o.png, '%s_f%d.ppm' % (o.ending, f)), 'wb') as fh:
                    fh.write(b'P6 %d %d 255\n' % (W * 3, H) + b''.join(x[y * W * 3:(y + 1) * W * 3] for y in range(H) for x in (c, p, m)))
    shutil.rmtree(OUT, ignore_errors=True)


if __name__ == '__main__':
    main()
