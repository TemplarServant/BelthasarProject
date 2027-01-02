#!/usr/bin/env python3
"""What depends on how long a SOUND takes to be sent (ROADMAP D6; disasm/notes/cost_price_dependence.md).

A measurement, not a check of the game: each sound transfer that costs frames (a song, a fight's sample set) is made n frames
longer (CT_COSTBIAS=snd:<n>) and the attract is compared with the unmoved one on ANCHORS: the game's own events (every load,
every battle's start), not frame numbers. At each anchor the port prints the play clock, the field's random cursor and hashes of
the party/inventory block and of the story's flags (CT_COSTSIG). The change is

  timing only   when the anchors come in the same order with the same party and story -- only `f` and the clock move;
  rolls         when the random cursor at an anchor changes too (the class the owner's decision of 2026-11-07 names);
  behaviour     when the order of anchors, the party block or the story's flags change.

The loads, the menus and the stages -- time the game does not run in -- are tools/load_frames_table.py's `bias`.

    python tools/cost_bias_cmp.py [--frames N] [--bias N] [--out DIR]

Signature: `cost-bias: attract snd:<n> -- <k> applied, anchors <a>/<b> same order, clock <c> rng <r> party <p> story <s> differ,
shift <first>..<last> frames -> <verdict>`.
"""
import argparse
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIELD = os.path.join(ROOT, 'build', 'Belthasar.exe')
SIG = re.compile(r'^costsig: (\w+) ([0-9A-F]+) f(-?\d+) clock=([0-9A-F]+) rng=([0-9A-F]+) party=([0-9A-F]+) story=([0-9A-F]+)')


def run(bias, frames, out):
    """The attract from power-on on an erased cart, as tools/attract_divergence.py --vehicle boot: its anchors, and how many transfers moved."""
    tag = 'attract_' + (bias or 'base').replace(':', '')
    log, srm = os.path.join(out, tag + '.txt'), os.path.join(out, tag + '.srm')
    if os.path.exists(srm):
        os.remove(srm)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_COSTSIG='1', CT_COSTBIAS=bias,
               CT_AUDIO_LOCKSTEP='1', CT_SRAM=srm, CT_SRAM_FRESH='1', CT_SHOTS=os.path.join(out, tag), CT_SHOTS_AT=str(frames),
               CT_SHOTS_EXIT='1')
    argv = [FIELD, '--assets', 'ct_assets.dat', '--boot']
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
    ap.add_argument('--out', default=os.path.join(ROOT, 'build', '_costbias'))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    base, _ = run('', a.frames, a.out)
    got, applied = run('snd:%d' % a.bias, a.frames, a.out)
    if not applied:
        sys.exit('cost-bias: no transfer moved: nothing is measured')
    order, diff, shifts = compare(base, got)
    full = order >= min(len(base), len(got)) - 1          # (the last anchor may fall past the last frame)
    verdict = 'BEHAVIOUR' if not full or diff[2] or diff[3] else 'rolls' if diff[1] else 'timing only'
    print('cost-bias: attract snd:%d -- %d applied, anchors %d/%d same order, clock %d rng %d party %d story %d differ, shift %s..%s '
          'frames -> %s' % (a.bias, applied, order, len(base), *diff, shifts[0] if shifts else '-', shifts[-1] if shifts else '-', verdict))


if __name__ == '__main__':
    main()
