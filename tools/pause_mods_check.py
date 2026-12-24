#!/usr/bin/env python3
r"""The Start pause under the mods: the 16:9 widescreen and the frames between (the port alone; the mods have no cartridge).

    python tools/pause_mods_check.py [walk] [forest] [idle] [action] [victory] [--keep]     # default: all

  walk     the field, Start in the middle of a step (tools/start_pause_cmp.py's drive with the walk going on into it)
  forest   a fight in the forest, whose arena goes on past the 256 columns (GATO's does not: its sides are black)
  idle     GATO's fight, over the command row
  action   GATO's fight, Start while a blow's damage number moves
  victory  GATO's fight, Start in the cheer

Each drive runs with widescreen=16:9 at the internal scale 4, once for each moment of the slot between two frames
(CT_UPSHOTS_T = 0, 128, 256: the picture as it goes to the screen), and once for the wide picture itself (CT_WIDESHOTS).

    pause-mods: <drive>: paused f<a>-<b>: <n> frames x 3 moments, <k> pictures, last change f<c>; wide <w>: <n> frames, <k> pictures;
        half brightness: middle <d> px off, sides <d> px off of <n> lit

`pictures` counts the different ones from the pause's second frame on (its first is still between two frames): 1 = nothing moves.
Half brightness: `$2100` = B >> 1, so every pixel of the paused picture is a lit frame's (before or after) through one table of
levels, made from the 256 view's own pixels; a pixel whose level the table does not give is off.
"""
import argparse
import os
import subprocess
import sys
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import button_map_cmp as B  # noqa: E402
import start_pause_cmp as S  # noqa: E402

START = S.START
FIELD_WALK = (S.PARTY3, [('-', 20), ('left', 27), ('left+Start', 2), ('left', 40), START, ('left', 20), ('-', 20)])
FOREST = ((None, 'saves/battle_re/forest_pre_wrapped.lakewram', 19, {}),
          [('-', 60)] + [('confirm', 2), ('-', 14)] * 15 + [START, ('-', 40), START, ('-', 30)])
DRIVES = {'walk': FIELD_WALK, 'forest': FOREST, **{k: S.PLACES['fight'][k][:2] for k in ('idle', 'action', 'victory')}}
INI = '[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=16:9\nrender_scale=%d\ninterpolation=1\nvsync=0\n'


