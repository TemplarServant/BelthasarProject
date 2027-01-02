#!/usr/bin/env python3
"""load_frames_table.py -- how long the game stays black at each load, and what a table of those lengths would change.

    python tools/load_frames_table.py log   [<leg> ...]      every leg's loads: the lists
    python tools/load_frames_table.py rooms                  ...and every room of the game entered cold
    python tools/load_frames_table.py table                  the lists against one length a place: how far off is a table?
    python tools/load_frames_table.py cart                   the same loads on the cartridge (kept runs only; none is made)
    python tools/load_frames_table.py bias  <n> [<leg> ...]  every load n frames longer: does the game play on the same?
    python tools/load_frames_table.py asif      [<leg> ...]  every room as long as a table made from the other legs says
    python tools/load_frames_table.py posts <n> [<leg> ...]  a room's first sounds all n frames before its black ends
        [--exe <Belthasar.exe>] [-j N] [--kinds room,world,...] [--where]

The lists are CT_LOADLEN_LOG's (src/core/load_lengths.c), kept in build/_load_frames. `bias` and `asif` play a leg with its own
list, the lengths moved (CT_LOADLEN_PLAY) and the pad moved with them inside the black, so the same buttons meet the same
moments; a run is the same game when its 128 KB at every frame outside a load are the unmoved run's, some frames away; --where lists the bytes at the first frame that is not. `attract` is a leg of its own: power-on, no pad, 11,400 frames. disasm/notes/load_frames_table.md.
"""
import argparse
import collections
import os
import re
import shutil
import statistics
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'build', '_load_frames')
SHARE = 346888                      # the cycles of work in a frame; a vblank's first 37 lines are 48,988 of them
Load = collections.namedtuple('Load', 'kind id f frames once own sprites ops sound added')


def read_list(path):
    out = []
    for line in open(path):
        w = line.split()
        out.append(Load(w[0], int(w[1], 16), int(w[2][1:]), *map(int, w[3:])))
    return out


def write_list(path, loads):
    with open(path, 'w') as f:
        for l in loads:
            f.write('%s %03X f%d %d %d %d %d %d %d %d\n' % (l.kind, l.id, l.f, l.frames, l.once, l.own, l.sprites, l.ops, l.sound, l.added))


def legs():
    import playthrough as pt
    rt = pt.route()
    out = {'attract': ('boot', [(0, 11400)], 0)}
    for i, l in enumerate(rt):
        if not l['oracle_only']:
            out[l['name']] = (pt.start_of(rt, i), l['pad'], pt.last_key(rt, i))
    return out


def play(exe, name, tag, leg, env):
    """One leg by the port: (its loads, its anchors, its WRAM's hash a frame, why not)."""
    import playthrough as pt
    start, pad, first = leg
    if start != 'boot' and not os.path.exists(start):
        return None, None, None, 'its start state is not here'
    os.makedirs(os.path.join(OUT, 'run'), exist_ok=True)
    tmp = tempfile.mkdtemp(prefix='%s_%s_' % (name[:24], tag), dir=os.path.join(OUT, 'run'))
    try:
        pt.FIELD, pt.TMP = os.path.abspath(exe), tmp
        os.environ['PATH'] = os.path.join(ROOT, 'build') + os.pathsep + os.environ['PATH']
        for k in ('CT_LOADLEN_PLAY', 'CT_LOADPOSTS_AT', 'CT_STATEHASH_IMAGE'):
            os.environ.pop(k, None)
        if 'image' in env:
            os.environ['CT_STATEHASH_IMAGE'] = '%d,%s' % (env['image'], os.path.join(tmp, 'image'))
        os.environ.update(CT_STATEHASH=os.path.join(tmp, 'hash'), CT_LOADLEN_LOG=os.path.join(tmp, 'list'), CT_COSTSIG='1')
        if 'list' in env:
            write_list(os.path.join(tmp, 'play'), env['list'])
            os.environ['CT_LOADLEN_PLAY'] = os.path.join(tmp, 'play')
        if 'posts' in env:
            os.environ['CT_LOADPOSTS_AT'] = str(env['posts'])
        pt.port_timeline(start, pad, first, near=True)
        if 'image' in env:
            return open(os.path.join(tmp, 'image'), 'rb').read()
        why = '' if not pt.PORT_EXIT else 'the program ended with %s %s' % (pt.PORT_EXIT, ' '.join((pt.PORT_STDERR or '').splitlines()[-1:]))
        sig = re.findall(r'(?m)^costsig: (\w+ [0-9A-F]+) f(-?\d+) clock=(\w+) rng=(\w+) party=(\w+) story=(\w+)', pt.PORT_STDOUT)
        ls = os.path.join(tmp, 'list')
        wram = {int(x.split()[0][1:]): x.split()[1] for x in open(os.path.join(tmp, 'hash'))}
        return read_list(ls) if os.path.exists(ls) else [], sig, wram, why
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


