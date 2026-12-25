#!/usr/bin/env python3
r"""Is a DIFFERENT leg only out of sync? The port replayed with its pad re-anchored on the cartridge's events.

    python tools/playthrough_align.py <leg>... [-jN] [--tol N] [--max N]   (a leg by its number or name)

The route's pad is the cartridge's, frame by frame. When the port reaches an event a frame or three away from the cartridge
(a fight's end, the control handed back, a gate's start: the architecture's timing, which CLAUDE.md does not reproduce),
every key after it lands at another moment of the game, and the leg runs apart from there although nothing the game does
differs. This tool tells the two apart. It plays the port, finds the first graded change (the `cmp` chains: location,
storyline, party, gold, HP, control) whose VALUE matches the cartridge's but whose frame is off by at most --tol frames
(default 12), and warps the pad there: the keys from that cartridge frame on move by the offset (an offset > 0 inserts
idle frames, < 0 drops the frames just before it). Then it plays again, until every chain matches in value and frame or
the first difference is a VALUE (a different place, story value, party, gold or HP, a control change the other side never
makes) or a frame further off than --tol: that is a divergence of the game itself, the one to fix.

One line a leg:
    align: <leg> SYNC-ONLY after <n> warp(s) [f<cart frame><offset> ...] -- end regions <same | ...>
    align: <leg> DIVERGES at cart f<N> <chain>: cartridge <v>@<f> / port <v>@<f> (after <n> warps) -- <the chains there>
A SYNC-ONLY leg is the user's acceptable class (2026-11-01): its DIFFERENT comes from the timing alone.
"""
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import playthrough as P
import playthrough_triage as T

TOL = 12
MAXW = 40


def frames_of(pad):
    out = []
    for b, n in pad:
        out.extend([b] * n)
    return out


def runs_of(fr):
    pad = []
    for b in fr:
        if pad and pad[-1][0] == b:
            pad[-1][1] += 1
        else:
            pad.append([b, 1])
    return [tuple(x) for x in pad]


def warp(fr, warps):
    """The cartridge's per-frame keys with the warps applied: [(cart frame g, offset d)], g ascending."""
    at = dict(warps)
    out = []
    for c, b in enumerate(fr):
        d = at.get(c, 0)
        if d > 0:
            out.extend([0] * d)
        elif d < 0:
            del out[max(0, len(out) + d):]
        out.append(b)
    return out


def to_port(f, warps):
    return f + sum(d for g, d in warps if g <= f)


def port_run(lg, start, tmp, pad, dump_at, before=0):
    """The port's chains for a pad (the cmp's monitors), and its WRAM at frame dump_at."""
    w = T.wram_of(start, tmp)
    lw = os.path.join(tmp, 'seed.lakewram')
    open(lw, 'wb').write(b'#lakewram\nRAM:131072:' + w)       # always: the start state may have been replayed since
    loc = (w[0x100] | (w[0x101] << 8)) & 0x1FF
    dump = os.path.join(tmp, 'align_end.wram')
    if os.path.exists(dump):
        os.remove(dump)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_AUDIO_SEEDSTATE=start, CT_WS_BATTLE_LEAD='1', CT_SRAM_FRESH='1', CT_SRAM=os.path.join(tmp, 'port.srm'),
               CT_FIELD_MEMMON=','.join('%s:%d' % (p, n) for _, _, p, n in AMON),
               CT_DUMPWRAM=dump, CT_DUMPWRAM_AT=str(dump_at),
               CT_SHOTS=os.path.join(tmp, 'p'), CT_SHOTS_AT=str(dump_at + 2), CT_SHOTS_EXIT='1')
    r = subprocess.run([P.FIELD, '--assets', 'ct_assets.dat', '--scene', str(loc), '--loadwram', lw,
                        '--walkscript', P.walkscript(pad, before)], cwd=P.ROOT, env=env, capture_output=True, text=True,
                       errors='replace')
    out = []
    for line in r.stdout.splitlines():
        m = re.match(r'fmemmon f(\d+) loc=\S+\s+(.*)', line)
        if not m:
            continue
        kv = {k: v.rstrip('*') for k, v in re.findall(r'\b([0-9A-F]+)=([0-9A-F*]+)', m.group(2))}
        if all(p in kv for _, _, p, _ in AMON):
            out.append((int(m.group(1)), {k: kv[p] for k, _, p, _ in AMON}))
    return chains(out), (open(dump, 'rb').read() if os.path.exists(dump) else None)


