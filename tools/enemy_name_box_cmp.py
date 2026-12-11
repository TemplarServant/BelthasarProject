#!/usr/bin/env python3
r"""The enemy tech's name box (CD/0033 -> CD/0295) against the rule's cartridge, enemy by enemy.

    python tools/enemy_name_box_cmp.py [idle|attack] <enemy id hex>[,<id>...] [-j N]

GATO's fight (saves/battle_re/gato_wait.state on the cartridge, the port's own fixture: tools/battle_ab.py) with the
formation's enemy id poked (`$1111`, the byte C0/0557 copies into the staged record), Crono, Marle and Lucca in the
seats. `idle` presses nothing for 1500 frames: the enemy's own turns -- a tech's name (op 02, C1/9B35), a message-only
turn (C1/9E63 and the other handlers that reach CD/0033 with no action). `attack` has Crono attack as his menu opens:
the names a counter posts (C1/8671's loop) come too.

Compared on every frame from f280 (the first frame both sides sample): `$CE17/$CE18` (the id shown, the id posted),
`$CCEB/$CCEC/$CCED` (the dwell, the band's flag, the line), `$A013` (an action runs), `$AEE3` (the turn's op). One line
an enemy:

    namebox: <mode> enemy <id>: <n> frames compared, 0 differ; actions <a>, ids posted <list>

disasm/notes/battle_yakra.md sec. 4.
"""
import concurrent.futures as cf
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battle_ab as ab  # noqa: E402

REGS = [(0xCE17, 2), (0xCCEB, 3), (0xA013, 1), (0xAEE3, 1)]
TOTAL = 1500
FIRST = 280


def one(mode, eid):
    drive = [(TOTAL + 10, 'n', 1)] if mode == 'idle' else [(ab.MENU_AT, 'a', 2), (ab.MENU_AT + 12, 'a', 2)]
    r = ab.run(ab.pokes_for([0, 1, 2], extra={0x1111: eid}), drive, TOTAL, 'namebox_%s_%02X' % (mode, eid), regs=REGS,
               raw=True)
    o, p = r[1], r[2]
    co, cp, cnt, first, ids, acts, pa = {}, {}, {}, {}, [], 0, None
    for f in range(TOTAL):
        if o.get(f):
            co.update(o[f])
        if p.get(f):
            cp.update(p[f])
        if f < FIRST:
            continue
        v = co.get(0xCE17)
        if v and v[2:4] not in ('FF', '00', 'AA') and v[2:4] not in ids:   # $CE18: FF at the boot, AA the fixture's
            ids.append(v[2:4])
        a = co.get(0xA013)
        if a == '01' and pa != '01':
            acts += 1
        pa = a
        for k in co:
            if co.get(k) != cp.get(k):
                cnt[k] = cnt.get(k, 0) + 1
                first.setdefault(k, (f, co[k], cp.get(k)))
    n = sum(cnt.values())
    line = 'namebox: %s enemy %02X: %d frames compared, %d differ; actions %d, ids posted %s' % (
        mode, eid, TOTAL - FIRST, max(cnt.values()) if cnt else 0, acts, ' '.join(ids) or 'none')
    for k in sorted(cnt):
        line += '\n  $%04X: %d frame(s), first f%d cartridge %s port %s' % ((k, cnt[k]) + first[k])
    return line, n


def main():
    args = [a for a in sys.argv[1:]]
    jobs = 2
    if '-j' in args:
        i = args.index('-j')
        jobs = int(args[i + 1])
        del args[i:i + 2]
    if len(args) != 2 or args[0] not in ('idle', 'attack'):
        print(__doc__)
        return 2
    ids = [int(x, 16) for x in args[1].split(',')]
    bad = 0
    with cf.ThreadPoolExecutor(jobs) as ex:
        for line, n in ex.map(lambda e: one(args[0], e), ids):
            print(line, flush=True)
            bad += n > 0
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
