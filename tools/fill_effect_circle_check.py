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

Two more techs whose lines are written one at a time:

* dual tech 39 fills its ring with a colour ramp: 96 records of 4 bytes at $7E:BB05, over and over, each one setting blue,
  green or red ($2132). The ring is black plus that colour, so its pixels must be the records' (from line 64 on, when the
  first of the 96 has set all three);
* Frog's Water (single tech 5) waves BG3 by 32 records at $7E:BD89, over and over: the lines 160-171 are pinned by their
  CRC (seen by eye: the wave goes on; before, its last line was repeated down to the window).

    fill-ramp: f<n>: held <hold>; 12 uncovered lines, <a> with the ring, <k> differ from the ROM's records
    fill-wave: f<n>: lines 160-171 crc <crc>

With the windows at the TOP (Y in the fight, CD/092F-0972) the option's lines 212-222 are the arena's, and no HDMA table
reaches them (all end after line 211): each must take its own record there too. The same three techs, GATO moved down
so that the disc closes on those lines; the disc once more with the 16:9 picture, whose sides must have no tint:

    fill-top-circle: f<n>: held <hold>; <l> lines past 211, <a> with the disc, <b> without; <k> differ from the ROM's record
    fill-top-wide: f<n>: <l> lines past 211: <k> differ from the ROM's record, <s> tinted at the sides
    fill-top-ramp: f<n>: held <hold>; <l> lines past 211, <a> with the ring, <k> differ from the ROM's records
    fill-top-wave: f<n>: lines 212-222 crc <crc>

Two rings the ROM leaves unfinished below the screen (see CARRIED and TRIMMED) must go on there. <c> counts the lines that
break off from the ones around them; the CRCs pin the rows, seen by eye:

    fill-top-carried: <tech> f<n>: <c> of <l> lines cut short, crc <crc>
    fill-top-trimmed: <tech> f<n>: <c> of <l> lines cut short, crc <crc>

Last, the display's taller picture (a mod), which shows the room under the console's screen too: the same tech in the
cathedral's hall (loc 083), where the room goes on below. There is no record for those lines; the disc's lower half must
mirror its upper one, whose records the ROM writes (line l as line 2 * cy - 1 - l, cy = $CAA8):

    fill-tall-circle: f<n>: centre line <cy>, <l> lines under the screen, <a> with the disc; <p> pixels differ from its upper half

