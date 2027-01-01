#!/usr/bin/env python3
r"""A battle effect's layer in the widescreen (a mod): does it reach the sides, or stop at the view's 256 columns?

    python tools/wide_fx_cmp.py [case ...]          # default: flare

A case is a single tech cast in the forest's fight (scene 19 from saves/battle_re/forest_pre_wrapped.lakewram, a room
wider than the screen; the party and the learned techs poked as tools/battle_ab.py pokes them) with the widescreen at
16:9, and one presented frame of it (CT_WIDESHOTS). The view stands at the picture's left edge there (the camera at the
room's edge), so the seam to look at is the one at its right edge, between columns 255 and 256. Prints

    wide-fx: <case> f<N> <w>x224: seam rows <s> of <n> (inner <i>); the side's mean R G B <r g b>, the view's <r g b>

`seam rows` = the lines 8..150 where columns 255 and 256 differ by more than 24 in a channel; `inner` = the same
count between columns 253 and 254 (what a picture with no seam shows). An effect layer that stops at the view has a
seam on most lines and a side that keeps the arena's colours.

flare: Lucca's Flare (char 2, tech 7), frame 918 -- BG3's fire over the whole picture. docs/ROADMAP.md X5.

    python tools/wide_fx_cmp.py edges               # a shape whose edge crosses the view's: does it keep its form?

A window's edge is a byte, so the game cuts a shape at the view's columns 0 and 255; the sides go on with its own edges.
Two shapes, one of each kind of writer that goes past the view: Crono's Lightning 2 (its turning beams, op 97; `level`: the
frame one of them passes the horizontal) and the
Flare's opening disc (a wide circle, op 8B). Prints the lines 8..150 each lights at a column of the view and at three of
the side:

    wide-fx: edges <case> f<N>: lit lines at column 250 <a-b>, 300 <a-b>, 350 <a-b>, 390 <a-b>

A side that repeats the view's last column has the same lines at all of them.

    python tools/wide_fx_cmp.py discs               # a scatter on BG3: figures of its own in the side?

Antipode 3 (dual tech 4A) scatters its discs over the 256 columns of the screen, in a map whose other half is blank; past them the
mod scatters more (src/core/battle/battle_fxscatter.c). Prints the frames with a disc in the side past column 300 (none of the view's own gets
there), the share of the side covered next to the view's, how much of the side is the view's mirror, and the lines a disc the view's
edge cuts has at four columns:

    wide-fx: discs combo 4A: <n> frames, <a> with a disc past column 300; covered: view <v>%, side <s>%, of it the view's mirror <m>%; f<N>: lines at column 250 <a-b>, ..

    python tools/wide_fx_cmp.py past                # what else ended with the game's screen: does it go on?

In GATO's room, whose view stands in the middle of the picture. Falcon Hit's trail (op D9 keeps a line's ends at x 08..F8: a
polygon with an upright side there goes on level), the cone of enemy tech 4C and the wedge of 92 (their sides go on with their
slope, over the picture's first line too; 92's frame with no wedge leaves none), the figure tech 6D throws over the top (its line
is a byte: it came in again below, beside the view), the last ring of tech 23 (BG3's, as wide as the screen: whole), and the black past the room at 21:9 under a flash of the arena's palettes:

    wide-fx: past trail combo 47 f<N>: columns <a-b>, <n> lit of 0-<w>
    wide-fx: past cone tech 4C f<N>: lines at column 120 <a-b>, ..
    wide-fx: past wedge tech 92 f<N>: lines at column 150 <a-b>, ..; f<N> (no wedge): <p> white pixels in the sides
    wide-fx: past thrown tech 6D f<A>-<B>: <n> pictures, <k> with a figure in the lower half of the sides
    wide-fx: past closed tech 23 f<N>: <n> pixels of the ring in the view, <n> in the sides
    wide-fx: past dark tech 4C f<N> <w>x<h>: the last column's mean <v>, the room's beside it <v>

    python tools/wide_fx_cmp.py bolts               # any other figure on BG3: once?

Shock (Robo's tech 7): the bolt's pixels in the side when the view's edge cuts one, and when it stands clear of the edge:

    wide-fx: bolts f<N>: <p> pixels in the side (one per shot)

    python tools/wide_fx_cmp.py hud                 # beside the windows at the top: the arena's own lines?

Aura Whirl (dual tech 39: a ring lit by a colour ramp, a colour a line) cast twice, the battle windows at the bottom and
at the top ($EC, as the target hand moves them). Prints how many pixels beside them (columns 0-70: the camera is at the room's
edge, the windows at the picture's middle) on lines 9..55 differ, over every
fourth frame of the ring:

    wide-fx: hud combo 39: <n> frames with the ring beside the windows, <p> pixels change with the windows at the top

    python tools/wide_fx_cmp.py ring                # Aura Whirl's ring: does it leave the picture?

The game stops the ring at the limit of its own 256 columns and its hole closes it there; in the wide picture it goes on
(src/core/battle/battle_fxwide.c). Prints how thick it is on one line, by how many columns its edge moves a frame past that limit, the last
frame it is seen on, and the lines where its colour ramp breaks, there and in GATO's room (held a line lower by *Fill the
bottom lines*):

    wide-fx: ring combo 39: <a>-<b> columns thick, <s> a frame past the cap, last seen on line <y> at f<N>
    wide-fx: ring colours <room>: <k> of <n> lines broken

    python tools/wide_fx_cmp.py sprites             # a fighter past the view: drawn whole?

Falcon Hit (dual tech 47): Crono flies in from past the screen's edge. Prints the side's pixels that differ from the same
side once he is gone, in the first three columns past the view's edge and past them:

    wide-fx: sprites combo 47 f<N>: <a> pixels at columns 256-258, <b> past them

    python tools/wide_fx_cmp.py joins               # the view's first and last lines: does the effect cross them?

The forest's camera stands at the room's bottom, so the picture is held a line lower than the SNES's and its first line is one
the SNES has no records for. Lucca's Flare there, at 480 x 270 (the extra lines above) and at 398 x 224: the pictures where the
disc's red stands on the lines around the view's first one and not on it. Then Aura Whirl in Truce Canyon (scene 112: extra
lines above and below the view), its ring put in the view's middle: the colour ramp comes round every 96 lines, so a line past
the view has the ring's colour of the line 96 further in:

    wide-fx: joins flare <w>x<h>: <n> pictures with the disc over the view's first line, <p> with that line plain
    wide-fx: joins combo 39 <w>x<h>: <a> lines above the view and <b> under it with the ring, <c> of another colour than 96 lines in

    python tools/wide_fx_cmp.py combo <hex id> ...   # a dual / triple tech (39-74), every second frame of it

A combo case casts the dual or triple tech `id` (tools/battle_ab.py combo_pokes: its participants as the party, only its
learned bit) from frame 600 and grades every second frame from 600 to 1700: for each frame the seam rows less the inner
rows (the excess). Prints

    wide-fx: combo <id> <names>: <n> frames, worst excess <e> at f<N> (seam <s>), frames with excess >= 40: <k>

The 2026-12-13 survey of 39-74: every combo but 73 under 34 and no frame at 40; 73 (Marle/Lucca/Ayla) at 54 on 27
frames -- its flashes give the sides other colours than the view (docs/ROADMAP.md X5).

    python tools/wide_fx_cmp.py enemy <hex id> ...   # an enemy's own attacks and techs (00-FF), every second frame

An enemy case makes the forest fight's monsters the enemy `id` (every field object of kind 04 / 05 in the seed's
$1100 table takes the id in its $1101 byte, as tools/battle_ab.py pokes GATO's $1111: C0/0557 stages the fight's enemy
ids from them, so the fight loads that enemy's stats, AI and techs; its sprite is the field graphics with the new id's
frames, so the sides' sprites are not what is graded) and lets the party wait, so only the enemies act. It grades every
second frame from 150 to 1500 as `combo` does and counts the enemies' actions (CT_BATTLE_ASCTRACE `asc arm`, actor 3
and up). Prints

    wide-fx: enemy <id>: <n> frames, <a> action(s) <sel,...>, worst excess <e> at f<N> (seam <s>), frames with excess >= 40: <k>
"""
import atexit
import glob
import os
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_ab as B

