#!/usr/bin/env python3
r"""The field's native frames between over what is composed on the map: the iris, the colour window, the caption plane, the
sprites' colour math.

    python tools/native_fx_check.py [roll] [line] [gate] [lit] [people] [moon] [disc] [circle] [fair] [burrow] [sunkeep] [epoch] [square]
                                    [margin-low] [margin-high] [margin-bg2] [margin-bg3] [omen]
                                    [margin-walk] [margin-gone] [fog] [glide]     # default: all

The native drawer (src/mods/fieldnative.c, a mod: the frames between at 60+ fps) redraws a field frame from the map's layers,
the sprites' own pixels, and the window and the captions composed over them (CtFieldNativeFx). At t = 256 and 1x it must
be the composed frame (CT_NATIVECHECK). The runs:

  roll  the staff roll's caption plane: 05B's roll from tools/caption_plane_cmp.py's seed, 1400 frames
  line  the tutorial's colour window: scene 254's line from tools/tutorial_cmp.py's seed, 380 frames
  gate  the Telepod's gate and the arrival's iris: field-scene8-gate-warp-flow's own drive, 400 frames past it
  lit   the captions and the colour window at once, the map and the sprites on the sub screen alone: scene 057's credits
        (tools/caption_plane_cmp.py 057), 900 frames
  people  the same scene with people under the letters: ending K walked to it (tools/ending_rooms_cmp.py k), the 057 part alone
  moon  window 1 on BG3 (issue #429), C0/2514's circle: BG3 stands inside it alone. `$0139` = 07 poked in loc 109, whose
        script does the same (`FF 99`), 200 frames; the player stands on the part of the moon the window hides
  disc  the same window from C0/2589 (`$0139` = 09, `FF 9A`): BG3 stands outside it alone, the rest on the sub screen.
        Poked in loc 005 from tools/field_colcircle_cmp.py's state, 500 frames: a figure walks through the circle late
  circle  window 1 on BG1 alone (issue #438), C0/264F's circle (`$0139` = 0C, `FF 9E`): BG2 stands inside it. Poked five times
        in loc 005 from the same state, 660 frames, in the widescreen: at 256 columns this drawer is not used there (BG2
        scrolls a line at a time). `FF 9E`'s own room, loc 0AC, cannot show it: its BG2 has the backdrop's colour there

and the light over the figures (issue #422), each from the start of a leg of the playthrough's route (LEGS):

  fair      050, the fair at the end of the game: the sub screen added to them and to the map (`$0BE0` = 17), no window
  burrow    08D, Frog's Burrow: the same, halved (52)
  sunkeep   147, the Sun Keep of 65,000,000 B.C.: the sub screen on them and on part of the map (13)
  epoch     179, the Epoch: a colour window, and nothing outside it (97)
  square    051, the last talk: a colour window that adds the sub screen (17), so the map takes it inside the window only

and, in the 16:9 widescreen, the Steam margins with a figure over them (issue #441) -- a margins file made here, a plain
pattern of its own (margins_file: nothing of the Steam release's):

  margin-low, -high, -bg2, -bg3   scene 27, the lead on the room's first (low, bg2) or last column, half of the figure
        past the edge, over margins on that one plane: BG1's low tiles, the high ones (over the figure), BG2's, BG3's
  omen  scene 107 (loc 06B): the row where the glow gives way to the air's band, in the room's own picture
  past-edge   what stands past the edge takes the room's colour math (margin_math): the fog halved with the void (0D3), the
        waves the sub screen adds (1D3), the fixed colour (01F); margins with no cell are none (1E1), short ones go on (149)
  margin-walk   scene 113, the lead walking off both edges, halfway between two frames: the ROM's figure against the same art
        drawn again as an art pack's, whose drawer keeps the margin under a figure by itself (walk)
  margin-gone   scene 112, the lead walking until the camera has carried a margin out of the picture, on each side: the outer
        column of the pictures at t = 0 against the frames on both sides of them (gone)

and fog: the first fight of leg 42 (0D7), whose BG3 fog drifts a pixel every 8 frames. The arena drawn from its layers is the
composed one where the frame has them, and halfway between two frames every picture has the fog at a new place (fog).
arrow: Marle's arrow in the same fight, the picture 256 wide: its line is in every picture between (arrow). void: the clouds
of 1BF past the room's edge over margins of one flat tile: no picture between is blacker than its frame (void).
glide: the arrival's iris in 071 opening and closing a pixel of radius a frame, with the swirl (a priority-0 sprite, seen inside
it alone): on the centre's row the picture at t = 0 ends where the frame before does, and at t = 128 halfway (glide).

Each prints the drawer's own counts:

  native-fx: roll: effects 1300 frames, 0 differ, 0 px (caption); every field frame 1000, 0 differ, 0 px

(the counts are printed every 100 effect frames / every 500 field frames: a run shorter than 500 has no field line)
"""
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