def chains(tl):
    """The cmp's chains, plus `lit`: the picture on or black ($0119 zero or not). A fade's start and end are where a
    location load ends, and a load's length is the CPU's (CLAUDE.md, NMI-off loads): the port can land a frame or two
    off it, every object's cadence with it, while the pad goes on at the cartridge's frames. `lit` lets the warp
    re-anchor there; its value never differs on its own."""
    ch = P.chains(tl)
    lit = []
    for f, kv in tl:
        v = '0' if kv['bri'] == '00' else '1'
        if not lit or lit[-1][1] != v:
            lit.append((f, v))
    ch['lit'] = lit
    menu = []
    for f, kv in tl:
        v = kv.get('menu')
        if v is None or kv['ctrl'] != '00':
            continue
        if v != 'FF' and (not menu or menu[-1][2] != v):
            menu.append((f, v, v))
        elif v == 'FF' and menu and menu[-1][2] != 'FF':
            menu[-1] = menu[-1][:2] + ('FF',)
    ch['menu'] = [(f, v) for f, v, _ in menu]
    # `wmove`: on a world map (loc 1F0-1F7) the first frame the walker's position ($0283/$0285) moves after each arrival.
    # A world's load gives control a few frames apart on the two sides (the world-load length class: leg 107's 1F2 hands
    # the pad over 3 frames later on the port, its loc change only 2), so the walk's keys re-anchor there. Warp-only.
    # The first change after the arrival is the load placing the walker (the port fills its world WRAM later than the
    # cartridge: 1F2 at +33); the second is the walk.
    wm, last, armed, prev, seen = [], None, False, None, 0
    for f, kv in tl:
        loc = int(P.loc_of(kv['loc']), 16) if len(kv.get('loc', '')) == 4 else None
        pos = (kv.get('wx'), kv.get('wy'))
        if loc != last:
            last, armed, prev, seen = loc, loc is not None and 0x1F0 <= loc <= 0x1F7, pos, 0
        elif armed and None not in pos:
            if pos != prev:
                seen += 1
                if seen == 2:
                    wm.append((f, '%03X' % loc)); armed = False
            prev = pos
    ch['wmove'] = wm
    return ch


# A fight's command menu opening ($95D5: the seat whose menu is up, FF none -- C1's menu state): warp-only. The pad's
# keys in a fight answer a menu; when the port's fight starts a frame or two off the cartridge's (its entry, the battle
# boot: CPU work the rule prices at none on both sides, yet the field's frame before it can land elsewhere), every ATB
# timer runs that much off the pad, and the leg parts at the first menu whose key lands before it opened. The opening
# re-anchors the keys the way a player would answer it. It is never graded by itself: a seat that differs ends the
# chain (the graded chains -- HP above all -- say whether the fight went another way).
AMON = P.MON + [('menu', '7E95D5', '95D5', 1), ('wx', '7E0283', '0283', 2), ('wy', '7E0285', '0285', 2)]


DARK_TOL = 240


def dark(ch, f):
    """Is frame f inside a black stretch ($0119 = 0) on that side (its `lit` chain)?"""
    v = '1'
    for g, x in ch.get('lit', []):
        if g > f:
            break
        v = x
    return v == '0'


def deblip(ch, n=4):
    """A control chain without its runs shorter than n frames (a frame of control between two events that no player
    can act on: the cartridge's 25 hands it back for one frame at f467), the neighbours merged. Four, not three: a blip the
    cartridge holds two frames can last three on the port (51: f4334-4336 / f4331-4334), and one side's kept blip is no value."""
    out = []
    for i, (f, v) in enumerate(ch):
        nxt = ch[i + 1][0] if i + 1 < len(ch) else None
        if nxt is not None and nxt - f < n and i > 0:
            continue
        if out and out[-1][1] == v:
            continue
        out.append((f, v))
    return out