def run(name, tag, scale, extra):
    (state, seed, scene, pokes), presses = DRIVES[name]
    base = os.path.join(B.OUT, 'pm_%s_%s' % (name, tag))
    pokes = {**pokes, **{0x2993 + i: b for i, b in enumerate(bytes.fromhex(B.MAPS['factory']))}}
    if seed:
        w = bytearray(open(os.path.join(B.ROOT, seed), 'rb').read())
        o = w.index(b'RAM:131072:') + 11
    else:
        w, o = bytearray(b'#lakewram\nRAM:131072:' + B.lake.wram(os.path.join(B.ROOT, state))), 21
    for a, v in pokes.items():
        w[o + a] = v
    open(base + '.lakewram', 'wb').write(w)
    open(base + '.ini', 'w').write(INI % scale)
    seq = [(B.word(t, B.MAPS['factory']), n) for t, n in presses]
    end = sum(n for _, n in seq)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_SRAM_FRESH='1', CT_SRAM=base + '.srm',
               CT_AUDIO_LOCKSTEP='1', CT_WS_BATTLE_LEAD='1', CT_SETTINGS=base + '.ini',
               CT_FIELD_MEMMON='0407:1', CT_OVERLAY_SHOT=base + '.bmp@99999:9',   # (only for the options file to be used: CT_SHOTS_EXIT ends the run)
               CT_SHOTS=base + '_end', CT_SHOTS_AT=str(end), CT_SHOTS_EXIT='1', **extra(base))
    if state:
        env['CT_AUDIO_SEEDSTATE'] = state
    if name in S.POKES:
        env['CT_POKEWRAM_LIST'] = S.POKES[name]
    r = subprocess.run([os.path.join(B.ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(scene), '--loadwram',
                        base + '.lakewram', '--walkscript', 'n:1,' + ','.join('H%X:%d' % s for s in seq) + ',n:20'],
                       cwd=B.ROOT, env=env, capture_output=True, text=True, errors='replace', timeout=600)
    return base, r.stdout, end


def pauses(out, end):
    """The paused spans, from the play clock's own byte ($0407: FF on the field, F5 in a fight)."""
    r = B.rows(out, r'fmemmon f(\d+) loc=\w+\s+(.*)', 0, end)
    on = [f for f in sorted(r) if r[f].get(0x0407) in ('FF', 'F5')]
    return [(f, next(g for g in range(f, end + 1) if g not in on) - 1) for f in on if f - 1 not in on]


def raw(p):
    d = open(p, 'rb').read()
    w, h = (int.from_bytes(d[i:i + 4], 'little') for i in (0, 4))
    return np.frombuffer(d[8:], np.uint8).reshape(h, w, 3)


def dim(lits, dark):
    """(pixels of the middle, of the sides, that are not halved from either lit frame, the one before the pause or the one
    after it (something may step on either edge); the sides' lit pixels)."""
    lit = lits[0]
    x0 = (lit.shape[1] - 256) // 2
    seen = defaultdict(Counter)
    for a, b in zip(lit[:, x0:x0 + 256].reshape(-1), dark[:, x0:x0 + 256].reshape(-1)):
        seen[a][b] += 1
    table = np.full(256, -1)
    for a, c in seen.items():
        table[a] = c.most_common(1)[0][0]
    off = np.logical_and(*[((table[q] != dark) & (table[q] >= 0)).any(2) for q in lits])
    side = np.ones(lit.shape[1], bool)
    side[x0:x0 + 256] = False
    return int(off[:, ~side].sum()), int(off[:, side].sum()), int(lit[:, side].any(2).sum())


def one(name, keep):
    base, out, end = run(name, 'w', 1, lambda b: {'CT_WIDESHOTS': b, 'CT_WIDESHOTS_EVERY': '1', 'CT_WIDESHOTS_FROM': str(max(0, first(name) - 4))})
    hashes = []
    for t in (0, 128, 256):
        b, _, _ = run(name, 't%d' % t, 4, lambda b: {'CT_UPSHOTS': b, 'CT_UPSHOTS_EVERY': '1', 'CT_UPSHOTS_T': str(t)})
        hashes.append({int(l.split()[0][1:]): l.split()[2] for l in open(b + '.txt')})
    lines = []
    for a, z in pauses(out, end):
        fr = range(a + 1, z + 1)
        ref = [h.get(z) for h in hashes]
        moved = [f for f in fr if any(h.get(f) != q for h, q in zip(hashes, ref))]
        wide = {f: raw('%s_f%d.raw' % (base, f)) for f in range(a - 1, z + 2)}
        m, s, n = dim((wide[a - 1], wide[z + 1]), wide[z])
        lines.append('pause-mods: %s: paused f%d-%d: %d frames x 3 moments, %d pictures, last change %s; wide %d: %d pictures; half '
                     'brightness: middle %d px off, sides %d px off of %d lit' % (
                         name, a, z, len(fr), len({h.get(f) for h in hashes for f in fr}), 'f%d' % moved[-1] if moved else 'none',
                         wide[z].shape[1], len({wide[f].tobytes() for f in fr}), m, s, n))
    if not keep:
        for f in os.listdir(B.OUT):
            if f.startswith('pm_%s_' % name):
                os.remove(os.path.join(B.OUT, f))
    return lines or ['pause-mods: %s: NEVER PAUSED' % name]


def first(name):
    n = 0
    for t, k in DRIVES[name][1]:
        if 'Start' in t:
            return n
        n += k
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('drive', nargs='*')
    ap.add_argument('--keep', action='store_true', help='leave the pictures in build/')
    a = ap.parse_args()
    os.chdir(B.ROOT)
    os.makedirs(B.OUT, exist_ok=True)
    with ThreadPoolExecutor(2) as x:
        for ls in x.map(lambda d: one(d, a.keep), a.drive or DRIVES):
            print('\n'.join(ls), flush=True)


if __name__ == '__main__':
    main()
