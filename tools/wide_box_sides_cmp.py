#!/usr/bin/env python3
r"""The widescreen (a mod): what stands beside an open dialogue box stays on the screen.

    python tools/wide_box_sides_cmp.py

On the cartridge channel 4 takes the sprites off the screen on the box's lines, whole lines: the box is as wide as the
picture. In the widescreen there is room beside it. Location 079 (scene 121, a castle's upper rooms, with the one flag byte
$7F:00A0 = 5D its chancellor asks for), the lead at (210, 772): he turns to the chancellor and talks, the box opens at the
top, and a woman stands in the right side on its lines. Nothing else moves in the sides, so every picture from before
the box opens to after it closes must have the same sides. With "Fill the bottom lines" off and on (the box then stands
lower). Only the lines round the box are compared: a torch burns at the foot of the picture. Prints

    wide-box-sides: fill <0|1>: <n> pictures, the box in <k>; the sides change in <c> of them, <p> px at most
"""
import os
import struct
import subprocess
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
FIRST, LAST = 70, 240
LINES = 128                 # the top of the picture: the box's lines and the ones round them


def picture(path):
    b = open(path, 'rb').read()
    return struct.unpack('<II', b[:8]), b[8:]


def run(d, fill):
    ini, flags, out = (os.path.join(d, n + str(fill)) for n in ('ini', 'flags', 'w'))
    with open(ini, 'w') as f:
        f.write('[video]\nbackend=sdl\nfullscreen=0\nwindow_scale=1\nscale=fit\naspect=pixel\nfilter=nearest\n'
                'widescreen=16:9\nrender_scale=1\ninterpolation=0\nvsync=0\nfill_bottom_lines=%d\n' % fill)
    page = bytearray(0x200)
    page[0xA0] = 0x5D
    with open(flags, 'wb') as f:
        f.write(page)
    env = dict(os.environ, CT_SETTINGS=ini, CT_SRAM=os.path.join(d, 'none.srm'), SDL_VIDEODRIVER='dummy',
               SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_OVERLAY_SHOT='%s@%d:9' % (out + '.bmp', LAST),
               CT_WIDESHOTS=out, CT_WIDESHOTS_EVERY='1', CT_WIDESHOTS_FROM=str(FIRST))
    subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '121',
                    '--loadflags', flags, '--at', '210', '772', '--walkscript', 'n:60,r:10,n:10,a:4,n:116,a:4,n:100'],
                   env=env, cwd=ROOT, capture_output=True, timeout=120)
    (w, h), first = picture('%s_f%d.raw' % (out, FIRST))
    x0, x1 = (w - 256) // 2, (w - 256) // 2 + 256        # the middle's columns: the box's
    row = w * 3
    boxed = changed = most = 0
    for n in range(FIRST, LAST):
        _, p = picture('%s_f%d.raw' % (out, n))
        diff = middle = 0
        for y in range(LINES):
            a, b = first[y * row: (y + 1) * row], p[y * row: (y + 1) * row]
            if a == b:
                continue
            middle += a[x0 * 3: x1 * 3] != b[x0 * 3: x1 * 3] and a[(x0 + 8) * 3: (x0 + 40) * 3] != b[(x0 + 8) * 3: (x0 + 40) * 3]
            diff += sum(a[x * 3: x * 3 + 3] != b[x * 3: x * 3 + 3] for x in (*range(x0), *range(x1, w)))
        boxed += middle >= 60
        changed += diff > 0
        most = max(most, diff)
    print('wide-box-sides: fill %d: %d pictures, the box in %d; the sides change in %d of them, %d px at most'
          % (fill, LAST - FIRST, boxed, changed, most), flush=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        for on in (0, 1):
            run(tmp, on)
