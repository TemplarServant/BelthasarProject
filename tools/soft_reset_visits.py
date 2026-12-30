#!/usr/bin/env python3
r"""The soft reset ends every visit, port against the rule's cartridge: one tap of L+R+Select+Start wherever else the game can be.

    python tools/soft_reset_visits.py [-jN] [text of a visit's name]

A 3-frame tap at a chosen frame, where a test of the buttons runs and where none does (disasm/notes/reset.md): the menu's way
back (the reload has the NMI off), a door on the frame its change of room commits, the race, the title before and after
7E:5D4A lets the reset through ($0396), a fight's boot ($7E = 0: CD/09F1 reads no pad) and its exit tail (D1/F4C0), op FF's
jump (C0/3FD3, no NMI), a gate warp (FD/DE15 reads none), the Load list of a cartridge with a saved game. Two taps are other
buttons on the title. A tap the cartridge takes is followed to the boot's 01B1 and the picture at the end is compared:
nothing of the visit may be left.

    soft-reset visit: <what>, tap f<T>: <reset|no reset> on both -- <loc>@f<N> [(port +-1)] ...; f<E>: <d> px differ at port <lag>
    soft-reset visit: <what>, tap f<T>: DIFFERENT -- cartridge <loc>@f<N> ..., port <loc>@f<M> ...; f<E>: ...

One frame allowed: the driver's upload in the cold init (C7/0000) ends with the SPC's own clock.
Regression check: soft-reset-ends-every-visit-vs-cartridge.
"""
import io
import os
import re
import sys
from concurrent.futures import ProcessPoolExecutor
from contextlib import redirect_stdout

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import soft_reset_cmp as S  # noqa: E402

P, ROOT, COMBO = S.P, S.ROOT, S.COMBO
BATTERY = os.path.join(ROOT, 'saves', 'ct_real_save.srm')
GATO = os.path.join(ROOT, 'saves', 'battle_re', 'gato_press_action.state')
MASH = [(0x100, 4), (0, 4)]
# (what, state, the pad before the tap, frames after it, battery[, the buttons of the tap: the combo])
VISITS = [('field, the reload after the menu', S.MENU_FIELD, S.BACK + [(0, 12)], 300, None),
          ('world, the reload after the menu', S.CASES[1][1], S.BACK + [(0, 12)], 300, None),
          ("a door, the frame its change of room commits", os.path.join(ROOT, 'saves', 'field_re', 'scene468_stairs_to_120.state'),
           [(0x80, 163)], 300, None),
          ('a door, the first frame of its load', os.path.join(ROOT, 'saves', 'field_re', 'scene468_stairs_to_120.state'), [(0x80, 164)], 300, None),
          ("the race, the op's jump with the NMI off", os.path.join(ROOT, 'saves', 'race_re', 'race_user.state'),
           [(0, 30), (0x100, 2), (0, 34)], 300, None),
          ('the race', os.path.join(ROOT, 'saves', 'race_re', 'race_user.state'), [(0, 30), (0x100, 2), (0, 400)], 700, None),
          ('the title, $0396 set', 'boot', [(0, 150)], 300, None), ('the title, its last closed frame', 'boot', [(0, 185)], 300, None),
          ('the title, $0396 clear', 'boot', [(0, 188)], 400, None),
          ('the title, Start with L and R held', 'boot', [(0, 250), (0xC00, 6)], 300, None, 0xC08),
          ('the title, Up alone', 'boot', [(0, 250)], 300, None, 0x10),
          ("a fight's entry, the field's NMI", GATO, [(0x100, 8), (0, 210)], 300, None),
          ("a fight's boot", GATO, [(0x100, 8), (0, 240)], 300, None), ('a fight, its first latch', GATO, [(0x100, 8), (0, 270)], 300, None),
          ("a fight's exit tail", os.path.join(ROOT, 'saves', 'battle_re', 'gato_wait.state'), MASH * 273 + [(0, 6)], 300, None),
          ('the field after the fight', os.path.join(ROOT, 'saves', 'battle_re', 'gato_wait.state'), MASH * 275 + [(0, 2)], 300, None),
          ("a gate warp, the op's fade", os.path.join(ROOT, 'saves', 'field_re', 'scene8_gate_c2200.state'), [(0, 100)], 300, None),
          ('a gate warp', os.path.join(ROOT, 'saves', 'field_re', 'scene8_gate_c2200.state'), [(0, 180)], 300, None),
          ('the Load list, into the demo', 'boot', [(0, 133), (8, 2), (0, 100), (8, 2), (0, 100), (8, 2), (0, 21)], 2600, BATTERY)]


def visit(what, state, pre, after, battery, tap=COMBO):
    S.STATE = state
    pad, at = pre + [(tap, 3), (0, after)], sum(n for _, n in pre)
    rule = P.RULE
    if battery:
        P.RULE = dict(rule, CT_ORACLE_SRAM=battery)
    try:
        rows, cp = S.cartridge(pad), P.oracle_picture(state, pad)
    finally:
        P.RULE = rule
    mon = list(P.MON)
    P.MON[:] = S.WATCH
    try:
        prow, pics = P.port_timeline(state, pad, battery=battery)
    finally:
        P.MON[:] = mon
    c, p = ([w.split('@f') for w in S.locations(r, at - 9) if not w.startswith('0000')] for r in (rows, prow))
    took = bool(re.search(r'^reset: C[23]/', P.PORT_STDOUT, re.M))
    late = [int(b[1]) - int(a[1]) for a, b in zip(c, p)]
    same = [a[0] for a in c] == [b[0] for b in p] and took == any(a[0] == '01B1' for a in c) and all(abs(d) <= 1 for d in late)
    k, n = P.picture_grade(cp, pics)
    print('soft-reset visit: %s, tap f%d: %s -- %s; f%d: %s px differ at port %+d' % (
        what, at, 'DIFFERENT' if not same else 'reset on both' if took else 'no reset on both',
        ' '.join('%s@f%s%s' % (a[0], a[1], ' (port %+d)' % d if d else '') for a, d in zip(c, late)) or 'the visit goes on'
        if same else 'cartridge %s, port %s' % tuple(' '.join('@f'.join(w) for w in r) or 'goes on' for r in (c, p)),
        at + 3 + after, n, k if k is not None else 99))


def one(v):
    P.TMP = os.path.join(S.WORK, 'visit%d' % VISITS.index(v))
    os.makedirs(P.TMP, exist_ok=True)
    said = io.StringIO()
    with redirect_stdout(said):
        visit(*v)
    return said.getvalue()


def main():
    jobs = next((int(a[2:]) for a in sys.argv[1:] if a.startswith('-j')), 3)
    want = next((a for a in sys.argv[1:] if not a.startswith('-j')), '')
    visits = [v for v in VISITS if want in v[0]]
    for need in {v[1] for v in visits if v[1] != 'boot'} | {v[4] for v in visits if v[4]}:
        if not os.path.exists(need):
            print('soft-reset visit: no %s (python tools/fixtures.py make)' % os.path.relpath(need, ROOT))
            return 1
    with ProcessPoolExecutor(jobs) as ex:
        for text in ex.map(one, visits):
            print(text, end='', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