SEED = 'saves/battle_re/forest_pre_wrapped.lakewram'
CASES = {'flare': (2, 7, 918)}                 # name: (char, its k-th tech, the presented frame)
EDGES = {'beams': (0, 4, 708, lambda r, g, b: r > 200 and g > 200 and b < 150),
         'level': (0, 4, 735, lambda r, g, b: r > 200 and g > 200 and b < 150),
         'disc': (2, 7, 964, lambda r, g, b: r > 200 and b < 100)}   # ...and what the shape lights

DISCS = (994, 1060, 1028)                      # the discs' frames, and one with a disc over the view's edge
BOLTS = (815, 845)                             # one of Shock's bolts over the view's edge, one clear of it
HUD = (940, 1012)                              # the frames of Aura Whirl's ring, and the arena still in its tint
RING, RING_ROW, RING_ON, RING_LINES = (985, 1090), 130, 1012, (1012, 1052, 3)   # frames; a line under no HUD; past the game's cap
PAST = 'saves/battle_re/gato_wait.lakewram'       # a room narrower than 21:9, the view in the middle of the picture
TRAIL, CONE, WEDGE, THROWN, RING_LAST = 1017, 515, 466, (498, 558), 568
GATO = ('saves/battle_re/gato_wait.lakewram', 6, (1206, 1226, 3))   # a room whose picture is held a line lower
SPRITES = (927, 940)                          # Crono entering at the right edge; the same side once he is in the view


