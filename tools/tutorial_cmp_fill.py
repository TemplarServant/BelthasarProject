#!/usr/bin/env python3
r"""The combat tutorial's text box under the fill_bottom_lines mod, port against the rule's cartridge.

    python tools/tutorial_cmp_fill.py

The mod (settings.h fillBottomLines, host_text.c fillBoxBegin) draws the picture raised by `dy` and the
box at its ROM lines over it, then lowers both back: the box ends `dy` lines lower than the ROM's and the
picture is unchanged. The box's band (mid +/- $0127, mid = TB_BOTY + TB_H/2 = 171) is therefore the
oracle's band shifted down by dy = fillBoxDyOf(131, 80) = 13 (room 131, extra 13, no overscan cut
headless). The rest of the frame is the mod's picture by design (the held origin, fillHold, moves the map
up to a line), so the cartridge has nothing to compare it with; the `dy` lines the lowered box leaves above
itself are graded against the room's own rows just above them: no colour those rows do not have.

What this pins: the box keeps its HDMA channel 6 gradient under a colour window (the yellow line,
C0/21E1 entry 6) when the box is lowered. fieldCh5Rows must give the box's own rows the box's window
($1534/$1536), or CGWSEL 0x12's prevent mode (prev=1) prevents the gradient on every line and the box goes
flat; and the picture's rows the picture's window, or a strip of the box's window (solid yellow) shows above
the box while it opens and closes.
disasm/notes/textbox.md, "Host drawing notes".
"""
import os
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import tutorial_cmp as t

DY = 13                       # fillBoxDyOf(TB_BOTY=131, TB_H=80), headless (no overscan cut)
FRAMES = [28, 40, 60]         # mid-open ramp, full, settled


def oracle224(sp, k, phase):
    raw = os.path.join(t.OUT, 'cf%d.raw' % k)
    subprocess.run([t.CT, '--peek', sp, raw, '--btnscript', t.drive(k, phase)],
                   cwd=t.ROOT, env=t.RULE, capture_output=True)
    fb = open(raw, 'rb').read()
    pic = [[(fb[((y + 8) * 2 * 512 + x * 2) * 4 + 3], fb[((y + 8) * 2 * 512 + x * 2) * 4 + 2],
             fb[((y + 8) * 2 * 512 + x * 2) * 4 + 1]) for x in range(256)] for y in range(224)]
    return open(raw + '.wram', 'rb').read(), pic


def port224(lw, k, phase, ini):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1',
               CT_SHOTS=os.path.join(t.OUT, 'pf'), CT_SHOTS_AT=str(k), CT_SHOTS_EXIT='1',
               CT_DUMPWRAM=os.path.join(t.OUT, 'pf%d.wram' % k), CT_DUMPWRAM_AT=str(k),
               CT_SEED_VRAM=lw[:-len('.lakewram')] + '.raw.vram',
               CT_SRAM=os.path.join(t.OUT, '_fill.srm'), CT_SRAM_FRESH='1',   # (an interactive run: not the player's battery)
               CT_SETTINGS=ini,                         # CT_OVERLAY_SHOT: the interactive flag headless; its own picture's
               CT_OVERLAY_SHOT=os.path.join(t.OUT, '_fill.bmp') + '@%d:9' % (k + 1000))   # frame is past the run's end
    subprocess.run([t.FIELD, '--assets', 'ct_assets.dat', '--scene', '254', '--loadwram', lw,
                    '--walkscript', t.walk(k + 4, phase)], cwd=t.ROOT, env=env, capture_output=True)
    d = open(os.path.join(t.OUT, 'pf_f%d.raw' % k), 'rb').read()
    W, H = struct.unpack('<II', d[:8])
    pic = [[tuple(d[8 + (y * W + x) * 3: 8 + (y * W + x) * 3 + 3]) for x in range(256)] for y in range(224)]
    return open(os.path.join(t.OUT, 'pf%d.wram' % k), 'rb').read(), pic


def main():
    os.makedirs(t.OUT, exist_ok=True)
    ini = os.path.join(t.OUT, '_fill_check.ini')
    with open(ini, 'w') as f:
        f.write('[video]\nfill_bottom_lines=1\n')
    sp, lw = t.ensure_seed('line')
    phase = t.SEGMENTS['line'][0] % (t.PER + t.PRESS)
    good = 0
    for k in FRAMES:
        cw, cp = oracle224(sp, k + 2, phase)
        pw, pp = port224(lw, k, phase, ini)
        n = pw[0x127]
        lo, hi = 171 - n, 171 + n
        d = sum(1 for y in range(lo, hi) for x in range(256) if cp[y][x] != pp[y + DY][x])
        room = {pp[y][x] for y in range(lo - 9, lo - 1) for x in range(256)}
        s = sum(1 for y in range(lo, lo + DY) for x in range(256) if pp[y][x] not in room)
        print('tutorial-fill: line k=%d band %d/%d diffs, %d px of the lines above it not the room\'s'
              % (k, d, (hi - lo) * 256, s))
        good += d == 0 and s == 0
    print('tutorial-fill: line %d/%d frames identical' % (good, len(FRAMES)))


if __name__ == '__main__':
    main()