# ------------------------------------------------------------------------------------------------------------- the lists
def log_leg(job):
    exe, name, leg = job
    loads, _, _, why = play(exe, name, 'log', leg, {})
    if loads is not None:
        write_list(os.path.join(OUT, name + '.list'), loads)
    return name, loads, why


def all_lists():
    return {f[:-5]: read_list(os.path.join(OUT, f)) for f in sorted(os.listdir(OUT)) if f.endswith('.list')}


def waits(c):
    """The frames a room's or a world's work waits out (field_cost.h ct_nmi_wait_frames), less the one that is not black."""
    return c // 346886 + (c % 346886 + 18 >= 37 * 1324) - 1


def table(lists):
    """Each load against the length its place's OTHER visits give (their median): what a table made without it would say."""
    rows = collections.defaultdict(list)
    for name, ll in lists.items():
        for l in ll:
            rows[l.kind, l.id].append((name, l))
    print('kind         places  loads   frames  seen once     exact  off by 1      by 2     by 3+')
    worst, flag = [], [0, 0]
    for kind in sorted({k for k, _ in rows}):
        cycles = kind in ('room', 'world')          # (a length in cycles, the sound's time added; the others in frames)
        for apart in ((False, True) if kind == 'room' else (kind == 'world',)):     # the sprites' (the Omen's) share added as measured
            off, span, places, once = collections.Counter(), [], 0, 0
            for (k, i), got in rows.items():
                if k != kind:
                    continue
                places += 1
                span += [l.frames for _, l in got]
                once += len(got) == 1
                for j, (name, l) in enumerate(got):
                    rest = [m for n, (_, m) in enumerate(got) if n != j]
                    if not rest:
                        continue
                    if cycles:
                        mid = int(statistics.median(m.own + m.ops + (0 if apart else m.sprites) for m in rest))
                        c = mid + l.sound + (l.sprites if apart else 0)
                        d = waits(c) - l.frames
                        if kind == 'world':         # (wakes at once: the work ends inside the vblank)
                            flag[waits(c) + 1 == c // 346886 and l.once != 1 or waits(c) + 1 != c // 346886 and l.once == 1] += 1
                    else:
                        d = statistics.median_low(m.frames for m in rest) - l.frames
                    off[min(3, abs(d))] += 1
                    if abs(d) > 1 and not (kind == 'room' and apart):
                        worst.append((-abs(d), kind, i, name, l, d))
            n = max(1, sum(off.values()))
            print('%-12s %5d %6d %3d - %-3d %7d  %s%s' % (kind, places, n + once, min(span), max(span), once,
                  ''.join('%9.1f%%' % (100.0 * off[k] / n) for k in range(4)), '   (sprites added)' if kind == 'room' and apart else ''))
    print('a world that wakes at once: told right %d, wrong %d' % tuple(flag))
    for _, kind, i, name, l, d in sorted(worst, key=lambda w: w[:4])[:40]:
        print('  %s %03X in %s f%d: %d frames, the table %+d (own %d sprites %d scripts %d sound %d)' %
              (kind, i, name, l.f, l.frames, d, l.own, l.sprites, l.ops, l.sound))


def cold_room(job):
    """A room entered from room 001 on a new game's story, as a probe's change of room (CT_CHANGELOC)."""
    import subprocess
    exe, room = job
    path = os.path.join(OUT, 'run', 'cold_%03X_%d' % (room, os.getpid()))
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1', CT_LOADLEN_LOG=path,
               CT_CHANGELOC='%d,8,8,0' % room, CT_SRAM_FRESH='1', CT_SRAM=path + '.srm',
               PATH=os.path.join(ROOT, 'build') + os.pathsep + os.environ['PATH'])
    try:
        subprocess.run([exe, '--assets', 'ct_assets.dat', '--scene', '1', '--selftest', path + '.raw', '--frames', '180'], cwd=ROOT, env=env,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=120)
        return [l for l in read_list(path) if l.kind == 'room' and l.id == room][:1] if os.path.exists(path) else []
    except subprocess.TimeoutExpired:
        return []
    finally:
        for end in ('', '.srm', '.raw'):
            if os.path.exists(path + end):
                os.remove(path + end)


