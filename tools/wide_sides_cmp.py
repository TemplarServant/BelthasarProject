#!/usr/bin/env python3
r"""The widescreen's sides follow the view's rules (a mod): four cases.

    python tools/wide_sides_cmp.py [elder] [corner] [figure] [flee]          # default: all four

elder (issue #375): loc 032, the Elder on his sofa, once in the view and once past its right edge (Crono further left).
His head is a half of OBJ priority 3 (`$0C00,X` bits 4-5) over the sofa's priority tiles. The two pictures of him, 28 x 40:

    wide-sides: elder: in the view at x <a>, beside it at x <b>: <d> px differ

and loc 165, a book on a table left of the view with a glow of OBJ priority 1 under it, which the map covers (BG1 / BG2 beat
OBJ 0 and 1): the same 48 x 48 of the room in the sides and in the 256 view, Crono further left:

    wide-sides: glow: beside the view against the 256 picture: <d> px differ

corner: two objects of loc 165 beside the view that the edge of "The display's" picture cuts -- a reader whose feet stand in the
extra lines above, the Nu whose head reaches the lines below -- and that the ROM has not latched yet (C0/A88D: only near the 256
view): the same piece of the room in the extra lines and in the 256 view, the camera elsewhere:

    wide-sides: corner: <who>: in the extra lines against the 256 picture: <d> px differ

and scene 8, whose script has an object with no place yet (it stands at the map's (0, 0)): what is drawn there, past the room:

    wide-sides: corner: an object with no place: <d> px drawn

figure (issue #374): a BG3 figure the effect's program places stands in one place. Frog Squash (Frog's tech 7) and
Marle's iceberg (tech 5) in the forest's fight, whose view stands at the picture's left edge: over the effect's frames,
the 8 x 8 blocks right of the view that are the view's own mirrored at its edge (columns 256 + n and 255 - n), changed by
the effect in every pixel and of two colours or more; and, on one frame where the figure itself passes the edge, the
pixels the effect changed there (the figure goes on, it is not cut at the view):

    wide-sides: figure <name>: <n> pictures, <m> with the figure mirrored (most <b> blocks); f<f>: <p> px of its own beside the view

and the frog in the larger pictures, the pixels the effect changed in a part it has no business in (f1170: above the view,
the frog standing under its top; f1072: past column 384 of a 21:9 picture, where BG3's 512-column map comes round again)
or passes into (f1098: its head above the view):

    wide-sides: figure frog-squash <mod> <w>x<h>: f<f>: <p> px <where>; ...

flee (issue #371): f892 of a flee in the same fight, whose mosaic has 12-px blocks by then. In the parts of the picture that
are arena only in a mod -- beside the HUD's band (16:9), above the view and beside the band (display), over the lowered HUD
(the bottom lines filled) -- the neighbouring pixels of a row that differ inside a block, and the rows a new row of blocks
starts at. The arena beside the view, which always had its blocks, is the reference:

    wide-sides: flee <mod> <w>x<h>: <part> <s> steps inside a block, block rows at <r r ..>; ...
"""
import atexit
import concurrent.futures
import os
import shutil
import struct
import subprocess
import sys
import tempfile

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SEED = 'saves/battle_re/forest_pre_wrapped.lakewram'
# char, tech, a frame before the figure (its opening ring gone too), the effect's frames, one on which the figure passes the view's edge
FIGURES = {'frog-squash': (4, 7, 940, range(966, 1222, 4), 1138), 'iceberg': (1, 5, 772, range(780, 868, 4), 792)}
FLEE_AT, FLEE_BLOCK = 892, 12


def shots(tmp, tag, ini, frames, args, extra=None, size=None):
    """{frame: picture} of the presented frames asked for."""
    d = os.path.join(tmp, tag)
    os.makedirs(d)
    p = os.path.join(d, 's.ini')
    with open(p, 'w') as f:
        f.write('[video]\nvsync=0\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\n' + ini)
    frames = list(frames)
    step = min([b - a for a, b in zip(frames, frames[1:])] or [1])
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1', CT_SETTINGS=p,
               CT_WIDESHOTS=os.path.join(d, 'w'), CT_WIDESHOTS_EVERY=str(step), CT_WIDESHOTS_FROM=str(frames[0]),
               CT_OVERLAY_SHOT=os.path.join(d, 'end.bmp') + '@%d:9' % (frames[-1] + 2), **(extra or {}))
    if size:
        env['CT_OVERLAY_SHOT_SIZE'] = size
    subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat'] + args, cwd=ROOT, env=env,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    out = {}
    for f in frames:
        q = os.path.join(d, 'w_f%d.raw' % f)
        if os.path.exists(q):
            b = open(q, 'rb').read()
            w, h = struct.unpack('<II', b[:8])
            out[f] = np.frombuffer(b[8:8 + w * h * 3], np.uint8).reshape(h, w, 3).astype(int)
    return out


