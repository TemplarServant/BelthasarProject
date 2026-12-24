#!/usr/bin/env python3
r"""The soft reset, port against the rule's cartridge: L+R+Select+Start held alone on the field.

    python tools/soft_reset_cmp.py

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

    soft-reset: <where> <pad>: resets (C0/FF00): cartridge f<N>... port f<M>...
    soft-reset: <where> <pad>: <event>: cartridge f<N> port f<M>
    soft-reset: world map: the boot's locations: <the same|DIFFERENT> -- <loc>@f<N> ...
    soft-reset: <pad>: picture f<T> (<what>): <d> px differ at port <lag>

The resets are the frames the cartridge reaches C0/FF00 (--hookpc) and the port's `reset: C2/851B` lines; the event is
`$0100` = 01B1, the boot's first location. The WRAM clear's own frame is not graded: on the cartridge it is inside the
cold init, CPU time with the NMI off (CLAUDE.md, timing artefacts). Regression check: field-soft-reset-lrselstart-vs-cartridge.
"""
import json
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
COMBO = 0xC0C                                          # serial order: L 400, R 800, Select 4, Start 8
X = [(0, 30), (0x200, 2)]
BACK = X + [(0, 60), (1, 2)]
MENU_FIELD = os.path.join(ROOT, 'saves', 'battle_re', 'party3_field.state')
MENU_SHOP = os.path.join(ROOT, 'saves', 'field_re', 'shop90_lake.state')
MENUS = [('field X menu', MENU_FIELD, X + [(0, 80)]), ('field, the light going down to the menu', MENU_FIELD, X + [(0, 6)]),
         ("field, the menu's NMI-off init", MENU_FIELD, X + [(0, 18)]), ('field, lit again after the menu', MENU_FIELD, BACK + [(0, 75)]),
         ('world X menu', CASES[1][1], X + [(0, 80)]), ('world, the light going down to the menu', CASES[1][1], X + [(0, 6)]),
         ("world, the menu's NMI-off stash", CASES[1][1], X + [(0, 18)]), ('world, lit again after the menu', CASES[1][1], BACK + [(0, 75)]),
         ('field, paused', MENU_FIELD, [(0, 20), (8, 2), (0, 20)]),
         ('battle, paused', CASES[2][1], [(0, 4), (0x100, 8), (0, 480), (8, 2), (0, 20)]),
         ('shop', MENU_SHOP, [(0, 11), (0x100, 2), (0, 150)]), ('shop, the light going down to it', MENU_SHOP, [(0, 11), (0x100, 2), (0, 8)])]
# The NMIs that are not those modules': the combo held from inside each stretch, so the first frame that hears it resets. (A
# stage's opening is C3/0548, no pad; the stage's own is C3/0A9E, which asks $0396: the title's first 50 frames and the ending.)
STAGES = [("the title's opening", CASES[1][1], [(0, 30), (COMBO, 3), (0, 87)], 114),
          ("the race's opening", os.path.join(ROOT, 'saves', 'attract_race_handoff_f6150.state'), [(0, 10)], 46),
          ('the race', os.path.join(ROOT, 'saves', 'attract_race_handoff_f6150.state'), [(0, 200)], 3),
          ('the ending', os.path.join(ROOT, 'saves', 'ending_re', 'ending_pre_ff2b.state'), [(0, 140)], 260),
          ("the fight's boot", CASES[2][1], [(0, 4), (0x100, 8), (0, 216)], 50)]
WARP = os.path.join(ROOT, 'saves', 'field_re', 'scene8_gate_warp_f2300.state')
MAP_UP = [(0, 30), (4, 2), (0, 178)]                    # Select on the overworld: the world map, up from f136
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
    """The frames the cartridge resets on: FD/C000, where both C0:FF00 and a $C3 stage's 00:FF00 go (--hookpc numbers a frame
    one lower than --monitor: +1)."""
    r = subprocess.run([P.CT, '--hookpc', 'FDC000', '--from', STATE, '--btnscript', P.btnscript(pad), '--frames',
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
    resets = [int(m.group(1)) for m in re.finditer(r'^reset: C[23]/\w+ L\+R.* cold init at f(\d+)', P.PORT_STDOUT, re.M)]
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


def warp():
    """The gate warp (NMI FD/DE15, no pad): the cartridge from a state 17 frames before one, the port through the telepod's
    (check field-scene8-gate-warp-flow's own drive), the combo held through it on both."""
    pad = [(0, 24), (COMBO, 700)]
    global STATE
    STATE = WARP
    c = cartridge_resets(pad)
    ck = next(k for k in json.load(open(os.path.join(ROOT, 'tools', 'regress_checks.json'), encoding='utf-8'))['checks']
              if k['name'] == 'field-scene8-gate-warp-flow')
    a = [os.path.join(ROOT, x) if x.startswith('build/Belthasar') else x for x in ck['argv']]
    i, n, keys = a.index('--walkscript') + 1, 0, []
    for k in a[i].split(','):
        if n < 2520:
            keys.append(k)
            n += int(k.split(':')[1])
    a[i] = ','.join(keys + ['H%X:%d' % (COMBO, 3390 - n), 'n:200'])
    out = subprocess.run(a, cwd=ROOT, env=dict(os.environ, **ck['env']), capture_output=True, text=True, errors='replace').stdout
    p = re.findall(r'^reset: C[23]/\w+ L\+R.* cold init at f(\d+)', out, re.M)
    end = re.search(r'^gatewarp: op-0xFF 80 ran (\d+) frames', out, re.M)
    print('soft-reset: the gate warp: resets: cartridge %s port %s (the port\'s warp ran %s frames)' % (
        ' '.join('f%d' % f for f in c) or 'none', ' '.join('f' + f for f in p) or 'none', end.group(1) if end else 'no'))


def locations(rows, at):
    out, last = [], None
    for f, kv in rows:
        v = kv.get('loc')
        if v and v != last and f > at + 10:
            out.append('%s@f%d' % (v[2:] + v[:2], f))
        last = v or last
    return out


def main():
    global STATE
    for st in [c[1] for c in CASES + MENUS + STAGES] + [WARP]:
        if not os.path.exists(st):
            print('soft-reset: no state (python tools/fixtures.py make %s)' % os.path.relpath(st, ROOT))
            return 1
    os.makedirs(WORK, exist_ok=True)
    P.TMP = WORK
    for where, STATE, pre in CASES:
        for name, pad in pads(pre):
            report('%s %s' % (where, name), pad)
    for where, STATE, pre in MENUS:
        report(where, pre + [(COMBO, 3), (0, 90)])
    for where, STATE, pre, n in STAGES:
        at, pad = sum(k for _, k in pre), pre + [(COMBO, n), (0, 30)]
        c, (_, r) = ([f for f in cartridge_resets(pad) if f > at], port(pad))
        print('soft-reset: %s, held from f%d to f%d: first reset: cartridge %s port %s' % (where, at, at + n - 1, *(
            next(('f%d' % f for f in q if f > at), 'none') for q in (c, r))))
    warp()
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