A frame a run (the dump takes one), three at a time.
"""
import os
import subprocess
import sys
import tempfile
import zlib
from concurrent.futures import ThreadPoolExecutor

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
os.chdir(ROOT)
import battle_ab as ab  # noqa: E402
import playthrough as pt  # noqa: E402

TECH, START, FRAMES, LINES = 0x3C, 220, (980, 990, 1000), range(160, 172)
RAMP, RAMP_FRAME, WAVE, WAVE_FRAME = 0x39, 1008, (4, 5), 997
PAST = range(212, 223)                          # the lines past every table's end that the held picture shows too
TOP_FRAME, TOP_TINT = 1000, 60                  # (the ground GATO stands on there is red already: a lower mark)
TOP_ENV = {'CT_HOLDBTN': '04@612:4',            # Y: the windows go to the top
           'CT_POKEWRAM_LIST': '760:7E1D29=B0'}  # GATO's feet ($1D23 + 6), before the tech takes its target's place

# Rings the ROM leaves unfinished under the screen: (the combo, the frame). 4E: op B2 carries lines 0-215 of the ring not
# drawn this frame, and the next lines stay empty. 3F: with the circle's top clipped, its placer trims r - cy rows too many.
CARRIED, TRIMMED = (0x4E, 1200), (0x3F, 1112)

# The hall: from the end of the route's leg 24 (the hall 082) through its door, to the bat's touch; Crono 1st, Lucca 2nd.
HALL, HALL_LOC, HALL_FRAME = 'saves/battle_re/sanctum_hall_end.lakewram', 0x83, 2780
HALL_PAD = [(0x10, 176), (0x80, 160), (0x20, 144), (0, 2), (0x80, 72), (0x10, 300), (0, 460), (0x10, 16), (0, 3000)]
HALL_SCRIPT = 'n:800,d:2,n:10,a:2,n:10,' + 'd:2,n:10,' * 8 + 'a:2,n:14,a:2,n:3000'   # (Tech, the 9th row, the first target)
HALL_TINT, HALL_BLUE = 70, 60


def hall(tmp):
    """The hall's fight in the display's taller picture: (the picture, the WRAM)."""
    head = len(b'#lakewram\nRAM:131072:')
    w = bytearray(open(HALL, 'rb').read()[head:])
    w[0x283F] |= 0x80                                            # (the dual techs are open)
    for c in (0, 2):
        w[0x2837 + c], w[0x2830 + c] = 0xFF, 8                   # Crono's and Lucca's techs, all learnt; MP 99
        w[0x2607 + c * 0x50] = w[0x2609 + c * 0x50] = 99
        w[0x2608 + c * 0x50] = w[0x260A + c * 0x50] = 0
    for c in (0, 2, 4):                                          # HP 999: nobody falls before the tech
        w[0x2603 + c * 0x50] = w[0x2605 + c * 0x50] = 0xE7
        w[0x2604 + c * 0x50] = w[0x2606 + c * 0x50] = 3
    p = os.path.join(tmp, 'hall')
    with open(p + '.lakewram', 'wb') as fh:
        fh.write(b'#lakewram\nRAM:131072:' + bytes(w))
    with open(p + '.ini', 'w') as fh:
        fh.write('[video]\nwidescreen=display\nfill_bottom_lines=1\ninterpolation=0\nvsync=0\n')
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_SETTINGS=p + '.ini',
               CT_SRAM=p + '.srm', CT_SRAM_FRESH='1', CT_WS_BATTLE_LEAD='1', CT_BATTLE_SCRIPT_ABS='1',
               CT_BATTLE_SCRIPT=HALL_SCRIPT, CT_SHOTS=p, CT_SHOTS_AT=str(HALL_FRAME), CT_SHOTS_EXIT='1',
               CT_OVERLAY_SHOT=p + '.bmp@%d:9' % (HALL_FRAME + 30), CT_OVERLAY_SHOT_SIZE='1920x1080',
               CT_DUMPWRAM=p + '.wram', CT_DUMPWRAM_AT=str(HALL_FRAME), CT_WIDESHOTS=p + '_w', CT_WIDESHOTS_EVERY='1',
               CT_WIDESHOTS_FROM=str(HALL_FRAME))
    subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(HALL_LOC),
                    '--loadwram', p + '.lakewram', '--walkscript', pt.walkscript(pt.argpad(HALL_PAD))],
                   env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    d = open(p + '_w_f%d.raw' % HALL_FRAME, 'rb').read()
    w, h = (int(v) for v in np.frombuffer(d[:8], np.uint32))
    return np.frombuffer(d[8:8 + w * h * 3], np.uint8).reshape(h, w, 3).astype(int), open(p + '.wram', 'rb').read()


def under(pic, m):
    """(the view's place in the picture fitted on lines 212-221, whose records there are; pixels off there; the centre's
    line; the lines under the screen, those with the disc, their pixels unlike the upper half's)."""
    red = (pic[:, :, 0] - pic[:, :, 1] > HALL_TINT) & (pic[:, :, 2] < HALL_BLUE)
    cy = m[0xCAA8]

    def off(b, y0, x0, line, src):
        want = np.zeros(pic.shape[1], bool)
        left, right = m[b + 4 * src], m[b + 4 * src + 1]
        if left <= right:
            want[x0 + left:x0 + right + 1] = True
        return int((red[y0 + line] != want).sum())
    bad, b, y0, x0 = min((sum(off(b, y, x, l, l) for l in range(212, 222)), b, y, x) for b in (0xC161, 0xC4E1)
                         for y in range(0, pic.shape[0] - 223) for x in range(0, pic.shape[1] - 255))
    lines = range(224, pic.shape[0] - y0)
    return bad, cy, len(lines), sum(1 for l in lines if red[y0 + l].any()), sum(off(b, y0, x0, l, 2 * cy - 1 - l) for l in lines)


def steps(pic, lines):
    """The lines that differ from the one above far more than their neighbours do: a shape cut short."""
    d = np.abs(pic[1:] - pic[:-1]).mean((1, 2))
    return sum(1 for y in lines if d[y - 1] > 2 * np.median(d[y - 6:y + 5]))


def seed(tmp, name, pokes):
    w = bytearray(open(ab.STATE, 'rb').read()[0x45:0x45 + 0x20000])
    for a, v in pokes.items():
        w[a] = v
    p = os.path.join(tmp, name + '.lakewram')
    with open(p, 'wb') as fh:
        fh.write(b'#lakewram\nRAM:131072:' + bytes(w))
    return p


def ramp(pic, m, known=range(150, 160), lines=LINES):
    """(hold, `lines` with the ring, those whose colour is not the records'), or None if `known` are not either."""
    def colour(line):
        c = [0, 0, 0]
        for l in range(line - 95, line + 1):                    # (a round of the 96 sets all three)
            v = m[0xBB05 + 4 * (l % 96) + 2]
            for i, bit in enumerate((0x20, 0x40, 0x80)):
                if v & bit:
                    c[i] = v & 31
        return [(v << 3) | (v >> 2) for v in c]

    def off(hold, lines):
        with_ring = bad = 0
        for y in lines:
            hit = (pic[y + hold] == colour(y)).all(1).sum()
            black = (pic[y + hold] == 0).all(1).sum()
            with_ring += max(hit, black) >= 24
            bad += hit < 24
        return with_ring, bad
    for hold in (0, 1):
        if off(hold, known)[1] == 0:
            return (hold,) + off(hold, lines)
    return None


def run(tmp, wram, script, at, top=False, wide=False):
    p = os.path.join(tmp, '%s%s_f%d' % (os.path.basename(wram)[:-9], '_wide' if wide else '', at))
    with open(p + '.ini', 'w') as fh:
        fh.write('[video]\nwidescreen=%s\nfill_bottom_lines=1\ninterpolation=0\n' % ('16:9' if wide else 'off'))
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_SETTINGS=p + '.ini',
               CT_SRAM=p + '.srm', CT_BATTLE_SCRIPT_ABS='1', CT_BATTLE_SCRIPT=script, CT_SHOTS=p, CT_SHOTS_AT=str(at),
               CT_SHOTS_EXIT='1', CT_OVERLAY_SHOT=p + '.bmp@%d:9' % (at + 30), CT_DUMPWRAM=p + '.wram',
               CT_DUMPWRAM_AT=str(at))
    if top:
        env.update(TOP_ENV)
    if wide:                                                   # (the picture as presented, its sides with it)
        env.update(CT_WIDESHOTS=p + '_w', CT_WIDESHOTS_EVERY='1', CT_WIDESHOTS_FROM=str(at))
    subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', '6',
                    '--loadwram', wram, '--walkscript', 'a:8'], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    d = open(p + ('_w' if wide else '') + '_f%d.raw' % at, 'rb').read()
    w, h = (int(v) for v in np.frombuffer(d[:8], np.uint32))
    pic = np.frombuffer(d[8:8 + w * h * 3], np.uint8).reshape(h, w, 3).astype(int)
    m = open(p + '.wram', 'rb').read()
    return pic, m