def kept_rooms(path):
    """The rooms a kept run of the cartridge loads: [(room, commit frame, first lit frame)]; None: a run of something else."""
    import json
    import load_cost_cmp as lc
    with open(path) as f:
        tl = json.load(f)
    if not tl or not {'loc', 'bri'} <= set(tl[0][1]):
        return None
    return [(int(loc, 16), at, lit) for loc, at, lit in lc.loads(tl) if int(loc, 16) < 0x1F0]


def cart(lists):
    """Each room's black against the cartridge's in the same leg. The kept timelines do not say which leg they are, and their keys go
    with the states they began on, so a run is known by what it does: the same rooms, left and entered within a second of ours."""
    import playthrough as pt
    runs = [os.path.join(pt.CART_CACHE, f) for f in os.listdir(pt.CART_CACHE) if f.endswith('.timeline')]
    with ProcessPoolExecutor(8) as ex:
        runs = [r for r in ex.map(kept_rooms, runs, chunksize=64) if r]
    off, far, kept, dark = collections.Counter(), [], 0, 0
    told = {False: collections.Counter(), True: collections.Counter()}
    for name, ll in lists.items():
        if name == 'cold':
            continue
        ours = {(l.id, l.f): l for l in ll if l.kind == 'room'}
        best = []
        for run in runs:
            pairs = []
            for loc, at, lit in run:
                near = [(abs(f - at), f) for i, f in ours if i == loc and abs(f - at) <= 60]
                if near:
                    pairs.append((ours[loc, min(near)[1]], lit - at - 2, at))
            if len(pairs) == len(run) and len(pairs) > len(best) and (len(pairs) > 1 or abs(pairs[0][0].f - pairs[0][2]) <= 3):
                best = pairs
        kept += bool(best)
        for l, n, at in best:
            if n - l.frames > 12:                   # (lit by a script later on: its first lit frame is not the load's end)
                dark += 1
                continue
            rest = [m for ll in lists.values() for m in ll if m is not l and (m.kind, m.id) == (l.kind, l.id)]
            for apart in told if rest else ():
                c = statistics.median(m.own + m.ops + (0 if apart else m.sprites) for m in rest) + l.sound + (l.sprites if apart else 0)
                told[apart][max(-4, min(4, waits(int(c)) - n))] += 1
            off[max(-4, min(4, l.frames - n))] += 1
            if l.frames != n:
                far.append((name, l, n, at))
    n = sum(off.values())
    show = lambda c: ', '.join('%+d: %d' % (k, c[k]) for k in sorted(c))
    print('load-frames: %d legs known among %d kept runs, %d rooms on both sides (%d more lit by a script)' % (kept, len(runs), n, dark))
    print('  our black less the cartridge\'s:            ' + show(off))
    print('  a table\'s, made without that visit:       %s\n  ...its sprites added:                     %s' % (show(told[False]), show(told[True])))
    for name, l, n, at in sorted(far, key=lambda x: -abs(x[1].frames - x[2]))[:25]:
        print('  room %03X in %s f%d: %d frames, the cartridge %d (f%d)' % (l.id, name, l.f, l.frames, n, at))


