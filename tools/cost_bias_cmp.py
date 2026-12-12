#!/usr/bin/env python3
"""What depends on the cycle PRICES (ROADMAP D6; disasm/notes/cost_price_dependence.md).

A measurement, not a check of the game: each priced class -- the location load, the reload after a menu, the menu's
open, a $C3 stage's opening, a sound transfer that costs frames -- is moved by whole frames (CT_COSTBIAS, a switch that
exists for this tool) and the run is compared with the unmoved one on ANCHORS: the game's own events (every load, every
battle's start, the run's end), not frame numbers. At each anchor the port prints the play clock, the field's random
cursor and hashes of the party/inventory block and of the story's flags (CT_COSTSIG). A class is

  timing only   when the anchors come in the same order with the same party and story -- only `f` and the clock move;
  rolls         when the random cursor at an anchor changes too (the class the owner's decision of 2026-11-07 names);
  behaviour     when the order of anchors, the party block or the story's flags change.

    python tools/cost_bias_cmp.py [--frames N] [--bias N] [--only attract,x-menu,...] [--out DIR]

Signature: `cost-bias: <scenario> <class>:<n> -- <k> applied, anchors <a>/<b> same order, clock <c> rng <r> party <p>
story <s> differ, shift <first>..<last> frames -> <verdict>` per run and `cost-bias: done, <n> run(s)` at the end.
"""
import argparse
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIELD = os.path.join(ROOT, 'build', 'Belthasar.exe')
CLASSES = ('load', 'reload', 'menu', 'stage', 'snd')
# name, scene, seed WRAM, walkscript, frames (the field drives of tools/menu_shell_cmp.py, run past the menu's close; the
# world's menu is not here: its stash and return are fixed counts in the world's loop, not a price this switch moves)
DRIVES = [
    ('x-menu', 130, 'saves/battle_re/party3_field.lakewram', 'n:5,m:1,n:55,b:1,n:200', 260),
    ('shop', 5, 'saves/field_re/shop90.lakewram', 'n:11,a:1,n:419,b:1,n:200', 630),
]
SIG = re.compile(r'^costsig: (\w+) ([0-9A-F]+) f(-?\d+) clock=([0-9A-F]+) rng=([0-9A-F]+) party=([0-9A-F]+) story=([0-9A-F]+)')


def run(scn, bias, frames, out):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_COSTSIG='1')
    if bias:
        env['CT_COSTBIAS'] = bias
    tag = '%s_%s' % (scn, (bias or 'base').replace(':', ''))
    log = os.path.join(out, tag + '.txt')
    if scn == 'attract':     # from power-on on an erased cart, as tools/attract_divergence.py --vehicle boot
        srm = os.path.join(out, tag + '.srm')
        if os.path.exists(srm):
            os.remove(srm)
        env.update(CT_AUDIO_LOCKSTEP='1', CT_SRAM=srm, CT_SRAM_FRESH='1', CT_SHOTS=os.path.join(out, tag),
                   CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1')
        argv = [FIELD, '--assets', 'ct_assets.dat', '--boot']
    else:
        d = [x for x in DRIVES if x[0] == scn][0]
        argv = [FIELD, '--assets', 'ct_assets.dat', '--scene', str(d[1]), '--loadwram', d[2], '--selftest',
                os.path.join(out, tag + '.raw'), '--frames', str(d[4]), '--walkscript', d[3]]
    with open(log, 'w') as fo:
        subprocess.run(argv, cwd=ROOT, env=env, stdout=fo, stderr=subprocess.DEVNULL, timeout=1800)
    sigs, applied = [], 0
    for ln in open(log, errors='replace'):
        m = SIG.match(ln)
        if m:
            sigs.append((m.group(1) + ' ' + m.group(2), int(m.group(3)), m.group(4), m.group(5), m.group(6), m.group(7)))
        elif ln.startswith('costbias: '):
            applied += 1
    return sigs, applied


def compare(base, got):
    n = min(len(base), len(got))
    order = 0
    while order < n and base[order][0] == got[order][0]:
        order += 1
    diff = [0, 0, 0, 0]
    shifts = []
    for i in range(order):
        shifts.append(got[i][1] - base[i][1])
        for k in range(4):
            if base[i][2 + k] != got[i][2 + k]:
                diff[k] += 1
    return order, diff, shifts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--frames', type=int, default=11400)
    ap.add_argument('--bias', type=int, default=1)
    ap.add_argument('--only', default='')
    ap.add_argument('--out', default=os.path.join(ROOT, 'build', '_costbias'))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    scns = ['attract'] + [d[0] for d in DRIVES]
    if a.only:
        scns = [s for s in scns if s in a.only.split(',')]
    runs = 0
    for scn in scns:
        if scn != 'attract' and not os.path.exists(os.path.join(ROOT, [d for d in DRIVES if d[0] == scn][0][2])):
            print('cost-bias: %s SKIP (its seed is not here)' % scn)
            continue
        base, _ = run(scn, '', a.frames, a.out)
        print('cost-bias: %s base -- %d anchor(s)' % (scn, len(base)), flush=True)
        for c in CLASSES:
            bias = '%s:%d' % (c, a.bias)
            got, applied = run(scn, bias, a.frames, a.out)
            runs += 1
            if not applied:
                print('cost-bias: %s %s -- 0 applied (the scenario has no such stretch)' % (scn, bias), flush=True)
                continue
            order, diff, shifts = compare(base, got)
            full = order == len(base) == len(got) or (scn == 'attract' and order >= min(len(base), len(got)) - 1)
            verdict = ('BEHAVIOUR' if not full or diff[2] or diff[3] else 'rolls' if diff[1] else 'timing only')
            print('cost-bias: %s %s -- %d applied, anchors %d/%d same order, clock %d rng %d party %d story %d differ, '
                  'shift %s..%s frames -> %s' % (scn, bias, applied, order, len(base), diff[0], diff[1], diff[2], diff[3],
                                                shifts[0] if shifts else '-', shifts[-1] if shifts else '-', verdict),
                  flush=True)
    print('cost-bias: done, %d run(s)' % runs)
    return 0


if __name__ == '__main__':
    sys.exit(main())
