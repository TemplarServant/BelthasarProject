#!/usr/bin/env python3
r"""The picture's edges in the duals that slide the arena or take a combatant past them, against the rule's cartridge.

    python tools/dual_edge_cmp.py [ids] [-j N]        # hex ids, default 4A 56 47

GATO's fight (tools/battle_ab.py's fixture), the dual's two participants as the party, the port's VRAM image started
as the cartridge's (battle_ab's vram=True: a WRAM image carries no VRAM, and the port draws a tilemap word in place of
the map's only where it knows what VRAM holds). Every picture of the run is compared (128x112 thumbnails, the port's
frame P against the cartridge's P + 1, a channel more than 24 apart):

  * 4A and 56 scroll the arena's lines sideways (the wave): the columns the scroll brings in are the tilemap's hidden
    ones (64 cells wide; the room's map is 32), which hold the words the room's fill left there -- not the map's other
    side. src/render/scene.c's ring overlay draws them on a canvas padded to the tilemap's width (ringPad);
  * 47 takes a combatant over the top-left corner: the compose (CF/EB31-EB7F) sets a cell's X bit 8 from Y's high
    byte when that is not zero, so the cells 1-16 lines above the picture show at X's low byte -- the right edge
    (src/render/fight_members.c battleBlitCellEB60).

One line a dual:

    dual-edge: tech <id>: <n> pictures compared, <m> differing[ (first f<frame>: <px> px, x <lo>-<hi>, y <lo>-<hi>)]

disasm/notes/battle_dual_triple_techs.md, "The picture's edge".
"""
import concurrent.futures as cf
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_ab as ab  # noqa: E402

FIRST = 300


def one(t):
    pk = ab.combo_pokes(t)
    drive = ab.drive_combo(ab.combo_ready(pk, len(ab.COMBO_GROUP[t])))
    r = ab.run(pk, drive, drive[-1][0] + 1200, 'dual_edge_%02X' % t, regs=[(0xA013, 1)], raw=True, vram=True)
    cth, pth = r[3], r[4]
    n, bad = 0, []
    for f in sorted(pth):
        a, b = pth.get(f), cth.get(f + 1)
        if a is None or b is None or f < FIRST: continue
        n += 1
        d = np.abs(a.astype(int) - b.astype(int)).max(axis=2) > 24
        if d.any():
            ys, xs = np.nonzero(d)
            bad.append((f, int(d.sum()), int(xs.min()), int(xs.max()), int(ys.min()), int(ys.max())))
    s = 'dual-edge: tech %02X: %d pictures compared, %d differing' % (t, n, len(bad))
    if bad: s += ' (first f%d: %d px, x %d-%d, y %d-%d)' % bad[0]
    return s, n > 0 and not bad


def main():
    a = [x for x in sys.argv[1:] if not x.startswith('-j')]
    j = ([int(x[2:]) for x in sys.argv[1:] if x.startswith('-j') and x[2:]] or [3])[0]
    ids = [int(x, 16) for x in a] or [0x4A, 0x56, 0x47]
    ok = True
    with cf.ThreadPoolExecutor(j) as ex:
        for s, good in ex.map(one, ids):
            print(s); ok &= good
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