# ------------------------------------------------------------------------------------------------ one class of load moved
def moved(loads, pad, want):
    """The list with each load as long as want(load) says, and the pad with as many frames more or less inside each black."""
    out, buttons, step = [], [m for m, k in pad for _ in range(k)], 0
    for l in loads:
        n = want(l)
        d = n - l.frames if n >= 2 and l.frames > 2 + max(0, l.frames - n) else 0
        out.append(l._replace(frames=l.frames + d))
        at = l.f + step + 2
        if d > 0:
            buttons[at:at] = [buttons[min(at, len(buttons) - 1)]] * d
        elif d < 0:
            del buttons[at:at - d]
        step += d
    runs = []
    for m in buttons:
        if runs and runs[-1][0] == m:
            runs[-1][1] += 1
        else:
            runs.append([m, 1])
    return out, [tuple(r) for r in runs]


def lit(loads, wram):
    """The frames outside every load, in order."""
    dark = set()
    for l in loads:
        dark.update(range(l.f, l.f + l.frames + 1))
    return [(f, h) for f, h in sorted(wram.items()) if f > 0 and f not in dark]


def compare(a, b):
    """Two plays of a leg: their lit frames side by side. A game that waits for its music waits longer or shorter there, so where
    the memory differs the two are laid on each other again at the nearest place where it is the same for three frames."""
    (la, sa, wa, _), (lb, sb, wb, _) = a, b
    fa, fb = lit(la, wa), lit(lb, wb)
    same = differ = again = i = j = 0
    first = None
    while i < len(fa) and j < len(fb):
        if fa[i][1] == fb[j][1]:
            same += 1; i += 1; j += 1
            continue
        first = first or (fa[i][0], fb[j][0])
        key = lambda s, k: [h for _, h in s[k:k + 3]]
        at = next(((x, n - x) for n in range(1, 24) for x in range(n + 1) if len(key(fa, i + x)) == 3 and key(fa, i + x) == key(fb, j + n - x)), None)
        differ += at[0] if at else 1
        again += bool(at)
        i, j = (i + at[0], j + at[1]) if at else (i + 1, j + 1)
    order = 0
    while order < min(len(sa), len(sb)) and sa[order][0] == sb[order][0]:
        order += 1
    d = [sum(x[k] != y[k] for x, y in zip(sa[:order], sb[:order])) for k in (2, 3, 4, 5)]
    return same, differ, first, again, order, len(sa), d


def without(lists, name):
    """{room: its cycles by every visit but this leg's, its sprites left out}."""
    rows = collections.defaultdict(list)
    for k, ll in lists.items():
        for l in ll:
            if k != name and l.kind == 'room':
                rows[l.id].append(l.own + l.ops)
    return {i: int(statistics.median(v)) for i, v in rows.items()}


