#!/usr/bin/env python3
r"""Do the cells of the field's map show what their ids name (src/tile_ids.h; docs/DECOUPLING_PLAN.md, P6 step 8)?

    python tools/tile_ids_check.py                     the cases below, four at a time
    python tools/tile_ids_check.py attract             the attract demo, field frames 0-5600
    python tools/tile_ids_check.py scenes [LO HI [N]]  scenes LO to HI - 1 (0 512) entered cold, N frames each (40)

Runs Belthasar with CT_TILECHECK=1 (src/tile_ids_check.c, docs/DEBUG_SURFACE.md). The cases:
  animated  scene 005: animated tiles, and the menu opened and closed (its reload loads the characters again)
  copies    scene 01B: its script copies metatiles over the map at frame 39
  fight     scene 006 from a seed beside GATO, who is talked to: in the fight the tiles step a frame late
  unknown   scene 1BF: its tileset animates tiles and has no packet for them
  caption   scene 057: BG3 is the caption's
Prints per case and layer the cells, those that agree, the animated ones, the wrong ones, the cells with no id by reason,
and the metatiles checked and wrong. Exit 1 when anything is wrong or a run says nothing.
"""
import collections
import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CASES = [('animated', 5, 500, ['--play', 'w:60;m:60;w:60;b:60;w:200'], None),
         ('copies', 0x1B, 120, [], None),
         ('fight', 6, 600, ['--walkscript', '.:1,a:2,.:2,a:2,.:2,a:2,.:2,a:2,.:500'], 'saves/battle_re/gato_wait.lakewram'),
         ('unknown', 447, 60, [], None),
         ('caption', 87, 60, [], None)]
LINE = re.compile(r'^tilecheck: (BG\d) cells (\d+) agree (\d+) \((\d+) of them animated\) wrong (\d+) \| no id (.*?) \| '
                  r'metatiles (\d+) wrong (\d+)', re.M)
END = re.compile(r'^tilecheck: (\d+) frames, (\d+) with a pixel', re.M)


def run(tmp, scene, frames, extra=(), seed=None):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1', CT_TILECHECK='1',
               CT_SHOTS=os.path.join(tmp, 's%d' % scene), CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1', CT_SHOTS_LUMA='1')
    argv = [os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(scene)]
    r = subprocess.run(argv + (['--loadwram', seed] if seed else []) + list(extra), cwd=ROOT, env=env, stdout=subprocess.PIPE,
                       stderr=subprocess.DEVNULL, timeout=600)
    return r.stdout.decode('latin-1')


def add(total, out):
    """One run's report into `total` (layer -> Counter); its first complaint, or None."""
    rows, end = LINE.findall(out), END.search(out)
    if len(rows) != 3 or not end:
        return 'no report'
    for bg, cells, agree, anim, wrong, why, meta, mbad in rows:
        t = total[bg]
        t.update({'cells': int(cells), 'agree': int(agree), 'animated': int(anim), 'wrong': int(wrong), 'metatiles': int(meta),
                  'wrong metatiles': int(mbad)})
        for w in why.split(', '):
            k, n = w.strip().rsplit(' ', 1)
            t['no id: ' + k] += int(n)
    total['all'].update({'frames': int(end.group(1)), 'frames with a pixel that differs': int(end.group(2))})
    m = re.search(r'^tilecheck: f\d.*$', out, re.M)
    return m.group(0) if m else None


def show(name, total, complaint):
    for bg in ('BG1', 'BG2', 'BG3'):
        t = total[bg]
        why = ', '.join('%s %d' % (k[7:], t[k]) for k in t if k.startswith('no id: ') and t[k])
        print('tile-ids %s %s: cells %d agree %d animated %d wrong %d, no id %s; metatiles %d wrong %d' % (
            name, bg, t['cells'], t['agree'], t['animated'], t['wrong'], why or 0, t['metatiles'], t['wrong metatiles']))
    a = total['all']
    print('tile-ids %s: %d frames, %d with a pixel that differs%s' % (
        name, a['frames'], a['frames with a pixel that differs'], '; ' + complaint if complaint else ''))
    return bool(complaint) or a['frames with a pixel that differs'] or any(total[b][k] for b in ('BG1', 'BG2', 'BG3')
                                                                        for k in ('wrong', 'wrong metatiles'))


def fresh():
    return collections.defaultdict(collections.Counter)


def main():
    bad = False
    with tempfile.TemporaryDirectory() as tmp, concurrent.futures.ThreadPoolExecutor(4) as pool:
        if sys.argv[1:2] == ['attract']:
            t = fresh()
            bad = show('attract', t, add(t, run(tmp, 433, 5600)))
        elif sys.argv[1:2] == ['scenes']:
            lo, hi, n = ([int(v, 0) for v in sys.argv[2:]] + [0, 512, 40][len(sys.argv) - 2:])[:3]
            t, first = fresh(), None
            walk = ['--walkscript', 'r:30,d:30,l:30,u:30']
            for scene, out in zip(range(lo, hi), pool.map(lambda s: run(tmp, s, n, walk), range(lo, hi))):
                c = add(t, out)
                if c:
                    print('scene %03X: %s' % (scene, c))
                    first = first or 'scene %03X' % scene
            bad = show('scenes', t, first)
        else:
            jobs = [(c[0], pool.submit(run, tmp, *c[1:])) for c in CASES]
            for name, job in jobs:
                t = fresh()
                bad = show(name, t, add(t, job.result())) or bad
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
