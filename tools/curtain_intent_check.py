#!/usr/bin/env python3
r"""The curtain (the window wipe C3/01E4) as what it is -- which way, how far, the edge's seeds -- against the lines it is drawn from.

    python tools/curtain_intent_check.py [cases | scenes] [--jobs N]

The routine moves one edge of a window 8 to 11 pixels a step, 31 steps, in runs of lines whose lengths and amounts it reads from
a chain at $C0:FE00 entered at the step's seed (C3/02DD's `$0386`). The frame keeps the mode, the step shown and the seeds
beside the lines (src/core/frame.h CtFrameCurtain); with CT_CURTAINCHECK=1 Belthasar makes the lines again from those alone
(wipe.h CtWipeEdges), every frame the window is up, and compares all 224.

  cases   the demo to field frame 9000 (the scripts' own field curtains and the overworld's, C6/E241); the four ops FF 92-95 by
          the stores they make (94 and 95 leave the closed curtain standing); one under a text box's window at either side; and
          curtains that another writer ends: a store into a table or into the working copy, an iris over the tables
  scenes  the 512 locations, a curtain each way in each

disasm/notes/field_window_wipe.md, "The curtain as an intent".
"""
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ARM = '0352=C8,0353=17,0354=7F,0351=00,0350=%02X,013C=%02X,0139=03'
CASES = (
    ('the demo', 433, 9000, ''),
    ('FF 92', 5, 200, '100:' + ARM % (1, 0)),
    ('FF 93', 5, 200, '100:' + ARM % (2, 1)),
    ('FF 94', 5, 200, '100:' + ARM % (1, 3)),
    ('FF 95', 5, 200, '100:' + ARM % (2, 2)),
    ('a box above', 5, 200, '100:' + ARM % (1, 0) + ',0126=01,0127=28'),
    ('a box below', 5, 200, '100:' + ARM % (2, 1) + ',0126=02,0127=28'),
    ('a store into the table', 5, 200, '100:' + ARM % (1, 3) + ';150:7F17F0=55;170:7F18C0=55'),
    ('a store into the copy', 5, 200, '100:' + ARM % (2, 1) + ';110:7F19A0=55'),
    ('an iris after a closed curtain', 5, 260, '100:' + ARM % (1, 3) + ';180:013A=87,013B=78,013D=60,013C=00,0139=01;230:0139=00,0BD9=88'),
)
SCENE = '20:' + ARM % (1, 0) + ';60:' + ARM % (2, 2)
LINE = re.compile(r'^curtaincheck: (\d+) field frames, (\d+) overworld frames, (\d+) lines differ; (\d+) frames of other lines', re.M)


def run(scene, frames, pokes):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOAUDIO='1', CT_NOPACE='1', CT_CURTAINCHECK='1')
    if pokes:
        env['CT_POKEWRAM_LIST'] = pokes
    r = subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', 'ct_assets.dat', '--scene', str(scene), '--selftest',
                        '--frames', str(frames)], cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=170)
    m = LINE.search(r.stdout.decode('latin-1'))
    return [int(x) for x in m.groups()] if m else None


def main():
    args = sys.argv[1:]
    jobs = int(args[args.index('--jobs') + 1]) if '--jobs' in args else 2
    with ThreadPoolExecutor(jobs) as ex:
        if 'scenes' not in args:
            for c, n in zip(CASES, ex.map(lambda c: run(*c[1:]), CASES)):
                print('curtain-intent: %s: %s' % (c[0], '%d field frames, %d overworld, %d lines differ; %d frames of other lines' % tuple(n)
                                                  if n else 'no curtaincheck line'), flush=True)
        if 'cases' not in args:
            got = list(ex.map(lambda s: run(s, 110, SCENE), range(512)))
            ok = [n for n in got if n]
            none = [s for s, n in enumerate(got) if not n or not n[0]]
            print('curtain-intent: 512 scenes: %d frames, %d lines differ; without a curtain: %s' % (
                sum(n[0] for n in ok), sum(n[2] for n in ok), ' '.join('%03X' % s for s in none) or 'none'), flush=True)


if __name__ == '__main__':
    main()