def bias_leg(job):
    exe, name, leg, n, kinds, posts, where, known = job
    base = play(exe, name, 'base', leg, {})
    if base[0] is None or base[3]:
        return name, None, base[3]
    if posts is not None:
        env, pad = {'posts': posts}, leg[1]
        got, count = play(exe, name, 'posts', leg, env), sum(l.kind in ('room', 'reset', 'power-on') for l in base[0])
    else:
        want = lambda l: l.frames + n if not kinds or l.kind in kinds else l.frames
        if known:                                       # (the table's own length, made without the leg's visits)
            want = lambda l: waits(known[l.id] + l.sprites + l.sound) if l.kind == 'room' and l.id in known else l.frames
        ll, pad = moved(base[0], leg[1], want)
        count = sum(x.frames != y.frames for x, y in zip(ll, base[0]))
        env = {'list': ll}
        got = play(exe, name, 'moved', (leg[0], pad, leg[2]), env)
    if got[3]:
        return name, None, got[3]
    res = compare(base, got)
    images = None
    if where and res[2]:
        images = play(exe, name, 'base', leg, {'image': res[2][0]}), play(exe, name, 'moved', (leg[0], pad, leg[2]), dict(env, image=res[2][1]))
    return name, (count,) + res + (images,), ''


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('what', choices=('log', 'rooms', 'table', 'cart', 'bias', 'posts', 'asif'))
    ap.add_argument('rest', nargs='*')
    ap.add_argument('--exe', default=os.path.join(ROOT, 'build', 'Belthasar.exe'))
    ap.add_argument('--kinds', default=''); ap.add_argument('--where', action='store_true')
    ap.add_argument('-j', type=int, default=max(2, min(14, (os.cpu_count() or 4) - 4)))
    args = sys.argv[1:]                             # (a negative length is not an option)
    o = ap.parse_args([a.replace('-', '~', 1) if re.match(r'-\d+$', a) else a for a in args])
    os.makedirs(OUT, exist_ok=True)
    if o.what == 'table':
        return table(all_lists())
    if o.what == 'cart':
        return cart(all_lists())
    if o.what == 'rooms':
        os.makedirs(os.path.join(OUT, 'run'), exist_ok=True)
        with ProcessPoolExecutor(o.j) as ex:
            got = list(ex.map(cold_room, [(os.path.abspath(o.exe), r) for r in range(0x1F0)]))
        write_list(os.path.join(OUT, 'cold.list'), [l for g in got for l in g])
        return print('load-frames: %d of %d rooms entered' % (sum(map(len, got)), 0x1F0))
    rest = [r.replace('~', '-') for r in o.rest]
    n = int(rest.pop(0)) if o.what in ('bias', 'posts') else 0
    known = legs()
    odd = [r for r in rest if r not in known]
    if odd:
        sys.exit('load-frames: no such leg: ' + ', '.join(odd))
    names = rest or list(known)
    names.sort(key=lambda k: -sum(c for _, c in known[k][1]))
    if o.what == 'log':
        with ProcessPoolExecutor(o.j) as ex:
            total = 0
            for name, loads, why in ex.map(log_leg, [(o.exe, k, known[k]) for k in names]):
                total += len(loads or ())
                if why:
                    print('load-frames: %s: %s' % (name, why))
        print('load-frames: %d legs, %d loads' % (len(names), total))
        return
    lists = all_lists()
    jobs = [(o.exe, k, known[k], n, set(filter(None, o.kinds.split(','))), n if o.what == 'posts' else None, o.where,
             without(lists, k) if o.what == 'asif' else None) for k in names]
    bad = frames = count = 0
    with ProcessPoolExecutor(o.j) as ex:
        for name, got, why in ex.map(bias_leg, jobs):
            if not got:
                bad += 1
                print('load-frames: %s NOT PLAYED: %s' % (name, why))
                continue
            k, same, differ, first, again, order, all_, d, images = got
            count += k; frames += same + differ
            bad += order != all_ or any(d)
            print('load-frames: %s: %d load(s) moved, %d frames the same, %d differ%s, met again %d; anchors %d/%d, clock %d cursor %d party %d story %d' %
                  (name, k, same, differ, ' (first f%d / f%d)' % first if first else '', again, order, all_, *d), flush=True)
            if images:
                import legs_ab
                legs_ab.print_bytes(name, first[0], *images, '', legs_ab.wram_names())
    print('load-frames: %s %+d: %d legs, %d loads moved, %d frames compared: %d leg(s) whose game is another at an anchor' % (o.what, n, len(names), count, frames, bad))


if __name__ == '__main__':
    main()
