#!/usr/bin/env python3
r"""The field's circle window as what it is -- a centre and a radius -- against the lines it is drawn from.

    python tools/iris_intent_check.py [cases | scenes] [--jobs N]

C0/21E1 asks C3/0077 for a circle and HDMA channel 5 hands window 1 out line by line. The frame keeps both: the lines, which
the picture is drawn from, and the request (src/core/frame.h CtFrameCircle, from $0350-$0354 and C3/0077's argument). With
CT_CIRCLECHECK=1 Belthasar makes the lines again from the request alone, every frame the channel runs, and compares all 256.

  cases   each entry of C0/21E1's table that builds a circle, started by the store its op makes (`$0139`) -- the iris (1, 2),
          the colour circle (4, 5), the fixed circles (7, 9), the warp's (0C) --, circles off the screen's edges, a text box's
          window over the circle at either side, and what is no circle: the quad (6), the wipe (3), a store into a standing
          circle's table; and an iris a store stops, where the look-ahead's pass had built one circle more
          and, with no store at all, the Telepod's gate and the arrival's iris (field-scene8-gate-warp-flow's own drive)
  scenes  the 512 locations, all those entries in each
          (000, 1AF and 1B1 go to the title and 1C0, 1C4-1C7 and 1CD-1CF have no script: no field runs, no circle)

`kept` lines are the ones C3/0077 does not write (outside the warp's circle; line 0 under a circle whose top is line 1): they
hold what an earlier build left, no request says it, and they are counted, not compared. disasm/notes/field_iris_window.md
sec. 12.
"""
import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
AT = '013A=87,013B=78,013D=60,013C=00'
CASES = (
    ('iris', 5, 420, '150:%s,0139=01;300:0139=02' % AT),
    ('iris past the edges', 5, 700, '150:013A=04,013B=08,013D=70,013C=00,0139=01;300:0139=02;430:013A=F8,013B=D0,013D=70,013C=00,0139=01;560:0139=02'),
    ('colour circle', 5, 420, '150:%s,0139=04;300:0139=05' % AT),
    ('fixed circle 7', 5, 200, '150:0139=07'),
    ('fixed circle 9', 5, 200, '150:0139=09'),
    ('warp circle', 246, 300, '150:0139=0C'),
    ('box above', 5, 420, '150:%s,0139=01;180:0126=01,0127=28;240:0127=14;300:0139=02' % AT),
    ('box below', 5, 420, '150:%s,0139=01;180:0126=02,0127=28;240:0127=14;300:0139=02' % AT),
    ('box below, the iris under it', 5, 420, '150:013A=87,013B=C8,013D=40,013C=00,0139=01;180:0126=02,0127=28;240:0127=14;300:0139=02'),
    ('quad after an iris', 5, 400, '150:%s,0139=01;300:0139=06' % AT),
    ('wipe after an iris', 5, 400, '150:%s,0139=01;300:0352=C8,0353=17,0354=7F,0351=00,0350=01,0139=03' % AT),
    ('an iris stopped halfway', 5, 260, '150:%s,0139=01;200:0139=00' % AT),
    ('a store into the table', 5, 200, '150:0139=07;160:7F17E0=55'),
)
SCENE = ('20:013A=87,013B=78,013D=18,013C=00,0139=01;50:0139=02;80:013A=20,013B=30,013D=18,013C=00,0139=04;110:0139=05;'
         '140:0139=07;145:0139=09;150:0139=0E;152:0139=0C')
LINE = re.compile(r'^circlecheck: (\d+) frames \((\d+) half, (\d+) bare, (\d+) under a box\), (\d+) lines differ; '
                  r'(\d+) lines kept, (\d+) not empty; (\d+) frames of other lines', re.M)


def run(scene, frames, pokes, argv=None, more=None):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1', CT_CIRCLECHECK='1')
    env.update(more or {})
    if pokes:
        env['CT_POKEWRAM_LIST'] = pokes
    argv = argv or ['--assets', 'ct_assets.dat', '--scene', str(scene), '--selftest', '--frames', str(frames)]
    r = subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe')] + argv, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=120)
    m = LINE.search(r.stdout.decode('latin-1'))
    return [int(x) for x in m.groups()] if m else None


def gate():
    with open(os.path.join(ROOT, 'tools', 'regress_checks.json'), encoding='utf-8') as f:
        c = [c for c in json.load(f)['checks'] if c['name'] == 'field-scene8-gate-warp-flow'][0]
    argv = list(c['argv'][1:])
    i = argv.index('--frames') + 1
    argv[i] = str(int(argv[i]) + 400)
    return run(0, 0, '', argv, c.get('env'))


def main():
    args = sys.argv[1:]
    jobs = int(args[args.index('--jobs') + 1]) if '--jobs' in args else 2
    with ThreadPoolExecutor(jobs) as ex:
        if 'scenes' not in args:
            cases = CASES + (('the gate',),)
            for c, n in zip(cases, ex.map(lambda c: run(*c[1:]) if c[1:] else gate(), cases)):
                print('iris-intent: %s: %s' % (c[0], '%d frames, %d lines differ, %d kept; %d frames of other lines' % (n[0], n[4], n[5], n[7])
                                               if n else 'no circlecheck line'), flush=True)
        if 'cases' not in args:
            got = list(ex.map(lambda s: run(s, 262, SCENE), range(512)))
            ok = [n for n in got if n]
            none = [s for s, n in enumerate(got) if not n or not n[0]]
            bad = [s for s, n in enumerate(got) if n and n[4]]
            print('iris-intent: 512 scenes: %d frames, %d lines differ; without a circle: %s' % (
                sum(n[0] for n in ok), sum(n[4] for n in ok), ' '.join('%03X' % s for s in none) or 'none'), flush=True)
            for s in bad[:10]:
                print('  %03X: %s' % (s, got[s]))


if __name__ == '__main__':
    main()