# case: the leg, how many of its frames, the present the comparison starts at
LEGS = {'fair': ('160_fair_farewells_the_end', 620, 0), 'burrow': ('71_melchior', 1020, 0), 'sunkeep': ('98_tyrano_lair_door', 720, 0),
        'epoch': ('128_epoch_d2', 320, 0), 'fog': ('42_arris_beyond', 730, 0), 'arrow': ('42_arris_beyond', 1360, 0), 'void': ('95_magus', 90, 0), 'square': ('160_fair_farewells_the_end', 15720, 15300)}


def leg(name):
    """The drawer's lines over the first frames of a leg."""
    import playthrough as P
    legs = P.route()
    i = P.find(legs, LEGS[name][0])
    pad, left = [], LEGS[name][1]
    for b, n in legs[i]['pad']:
        if left <= 0:
            break
        pad.append((b, min(n, left)))
        left -= n
    P.TMP = tempfile.mkdtemp(prefix='native_fx_')
    os.environ['CT_NATIVECHECK'] = '1@%d' % LEGS[name][2]
    try:
        P.port_timeline(P.start_of(legs, i), pad, P.last_key(legs, i))
        return P.PORT_STDOUT
    finally:
        shutil.rmtree(P.TMP, ignore_errors=True)


def people():
    """The drawer's lines over ending K's 057 (the pad and the start are tools/ending_rooms_cmp.py's)."""
    import ending_rooms_cmp as R
    E = R.E
    story, pokes, pad, frames, _ = R.CASES['k']
    shutil.rmtree(E.OUT, ignore_errors=True); os.makedirs(E.OUT)
    os.environ['CT_NATIVECHECK'] = '1@3560'
    try:
        E.port_run(E.cut(E.STATE, {**pokes, 0x10000: story}, 3), {}, E.pad_of(pad, frames + 20), range(0, frames + 1), {})
        with open(os.path.join(E.OUT, 'p.log'), errors='replace') as f:
            return f.read()
    finally:
        del os.environ['CT_NATIVECHECK']; shutil.rmtree(E.OUT, ignore_errors=True)


def run(argv, extra):
    env = dict(os.environ); env.update(extra)
    env.update(SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NATIVECHECK='1')
    out = subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe')] + argv, cwd=ROOT, env=env, capture_output=True,
                         text=True, errors='replace', timeout=1200).stdout
    return counts(out)


# case: scene, the lead's place, the margins' plane (docs/WIDESCREEN.md: 0 BG1's high tiles, 2 its low ones, 3 BG2's, 4 BG3's),
# the priority of the pattern's tiles, the BG3 flags (widext.h; 4: the table the Steam release draws see-through, 06B's)
MARGINS = {'margin-low': (27, 2, 47, 2, 0, 0), 'margin-high': (113, 2, 47, 0, 1, 0), 'margin-bg2': (27, 2, 47, 3, 0, 0),
           'margin-bg3': (27, 253, 47, 4, 0, 0), 'omen': (107, 128, 128, 2, 0, 4)}


