#!/usr/bin/env python3
r"""Do the cells of the field's map show what their ids name (src/render/tile_ids.h; docs/DECOUPLING_PLAN.md, P6 step 8)?

    python tools/tile_ids_check.py                     the cases below, four at a time
    python tools/tile_ids_check.py eras                a fight that changes its background (D1/ECF3), four of the five eras
    python tools/tile_ids_check.py attract             the attract demo, field frames 0-5600
    python tools/tile_ids_check.py scenes [LO HI [N]]  scenes LO to HI - 1 (0 512) entered cold, N frames each (40)

Runs Belthasar with CT_TILECHECK=1 (src/render/tile_ids_check.c, docs/DEBUG_SURFACE.md). The cases:
  animated  scene 005: animated tiles, and the menu opened and closed (its reload loads the characters again)
  copies    scene 01B: its script copies metatiles over the map at frame 39
  fight     scene 006 from a seed beside GATO, who is talked to: in the fight the tiles step a frame late
  unknown   scene 1BF: its tileset animates tiles and has no packet for them
  kept      ...entered from 0AC, by its stairs: the characters are the packet 0AC left at $7F:6000
  caption   scene 057: BG3 is the caption's
  font      scene 10E: op 29 writes its font over BG3's characters while the map names them, so they are the file's no more;
  sides-font  ...and in the widescreen's sides
  sides, sides-still, sides-fight  the widescreen's sides and the extra lines (mods), 480 x 270: scene 005; scene 107, whose
            backdrop stands still and goes on past the room's edge; the fight
Prints per case and layer, and apart for what lies outside the 256 x 224 view, the cells, those that agree, the animated ones, the wrong ones, the cells with no id by reason,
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
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import playthrough  # noqa: E402

FIGHT = ['--walkscript', '.:1,a:2,.:2,a:2,.:2,a:2,.:2,a:2,.:500']
GATO = 'saves/battle_re/gato_wait.lakewram'
CORE = 'saves/lavos_re/l1df_lost.lakewram'                  # the Lavos Core (1DF), whose party gets its HP back
HP = {'CT_POKEWRAM_LIST': '0:2603=E7,2604=03,26A3=E7,26A4=03,2793=E7,2794=03'}
MODS = '[video]\nwidescreen=display\nextra_lines_past_edge=sides\nscene_adjustments=1\nvsync=0\n'
CASES = [('animated', 5, 500, ['--play', 'w:60;m:60;w:60;b:60;w:200'], None),
         ('copies', 0x1B, 120, [], None),
         ('fight', 6, 600, FIGHT, GATO),
         ('unknown', 447, 60, [], None),
         ('kept', 172, 450, ['--at', '120', '740', '--walkscript', '.:30,' + 'a:2,.:18,' * 15 + 'd:400'], None),
         ('caption', 87, 60, [], None),
         ('font', 0x10E, 100, [], None), ('sides-font', 0x10E, 100, [], None, {}, True),
         ('sides', 5, 100, [], None, {}, True),
         ('sides-still', 263, 60, [], None, {}, True),
         ('sides-fight', 6, 400, FIGHT, GATO, {}, True)]
ERAS = [('eras 4 0', 479, 4300, [], CORE, HP),
        ('eras 3 1', 479, 5900, ['--walkscript', '.:5,' + 'a:2,.:10,' * 900 + '.:1'], CORE, HP)]
LINE = re.compile(r'^tilecheck: ((?:outside )?BG\d) cells (\d+) agree (\d+) \((\d+) of them animated\) wrong (\d+) \| no id (.*?) \| '
                  r'metatiles (\d+) wrong (\d+)(?: \| past the room.s edge (\d+))?', re.M)
END = re.compile(r'^tilecheck: (\d+) frames, (\d+) with a pixel', re.M)
OUTSIDE = re.compile(r'^tilecheck: outside (\d+) frames, (\d+) with a pixel', re.M)
LAYERS = ('BG1', 'BG2', 'BG3', 'outside BG1', 'outside BG2', 'outside BG3')


def run(tmp, scene, frames, extra=(), seed=None, more=None, mods=False):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1', CT_TILECHECK='1',
               CT_SHOTS=os.path.join(tmp, 's%d-%d-%d' % (scene, frames, mods)), CT_SHOTS_AT=str(frames), CT_SHOTS_EXIT='1', CT_SHOTS_LUMA='1', **(more or {}))
    if mods:                                                 # (the menu's shot opens the window at a size the mods widen)
        ini = os.path.join(tmp, 'mods.ini')
        with open(ini, 'w') as f:
            f.write(MODS)
        env.update(CT_SETTINGS=ini, CT_OVERLAY_SHOT=os.path.join(tmp, 'o%d.bmp@%d:9' % (scene, frames)), CT_OVERLAY_SHOT_SIZE='1920x1080')
    if seed:
        env.update(playthrough.load_fade_env(os.path.join(ROOT, seed)))
    argv = [os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(scene)]
    r = subprocess.run(argv + (['--loadwram', seed] if seed else []) + list(extra), cwd=ROOT, env=env, stdout=subprocess.PIPE,
                       stderr=subprocess.DEVNULL, timeout=600)
    return r.stdout.decode('latin-1')


def add(total, out):
    """One run's report into `total` (layer -> Counter); its first complaint, or None."""
    rows, end = LINE.findall(out), END.search(out)
    if len(rows) not in (3, 6) or not end:
        return 'no report'
    for bg, cells, agree, anim, wrong, why, meta, mbad, past in rows:
        t = total[bg]
        t.update({'cells': int(cells), 'agree': int(agree), 'animated': int(anim), 'wrong': int(wrong), 'metatiles': int(meta),
                  'wrong metatiles': int(mbad), 'past': int(past or 0)})
        for w in why.split(', '):
            k, n = w.strip().rsplit(' ', 1)
            t['no id: ' + k] += int(n)
    out_end = OUTSIDE.search(out)
    if out_end:
        total['outside'].update({'frames': int(out_end.group(1)), 'frames with a pixel that differs': int(out_end.group(2))})
    total['all'].update({'frames': int(end.group(1)), 'frames with a pixel that differs': int(end.group(2))})
    m = re.search(r'^tilecheck: f\d.*$', out, re.M)
    return m.group(0) if m else None


def show(name, total, complaint):
    for bg in LAYERS:
        if bg not in total and bg.startswith('outside'):
            continue
        t = total[bg]
        why = ', '.join('%s %d' % (k[7:], t[k]) for k in t if k.startswith('no id: ') and t[k])
        print('tile-ids %s %s: cells %d agree %d animated %d wrong %d, no id %s; metatiles %d wrong %d%s' % (
            name, bg, t['cells'], t['agree'], t['animated'], t['wrong'], why or 0, t['metatiles'], t['wrong metatiles'],
            '; past the edge %d' % t['past'] if t['past'] else ''))
    a, o = total['all'], total.get('outside', collections.Counter())
    bad = 'frames with a pixel that differs'
    print('tile-ids %s: %d frames, %d with a pixel that differs%s%s' % (
        name, a['frames'], a[bad], '; outside %d, %d' % (o['frames'], o[bad]) if o else '', '; ' + complaint if complaint else ''))
    return bool(complaint) or a[bad] or o[bad] or any(total[b][k] for b in LAYERS if b in total for k in ('wrong', 'wrong metatiles'))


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
            jobs = [(c[0], pool.submit(run, tmp, *c[1:])) for c in (ERAS if sys.argv[1:2] == ['eras'] else CASES)]
            for name, job in jobs:
                t = fresh()
                bad = show(name, t, add(t, job.result())) or bad
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
