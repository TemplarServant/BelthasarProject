#!/usr/bin/env python3
r"""The fight's picture and the map under it do not depend on how they are drawn: on how many cores, or on how much again.

    python tools/fight_rows_check.py [case ...]

Each case runs Belthasar twice on the same frames and compares the pictures as they go to the screen, twice as large, with the
sides and the extra lines on (tools/port_ab.py --uploaded). The second run differs in one variable:
  cores    OMP_NUM_THREADS 1 against 8: the effect layer's lines, the arena's rows and the map's blocks take nothing of each other
           (src/core/battle/battle_effects.c btFxRowPixels, src/app/field_bcompose.c, src/render/map_layers.c) -- Lucca's Flare, and the end of
           Zombor's fight, whose map changes colours and tiles
  pack     the same with the arena's scenery as an art pack, exported from this tree's own data: the effect's lines on the
           pack's points (src/app/field_maphd.c fieldMapHdFight, src/core/battle/battle_effects.c CtBattleFxLineDo) -- Lucca's Flare; says on
           how many frames the effect changed the scenery and by how many points, the same on both sides
  again    CT_MAPAGAIN=1: everything drawn again after each change of the map (src/render/scene.c CtMapSeenLook) -- the same two, and
           rooms with animated tiles and colours
  asked    CT_MAPPOISON=1: what the frame did not ask the map for is magenta (src/app/field_frames.c fieldMapNeed) -- the same two
Prints, per case, `fight-rows <case>: <n> pictures, <d> differ` -- summed over its runs; a run that failed says so.
"""
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import display_tall_cmp as D  # noqa: E402

EXE = os.path.join('build', 'Belthasar.exe')
CASES = {'cores': ('OMP_NUM_THREADS=1', 'OMP_NUM_THREADS=8', ('flare', 'zombor')),
         'pack': ('OMP_NUM_THREADS=1', 'OMP_NUM_THREADS=8', ('flare',)),
         'again': ('OMP_NUM_THREADS=2', 'CT_MAPAGAIN=1', ('flare', 'zombor', '12', '28', '263')),
         'asked': ('OMP_NUM_THREADS=2', 'CT_MAPPOISON=1', ('flare', 'zombor'))}


def one(job):
    case, what, tmp = job
    a, b, _ = CASES[case]
    env, frames = {}, 200
    args = ['--scene', what]
    if what == 'flare':
        d = os.path.join(tmp, case)
        os.makedirs(d, exist_ok=True)
        args, env = D.fight_args('fight-flare', d)
        frames = 960
        if case == 'pack':
            env['CT_ART_PACK'] = os.path.join(d, 'pack')
            subprocess.run([EXE, '--assets', 'ct_assets.dat', '--art-export-map', env['CT_ART_PACK'], 'location', args[1], '2'], cwd=ROOT,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300)
    elif what == 'zombor':
        args, frames = ['--scene', '135', '--loadwram', os.path.join('saves', 'attract_zombor_pre.lakewram')], 440
    both = ['OMP_NUM_THREADS=2'] if case not in ('cores', 'pack') else []
    cmd = [sys.executable, os.path.join('tools', 'port_ab.py'), EXE, '--uploaded', '--scale', '2', '--every', '3', '--frames', str(frames),
           '--ini', 'video.widescreen=display', '--ini', 'video.extra_lines_past_edge=sides', '--env-a', a] + args
    for e in both + [b]:
        cmd += ['--env-b', e]
    out = subprocess.run(cmd, cwd=ROOT, env=dict(os.environ, **env), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=600).stdout
    m = re.search(r'port-ab: (\d+) uploaded pictures .*?, (\d+) on one side only, (\d+) differ', out)
    fx = re.findall(r'^[AB] fightfx: frames (\d+) .* changed (\d+)', out, re.M)
    said = '' if case != 'pack' else ('; the effect on %s frames, %s points' % fx[0] if len(fx) == 2 and fx[0] == fx[1] else '; the effect: %s' % (fx or 'not drawn'))
    return case, what, (int(m.group(1)), int(m.group(2)) + int(m.group(3)), said) if m and 'ended before' not in out else None


def main():
    names = sys.argv[1:] or list(CASES)
    with tempfile.TemporaryDirectory(prefix='ct_fightrows_') as tmp, ThreadPoolExecutor(2) as ex:
        done = list(ex.map(one, [(c, w, tmp) for c in names for w in CASES[c][2]]))
    for c in names:
        rows = [(w, r) for k, w, r in done if k == c]
        lost = [w for w, r in rows if r is None]
        if lost:
            print('fight-rows %s: no pictures of %s' % (c, ', '.join(lost)))
        else:
            print('fight-rows %s: %d pictures, %d differ%s%s' % (c, sum(r[0] for _, r in rows), sum(r[1] for _, r in rows),
                                                              ''.join(' (%s %d)' % (w, r[1]) for w, r in rows if r[1]), ''.join(r[2] for _, r in rows)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