def margins_file(path, loc, plane, prio, flags, w=28, h=64, cell=1, flat=0):     # (w: the room's 16 columns and six a side)
    """A ct_wide.dat (tools/steam_wide.py has the format) of one location: a chip of diagonal stripes on every cell of a plane (`flat`: of one ink)."""
    chip = bytes(flat or 1 + (x + y) // 2 % 3 for y in range(8) for x in range(8))
    planes = [0] * (5 * w * h)
    planes[plane * w * h:(plane + 1) * w * h] = [cell] * (w * h)
    if prio:                                           # (one tile everywhere would be a fill, under the sprites: field_wide.c)
        planes[plane * w * h] = cell + 1
    corner = struct.pack('<HBB', 0, 2, 4 * prio)
    with open(path, 'wb') as f:
        f.write(b'CTWD' + struct.pack('<IIII', 4, 1, 1, 0) + b'\0' + chip * 128)
        f.write(struct.pack('<HBB', loc, w, h) + struct.pack('<%dH' % len(planes), *planes))
        f.write(b'\0' + b'\xff' * 5 + struct.pack('<HH', 1, 0) + corner * 4 + struct.pack('<BB', 0, flags))


def margin(name):
    scene, x, y, plane, prio, flags = MARGINS[name]
    d = tempfile.mkdtemp(prefix='native_fx_')
    try:
        margins_file(os.path.join(d, 'wide.dat'), scene, plane, prio, flags)
        with open(os.path.join(d, 'settings.ini'), 'w') as f:
            f.write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nvsync=0\nwidescreen=16:9\nsteam_margins=1\n'
                    'interpolation=1\n')
        return run(['--assets', 'ct_assets.dat', '--scene', str(scene), '--at', str(x), str(y), '--walkscript', '.:600'],
                   {'CT_NOAUDIO': '1', 'CT_WIDE_DAT': os.path.join(d, 'wide.dat'), 'CT_SETTINGS': os.path.join(d, 'settings.ini'),
                    'CT_OVERLAY_SHOT': os.path.join(d, 'o.bmp') + '@510:9'})[1]
    finally:
        shutil.rmtree(d, ignore_errors=True)


def past_edge():
    """Pictures at frame 60 of rooms with the lead at an edge: the mean level (0-255) of the 16 columns past the room's edges
    against the 16 inside them, which the same math reaches; and two pairs of margins that must draw one picture."""
    def shot(scene, x, y, **margins):
        d = tempfile.mkdtemp(prefix='native_fx_')
        try:
            margins_file(os.path.join(d, 'wide.dat'), scene, 2, 0, 0, **margins)
            with open(os.path.join(d, 'settings.ini'), 'w') as f:
                f.write('[video]\nvsync=0\nwidescreen=16:9\nsteam_margins=%d\ninterpolation=0\n' % bool(margins))
            run(['--assets', 'ct_assets.dat', '--scene', str(scene), '--at', str(x), str(y), '--walkscript', '.:80'],
                {'CT_NOAUDIO': '1', 'CT_WIDE_DAT': os.path.join(d, 'wide.dat'), 'CT_SETTINGS': os.path.join(d, 'settings.ini'),
                 'CT_OVERLAY_SHOT': os.path.join(d, 'o.bmp') + '@63:9', 'CT_WIDESHOTS': os.path.join(d, 'r'),
                 'CT_WIDESHOTS_EVERY': '60', 'CT_WIDESHOTS_FROM': '60'})
            with open(os.path.join(d, 'r_f60.raw'), 'rb') as f:
                return f.read()
        finally:
            shutil.rmtree(d, ignore_errors=True)

    def level(pic, lo, hi):
        w, h = struct.unpack('<II', pic[:8]); side = (w - 256) // 2
        px = [pic[8 + (y * w + x) * 3 + c] for y in range(h) for k in range(lo, hi) for x in (side + k, w - 1 - side - k) for c in range(3)]
        return sum(px) / len(px)
    out = []
    for name, scene, x, y, margins in (('fog', 211, 128, 432, {}), ('waves', 467, 128, 180, {'h': 32}), ('fixed', 31, 128, 300, {'h': 27})):
        pic = shot(scene, x, y, **margins); out.append('%s %.1f past the edge, %.1f inside' % (name, level(pic, -16, 0), level(pic, 0, 16)))
    pics = [shot(481, 10, 128), shot(481, 10, 128, w=44, h=16, cell=0), shot(329, 246, 488, h=32), shot(329, 246, 488, h=31)]
    out.append('margins with no cell %s' % ('as none' if pics[0] == pics[1] else 'DIFFER from none'))
    out.append('margins one row short %s' % ('as whole ones' if pics[2] == pics[3] else 'DIFFER from whole ones'))
    return 'native-fx: past-edge: ' + '; '.join(out)