def first_mismatch(o, p, warps, end):
    """The earliest event (in cartridge frames) where the chains part: (cart frame, chain, cart ev, port ev)."""
    o = dict(o, ctrl=deblip(o['ctrl'])); p = dict(p, ctrl=deblip(p['ctrl']))
    best = None
    for k in o:
        co = [(f, v) for f, v in o[k] if f <= end]
        po = p[k]
        for i in range(max(len(co), len(po))):
            c = co[i] if i < len(co) else None
            q = po[i] if i < len(po) else None
            if c and q and c[1] == q[1] and to_port(c[0], warps) == q[0]:
                continue
            if k in ('menu', 'wmove') and not (c and q and c[1] == q[1] and abs(q[0] - to_port(c[0], warps)) <= TOL):
                break                                       # warp-only: a seat that differs ends the chain
            # The same change made on a black screen on both sides is a load's inside (an NMI-off stretch: the
            # cartridge's CPU time, which the port spends at once -- CLAUDE.md): equal, and no warp -- the load's end
            # (the `lit` rise after it) is where the two meet again.
            # (Not `wmove`: a world map keeps $0119 at 0, so its walk always looks like a load's inside.)
            if k != 'wmove' and c and q and c[1] == q[1] and dark(o, c[0]) and dark(p, q[0]) and abs(q[0] - to_port(c[0], warps)) <= DARK_TOL:
                continue
            if c is None and q is not None and q[0] > to_port(end, warps):
                break                                       # a change past the leg's (warped) end: not graded
            f = c[0] if c else end
            if q and not c:
                f = max(0, min(end, q[0] - sum(d for _, d in warps)))
            if best is None or f < best[0]:
                best = (f, k, c, q)
            break
    return best


def align(legs, i):
    lg = legs[i]
    start = P.start_of(legs, i)
    if lg['oracle_only'] or start == 'boot' or not os.path.exists(start):
        return 'align: %s skipped (no start state)' % lg['name']
    tmp = os.path.join(P.TMP, 'align_%s' % lg['name'])
    os.makedirs(tmp, exist_ok=True)
    fr = frames_of(lg['pad'])
    end = len(fr)
    o = chains(P.oracle_timeline(start, lg['pad'], AMON))
    cart_end = T.wram_of(P.state_of(lg['name']), tmp) if os.path.exists(P.state_of(lg['name'])) else None
    warps = []
    while True:
        pend = to_port(end, warps)
        p, w = port_run(lg, start, tmp, runs_of(warp(fr, warps)), pend, P.last_key(legs, i))
        mm = first_mismatch(o, p, warps, end)
        ws = ' '.join('f%d%+d' % (g, d) for g, d in warps) or '-'
        if mm is None:
            rep = T.diff(cart_end, w) if (cart_end and w) else ['no end dump']
            return 'align: %s SYNC-ONLY after %d warp(s) [%s] -- end regions %s' % (
                lg['name'], len(warps), ws, 'same' if not rep else ' | '.join(rep))
        f, k, c, q = mm
        ev = lambda e: '%s@%d' % (e[1], e[0]) if e else '-'
        timing = c and q and c[1] == q[1] and abs(q[0] - to_port(c[0], warps)) <= TOL
        if not timing or len(warps) >= MAXW:
            near = lambda ch: ' '.join('%s@%d' % (v, x) for x, v in ch[k] if abs(x - f) < 3000)
            return ('align: %s DIVERGES at cart f%d %s: cartridge %s / port %s (after %d warp(s) [%s])\n'
                    '    %s cartridge %s\n    %s port      %s' % (lg['name'], f, k, ev(c), ev(q), len(warps), ws,
                                                                k, near(o), k, near(p)))
        d = q[0] - to_port(c[0], warps)
        at = dict(warps)
        at[c[0]] = at.get(c[0], 0) + d
        warps = sorted((g, x) for g, x in at.items() if x)


def main():
    global TOL, MAXW
    a = sys.argv[1:]
    jobs = 1
    for x in list(a):
        if x.startswith('-j'):
            jobs = int(x[2:] or os.cpu_count()); a.remove(x)
    for flag in ('--tol', '--max'):
        if flag in a:
            k = a.index(flag); v = int(a[k + 1]); del a[k:k + 2]
            if flag == '--tol':
                TOL = v
            else:
                MAXW = v
    if not a:
        sys.exit(__doc__)
    legs = P.route()
    def leg(x):
        hits = [i for i, lg in enumerate(legs) if lg['name'] == x or lg['name'].split('_')[0] == x]
        return hits[0] if hits else P.find(legs, x)
    with ThreadPoolExecutor(jobs) as ex:
        for line in ex.map(lambda i: align(legs, i), [leg(x) for x in a]):
            print(line, flush=True)


if __name__ == '__main__':
    main()
