#!/usr/bin/env python3
r"""The soft reset, port against the rule's cartridge: L+R+Select+Start held alone on the field.

    python tools/soft_reset_cmp.py [visits]

C2/84F0, the pad latch every module's NMI runs (C2/84D2), ends its hardware read with `2851B LDA $4218 / CMP #3030 / BNE
/ JML C0FF00`: L, R, Select and Start, and nothing else, reset the machine -- C0:FF00 -> FD:C000 -> the cold init C0/000E,
which clears the WRAM and boots through location 0 to 1B1 and the title. No flag gates it. The cold init runs with the NMI
off, so a combo still held does not reset again until the boot's NMI runs the latch.

Three states, one per module whose NMI runs the latch: Guardia Forest by the Power Tab (field, location 013), the
overworld (1F0) and GATO's fight (battle), each made by its recipe (python tools/fixtures.py make). Two pads each: a tap (3 frames) and a long hold (240 frames, through the boot:
the machine resets again each time the boot's first NMI runs the latch, until the combo is let go).

Then the menus, whose NMI (C2/8420 -> C2/8473) runs the same latch: a 3-frame tap with the X menu up, while the light goes
down before it, and once the field or the world is lit again; in the shop; and one tap inside each stretch the caller runs with
the NMI off (the menu's init chain, the world's stash), where no latch looks and nothing resets. And one with the world map up,
followed into the demo the boot plays: its own overworld (1F5) must not take up the map the reset left.

`visits`: one 3-frame tap at a chosen frame of everything else that can be on the screen, where a test of the buttons runs and
where none does (VISITS): the menu's way back (the reload has the NMI off), the race, the title before and after 7E:5D4A lets
the reset through ($0396), a fight's boot ($7E = 0: CD/09F1 reads no pad) and its exit tail (D1/F4C0), a gate warp (its NMI
FD/DE15 reads none), the Load list of a cartridge with a saved game. The stages' own test is C3/0AA5-0AB5 (`JML $00FF00`, the same reset). A
tap the cartridge takes is followed to the boot's 01B1, and the picture at the end is compared: nothing of the visit may be left.

    soft-reset: <where> <pad>: resets (C0/FF00): cartridge f<N>... port f<M>...
    soft-reset: <where> <pad>: <event>: cartridge f<N> port f<M>
    soft-reset: world map: the boot's locations: <the same|DIFFERENT> -- <loc>@f<N> ...
    soft-reset: <pad>: picture f<T> (<what>): <d> px differ at port <lag>
    soft-reset visit: <what>, tap f<T>: <reset|no reset> on both -- <loc>@f<N> [(port +-1)] ...; f<E>: <d> px differ at port <lag>
    soft-reset visit: <what>, tap f<T>: DIFFERENT -- cartridge <loc>@f<N> ..., port <loc>@f<M> ...; f<E>: ...

The resets are the frames the cartridge reaches C0/FF00 (--hookpc) and the port's `reset: C2/851B` lines; the event is
`$0100` = 01B1, the boot's first location. The WRAM clear's own frame is not graded: on the cartridge it is inside the
cold init, CPU time with the NMI off (CLAUDE.md, timing artefacts). `visits` grades 01B1
and what follows it, one frame allowed: the driver's upload in the cold init (C7/0000) ends with the SPC's own clock. Checks:
field-soft-reset-lrselstart-vs-cartridge, soft-reset-ends-every-visit-vs-cartridge (`visits`).
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import playthrough as P  # noqa: E402

CASES = [('field', os.path.join(ROOT, 'saves', 'field_re', 's19_power_tab.state'), [(0, 50)]),   # Guardia Forest, 013
         ('world', os.path.join(ROOT, 'saves', 'ow_w0.state'), [(0, 30)]),                         # the overworld 1F0
         # the field before GATO's fight: A boots it, and the combo comes 300 frames into the fight
         ('battle', os.path.join(ROOT, 'saves', 'battle_re', 'gato_press_action.state'), [(0x100, 8), (0, 300)])]
X = [(0, 30), (0x200, 2)]
BACK = X + [(0, 60), (1, 2)]
MENU_FIELD = os.path.join(ROOT, 'saves', 'battle_re', 'party3_field.state')
MENU_SHOP = os.path.join(ROOT, 'saves', 'field_re', 'shop90_lake.state')
MENUS = [('field X menu', MENU_FIELD, X + [(0, 80)]), ('field, the light going down to the menu', MENU_FIELD, X + [(0, 6)]),
         ("field, the menu's NMI-off init", MENU_FIELD, X + [(0, 18)]), ('field, lit again after the menu', MENU_FIELD, BACK + [(0, 75)]),
         ('world X menu', CASES[1][1], X + [(0, 80)]), ('world, the light going down to the menu', CASES[1][1], X + [(0, 6)]),
         ("world, the menu's NMI-off stash", CASES[1][1], X + [(0, 18)]), ('world, lit again after the menu', CASES[1][1], BACK + [(0, 75)]),
         ('shop', MENU_SHOP, [(0, 11), (0x100, 2), (0, 150)]), ('shop, the light going down to it', MENU_SHOP, [(0, 11), (0x100, 2), (0, 8)])]
MAP_UP = [(0, 30), (4, 2), (0, 178)]                    # Select on the overworld: the world map, up from f136
BATTERY = os.path.join(ROOT, 'saves', 'ct_real_save.srm')
GATO = os.path.join(ROOT, 'saves', 'battle_re', 'gato_press_action.state')
MASH = [(0x100, 4), (0, 4)]
COMBO = 0xC0C                                          # serial order: L 400, R 800, Select 4, Start 8
# (what, state, the pad before the tap, frames after it, battery[, the buttons of the tap: the combo])
VISITS = [('field, the reload after the menu', MENU_FIELD, BACK + [(0, 12)], 300, None),
          ('world, the reload after the menu', CASES[1][1], BACK + [(0, 12)], 300, None),
          ("a door, the frame its change of room commits", os.path.join(ROOT, 'saves', 'field_re', 'scene468_stairs_to_120.state'),
           [(0x80, 163)], 300, None),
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
STATE = CASES[0][1]
WORK = os.path.join(ROOT, 'build', '_softreset', 'run%d' % os.getpid())


def pads(pre):
    return [('tap', pre + [(COMBO, 3), (0, 250)]), ('hold', pre + [(COMBO, 240), (0, 60)])]
WATCH = [('loc', '7E0100', '0100', 2)]
PICTURES = [(40, 'the forest before the press'), (700, 'the attract after the reboot')]


def cartridge(pad):
    r = subprocess.run([P.CT, '--monitor', ','.join('%s:%d' % (a, n) for _, a, _, n in WATCH), '--from', STATE,
                        '--btnscript', P.btnscript(pad), '--frames', str(sum(n for _, n in pad)), '--diff'], cwd=ROOT,
                       env=P.RULE, capture_output=True, text=True, errors='replace')
    rows = []
    for l in r.stdout.splitlines():
        m = re.match(r'\s*f(\d+)\s+(.*)', l)
        if m:
            kv = dict(re.findall(r'([0-9A-F]{6})=([0-9A-F]+)', m.group(2)))
            rows.append((int(m.group(1)), {k: kv.get(a) for k, a, _, _ in WATCH}))
    return rows


def cartridge_resets(pad):
    """The frames the cartridge reaches C0/FF00 (--hookpc numbers a frame one lower than --monitor: +1)."""
    r = subprocess.run([P.CT, '--hookpc', 'FF00', '--from', STATE, '--btnscript', P.btnscript(pad), '--frames',
                        str(sum(n for _, n in pad))], cwd=ROOT, env=P.RULE, capture_output=True, text=True,
                       errors='replace')
    return [int(m.group(1)) + 1 for m in re.finditer(r'^\s*f(\d+)\s+visits=[1-9]', r.stdout, re.M)]


def port(pad):
    mon = list(P.MON)
    P.MON[:] = WATCH
    try:
        rows, _ = P.port_timeline(STATE, pad)
    finally:
        P.MON[:] = mon
    resets = [int(m.group(1)) for m in re.finditer(r'^reset: C2/851B .* cold init at f(\d+)', P.PORT_STDOUT, re.M)]
    return rows, resets


def events(rows):
    """Each change of the location word to 0000 or 01B1, in order, after frame 0."""
    out, last = [], None
    for f, kv in rows:
        v = kv.get('loc')
        if v != last and f > 0 and v == 'B101':
            out.append((f, v))
        last = v
    return out


def report(name, pad):
    cr = cartridge_resets(pad)
    prow, pr = port(pad)
    print('soft-reset: %s: resets (C0/FF00): cartridge %s port %s' % (name, ' '.join('f%d' % f for f in cr) or 'none',
                                                                  ' '.join('f%d' % f for f in pr) or 'none'))
    c, p = events(cartridge(pad)), events(prow)
    for i in range(max(len(c), len(p))):
        fc = c[i] if i < len(c) else None
        fp = p[i] if i < len(p) else None
        what = "the boot's first location ($0100 = 01B1)"
        print('soft-reset: %s: %s: cartridge %s port %s' % (name, what, 'f%d' % fc[0] if fc else 'never',
                                                            'f%d' % fp[0] if fp else 'never'))


def locations(rows, at):
    out, last = [], None
    for f, kv in rows:
        v = kv.get('loc')
        if v and v != last and f > at + 10:
            out.append('%s@f%d' % (v[2:] + v[:2], f))
        last = v or last
    return out


def visit(what, state, pre, after, battery, tap=COMBO):
    global STATE
    STATE = state
    pad, at = pre + [(tap, 3), (0, after)], sum(n for _, n in pre)
    rule = P.RULE
    if battery:
        P.RULE = dict(rule, CT_ORACLE_SRAM=battery)
    try:
        rows, cp = cartridge(pad), P.oracle_picture(state, pad)
    finally:
        P.RULE = rule
    mon = list(P.MON)
    P.MON[:] = WATCH
    try:
        prow, pics = P.port_timeline(state, pad, battery=battery)
    finally:
        P.MON[:] = mon
    c, p = ([w.split('@f') for w in locations(r, at - 9) if not w.startswith('0000')] for r in (rows, prow))
    took = bool(re.search(r'^reset: C[23]/', P.PORT_STDOUT, re.M))
    late = [int(b[1]) - int(a[1]) for a, b in zip(c, p)]
    same = [a[0] for a in c] == [b[0] for b in p] and took == any(a[0] == '01B1' for a in c) and all(abs(d) <= 1 for d in late)
    k, n = P.picture_grade(cp, pics)
    print('soft-reset visit: %s, tap f%d: %s -- %s; f%d: %s px differ at port %+d' % (
        what, at, 'DIFFERENT' if not same else 'reset on both' if took else 'no reset on both',
        ' '.join('%s@f%s%s' % (a[0], a[1], ' (port %+d)' % d if d else '') for a, d in zip(c, late)) or 'the visit goes on'
        if same else 'cartridge %s, port %s' % tuple(' '.join('@f'.join(w) for w in r) or 'goes on' for r in (c, p)),
        at + 3 + after, n, k if k is not None else 99))


def main():
    global STATE
    visits = sys.argv[1:] == ['visits']
    for st in [v[1] for v in VISITS if v[1] != 'boot'] if visits else [c[1] for c in CASES + MENUS]:
        if not os.path.exists(st):
            print('soft-reset: no state (python tools/fixtures.py make %s)' % os.path.relpath(st, ROOT))
            return 1
    os.makedirs(WORK, exist_ok=True)
    P.TMP = WORK
    if visits:
        for v in VISITS:
            visit(*v)
        return 0
    for where, STATE, pre in CASES:
        for name, pad in pads(pre):
            report('%s %s' % (where, name), pad)
    for where, STATE, pre in MENUS:
        report(where, pre + [(COMBO, 3), (0, 90)])
    STATE = CASES[1][1]
    pad = MAP_UP + [(COMBO, 3), (0, 2600)]
    at = sum(n for _, n in MAP_UP)
    cr, (prow, pr) = cartridge_resets(pad), port(pad)
    c, p = locations(cartridge(pad), at), locations(prow, at)
    print('soft-reset: world map: resets (C0/FF00): cartridge %s port %s' % tuple(
        ' '.join('f%d' % f for f in r) or 'none' for r in (cr, pr)))
    print("soft-reset: world map: the boot's locations: %s -- %s%s" % (
        'the same' if c == p and c else 'DIFFERENT', ' '.join(c), '' if c == p else ' | port ' + ' '.join(p)))
    STATE = CASES[0][1]
    for t, what in PICTURES:
        pad = [(0, t)] if t <= 50 else [(0, 50), (COMBO, 3), (0, t - 53)]
        _, pics = P.port_timeline(STATE, pad)
        cp = P.oracle_picture(STATE, pad)
        if not pics:
            print('soft-reset: picture f%d (%s): the port drew no picture' % (t, what))
            continue
        k, n = P.picture_grade(cp, pics)
        print('soft-reset: picture f%d (%s): %d px differ at port %+d' % (t, what, n, k))
    return 0


if __name__ == '__main__':
    sys.exit(main())