def shot_of(name, c, k, frame, d):
    """The presented frame `frame` of char c's k-th tech: (w, h, pixels), or None."""
    b = bytearray(open(SEED, 'rb').read())
    o = b.index(b'RAM:131072:') + 11
    for a, v in B.tech_pokes(c, k).items():
        b[o + a] = v
    lw = os.path.join(d, name + '.lakewram')
    open(lw, 'wb').write(bytes(b))
    ini = os.path.join(d, 'wide.ini')
    open(ini, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=16:9\n')
    seq = ['n:300']                             # the menu is up by then: Down (Tech), A, Down x k, A, A (the target)
    for x in ['d', 'a'] + ['d'] * k + ['a', 'a']:
        seq += ['%s:2' % x, 'n:10']
    seq.append('n:2000')
    pre = os.path.join(d, name)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
               CT_SETTINGS=ini, CT_BATTLE_SCRIPT_ABS='1', CT_BATTLE_SCRIPT=','.join(seq),
               CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY='1', CT_WIDESHOTS_FROM=str(frame),
               CT_OVERLAY_SHOT=pre + '.bmp@%d:9' % (frame + 2))
    subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '19',
                    '--loadwram', lw], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    shot = '%s_f%d.raw' % (pre, frame)
    if not os.path.exists(shot):
        print('wide-fx: %s: no frame %d' % (name, frame)); return None
    data = open(shot, 'rb').read()
    for f in glob.glob(pre + '*'):
        os.remove(f)
    return struct.unpack('<II', data[:8]) + (data[8:],)


def run_edges(name, d):
    c, k, frame, lit = EDGES[name]
    shot = shot_of(name, c, k, frame, d)
    if not shot:
        return
    w, _, px = shot

    def lines(x):
        ys = [y for y in range(8, 151) if lit(*px[(y * w + x) * 3:(y * w + x) * 3 + 3])]
        return '%d-%d' % (ys[0], ys[-1]) if ys else 'none'
    print('wide-fx: edges %s f%d: lit lines at column 250 %s, 300 %s, 350 %s, 390 %s'
          % ((name, frame) + tuple(lines(x) for x in (250, 300, 350, 390))), flush=True)


def run(name, d):
    c, k, frame = CASES[name]
    shot = shot_of(name, c, k, frame, d)
    if not shot:
        return
    w, h, px = shot

    def at(x, y):
        i = (y * w + x) * 3
        return px[i], px[i + 1], px[i + 2]

    def jump(xa, xb):
        return sum(1 for y in range(8, 151) if max(abs(p - q) for p, q in zip(at(xa, y), at(xb, y))) > 24)

    def mean(x0, x1):
        n = (x1 - x0) * 143
        return tuple(sum(at(x, y)[ch] for y in range(8, 151) for x in range(x0, x1)) // n for ch in range(3))
    print('wide-fx: %s f%d %dx%d: seam rows %d of 143 (inner %d); the side\'s mean R G B %d %d %d, the view\'s %d %d %d'
          % ((name, frame, w, h, jump(255, 256), jump(253, 254)) + mean(256, w) + mean(0, 256)))


def seam_excess(px, w):
    def jump(xa, xb):
        n = 0
        for y in range(8, 151):
            i, j = (y * w + xa) * 3, (y * w + xb) * 3
            if max(abs(px[i] - px[j]), abs(px[i + 1] - px[j + 1]), abs(px[i + 2] - px[j + 2])) > 24:
                n += 1
        return n
    s = jump(255, 256)
    return s - jump(253, 254), s


def combo_frames(t, d, name, first, last, every, wait=600, extra=None, more='', seed=SEED, scene=19, walk=()):
    """The dual / triple tech `t` cast from frame `wait`: {frame: (w, pixels)} of the frames first..last."""
    b = bytearray(open(seed, 'rb').read())
    o = b.index(b'RAM:131072:') + 11
    for a, v in B.combo_pokes(t).items():
        b[o + a] = v
    lw = os.path.join(d, name + '.lakewram')
    open(lw, 'wb').write(bytes(b))
    ini = os.path.join(d, 'wide.ini')
    open(ini, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=16:9\n' + more)
    seq = ['n:%d' % wait]
    for x in ['d', 'a'] + ['d'] * 8 + ['a', 'a']:
        seq += ['%s:2' % x, 'n:10']
    seq.append('n:3000')
    pre = os.path.join(d, name)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
               CT_SETTINGS=ini, CT_BATTLE_SCRIPT_ABS='1', CT_BATTLE_SCRIPT=','.join(seq),
               CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY=str(every), CT_WIDESHOTS_FROM=str(first),
               CT_OVERLAY_SHOT=pre + '.bmp@%d:9' % (last + 1), **(extra or {}))
    subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(scene),
                    '--loadwram', lw, *walk], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    res = {}
    for f in glob.glob(pre + '_f*.raw'):
        data = open(f, 'rb').read()
        res[int(f.rsplit('_f', 1)[1][:-4])] = (struct.unpack('<II', data[:8])[0], data[8:])
    for f in glob.glob(pre + '*'):
        os.remove(f)
    return res


