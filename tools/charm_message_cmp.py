#!/usr/bin/env python3
r"""Ayla's Charm against the rule's cartridge: the steal's message and the item's way into the bag.

    python tools/charm_message_cmp.py [-j N]

GATO's fight (tools/battle_ab.py's fixture) with Ayla in the first seat; her Charm (tech 2D) on three enemies, the
formation's id poked (`$1111`) on both sides:

  * 92 (GATO): the item taken is not one the battle's bag holds (C9) -- FD/B655 sends it to the inventory at once,
    C1/BC21 posts message 03 ("Stole ...") and the turn waits in CD/01B3; every picture is compared too;
  * 3E: a Tonic -- FD/B655 leaves the record at `$A0B8` and `$B3BF` = 03, the menu pass's CF/FAE2 moves it into the
    bag `$1580` after the message;
  * 90 (Yakra): nothing to take -- `$B3BF` = FF, message 0D;
  * 92 again with the dual Twin Charm (tech 51, Ayla + Marle): the same message after a dual's action, pictures too.

Compared on every frame from f280: `$A013`, `$AEE3`, `$AE91-$AE94` (the actions and the turn that follows the
message), `$B3BF`, `$A0B5-$A0B7`, `$A0B8-$A0BF`, the bag's first four entries `$1580`, `$A0D0`, the inventory's first
twelve ids and counts, the message's `$020C-$020F`, `$CCEB-$CCED` and `$CE17/$CE18`. One line an enemy:

    charm: tech <id> enemy <id>: marker <$B3BF>, message <id> at c<frame>, turn after it at c<frame>; <n> frames compared, 0 differ[; pictures: 0 differing frame(s)]

disasm/notes/battle_drop_charm.md, "The command's message".
"""
import concurrent.futures as cf
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_ab as ab  # noqa: E402

REGS = [(0xA013, 1), (0xAEE3, 1), (0xAE91, 4), (0xB3BF, 1), (0xA0B5, 3), (0xA0B8, 8), (0x1580, 20), (0xA0D0, 1),
        (0x2400, 12), (0x2500, 12), (0x020C, 4), (0xCCEB, 3), (0xCE17, 2)]
TOTAL = 1500
FIRST = 280
CASES = [(0x92, True, 0x2D), (0x3E, False, 0x2D), (0x90, False, 0x2D), (0x92, True, 0x51)]


def one(case):
    eid, pictures, tech = case
    if tech == 0x2D:
        pk, drive = ab.tech_pokes(5, 4), ab.drive_tech(4)
    else:                                                  # the dual: Ayla + Marle, both ready (tools/battle_ab.py combos)
        pk = ab.combo_pokes(tech)
        drive = ab.drive_combo(ab.combo_ready(pk, len(ab.COMBO_GROUP[tech])))
    pk[0x1111] = eid
    r = ab.run(pk, drive, TOTAL, 'charmmsg_%02X_%02X' % (eid, tech), regs=REGS, raw=True)
    o, p, cth, pth = r[1], r[2], r[3], r[4]
    co, cp, cnt, first = {}, {}, {}, {}
    marker, msg, msg_at, end_at, turn_at, pa = '00', None, None, None, None, None
    for f in range(TOTAL):
        if o.get(f):
            co.update(o[f])
        if p.get(f):
            cp.update(p[f])
        if f < FIRST:
            continue
        a = co.get(0xA013)
        if a == '00' and pa == '01' and end_at is None and co.get(0xAE91, '')[4:6] == '%02X' % tech:
            end_at = f
            marker = co.get(0xB3BF)
        if end_at is not None and msg is None and co.get(0x020C, '')[2:] == '11EFCE':
            msg, msg_at = co[0x020C][:2], f
        if a == '01' and pa == '00' and end_at is not None and turn_at is None:
            turn_at = f
        pa = a
        for k in co:
            if co.get(k) != cp.get(k):
                cnt[k] = cnt.get(k, 0) + 1
                first.setdefault(k, (f, co[k], cp.get(k)))
    line = 'charm: %s enemy %02X: marker %s, message %s at c%s, turn after it at c%s; %d frames compared, %d differ' % (
        'tech %02X' % tech, eid, marker, msg, msg_at, turn_at, TOTAL - FIRST, max(cnt.values()) if cnt else 0)
    bad = len(cnt)
    if pictures:                                           # the port's picture P is the cartridge's P + 1
        nd = 0
        for f in range(FIRST + 20, TOTAL - 2):
            a, b = cth.get(f + 1), pth.get(f)
            if a is None or b is None:
                continue
            nd += int((np.abs(a - b).max(axis=2) > 24).sum()) > 0
        line += '; pictures: %d differing frame(s)' % nd
        bad += nd
    for k in sorted(cnt):
        line += '\n  $%04X: %d frame(s), first f%d cartridge %s port %s' % ((k, cnt[k]) + first[k])
    return line, bad


def main():
    jobs = 2
    if '-j' in sys.argv:
        jobs = int(sys.argv[sys.argv.index('-j') + 1])
    bad = 0
    with cf.ThreadPoolExecutor(jobs) as ex:
        for line, n in ex.map(one, CASES):
            print(line, flush=True)
            bad += n
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
