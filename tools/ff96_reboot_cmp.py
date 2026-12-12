#!/usr/bin/env python3
r"""Op FF 96, the script's cold reboot, port against the rule's cartridge on its one site: Magus's lost fight.

    python tools/ff96_reboot_cmp.py

Scene 0AC obj9 fn1 runs the fight (`D8 93 E0`), copies `$7F01EC` to a local (`48 EC 01 7F 19`) and, when it is not 0,
goes on at 0x03F6: Magus's poses, the fade (`F0 0F / F2`), `AD 3C` and 0x0416 `FF 96` -- C0/4181 spins on `$4210`, then
C0/0B4E and `JML FD/C000`, the reset entry. The fight sets `$7F01EC` when the party falls.

The state is the recipe's (tools/recipes/fxr_magus_fight_before.json -> saves/field_re/magus_fight_before.state): the
public Magus's-castle save, the room by the ROM's loader, the route's pad up the corridor and through Magus's scene, 88
frames before the fight, the party at 1 HP. No pad from there on either side: the fight is lost on Magus's first hit.

    ff96: <event>: cartridge f<N> port f<M>
    ff96: picture f<T> (<what>): <d> px differ at port <lag>

The events are `$7F01EC` = 01 (lost), `$0100` = 0000 (the reset's cleared location word) and `$0100` = 01B1 (the boot's
first location). The WRAM clear's own frames inside the cold init (storyline 00, `$011F` = 1: 21 frames after the reset
on the cartridge, the reset's frame in the port) are CPU time on a black screen with the NMI off -- not graded
(CLAUDE.md, timing artefacts). A picture is graded at the port frame that fits best in -6..+6.
The port's seed is the cartridge's WRAM, and its VRAM marked as known (CT_SEED_VRAM_KNOWN=1): the room's flames and
candle stands are tilemap words the scene wrote before the cut, which a WRAM image alone does not carry.

Regression check: field-op-ff96-reboot-vs-cartridge.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import playthrough as P  # noqa: E402

STATE = os.path.join(ROOT, 'saves', 'field_re', 'magus_fight_before.state')
WORK = os.path.join(ROOT, 'build', '_ff96', 'run%d' % os.getpid())
FRAMES = 2300
WATCH = [('loc', '7E0100', '0100', 2), ('lost', '7F01EC', '101EC', 1)]
EVENTS = [('the fight is lost ($7F01EC = 01)', 'lost', '01'), ('the reset ($0100 = 0000)', 'loc', '0000'),
          ("the boot's first location ($0100 = 01B1)", 'loc', 'B101')]
PICTURES = [(60, "Magus's chamber before the fight"), (1100, 'Magus over the fallen party'), (1760, 'the fade, black'),
            (2000, "the boot's picture"), (2300, "the boot's picture")]


def cartridge():
    r = subprocess.run([P.CT, '--monitor', ','.join('%s:%d' % (a, n) for _, a, _, n in WATCH), '--from', STATE,
                        '--btnscript', '0:%d' % FRAMES, '--diff'], cwd=ROOT, env=P.RULE, capture_output=True, text=True,
                       errors='replace')
    rows = []
    for l in r.stdout.splitlines():
        m = re.match(r'\s*f(\d+)\s+(.*)', l)
        if m:
            kv = dict(re.findall(r'([0-9A-F]{6})=([0-9A-F]+)', m.group(2)))
            rows.append((int(m.group(1)), {k: kv.get(a) for k, a, _, _ in WATCH}))
    return rows


def port():
    mon = list(P.MON)
    P.MON[:] = WATCH
    try:
        rows, _ = P.port_timeline(STATE, [(0, FRAMES)])
    finally:
        P.MON[:] = mon
    return rows


def first(rows, key, val, after=0):
    for f, kv in rows:
        if f >= after and kv.get(key) == val:
            return f
    return None


def main():
    if not os.path.exists(STATE):
        print('ff96: no state (python tools/fixtures.py make %s)' % os.path.relpath(STATE, ROOT))
        return 1
    os.makedirs(WORK, exist_ok=True)
    P.TMP = WORK
    os.environ['CT_SEED_VRAM_KNOWN'] = '1'
    c, p = cartridge(), port()
    after_c = after_p = 1                                 # (each event after the one before it)
    for what, key, val in EVENTS:
        fc, fp = first(c, key, val, after_c), first(p, key, val, after_p)
        print('ff96: %s: cartridge %s port %s' % (what, 'f%d' % fc if fc is not None else 'never',
                                                  'f%d' % fp if fp is not None else 'never'))
        after_c, after_p = (fc or after_c) + 1, (fp or after_p) + 1
    for t, what in PICTURES:
        pad = [(0, t)]
        _, pics = P.port_timeline(STATE, pad)
        cp = P.oracle_picture(STATE, pad)
        if not pics:
            print('ff96: picture f%d (%s): the port drew no picture' % (t, what))
            continue
        k, n = P.picture_grade(cp, pics)
        print('ff96: picture f%d (%s): %d px differ at port %+d' % (t, what, n, k))
    return 0


if __name__ == '__main__':
    sys.exit(main())
