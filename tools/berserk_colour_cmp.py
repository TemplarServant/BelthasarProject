#!/usr/bin/env python3
r"""The red of a berserk character (icon state 3, C1/3107-313D) against the rule's cartridge: one, two and three seats, as it
comes, while it lasts and as it goes.

    python tools/berserk_colour_cmp.py [case ...] [-v]

The status byte (a combatant's block $5E2D + $80 * seat, +0x21 bit 7) is written on both sides on the same frame: the cartridge's
PEEK_POKE_AT, the port's CT_POKEWRAM_LIST. From then on both play by themselves. Prints, per case,

    berserk: <case>: <n> of <m> pictures are the cartridge's

A case samples every STEP-th picture of its span. -v names the pictures that differ, with their count and box.
disasm/notes/battle_status_render.md, "The red of a berserk character".
"""
import concurrent.futures as cf
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import playthrough as P  # noqa: E402
import battle_ab  # noqa: E402
import status_icon_cmp as I  # noqa: E402  (its port seed and cartridge run, and the picture readers)

GATO, MAGUS = I.STATE, os.path.join(I.ROOT, 'saves', 'field_re', 'magus_fight_before.state')
ALONE = [(0x100, 8)]                                          # (A: 0x100, right: 0x80, down: 0x20)


BLOW = ALONE + [(0, 592), (0x100, 4), (0, 16), (0x100, 4)]        # Crono attacks
# the party Marle, Lucca, Crono, every single tech and the one dual Aura Whirl (39), 99 MP (battle_ab.py's pokes_for)
AURA = ','.join('%X=%02X' % kv for kv in sorted(battle_ab.pokes_for([1, 2, 0], extra={0x283E: 0x80}).items()))


def on(*seats):
    return ','.join('%X=80' % (0x5E4E + 0x80 * k) for k in seats)


def off(*seats):
    return ','.join('%X=00' % (0x5E4E + 0x80 * k) for k in seats)


# name: (state, pad, pokes, first, last, step)
CASES = {
    'one': (GATO, ALONE, '600:%s' % on(1), 596, 1000, 3),
    'two': (GATO, ALONE, '600:%s' % on(0, 1), 596, 1000, 3),
    'two-come-and-go': (GATO, ALONE, '600:%s;1000:%s' % (on(0, 1), off(0, 1)), 996, 1300, 3),
    # both, and Crono left at 5 HP: GATO fells him, and his row is his own again (C1/30CC)
    'two-one-falls': (GATO, ALONE, '600:%s,5E30=05,5E31=00' % on(0, 1), 900, 1100, 2),
    # the three one after the other, and the three gone at once
    'three': (MAGUS, [], '300:%s;340:%s;380:%s;700:%s' % (on(0), on(1), on(2), off(0, 1, 2)), 290, 980, 3),
    # the status lands while Crono's own attack plays: at its close the turns of the seats that can no longer choose go (C1/8809),
    # and with an enemy that counters only after the counter
    'three-during-a-blow': (MAGUS, [(0, 300), (0x100, 4), (0, 20), (0x100, 4)], '360:%s' % on(0, 1, 2), 356, 900, 4),
    'two-during-a-blow': (GATO, BLOW, '660:%s' % on(0, 1), 656, 1300, 4),
    # Crono red while Magus's lightning works the fight's palettes, to the party's fall
    'one-under-a-spell': (MAGUS, [], '300:%s' % on(0), 620, 1060, 4),
    # Marle's turn waits and she turns berserk on the frame Crono's command is popped: she keeps the turn to the action's end
    'one-as-a-command-goes': (GATO, BLOW, '623:%s' % on(1), 618, 1000, 4),
    # Crono, 1 HP and a lifeline, falls to the counter to his own blow and gets up: Marle, berserk, loses her turn after that
    'one-and-a-lifeline': (GATO, BLOW, '660:5E4F=80,5E30=01,5E31=00,%s' % on(1), 656, 1600, 6),
    # Marle, Lucca, Crono; Crono (seat 2) confirms Aura Whirl, whose first participant is Marle (seat 0); Lucca turns berserk
    'one-under-a-dual': (GATO, ALONE + [(0, 632), (0x20, 4), (0, 12), (0x100, 4), (0, 12)] + [(0x20, 4), (0, 12)] * 8 +
                         [(0x100, 4), (0, 16), (0x100, 4)], '1:%s;860:%s' % (AURA, on(1)), 850, 1700, 6),
}


def run(name, verbose):
    I.STATE, I.PAD, pk, a, b, step = CASES[name]
    I.PAD = I.PAD + [(0, b + 4 - sum(n for _, n in I.PAD))]
    I.A, I.B, I.pokes = a, b, lambda: pk
    I.range = lambda x, y=None: range(x) if y is None else range(x, y, step)
    d = os.path.join(I.ROOT, 'build', '_berserk', '%s%d' % (name, os.getpid()))
    os.makedirs(d, exist_ok=True)
    P.TMP = d
    try:
        with cf.ThreadPoolExecutor(2) as ex:
            for j in [ex.submit(I.port, d), ex.submit(I.cart, d)]:
                j.result()
        same, bad = 0, []
        for f in range(a, b + 1, step):
            cp, q = os.path.join(d, 'co_f%d.raw' % f), I.seq.port_rgb(os.path.join(d, 'po_f%d.raw' % (f + I.LAG)))
            if q is None or not os.path.exists(cp):
                print('berserk: %s: picture f%d was not drawn' % (name, f))
                return 1
            c = I.seq.cart_rgb(cp)
            if c == q:
                same += 1
                continue
            px = [i // 3 for i in range(0, len(c), 3) if c[i:i + 3] != q[i:i + 3]]
            xs, ys = [k % 256 for k in px], [k // 256 for k in px]
            bad.append('f%d: %d px x%d-%d y%d-%d' % (f, len(px), min(xs), max(xs), min(ys), max(ys)))
        print("berserk: %s: %d of %d pictures are the cartridge's" % (name, same, len(range(a, b + 1, step))))
        if verbose:
            print('\n'.join('  ' + x for x in bad))
    finally:
        if not os.environ.get('BERSERK_KEEP'):
            shutil.rmtree(d, ignore_errors=True)
    return 0


def main():
    names = [a for a in sys.argv[1:] if a in CASES] or list(CASES)
    if len(names) == 1:
        return run(names[0], '-v' in sys.argv)
    rc = 0                                                    # one process a case: the readers keep the run's names in globals
    with cf.ThreadPoolExecutor(2) as ex:
        jobs = [ex.submit(subprocess.run, [sys.executable, os.path.abspath(__file__), n] + ['-v'] * ('-v' in sys.argv),
                          capture_output=True, text=True, errors='replace') for n in names]
        for j in jobs:
            r = j.result()
            rc |= r.returncode
            print((r.stdout + r.stderr[-400:]).rstrip())
    return rc


if __name__ == '__main__':
    sys.exit(main())