def side_changes(a, b, x0, x1, y0, y1):
    """The pixels of columns x0..x1-1, lines y0..y1-1 whose colour differs between two frames by more than 8."""
    w, p = a
    q = b[1]
    return sum(1 for y in range(y0, y1) for x in range(x0, min(x1, w))
               if max(abs(p[(y * w + x) * 3 + k] - q[(y * w + x) * 3 + k]) for k in range(3)) > 8)


def run_hud(d):
    ec = lambda v: {'CT_POKEWRAM_LIST': '650:00EC=%02X' % v}
    low, top = (combo_frames(0x39, d, 'hud%d' % v, HUD[0], HUD[1], 4, extra=ec(v)) for v in (1, 0))
    still = low.get(HUD[1])
    ring = [n for n in sorted(set(low) & set(top)) if side_changes(low[n], still, 0, 71, 9, 56) > 50]
    print('wide-fx: hud combo 39: %d frames with the ring beside the windows, %d pixels change with the windows at the top'
          % (len(ring), sum(side_changes(low[n], top[n], 0, 71, 9, 56) for n in ring)), flush=True)


def ring_runs(w, px, y):
    """The runs of 10 columns and more of one colour of the ramp (one of the three at the most) on line y: (first, last, colour)."""
    runs, x = [], 0
    while x < w:
        c, x0 = px[(y * w + x) * 3:(y * w + x) * 3 + 3], x
        while x < w and px[(y * w + x) * 3:(y * w + x) * 3 + 3] == c:
            x += 1
        if x - x0 >= 10 and sum(1 for v in c if v > 7) <= 1:
            runs.append((x0, x - 1, [v >> 3 for v in c]))
    return runs


def run_ring(d):
    f = combo_frames(0x39, d, 'ring', RING[0], RING[1], 1, more='fill_bottom_lines=1\n')
    if len(f) < RING[1] - RING[0]:
        print('wide-fx: ring: no frames'); return
    right = {n: ring_runs(w, px, RING_ROW)[-1:] for n, (w, px) in f.items()}
    width = [r[0][1] - r[0][0] + 1 for n, r in right.items() if r and r[0][1] < f[n][0] - 1]
    steps = [right[n + 1][0][1] - right[n][0][1] for n in range(RING_ON, RING[1]) if right.get(n) and right.get(n + 1)
             and right[n + 1][0][1] < f[n + 1][0] - 1]
    print('wide-fx: ring combo 39: %d-%d columns thick, %s a frame past the cap, last seen on line %d at f%d'
          % (min(width), max(width), '/'.join(map(str, sorted(set(steps)))), RING_ROW, max(n for n in right if right[n])), flush=True)
    ring_colours('forest', f, RING_LINES)
    f = combo_frames(0x39, d, 'gato', GATO[2][0], GATO[2][1], 1, more='fill_bottom_lines=1\nsteam_margins=1\n', seed=GATO[0], scene=GATO[1],
                     walk=('--walkscript', 'a:8'))
    ring_colours('GATO', f, GATO[2])


def ring_colours(name, f, frames):
    """Down the picture the ramp goes on by two steps a line, over the first line and beside the HUD too: the lines past the HUD's
    right edge where it jumps (by more than two lines' worth: the game's cut at line 64 while the ramp turns), stands for four, or
    is missing from the first line."""
    seen = broken = 0
    for n in range(*frames):
        w, px = f[n]; was = []
        for y in range(224):
            r = [q for q in ring_runs(w, px, y) if q[0] >= 330]
            if not r:
                was = []; continue
            c = r[-1][2]
            if was:
                seen += 1
                broken += y == 2 and len(was) == 1             # (none on the first line, over two that have it)
                broken += max(abs(a - b) for a, b in zip(c, was[-1])) > 4 or (len(was) > 2 and all(v == c for v in was[-3:]))
            was.append(c)
    print('wide-fx: ring colours %s: %d of %d lines broken' % (name, broken, seen), flush=True)