def walk():
    """The lead walks off a room's edge and back (113, both sides): the pictures halfway between two frames with the ROM's
    figures against those with the same art drawn again as an art pack's (CT_HDART), which keeps the margin under a figure
    by itself (hdraster.c hdMargin; the ROM's: CtMotFrame.under). The frames that move are counted: a still one shows nothing."""
    n = moved = off = 0
    for x, plane in ((2, 0), (253, 2)):
        d = tempfile.mkdtemp(prefix='native_fx_')
        try:
            margins_file(os.path.join(d, 'wide.dat'), 113, plane, 0, 0)
            with open(os.path.join(d, 'settings.ini'), 'w') as f:
                f.write('[video]\nvsync=0\nwidescreen=16:9\nsteam_margins=1\ninterpolation=0\nrender_scale=2\n')
            seen = []
            for art in ({}, {'CT_HDART': 'same'}):
                pre = os.path.join(d, 'u%d' % len(seen))
                run(['--assets', 'ct_assets.dat', '--scene', '113', '--at', str(x), '47', '--walkscript', '.:30,d:20,u:40,.:20'],
                    {'CT_NOAUDIO': '1', 'CT_WIDE_DAT': os.path.join(d, 'wide.dat'), 'CT_SETTINGS': os.path.join(d, 'settings.ini'),
                     'CT_OVERLAY_SHOT': os.path.join(d, 'o.bmp') + '@95:9', 'CT_OVERLAY_SHOT_SIZE': '1920x1080',
                     'CT_UPSHOTS': pre, 'CT_UPSHOTS_EVERY': '1', 'CT_UPSHOTS_T': '128', **art})
                with open(pre + '.txt') as f:
                    seen.append([ln.split()[-1] for ln in f if int(ln.split()[0][1:]) >= 60])
            n += min(map(len, seen)); off += sum(p != q for p, q in zip(*seen)); moved += sum(p != q for p, q in zip(seen[0], seen[0][1:]))
        finally:
            shutil.rmtree(d, ignore_errors=True)
    return 'native-fx: margin-walk: %d pictures between frames, %d of them new, %d differ from the art drawn again' % (n, moved, off)


def raws(pre, frames):
    out = []
    for n in frames:
        with open('%s_f%d.raw' % (pre, n), 'rb') as f:
            b = f.read()
        w, h = struct.unpack('<II', b[:8])
        out.append(np.frombuffer(b, np.uint8, w * h * 3, 8).reshape(h, w, 3).astype(int))
    return out


def gone():
    """The lead of 112 walks right by the room's left edge, and left by its right one, until the camera has carried that
    edge's margin out of the picture. Counted: the rows of the outer columns at t = 0 with a colour that neither the frame
    before nor the frame itself has at that edge."""
    crossed, off, first, last = [], 0, 5, 100
    for x, y, pad, col in ((180, 200, 'r', 0), (330, 80, 'l', -1)):
        d = tempfile.mkdtemp(prefix='native_fx_')
        try:
            margins_file(os.path.join(d, 'wide.dat'), 112, 2, 0, 0, 44)
            with open(os.path.join(d, 'settings.ini'), 'w') as f:
                f.write('[video]\nvsync=0\nwidescreen=16:9\nsteam_margins=1\ninterpolation=0\nrender_scale=2\n')
            up, frame = os.path.join(d, 'u'), os.path.join(d, 'w')
            run(['--assets', 'ct_assets.dat', '--scene', '112', '--at', str(x), str(y), '--walkscript', '.:10,%s:100' % pad],
                {'CT_NOAUDIO': '1', 'CT_WIDE_DAT': os.path.join(d, 'wide.dat'), 'CT_SETTINGS': os.path.join(d, 'settings.ini'),
                 'CT_OVERLAY_SHOT': os.path.join(d, 'o.bmp') + '@%d:9' % (last + 5), 'CT_OVERLAY_SHOT_SIZE': '1920x1080',
                 'CT_WIDESHOTS': frame, 'CT_WIDESHOTS_EVERY': '1', 'CT_WIDESHOTS_FROM': str(first - 1),
                 'CT_UPSHOTS': up, 'CT_UPSHOTS_EVERY': '0', 'CT_UPSHOTS_T': '0', 'CT_UPSHOTS_AT': ','.join(map(str, range(first, last)))})
            frames, between = raws(frame, range(first - 1, last)), raws(up, range(first, last))
        finally:
            shutil.rmtree(d, ignore_errors=True)
        art = {tuple(c) for c in frames[0][:200, col]}    # (the pattern alone stands there at first)
        margin = [sum(tuple(c) in art for c in p[:200, col]) == 200 for p in frames]
        crossed.append(sum(p and not q for p, q in zip(margin, margin[1:])))
        for before, now, half in zip(frames, frames[1:], between):
            edges = [p[:, c] for p in (before, now) for c in ((0, 1) if col == 0 else (-1, -2))]
            off += int((np.min([np.abs(half[::2, col] - e).max(1) for e in edges], 0) > 0).sum())
    return 'native-fx: margin-gone: a margin leaves the picture on the left (%d) and on the right (%d); %d rows of the outer columns off' % (
        *crossed, off)