def disc(pic, m, known, lines, x0=0, tint=90):
    """(known lines wrong, hold, `lines` with the disc, those whose tint is not the record's), the better reading of the
    two buffers and of the held picture; the view's column 0 at x0."""
    red = (pic[:, :, 0] - pic[:, :, 1] > tint)[:, x0:x0 + 256]

    def off(b, hold, at):
        n = 0
        for y in at:
            left, right = m[b + 4 * y], m[b + 4 * y + 1]
            want = np.zeros(256, bool)
            if left <= right:
                want[left:right + 1] = True
            n += bool((red[y + hold] != want).any())
        return n
    k, hold, b = min((off(b, h, known), h, b) for b in (0xC161, 0xC4E1) for h in (0, 1))
    return k, hold, sum(1 for y in lines if red[y + hold].any()), off(b, hold, lines)


def main():
    pokes = ab.combo_pokes(TECH)
    drive = ab.drive_combo(ab.combo_ready(pokes, 2))
    script = ab.port_script(drive, START, FRAMES[-1])
    pk2, pk3 = ab.combo_pokes(RAMP), ab.tech_pokes(*WAVE)
    d2, d3 = ab.drive_combo(ab.combo_ready(pk2, len(ab.COMBO_GROUP[RAMP]))), ab.drive_tech(WAVE[1])
    with tempfile.TemporaryDirectory() as tmp:
        wram = seed(tmp, 'circle', pokes)
        jobs = [(wram, script, f) for f in FRAMES]
        jobs.append((seed(tmp, 'ramp', pk2), ab.port_script(d2, START, RAMP_FRAME), RAMP_FRAME))
        jobs.append((seed(tmp, 'wave', pk3), ab.port_script(d3, START, WAVE_FRAME), WAVE_FRAME))
        top = seed(tmp, 'topcircle', pokes)
        jobs += [(top, script, TOP_FRAME, True, w) for w in (False, True)]
        jobs.append((seed(tmp, 'topramp', pk2), ab.port_script(d2, START, RAMP_FRAME), RAMP_FRAME, True))
        jobs.append((seed(tmp, 'topwave', pk3), ab.port_script(d3, START, WAVE_FRAME), WAVE_FRAME, True))
        for combo, at in (CARRIED, TRIMMED):
            pk = ab.combo_pokes(combo)
            sc = ab.port_script(ab.drive_combo(ab.combo_ready(pk, len(ab.COMBO_GROUP[combo]))), START, at)
            jobs.append((seed(tmp, 'top%02X' % combo, pk), sc, at, True))
        with ThreadPoolExecutor(3) as ex:
            tall = ex.submit(hall, tmp)                          # (the longest: first in)
            got = list(ex.map(lambda j: run(tmp, *j), jobs))
            tall = tall.result()
    for f, (pic, m) in zip(FRAMES, got):
        k, hold, on, bad = disc(pic, m, range(150, 160), LINES)
        if k:
            print('fill-circle: f%d: FAILED -- lines 150-159 are not the record\'s either (%d differ)' % (f, k))
            continue
        print('fill-circle: f%d: held %d; %d uncovered lines, %d with the disc, %d without; %d differ from the ROM\'s record'
              % (f, hold, len(LINES), on, len(LINES) - on, bad))

    r = ramp(*got[len(FRAMES)])
    if r is None:
        print("fill-ramp: f%d: FAILED -- lines 150-159 are not the records' either" % RAMP_FRAME)
    else:
        print("fill-ramp: f%d: held %d; %d uncovered lines, %d with the ring, %d differ from the ROM's records"
              % ((RAMP_FRAME, r[0], len(LINES)) + r[1:]))
    print('fill-wave: f%d: lines 160-171 crc %08X' % (WAVE_FRAME, zlib.crc32(got[len(FRAMES) + 1][0][160:172].astype(np.uint8).tobytes())))

    view, wide, ring, wave, carried, trimmed = got[len(FRAMES) + 2:]
    k, hold, on, bad = disc(*view, range(200, 212), PAST, 0, TOP_TINT)
    if k:
        print("fill-top-circle: f%d: FAILED -- lines 200-211 are not the record's either (%d differ)" % (TOP_FRAME, k))
    print("fill-top-circle: f%d: held %d; %d lines past 211, %d with the disc, %d without; %d differ from the ROM's record"
          % (TOP_FRAME, hold, len(PAST), on, len(PAST) - on, bad))
    x0 = (wide[0].shape[1] - 256) // 2
    k, hold, on, bad = disc(*wide, range(200, 212), PAST, x0, TOP_TINT)
    red = wide[0][:, :, 0] - wide[0][:, :, 1] > TOP_TINT
    side = sum(1 for y in PAST if red[y + hold, :x0].any() or red[y + hold, x0 + 256:].any())
    print("fill-top-wide: f%d: %d lines past 211: %d differ from the ROM's record, %d tinted at the sides"
          % (TOP_FRAME, len(PAST), bad + k, side))
    r = ramp(*ring, range(200, 212), PAST)
    if r is None:
        print("fill-top-ramp: f%d: FAILED -- lines 200-211 are not the records' either" % RAMP_FRAME)
    else:
        print("fill-top-ramp: f%d: held %d; %d lines past 211, %d with the ring, %d differ from the ROM's records"
              % ((RAMP_FRAME, r[0], len(PAST)) + r[1:]))
    print('fill-top-wave: f%d: lines 212-222 crc %08X' % (WAVE_FRAME, zlib.crc32(wave[0][212:223].astype(np.uint8).tobytes())))
    for name, (combo, at), (pic, _) in (('carried', CARRIED, carried), ('trimmed', TRIMMED, trimmed)):
        print('fill-top-%s: %02X f%d: %d of %d lines cut short, crc %08X'
              % (name, combo, at, steps(pic, PAST), len(PAST), zlib.crc32(pic[212:223].astype(np.uint8).tobytes())))
    k, cy, n, on, bad = under(*tall)
    if k:
        print("fill-tall-circle: f%d: FAILED -- lines 212-221 are not the record's either (%d pixels)" % (HALL_FRAME, k))
    print("fill-tall-circle: f%d: centre line %d, %d lines under the screen, %d with the disc; %d pixels differ from its upper half"
          % (HALL_FRAME, cy, n, on, bad))


if __name__ == '__main__':
    main()