def run_sprites(d):
    at, gone = SPRITES
    f = combo_frames(0x47, d, 'spr', at, gone, gone - at)
    if at not in f or gone not in f:
        print('wide-fx: sprites: no frames'); return
    print('wide-fx: sprites combo 47 f%d: %d pixels at columns 256-258, %d past them'
          % (at, side_changes(f[at], f[gone], 256, 259, 8, 151), side_changes(f[at], f[gone], 259, 400, 8, 151)), flush=True)


def display_shots(d, name, scene, seed, pokes, downs, wait, at, wide, walk=None, extra=None, more=''):
    """The cast's presented pictures at the frames `at` (a range), as numpy arrays by frame."""
    import numpy as np
    b = bytearray(open(seed, 'rb').read())
    o = b.index(b'RAM:131072:') + 11
    for a, v in pokes.items():
        b[o + a] = v
    lw, ini, pre = (os.path.join(d, name + x) for x in ('.lakewram', '.ini', ''))
    open(lw, 'wb').write(bytes(b))
    open(ini, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nvsync=0\ninterpolation=0\n'
                         'fill_bottom_lines=1\nextra_lines_past_edge=sides\nwidescreen=%s\n' % wide + more)
    seq = ['n:%d' % wait]
    for x in ['d', 'a'] + ['d'] * downs + ['a', 'a']:
        seq += ['%s:2' % x, 'n:10']
    seq.append('n:3000')
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1', CT_SETTINGS=ini,
               CT_BATTLE_SCRIPT_ABS='1', CT_BATTLE_SCRIPT=','.join(seq), CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY=str(at.step),
               CT_WIDESHOTS_FROM=str(at.start), CT_OVERLAY_SHOT=pre + '.bmp@%d:9' % (at.stop + 1))
    env.update(extra or {})
    if wide == 'display':
        env['CT_OVERLAY_SHOT_SIZE'] = '1920x1080'
    subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(scene), '--loadwram', lw]
                   + (['--walkscript', walk] if walk else []), env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    res = {}
    for f in glob.glob(pre + '_f*.raw'):
        data = open(f, 'rb').read()
        w, h = struct.unpack('<II', data[:8])
        res[int(f.rsplit('_f', 1)[1][:-4])] = np.frombuffer(data[8:], np.uint8).reshape(h, w, 3).astype(int)
        os.remove(f)
    return res


def past_shots(d, name, tech, at, wide):
    """GATO's room, the picture's frames `at`: a dual tech ('c47'), or GATO's turn with the enemy tech ('e4C'; his script at CC/A780)."""
    if tech[0] == 'c':
        b, extra = B.combo_pokes(int(tech[1:], 16)), {}
        seq = ['n:420']
        for x in ['d', 'a'] + ['d'] * 8 + ['a', 'a']:
            seq += ['%s:2' % x, 'n:10']
        extra['CT_BATTLE_SCRIPT'] = ','.join(seq + ['n:3000'])
    else:
        b = B.pokes_for([0, 1, 2])
        for c in range(7):                         # (the party's HP and its maximum 999: it stands through the turns)
            for k, v in zip((3, 4, 5, 6), (0xE7, 3, 0xE7, 3)):
                b[0x2600 + c * 0x50 + k] = v
        extra = dict(CT_BATTLE_SCRIPT='n:4000', CT_ROM_MEMPATCH='CA780=02%s05000000FEFFFF' % tech[1:])
    return display_shots(d, name, 6, PAST, b, 0, 0, at, wide, 'a:8', extra,
                         'steam_margins=1\n\n[timing]\nsync=free\ninstant_sound_uploads=1\n')