def between(name, ini, first, last):
    """A leg's frames first..last-1 under the options `ini`, and the 4x pictures halfway before each."""
    d = tempfile.mkdtemp(prefix='native_fx_')
    try:
        with open(os.path.join(d, 'settings.ini'), 'w') as f:
            f.write('[video]\nvsync=0\ninterpolation=1\nrender_scale=4\n' + ini)
        env = {'CT_SETTINGS': os.path.join(d, 'settings.ini'), 'CT_OVERLAY_SHOT': os.path.join(d, 'o.bmp') + '@99999:9',
               'CT_UPSHOTS': os.path.join(d, 'u'), 'CT_UPSHOTS_EVERY': '0', 'CT_UPSHOTS_T': '128',
               'CT_UPSHOTS_AT': ','.join(map(str, range(first, last))), 'CT_WIDESHOTS': os.path.join(d, 'w'),
               'CT_WIDESHOTS_EVERY': '1', 'CT_WIDESHOTS_FROM': str(first), 'CT_WIDE_DAT': os.path.join(d, 'm.dat')}
        margins_file(env['CT_WIDE_DAT'], 0x1BF, 2, 0, 0, w=72, h=32, flat=1)   # (a fill: one tile, the room 60 cells wide)
        os.environ.update(env)
        try:
            leg(name)
        finally:
            for k in env:
                del os.environ[k]
        return raws(os.path.join(d, 'w'), range(first, last)), raws(os.path.join(d, 'u'), range(first, last))
    finally:
        shutil.rmtree(d, ignore_errors=True)


def arrow():
    frames, mid = between('arrow', '', 1349, 1355)
    line = lambda p: int(((p[95:180, 120:200, :2] > 150).all(2) & (p[95:180, 120:200, 2] < 80)).sum())
    f, m = [line(p) for p in frames], [line(p[2::4, 2::4]) for p in mid]
    return 'native-fx: arrow: the line in %d frames, %d of its pictures between have as much of it' % (
        sum(n > 60 for n in f), sum(a > 60 and b >= a for a, b in zip(f, m)))


def void():
    side = lambda p, k: np.concatenate([p[:, :71 * k], p[:, -71 * k:]], 1)
    n = moved = off = 0
    for a, b in zip(*between('void', 'widescreen=16:9\nsteam_margins=1\n', 70, 86)):
        a, b = np.repeat(np.repeat(side(a, 1), 4, 0), 4, 1), side(b, 4)
        n += 1; moved += (a != b).any(); off += (b.max(2) == 0).sum() > (a.max(2) == 0).sum()
    return 'native-fx: void: %d pictures between, %d with the clouds at a place of their own, %d blacker than the frame' % (n, moved, off)


def fog():
    d = tempfile.mkdtemp(prefix='native_fx_')
    first, last = 690, 720                           # (the party stands; the first fog steps of the fight are behind)
    try:
        with open(os.path.join(d, 'settings.ini'), 'w') as f:
            f.write('[video]\nvsync=0\nwidescreen=16:9\ninterpolation=1\nrender_scale=4\n')
        up = os.path.join(d, 'u')
        env = {'CT_SETTINGS': os.path.join(d, 'settings.ini'), 'CT_OVERLAY_SHOT': os.path.join(d, 'o.bmp') + '@99999:9',
               'CT_OVERLAY_SHOT_SIZE': '1920x1080', 'CT_UPSHOTS': up, 'CT_UPSHOTS_EVERY': '0', 'CT_UPSHOTS_T': '128',
               'CT_UPSHOTS_AT': ','.join(map(str, range(first, last)))}
        os.environ.update(env)
        try:
            out = leg('fog')
        finally:
            for k in env:
                del os.environ[k]
        side = [p[60 * 4:180 * 4, :60 * 4] for p in raws(up, range(first, last))]   # (the arena alone, beside the view)
        new = sum((a != b).any() for a, b in zip(side, side[1:]))
    finally:
        shutil.rmtree(d, ignore_errors=True)
    n, drawn, bad, px = re.findall(r"nativecheck-fight: (\d+) frames, (\d+) with the arena's layers, (\d+) differ, (\d+) px", out)[-1]
    return "native-fx: fog: %s frames of a fight, %s with the arena's layers, %s differ, %s px; the fog moved in %d of %d pictures between" % (
        n, drawn, bad, px, new, len(side) - 1)


