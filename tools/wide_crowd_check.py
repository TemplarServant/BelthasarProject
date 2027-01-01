#!/usr/bin/env python3
r"""The crowd past a room's edge moves with the room's (src/app/field_wide_crowd.c, a mod: the Steam margins with the scene
adjustments): Guardia's courtroom, 01B.

    python tools/wide_crowd_check.py

The margins are the player's own Steam data, so the check draws a crowd of its own into a ct_wide.dat it writes: a flat shape at
the crowd's place, each row of another colour. The room's crowd is started by its tile records' accumulators, set off the
step they rest on, and the 16:9 picture is taken every 2 frames, with the adjustments on and off. Prints
  wide-crowd: at rest <n> pictures, <k> as without the adjustments; the room's moves on <m>, the sides' on <s>, together on <t>
  (<o> without them); <x> pixels a head's drop does not explain, <h> of the middle changed
where a side pixel may be its column's own at rest or one up to four rows over it (two heads' drops, one over the other).
"""
import os
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ctlib.workdir import run_folder  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, run_folder('_wide_crowd'))
LOC, COLS, ROWS, TOP = 0x01B, 28, 21, 20                 # (TOP: the crowd's first row, of 96; its rows are the map's 240-335)
SIDE, W, H = 71, 398, 224
CROWD_Y = 128                                            # the crowd's place in the picture, the camera at the map's bottom
# The room's records leave their rest in the trial's order (0-4, then 6-9, then 5): set on their second step, they run round to
# the first one, which holds them (its length is 0).
STARTS = ';'.join('%d:%s' % (f, ','.join('7E%04X=02' % (0x05B1 + 5 * k) for k in ks)) for f, ks in ((880, range(5)), (882, range(6, 10)), (884, (5,))))
FIRST, LAST = 870, 970                                   # (the scene's camera is down on the crowd from f850; the first box, f1000)


def margins(path):
    """A version 4 ct_wide.dat with the location's margins alone: cells of one added sheet, 6 x 6 a side."""
    sheet = bytearray(65536)
    for y in range(TOP, 96):
        for x in range(96):
            sheet[y * 256 + x] = 0x51 + (y * 5) % 15     # (palette 5, the crowd's own; five apart: a row moved is another colour)
    planes = [0] * (5 * COLS * ROWS)
    for r in range(6):
        for c in range(6):
            for col in (c, COLS - 6 + c):
                planes[(ROWS + 15 + r) * COLS + col] = 513 + r * 16 + c
    with open(path, 'wb') as f:
        f.write(b'CTWD' + struct.pack('<IIII', 4, 1, 0, 1) + bytes(sheet) + struct.pack('<HBB', LOC, COLS, ROWS)
                + struct.pack('<%dH' % len(planes), *planes) + b'\xff' * 6 + struct.pack('<HB', 0, 1)
                + struct.pack('<BH', 2, 0) + b'\0' + b'SPCL' + struct.pack('<I', 0) + b'PALS' + struct.pack('<I', 0))


def run(adjust):
    pre = os.path.join(OUT, 'on' if adjust else 'off')
    with open(pre + '.ini', 'w') as f:
        f.write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nvsync=0\nwidescreen=16:9\nsteam_margins=1\n'
                'scene_adjustments=%d\n' % adjust)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_NOAUDIO='1', CT_SETTINGS=pre + '.ini',
               CT_WIDE_DAT=os.path.join(OUT, 'wide.dat'), CT_OVERLAY_SHOT=pre + '.bmp@%d:9' % (LAST + 3),
               CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY='2', CT_WIDESHOTS_FROM=str(FIRST),
               CT_POKEWRAM_LIST=STARTS)
    subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(LOC), '--at', '16,18',
                    '--walkscript', '.:%d' % (LAST + 5)], cwd=ROOT, env=env, capture_output=True)
    pics = {}
    for k in range(FIRST, LAST + 1, 2):
        fn = '%s_f%d.raw' % (pre, k)
        if os.path.exists(fn):
            b = open(fn, 'rb').read()
            pics[k] = b[8:]
            if struct.unpack('<II', b[:8]) != (W, H):
                sys.exit('wide-crowd: a picture of %dx%d' % struct.unpack('<II', b[:8]))
    return pics



def crowd(pic, x0, x1):
    """The crowd's rows of a picture, columns x0..x1, a colour a pixel."""
    return [[pic[3 * (y * W + x):3 * (y * W + x) + 3] for x in range(x0, x1)] for y in range(CROWD_Y, H)]


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    try:
        margins(os.path.join(OUT, 'wide.dat'))
        on, off = run(1), run(0)
    finally:
        shutil.rmtree(OUT, ignore_errors=True)
    if len(on) != len(off) or len(on) < 40:
        print('wide-crowd: %d and %d pictures' % (len(on), len(off)))
        return 1
    rest = {k: crowd(off[FIRST], *k) for k in ((0, SIDE), (W - SIDE, W), (SIDE, W - SIDE))}
    left, right, room = rest
    still = same = moves = sides = both = held = odd = middle = 0
    for k in on:
        a = [crowd(on[k], *side) for side in (left, right)]
        r, s = crowd(off[k], *room) != rest[room], any(p != rest[q] for p, q in zip(a, (left, right)))
        still += not r
        same += not r and on[k] == off[k]
        moves += r
        sides += s
        both += r and s
        held += any(crowd(off[k], *q) != rest[q] for q in (left, right))
        odd += sum(px not in [rest[q][max(y - d, 0)][x] for d in range(5)]
                   for p, q in zip(a, (left, right)) for y, row in enumerate(p) for x, px in enumerate(row))
        middle += crowd(on[k], *room) != crowd(off[k], *room)
    print("wide-crowd: at rest %d pictures, %d as without the adjustments; the room's moves on %d, the sides' on %d, together on %d (%d without them); "
          "%d pixels a head's drop does not explain, %d of the middle changed" % (still, same, moves, sides, both, held, odd, middle))
    return 0


if __name__ == '__main__':
    sys.exit(main())