def run_past(d):
    import numpy as np

    def runs(on):                                  # the lines of a column that are lit
        ys = np.flatnonzero(on)
        return '%d-%d' % (ys[0], ys[-1]) if len(ys) else 'none'
    p = past_shots(d, 'trail', 'c47', range(TRAIL, TRAIL + 1), '16:9').get(TRAIL)
    if p is None:
        print('wide-fx: past trail: no frame')
    else:
        blue = (p[:, :, 2] > 200) & (p[:, :, 0] < 40) & (p[:, :, 1] < 40)
        xs = np.flatnonzero(blue[int(blue.sum(1).argmax())])
        print('wide-fx: past trail combo 47 f%d: columns %s of 0-%d'
              % (TRAIL, '%d-%d, %d lit' % (xs[0], xs[-1], len(xs)) if len(xs) else 'none', p.shape[1] - 1), flush=True)
    p = past_shots(d, 'cone', 'e4C', range(CONE, CONE + 1), '16:9').get(CONE)
    if p is None:
        print('wide-fx: past cone: no frame')
    else:
        print('wide-fx: past cone tech 4C f%d: lines at column %s'
              % (CONE, ', '.join('%d %s' % (x, runs((p[:, x] >= 248).all(1))) for x in (120, 72, 40, 1))), flush=True)
    f = past_shots(d, 'wedge', 'e92', range(WEDGE, WEDGE + 29, 14), 'display')
    if len(f) < 3:
        print('wide-fx: past wedge: no frames')
    else:
        print('wide-fx: past wedge tech 92 f%d: lines at column %s; f%d (no wedge): %d white pixels in the sides'
              % (WEDGE, ', '.join('%d %s' % (x, runs((f[WEDGE][:120, x] >= 240).all(1))) for x in (150, 112, 80, 40)), WEDGE + 28,
                 (f[WEDGE + 28][:60, :110] >= 200).all(2).sum()), flush=True)
    f = past_shots(d, 'thrown', 'e6D', range(THROWN[0], THROWN[1] + 1, 6), '16:9')
    if len(f) < 3:
        print('wide-fx: past thrown: no frames')
    else:
        still = np.median(np.stack(list(f.values())), 0)
        low = [int((abs(q - still).max(2) > 24)[112:, np.r_[0:71, 327:398]].sum()) for q in f.values()]
        print('wide-fx: past thrown tech 6D f%d-%d: %d pictures, %d with a figure in the lower half of the sides'
              % (THROWN[0], THROWN[1], len(low), sum(v > 8 for v in low)), flush=True)
    p = past_shots(d, 'closed', 'e23', range(RING_LAST, RING_LAST + 1), '16:9').get(RING_LAST)
    if p is None:
        print('wide-fx: past closed: no frame')
    else:
        blue = p[:, :, 2] > p[:, :, 0] + 40
        print('wide-fx: past closed tech 23 f%d: %s pixels of the ring in the view, %d in the sides'
              % (RING_LAST, 'over 5000' if blue[:, 71:327].sum() > 5000 else blue[:, 71:327].sum(), blue[:, np.r_[0:71, 327:398]].sum()), flush=True)
    p = past_shots(d, 'dark', 'e4C', range(CONE - 6, CONE - 5), '21:9').get(CONE - 6)
    if p is None:
        print('wide-fx: past dark: no frame')
    else:
        print('wide-fx: past dark tech 4C f%d %dx%d: the last column\'s mean %d, the room\'s beside it %d'
              % (CONE - 6, p.shape[1], p.shape[0], p[:, -1].mean(), p[:, -80:-60].mean()), flush=True)


CANYON = 'saves/battle_re/loc070_imps_roly_pre.lakewram'


def still_of(pics):
    return pics[min(pics)]