def glide():
    argv, env = case('gate')
    d = tempfile.mkdtemp(prefix='native_fx_')
    runs = (range(3467, 3496), range(3617, 3646))    # ($0139 = 1 from f3464, 2 from f3616; the room bare at f3463)
    row, cols = 103, slice(95, 176)                  # ($013A / $013B = 87 / 67, radius 1F)
    try:
        seen = {}
        for t in ('0', '128'):
            pre = os.path.join(d, 'u' + t)
            run(argv, {**env, 'CT_UPSHOTS': pre, 'CT_UPSHOTS_EVERY': '0', 'CT_UPSHOTS_T': t, 'CT_SHOTS': os.path.join(d, 'f'),
                       'CT_UPSHOTS_AT': ','.join(str(n) for r in runs for n in r),
                       'CT_SHOTS_AT': ','.join(str(n) for r in runs for n in (3463, r[0] - 1, *r))})
            seen[t] = [raws(pre, r) for r in runs]
        bare = raws(os.path.join(d, 'f'), [3463])[0]
        frames = [raws(os.path.join(d, 'f'), [r[0] - 1, *r]) for r in runs]
    finally:
        shutil.rmtree(d, ignore_errors=True)

    def edge(p, k):                                  # (the disc's first and last column on that row, in pixels of the frame)
        x = np.nonzero((p[row * k + k // 2] != np.repeat(bare[row], k, 0)).any(1)[cols.start * k:cols.stop * k])[0]
        return (x[0] / k, (x[-1] + 1) / k) if len(x) else None
    out = []
    for name, fr, *mid in zip(('opening', 'closing'), frames, seen['0'], seen['128']):
        e = [edge(p, 1) for p in fr]; at0, half = [[edge(p, 4) for p in m] for m in mid]; pairs = list(zip(e, e[1:], at0, half))
        rim = sum(a is not None and (m[row * 4 + 2, (cols.start + int(a[0])) * 4 + 1] == p[row, cols.start + int(a[0])]).all()
                  for a, p, m in zip(e, fr, mid[0]))      # (the first column's own colour: the swirl's, not BG3's behind it)
        out.append('%s: %d frames, %d move the edge, %d start at the last frame\'s, %d of them in its colour, %d are halfway' % (
            name, len(pairs), sum(a != b for a, b, *_ in pairs), sum(a == z for a, b, z, h in pairs), rim,
            sum(h is not None and all(2 * v == p + q for p, q, v in zip(a, b, h)) for a, b, z, h in pairs)))
    return 'native-fx: glide: ' + '; '.join(out)


def counts(out):
    fx = re.findall(r'nativecheck-fx: (\d+) frames \(iris (\d) bg3 (\d) colour (\d) caption (\d) sprites (\d) now\), (\d+) differ, (\d+) px', out)
    al = re.findall(r'nativecheck: (\d+) frames, (\d+) differ, (\d+) px', out)
    kinds = [k for i, k in enumerate(('iris', 'BG3 window', 'colour', 'caption', 'sprites'), 1) if any(m[i] == '1' for m in fx)]
    return (fx[-1], ', '.join(kinds)) if fx else None, al[-1] if al else None


def case(name):
    if name == 'roll':
        import caption_plane_cmp as C
        return (['--assets', 'ct_assets.dat', '--scene', '91', '--loadwram', C.ensure_seed(), '--walkscript', '.:1500'],
                {'CT_AUDIO_SEEDSTATE': C.STATE, 'CT_SHOTS': os.path.join(ROOT, 'build', '_nfx'), 'CT_SHOTS_AT': '1400',
                 'CT_SHOTS_EXIT': '1'})
    if name == 'lit':
        import caption_plane_cmp as C
        return (['--assets', 'ct_assets.dat', '--scene', '91', '--loadwram', C.ensure_seed(0x57), '--walkscript', '.:1000'],
                {'CT_AUDIO_SEEDSTATE': C.STATE, 'CT_SHOTS': os.path.join(ROOT, 'build', '_nfx'), 'CT_SHOTS_AT': '950',
                 'CT_SHOTS_EXIT': '1'})
    if name in ('moon', 'disc'):
        import field_colcircle_cmp as R
        env = {'CT_POKEWRAM': '7E0139=07' if name == 'moon' else '7E0139=09', 'CT_POKEWRAM_AT': str(R.AT),
               'CT_SHOTS': os.path.join(ROOT, 'build', '_nfx'), 'CT_SHOTS_AT': '380' if name == 'moon' else '700', 'CT_SHOTS_EXIT': '1'}
        if name == 'moon':
            return ['--assets', 'ct_assets.dat', '--scene', '265', '--at', '45', '40', '--walkscript', '.:400'], env
        return (['--assets', 'ct_assets.dat', '--scene', R.SCENE, '--loadwram', R.LAKEWRAM, '--walkscript', '.:760'],
                dict(env, CT_AUDIO_SEEDSTATE=R.STATE))
    if name == 'circle':
        import field_colcircle_cmp as R
        d = os.path.join(ROOT, 'build', '_nfx_wide'); ini = os.path.join(d, 'wide.ini')
        os.makedirs(d, exist_ok=True)
        open(ini, 'w').write('[video]\nvsync=0\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=16:9\n')
        # (After a circle BG2 stays at the scroll it left, where the tilemap is not the map's: the reprojection's frames, not counted.)
        # (CT_OVERLAY_SHOT lets a hidden run take the options; its frame is never reached)
        return (['--assets', 'ct_assets.dat', '--scene', R.SCENE, '--loadwram', R.LAKEWRAM, '--walkscript', '.:680'],
                {'CT_AUDIO_SEEDSTATE': R.STATE, 'CT_SETTINGS': ini, 'CT_OVERLAY_SHOT': os.path.join(d, 'end.bmp') + '@99999:9',
                 'CT_POKEWRAM_LIST': ';'.join('%d:7E0139=0C' % f for f in (30, 150, 270, 390, 510)),
                 'CT_SHOTS': os.path.join(ROOT, 'build', '_nfx'), 'CT_SHOTS_AT': '660', 'CT_SHOTS_EXIT': '1'})
    if name == 'line':
        import tutorial_cmp as T
        _, lw = T.ensure_seed('line')
        phase = T.SEGMENTS['line'][0] % (T.PER + T.PRESS)
        return (['--assets', 'ct_assets.dat', '--scene', '254', '--loadwram', lw, '--walkscript', T.walk(400, phase)],
                {'CT_SHOTS': os.path.join(ROOT, 'build', '_nfx'), 'CT_SHOTS_AT': '380', 'CT_SHOTS_EXIT': '1'})
    chk = [c for c in json.load(open(os.path.join(ROOT, 'tools', 'regress_checks.json'), encoding='utf-8'))['checks']
           if c['name'] == 'field-scene8-gate-warp-flow'][0]
    argv = list(chk['argv'][1:]); i = argv.index('--frames'); argv[i + 1] = str(int(argv[i + 1]) + 400)
    return argv, dict(chk.get('env', {}))


OWN = {'past-edge': past_edge, 'margin-walk': walk, 'margin-gone': gone, 'fog': fog, 'glide': glide, 'arrow': arrow, 'void': void}


def main():
    for name in sys.argv[1:] or ['roll', 'line', 'gate', 'lit', 'people', 'moon', 'disc', 'circle', *LEGS, *MARGINS, 'past-edge', 'margin-walk', 'margin-gone', 'glide']:
        if name in OWN:
            print(OWN[name]()); continue
        if name in MARGINS:
            print('native-fx: %s: every field frame %s, %s differ, %s px' % (name, *(margin(name) or ('0', '?', '?')))); continue
        fx, al = counts(leg(name)) if name in LEGS else counts(people()) if name == 'people' else run(*case(name))
        tail = '; every field frame %s, %s differ, %s px' % al if al else ''
        if not fx:
            print('native-fx: %s: no native frame with an effect was checked%s' % (name, tail)); continue
        (n, *_, bad, px), kinds = fx
        print('native-fx: %s: effects %s frames, %s differ, %s px (%s)%s' % (name, n, bad, px, kinds, tail))
    return 0


if __name__ == '__main__':
    sys.exit(main())
