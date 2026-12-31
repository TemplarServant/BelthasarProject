#!/usr/bin/env python3
r"""The lead's pose on a ladder's tile, the port against the cartridge.

    python tools/ladder_pose_cmp.py [run-on | menu ...]

C0/9E84's ladder arm (9E95-9EAE) picks the climb ($1680 = 1B) only for a vertical pad; for any other it zeroes the phase
and the timer and leaves the mode, so a lead who runs onto the rungs sideways stands there in the first frame of his run
until he goes up or down or leaves the tile. The tile's mode $1D34 is written by an accepted step and an arrival only; the
menu's way back clears it (C0/01CC -> C0/7F7E) and does not run the arrival, so there he stands up when the menu closes.

Both sides start from the playthrough's state 52_factory_floor and climb from 0EB into 0E6, to the top of its ladder.
  run-on: off the ladder to the right, back onto it at a run, the pad released.
  menu:   the same, then the menu opened and closed on the rungs.
Per drive the party's animation bytes ($1600 / $1680 / $0F00 pairs), its positions and $1D34, every frame of the span on the
port's frame of the same number, and the pose the span ends on:

    ladder-pose: run-on f209-f379: 171 frames, 0 differ, the lead ends on mode 06 frame 3B, $1D34 04

disasm/notes/field_ladder_anim.md sec. 6. Checks: ladder-pose-*-vs-cartridge.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import playthrough as P  # noqa: E402
import leg_window_cmp as W  # noqa: E402

CELLS = [('7E0197', 6), ('7E1D34', 1), ('7E1600', 16), ('7E1680', 16), ('7E0F00', 16), ('7E1800', 16), ('7E1880', 16)]
CLIMB = '0:1,90:8,10:180,0:20'                                  # 0EB's ladder, the load of 0E6, the top of its ladder (f209)
RUN_ON = CLIMB + ',10:20,80:40,0:10,41:40,0:20'                 # (41: B + left)
# name: the pad, the first frame graded, and what must have been seen for the span to say anything
DRIVES = {
    'run-on': (RUN_ON + ',0:40', 209),
    'menu': (RUN_ON + ',200:4,0:200,1:4,0:120', 602),           # X, then B; f602: the fade in is over, the main loop runs
}


def cartridge(state, pad):
    n = sum(k for _, k in pad)
    r = subprocess.run([P.CT, P.ROM, '--monitor', ','.join('%s:%d' % c for c in CELLS), '--from', state, '--input',
                        P.btnscript(pad), '--frames', str(n), '--diff'], cwd=ROOT, env=P.RULE, capture_output=True,
                       text=True, errors='replace')
    out = []
    for line in r.stdout.splitlines():
        m = re.match(r'\s*f(\d+)\s+(.*)', line)
        kv = dict(re.findall(r'\b([0-9A-F]{6})=([0-9A-F]+)', m.group(2))) if m else {}
        if all(a in kv for a, _ in CELLS):
            out.append((int(m.group(1)), tuple(kv[a] for a, _ in CELLS)))
    return out


def held(events, first, last):
    """{frame: row} over first..last from the rows on change."""
    out, cur, j = {}, None, 0
    for f in range(first, last + 1):
        while j < len(events) and events[j][0] <= f:
            cur = events[j][1]
            j += 1
        if cur is not None:
            out[f] = cur
    return out


def party(row):
    """The party's own pairs of each row ($0197 / $0199 / $019B: an object of no member keeps a seed's leftovers)."""
    objs = [int(row[0][k:k + 2], 16) for k in (0, 4, 8)]
    objs = [o for o in objs if not o & 0x81 and o < 16]
    return row[1], objs, [[c[2 * o:2 * o + 4] for o in objs] for c in row[2:]]


def main():
    legs = P.route()
    state = P.start_of(legs, next(i for i, l in enumerate(legs) if l['name'].startswith('53_')))
    P.need_state(state)
    work = os.path.join(ROOT, 'build', '_ladderpose')
    os.makedirs(work, exist_ok=True)
    P.TMP = work
    for name in sys.argv[1:] or list(DRIVES):
        pad, first = P.expand(DRIVES[name][0]), DRIVES[name][1]
        last = sum(k for _, k in pad) - 1
        c = held(cartridge(state, pad), first, last)
        p = held(W.port_timeline(state, [(0, 1)], pad, CELLS, work), first, last)
        if len(c) != last - first + 1 or len(p) != len(c):
            print('ladder-pose: %s NOT GRADED: %d cartridge and %d port frames of %d' % (name, len(c), len(p), last - first + 1))
            continue
        bad = [f for f in c if party(c[f]) != party(p[f])]
        for side, rows in (('cartridge', c), ('port', p)):
            if bad:
                print('  first f%d %s %s' % (bad[0], side, party(rows[bad[0]])))
        shape, objs, (_, mode, frame, _, _) = party(p[last])
        print('ladder-pose: %s f%d-f%d: %d frames, %d differ, the lead ends on mode %s frame %s, $1D34 %s'
              % (name, first, last, len(c), len(bad), mode[0][:2], frame[0][2:], shape))


if __name__ == '__main__':
    main()