def run_joins(d):
    import numpy as np
    for wide in ('display', '16:9'):
        pics = display_shots(d, 'join', 19, SEED, B.tech_pokes(2, 7), 7, 300, range(860, 1010, 2), wide)
        still = pics[min(pics)]
        h, w = still.shape[:2]
        y = h - 224                                # (the view at the picture's bottom, the camera at the room's)
        n = plain = 0
        for p in pics.values():
            red = (p - still)[:, :, 0] - (p - still)[:, :, 1] > 16
            by = red[y + 1:y + 3].all(0) & (red[y - 1] if y else True)
            if by.sum() < 40:                      # (at 224 lines nothing stands above: a disc whose top is lower is narrow)
                continue
            n += 1
            plain += int(red[y][by].sum() < by.sum() // 2)
        print('wide-fx: joins flare %dx%d: %d pictures with the disc over the view\'s first line, %d with that line plain'
              % (w, h, n, plain), flush=True)
    # (Frog Squash: its body's colours come from the ramp, whose first entries set one channel each: the game's own first lines
    #  hold the last picture's until then, a band under the lines a mod shows over them)
    for wide in ('display', '16:9'):
        pics = display_shots(d, 'squash', 19, SEED, B.tech_pokes(4, 7), 7, 300, range(920, 1074), wide)
        n = band = 0
        for p in pics.values():
            h, w = p.shape[:2]
            y = h - 224
            up, first, under = p[y], p[y + 1], p[y + 6]
            body = (abs(up - under).max(1) < 64) & (abs(up - still_of(pics)[y]).max(1) > 32)
            if body.sum() < 40:
                continue
            n += 1
            band += int((abs(first - up).max(1)[body] > 96).sum() >= 24)
        print('wide-fx: joins frog %dx%d: %d pictures with the frog over the view\'s first line, %d with a band under it'
              % (w, h, n, band), flush=True)
    # (the ring's centre: the bound points $5DA0, which op AB takes; from f798 the ramp turns, and the game's own lines over its
    #  cut at line 64 are a record behind the ones below)
    mid = {'CT_POKEWRAM_LIST': ';'.join('%d:5DA0=80,5DA1=90,5DA2=80,5DA3=90' % n for n in range(690, 760))}
    pics = display_shots(d, 'ring', 112, CANYON, B.combo_pokes(0x39), 8, 250, range(736, 800, 6), 'display', 'd:60', mid)
    h, w = next(iter(pics.values())).shape[:2]
    top = (h - 224) // 2
    lines = [set(), set()]
    other = set()

    def ring(p, y):                                # the ring's colour on a line: the ramp's, two channels black at least
        q = p[y][(np.sort(p[y], 1)[:, 1] == 0)]
        c, k = np.unique(q, axis=0, return_counts=True) if len(q) else ([], [0])
        return tuple(int(v) for v in c[k.argmax()]) if max(k) >= 12 else None
    for p in pics.values():
        for y in list(range(0, top)) + list(range(top + 224, h)):
            a, b = ring(p, y), ring(p, y + 96 if y < top else y - 96)
            if a is None or b is None:
                continue
            lines[y >= top].add(y)
            if a != b:
                other.add(y)
    print('wide-fx: joins combo 39 %dx%d: %d lines above the view and %d under it with the ring, %d of another colour than 96 lines in'
          % (w, h, len(lines[0]), len(lines[1]), len(other)), flush=True)


def run_discs(d):
    first, last, at = DISCS
    f = combo_frames(0x4A, d, 'discs', first, last, 2)
    if at not in f:
        print('wide-fx: discs: no frame %d' % at); return

    def disc(n, x, y):
        w, p = f[n]
        r, g, b = p[(y * w + x) * 3:(y * w + x) * 3 + 3]
        return r > 240 and g > 240 and 180 < b < 230

    def lines(x):
        ys = [y for y in range(0, 174) if disc(at, x, y)]
        return '%d-%d' % (ys[0], ys[-1]) if ys else 'none'
    lit = {n: {(x, y) for x in range(f[n][0]) for y in range(174) if disc(n, x, y)} for n in f}
    side = {n: {(x, y) for x, y in v if x >= 256} for n, v in lit.items()}
    ns, nv = sum(map(len, side.values())), sum(map(len, lit.values()))
    mirror = sum((511 - x, y) in lit[n] for n, v in side.items() for x, y in v)
    wide = f[at][0] - 256
    print('wide-fx: discs combo 4A: %d frames, %d with a disc past column 300; covered: view %d%%, side %d%%, of it the view\'s mirror %d%%; '
          'f%d: lines at column 250 %s, 256 %s, 264 %s, 280 %s'
          % ((len(f), sum(any(x > 300 for x, _ in v) for v in side.values()), 100 * (nv - ns) // (len(f) * 256 * 174),
              100 * ns // (len(f) * wide * 174), 100 * mirror // max(ns, 1), at)
             + tuple(lines(x) for x in (250, 256, 264, 280))), flush=True)


def run_bolts(d):
    for at in BOLTS:
        shot = shot_of('bolts', 3, 7, at, d)
        if not shot:
            return
        w, _, px = shot
        lit = sum(px[i + 1] > 160 and px[i + 2] > 200 for y in range(150) for i in range((y * w + 256) * 3, (y * w + w) * 3, 3))
        print('wide-fx: bolts f%d: %d pixels in the side' % (at, lit), flush=True)


def run_combo(t, d, wait=600, span=1100, every=2):
    b = bytearray(open(SEED, 'rb').read())
    o = b.index(b'RAM:131072:') + 11
    for a, v in B.combo_pokes(t).items():
        b[o + a] = v
    lw = os.path.join(d, 'combo.lakewram')
    open(lw, 'wb').write(bytes(b))
    ini = os.path.join(d, 'wide.ini')
    open(ini, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=16:9\n')
    seq = ['n:%d' % wait]                      # Down (Comb), A, eight Downs (the singles), A (the combo), A (the target)
    for x in ['d', 'a'] + ['d'] * 8 + ['a', 'a']:
        seq += ['%s:2' % x, 'n:10']
    seq.append('n:3000')
    pre = os.path.join(d, 'combo')
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
               CT_SETTINGS=ini, CT_BATTLE_SCRIPT_ABS='1', CT_BATTLE_SCRIPT=','.join(seq),
               CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY=str(every), CT_WIDESHOTS_FROM=str(wait),
               CT_OVERLAY_SHOT=pre + '.bmp@%d:9' % (wait + span))
    subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '19',
                    '--loadwram', lw], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=900)
    res = []
    for f in glob.glob(pre + '_f*.raw'):
        data = open(f, 'rb').read()
        w, _ = struct.unpack('<II', data[:8])
        e, s = seam_excess(data[8:], w)
        res.append((e, int(f.rsplit('_f', 1)[1][:-4]), s))
    for f in glob.glob(pre + '*'):
        os.remove(f)
    names = '/'.join(B.CHARS[c] for c in B.COMBO_GROUP[t])
    if not res:
        print('wide-fx: combo %02X %s: no frames' % (t, names)); return
    res.sort(reverse=True)
    print('wide-fx: combo %02X %s: %d frames, worst excess %d at f%d (seam %d), frames with excess >= 40: %d'
          % (t, names, len(res), res[0][0], res[0][1], res[0][2], sum(1 for r in res if r[0] >= 40)), flush=True)