def elder(tmp):
    at = {x: shots(tmp, 'elder%d' % x, 'widescreen=16:9\n', [60], ['--scene', '50', '--at', str(x), '690']).get(60) for x in (200, 380)}
    if any(p is None for p in at.values()):
        return ['wide-sides: elder: a picture is missing']
    # The camera's distance between the two: the shift the room's own pixels agree on (the rows of its back wall).
    a, b = at[200][30:60], at[380][30:60]
    w = a.shape[1]
    s = max(range(0, 120), key=lambda k: float((a[:, k:] == b[:, :w - k]).all(2).mean()))
    x, y = 330, 60                                      # (his box beside the view: columns 330-357, rows 60-99)
    d = int((at[200][y:y + 40, x:x + 28] != at[380][y:y + 40, x - s:x - s + 28]).any(2).sum())
    out = ['wide-sides: elder: in the view at x %d, beside it at x %d: %d px differ' % (x + 14 - s, x + 14, d)]
    side = shots(tmp, 'glow-side', 'widescreen=16:9\n', [60], ['--scene', '357']).get(60)
    view = shots(tmp, 'glow-view', 'widescreen=off\n', [60], ['--scene', '357', '--at', '80', '100']).get(60)
    if side is None or view is None:
        return out + ['wide-sides: glow: a picture is missing']
    return out + ['wide-sides: glow: beside the view against the 256 picture: %d px differ'
                  % int((side[40:88, 6:54] != view[136:184, 31:79]).any(2).sum())]


def corner(tmp):
    out = []
    # who, Crono in the taller picture, the piece there (x, y, w, h), Crono in the 256 picture, the same piece's (x, y) there
    for who, at, (x, y, w, h), at2, (x2, y2) in (('the reader', ('240', '270'), (44, 0, 24, 18), ('80', '180'), (44, 57)),
                                                 ('the Nu', ('80', '100'), (190, 262, 28, 8), ('80', '250'), (190, 149))):
        tag = 'corner%s' % at[0]
        a = shots(tmp, tag, 'widescreen=display\n', [60], ['--scene', '357', '--at', *at], size='1920x1080').get(60)
        b = shots(tmp, tag + 'v', 'widescreen=off\n', [60], ['--scene', '357', '--at', *at2]).get(60)
        if a is None or b is None:
            out.append('wide-sides: corner: %s: a picture is missing' % who)
            continue
        out.append('wide-sides: corner: %s: in the extra lines against the 256 picture: %d px differ'
                   % (who, int((a[y:y + h, x:x + w] != b[y2:y2 + h, x2:x2 + w]).any(2).sum())))
    a = shots(tmp, 'corner8', 'widescreen=display\n', [60], ['--scene', '8'], size='1920x1080').get(60)
    return out + ['wide-sides: corner: an object with no place: %s'
                  % ('a picture is missing' if a is None else '%d px drawn' % int((a[:23, 90:134] != 0).any(2).sum()))]


def tech_shots(tmp, name, mod, frames):
    """The pictures of a figure's tech used in the forest's fight."""
    sys.path.insert(0, os.path.join(ROOT, 'tools'))
    import battle_ab as B
    c, k = FIGURES[name][:2]
    b = bytearray(open(os.path.join(ROOT, SEED), 'rb').read())
    o = b.index(b'RAM:131072:') + 11
    for a, v in B.tech_pokes(c, k).items():
        b[o + a] = v
    tag = name + '-' + mod.replace(':', '')
    lw = os.path.join(tmp, tag + '.lakewram')
    open(lw, 'wb').write(bytes(b))
    seq = ['n:300']                                     # the menu is up by then: Down (Tech), A, Down x k, A, A (the target)
    for x in ['d', 'a'] + ['d'] * k + ['a', 'a']:
        seq += ['%s:2' % x, 'n:10']
    seq.append('n:3000')
    return shots(tmp, tag, 'widescreen=%s\n' % mod, range(frames[0], frames[-1] + 1, 2), ['--scene', '19', '--loadwram', lw],
                 {'CT_BATTLE_SCRIPT_ABS': '1', 'CT_BATTLE_SCRIPT': ','.join(seq)}, '1920x1080' if mod == 'display' else None)


def figure(tmp, name):
    clean, frames, passes = FIGURES[name][2:]
    p = tech_shots(tmp, name, '16:9', [clean] + list(frames))
    if any(f not in p for f in [clean] + list(frames)):
        return 'wide-sides: figure %s: a picture is missing' % name
    base, n = p[clean], min(p[clean].shape[1] - 256, 256) // 8 * 8
    rows, most = 0, 0
    for f in frames:
        ch = (p[f] != base).any(2)[:208]
        side, mir = p[f][:208, 256:256 + n], p[f][:208, :256][:, ::-1][:, :n]
        same = ch[:, 256:256 + n] & ch[:, :256][:, ::-1][:, :n] & (side == mir).all(2)
        k = 0
        for y in range(0, 208, 8):
            for x in range(0, n, 8):
                q = side[y:y + 8, x:x + 8].reshape(-1, 3)
                k += bool(same[y:y + 8, x:x + 8].all() and (q != q[0]).any())
        rows += k > 0
        most = max(most, k)
    own = int((p[passes] != base).any(2)[:208, 256:].sum())
    return ('wide-sides: figure %s: %d pictures, %d with the figure mirrored (most %d blocks); f%d: %d px of its own beside the view'
            % (name, len(frames), rows, most, passes, own))


