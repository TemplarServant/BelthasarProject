#!/usr/bin/env python3
r"""The widescreen (a mod) at the attract's Zombor (loc 087): two of its sides' defects, in one run of the demo.

    python tools/wide_attract_087_cmp.py

The attract from power-on (`--scene 433`) with the widescreen at 16:9, to its frame 9636. Prints

    wide-087: Zombor entering by the left side f9040-f9110: <n> pops of obj11/obj12
    wide-087: the fight's shake f9628-f9634, the left side's columns 4-70 against f9627 moved by the shake: <k> px off

1. Zombor (torso obj11, legs obj12) walks in by the left side while the camera pans to him. The ROM latches him two tiles
   before the view's edge with no frame ($0F01,X = FF, C0/A902) and draws the torso a frame later and the legs 14 frames
   later (the anim drain's deadline); the sides now hold what they drew until the ROM draws it. CT_WIDEPOP's
   appear / vanish events for the two objects: 0 when the sides hold them.
2. After the Ice Sword the arena shakes 1-2 px across. The fight's tilemap ring keeps the VRAM's cells past the view only
   on the side the shake moves the view towards; the other side's are columns the tilemap has not streamed (the bridge's
   far end), which the sides showed as a 1-2 px stripe -- at x 69-70 with the Steam margins, 44-46 without them (this
   run). Each frame's left side (columns 4-70, rows 60-160; before the hit's flash) is set against f9627's moved by that
   frame's shift (the one that fits it best): 0 px off.
"""
import atexit
import glob
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'build', 'Belthasar.exe')
REF, SHAKE = 9627, range(9628, 9635)


def load(p):
    d = open(p, 'rb').read()
    w, h = struct.unpack('<II', d[:8])
    return w, d[8:]


def main():
    d = tempfile.mkdtemp(prefix='ct_wide087_')
    atexit.register(shutil.rmtree, d, True)   # the pictures and settings are read here, never kept
    ini = os.path.join(d, 'wide.ini')
    open(ini, 'w').write('[video]\nwindow_scale=1\nscale=integer\naspect=pixel\nfilter=nearest\nwidescreen=16:9\n')
    pre = os.path.join(d, 'w')
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1',
               CT_SETTINGS=ini, CT_WIDEPOP='1', CT_WIDESHOTS=pre, CT_WIDESHOTS_EVERY='1', CT_WIDESHOTS_FROM=str(REF),
               CT_OVERLAY_SHOT=pre + '.bmp@%d:9' % (SHAKE[-1] + 2))
    env.pop('CT_WIDE_DAT', None)
    out = subprocess.run([EXE, '--assets', 'ct_assets.dat', '--scene', '433'], cwd=ROOT, env=env, capture_output=True,
                         text=True, errors='replace', timeout=900).stdout
    pops = 0
    for m in re.finditer(r'^widepop: f(\d+) loc=087 obj(\d+) (appear|vanish)', out, re.M):
        if 9040 <= int(m.group(1)) <= 9110 and m.group(2) in ('11', '12'):
            pops += 1
    print('wide-087: Zombor entering by the left side f9040-f9110: %d pops of obj11/obj12' % pops)
    if not all(os.path.exists('%s_f%d.raw' % (pre, f)) for f in [REF] + list(SHAKE)):
        print('wide-087: no wide frames f%d-f%d' % (REF, SHAKE[-1])); return
    w, R = load('%s_f%d.raw' % (pre, REF))

    def px(P, x, y):
        i = (y * w + x) * 3
        return P[i:i + 3]

    off = 0
    for f in SHAKE:
        _, P = load('%s_f%d.raw' % (pre, f))
        err = {s: sum(px(P, x, y) != px(R, x + s, y) for y in range(60, 160, 4) for x in range(4, 71)) for s in range(-3, 4)}
        s = min(err, key=err.get)
        off += sum(px(P, x, y) != px(R, x + s, y) for y in range(60, 160) for x in range(4, 71))
    print('wide-087: the fight\'s shake f%d-f%d, the left side\'s columns 4-70 against f%d moved by the shake: %d px off'
          % (SHAKE[0], SHAKE[-1], REF, off))
    for p in glob.glob(pre + '*'):
        os.remove(p)


if __name__ == '__main__':
    main()