def run_enemy(eid, d, start=150, end=1500, every=2):
    b = bytearray(open(SEED, 'rb').read())
    o = b.index(b'RAM:131072:') + 11
    for i in range(0x40):
        if b[o + 0x1100 + 2 * i] in (4, 5):
            b[o + 0x1101 + 2 * i] = eid
    lw = os.path.join(d, 'enemy.lakewram')
    open(lw, 'wb').write(bytes(b))
    ini = os.path.join(d, 'wide.ini')
    open(ini, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=16:9\n')
    pre = os.path.join(d, 'enemy')
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
               CT_SETTINGS=ini, CT_BATTLE_SCRIPT_ABS='1', CT_BATTLE_SCRIPT='n:%d' % (end + 100), CT_BATTLE_ASCTRACE='1',
               CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY=str(every), CT_WIDESHOTS_FROM=str(start),
               CT_OVERLAY_SHOT=pre + '.bmp@%d:9' % end)
    r = subprocess.run([os.path.abspath('build/Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '19',
                        '--loadwram', lw], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=900)
    acts = []
    for line in r.stdout.decode('latin-1').splitlines():
        if line.startswith('asc arm ') and ' actor=' in line:
            f = dict(kv.split('=', 1) for kv in line.split() if '=' in kv)
            if int(f['actor']) >= 3:
                acts.append(f['sel'])
    res = []
    for f in glob.glob(pre + '_f*.raw'):
        data = open(f, 'rb').read()
        w, _ = struct.unpack('<II', data[:8])
        e, s = seam_excess(data[8:], w)
        res.append((e, int(f.rsplit('_f', 1)[1][:-4]), s))
    for f in glob.glob(pre + '*'):
        os.remove(f)
    if not res:
        print('wide-fx: enemy %02X: no frames' % eid, flush=True); return
    res.sort(reverse=True)
    print('wide-fx: enemy %02X: %d frames, %d action(s) %s, worst excess %d at f%d (seam %d), frames with excess >= 40: %d'
          % (eid, len(res), len(acts), ','.join(sorted(set(acts))) or '-', res[0][0], res[0][1], res[0][2],
             sum(1 for r in res if r[0] >= 40)), flush=True)


def main():
    d = tempfile.mkdtemp(prefix='ct_widefx_')
    atexit.register(shutil.rmtree, d, True)   # the pictures and settings are read here, never kept
    if sys.argv[1:2] == ['combo']:
        for a in sys.argv[2:] or ['%02X' % t for t in range(0x39, 0x75)]:
            run_combo(int(a, 16), d)
        return 0
    if sys.argv[1:2] == ['enemy']:
        for a in sys.argv[2:] or ['%02X' % t for t in range(0x00, 0x100)]:
            run_enemy(int(a, 16), d)
        return 0
    if sys.argv[1:2] == ['hud']:
        run_hud(d)
        return 0
    if sys.argv[1:2] == ['ring']:
        run_ring(d)
        return 0
    if sys.argv[1:2] == ['joins']:
        run_joins(d)
        return 0
    if sys.argv[1:2] == ['discs']:
        run_discs(d)
        return 0
    if sys.argv[1:2] == ['past']:
        run_past(d)
        return 0
    if sys.argv[1:2] == ['bolts']:
        run_bolts(d)
        return 0
    if sys.argv[1:2] == ['sprites']:
        run_sprites(d)
        return 0
    if sys.argv[1:2] == ['edges']:
        for name in sys.argv[2:] or list(EDGES):
            run_edges(name, d)
        return 0
    for name in sys.argv[1:] or ['flare']:
        run(name, d)
    return 0


if __name__ == '__main__':
    sys.exit(main())