def frog(tmp, mod):
    """The frog in the two larger pictures: a frame it stands inside the view on, and in `display` one it passes the top on."""
    clean = FIGURES['frog-squash'][2]
    at = [(1072, 'right of column 384')] if mod == '21:9' else [(1098, 'above the view'), (1170, 'above the view')]
    p = tech_shots(tmp, 'frog-squash', mod, [clean, at[-1][0]])
    if any(f not in p for f in [clean] + [f for f, _ in at]):
        return 'wide-sides: figure frog-squash %s: a picture is missing' % mod
    r = []
    for f, where in at:
        ch = (p[f] != p[clean]).any(2)
        r.append('f%d: %d px %s' % (f, int((ch[:208, 384:] if mod == '21:9' else ch[:ch.shape[0] - 224]).sum()), where))
    h, w = p[clean].shape[:2]
    return 'wide-sides: figure frog-squash %s %dx%d: %s' % (mod, w, h, '; '.join(r))


def steps(p, y0, y1, cols):
    """The neighbours of a row that differ inside a block and the rows at which a new row of blocks starts, in a part."""
    n, at = 0, set()
    for x0, x1 in cols:
        q = p[y0:y1, x0:x1]
        d = (q[:, 1:] != q[:, :-1]).any(2)
        n += int(d[:, [i for i in range(x1 - x0 - 1) if (x0 + i + 1) % FLEE_BLOCK]].sum())
        at |= {y0 + 1 + int(r) for r in np.where((q[1:] != q[:-1]).any(2).any(1))[0]}
    return '%d steps inside a block, block rows at %s' % (n, ' '.join(map(str, sorted(at))) or '-')


def flee(tmp, mod):
    ini, size = {'16:9': ('widescreen=16:9\n', None), 'display': ('widescreen=display\n', '1920x1080'),
                 'filled': ('widescreen=off\nfill_bottom_lines=1\n', None)}[mod]
    p = shots(tmp, 'flee-' + mod.replace(':', ''), ini, [FLEE_AT], ['--scene', '19', '--loadwram', SEED],
              {'CT_HOLDBTN': '30@250:900', 'CT_BATTLE_SCRIPT': 'n:1400'}, size).get(FLEE_AT)
    if p is None:
        return 'wide-sides: flee %s: a picture is missing' % mod
    h, w = p.shape[:2]
    m = (w - 256) // 2                                  # (the HUD at the middle, whatever the camera)
    beside = [(0, m), (m + 256, w)]
    parts = {'16:9': [('the arena beside the view', 60, 150, [(256, w)]), ('beside the band', 160, 208, beside)],
             'display': [('above the view', 0, h - 224, [(0, w)]), ('beside the band', h - 63, h - 6, beside)],
             'filled': [('over the lowered HUD', 160, 172, [(0, 256)])]}[mod]
    return 'wide-sides: flee %s %dx%d: %s' % (mod, w, h, '; '.join('%s %s' % (nm, steps(p, a, b, c)) for nm, a, b, c in parts))


def main():
    want = sys.argv[1:] or ['elder', 'corner', 'figure', 'flee']
    if ('figure' in want or 'flee' in want) and not os.path.exists(os.path.join(ROOT, SEED)):
        print('wide-sides: SKIP, no %s (tools/fixtures.py make %s)' % (SEED, SEED)); return
    tmp = tempfile.mkdtemp(prefix='wide_sides_')
    atexit.register(shutil.rmtree, tmp, True)
    jobs = []
    with concurrent.futures.ThreadPoolExecutor(int(os.environ.get("CT_WIDE_SIDES_JOBS", "4"))) as ex:
        if 'elder' in want:
            jobs.append(ex.submit(elder, tmp))
        if 'corner' in want:
            jobs.append(ex.submit(corner, tmp))
        if 'figure' in want:
            jobs += [ex.submit(figure, tmp, n) for n in FIGURES] + [ex.submit(frog, tmp, m) for m in ('21:9', 'display')]
        if 'flee' in want:
            jobs += [ex.submit(flee, tmp, m) for m in ('16:9', 'display', 'filled')]
        for j in jobs:
            r = j.result()
            print('\n'.join(r) if isinstance(r, list) else r)


if __name__ == '__main__':
    main()
