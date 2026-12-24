#!/usr/bin/env python3
r"""The mod "Fill the bottom lines": an effect's circle closes on the lines the lowered fight window uncovers.

    python tools/fill_effect_circle_check.py

Crono and Lucca's Fire Whirl (dual tech 3C) on GATO draws a red disc through the windows of HDMA channel 7. The disc's
edges are records of 4 bytes a line in $7E:C161 / $7E:C4E1, drawn down to line DE (CD/35A5) although the HUD's band covers
them from line 160 on. With the mod on the HUD stands 12 lines lower, and those lines show the arena: the disc there must
be the records' own, not the last arena line's width repeated.

One interactive run of the port (CT_SETTINGS; CT_OVERLAY_SHOT makes a headless run draw as the window does) and, for each
frame, the fight's WRAM (CT_DUMPWRAM_AT). On the uncovered lines 160-171 the columns the disc tints are compared with
the buffer's record of that line. GATO's fair is at its room's bottom, where the mod holds the whole picture <hold> lines
lower (options-fill-bottom-lines-fight-keeps-the-held-picture): read off lines 150-159, which the HUD never covers.
Printed:

    fill-circle: f<n>: held <hold>; 12 uncovered lines, <a> with the disc, <b> without; <k> differ from the ROM's record

A frame a run (the dump takes one), three at a time.
"""
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
os.chdir(ROOT)
import battle_ab as ab  # noqa: E402

TECH, START, FRAMES, LINES = 0x3C, 220, (980, 990, 1000), range(160, 172)


def run(tmp, wram, script, at):
    p = os.path.join(tmp, 'f%d' % at)
    with open(p + '.ini', 'w') as fh:
        fh.write('[video]\nfill_bottom_lines=1\ninterpolation=0\n')
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_SETTINGS=p + '.ini',
               CT_SRAM=p + '.srm', CT_BATTLE_SCRIPT_ABS='1', CT_BATTLE_SCRIPT=script, CT_SHOTS=p, CT_SHOTS_AT=str(at),
               CT_SHOTS_EXIT='1', CT_OVERLAY_SHOT=p + '.bmp@%d:9' % (at + 30), CT_DUMPWRAM=p + '.wram',
               CT_DUMPWRAM_AT=str(at))
    subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '6',
                    '--loadwram', wram, '--walkscript', 'a:8'], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    d = open(p + '_f%d.raw' % at, 'rb').read()
    w, h = (int(v) for v in np.frombuffer(d[:8], np.uint32))
    pic = np.frombuffer(d[8:8 + w * h * 3], np.uint8).reshape(h, w, 3).astype(int)
    m = open(p + '.wram', 'rb').read()
    return pic, m


def main():
    pokes = ab.combo_pokes(TECH)
    drive = ab.drive_combo(ab.combo_ready(pokes, 2))
    script = ab.port_script(drive, START, FRAMES[-1])
    w = bytearray(open(ab.STATE, 'rb').read()[0x45:0x45 + 0x20000])
    for a, v in pokes.items():
        w[a] = v
    with tempfile.TemporaryDirectory() as tmp:
        wram = os.path.join(tmp, 'seed.lakewram')
        with open(wram, 'wb') as fh:
            fh.write(b'#lakewram\nRAM:131072:' + bytes(w))
        with ThreadPoolExecutor(3) as ex:
            got = list(ex.map(lambda f: run(tmp, wram, script, f), FRAMES))
    for f, (pic, m) in zip(FRAMES, got):
        red = pic[:, :, 0] - pic[:, :, 1] > 90

        def off(b, hold, lines):                               # the lines whose tint is not the record's
            n = 0
            for y in lines:
                left, right = m[b + 4 * y], m[b + 4 * y + 1]
                want = np.zeros(256, bool)
                if left <= right:
                    want[left:right + 1] = True
                n += bool((red[y + hold] != want).any())
            return n
        k, hold, b = min((off(b, h, range(150, 160)), h, b) for b in (0xC161, 0xC4E1) for h in (0, 1))
        if k:
            print('fill-circle: f%d: FAILED -- lines 150-159 are not the record\'s either (%d differ)' % (f, k))
            continue
        on = sum(1 for y in LINES if red[y + hold].any())
        print('fill-circle: f%d: held %d; %d uncovered lines, %d with the disc, %d without; %d differ from the ROM\'s record'
              % (f, hold, len(LINES), on, len(LINES) - on, off(b, hold, LINES)))


if __name__ == '__main__':
    main()
