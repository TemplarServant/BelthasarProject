#!/usr/bin/env python3
r"""Heckran's whirlpool from outside: Confirm on an overworld entrance whose destination is 1FF, port against the rule's cartridge.

    python tools/ow_whirlpool_cmp.py [open|remapped|closed ...] [-v]

C2/2402, the overworld's main-loop state 3, leaves for a location unless the entrance record's destination is 1FF: then
C2/2417-2449 spawns the world script the record's place byte picks and goes on with the walk (disasm/notes/ow_event_cells.md
sec. 6). One record has it, world 0's first (cell 16,19, name 4D), armed by the bootstrap once the whirlpool has thrown the
party out (`$7F:01F0` bit 0): the party walks into the water, jumps, and comes to in the cave, loc 031.

No battery save stands there, so the tool edits a public one, Jackie's ch04 (as tools/ow_event_cmp.py does): the saved place
(slot +5F5 / +5F6) on the entrance's cell, the story bit in the slot's copy of `$7F:0000` (+7F3), the sum recomputed. Both sides
boot it.

  open      the bit set: Confirm with Left held (the entrance is asked first: no step), then nothing until the cave gives the control back, then a walk in the cave
  remapped  the same with the button map changed over (B confirms); A is pressed first and does nothing
  closed    the bit clear: Confirm does nothing

    ow-whirlpool: <drive>: `$0280` = 1 at f<a>, loc 031 at f<b>, control at f<c>; <n> frames, 0 differ, <n> pictures, 0 differ
"""
import argparse
import os
import sys
from concurrent.futures import ThreadPoolExecutor

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import button_map_cmp as B  # noqa: E402  (the drive, on both sides)

WATCH = [(0x0100, 2), (0x0102, 2), (0x027C, 1), (0x0280, 1), (0x0283, 4), (0x0287, 8), (0x1B32, 2), (0x1B43, 1), (0x1B45, 2),
         (0x011F, 1), (0x0119, 1), (0x0400, 3)]
GO = [('-', 130), ('A', 2), ('-', 8), ('confirm', 4), ('-', 460), ('left', 16), ('-', 40)]
DRIVES = {'open': ('factory', 1, [('-', 140), ('confirm+left', 4), ('-', 460), ('left', 16), ('-', 40)]),
          'remapped': ('swap', 1, GO), 'closed': ('factory', 0, [('-', 140), ('confirm', 4), ('-', 80)])}
LIT = 446                                                   # the world is up and still (the port's frame)
STEP = 9


def picture(path):
    d = open(path, 'rb').read()
    if len(d) == 512 * 480 * 4:                             # the cartridge's: [pad, B, G, R], twice each way, 8 lines above
        return np.frombuffer(d, np.uint8).reshape(480, 512, 4)[::2, ::2, :0:-1][8:232].astype(int)
    w, h = (int.from_bytes(d[i:i + 4], 'little') for i in (0, 4))
    return np.frombuffer(d[8:], np.uint8).reshape(h, w, 3).astype(int)


def one(name, verbose):
    mp, bit, presses = DRIVES[name]
    end = B.LOAD + 7 + sum(n for _, n in presses)
    shots, tag = range(LIT, end - 4, STEP), 'whirl_' + name
    c, p, _, end = B.drive('save', ('ch04', {0x5F5: 0x2D, 0x5F6: 0x32, 0x7F3: bit}), presses, WATCH, B.MAPS[mp], tag,
                           sorted({f + d for f in shots for d in (0, 1, 2)}))
    s = 'ow-whirlpool: %s: ' % name
    if end - 1 not in c or end - 1 not in p:
        return s + 'NO DATA (cartridge %d frames, port %d)' % (len(c), len(p))
    at = lambda a, v, lo: next((f for f in range(lo, end) if c[f].get(a) == v), None)
    ev = at(0x0280, '01', LIT)
    loc = ev and at(0x0100, '3100', ev)
    lock = loc and at(0x011F, '00', loc)
    s += '`$0280` = 1 at f%d, loc 031 at f%d, control at f%d; ' % (ev, loc, at(0x011F, '01', lock)) if lock else '`$0280` stays 0; '
    bad = {a: [f for f in range(LIT, end - 1) if c[f].get(a) != p[f].get(a)] for a, _ in WATCH}
    s += '%d frames, %d differ' % (end - 1 - LIT, len(set(f for b in bad.values() for f in b)))
    base = os.path.join(B.OUT, tag)
    px = {}
    for f in shots:                                         # the port's f is the cartridge's f + 1 on the overworld, f + 2 on the field
        k = f + B.BOOT_SHIFT + (2 if loc and f >= loc else 1)
        px[f] = int((np.abs(picture('%s_c_f%d.raw' % (base, k)) - picture('%s_f%d.raw' % (base, f))).max(2) > 8).sum())
    s += ', %d pictures, %d differ' % (len(px), sum(1 for v in px.values() if v))
    if verbose:
        s += '\n  px ' + ' '.join('f%d:%d' % v for v in px.items())
    for a, b in bad.items():
        if b:
            s += '\n  $%04X on %d from f%d: cartridge %s port %s' % (a, len(b), b[0], c[b[0]].get(a), p[b[0]].get(a))
    return s


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('drive', nargs='*', help='|'.join(DRIVES))
    ap.add_argument('-v', action='store_true', help='the pixels that differ, picture by picture')
    a = ap.parse_args()
    os.chdir(B.ROOT)
    os.makedirs(B.OUT, exist_ok=True)
    with ThreadPoolExecutor(2) as x:
        for s in x.map(lambda d: one(d, a.v), a.drive or DRIVES):
            print(s, flush=True)


if __name__ == '__main__':
    main()
